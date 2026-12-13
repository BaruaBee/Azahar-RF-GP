// Licensed under GPLv3 or any later version. See LICENSE.txt.
#pragma once

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <string>
#include <unordered_set>
#include <vector>
#ifdef _WIN32
#include <io.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif
#include "common/file_util.h"
#if defined(ANDROID) && !defined(HAVE_LIBRETRO_VFS)
#include "common/android_utils.h"
#endif

namespace Service::AM {

// One writer under the Android title lock. The manifest is private to the app and
// user directory. Its name is the durable decision: stage / swap / done.
class InstallTransaction {
    struct Entry {
        std::string path;
        char kind; // O: replaces existing file, N: new, R: retire only after success.
    };
    std::vector<Entry> entries;
    std::unordered_set<std::string> targets;
    std::unordered_set<std::string> claimed;
    std::string journal;
    std::string backup_token;
    bool active{};
    bool conflict{};
    bool preserve{};
    const char* commit_error{};

    bool FailCommit(const char* reason) {
        commit_error = reason;
        return false;
    }

    // Unique per WorkManager request and item. Keep old files outside the
    // recognized .app/.tmd/.tik names, including retired content IDs.
    static std::string Original(const std::string& path, std::string token) {
        std::replace(token.begin(), token.end(), ':', '-');
        return path + ".gp-" + token + ".bak";
    }

    static bool Archive(const std::string& source, const std::string& destination) {
        const auto from = Stat(source);
        const auto to = Stat(destination);
        if (from == State::Missing && to == State::File) return SyncParent(destination);
        return from == State::File && to == State::Missing &&
               FileUtil::Rename(source, destination) && SyncParent(destination);
    }

    static bool Valid(const std::string& p) {
        if (p.empty() || p.size() > 4096 || p.front() == '!' ||
            p.find("..") != std::string::npos || p.find_first_of("\r\n\\") != std::string::npos ||
            p.find('\0') != std::string::npos) {
            return false;
        }
        const auto split = p.rfind('/');
        if (split == std::string::npos) return false;
        auto dir = p.substr(0, split + 1);
        auto name = p.substr(split + 1);
        const auto hex = [](const std::string& s) {
            return s.find_first_not_of("0123456789abcdefABCDEF") == std::string::npos;
        };
        if (dir.ends_with("dbs/ticket.db/")) {
            return name.size() == 37 && name[16] == '.' && name.ends_with(".tik") &&
                   hex(name.substr(0, 16)) && hex(name.substr(17, 16));
        }
        return (dir.ends_with("/content/") || dir.ends_with("/content/00000000/")) &&
               name.size() == 12 && hex(name.substr(0, 8)) &&
               (name.ends_with(".app") || name.ends_with(".tmd"));
    }

    enum class State { Missing, File, Error };
    static State Stat(const std::string& path) {
        std::string native = path;
#if defined(ANDROID) && !defined(HAVE_LIBRETRO_VFS)
        if (!AndroidUtils::CanUseRawFS()) {
            return FileUtil::Exists(path) ? State::File : State::Missing;
        }
        native = AndroidUtils::TranslateFilePath(path);
        if (native.empty()) return State::Error;
#endif
        std::error_code ec;
        const auto status = std::filesystem::symlink_status(native, ec);
        if (ec == std::errc::no_such_file_or_directory) return State::Missing;
        if (ec) return State::Error;
        if (!std::filesystem::exists(status)) return State::Missing;
        return std::filesystem::is_regular_file(status) ? State::File : State::Error;
    }

    static bool Remove(const std::string& path) {
        const auto state = Stat(path);
        return state == State::Missing || (state == State::File && FileUtil::Delete(path));
    }

    static bool SyncParent(const std::string& path) {
        return FileUtil::SyncDirectory(path.substr(0, path.rfind('/')));
    }

    static bool SyncJournal(const std::string& path) {
#ifdef _WIN32
        return true;
#else
        int fd = ::open(path.substr(0, path.rfind('/')).c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        if (fd < 0) return false;
        int rc;
        do {
            rc = ::fsync(fd);
        } while (rc && errno == EINTR);
        ::close(fd);
        return rc == 0;
#endif
    }

    static bool MoveLog(const std::string& src, const std::string& dst) {
        return std::rename(src.c_str(), dst.c_str()) == 0 && SyncJournal(dst);
    }

    // Detect torn records before interpreting any path. The journal is never read
    // from the selected document tree or supplied by a CIA.
    static std::string Checksum(const std::string& data) {
        std::uint64_t hash = 14695981039346656037ULL;
        for (unsigned char c : data) hash = (hash ^ c) * 1099511628211ULL;
        return std::to_string(hash);
    }

    static bool Publish(const std::string& destination, const std::string& data) {
        if (data.size() > MaxJournal) return false;
        const auto tmp = destination + ".tmp";
        auto* file = std::fopen(tmp.c_str(), "wb");
        if (!file) return false;
        bool ok = std::fwrite(data.data(), 1, data.size(), file) == data.size() &&
                  std::fflush(file) == 0;
#ifdef _WIN32
        ok = ok && _commit(_fileno(file)) == 0;
#else
        ok = ok && ::fsync(fileno(file)) == 0;
#endif
        if (std::fclose(file) != 0 || !ok) return false;
#ifdef _WIN32
        if (destination.ends_with(".receipt")) std::remove(destination.c_str());
#endif
        return MoveLog(tmp, destination);
    }

    static bool ValidToken(const std::string& token) {
        return !token.empty() && token.size() <= 80 &&
               token.find_first_not_of("0123456789abcdef-:") == std::string::npos;
    }

    bool Save(const std::string& token) {
        if (!ValidToken(token)) return false;
        std::string data = (preserve ? "+" : "") + token + '\n';
        for (const auto& e : entries) data += e.kind + e.path + '\n';
        data += Checksum(data);
        return Publish(journal + ".stage", data);
    }

    static constexpr std::size_t MaxJournal = 32 * 1024 * 1024;
    static bool Load(const std::string& path, std::vector<Entry>& out, std::string& token,
                     bool* preserve_originals = nullptr) {
        std::error_code ec;
        const auto length = std::filesystem::file_size(path, ec);
        if (ec || !length || length > MaxJournal) return false;
        std::string data(length, '\0');
        auto* file = std::fopen(path.c_str(), "rb");
        if (!file) return false;
        const auto bytes = std::fread(data.data(), 1, length, file);
        if (std::fclose(file) != 0 || bytes != length) return false;
        const auto last = data.rfind('\n');
        if (last == std::string::npos || Checksum(data.substr(0, last + 1)) != data.substr(last + 1))
            return false;
        std::unordered_set<std::string> seen;
        token = data.substr(0, data.find('\n'));
        const auto entries_start = token.size() + 1;
        const bool keep = token.starts_with('+');
        if (keep) token.erase(0, 1);
        if (!ValidToken(token)) return false;
        if (preserve_originals) *preserve_originals = keep;
        for (std::size_t i = entries_start; i <= last;) {
            const auto end = data.find('\n', i);
            auto p = data.substr(i + 1, end - i - 1);
            if ((data[i] != 'O' && data[i] != 'N' && data[i] != 'R') ||
                !Valid(p) || !seen.insert(p).second) return false;
            out.push_back({std::move(p), data[i]});
            i = end + 1;
        }
        return !out.empty();
    }

public:
    static bool Pending(const std::string& base) {
        if (base.empty()) return true;
        for (auto suffix : {".stage", ".swap", ".done"}) {
            std::error_code ec;
            if (std::filesystem::exists(base + suffix, ec) || ec) return true;
        }
        return false;
    }

    // Only isolate a single, intact user-title transaction. Older manifests
    // already contain both the ticket ID and the full content destinations.
    static std::uint64_t PendingTitle(const std::string& base) {
        if (base.empty()) return 0;
        std::string phase;
        for (auto suffix : {".stage", ".swap", ".done"}) {
            std::error_code ec;
            if (std::filesystem::exists(base + suffix, ec)) {
                if (!phase.empty()) return 0;
                phase = suffix;
            }
            if (ec) return 0;
        }
        std::vector<Entry> log;
        std::string token;
        if (phase.empty() || !Load(base + phase, log, token) || log.size() < 2 ||
            !log.front().path.ends_with(".tik") || log.front().kind == 'R')
            return 0;
        const auto parse = [](const char* begin, int count) -> std::uint64_t {
            std::uint64_t result{};
            auto [end, error] = std::from_chars(begin, begin + count, result, 16);
            return error == std::errc{} && end == begin + count ? result : 0;
        };
        const auto& ticket = log.front().path;
        const auto id = parse(ticket.data() + ticket.rfind('/') + 1, 16);
        const auto category = id >> 32;
        if (category != 0x00040000 && category != 0x0004000e && category != 0x0004008c)
            return 0;
        bool metadata = false;
        for (size_t i = 1; i < log.size(); ++i) {
            const auto& path = log[i].path;
            if (path.ends_with(".tmd")) {
                if (metadata || log[i].kind == 'R') return 0;
                metadata = true;
            } else if (!path.ends_with(".app")) {
                return 0;
            }
            const auto pos = path.rfind("/title/");
            if (pos == std::string::npos || path.size() < pos + 33 ||
                path[pos + 15] != '/' || path.compare(pos + 24, 9, "/content/") ||
                parse(path.data() + pos + 7, 8) != category ||
                parse(path.data() + pos + 16, 8) != (id & 0xffffffffULL))
                return 0;
        }
        return metadata ? id : 0;
    }

    static bool UnrelatedGame(std::uint64_t pending, std::uint64_t game) {
        return pending && (game >> 32) == 0x00040000 &&
               static_cast<std::uint32_t>(pending) != static_cast<std::uint32_t>(game);
    }

    // Idempotent even if the process dies during recovery. Never remove a backup
    // until all published files exist and the commit decision is durable.
    static bool Recover(const std::string& base) {
        if (base.empty()) return false;
        std::string phase;
        for (auto suffix : {".stage", ".swap", ".done"}) {
            std::error_code ec;
            if (std::filesystem::exists(base + suffix, ec)) {
                if (!phase.empty()) return false;
                phase = suffix;
            }
            if (ec) return false;
        }
        if (phase.empty()) return true;
        std::vector<Entry> log;
        std::string token;
        bool keep = false;
        if (!Load(base + phase, log, token, &keep) || !SyncJournal(base)) return false;
        if (phase == ".done") {
            for (const auto& e : log) {
                if (e.kind != 'R' && Stat(e.path) != State::File) return false;
            }
        }
        bool ok = true;
        for (auto it = log.rbegin(); it != log.rend(); ++it) {
            const auto& p = it->path;
            const auto backup = p + ".rfbackup";
            const auto part = p + ".rfpart";
            if (it->kind == 'R') {
                if (phase == ".done") {
                    if (keep) {
                        if (!Archive(p, Original(p, token))) ok = false;
                    } else if (!Remove(p) || !SyncParent(p)) {
                        ok = false;
                    }
                }
                continue;
            }
            if (phase == ".swap") {
                if (it->kind == 'O') {
                    const auto saved = Stat(backup);
                    if (saved == State::Error || (saved == State::File &&
                        (!Remove(p) || !FileUtil::Rename(backup, p))) || Stat(p) != State::File) {
                        ok = false;
                        continue;
                    }
                } else if (!Remove(p)) {
                    ok = false;
                    continue;
                }
            } else if (phase == ".done" && it->kind == 'O') {
                if (keep ? !Archive(backup, Original(p, token)) : !Remove(backup)) ok = false;
            }
            const auto staged = Stat(part);
            if (staged == State::Error || (staged == State::File && !Remove(part))) ok = false;
            if ((phase != ".stage" || staged == State::File) && !SyncParent(p)) ok = false;
        }
        // A worker may be rescheduled after publication but before its status
        // reaches SharedPreferences. Keep the last successful request + index.
        if (ok && phase == ".done" && !Publish(base + ".receipt", token)) return false;
        return ok && std::remove((base + phase).c_str()) == 0 && SyncJournal(base);
    }

    bool Plan(const std::string& path, bool retire = false) {
        if (!Valid(path) || !targets.insert(path).second) return false;
        const auto state = Stat(path);
        if (state == State::Error || Stat(path + ".rfbackup") != State::Missing ||
            Stat(path + ".rfpart") != State::Missing) {
            conflict = true;
            return false;
        }
        if (!retire || state == State::File)
            entries.push_back({path, retire ? 'R' : state == State::File ? 'O' : 'N'});
        return true;
    }

    bool Conflict() const { return conflict; }
    bool ReplacesFiles() const {
        return std::any_of(entries.begin(), entries.end(), [](const Entry& e) {
            return e.kind != 'N';
        });
    }

    bool Begin(const std::string& base, const std::string& token, bool keep = false) {
        if (entries.empty() || Pending(base) || !ValidToken(token)) return false;
        preserve = keep;
        if (keep) {
            for (const auto& e : entries) {
                if (e.kind != 'N' && Stat(Original(e.path, token)) != State::Missing) return false;
            }
        }
        journal = base;
        backup_token = token;
        active = Save(token);
        return active;
    }

    std::string Stage(const std::string& path, bool = false) {
        if (!active || !targets.contains(path) || !claimed.insert(path).second ||
            Stat(path + ".rfpart") != State::Missing) return {};
        return path + ".rfpart";
    }

    const char* CommitError() const { return commit_error; }

    bool Commit(const std::function<bool()>& enter_commit,
                const std::function<bool()>& keep_running = {}) {
        commit_error = nullptr;
        if (!active) return FailCommit("journal");
        std::unordered_set<std::string> parents;
        for (const auto& e : entries) {
            if (e.kind == 'R') continue;
            if (keep_running && !keep_running()) return false;
            if (!claimed.contains(e.path) || Stat(e.path + ".rfpart") != State::File)
                return FailCommit("stage_missing");
            if (Stat(e.path) != (e.kind == 'O' ? State::File : State::Missing) ||
                Stat(e.path + ".rfbackup") != State::Missing)
                return FailCommit("conflict");
            // IOFile::Sync calls fflush first. Bionic rejects read-only streams
            // with EBADF. Reopen the existing part for update without truncating it.
            FileUtil::IOFile staged(e.path + ".rfpart", "r+b");
            if (!staged.IsOpen()) return FailCommit("stage_open");
            if (!staged.Sync()) return FailCommit("stage_sync");
            if (!staged.Close()) return FailCommit("stage_close");
            parents.insert(e.path.substr(0, e.path.rfind('/')));
        }
        // No renames occur while staging. One barrier per directory is sufficient
        // here. Keep every backup and publication barrier after the swap decision.
        for (const auto& parent : parents) {
            if (keep_running && !keep_running()) return false;
            if (!FileUtil::SyncDirectory(parent)) return FailCommit("dir_sync");
        }
        if (!enter_commit()) return false;
        // The last fsync may have stalled for seconds. Validate again under
        // the publication lock, while cleanup can still discard only parts.
        for (const auto& e : entries) {
            if (Stat(e.path) != (e.kind == 'N' ? State::Missing : State::File) ||
                Stat(e.path + ".rfbackup") != State::Missing ||
                (preserve && e.kind != 'N' &&
                 Stat(Original(e.path, backup_token)) != State::Missing))
                return FailCommit("conflict");
            if (e.kind != 'R' && Stat(e.path + ".rfpart") != State::File)
                return FailCommit("stage_missing");
        }
        if (!MoveLog(journal + ".stage", journal + ".swap")) return FailCommit("journal");
        for (const auto& e : entries) {
            if (e.kind == 'R') continue;
            const auto& p = e.path;
            if (e.kind == 'O') {
                if (!FileUtil::Rename(p, p + ".rfbackup")) return FailCommit("backup_failed");
                if (!SyncParent(p)) return FailCommit("dir_sync");
            }
            if (!FileUtil::Rename(p + ".rfpart", p)) return FailCommit("publish_failed");
            if (!SyncParent(p)) return FailCommit("dir_sync");
        }
        const auto done = journal + ".done";
        if (std::rename((journal + ".swap").c_str(), done.c_str()) != 0)
            return FailCommit("journal");
        if (!SyncJournal(done)) {
            // The decision was renamed but its durability is unknown. Leave
            // the manifest and all originals intact for the recovery gate.
            active = false;
            return FailCommit("recovery");
        }
        return true;
    }

    ~InstallTransaction() {
        if (active) Recover(journal);
    }
};

} // namespace Service::AM
