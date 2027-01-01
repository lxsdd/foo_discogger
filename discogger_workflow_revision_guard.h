#pragma once
#include "discogger_preview_ownership.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <utility>

// R151 detached, native-independent review abstraction. This is a freshness
// witness only, NOT permission to write or a replacement for existing
// generation, physical-write, confirmation or terminal-completion gates.
// All operations except transport/copy of a ticket occur on the UI thread.
namespace discogger_ui {

enum class workflow_domain : unsigned char {
    query, release_edit, filter, edition, files, mappings, settings,
    artwork_selection, count
};

enum class workflow_scope : unsigned char {
    search, edition, mapping, preview_plan
};

class workflow_revision_guard {
    using mask_t = std::uint16_t;
    static constexpr std::size_t domain_count =
        static_cast<std::size_t>(workflow_domain::count);
    static_assert(domain_count <= std::numeric_limits<mask_t>::digits,
                  "domain set exceeds mask width");
    static constexpr std::size_t index(workflow_domain d) noexcept {
        return static_cast<std::size_t>(d);
    }
    static constexpr mask_t bit(workflow_domain d) noexcept {
        return static_cast<mask_t>(mask_t{1} << index(d));
    }
    static constexpr mask_t search_mask =
        (mask_t{1} << static_cast<unsigned>(workflow_domain::query)) |
        (mask_t{1} << static_cast<unsigned>(workflow_domain::release_edit)) |
        (mask_t{1} << static_cast<unsigned>(workflow_domain::filter)) |
        (mask_t{1} << static_cast<unsigned>(workflow_domain::edition)) |
        (mask_t{1} << static_cast<unsigned>(workflow_domain::files)) |
        (mask_t{1} << static_cast<unsigned>(workflow_domain::settings));
    // A material manual edition change must also fence pending search
    // publication so a late search result cannot overwrite the chosen edition.
    static constexpr mask_t edition_mask = search_mask;
    static constexpr mask_t mapping_mask =
        edition_mask | (mask_t{1} << static_cast<unsigned>(workflow_domain::mappings));
    static constexpr mask_t artwork_mask =
        edition_mask | (mask_t{1} << static_cast<unsigned>(workflow_domain::artwork_selection));
    static constexpr mask_t plan_mask = mapping_mask | artwork_mask;
    using revision_array = std::array<std::uint64_t, domain_count>;
    using artwork_slot = std::pair<std::size_t, bool>;
public:
    class ticket {
        friend class workflow_revision_guard;
        preview_owner_ticket owner_;
        std::uint64_t session_ = 0;
        mask_t mask_ = 0;
        revision_array revisions_{};
        artwork_slot slot_{};
        std::uint64_t slot_revision_ = 0; // zero denotes a non-artwork ticket
    public:
        ticket() noexcept = default;
    };

    static constexpr std::size_t artwork_slot_limit = 256;

    workflow_revision_guard() { revisions_.fill(1); }
    workflow_revision_guard(const workflow_revision_guard&) = delete;
    workflow_revision_guard& operator=(const workflow_revision_guard&) = delete;

    // Begin a genuinely new workflow without relying on child HWND teardown.
    // Back/Forward within an unchanged session must NOT call this method.
    bool begin_session() noexcept {
        if (closed_) return false;
        if (!increment(session_)) { close(); return false; }
        revisions_.fill(1);
        artwork_revisions_.clear();
        return true;
    }

    // Call before publishing a material domain edit or dispatching a new
    // request that supersedes earlier work, even A->B->A in the same HWND.
    // Pure focus/scroll/layout changes are not data edits.
    bool touch(workflow_domain domain) noexcept {
        const auto i = index(domain);
        if (closed_ || i >= domain_count) return false;
        if (!increment(revisions_[i])) { close(); return false; }
        if ((artwork_mask & bit(domain)) != 0)
            artwork_revisions_.clear(); // all older artwork domain tickets are stale
        return true;
    }

    ticket capture(workflow_scope scope) const noexcept {
        switch (scope) {
        case workflow_scope::search:       return capture_mask(search_mask);
        case workflow_scope::edition:      return capture_mask(edition_mask);
        case workflow_scope::mapping:      return capture_mask(mapping_mask);
        case workflow_scope::preview_plan: return capture_mask(plan_mask);
        }
        return {};
    }

    // Distinct selected artwork slots may be independently refreshed; a
    // repeat request for the same slot supersedes that slot only. If the
    // selected artwork content/destination changes, touch artwork_selection
    // before publication to invalidate a preview plan. The bounded
    // map prevents a malformed caller from retaining unbounded slot state.
    // Return an invalid ticket on capacity exhaustion; caller visibly refuses
    // the request rather than treating an untracked operation as current.
    ticket begin_artwork(std::size_t index, bool artist) {
        if (closed_) return {};
        const artwork_slot slot{index, artist};
        auto it = artwork_revisions_.find(slot);
        if (it == artwork_revisions_.end()) {
            if (artwork_revisions_.size() >= artwork_slot_limit) return {};
            it = artwork_revisions_.emplace(slot, 0).first;
        }
        if (!increment(it->second)) { close(); return {}; }
        ticket out = capture_mask(artwork_mask);
        out.slot_ = slot;
        out.slot_revision_ = it->second;
        return out;
    }

    // Valid only in the same complete owner/session and for the relevant
    // data revisions. A live ticket from another guard cannot match even if
    // all revision counters are identical.
    bool current(const ticket& t) const noexcept {
        if (closed_ || t.mask_ == 0 || !t.session_ ||
            t.session_ != session_ || t.owner_.expired()) return false;
        const auto own = lifetime_.ticket();
        if (own.expired() || own.owner_before(t.owner_) || t.owner_.owner_before(own))
            return false;
        for (std::size_t i = 0; i < domain_count; ++i)
            if ((t.mask_ & (mask_t{1} << i)) && t.revisions_[i] != revisions_[i])
                return false;
        if (t.slot_revision_) {
            auto it = artwork_revisions_.find(t.slot_);
            if (it == artwork_revisions_.end() || it->second != t.slot_revision_)
                return false;
        }
        return true;
    }

    // Closing a shell permanently invalidates this guard instance. A reopened
    // shell creates a new guard. No raw dialog pointers or HWNDs are captured.
    void close() noexcept {
        closed_ = true;
        lifetime_.close();
        artwork_revisions_.clear();
    }

private:
    // Never wrap a generation. Saturation is practically unreachable but the
    // failure path is deliberately closed rather than permitting ABA reuse.
    static bool increment(std::uint64_t& value) noexcept {
        if (value == (std::numeric_limits<std::uint64_t>::max)()) return false;
        ++value;
        return true;
    }

    ticket capture_mask(mask_t mask) const noexcept {
        if (closed_) return {};
        ticket t;
        t.owner_ = lifetime_.ticket();
        t.session_ = session_;
        t.mask_ = mask;
        t.revisions_ = revisions_;
        return t;
    }

    preview_owner_lifetime lifetime_;
    revision_array revisions_{};
    std::uint64_t session_ = 1;
    std::map<artwork_slot, std::uint64_t> artwork_revisions_;
    bool closed_ = false;
};

} // namespace discogger_ui
