// Licensed under GPLv3 or any later version
#pragma once

#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
#include <mutex>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>
#include "common/file_util.h"
#include "common/logging/log.h"
#include "common/zstd_compression.h"

namespace Core::StateIO {

// Protect the short rename sequence against a concurrent Android slot listing.
inline std::mutex slot_mutex;

// Both directions must accept the same upper bound.
inline void CheckStateSize(std::size_t size) {
    if (!size || size > 1024ULL * 1024 * 1024) {
        throw std::runtime_error("Savestate exceeds the decompression limit or is empty");
    }
}

inline auto Reader(FileUtil::IOFile& file) {
    return [&file](u8* dst, std::size_t len) -> std::size_t {
        const auto n = file.ReadBytes(dst, len);
        return file.IsGood() && n <= len ? n : std::numeric_limits<std::size_t>::max();
    };
}

// Validate before touching guest state. Reuse small compressed payloads instead of
// fetching them twice. Larger files retain the bounded-memory streaming path.
inline std::vector<u8> Preflight(FileUtil::IOFile& file, std::size_t offset) {
    constexpr std::array<u8, 4> magic{0x28, 0xb5, 0x2f, 0xfd};
    constexpr std::size_t cache_limit = 8 * 1024 * 1024;
    const auto size = file.GetSize();
    if (size <= offset + magic.size() || file.Tell() != offset) {
        throw std::runtime_error("Missing or invalid savestate payload");
    }
    std::vector<u8> cached;
    if (size - offset <= cache_limit) {
        cached.reserve(static_cast<std::size_t>(size - offset));
    }
    bool first = true;
    Common::Compression::ZstdIStreamBuf input{[&](u8* dst, std::size_t len) {
        const auto n = Reader(file)(dst, len);
        if (n > len) {
            return n;
        }
        if (first) {
            if (n < magic.size() || !std::equal(magic.begin(), magic.end(), dst)) {
                throw std::runtime_error("Missing or invalid savestate payload");
            }
            first = false;
        }
        if (size - offset <= cache_limit) {
            if (n > size - offset - cached.size()) {
                throw std::runtime_error("Savestate changed during read");
            }
            cached.insert(cached.end(), dst, dst + n);
        }
        return n;
    }};
    input.RequireSingleFrame();
    std::vector<char> scratch(128 * 1024);
    std::size_t total = 0;
    while (const auto n = input.sgetn(scratch.data(), scratch.size())) {
        total += n;
        CheckStateSize(total);
    }
    if (total == 0 || !file.IsGood() || file.Tell() != size ||
        (cached.empty() && (file.GetSize() != size || !file.Seek(offset, SEEK_SET)))) {
        throw std::runtime_error("Incomplete or changed savestate");
    }
    return cached;
}

inline Common::Compression::ZstdIStreamBuf OpenPayload(FileUtil::IOFile& file,
                                                       std::span<const u8> cached) {
    if (cached.empty()) {
        return Common::Compression::ZstdIStreamBuf{Reader(file)};
    }
    return Common::Compression::ZstdIStreamBuf{cached};
}

inline bool Matches(const std::string& path, std::span<const u8> header, std::span<const u8> data) {
    FileUtil::IOFile file(path, "rb");
    if (!file || file.GetSize() != header.size() + data.size()) {
        return false;
    }
    std::vector<u8> block(128 * 1024);
    for (auto bytes : {header, data}) {
        while (!bytes.empty()) {
            const auto n = std::min(block.size(), bytes.size());
            if (file.ReadBytes(block.data(), n) != n || !file.IsGood() ||
                std::memcmp(block.data(), bytes.data(), n) != 0) {
                return false;
            }
            bytes = bytes.subspan(n);
        }
    }
    return file.Close();
}

template <typename CheckTarget>
inline void Commit(const std::string& path, std::span<const u8> header, std::span<const u8> data,
                   CheckTarget check_target) {
    const auto stage = path + ".gp-tmp";
    const bool atomic = FileUtil::CanAtomicRename();

    // A pre-existing recovery file may be the only playable state. Never reclaim it
    // just because the current file decompresses. Only this transaction owns stage.
    {
        FileUtil::IOFile file(stage, "wb");
        if (!file || file.WriteBytes(header.data(), header.size()) != header.size() ||
            file.WriteBytes(data.data(), data.size()) != data.size() || !file.IsGood() ||
            !file.Sync() || !file.Close()) {
            file.Close();
            FileUtil::Delete(stage);
            throw std::runtime_error("Failed writing temporary savestate");
        }
    }
    if (!Matches(stage, header, data)) {
        FileUtil::Delete(stage);
        throw std::runtime_error("Temporary savestate failed verification");
    }

    std::scoped_lock lock{slot_mutex};
    bool old;
    try {
        old = check_target();
    } catch (...) {
        FileUtil::Delete(stage);
        throw;
    }
    if (atomic) {
        if (!FileUtil::Rename(stage, path)) {
            FileUtil::Delete(stage);
            throw std::runtime_error("Could not atomically commit savestate");
        }
        if (!FileUtil::SyncDirectory(std::string(FileUtil::GetParentPath(path)))) {
            LOG_WARNING(Core, "[SaveFix1] Directory sync unavailable after savestate rename");
        }
        return;
    }

    // SAF cannot replace an existing document atomically. Keep the old document until
    // the new one can be reopened and compared. Never open the live slot for writing.
    auto backup = path + ".gp-bak";
    if (old && FileUtil::Exists(backup)) {
        backup = path + ".gp-prev";
        if (FileUtil::Exists(backup)) {
            FileUtil::Delete(stage);
            throw std::runtime_error("Both recovery files exist. Save to another slot.");
        }
    }
    if (old && (!FileUtil::Rename(path, backup) || !FileUtil::Exists(backup) ||
                FileUtil::Exists(path))) {
        throw std::runtime_error("Failed to back up previous savestate");
    }
    const bool promoted = FileUtil::Rename(stage, path);
    if (!promoted || !Matches(path, header, data)) {
        if (old) {
            // Quarantine only a document we just promoted. If the provider reports an
            // ambiguous state, leave both documents in place rather than overwriting either.
            if (promoted && FileUtil::Exists(path) && !FileUtil::Exists(stage)) {
                FileUtil::Rename(path, stage);
            }
            if (FileUtil::Exists(path) || !FileUtil::Rename(backup, path)) {
                LOG_ERROR(Core, "[SaveFix1] Old slot retained in {} after failed rollback", backup);
            }
        }
        throw std::runtime_error("Could not confirm savestate replacement");
    }
    if (old && !FileUtil::Delete(backup)) {
        LOG_WARNING(Core, "[SaveFix1] Could not remove previous savestate backup");
    }
}

} // namespace Core::StateIO
