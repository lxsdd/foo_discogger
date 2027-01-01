#pragma once
#include <functional>
#include <utility>
namespace discogger_ui {
// UI-thread terminal publication only. The physical-write lease and the
// existing readback/approval checks remain the actual writing authority.
// Artwork can finish reentrantly before the metadata callback returns.
class write_workflow_completion {
    std::function<void()> close_;
    bool tags_verified_ = false, art_expected_ = false, art_verified_ = false, terminal_ = false;
    void finish_if_ready() noexcept {
        if (terminal_ || !tags_verified_ || (art_expected_ && !art_verified_)) return;
        terminal_ = true;
        auto close = std::move(close_);
        try { if (close) close(); } catch (...) {} // presentation cannot alter physical outcome
    }
public:
    explicit write_workflow_completion(std::function<void()> close) : close_(std::move(close)) {}
    void expect_artwork() noexcept { if (!terminal_ && !tags_verified_) art_expected_ = true; }
    void verified_tags() noexcept { if (!terminal_) { tags_verified_ = true; finish_if_ready(); } }
    void verified_artwork() noexcept {
        if (!terminal_ && art_expected_) { art_verified_ = true; finish_if_ready(); }
    }
    void fail() noexcept { terminal_ = true; close_ = {}; }
};
}
