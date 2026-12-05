#pragma once
// Windows profile-local, empty interruption marker. Never persist destinations,
// release IDs, image bytes, source URLs or credentials. This is not a rollback log.
#include "discogger_artwork_noop.h"
#include <filesystem>
#include <windows.h>

namespace discogger_write_safety {
class artwork_restart_marker {
    const std::filesystem::path path_;
    HANDLE handle_ = INVALID_HANDLE_VALUE;

    void require_unopened() const {
        if (handle_ != INVALID_HANDLE_VALUE)
            throw artwork_identity_error("Artwork interruption marker is already open; no new writer authorized.");
    }
    void verify_empty_regular_file() const {
        BY_HANDLE_FILE_INFORMATION info{};
        if (GetFileType(handle_) != FILE_TYPE_DISK ||
            !GetFileInformationByHandle(handle_, &info) ||
            (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) != 0 ||
            info.nNumberOfLinks != 1 || info.nFileSizeHigh != 0 || info.nFileSizeLow != 0)
            throw artwork_identity_error("Artwork interruption marker is not a valid empty regular file. It was not removed. No new writer authorized.");
    }
public:
    explicit artwork_restart_marker(std::filesystem::path path) : path_(std::move(path)) {
        if (!path_.is_absolute() || path_.filename().empty())
            throw artwork_identity_error("Artwork interruption marker path is unavailable. No new writer authorized.");
    }
    artwork_restart_marker(const artwork_restart_marker&) = delete;
    artwork_restart_marker& operator=(const artwork_restart_marker&) = delete;
    ~artwork_restart_marker() noexcept {
        // Never retire on scope exit: errors, cancellation and process exit
        // must leave the evidence behind. An unmarked handle simply closes.
        if (handle_ != INVALID_HANDLE_VALUE) CloseHandle(handle_);
    }

    // Called with the local physical-write lease held. Hold the exclusive
    // handle through review so a second cooperating process cannot replace it.
    bool open_pending() {
        require_unopened();
        handle_ = CreateFileW(path_.c_str(), DELETE | FILE_READ_ATTRIBUTES, 0,
            nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (handle_ == INVALID_HANDLE_VALUE) {
            // Missing parent, access denied and sharing violations are NOT
            // evidence of an absent marker. Do not silently authorize writes.
            if (GetLastError() == ERROR_FILE_NOT_FOUND) return false;
            throw artwork_identity_error("Cannot inspect artwork interruption marker. No new writer authorized.");
        }
        verify_empty_regular_file();
        return true;
    }

    // CREATE_NEW is exclusive: never overwrite an old or concurrent marker.
    // Flush before allowing any dispatch. A failed flush leaves evidence, not
    // permission. This supports process interruption, not all power-loss modes.
    void arm() {
        require_unopened();
        handle_ = CreateFileW(path_.c_str(), GENERIC_WRITE | DELETE | FILE_READ_ATTRIBUTES, 0,
            nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_WRITE_THROUGH, nullptr);
        if (handle_ == INVALID_HANDLE_VALUE)
            throw artwork_identity_error("Cannot reserve artwork interruption marker. No artwork writer authorized.");
        verify_empty_regular_file();
        if (!FlushFileBuffers(handle_))
            throw artwork_identity_error("Cannot flush artwork interruption marker. No artwork writer authorized.");
    }

    // Only after the entire dispatch succeeds or the owner explicitly reviews
    // the previous interruption. Delete the opened object, never a path that
    // could have been replaced between confirmation and removal.
    void clear() {
        if (handle_ == INVALID_HANDLE_VALUE)
            throw artwork_identity_error("No open artwork interruption marker to retire.");
        verify_empty_regular_file();
        FILE_DISPOSITION_INFO disposition{};
        disposition.DeleteFile = TRUE;
        if (!SetFileInformationByHandle(handle_, FileDispositionInfo, &disposition, sizeof(disposition)))
            throw artwork_identity_error("Cannot retire artwork interruption marker. Review is still required.");
        if (!CloseHandle(handle_))
            throw artwork_identity_error("Cannot close retired artwork interruption marker. Review is still required.");
        handle_ = INVALID_HANDLE_VALUE;
    }
};
} // namespace discogger_write_safety
