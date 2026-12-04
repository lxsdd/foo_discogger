#pragma once
// Native identity of EXISTING artwork/media files. Missing destinations retain
// the planner's lexical policy; their parent-directory aliases are not resolved.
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
public:
    std::string operator()(const char* path) {
        if (artwork_plan_path_key(path).empty())
            throw artwork_identity_error("Artwork native identity requires an unambiguous absolute Windows path.");
        std::string native(path);
        auto prefix = native.substr(0, 7);
        for (auto& ch : prefix) if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
        if (prefix == "file://") native.erase(0, 7);
        // Preserve the actual Unicode/ASCII case for the OS lookup. A lexical
        // key is not a filename on a case-sensitive directory.
        if (native.size() > static_cast<std::size_t>((std::numeric_limits<int>::max)()))
            throw artwork_identity_error("Artwork native path is too long.");
        const int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, native.c_str(), -1, nullptr, 0);
        if (!length) throw artwork_identity_error("Artwork native path is not valid UTF-8.");
        std::vector<wchar_t> wide(static_cast<std::size_t>(length));
        if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, native.c_str(), -1, wide.data(), length))
            throw artwork_identity_error("Cannot convert artwork native path.");
        auto handle = std::make_shared<held_file>(INVALID_HANDLE_VALUE);
        handle->value = CreateFileW(wide.data(), FILE_READ_ATTRIBUTES,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
            OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
        const HANDLE raw = handle->value;
        if (raw == INVALID_HANDLE_VALUE) {
            const auto error = GetLastError();
            if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) return {};
            throw artwork_identity_error("Cannot inspect artwork file identity; no writer authorized.");
        }
        BY_HANDLE_FILE_INFORMATION basic{};
        if (GetFileType(raw) != FILE_TYPE_DISK || !GetFileInformationByHandle(raw, &basic) ||
            (basic.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
            throw artwork_identity_error("Artwork identity target is not an inspectable regular file.");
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
        // Keep one metadata-only handle per object alive throughout preflight,
        // preventing identifier reuse. The plan drops its provider before SDK
        // replacement. Sharing is permissive: this is identity
        // evidence, NOT an exclusive lock or a post-validation race guarantee.
        held_.emplace(key, handle);
        return key;
    }
};
inline std::function<std::string(const char*)> make_artwork_native_identity_reader() {
    auto state = std::make_shared<artwork_native_identity_reader>();
    return [state](const char* path) { return (*state)(path); };
}
} // namespace discogger_write_safety
#endif
