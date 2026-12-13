// Copyright 2015-2026 Citra Emulator Project / Azahar Emulator Project
// GPLv3 or later. See LICENSE.txt. Adapted for isolated regression testing.
#define XXH_INLINE_ALL
#include "common/hash.h"
#include <memory>
#include <map>
#include <set>
#define LOG_INFO(...)

#include <vector>
#include <span>
#include <chrono>
#include <algorithm>
#include <atomic>
#include <string>
#include <queue>
#include <cassert>
#include <cstring>
#include <functional>
#include <random>
#include <iostream>
#include <mutex>
#include <thread>
#include "common/common_types.h"
#include "common/bit_field.h"
#include <zstd.h>
#define LOG_WARNING(...)
#define LOG_ERROR(...)
#define UNREACHABLE() assert(false)
namespace Common {
struct ThreadWorker {
 std::mutex m;
 std::queue<std::function<void()>> q;
 ThreadWorker(int,const char*){}
 void QueueWork(std::function<void()> f){std::lock_guard g(m);q.push(std::move(f));}
 bool RunOne(){std::unique_lock g(m);if(q.empty())return false;auto f=std::move(q.front());q.pop();g.unlock(); f();return true;}
 void WaitForRequests(){while (RunOne()){}}
};
namespace Compression {
size_t GetDecompressedSize(std::span<const u8> src){return ZSTD_getFrameContentSize(src.data(),src.size());}
std::vector<u8> CompressDataZSTDDefault(std::span<const u8> src){
 std::vector<u8> out(ZSTD_compressBound(src.size()));auto ctx=ZSTD_createCCtx();
 ZSTD_CCtx_setParameter(ctx,ZSTD_c_checksumFlag,1);auto n=ZSTD_compress2(ctx,out.data(),out.size(),src.data(),src.size());
 ZSTD_freeCCtx(ctx);assert(!ZSTD_isError(n));out.resize(n);return out;
}
std::vector<u8> DecompressDataZSTD(std::span<const u8> src){
 std::vector<u8> out(GetDecompressedSize(src));auto n=ZSTD_decompress(out.data(),out.size(),src.data(),src.size());
 if(ZSTD_isError(n)||n!=out.size())return {};return out;
}
}}
namespace FileUtil {

std::map<std::string,std::vector<u8>> files;
std::vector<u8>& f=files[""];
int flushes=0,writes=0;
bool short_write=false,short_read=false,flush_error=false,sync_error=false,atomic_fs=true,seek_error=false;
size_t fault_a=SIZE_MAX,fault_b=SIZE_MAX;
int renames=0;std::set<int> fail_renames;
bool Exists(std::string p){return files.count(p);}
bool Delete(std::string p){if(p=="")f.clear();else files.erase(p);return true;}
bool CreateEmptyFile(std::string p){files[p].clear();return true;}
bool Rename(std::string p,std::string q){
 if(fail_renames.count(++renames)||!Exists(p)||(!atomic_fs&&Exists(q)))return false;
 files[q]=std::move(files[p]);files.erase(p);return true;
}
bool CanAtomicRename(){return atomic_fs;}
void SyncDirectory(std::string){}
std::string GetParentPath(std::string){return ".";}
struct IOFile {
 std::string key;bool good=false;
 IOFile()=default;IOFile(std::string k,std::string mode):key(k),good(Exists(k)||mode=="ab"){}
 bool IsGood(){return good;}bool Close(){bool ok=good;good=false;return ok;}
 size_t GetSize(){return files[key].size();}
 bool Seek(int,int){return !seek_error;}size_t Tell(){return GetSize();}bool Sync(){return !sync_error;}
 size_t ReadAtBytes(void* p,size_t n,size_t off){
 auto& v=files[key];
 if(off==fault_a||off==fault_b||off>v.size()||n>v.size()-off||short_read)return 0;
 memcpy(p,v.data()+off,n);return n;}
 template<typename T>size_t ReadAtArray(T* p,size_t n,size_t off){return ReadAtBytes(p,n*sizeof(T),off);}
 size_t WriteBytes(const void* data,size_t n){++writes;if(short_write)n/=2;auto p=(const u8*)data;auto &v=files[key];v.insert(v.end(),p,p+n);return n;}
 bool Resize(size_t n){files[key].resize(n);return true;}
 bool Flush(){++flushes;return !flush_error;}
};}
namespace Old { struct ShaderDiskCache {
    enum class CacheEntryType : u16 {
        // Common
        FILE_INFO = 0,

        // VS_CACHE
        VS_CONFIG = 1,
        VS_PROGRAM = 2,
        VS_SPIRV = 3,

        // FS_CACHE
        FS_CONFIG = 4,
        FS_SPIRV = 5,

        // GS_CACHE
        GS_CONFIG = 6,
        GS_SPIRV = 7,

        // PL_CACHE
        PL_CONFIG = 8,

        MAX,
    };

    class CacheFile;
    class CacheEntry {
    public:
        static constexpr u32 MAX_ENTRY_SIZE = 4 * 1024 * 1024;

        struct CacheEntryFooter {
            static constexpr u8 ENTRY_VERSION = 0x24;
            union {
                u32 first_word{};

                BitField<0, 8, u32> version;
                BitField<8, 24, u32> entry_id;
            };
            u32 entry_size{};
            u64 reserved{};
        };
        static_assert(sizeof(CacheEntryFooter) == 0x10);

        struct CacheEntryHeader {
            static constexpr u8 ENTRY_VERSION = 0x42;
            u8 entry_version{};
            union {
                u8 flags{};

                BitField<0, 1, u8> zstd_compressed;
                BitField<1, 7, u8> reserved;
            };
            CacheEntryType type{};
            u32 entry_size{};
            u64 id{};

            CacheEntryType Type() const {
                return type;
            }

            u64 Id() const {
                return id;
            }

            bool Valid() {
                constexpr u32 headers_size =
                    sizeof(CacheEntry::CacheEntryHeader) + sizeof(CacheEntry::CacheEntryFooter);

                return entry_version == ENTRY_VERSION && type < CacheEntryType::MAX &&
                       entry_size < CacheEntry::MAX_ENTRY_SIZE && entry_size >= headers_size;
            }
        };
        static_assert(sizeof(CacheEntryHeader) == 0x10);

        bool Valid() const {
            return valid;
        }

        CacheEntryType Type() const {
            return header.Type();
        }

        u64 Id() const {
            return header.Id();
        }

        const std::span<const u8> Data() const {
            return data;
        }

        template <typename T>
        const T* Payload() const {
            if (data.size() != sizeof(T)) {
                return nullptr;
            }

            return reinterpret_cast<const T*>(data.data());
        }

        size_t Position() const {
            return position;
        }

        const CacheEntryHeader& Header() const {
            return header;
        }

    public:
        friend CacheFile;

        CacheEntry() = default;

        CacheEntryHeader header{};

        size_t position = SIZE_MAX;
        bool valid = false;
        std::vector<u8> data{};
    };

    class CacheFile {
    public:
        enum class CacheOpMode {
            NONE = 0,
            READ,
            APPEND,
            DELETE,
            RECREATE,
        };

        CacheFile() = default;
        CacheFile(const std::string& _filepath) : filepath(_filepath) {}
        ~CacheFile() {
            append_worker.WaitForRequests();
        }

        void SetFilePath(const std::string& path) {
            filepath = path;
        }

        CacheEntry ReadFirst();
        CacheEntry ReadNext(const CacheEntry& previous);

        CacheEntry ReadAt(size_t position);

        std::pair<size_t, CacheEntry::CacheEntryHeader> ReadNextHeader(
            const ShaderDiskCache::CacheEntry::CacheEntryHeader& previous,
            size_t previous_position);

        CacheEntry::CacheEntryHeader ReadAtHeader(size_t position);

        size_t GetTotalEntries();

        template <typename T>
        void Append(CacheEntryType type, u64 id, const T& object, bool compress) {
            static_assert(std::is_trivially_copyable_v<T>);

            auto bytes = std::as_bytes(std::span{&object, 1});
            auto u8_span =
                std::span<const u8>(reinterpret_cast<const u8*>(bytes.data()), bytes.size());
            Append(type, id, u8_span, compress);
        }

        void Append(CacheEntryType type, u64 id, std::span<const u8> data, bool compress);

        bool SwitchMode(CacheOpMode mode);

        /// Cuts off what follows the last complete entry of the file. An entry that was
        /// being appended when the process was killed, which on Android can be at any
        /// moment, is left half written, and a file that does not end in a whole entry is
        /// taken for malformed and started afresh: everything the game had gathered in it,
        /// gone for one entry.
        void DropTornTail();

    public:
        bool ReadFromFileCached(void* dst, size_t absolute_pos, size_t size);

        CacheOpMode curr_mode = CacheOpMode::NONE;
        std::string filepath;
        FileUtil::IOFile file{};
        size_t file_size;
        size_t cached_file_data_start{};
        std::vector<u8> cached_file_data;
        std::atomic<size_t> next_entry_id = SIZE_MAX;
        Common::ThreadWorker append_worker{1, "Disk Shader Cache Append Worker"};
    };

};
ShaderDiskCache::CacheEntry ShaderDiskCache::CacheFile::ReadFirst() {
    return ReadAt(0);
}

ShaderDiskCache::CacheEntry ShaderDiskCache::CacheFile::ReadNext(const CacheEntry& previous) {
    if (!previous.valid)
        return CacheEntry();

    return ReadAt(previous.position + previous.header.entry_size);
}

std::pair<size_t, ShaderDiskCache::CacheEntry::CacheEntryHeader>
ShaderDiskCache::CacheFile::ReadNextHeader(
    const ShaderDiskCache::CacheEntry::CacheEntryHeader& previous, size_t previous_position) {

    size_t new_pos = previous_position + previous.entry_size;

    return {new_pos, ReadAtHeader(new_pos)};
}

ShaderDiskCache::CacheEntry::CacheEntryHeader ShaderDiskCache::CacheFile::ReadAtHeader(
    size_t position) {

    CacheEntry::CacheEntryHeader header;

    if (!ReadFromFileCached(&header, position, sizeof(header))) {
        return CacheEntry::CacheEntryHeader();
    }

    return header;
}

ShaderDiskCache::CacheEntry ShaderDiskCache::CacheFile::ReadAt(size_t position) {
    CacheEntry res{};
    res.position = position;

    constexpr u32 headers_size =
        sizeof(CacheEntry::CacheEntryHeader) + sizeof(CacheEntry::CacheEntryFooter);

    res.header = ReadAtHeader(position);

    if (res.header.Valid()) {

        // We have everything validated, read the data.
        u32 payload_size = res.header.entry_size - headers_size;
        std::vector<u8> payload(payload_size);

        if (ReadFromFileCached(payload.data(), (position + sizeof(CacheEntry::CacheEntryHeader)),
                               payload_size)) {
            // Decompress data if needed
            if (res.header.zstd_compressed) {
                if (Common::Compression::GetDecompressedSize(payload) <
                    CacheEntry::MAX_ENTRY_SIZE) {
                    res.data = Common::Compression::DecompressDataZSTD(payload);
                    res.valid = true;
                }
            } else {
                res.data = std::move(payload);
                res.valid = true;
            }
        }
    }
    return res;
}

size_t ShaderDiskCache::CacheFile::GetTotalEntries() {
    if (!file.IsGood()) {
        next_entry_id = SIZE_MAX;
        file_size = 0;
        return next_entry_id;
    }

    if (next_entry_id != SIZE_MAX) {
        return next_entry_id;
    }

    file_size = file.GetSize();
    if (file_size == 0) {
        next_entry_id = 0;
        return next_entry_id;
    }

    CacheEntry::CacheEntryFooter footer{};

    if (file.ReadAtArray(&footer, 1, file_size - sizeof(footer)) == sizeof(footer) &&
        footer.version == CacheEntry::CacheEntryFooter::ENTRY_VERSION) {
        next_entry_id = footer.entry_id + 1;
    } else {
        file_size = 0;
        return SIZE_MAX;
    }

    return next_entry_id;
}

void ShaderDiskCache::CacheFile::Append(CacheEntryType type, u64 id, std::span<const u8> data,
                                        bool compress) {
    if (curr_mode != CacheOpMode::APPEND) {
        return;
    }

    std::vector<u8> copy_data(data.begin(), data.end());

    append_worker.QueueWork([this, type, id, compress, data = std::move(copy_data)]() {
        if (next_entry_id == SIZE_MAX || !file.IsGood()) {
            return;
        }

        std::span<const u8> data_final;
        std::vector<u8> data_compress;

        CacheEntry::CacheEntryHeader header{};
        CacheEntry::CacheEntryFooter footer{};

        constexpr u32 headers_size =
            sizeof(CacheEntry::CacheEntryHeader) + sizeof(CacheEntry::CacheEntryFooter);

        if (compress) {
            data_compress = Common::Compression::CompressDataZSTDDefault(data);
            data_final = data_compress;
            header.zstd_compressed.Assign(true);
        } else {
            data_final = data;
        }
        header.entry_version = CacheEntry::CacheEntryHeader::ENTRY_VERSION;
        footer.version.Assign(CacheEntry::CacheEntryFooter::ENTRY_VERSION);
        header.entry_size = footer.entry_size = data_final.size() + headers_size;
        footer.entry_id.Assign(next_entry_id++);

        header.type = type;
        header.id = id;

        std::vector<u8> out_data(data_final.size() + headers_size);
        memcpy(out_data.data(), &header, sizeof(header));
        memcpy(out_data.data() + sizeof(header), data_final.data(), data_final.size());
        memcpy(out_data.data() + sizeof(header) + data_final.size(), &footer, sizeof(footer));

        file.WriteBytes(out_data.data(), out_data.size());
        if (file.IsGood()) {
            file.Flush();
        }
    });
}

void ShaderDiskCache::CacheFile::DropTornTail() {
    constexpr u32 headers_size =
        sizeof(CacheEntry::CacheEntryHeader) + sizeof(CacheEntry::CacheEntryFooter);
    u64 good_end = 0;
    u64 size = 0;
    {
        FileUtil::IOFile whole{filepath, "rb"};
        if (!whole.IsGood()) {
            return;
        }
        size = whole.GetSize();
        if (size < headers_size) {
            return;
        }
        // A file that ends in a footer is whole: nothing to look for. (ReadAtArray says how
        // many bytes it read.)
        CacheEntry::CacheEntryFooter last{};
        if (whole.ReadAtArray(&last, 1, size - sizeof(last)) == sizeof(last) &&
            last.version == CacheEntry::CacheEntryFooter::ENTRY_VERSION) {
            return;
        }
        // Entry by entry from the start, as far as they are complete
        while (good_end + headers_size <= size) {
            CacheEntry::CacheEntryHeader header{};
            if (whole.ReadAtArray(&header, 1, good_end) != sizeof(header) || !header.Valid() ||
                good_end + header.entry_size > size) {
                break;
            }
            CacheEntry::CacheEntryFooter footer{};
            if (whole.ReadAtArray(&footer, 1, good_end + header.entry_size - sizeof(footer)) !=
                    sizeof(footer) ||
                footer.version != CacheEntry::CacheEntryFooter::ENTRY_VERSION ||
                footer.entry_size != header.entry_size) {
                break;
            }
            good_end += header.entry_size;
        }
    }
    if (good_end == 0 || good_end >= size) {
        return;
    }
    LOG_WARNING(Render_Vulkan,
                "Shader cache {} ends in an entry that was not written out: {} bytes dropped, "
                "{} kept",
                filepath, size - good_end, good_end);
    FileUtil::IOFile whole{filepath, "r+b"};
    if (!whole.IsGood() || !whole.Resize(good_end)) {
        LOG_ERROR(Render_Vulkan, "Could not cut the shader cache {} back", filepath);
    }
}

bool ShaderDiskCache::CacheFile::SwitchMode(CacheOpMode mode) {
    if (curr_mode == mode) {
        return true;
    }
    if (curr_mode == CacheOpMode::APPEND) {
        append_worker.WaitForRequests();
    }

    switch (mode) {
    case CacheOpMode::READ: {
        next_entry_id = SIZE_MAX; // Force reading entries again
        cached_file_data_start = 0;
        cached_file_data.clear();
        file.Close();
        DropTornTail();
        file = FileUtil::IOFile(filepath, "rb");
        bool is_open = file.IsGood();
        if (is_open) {
            GetTotalEntries();
        }
        curr_mode = mode;
        return is_open;
    }
    case CacheOpMode::APPEND: {
        if (!SwitchMode(CacheOpMode::READ)) {
            curr_mode = mode;
            return false;
        }
        file.Close();
        cached_file_data_start = 0;
        cached_file_data.clear();
        curr_mode = mode;
        if (next_entry_id == SIZE_MAX) {
            // Cannot append if getting total items fails
            return false;
        }

        file = FileUtil::IOFile(filepath, "ab");
        return file.IsGood();
    }
    case CacheOpMode::DELETE: {
        next_entry_id = SIZE_MAX;
        cached_file_data_start = 0;
        cached_file_data.clear();
        file.Close();
        curr_mode = mode;
        return FileUtil::Delete(filepath);
    }
    case CacheOpMode::RECREATE: {
        if (!SwitchMode(CacheOpMode::DELETE)) {
            return false;
        }
        if (!FileUtil::CreateEmptyFile(filepath)) {
            return false;
        }
        return SwitchMode(CacheOpMode::APPEND);
    }
    default:
        UNREACHABLE();
    }
    return false;
}

bool ShaderDiskCache::CacheFile::ReadFromFileCached(void* dst, size_t position, size_t size) {
    if (!dst || position + size > file_size) {
        return false;
    }

    size_t offset = position - cached_file_data_start;
    if (position < cached_file_data_start || offset > cached_file_data.size() ||
        size > cached_file_data.size() - offset) {
        if (size > CacheEntry::MAX_ENTRY_SIZE) {
            return false;
        }

        size_t to_read = std::min<size_t>(CacheEntry::MAX_ENTRY_SIZE, file_size - position);

        cached_file_data_start = position;
        cached_file_data.resize(to_read);

        if (file.ReadAtBytes(cached_file_data.data(), to_read, position) != to_read) {
            return false;
        }

        offset = 0;
    }

    std::memcpy(dst, cached_file_data.data() + offset, size);
    return true;
}


}

namespace New { struct ShaderDiskCache {class CacheFile; static bool ReplaceCache(CacheFile&,std::unique_ptr<CacheFile>&,const std::string&,const std::string&); static bool RecoverCache(const std::string&,const std::string&);
    enum class CacheEntryType : u16 {
        // Common
        FILE_INFO = 0,

        // VS_CACHE
        VS_CONFIG = 1,
        VS_PROGRAM = 2,
        VS_SPIRV = 3,

        // FS_CACHE
        FS_CONFIG = 4,
        FS_SPIRV = 5,

        // GS_CACHE
        GS_CONFIG = 6,
        GS_SPIRV = 7,

        // PL_CACHE
        PL_CONFIG = 8,

        MAX,
    };

    class CacheFile;
    class CacheEntry {
    public:
        static constexpr u32 MAX_ENTRY_SIZE = 4 * 1024 * 1024;

        struct CacheEntryFooter {
            static constexpr u8 ENTRY_VERSION = 0x24;
            union {
                u32 first_word{};

                BitField<0, 8, u32> version;
                BitField<8, 24, u32> entry_id;
            };
            u32 entry_size{};
            u64 reserved{};
        };
        static_assert(sizeof(CacheEntryFooter) == 0x10);

        struct CacheEntryHeader {
            static constexpr u8 ENTRY_VERSION = 0x42;
            u8 entry_version{};
            union {
                u8 flags{};

                BitField<0, 1, u8> zstd_compressed;
                BitField<1, 7, u8> reserved;
            };
            CacheEntryType type{};
            u32 entry_size{};
            u64 id{};

            CacheEntryType Type() const {
                return type;
            }

            u64 Id() const {
                return id;
            }

            bool Valid() {
                constexpr u32 headers_size =
                    sizeof(CacheEntry::CacheEntryHeader) + sizeof(CacheEntry::CacheEntryFooter);

                return entry_version == ENTRY_VERSION && type < CacheEntryType::MAX &&
                       entry_size < CacheEntry::MAX_ENTRY_SIZE && entry_size >= headers_size;
            }
        };
        static_assert(sizeof(CacheEntryHeader) == 0x10);

        bool Valid() const {
            return valid;
        }

        CacheEntryType Type() const {
            return header.Type();
        }

        u64 Id() const {
            return header.Id();
        }

        const std::span<const u8> Data() const {
            return data;
        }

        template <typename T>
        const T* Payload() const {
            if (data.size() != sizeof(T)) {
                return nullptr;
            }

            return reinterpret_cast<const T*>(data.data());
        }

        size_t Position() const {
            return position;
        }

        const CacheEntryHeader& Header() const {
            return header;
        }

    public:
        friend CacheFile;

        CacheEntry() = default;

        CacheEntryHeader header{};

        size_t position = SIZE_MAX;
        bool valid = false;
        std::vector<u8> data{};
    };

    class CacheFile {
    public:
        enum class CacheOpMode {
            NONE = 0,
            READ,
            APPEND,
            DELETE,
            RECREATE,
        };

        CacheFile() = default;
        // Only regenerated files are staged and checked against the bytes submitted.
        explicit CacheFile(const std::string& path) : staging{true}, filepath{path} {}
        ~CacheFile() {
            append_worker.WaitForRequests();
        }

        void SetFilePath(const std::string& path) {
            filepath = path;
        }

        CacheEntry ReadFirst();
        CacheEntry ReadNext(const CacheEntry& previous);

        CacheEntry ReadAt(size_t position);

        std::pair<size_t, CacheEntry::CacheEntryHeader> ReadNextHeader(
            const ShaderDiskCache::CacheEntry::CacheEntryHeader& previous,
            size_t previous_position);

        CacheEntry::CacheEntryHeader ReadAtHeader(size_t position);

        size_t GetTotalEntries();

        template <typename T>
        void Append(CacheEntryType type, u64 id, const T& object, bool compress) {
            static_assert(std::is_trivially_copyable_v<T>);

            auto bytes = std::as_bytes(std::span{&object, 1});
            auto u8_span =
                std::span<const u8>(reinterpret_cast<const u8*>(bytes.data()), bytes.size());
            Append(type, id, u8_span, compress);
        }

        void Append(CacheEntryType type, u64 id, std::span<const u8> data, bool compress);

        bool SwitchMode(CacheOpMode mode);

        bool VerifyReplacement();
        bool CheckEnd(size_t position, size_t length);
        void MarkCorrupt() {
            if (!io_failed && !staging)
                corrupt = true;
        }

    public:
        bool DropTornTail();
        bool Measure();
        // The reader or the sole append worker owns these until WaitForRequests.
        // A mode change must never erase evidence of a failed read or write.
        bool io_failed{};
        bool corrupt{};
        const bool staging{};
        u64 staged_hash{};
        // A view is valid until the next read. CacheEntry owns any retained data.
        std::span<const u8> ReadWindow(size_t position, size_t size);
        void FlushBatch();

        // The single append worker owns the bytes and record count. Producers
        // only publish the number of outstanding records, including this worker.
        std::atomic<size_t> pending_appends{};
        std::vector<u8> batch;
        size_t batch_entries{};
        static constexpr size_t BATCH_BYTES = 64 * 1024;
        static constexpr size_t BATCH_ENTRIES = 4;

        CacheOpMode curr_mode = CacheOpMode::NONE;
        std::string filepath;
        FileUtil::IOFile file{};
        size_t file_size{};
        size_t cached_file_data_start{};
        std::vector<u8> cached_file_data;
        std::atomic<size_t> next_entry_id = SIZE_MAX;
        Common::ThreadWorker append_worker{1, "Disk Shader Cache Append Worker"};
    };

};
ShaderDiskCache::CacheEntry ShaderDiskCache::CacheFile::ReadFirst() {
    return ReadAt(0);
}

ShaderDiskCache::CacheEntry ShaderDiskCache::CacheFile::ReadNext(const CacheEntry& previous) {
    if (!previous.valid)
        return CacheEntry();

    return ReadAt(previous.position + previous.header.entry_size);
}

std::pair<size_t, ShaderDiskCache::CacheEntry::CacheEntryHeader>
ShaderDiskCache::CacheFile::ReadNextHeader(
    const ShaderDiskCache::CacheEntry::CacheEntryHeader& previous, size_t previous_position) {

    size_t new_pos = previous_position + previous.entry_size;

    return {new_pos, ReadAtHeader(new_pos)};
}

ShaderDiskCache::CacheEntry::CacheEntryHeader ShaderDiskCache::CacheFile::ReadAtHeader(
    size_t position) {

    CacheEntry::CacheEntryHeader header{};
    const auto bytes = ReadWindow(position, sizeof(header));
    if (bytes.size() == sizeof(header)) {
        std::memcpy(&header, bytes.data(), sizeof(header));
    }
    return header;
}

ShaderDiskCache::CacheEntry ShaderDiskCache::CacheFile::ReadAt(size_t position) {
    CacheEntry res{};
    res.position = position;

    constexpr u32 headers_size =
        sizeof(CacheEntry::CacheEntryHeader) + sizeof(CacheEntry::CacheEntryFooter);

    res.header = ReadAtHeader(position);

    if (!res.header.Valid() || position > file_size ||
        res.header.entry_size > file_size - position) {
        return res;
    }
    const size_t size = res.header.entry_size - headers_size;
    const auto payload = ReadWindow(position + sizeof(CacheEntry::CacheEntryHeader), size);
    if (payload.empty()) {
        return res;
    }
    if (res.header.zstd_compressed) {
        // Decompress directly from the read window. No temporary payload copy.
        const auto expected = Common::Compression::GetDecompressedSize(payload);
        if (expected == 0 || expected >= CacheEntry::MAX_ENTRY_SIZE) {
            return res;
        }
        res.data = Common::Compression::DecompressDataZSTD(payload);
        res.valid = res.data.size() == expected;
    } else {
        res.data.assign(payload.begin(), payload.end());
        res.valid = true;
    }
    return res;
}

size_t ShaderDiskCache::CacheFile::GetTotalEntries() {
    if (!file.IsGood()) {
        next_entry_id = SIZE_MAX;
        file_size = 0;
        return next_entry_id;
    }

    if (next_entry_id != SIZE_MAX) {
        return next_entry_id;
    }

    if (!Measure()) {
        io_failed = true;
        return SIZE_MAX;
    }
    if (file_size == 0) {
        next_entry_id = 0;
        return next_entry_id;
    }

    CacheEntry::CacheEntryFooter footer{};

    if (file_size < sizeof(footer) + sizeof(CacheEntry::CacheEntryHeader)) {
        return SIZE_MAX;
    }
    if (file.ReadAtArray(&footer, 1, file_size - sizeof(footer)) != sizeof(footer)) {
        io_failed = true;
        return SIZE_MAX;
    }
    if (footer.version == CacheEntry::CacheEntryFooter::ENTRY_VERSION) {
        next_entry_id = footer.entry_id + 1;
    } else {
        file_size = 0;
        return SIZE_MAX;
    }

    return next_entry_id;
}

void ShaderDiskCache::CacheFile::FlushBatch() {
    if (batch.empty()) {
        return;
    }
    if (file.WriteBytes(batch.data(), batch.size()) != batch.size() || !file.IsGood() ||
        !file.Flush()) {
        // Leave a short write at EOF for DropTornTail. Never append behind it.
        io_failed = true;
        next_entry_id = SIZE_MAX;
        LOG_ERROR(Render_Vulkan, "Shader cache write failed, suspending appends for this file");
    }
    batch.clear();
    batch_entries = 0;
    if (batch.capacity() > 2 * BATCH_BYTES) {
        std::vector<u8>{}.swap(batch);
    }
}

void ShaderDiskCache::CacheFile::Append(CacheEntryType type, u64 id, std::span<const u8> data,
                                        bool compress) {
    if (curr_mode != CacheOpMode::APPEND) {
        return;
    }

    std::vector<u8> copy_data(data.begin(), data.end());
    pending_appends.fetch_add(1, std::memory_order_relaxed);
    append_worker.QueueWork([this, type, id, compress, data = std::move(copy_data)]() {
        if (next_entry_id == SIZE_MAX || !file.IsGood()) {
            io_failed = true;
            pending_appends.fetch_sub(1, std::memory_order_relaxed);
            return;
        }

        std::span<const u8> data_final;
        std::vector<u8> data_compress;

        CacheEntry::CacheEntryHeader header{};
        CacheEntry::CacheEntryFooter footer{};

        constexpr u32 headers_size =
            sizeof(CacheEntry::CacheEntryHeader) + sizeof(CacheEntry::CacheEntryFooter);

        if (compress) {
            data_compress = Common::Compression::CompressDataZSTDDefault(data);
            data_final = data_compress.empty() ? std::span<const u8>{data}
                                               : std::span<const u8>{data_compress};
            header.zstd_compressed.Assign(!data_compress.empty());
        } else {
            data_final = data;
        }
        if (batch.size() + headers_size + data_final.size() > BATCH_BYTES) {
            FlushBatch();
            if (next_entry_id == SIZE_MAX) {
                pending_appends.fetch_sub(1, std::memory_order_relaxed);
                return;
            }
        }
        header.entry_version = CacheEntry::CacheEntryHeader::ENTRY_VERSION;
        footer.version.Assign(CacheEntry::CacheEntryFooter::ENTRY_VERSION);
        header.entry_size = footer.entry_size = data_final.size() + headers_size;
        footer.entry_id.Assign(next_entry_id++);

        header.type = type;
        header.id = id;

        const size_t start = batch.size();
        batch.resize(start + header.entry_size);
        auto* out = batch.data() + start;
        std::memcpy(out, &header, sizeof(header));
        std::memcpy(out + sizeof(header), data_final.data(), data_final.size());
        std::memcpy(out + sizeof(header) + data_final.size(), &footer, sizeof(footer));
        if (staging) {
            staged_hash = Common::HashCombine(staged_hash, Common::ComputeHash64(out, header.entry_size));
        }
        ++batch_entries;

        // Only combine work already queued. A lone record never waits for a timer.
        const bool last = pending_appends.fetch_sub(1, std::memory_order_relaxed) == 1;
        if (last || type == CacheEntryType::FILE_INFO || batch_entries >= BATCH_ENTRIES ||
            batch.size() >= BATCH_BYTES) {
            FlushBatch();
        }
    });
}

bool ShaderDiskCache::CacheFile::Measure() {
    // GetSize returns zero on a seek error. Never treat that as an empty cache.
    if (!file.Seek(0, SEEK_END)) {
        return false;
    }
    const u64 size = file.Tell();
    if (size >= SIZE_MAX) {
        return false;
    }
    file_size = static_cast<size_t>(size);
    return true;
}

// The normal loader already walks the entries. Comparing the final offset detects a
// plausible but incorrect footer count without a second scan of a healthy cache.
bool ShaderDiskCache::CacheFile::CheckEnd(size_t position, size_t length) {
    if (position <= file_size && length == file_size - position)
        return true;
    MarkCorrupt();
    return false;
}

bool ShaderDiskCache::CacheFile::DropTornTail() {
    using Header = CacheEntry::CacheEntryHeader;
    using Footer = CacheEntry::CacheEntryFooter;
    constexpr size_t overhead = sizeof(Header) + sizeof(Footer);
    if (!Measure()) {
        return false;
    }
    const size_t size = file_size;
    if (size < overhead) {
        return true;
    }
    Footer last{};
    if (file.ReadAtArray(&last, 1, size - sizeof(last)) != sizeof(last)) {
        return false;
    }
    if (last.version == Footer::ENTRY_VERSION && last.entry_size >= overhead &&
        last.entry_size <= size) {
        Header tail{};
        if (file.ReadAtArray(&tail, 1, size - last.entry_size) != sizeof(tail)) {
            return false;
        }
        if (tail.Valid() && tail.entry_size == last.entry_size) {
            return true;
        }
    }

    // Only a record crossing the physical EOF or a partial header proves a torn
    // append. A short pread or an inconsistent complete record proves no such thing.
    // Do not classify a transient short read as corruption. On a contradictory
    // complete record, confirm the bytes and file size before allowing isolation.
    const auto confirm = [&](const auto& value, size_t pos) {
        auto again = value;
        if (file.ReadAtArray(&again, 1, pos) == sizeof(value) &&
            std::memcmp(&again, &value, sizeof(value)) == 0 && Measure() && file_size == size) {
            MarkCorrupt();
        }
        return false;
    };
    size_t good_end = 0;
    size_t count = 0;
    while (size - good_end >= sizeof(Header)) {
        Header header{};
        if (file.ReadAtArray(&header, 1, good_end) != sizeof(header)) {
            return false;
        }
        if (!header.Valid()) {
            return confirm(header, good_end);
        }
        if (header.entry_size > size - good_end) {
            break;
        }
        Footer footer{};
        const size_t end = good_end + header.entry_size;
        if (file.ReadAtArray(&footer, 1, end - sizeof(footer)) != sizeof(footer)) {
            return false;
        }
        if (footer.version != Footer::ENTRY_VERSION || footer.entry_size != header.entry_size ||
            footer.entry_id != count) {
            return confirm(footer, end - sizeof(footer));
        }
        ++count;
        good_end = end;
    }
    if (good_end == 0 || good_end == size) {
        return true;
    }
    if (!file.Close()) {
        return false;
    }
    file = FileUtil::IOFile(filepath, "r+b");
    if (!file.IsGood() || !Measure() || file_size != size || !file.Resize(good_end) ||
        !file.Sync() || !file.Close()) {
        return false;
    }
    LOG_WARNING(Render_Vulkan, "Shader cache {}: removed {} unfinished bytes", filepath,
                size - good_end);
    file = FileUtil::IOFile(filepath, "rb");
    return file.IsGood();
}

bool ShaderDiskCache::CacheFile::VerifyReplacement() {
    append_worker.WaitForRequests();
    const size_t expected = next_entry_id;
    if (!staging || curr_mode != CacheOpMode::APPEND || io_failed || expected == SIZE_MAX ||
        expected == 0 || pending_appends != 0 || !batch.empty() || !file.Sync() || !file.Close()) {
        return false;
    }
    // Inspect the exact file we will commit without attempting tail repair.
    curr_mode = CacheOpMode::NONE;
    file = FileUtil::IOFile(filepath, "rb");
    if (!file.IsGood() || !Measure()) {
        return false;
    }
    size_t offset = 0;
    u64 hash = 0;
    for (size_t i = 0; i < expected; ++i) {
        auto header = ReadAtHeader(offset);
        if (!header.Valid() || (i == 0) != (header.type == CacheEntryType::FILE_INFO)) {
            return false;
        }
        const auto bytes = ReadWindow(offset, header.entry_size);
        if (bytes.empty()) {
            return false;
        }
        CacheEntry::CacheEntryFooter footer{};
        std::memcpy(&footer, bytes.data() + bytes.size() - sizeof(footer), sizeof(footer));
        if (footer.version != CacheEntry::CacheEntryFooter::ENTRY_VERSION ||
            footer.entry_size != header.entry_size || footer.entry_id != i) {
            return false;
        }
        hash = Common::HashCombine(hash, Common::ComputeHash64(bytes.data(), bytes.size()));
        offset += bytes.size();
    }
    return !io_failed && offset == file_size && hash == staged_hash && file.Close();
}

bool ShaderDiskCache::CacheFile::SwitchMode(CacheOpMode mode) {
    if (curr_mode == mode) {
        return true;
    }
    if (curr_mode == CacheOpMode::APPEND) {
        append_worker.WaitForRequests();
    }
    if (mode == CacheOpMode::NONE) {
        if (curr_mode == CacheOpMode::READ || curr_mode == CacheOpMode::APPEND) {
            if (!file.Close()) {
                io_failed = true;
            }
        }
        curr_mode = mode;
        next_entry_id = SIZE_MAX;
        std::vector<u8>{}.swap(cached_file_data);
        return !io_failed;
    }
    // An unsuccessful read must not turn into a delete/recreate in Init().
    if (io_failed && !(staging && mode == CacheOpMode::DELETE)) {
        return false;
    }
    switch (mode) {
    case CacheOpMode::READ: {
        next_entry_id = SIZE_MAX;
        cached_file_data_start = 0;
        cached_file_data.clear();
        if (curr_mode == CacheOpMode::APPEND && !file.Close()) {
            io_failed = true;
            return false;
        }
        curr_mode = CacheOpMode::NONE;
        file = FileUtil::IOFile(filepath, "rb");
        if (!file.IsGood()) {
            io_failed = FileUtil::Exists(filepath);
            return false;
        }
        if (!DropTornTail()) {
            io_failed = !corrupt;
            LOG_WARNING(Render_Vulkan, "Shader cache read uncertain, preserving {}", filepath);
            return false;
        }
        GetTotalEntries();
        if (io_failed) {
            return false;
        }
        curr_mode = mode;
        return true;
    }
    case CacheOpMode::APPEND: {
        if (!SwitchMode(CacheOpMode::READ) || next_entry_id == SIZE_MAX || !file.Close()) {
            io_failed = true;
            curr_mode = CacheOpMode::NONE;
            return false;
        }
        cached_file_data_start = 0;
        std::vector<u8>{}.swap(cached_file_data);
        file = FileUtil::IOFile(filepath, "ab");
        if (!file.IsGood()) {
            io_failed = true;
            curr_mode = CacheOpMode::NONE;
            return false;
        }
        curr_mode = mode;
        return true;
    }
    case CacheOpMode::DELETE: {
        next_entry_id = SIZE_MAX;
        cached_file_data_start = 0;
        std::vector<u8>{}.swap(cached_file_data);
        file.Close();
        curr_mode = mode;
        return FileUtil::Delete(filepath);
    }
    case CacheOpMode::RECREATE: {
        if (corrupt) {
            // Keep one diagnostic copy. If the file changed or a provider refuses
            // the rename, leave the primary intact and use in-memory shaders.
            const auto original_size = file_size;
            if (!Measure() || file_size != original_size || !file.Close() ||
                !FileUtil::Rename(filepath, filepath + ".bad")) {
                io_failed = true;
                return false;
            }
            LOG_WARNING(Render_Vulkan, "Isolated damaged shader cache {}", filepath);
            curr_mode = CacheOpMode::NONE;
            corrupt = false;
        }
        if (!SwitchMode(CacheOpMode::DELETE)) {
            return false;
        }
        if (!FileUtil::CreateEmptyFile(filepath)) {
            return false;
        }
        return SwitchMode(CacheOpMode::APPEND);
    }
    default:
        UNREACHABLE();
    }
    return false;
}

std::span<const u8> ShaderDiskCache::CacheFile::ReadWindow(size_t position, size_t size) {
    if (size == 0 || size > CacheEntry::MAX_ENTRY_SIZE || position > file_size ||
        size > file_size - position) {
        return {};
    }
    size_t offset = position - cached_file_data_start;
    if (position < cached_file_data_start || offset > cached_file_data.size() ||
        size > cached_file_data.size() - offset) {
        const size_t to_read = std::min<size_t>(CacheEntry::MAX_ENTRY_SIZE, file_size - position);
        cached_file_data.resize(to_read);
        if (file.ReadAtBytes(cached_file_data.data(), to_read, position) != to_read) {
            io_failed = true;
            cached_file_data.clear();
            return {};
        }
        cached_file_data_start = position;
        offset = 0;
    }
    return {cached_file_data.data() + offset, size};
}

}

using namespace FileUtil;
using O=Old::ShaderDiskCache;
using N=New::ShaderDiskCache;
using M=N::CacheFile::CacheOpMode;
using T=N::CacheEntryType;
std::vector<std::vector<u8>> inputs;
template<typename Cache>void make(){
 f.clear();flushes=writes=0;
 typename Cache::CacheFile c;
 using Mode=typename Cache::CacheFile::CacheOpMode;
 using Type=typename Cache::CacheEntryType;
 assert(c.SwitchMode(Mode::APPEND));
 for(size_t i=0;i<inputs.size();++i)c.Append(i?Type::FS_SPIRV:Type::FILE_INFO,i,std::span<const u8>(inputs[i]),i>0);
}
template<typename Cache>void readback(){
 typename Cache::CacheFile c;
 using Mode=typename Cache::CacheFile::CacheOpMode;
 assert(c.SwitchMode(Mode::READ));assert(c.GetTotalEntries()==inputs.size());
 auto r=c.ReadFirst();
 for(size_t i=0;i<inputs.size();++i){
  assert(r.Valid()&&r.Id()==i&&std::ranges::equal(r.Data(),inputs[i]));
  if(i+1<inputs.size())r=c.ReadNext(r);
 }
 assert(!c.ReadAt(SIZE_MAX).Valid());
}
void regression(){
 std::mt19937 gen(137);
 for(size_t i=0;i<=512;i++){std::vector<u8> d(64+i%100);for(auto &x:d)x=(u8)gen();inputs.push_back(d);}
 make<O>();auto old=f;int prev=writes; readback<N>();make<N>();assert(old==f);readback<O>();readback<N>();
 assert(prev==513&&writes==129&&flushes==129);std::cout<<"Queued test: "<<prev<<" -> "<<writes<<" writes, byte-identical, cross-read OK\n";
 size_t checked=0;
 for(size_t i=old.size()-3000;i<old.size();i++){
  f.assign(old.begin(),old.begin()+i);
  size_t n=0,offset=0;
  while(offset+32<=i){O::CacheEntry::CacheEntryHeader h;memcpy(&h,f.data()+offset,sizeof(h));if(offset+h.entry_size>i)break;offset+=h.entry_size;++n;}
  N::CacheFile c;assert(c.SwitchMode(M::READ));assert(f.size()==offset);assert(c.GetTotalEntries()==n);++checked;
 }
 std::cout<<checked<<" torn suffixes recovered\n";
 f=old;{
  N::CacheFile c;assert(c.SwitchMode(M::APPEND));short_write=true;writes=0;
  for(int i=0;i<65;++i)c.Append(T::VS_CONFIG,i,std::span<const u8>(inputs[0]),false);
  c.append_worker.WaitForRequests();assert(c.pending_appends==0&&writes==1);short_write=false;
  assert(!c.SwitchMode(M::READ));N::CacheFile reopened;assert(reopened.SwitchMode(M::READ));assert(reopened.GetTotalEntries()==515);
 }
 f=old;{
  N::CacheFile c;assert(c.SwitchMode(M::APPEND));flush_error=true;writes=0;
  for(int i=0;i<34;++i)c.Append(T::VS_CONFIG,i,std::span<const u8>(inputs[0]),false);
  c.append_worker.WaitForRequests();assert(writes==1);flush_error=false;
 }
 f=old;{
  N::CacheFile c;assert(c.SwitchMode(M::READ));{N::CacheFile x;assert(x.SwitchMode(M::READ));short_read=true;assert(!x.ReadFirst().Valid());short_read=false;assert(!x.SwitchMode(M::RECREATE));assert(f==old);}
  auto record=c.ReadFirst();assert(record.Valid());assert(c.cached_file_data.capacity()>0);
  assert(c.SwitchMode(M::APPEND));assert(!c.cached_file_data.capacity());
  writes=0;c.Append(T::VS_CONFIG,123,std::span<const u8>(inputs[0]),true);c.append_worker.WaitForRequests();assert(writes==1);
 }
 f=old;{
  N::CacheFile c;assert(c.SwitchMode(M::READ));auto r=c.ReadFirst();auto z=c.ReadNext(r);
  f[z.Position()+z.Header().entry_size-17]^=1;
  N::CacheFile check;assert(check.SwitchMode(M::READ));assert(!check.ReadAt(z.Position()).Valid());
 }
 for(int i=0;i<54;++i){std::vector<u8> d(91000);for(auto &x:d)x=(u8)gen();inputs.push_back(std::move(d));}
 make<O>();old=f;make<N>();assert(f==old);readback<N>();readback<O>();assert(f.size()>4194304);
 std::cout<<"Short I/O, failed flush, damaged zstd, lone write and >4 MiB boundary passed\n";
 f.clear();{
  N::CacheFile c;assert(c.SwitchMode(M::APPEND));std::atomic_bool done=false;
  std::thread consumer([&]{while(!done){if(!c.append_worker.RunOne())std::this_thread::yield();} c.append_worker.WaitForRequests();});
  std::vector<std::thread> producers;
  for(int t=0;t<4;t++)producers.emplace_back([&,t]{for(int i=0;i<1000;i++)c.Append(T::FS_CONFIG,t*1000+i,std::span<const u8>(inputs[t]),true);});
  for(auto &t:producers)t.join();done=true;consumer.join();assert(c.pending_appends==0);assert(c.batch.empty());
  assert(c.SwitchMode(M::READ));assert(c.GetTotalEntries()==4000);
  auto r=c.ReadFirst();std::vector<int> seen(4000);
  for(int i=0;i<4000;i++){assert(r.Valid()&&r.Id()<4000);assert(!seen[r.Id()]++);assert(std::ranges::equal(r.Data(),inputs[r.Id()/1000]));if(i<3999)r=c.ReadNext(r);}
 }
 std::cout<<"Concurrent producers: 4000 unique records, no gaps or duplicates\n";
}

namespace New {
bool ShaderDiskCache::ReplaceCache(CacheFile& old_file, std::unique_ptr<CacheFile>& new_file,
                                   const std::string& new_path, const std::string& path) {
    const bool verified = new_file->VerifyReplacement();
    new_file.reset();
    if (!verified || !old_file.SwitchMode(CacheFile::CacheOpMode::NONE)) {
        FileUtil::Delete(new_path);
        LOG_WARNING(Render_Vulkan, "Shader cache replacement rejected, preserving {}", path);
        return false;
    }
    if (FileUtil::CanAtomicRename()) {
        if (!FileUtil::Rename(new_path, path)) {
            return false;
        }
        FileUtil::SyncDirectory(std::string(FileUtil::GetParentPath(path)));
        return true;
    }

    // Android document providers may not support replacing an existing file.
    const std::string backup = path + ".bak";
    // At this point both the source and its replacement have been read.
    if ((FileUtil::Exists(backup) && !FileUtil::Delete(backup)) ||
        !FileUtil::Rename(path, backup)) {
        return false;
    }
    if (!FileUtil::Rename(new_path, path) || !FileUtil::Exists(path)) {
        if (!FileUtil::Exists(path) && !FileUtil::Rename(backup, path)) {
            LOG_WARNING(Render_Vulkan, "Shader cache backup retained at {}", backup);
        }
        return false;
    }
    FileUtil::Delete(backup);
    return true;
}

bool ShaderDiskCache::RecoverCache(const std::string& new_path, const std::string& path) {
    const std::string backup = path + ".bak";
    if (FileUtil::Exists(path)) {
        if (FileUtil::Exists(backup)) {
            // An interrupted commit may leave both names. Keep the backup until
            // the primary has been read successfully.
            LOG_INFO(Render_Vulkan, "Shader cache backup present at {}", backup);
        }
        return true;
    }
    if (FileUtil::Exists(backup)) {
        return FileUtil::Rename(backup, path);
    }
    // Older versions could be interrupted between delete and rename.
    return !FileUtil::Exists(new_path) || FileUtil::Rename(new_path, path);
}


}

void extra(){
 std::vector<u8> data(64,42);
 f.clear();
 {
  N::CacheFile c;assert(c.SwitchMode(M::APPEND));
  for(int i=0;i<21;i++)c.Append(i?T::FS_CONFIG:T::FILE_INFO,i,std::span<const u8>(data),false);
  for(int i=0;i<21;i++){assert(c.append_worker.RunOne());assert(i+1-f.size()/96<=3);}
 }
 const auto fresh=f;
 assert(f.size()==96*21);
 for(int fault=0; fault<4; ++fault) {
  files["main"]=fresh;
  files["main"][fresh.size()-(fault==1?15:16)]=fault==1?2:0;
  const auto damaged=files["main"];
  N::CacheFile cache; cache.SetFilePath("main");
  if(fault==1){
   assert(cache.SwitchMode(M::READ) && cache.GetTotalEntries()==3);
   assert(!cache.CheckEnd(2*96,96));
  }else assert(!cache.SwitchMode(M::READ));
  if(fault==2 || fault==3){
   if(fault==2) fail_renames={renames+1};
   else files["main"].push_back(42);
   assert(!cache.SwitchMode(M::RECREATE));
   assert(files["main"].size()==fresh.size()+(fault==3));
   fail_renames.clear();
   continue;
  }
  assert(cache.SwitchMode(M::RECREATE));
  assert(files.at("main.bad")==damaged);
  cache.Append(T::FILE_INFO,0,std::span<const u8>(data),false);
  cache.Append(T::FS_CONFIG,999,std::span<const u8>(data),false);
  assert(cache.SwitchMode(M::READ));
  assert(cache.GetTotalEntries()==2 && cache.CheckEnd(96,96));
  assert(cache.ReadNext(cache.ReadFirst()).Id()==999);
 }
 std::cout<<"PASS footer isolation, count mismatch, new writes, failed rename and size change\n";
 for(int mode=0;mode<3;++mode){
  f=fresh;
  if(mode==0){fault_a=20*96;fault_b=5*96;}
  if(mode==1){f.pop_back();fault_b=96*5;}
  if(mode==2)seek_error=true;
  auto before=f;N::CacheFile c;assert(!c.SwitchMode(M::READ));
  assert(!c.SwitchMode(M::RECREATE));assert(f==before);
  fault_a=fault_b=SIZE_MAX;seek_error=false;
 }
 f=fresh;
 std::cout<<"Cache fault tests: 21/21 retained, scan fault/seek failure/uncertain I/O preserved; <=3 pending completed entries\n";
 for(int method=0;method<2;++method)for(int mode=0;mode<11;++mode){
  if(method==0&&(mode==7||mode==8))continue;
  atomic_fs=method==0;renames=0;fail_renames.clear();
  files["old"]=fresh;files.erase("old.bak");files.erase("tmp");
  N::CacheFile old;old.SetFilePath("old");assert(old.SwitchMode(M::READ));
  auto tmp=std::make_unique<N::CacheFile>("tmp");assert(tmp->SwitchMode(M::RECREATE));
  tmp->Append(T::FILE_INFO,0,std::span<const u8>(data),false);tmp->append_worker.WaitForRequests();
  short_write=mode==1;flush_error=mode==2;
  for(int i=1;i<=32;i++)tmp->Append(T::FS_CONFIG,i,std::span<const u8>(data),false);
  tmp->append_worker.WaitForRequests();short_write=flush_error=false;
  sync_error=mode==3;
  if(mode==4)files["tmp"][50]^=1;
  if(mode==5)files["tmp"].pop_back();
  if(mode==6)fail_renames={1};
  if(mode==7)fail_renames={2};
  if(mode==8)fail_renames={2,3};
  if(mode==9)short_read=true;
  if(mode==10)files["tmp"].push_back(0);
  bool ok=N::ReplaceCache(old,tmp,"tmp","old");
  short_read=sync_error=false;
  assert(ok==(mode==0));
  if(ok){assert(old.SwitchMode(M::APPEND));assert(old.GetTotalEntries()==33);assert(!Exists("old.bak"));}
  else {
   if(mode==8){assert(!Exists("old"));assert(files.at("old.bak")==fresh);fail_renames.clear();assert(N::RecoverCache("tmp","old"));}
   assert(files.at("old")==fresh);
  }
 }
 std::cout<<"20 replacement cases passed: atomic, backup, rollback, restart, short writes, sync, corruption, rename faults\n";
 // A regenerated cache needs more than one read window, and the next append
 // must land after the last verified entry with the correct sequence number.
 atomic_fs=true;fail_renames.clear();
 N::CacheFile primary;primary.SetFilePath("old");assert(primary.SwitchMode(M::READ));
 auto large=std::make_unique<N::CacheFile>("tmp");assert(large->SwitchMode(M::RECREATE));
 large->Append(T::FILE_INFO,0,std::span<const u8>(data),false);
 for(size_t j=513;j<inputs.size();++j)large->Append(T::FS_SPIRV,j,std::span<const u8>(inputs[j]),true);
 assert(N::ReplaceCache(primary,large,"tmp","old"));assert(files.at("old").size()>4194304);
 assert(primary.SwitchMode(M::APPEND));primary.Append(T::FS_CONFIG,123,std::span<const u8>(data),false);
 assert(primary.SwitchMode(M::READ));assert(primary.GetTotalEntries()==56);
 auto cur=primary.ReadFirst();assert(cur.Valid());
 for(size_t j=513;j<inputs.size();++j){cur=primary.ReadNext(cur);assert(cur.Valid()&&cur.Id()==j&&std::ranges::equal(cur.Data(),inputs[j]));}
 cur=primary.ReadNext(cur);assert(cur.Valid()&&cur.Id()==123);
 std::cout<<"Verified >4 MiB staged replacement, continued append and readback passed\n";
}
int main(){regression();extra();}
