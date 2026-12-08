#pragma once
#include <set>

namespace discogger_tree {
// UI-thread presentation intents, not worker leases. Distinct masters can
// both request expansion; completing one must not consume another's intent.
// A cache generation change invalidates every earlier native handle.
template<class Handle>
class pending_expansions {
public:
    void remember(Handle handle, int generation) {
        if (!handle) return;
        if (generation_ != generation) {
            handles_.clear();
            generation_ = generation;
        }
        handles_.insert(handle);
    }
    bool contains(Handle handle, int generation) const {
        return generation_ == generation && handles_.count(handle) != 0;
    }
    bool take(Handle handle, int generation) {
        return generation_ == generation && handles_.erase(handle) != 0;
    }
    void cancel(Handle handle) { handles_.erase(handle); }
    void clear() noexcept { handles_.clear(); }
private:
    int generation_ = 0;
    std::set<Handle> handles_;
};
} // namespace discogger_tree
