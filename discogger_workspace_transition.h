#pragma once
#include <algorithm>
#include <cstdint>
#include <limits>

// This policy is intentionally independent of HWNDs so it can be qualified
// before changing the native modeless-dialog ownership architecture.
namespace discogger_ui {
struct workspace_rect {
    std::int64_t left=0, top=0, right=0, bottom=0;
};
struct workspace_size { std::int64_t width=0, height=0; };
constexpr bool native_coord(std::int64_t n) noexcept {
    return n >= (std::numeric_limits<std::int32_t>::min)() &&
           n <= (std::numeric_limits<std::int32_t>::max)();
}
constexpr bool valid_rect(workspace_rect r) noexcept {
    return native_coord(r.left) && native_coord(r.top) &&
        native_coord(r.right) && native_coord(r.bottom) &&
        r.right>r.left && r.bottom>r.top &&
        r.right-r.left <= (std::numeric_limits<int>::max)() &&
        r.bottom-r.top <= (std::numeric_limits<int>::max)();
}
struct workspace_placement { bool valid=false; workspace_rect rect{}; };
// Adopt the outgoing page's normal footprint. A larger minimum on the next
// page may expand it, but never clip below minimum or outside work-area.
// A DPI/monitor change is not assumed safe by the native adapter.
inline workspace_placement plan_workspace_placement(workspace_rect source,
        workspace_rect work, workspace_size minimum) noexcept {
    if (!valid_rect(source) || !valid_rect(work) ||
        minimum.width<=0 || minimum.height<=0 ||
        minimum.width>work.right-work.left || minimum.height>work.bottom-work.top)
        return {};
    const auto width=(std::min)((std::max)(source.right-source.left, minimum.width), work.right-work.left);
    const auto height=(std::min)((std::max)(source.bottom-source.top, minimum.height), work.bottom-work.top);
    const auto x=(std::max)(work.left,(std::min)(source.left,work.right-width));
    const auto y=(std::max)(work.top,(std::min)(source.top,work.bottom-height));
    return {true,{x,y,x+width,y+height}};
}

// One active navigation per UI thread. A synchronous Win32 callback or
// context-menu resume must never expose the hidden source or create a nested
// wizard while its destination is being constructed.
inline thread_local bool workspace_navigation_in_progress = false;
inline bool workspace_transition_active() noexcept { return workspace_navigation_in_progress; }
class workspace_navigation_scope {
    const bool acquired_ = !workspace_navigation_in_progress;
public:
    workspace_navigation_scope() noexcept { if (acquired_) workspace_navigation_in_progress = true; }
    ~workspace_navigation_scope() { if (acquired_) workspace_navigation_in_progress = false; }
    workspace_navigation_scope(const workspace_navigation_scope&) = delete;
    workspace_navigation_scope& operator=(const workspace_navigation_scope&) = delete;
    bool acquired() const noexcept { return acquired_; }
};

// Hide old page before opening its replacement; restore only the live
// originating transaction, never a peer/replacement. Reentrant HWND calls
// are deliberately outside any state mutex. A false result is not a write
// authorization or a successful navigation.
template<class Current,class Hide,class Present,class Restore>
bool transition_workspace_page(Current current,Hide hide,Present present,Restore restore) {
    workspace_navigation_scope navigation;
    if (!navigation.acquired() || !current()) return false;
    try {
        hide();
        if (!current()) return false;
        if (present()) return current();
    } catch (...) {
        // Preserve the original exception; a best-effort visual recovery
        // must not replace it or allow a stale transition.
        try { if (current()) restore(); } catch (...) {}
        throw;
    }
    if (current()) restore();
    return false;
}
} // namespace discogger_ui
