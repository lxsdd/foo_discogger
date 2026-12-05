#pragma once
// Native existing-file identity and prospective destination evidence. Missing
// paths bind to the nearest existing directory plus their remaining UTF-16 name.
// This is pre-dispatch evidence, not an exclusive filesystem transaction.
#include "discogger_artwork_noop.h"
#ifdef _WIN32
#include <windows.h>
#include <memory>
#include <limits>
#include <cwchar>

namespace discogger_write_safety {
class artwork_native_identity_reader {
    struct held_file {
        HANDLE value;
        explicit held_file(HANDLE h) noexcept : value(h) {}
        ~held_file() { if (value != INVALID_HANDLE_VALUE) CloseHandle(value); }
        held_file(const held_file&) = delete;
        held_file& operator=(const held_file&) = delete;
    };
    std::map<std::string, std::shared_ptr<held_file>> held_;
    std::map<std::string, std::vector<std::pair<std::wstring, std::string>>> missing_;
    std::size_t next_missing_ = 0;
    static std::wstring native_path(const char* path) {
        if (artwork_plan_path_key(path).empty())
            throw artwork_identity_error("Artwork native identity requires an unambiguous absolute Windows path.");
        std::string native(path);
        auto prefix = native.substr(0, 7);
        for (auto& ch : prefix) if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
        if (prefix == "file://") native.erase(0, 7);
        if (native.size() > static_cast<std::size_t>((std::numeric_limits<int>::max)()))
            throw artwork_identity_error("Artwork native path is too long.");
        const int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, native.c_str(), -1, nullptr, 0);
        if (!length) throw artwork_identity_error("Artwork native path is not valid UTF-8.");
        std::wstring wide(static_cast<std::size_t>(length), L'\0');
        if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, native.c_str(), -1, &wide[0], length))
            throw artwork_identity_error("Cannot convert artwork native path.");
        wide.pop_back();
        for (auto& ch : wide) if (ch == L'/') ch = L'\\';
        return wide;
    }
    // The prospective names below share one verified existing parent ID.
    // Compare only complete path components, using the same ordinal Windows
    // case rule as destination equality. Lengths are UTF-16 code units.
    static bool missing_ancestor(const std::wstring& parent, const std::wstring& child) {
        if (parent.size() >= child.size() || child[parent.size()] != L'\\') return false;
        const int length = static_cast<int>(parent.size());
        const int compared = CompareStringOrdinal(parent.c_str(), length, child.c_str(), length, TRUE);
        if (!compared) throw artwork_identity_error("Cannot compare prospective artwork parent names.");
        return compared == CSTR_EQUAL;
    }
    std::string object_identity(HANDLE raw, const BY_HANDLE_FILE_INFORMATION& basic) {
        // FILE_ID_INFO ABI (FileIdInfo = 18). The local layout also compiles
        // with the product's Windows 7 SDK target; no global WINVER change.
        struct file_id_info { ULONGLONG volume; unsigned char id[16]; } info{};
        static_assert(sizeof(file_id_info) == 24, "FILE_ID_INFO ABI mismatch");
        std::string key;
        if (GetFileInformationByHandleEx(raw, static_cast<FILE_INFO_BY_HANDLE_CLASS>(18), &info, sizeof(info))) {
            bool nonzero = false;
            for (const auto byte : info.id) nonzero = nonzero || byte != 0;
            if (!nonzero) throw artwork_identity_error("Artwork filesystem returned an unusable file identifier.");
            key = "id128:";
            key.append(reinterpret_cast<const char*>(&info.volume), sizeof(info.volume));
            key.append(reinterpret_cast<const char*>(info.id), sizeof(info.id));
        } else {
            // Windows 7 NTFS has stable 64-bit IDs, but ReFS requires 128-bit
            // IDs. Never silently truncate a filesystem's wider identity.
            wchar_t filesystem[MAX_PATH + 1]{};
            if (!GetVolumeInformationByHandleW(raw, nullptr, 0, nullptr, nullptr, nullptr,
                                             filesystem, MAX_PATH + 1) ||
                _wcsicmp(filesystem, L"NTFS") != 0 ||
                (basic.nFileIndexHigh == 0 && basic.nFileIndexLow == 0))
                throw artwork_identity_error("Artwork filesystem does not supply a supported stable file identity.");
            key = "ntfs64:";
            key.append(reinterpret_cast<const char*>(&basic.dwVolumeSerialNumber), sizeof(DWORD));
            key.append(reinterpret_cast<const char*>(&basic.nFileIndexHigh), sizeof(DWORD));
            key.append(reinterpret_cast<const char*>(&basic.nFileIndexLow), sizeof(DWORD));
        }
        return key;
    }
public:
    std::string inspect(const char* path, bool destination, bool version = false) {
        auto candidate = native_path(path);
        // Never climb above the drive root or UNC share root. No guessed
        // network identity and no directory creation are permitted here.
        const auto server_end = candidate.find(L'\\', 2);
        const auto share_end = server_end == std::wstring::npos ? server_end : candidate.find(L'\\', server_end + 1);
        const std::size_t root_size = candidate[1] == L':' ? 3 : share_end + 1;
        if (root_size == 0) throw artwork_identity_error("Cannot identify artwork path root.");
        std::wstring remaining;
        for (;;) {
            auto handle = std::make_shared<held_file>(INVALID_HANDLE_VALUE);
            handle->value = CreateFileW(candidate.c_str(), FILE_READ_ATTRIBUTES,
                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
            const DWORD error = handle->value == INVALID_HANDLE_VALUE ? GetLastError() : ERROR_SUCCESS;
            const HANDLE raw = handle->value;
            if (raw != INVALID_HANDLE_VALUE) {
                BY_HANDLE_FILE_INFORMATION basic{};
                if (GetFileType(raw) != FILE_TYPE_DISK || !GetFileInformationByHandle(raw, &basic) ||
                    static_cast<bool>(basic.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != !remaining.empty())
                    throw artwork_identity_error("Artwork identity target is not an inspectable regular file or parent directory.");
                const auto key = object_identity(raw, basic);
                // Reserve IDs through preflight only. The batch releases all
                // providers before the real SDK replacement starts.
                held_.emplace(key, handle);
                if (version) {
                    FILE_BASIC_INFO state{};
                    if (!GetFileInformationByHandleEx(raw, FileBasicInfo, &state, sizeof(state)))
                        throw artwork_identity_error("Cannot inspect artwork file state; no writer authorized.");
                    auto evidence = key;
                    evidence.append(reinterpret_cast<const char*>(&basic.nFileSizeHigh), sizeof(DWORD));
                    evidence.append(reinterpret_cast<const char*>(&basic.nFileSizeLow), sizeof(DWORD));
                    evidence.append(reinterpret_cast<const char*>(&state.LastWriteTime.QuadPart), sizeof(LONGLONG));
                    evidence.append(reinterpret_cast<const char*>(&state.ChangeTime.QuadPart), sizeof(LONGLONG));
                    evidence.append(reinterpret_cast<const char*>(&state.FileAttributes), sizeof(DWORD));
                    // Exclude LastAccessTime: a read must not invalidate a plan.
                    // This is observed metadata, not a content hash or a lock.
                    return evidence;
                }
                if (remaining.empty()) return key;
                auto& names = missing_[key];
                for (const auto& name : names) {
                    // OS uppercase table, not linguistic/locale normalization.
                    // Conservatively reject case aliases even in case-sensitive
                    // directories; never silently deduplicate their writes.
                    const int compared = CompareStringOrdinal(name.first.c_str(), -1, remaining.c_str(), -1, TRUE);
                    if (!compared) throw artwork_identity_error("Cannot compare prospective artwork destination names.");
                    if (compared == CSTR_EQUAL) return name.second;
                    if (missing_ancestor(name.first, remaining) || missing_ancestor(remaining, name.first))
                        throw artwork_identity_error("Artwork file is also a planned parent directory; no writer authorized.");
                }
                const auto token = "missing-entry:" + std::to_string(++next_missing_);
                names.emplace_back(remaining, token);
                return token;
            }
            if (error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND)
                throw artwork_identity_error("Cannot inspect artwork file identity; no writer authorized.");
            if (!destination) return {};
            // A dangling junction/symlink is an existing directory entry even
            // when following it yields PATH_NOT_FOUND. Never reinterpret it
            // as an ordinary future directory below an unrelated ancestor.
            const HANDLE entry = CreateFileW(candidate.c_str(), FILE_READ_ATTRIBUTES,
                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
            const DWORD entry_error = entry == INVALID_HANDLE_VALUE ? GetLastError() : ERROR_SUCCESS;
            if (entry != INVALID_HANDLE_VALUE) {
                CloseHandle(entry);
                throw artwork_identity_error("Artwork parent contains an unresolved existing entry; no writer authorized.");
            }
            if (entry_error != ERROR_FILE_NOT_FOUND && entry_error != ERROR_PATH_NOT_FOUND)
                throw artwork_identity_error("Cannot inspect prospective artwork parent; no writer authorized.");
            const auto split = candidate.find_last_of(L'\\');
            if (candidate.size() <= root_size || split == std::wstring::npos || split + 1 < root_size)
                throw artwork_identity_error("Cannot inspect existing artwork parent; no writer authorized.");
            const auto leaf = candidate.substr(split + 1);
            remaining = leaf + (remaining.empty() ? L"" : L"\\" + remaining);
            candidate.resize(split + 1 == root_size ? root_size : split);
        }
    }
    std::string operator()(const char* path) { return inspect(path, false); }
};
inline std::function<std::string(const char*)> make_artwork_native_identity_reader() {
    auto state = std::make_shared<artwork_native_identity_reader>();
    return [state](const char* path) { return (*state)(path); };
}
inline std::function<std::string(const char*)> make_artwork_native_destination_reader() {
    auto state = std::make_shared<artwork_native_identity_reader>();
    return [state](const char* path) { return state->inspect(path, true); };
}
inline std::function<std::string(const char*)> make_artwork_native_version_reader() {
    auto state = std::make_shared<artwork_native_identity_reader>();
    return [state](const char* path) { return state->inspect(path, false, true); };
}
} // namespace discogger_write_safety
#endif
