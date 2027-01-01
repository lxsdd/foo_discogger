#pragma once
#include "discogger_workflow_revision_guard.h"
#include <functional>
#include <memory>
#include <string>
#include <utility>

namespace discogger_ui {

// The current R150 dialogs are not persistent-shell owners, so existing calls
// deliberately use the default unbound stamp. R151 must explicitly capture
// from the actual shell-owned guard on the UI thread; a supplied null/expired
// shell is bound-invalid, never silently downgraded to the legacy path.
// This witness does not authorize physical writes or replace existing locks.
class generation_workflow_stamp {
    std::weak_ptr<const workflow_revision_guard> shell_;
    workflow_revision_guard::ticket revision_;
    bool bound_ = false;
public:
    generation_workflow_stamp() noexcept = default;

    static generation_workflow_stamp capture(
            const std::shared_ptr<const workflow_revision_guard>& shell) noexcept {
        generation_workflow_stamp stamp;
        stamp.bound_ = true;
        stamp.shell_ = shell;
        if (shell) stamp.revision_ = shell->capture(workflow_scope::preview_plan);
        return stamp;
    }

    bool bound() const noexcept { return bound_; }
    bool current() const noexcept {
        if (!bound_) return true; // explicit R150 compatibility
        const auto shell = shell_.lock();
        return shell && shell->current(revision_);
    }
};

// HWND validity is checked by the actual Win32 caller before this helper.
// Never dereference a stale original pointer: first match the currently
// registered native instance, the lifetime witness and the shell revision.
template<typename Dialog, typename Window, typename Writer>
bool live_generation_origin(const preview_owner_ticket& captured_owner,
                            const Dialog* original, const Dialog* registered,
                            Window expected_window, const Writer& writer,
                            const generation_workflow_stamp& workflow) noexcept {
    if (!original || original != registered || !expected_window || !writer ||
        captured_owner.expired() || !workflow.current()) return false;
    const auto current_owner = registered->preview_owner_ticket();
    if (current_owner.expired() ||
        current_owner.owner_before(captured_owner) ||
        captured_owner.owner_before(current_owner)) return false;
    return registered->m_hWnd == expected_window && registered->IsForWriter(writer);
}

// Transfer the optional R151 witness into the already existing explicit
// direct-command predicate. A command validator may synchronously reenter
// native UI, so check the same revision both before and after invoking it.
// No true result is possible without the pre-existing command predicate.
inline std::function<bool()> fence_direct_current(
        std::function<bool()> command, generation_workflow_stamp workflow) {
    if (!workflow.bound()) return command;
    return [command=std::move(command), workflow]() {
        return workflow.current() && command && command() && workflow.current();
    };
}

// Suppress stale status publication before entering a native callback. A
// persistent-shell callback that itself dispatches native messages must also
// recheck the same stamp after reentrancy before painting its new controls.
inline std::function<void(const std::string&)> fence_direct_status(
        std::function<void(const std::string&)> status,
        generation_workflow_stamp workflow) {
    if (!workflow.bound() || !status) return status;
    return [status=std::move(status), workflow](const std::string& message) {
        if (workflow.current()) status(message);
    };
}
} // namespace discogger_ui
