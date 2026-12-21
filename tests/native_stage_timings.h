#pragma once
#if defined(DISCOGGER_RUNNER_MEDIA_QA)
#include <algorithm>
#include <chrono>
#include <ostream>
#include <stdexcept>
#include <vector>

// Single-runner, synchronous UI fixtures only. No timing collection in user builds.
namespace discogger_timing {
using clock_type = std::chrono::steady_clock;
struct series {
    std::vector<long long> samples;
    void record(clock_type::time_point start) {
        samples.push_back(std::chrono::duration_cast<std::chrono::microseconds>(
            clock_type::now() - start).count());
    }
    void report(std::ostream& out, const char* label) {
        if (samples.size() < 30) throw std::runtime_error("Incomplete native time series");
        std::sort(samples.begin(), samples.end());
        const size_t n = samples.size();
        out << "R98_" << label << " n=" << n
            << " median_us=" << (samples[(n-1)/2] + samples[n/2])/2
            << " p95_us=" << samples[(95*n+99)/100-1]
            << " max_us=" << samples.back() << '\n';
        samples.clear();
    }
};
inline series publish, match, toggle, preview, cold, warm, miss, hit;
inline void report(std::ostream& out) {
    publish.report(out, "SEARCH_ROWS");
    match.report(out, "MATCH_256");
    toggle.report(out, "ART_ROUNDTRIP");
    preview.report(out, "PREVIEW_RENDER");
    cold.report(out, "COLD_32");
    warm.report(out, "WARM_32");
    miss.report(out, "THUMB_MISS");
    hit.report(out, "THUMB_HIT");
}
}
#endif
