#include "../cfg_snapshot_ops.h"
#include "../discogger_profile_seed.h"
#include <iterator>
#include <stdexcept>
#include <cassert>
#include <string>
#include <vector>
#include <utility>
template<class T> struct ConfigList {
    std::vector<T> entries;
    int saves = 0;
    std::vector<T> get() const { return entries; }
    void set(std::vector<T> v) { entries = std::move(v); ++saves; }
};
struct Entry { int id; std::string value; };
// Exercise the exact helper used by CConf::load. The header fixtures are
// intentionally not claimed as real SQLite databases; SQLite checks are separate.
static void profile_seed_cases() {
    namespace fs = std::filesystem;
    using discogger_profile_seed::result;
    using discogger_profile_seed::ensure;
    const auto dir = discogger_profile_seed::reserve_stage(fs::temp_directory_path());
    assert(!dir.empty());
    discogger_profile_seed::stage_cleanup cleanup{dir};
    const auto seed = dir / "source.db";
    const auto destination = dir / "profile" / "configuration" / "foo_discogger.dll.db";
    const std::string bytes = std::string("SQLite format 3\0", 16) + std::string(1024, 's');
    const std::string previous = std::string("SQLite format 3\0", 16) + std::string(2048, 'p');
    const auto put = [](const fs::path& path, const std::string& data) {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out.write(data.data(), static_cast<std::streamsize>(data.size()));
        out.close(); assert(out.good());
    };
    const auto read = [](const fs::path& path) {
        std::ifstream in(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in), {});
    };
    assert(ensure(seed, destination) == result::failed);
    assert(!fs::exists(destination));
    put(seed, "invalid header");
    assert(ensure(seed, destination) == result::failed);
    put(seed, bytes);
    assert(ensure(seed, destination, [&](const fs::path&, const fs::path& stage) {
        put(stage, "partial"); return false;
    }) == result::failed);
    assert(!fs::exists(destination));
    assert(ensure(seed, destination, [&](const fs::path&, const fs::path& stage) -> bool {
        put(stage, bytes); throw std::runtime_error("injected copy error");
    }) == result::failed);
    assert(!fs::exists(destination));
    assert(ensure(seed, destination, [&](const fs::path&, const fs::path& stage) {
        put(stage, bytes.substr(0, 100)); return true;
    }) == result::failed);
    assert(!fs::exists(destination));
    assert(ensure(seed, destination, [&](const fs::path&, const fs::path& stage) {
        auto corrupted = bytes; corrupted.back() = 'x';
        put(stage, corrupted); return true;
    }) == result::failed);
    assert(!fs::exists(destination));
    assert(ensure(seed, destination) == result::installed);
    assert(read(destination) == bytes && read(seed) == bytes);
    put(destination, previous);
    const auto old_time = fs::last_write_time(destination);
    assert(ensure(seed, destination) == result::existing);
    assert(ensure(dir / "missing.db", destination) == result::existing);
    assert(read(destination) == previous && fs::last_write_time(destination) == old_time);
    fs::remove(destination);
    assert(ensure(seed, destination, [&](const fs::path& from, const fs::path& stage) {
        put(destination, previous); return fs::copy_file(from, stage);
    }) == result::existing);
    assert(read(destination) == previous);
    put(destination, "damaged existing database");
    assert(ensure(seed, destination) == result::failed);
    assert(read(destination) == "damaged existing database");
    fs::remove(destination);
    fs::create_directory(destination);
    assert(ensure(seed, destination) == result::failed && fs::is_directory(destination));
    fs::remove(destination);
    std::error_code link_error;
    fs::create_symlink(seed, destination, link_error);
    if (!link_error) {
        assert(ensure(seed, destination) == result::failed && fs::is_symlink(destination));
        fs::remove(destination);
    }
    assert(ensure(seed, destination) == result::installed);
    assert(read(destination) == bytes);
    for (const auto& entry : fs::recursive_directory_iterator(dir)) {
        assert(entry.path().filename().string().find(".discogger-db-pending-") == std::string::npos);
    }
}

static void profile_byte_compare_cases() {
    using namespace discogger_profile_seed;
    const auto dir = reserve_stage(fs::temp_directory_path());
    assert(!dir.empty());
    stage_cleanup cleanup{dir};
    const auto left = dir / "left.bin", right = dir / "right.bin";
    auto put = [](const fs::path& path, const std::string& data) {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out.write(data.data(), static_cast<std::streamsize>(data.size()));
        out.close(); assert(out.good());
    };
    assert(!same_bytes(left, right));
    for (const std::size_t length : {0u, 1u, 4095u, 4096u, 4097u, 8192u, 8193u, 152576u}) {
        std::string data(length, '\0');
        for (std::size_t i = 0; i < length; ++i) data[i] = static_cast<char>(i % 251);
        put(left, data); put(right, data);
        assert(same_bytes(left, right));
        put(right, data + 'x'); assert(!same_bytes(left, right));
        if (length) {
            put(right, data.substr(0, length - 1)); assert(!same_bytes(left, right));
            for (auto index : {std::size_t{0}, length / 2, length - 1}) {
                auto corrupt = data;
                corrupt[index] ^= 1;
                put(right, corrupt); assert(!same_bytes(left, right));
            }
        }
        put(right, data); assert(same_bytes(left, right));
    }
}

// IDs taken from the actual CConf::save layout (1.0.22.3 and current mod).
// A source contract also checks these fixtures against the production snapshot.
static void recent_profile_layout_cases() {
    using namespace discogger_cfg;
    constexpr int disk = 2147, artist = 2151;
    const int bool_ids[] = {1,2,3,6,9,10,11,59,12,36,60,37,13,14,17,34,38,40,52,55,56,58,2001,2003,2004,2005,2006};
    const int int_ids[] = {18,25,26,27,46,51,57,2101,2102,2103,2104,2105,2106,2107,2108,2109,2110,2111,2112,2113,2114,2115,2116,2117,2118,2119,2120,2121,2122,2123,2124,2125,2126,2127,2128,2129,2132,2133,2134,2135,2136,2137,2138,2139,2140,2141,2142,2143,2144,2145,2146,2147,2148,2149,2150,2151};
    const int string_ids[] = {28,29,30,31,32,33,35,43,44,51,47,48,45,2201,2202,2203,2204,2205,2206,2207};
    auto fixture = [](const auto& ids, bool custom) {
        std::vector<Entry> rows;
        for (int id : ids) rows.push_back({id, (custom ? "custom-" : "default-") + std::to_string(id)});
        return rows;
    };
    auto equal = [](const auto& a, const auto& b) {
        return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](const auto& x, const auto& y) {
            return x.id == y.id && x.value == y.value;
        });
    };
    auto remove_id = [](auto& rows, int id) {
        rows.erase(std::remove_if(rows.begin(), rows.end(), [id](const auto& row) { return row.id == id; }), rows.end());
    };
    const auto bool_defaults = fixture(bool_ids, false), int_defaults = fixture(int_ids, false), string_defaults = fixture(string_ids, false);
    auto b = fixture(bool_ids, true), s = fixture(string_ids, true);
    std::reverse(b.begin(), b.end());
    std::reverse(s.begin(), s.end());
    const auto old_b = b, old_s = s;
    assert(complete_layout(b, bool_defaults, {}) && equal(b, old_b));
    assert(complete_layout(s, string_defaults, {}) && equal(s, old_s));
    // Historical 54-int save, 55-int full pre-TTL and partial recovery,
    // and current 56-int layout; existing values must always win.
    for (unsigned missing = 0; missing < 4; ++missing) {
        auto rows = fixture(int_ids, true);
        std::reverse(rows.begin(), rows.end());
        if (missing & 1u) remove_id(rows, disk);
        if (missing & 2u) remove_id(rows, artist);
        const auto before = rows;
        assert(complete_layout(rows, int_defaults, {disk, artist}));
        assert(rows.size() == 56 && unique_ids(rows));
        assert(std::equal(before.begin(), before.end(), rows.begin(), [](const auto& x, const auto& y) { return x.id == y.id && x.value == y.value; }));
        for (std::size_t i = before.size(); i < rows.size(); ++i) {
            assert(rows[i].id == disk || rows[i].id == artist);
            assert(rows[i].value == "default-" + std::to_string(rows[i].id));
        }
        const auto completed = rows;
        assert(complete_layout(rows, int_defaults, {disk, artist}) && equal(rows, completed));
    }
    auto rejects = [&](auto rows, const auto& defaults, std::initializer_list<int> optional) {
        const auto before = rows;
        assert(!complete_layout(rows, defaults, optional));
        assert(equal(rows, before));
    };
    auto invalid = fixture(int_ids, true);
    invalid.front().id = invalid.back().id;
    rejects(invalid, int_defaults, {disk, artist});
    invalid = fixture(int_ids, true);
    invalid.front().id = 99999;
    rejects(invalid, int_defaults, {disk, artist});
    invalid = fixture(int_ids, true);
    remove_id(invalid, 2150); // required query limit, not a missing cache default
    rejects(invalid, int_defaults, {disk, artist});
    invalid = fixture(int_ids, true);
    remove_id(invalid, 2150); remove_id(invalid, disk);
    rejects(invalid, int_defaults, {disk, artist});
    // A replacement of a required ID also triggers the missing-field check.
    // These cases isolate duplicate/unknown-ID rejection even when every
    // required ID is present and the count matches a valid recent layout.
    invalid = fixture(int_ids, true);
    remove_id(invalid, disk);
    invalid.push_back(invalid.front());
    rejects(invalid, int_defaults, {disk, artist});
    invalid = fixture(int_ids, true);
    remove_id(invalid, artist);
    invalid.push_back({99999, "unexpected"});
    rejects(invalid, int_defaults, {disk, artist});
    invalid = fixture(int_ids, true);
    invalid.push_back(invalid.front());
    rejects(invalid, int_defaults, {disk, artist});
    invalid = fixture(int_ids, true);
    invalid.push_back({99999, "unexpected"});
    rejects(invalid, int_defaults, {disk, artist});
    auto bad_bool = b; bad_bool.front().id = 99999;
    rejects(bad_bool, bool_defaults, {});
    auto bad_string = s; remove_id(bad_string, 32); // OAuth identity must not disappear
    rejects(bad_string, string_defaults, {});
    bad_string = s; bad_string.front().id = bad_string.back().id;
    rejects(bad_string, string_defaults, {});
    assert(!unique_ids(bad_string));
    auto duplicate_defaults = int_defaults;
    duplicate_defaults.push_back(duplicate_defaults.front());
    rejects(fixture(int_ids, true), duplicate_defaults, {disk, artist});
}

int main() {
    static_assert(discogger_cfg::valid_tab(0, 8));
    static_assert(discogger_cfg::valid_tab(7, 8));
    static_assert(!discogger_cfg::valid_tab(-1, 8));
    static_assert(!discogger_cfg::valid_tab(8, 8));
    static_assert(!discogger_cfg::valid_tab(0, 0));
    assert(!discogger_cfg::valid_tab(0xFFFFFFFFLL, 8));
    assert(!discogger_cfg::valid_tab(-2147483648LL, 8));
    for (int i = -10; i <= 20; ++i) assert(discogger_cfg::valid_tab(i, 8) == (i >= 0 && i < 8));
    recent_profile_layout_cases();
    profile_seed_cases();
    profile_byte_compare_cases();
    ConfigList<Entry> cfg{{{10,"a"},{20,"b"},{30,"c"}},0};
    discogger_cfg::truncate(cfg, 4);
    assert(cfg.saves == 0);
    discogger_cfg::truncate(cfg, 2);
    assert(cfg.saves == 1 && cfg.entries.size() == 2 && cfg.entries[1].id == 20);
    assert(!discogger_cfg::remove_by_id(cfg, 99) && cfg.saves == 1);
    assert(discogger_cfg::remove_by_id(cfg, 10));
    assert(cfg.saves == 2 && cfg.entries.size() == 1 && cfg.entries[0].id == 20);
    Entry old{-1,"untouched"};
    assert(!discogger_cfg::take_by_id(cfg, 77, old));
    assert(old.id == -1 && old.value == "untouched" && cfg.saves == 2);
    assert(discogger_cfg::take_by_id(cfg, 20, old));
    assert(old.id == 20 && old.value == "b" && cfg.entries.empty() && cfg.saves == 3);
    assert(!discogger_cfg::replace_by_id(cfg, 20, Entry{20,"new"}));
    assert(cfg.saves == 3);
    cfg.entries = {{5,"first"},{7,"second"},{9,"third"}};
    assert(discogger_cfg::replace_by_id(cfg, 7, Entry{7,"updated"}));
    assert(cfg.saves == 4 && cfg.entries[0].id == 5 && cfg.entries[1].value == "updated" && cfg.entries[2].id == 9);
    ConfigList<Entry> legacy{{{101,"1"},{103,"0"}},0};
    int flags = 0;
    Entry value{-1,""};
    if (discogger_cfg::take_by_id(legacy, 101, value) && value.value == "1") flags |= 1;
    if (discogger_cfg::take_by_id(legacy, 102, value) && value.value == "1") flags |= 2;
    if (discogger_cfg::take_by_id(legacy, 103, value) && value.value == "1") flags |= 4;
    assert(flags == 1 && legacy.entries.empty() && legacy.saves == 2);
    ConfigList<Entry> untouched{{{1,"alpha"},{2,"beta"}},0};
    assert(!discogger_cfg::replace_by_id(untouched, 404, Entry{404,"wrong"}));
    assert(untouched.saves == 0 && untouched.entries[1].value == "beta");
    auto staged = untouched.get();
    staged.push_back({3,"new"});
    assert(untouched.saves == 0 && untouched.entries.size() == 2);
    untouched.set(std::move(staged));
    assert(untouched.saves == 1 && untouched.entries.size() == 3);
}
