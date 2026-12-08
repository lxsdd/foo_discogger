#pragma once

namespace discogger_tree {
// A completed list (including an empty list) is different from locally
// available preview rows. Programmatic restoration must never start a fetch.
enum class version_expand_action { local_rows, request_versions, defer };
inline version_expand_action decide_version_expand(bool loaded, bool has_previews,
        bool partial_search, bool restoring) noexcept {
    if (loaded || (partial_search && has_previews))
        return version_expand_action::local_rows;
    if (restoring)
        return has_previews ? version_expand_action::local_rows : version_expand_action::defer;
    return version_expand_action::request_versions;
}

// Nested synchronous TreeView notifications retain the outer restoration state.
class scoped_version_restore {
    bool& flag_;
    const bool saved_;
public:
    explicit scoped_version_restore(bool& flag) noexcept : flag_(flag), saved_(flag) { flag_=true; }
    ~scoped_version_restore() { flag_=saved_; }
    scoped_version_restore(const scoped_version_restore&) = delete;
    scoped_version_restore& operator=(const scoped_version_restore&) = delete;
};
} // namespace discogger_tree
