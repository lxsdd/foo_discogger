#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace discogger_async {
// UI-thread registry. Workers own only an immutable lease, never the dialog
// or registry. Master object identity is held alive by the worker's existing
// shared_ptr; numeric Discogs IDs alone do not identify a UI request.
struct version_request_key {
    const void* master = nullptr;
    std::uint64_t search = 0, filter = 0;
    std::size_t mode = 0;
    int position = -1;
    int tree_generation = 0;
    std::string artist, filter_text;
    bool operator==(const version_request_key& other) const {
        return master == other.master && search == other.search &&
            filter == other.filter && mode == other.mode && position == other.position &&
            tree_generation == other.tree_generation &&
            artist == other.artist && filter_text == other.filter_text;
    }
};
class version_request_registry {
public:
    using lease = std::shared_ptr<const version_request_key>;
    version_request_registry() = default;
    version_request_registry(const version_request_registry&) = delete;
    version_request_registry& operator=(const version_request_registry&) = delete;
    version_request_registry(version_request_registry&&) = delete;
    version_request_registry& operator=(version_request_registry&&) = delete;
    lease acquire(version_request_key key) {
        if (!key.master || key.position < 0) return {};
        active_.erase(std::remove_if(active_.begin(), active_.end(),
            [](const auto& entry) { return entry.expired(); }), active_.end());
        for (const auto& entry : active_) {
            if (const auto pending = entry.lock(); pending && *pending == key) return {};
        }
        auto token = std::make_shared<const version_request_key>(std::move(key));
        active_.emplace_back(token);
        return token;
    }
    bool owns(const lease& token) const noexcept {
        if (!token) return false;
        return std::any_of(active_.begin(), active_.end(), [&](const auto& entry) {
            return entry.lock() == token;
        });
    }
private:
    std::vector<std::weak_ptr<const version_request_key>> active_;
};
} // namespace discogger_async
