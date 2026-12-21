#include "../discogger_number_match.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <stdexcept>
#include <vector>

using namespace discogger_number_matching;
struct row { int disc, track, local; size_t d, t; };
using rows = std::vector<row>;
static position_index build(const rows& release) {
    position_index index;
    index.reserve(release.size());
    size_t ordinal = 0;
    for (const auto& r : release)
        index.add(r.disc, r.track, r.local, ++ordinal, r.d, r.t);
    return index;
}
static unique_number_match scan(const rows& release, int disc, int track) {
    unique_number_match result;
    size_t ordinal = 0;
    for (const auto& r : release)
        result.consider(disc, track, r.disc, r.track, r.local, ++ordinal, r.d, r.t);
    return result;
}
static void compare(const rows& release, int disc, int track, const position_index& index) {
    const auto a = scan(release, disc, track);
    const auto b = index.find(disc, track);
    if (a.unique() != b.unique() || a.ambiguous() != b.ambiguous() ||
        a.disc_index() != b.disc_index() || a.track_index() != b.track_index() || a.ordinal() != b.ordinal())
        throw std::runtime_error("number index mismatch");
}
static volatile size_t sink = 0;
static double measure(const rows& release, bool indexed, int repeats) {
    const auto start = std::chrono::steady_clock::now();
    size_t sum = 0;
    for (int pass = 0; pass < repeats; ++pass) {
        const auto index = indexed ? build(release) : position_index{};
        for (auto it = release.rbegin(); it != release.rend(); ++it) {
            const auto m = indexed ? index.find(it->disc, it->local) : scan(release, it->disc, it->local);
            if (!m.unique() || m.disc_index() != it->d || m.track_index() != it->t)
                throw std::runtime_error("incorrect benchmark result");
            sum += m.disc_index() + m.track_index();
        }
    }
    sink = sum;
    return std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count() / repeats;
}
int main() {
    for (int seed = 0; seed < 48; ++seed) {
        rows mixed;
        for (int n = 0; n < seed * 5; ++n)
            mixed.push_back({(n / 7) % 6 - 1, (n * 17 + seed) % 53 - 2, n % 7 + 1,
                             static_cast<size_t>(n / 7), static_cast<size_t>(n % 7)});
        mixed.push_back({1, 2147483647, 2147483647, 99, 0});
        const auto index = build(mixed);
        for (int d = -1; d <= 7; ++d) {
            for (int t = -1; t <= 250; ++t) compare(mixed, d, t, index);
            compare(mixed, d, 2147483647, index);
        }
    }
    for (int count : {16, 64, 128, 255, 256, 257, 512, 1024, 4096}) {
        rows release;
        for (int n = 0; n < count; ++n)
            release.push_back({n / 16 + 1, n + 1, n % 16 + 1,
                               static_cast<size_t>(n / 16), static_cast<size_t>(n % 16)});
        const auto index = build(release);
        for (int t = 1; t <= count; ++t) compare(release, 0, t, index);
        rows varied = release;
        // Disc-local numbering restarts, holes, repeated numbers and reordered bonus tracks.
        for (int i = 0; i < count; ++i) {
            if (i % 11 == 0) varied[i].track = 0;
            if (i % 17 == 1) varied[i] = varied[i-1];
        }
        std::reverse(varied.begin(), varied.end());
        const auto shuffled = build(varied);
        for (int i = 0; i < count; ++i)
            compare(varied, i/16 + 1, i%16 + 1, shuffled);
        std::vector<double> times[2];
        const int repeats = (std::max)(1, 4096 / count);
        for (int pass = 0; pass < 7; ++pass)
            for (int k = 0; k < 2; ++k) {
                const int route = (pass + k) % 2;
                times[route].push_back(measure(release, route != 0, repeats));
            }
        for (auto& values : times) std::sort(values.begin(), values.end());
        std::printf("R94_NUMBER_LOOKUP bits=%zu tracks=%d scan_us=%.2f index_including_build_us=%.2f\n",
                    sizeof(void*) * 8, count, times[0][3], times[1][3]);
    }
}
