#pragma once
#include "http_status_util.h"
#include <chrono>
#include <mutex>
#include <algorithm>

namespace discogger_net {
// Per shared Fetcher, API only. No mutex is held over SDK transport or sleep.
// A local retry budget and the service-wide cooldown are distinct: a long
// Retry-After may prohibit another request even if this caller must return.
class api_cooldown {
public:
    using clock = std::chrono::steady_clock;
    using time_point = clock::time_point;
    bool blocked(time_point now = clock::now()) const {
        std::lock_guard<std::mutex> lock(mutex_);
        return now < until_;
    }

    void observe_429(std::string_view header, unsigned retry_delay_ms,
                     time_point now = clock::now()) {
        auto delay = std::chrono::milliseconds(retry_delay_ms ? retry_delay_ms : 8000u);
        bool indefinite = false;
        if (!header.empty()) {
            std::size_t seconds = 0;
            // Do not wait in this method. Long numeric server cooldowns
            // remain visible to later independent callers.
            if (parse_discogs_rate_header(header, 7u * 24u * 60u * 60u, seconds)) {
                delay = (std::max)(delay, std::chrono::milliseconds(seconds * 1000u));
            } else {
                const auto first = header.find_first_not_of(" \t");
                const auto last = header.find_last_not_of(" \t");
                const auto trimmed = first == std::string_view::npos ?
                    std::string_view{} : header.substr(first,last-first+1);
                // A syntactically numeric value above seven days is never
                // shortened into an automatic retry. Malformed/date headers
                // remain unsupported; impose a conservative one-minute
                // refusal for other callers, not a guessed HTTP date.
                indefinite = !trimmed.empty() && trimmed.find_first_not_of("0123456789") == std::string_view::npos;
                delay = (std::max)(delay,std::chrono::milliseconds(60000));
            }
        }
        const auto duration = std::chrono::duration_cast<clock::duration>(delay);
        const auto proposed = indefinite || now > (time_point::max)() - duration ?
            (time_point::max)() : now + duration;
        std::lock_guard<std::mutex> lock(mutex_);
        if (proposed > until_) until_ = proposed; // never shorten on late/out-of-order responses
    }
private:
    mutable std::mutex mutex_;
    time_point until_ = (time_point::min)();
};
}
