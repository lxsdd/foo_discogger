#pragma once
#include <windows.h>
#include "discogger_workspace_transition.h"

namespace discogger_ui {
inline workspace_rect workspace_native_rect(const RECT& r) noexcept {
    return {r.left,r.top,r.right,r.bottom};
}
// No SetParent, geometry persistence policy, focus, z-order, visibility,
// style, DPI-context or tag ownership changes here. Current() is the caller's
// exact ticket/ HWND/ page identity check and is rechecked after WM dispatch.
template<class Current>
bool align_workspace_page(HWND source, HWND target, Current current) {
    if (!current() || !source || !target || source==target ||
        !::IsWindow(source) || !::IsWindow(target) ||
        ::IsIconic(source) || ::IsIconic(target) ||
        ::IsZoomed(source) || ::IsZoomed(target)) return false;
    const auto monitor=::MonitorFromWindow(source,MONITOR_DEFAULTTONULL);
    if (!monitor || monitor!=::MonitorFromWindow(target,MONITOR_DEFAULTTONULL)) return false;
    RECT from{}, to{};
    MONITORINFO mi{};
    mi.cbSize=sizeof(mi);
    if (!::GetWindowRect(source,&from) || !::GetWindowRect(target,&to) ||
        !::GetMonitorInfoW(monitor,&mi)) return false;
    // The WTL resize map has already been initialized in the native target.
    // Ask its actual min-track size rather than hardcoding DPI-scaled DUs.
    MINMAXINFO mmi{};
    ::SendMessageW(target,WM_GETMINMAXINFO,0,reinterpret_cast<LPARAM>(&mmi));
    if (!current() || !::IsWindow(source) || !::IsWindow(target) ||
        monitor!=::MonitorFromWindow(source,MONITOR_DEFAULTTONULL) ||
        monitor!=::MonitorFromWindow(target,MONITOR_DEFAULTTONULL) ||
        ::IsIconic(source) || ::IsIconic(target) ||
        ::IsZoomed(source) || ::IsZoomed(target)) return false;
    // If a non-resizable/out-of-tree handler did not publish a minimum,
    // use its actual current dimensions as a conservative lower bound.
    workspace_size minimum{
        mmi.ptMinTrackSize.x>0 ? static_cast<std::int64_t>(mmi.ptMinTrackSize.x) : std::int64_t(to.right)-to.left,
        mmi.ptMinTrackSize.y>0 ? static_cast<std::int64_t>(mmi.ptMinTrackSize.y) : std::int64_t(to.bottom)-to.top
    };
    // Refresh rectangles after the potentially reentrant WM_GETMINMAXINFO.
    if (!::GetWindowRect(source,&from) || !::GetWindowRect(target,&to) ||
        !::GetMonitorInfoW(monitor,&mi) || !current()) return false;
    const auto plan=plan_workspace_placement(workspace_native_rect(from),workspace_native_rect(mi.rcWork),minimum);
    if (!plan.valid) return false;
    const auto r=plan.rect;
    if (r.left==to.left && r.top==to.top && r.right==to.right && r.bottom==to.bottom)
        return true;
    const auto moved=::SetWindowPos(target,nullptr,static_cast<int>(r.left),static_cast<int>(r.top),
        static_cast<int>(r.right-r.left),static_cast<int>(r.bottom-r.top),
        SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOOWNERZORDER);
    return moved && current();
}
} // namespace discogger_ui
