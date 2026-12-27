#pragma once
#include "interruptible_wait.h"
#include <array>
#include <stdexcept>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>

// Search workers only. Store immutable wire text, never mutable SDK objects,
// authorization headers, collection data, signed image URLs as keys or writes.
namespace discogger_search {
inline bool public_search_endpoint(std::string_view url) {
    constexpr std::string_view api = "https://api.discogs.com/";
    if (url.substr(0, api.size()) != api) return false;
    url.remove_prefix(api.size());
    if (url == "database/search") return true;
    const auto slash = url.find('/');
    const auto kind = url.substr(0, slash);
    if (slash == url.npos || (kind != "masters" && kind != "releases" && kind != "artists")) return false;
    url.remove_prefix(slash + 1);
    return !url.empty() && url.size() <= 10 && url.find_first_not_of("0123456789") == url.npos;
}
class response_store {
public:
    using clock = std::chrono::steady_clock;
    static constexpr auto lifetime = std::chrono::minutes(5);
    static constexpr std::size_t capacity = 16u * 1024 * 1024;
    static constexpr std::size_t max_rows = 256;
private:
    struct entry {
        std::shared_ptr<const std::string> text;
        clock::time_point created;
    };
    using table = std::unordered_map<std::string, entry>;
    table rows;
    std::mutex guard;
    std::array<std::mutex, 64> lanes;
    std::uint64_t generation = 0;
    std::size_t bytes = 0;
    static bool fresh(const entry& e, clock::time_point now) {
        return now >= e.created && now - e.created < lifetime;
    }
    void erase(table::iterator i) {
        bytes -= i->first.size() + i->second.text->size();
        rows.erase(i);
    }
public:
    void clear() {
        std::lock_guard<std::mutex> lock(guard);
        ++generation;
        rows.clear();
        bytes = 0;
    }
    class session {
        response_store& store;
        std::unique_lock<std::mutex> lane;
        std::uint64_t epoch;
        table pending;
        std::size_t staged = 0;
        bool failed = false;
        inline static thread_local session* active = nullptr;
    public:
        // Worker-local counters carry no query strings, paths or account data.
        std::size_t memory_reads = 0, disk_reads = 0, network_reads = 0;
        template<class Abort>
        session(response_store& owner, std::string_view search, Abort& abort) : store(owner) {
            if (active) throw std::logic_error("Nested Discogger search");
            // Concurrent identical searches wait interruptibly. Different lanes
            // share only short metadata transactions, never the network lock.
            lane = discogger_net::interruptible_lock(
                store.lanes[std::hash<std::string_view>{}(search) % store.lanes.size()], abort);
            std::lock_guard<std::mutex> lock(store.guard);
            epoch = store.generation;
            active = this;
        }
        session(const session&) = delete;
        session& operator=(const session&) = delete;
        ~session() { active = nullptr; }
        static session* current(response_store& owner) {
            return active && &active->store == &owner ? active : nullptr;
        }
        void reject() { failed = true; }
        std::shared_ptr<const std::string> lookup(const std::string& key, clock::time_point now = clock::now()) {
            std::lock_guard<std::mutex> lock(store.guard);
            if (epoch != store.generation) return {};
            const auto local = pending.find(key);
            if (local != pending.end() && fresh(local->second, now)) return local->second.text;
            auto i = store.rows.find(key);
            if (i == store.rows.end()) return {};
            if (fresh(i->second, now)) return i->second.text;
            store.erase(i);
            return {};
        }
        void stage(const std::string& key, std::string_view body, clock::time_point now = clock::now()) {
            if (failed) return;
            const auto prior = pending.find(key);
            if (prior != pending.end()) {
                if (*prior->second.text != body) reject();
                return;
            }
            // Never publish just the prefix of an oversized response set.
            if (body.empty() || pending.size() >= max_rows ||
                key.size() > capacity - staged || body.size() > capacity - staged - key.size()) {
                reject();
                return;
            }
            if (pending.emplace(key, entry{std::make_shared<const std::string>(body), now}).second)
                staged += key.size() + body.size();
        }
        void commit(clock::time_point now = clock::now()) {
            if (failed || pending.empty()) return;
            std::lock_guard<std::mutex> lock(store.guard);
            if (epoch != store.generation) return;
            for (const auto& pair : pending) {
                if (!fresh(pair.second, now)) return;
                const auto saved = store.rows.find(pair.first);
                if (saved != store.rows.end() && saved->second.created > pair.second.created) return;
            }
            for (const auto& pair : pending) {
                auto existing = store.rows.find(pair.first);
                if (existing != store.rows.end()) {
                    if (existing->second.created >= pair.second.created) continue;
                    store.erase(existing);
                }
                const auto cost = pair.first.size() + pair.second.text->size();
                while (store.bytes + cost > capacity || store.rows.size() >= max_rows) {
                    const auto oldest = std::min_element(store.rows.begin(), store.rows.end(),
                        [](const auto& a, const auto& b) { return a.second.created < b.second.created; });
                    store.erase(oldest);
                }
                store.rows.emplace(pair);
                store.bytes += cost;
            }
        }
    };
};
}
