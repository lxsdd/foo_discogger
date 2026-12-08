#pragma once
#include <algorithm>
#include <cstddef>
#include <set>
#include <map>
#include <vector>

namespace discogger_tree {
// No cache erasure is performed here. A failed native operation may leave
// fewer old HWND rows, but never authorizes reuse of their positional keys.
enum class detach_status { rejected, interrupted, detached };
struct detach_result { detach_status status; std::size_t deleted; };

// Native is a thin TreeView adapter: handle_type, count(), root(), child(),
// sibling(), parent(), key(handle,int&), erase(handle). No saved iterator may
// be used after a native call until current() confirms the live ownership.
// on_attempt clears other borrowed child handles/coordinates, without sending
// messages or altering cache entries. All snapshots allocate before deletion.
template<class Coordinates, class Cache, class Visible, class Native,
         class Current, class OnAttempt>
detach_result detach_version_children(const Cache& cache, Visible& visible,
        Native& native, typename Native::handle_type owner,
        std::size_t master_index, Current current, OnAttempt on_attempt) {
    using Handle = typename Native::handle_type;
    struct node { Handle handle, parent; int key; bool target; };
    const auto rejected = detach_result{detach_status::rejected, 0};
    const Coordinates root_row(master_index, ~std::size_t(0), true, false);
    if (!owner || !root_row.is_master() || !current()) return rejected;
    const int root_key = static_cast<int>(root_row.lparam());
    const auto target = [=](int key) {
        const Coordinates c(key);
        return c.is_release() && c.master_ndx == master_index;
    };
    const auto count = native.count();
    if (!current() || !count) return rejected;
    std::vector<node> snapshot;
    snapshot.reserve(count);
    std::set<Handle> seen;
    std::set<int> child_keys;
    std::map<Handle,int> native_targets;
    bool owner_seen = false;
    // Iterative preorder; the count bounds malformed/cyclic navigation.
    const auto next = [&](Handle h, Handle child) {
        if (child) return child;
        for (std::size_t hops = 0; h && hops <= count; ++hops) {
            if (!current()) return Handle{};
            const auto s = native.sibling(h);
            if (!current()) return Handle{};
            if (s) return s;
            h = native.parent(h);
            if (!current()) return Handle{};
        }
        return Handle{};
    };
    for (auto h = native.root(); h;) {
        if (!current() || snapshot.size() >= count || !seen.insert(h).second)
            return rejected;
        const auto parent = native.parent(h);
        if (!current()) return rejected;
        int key = -1;
        if (!native.key(h,key) || !current()) return rejected;
        const auto child = native.child(h);
        if (!current()) return rejected;
        const bool is_target = target(key);
        if (h == owner) {
            if (owner_seen || parent || key != root_key) return rejected;
            owner_seen = true;
        } else if (key == root_key) return rejected;
        // Every old child under this master is a known unique edition leaf.
        // The same positional key elsewhere is unsafe even if its text agrees.
        if (is_target) {
            if (parent != owner || child || !child_keys.insert(key).second ||
                cache.find(key) == cache.end()) return rejected;
            native_targets.emplace(h,key);
        } else if (parent == owner) return rejected;
        snapshot.push_back({h,parent,key,is_target});
        h = next(h,child);
    }
    if (!current() || !owner_seen || snapshot.size()!=count || native.count()!=count || !current())
        return rejected;
    // A visible row may have no native item (filtered/planned row). A nonnull
    // handle must identify exactly its old edition in the accepted branch.
    std::map<Handle,std::vector<std::size_t>> borrowed;
    for (std::size_t i=0;i<visible.size();++i) {
        const auto& entry=visible[i];
        if (!entry.second) continue;
        const auto found=native_targets.find(entry.second);
        if (target(entry.first->first)) {
            if (found==native_targets.end() || found->second!=entry.first->first)
                return rejected;
            borrowed[entry.second].push_back(i);
        } else if (found!=native_targets.end()) return rejected;
    }
    // Revalidate the whole snapshot before deleting anything. After deletion,
    // compare the surviving native topology with the original snapshot; no
    // post-delete allocation or dereference of removed HWND handles is needed.
    const auto matches = [&](bool without_targets) {
        if (!current()) return false;
        const auto expected_count = count-(without_targets?child_keys.size():0);
        if (native.count()!=expected_count || !current()) return false;
        auto h = native.root();
        if (!current()) return false;
        for (const auto& n : snapshot) {
            if (without_targets && n.target) continue;
            if (!current() || h!=n.handle) return false;
            int key=-1;
            if (!native.key(h,key) || !current() || key!=n.key) return false;
            if (native.parent(h)!=n.parent || !current()) return false;
            const auto c=native.child(h);
            if (!current()) return false;
            h=next(h,c);
            if (!current()) return false;
        }
        return !h && current();
    };
    if (!matches(false)) return rejected;
    std::size_t deleted=0;
    for (const auto& n : snapshot) {
        if (!n.target) continue;
        // Delete only the current first leaf, verifying its actual identity
        // again. No native handle from an earlier deletion is ever read.
        int key=-1;
        if (!current() || native.child(owner)!=n.handle || !current() ||
            !native.key(n.handle,key) || !current() || key!=n.key ||
            native.parent(n.handle)!=owner || !current() ||
            native.child(n.handle) || !current())
            return {detach_status::interrupted,deleted};
        // Deleting can fail after modifying the control. Clear borrowed
        // handles before calling it, but retain the old cache iterators.
        const auto refs=borrowed.find(n.handle);
        if (refs!=borrowed.end()) {
            for (const auto i : refs->second) {
                if (i>=visible.size() || visible[i].first->first!=n.key ||
                    visible[i].second!=n.handle)
                    return {detach_status::interrupted,deleted};
            }
            for (const auto i : refs->second) visible[i].second=Handle{};
        }
        on_attempt(n.handle,n.key);
        if (!current() || !native.erase(n.handle))
            return {detach_status::interrupted,deleted};
        ++deleted;
        if (!current()) return {detach_status::interrupted,deleted};
    }
    if (!matches(true)) return {detach_status::interrupted,deleted};
    // Current ownership and exact remaining native topology were verified.
    // Drop visible iterators before the caller can evict cache nodes.
    for (const auto& entry : visible)
        if (entry.second && native_targets.count(entry.second))
            return {detach_status::interrupted,deleted};
    visible.erase(std::remove_if(visible.begin(),visible.end(),[&](const auto& entry) {
        return target(entry.first->first);
    }),visible.end());
    return {detach_status::detached,deleted};
}
} // namespace discogger_tree
