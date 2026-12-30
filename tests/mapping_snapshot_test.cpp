#include "../discogger_mapping_snapshot.h"
#include <cassert>
#include <string>
#include <vector>
struct Mapping {
    int id;
    std::string field;
};
struct Config {
    std::vector<Mapping> entries;
    std::vector<Mapping> get() const { return entries; }
};
struct List {
    std::vector<Mapping> entries;
    std::size_t get_count() const { return entries.size(); }
    const Mapping& get_item_ref(std::size_t i) const { return entries.at(i); }
};
int main() {
    Config persistent{{{1,"artist"},{2,"title"}}};
    discogger_mapping::owned_snapshot<Mapping> keep;
    keep.from_config(persistent);
    auto title_owner = keep.share_at(1);
    auto draft_owner = title_owner;
    const Mapping* title_ptr = title_owner.get();
    std::weak_ptr<const Mapping> observed = title_owner;
    persistent.entries.clear();
    persistent.entries.push_back({3,"changed"});
    assert(title_ptr->id == 2 && title_ptr->field == "title" && keep.size()==2);
    List custom{{{8,"artist"},{9,"mix"}}};
    keep.from_list(custom);
    assert(title_ptr->id == 2 && title_ptr->field == "title");
    title_owner.reset();
    assert(!observed.expired() && draft_owner->field == "title");
    draft_owner.reset();
    assert(observed.expired());
    const Mapping* custom_ptr = &keep.at(1);
    custom.entries.clear();
    assert(custom_ptr->id==9 && custom_ptr->field=="mix" && keep.size()==2);
    // A failed copy leaves the previous owned snapshot in place (strong exception guarantee).
    Config empty{{}};
    keep.from_config(empty);
    assert(keep.size()==0);
    keep.from_config(persistent);
    assert(keep.at(0).id==3 && keep.at(0).field=="changed");
    using namespace discogger_mapping;
    const auto key = [](const Mapping& m) { return std::to_string(m.id); };
    const auto equal = [](const Mapping& a, const Mapping& b) { return a.id == b.id && a.field == b.field; };
    const std::vector<Mapping> existing{{1,"artist"},{2,"title"}};
    std::vector<Mapping> output{{99,"untouched"}};
    assert(!stage_import(existing, {}, false, key, equal, output));
    assert(!stage_import(existing, {{3,"a"},{3,"b"}}, false, key, equal, output));
    assert(!stage_import(existing, {{3,"new"},{1,"conflict"}}, true, key, equal, output));
    assert(output.size()==1 && output[0].id==99);
    assert(!stage_import(existing, {{3,"new"}}, true,
        [](const Mapping& m) { return m.id == 1 ? std::string() : std::to_string(m.id); }, equal, output));
    assert(output.size()==1 && output[0].id==99);
    assert(stage_import(existing, {{1,"artist"},{3,"mix"}}, true, key, equal, output));
    assert(output.size()==3 && output[2].id==3 && output[1].field=="title");
    assert(stage_import(existing, {{3,"mix"}}, false, key, equal, output));
    assert(output.size()==1 && output[0].id==3);
    assert(!stage_import(existing, std::vector<Mapping>(max_import_rows+1, {3,"x"}), false, key, equal, output));
    assert(valid_mapping_name("Björk") && !valid_mapping_name(" ") && !valid_mapping_name("A\nB"));
    assert(mapping_guid_shape("12345678-1234-1234-1234-123456789abc"));
    assert(!mapping_guid_shape("12345678-1234-1234-1234-123456789abx"));
    auto field = [](std::string& bytes, const std::string& value) {
        for (unsigned i=0;i<4;++i) bytes.push_back(static_cast<char>((value.size()>>(8*i))&255));
        bytes += value;
    };
    std::string binary;
    field(binary,"12345678-1234-1234-1234-123456789abc");
    field(binary,"QA_CUSTOM");
    binary.append("\1\0\0\1\0",5);
    field(binary,"%RELEASE_YEAR%");
    std::vector<legacy_mapping_row> rows;
    assert(has_legacy_mapping_prefix(binary));
    assert(!has_legacy_mapping_prefix("[{\"guid\":"));
    assert(parse_legacy_mapping_rows(binary,rows) && rows.size()==1 &&
           rows[0].name=="QA_CUSTOM" && rows[0].flags[0] && rows[0].flags[3]);
    const auto preserved = rows[0].script;
    for (std::size_t i=0;i<binary.size();++i)
        assert(!parse_legacy_mapping_rows(std::string_view(binary).substr(0,i),rows));
    assert(!parse_legacy_mapping_rows(binary+std::string("\xff\xff\xff\x7f",4),rows));
    assert(rows.size()==1 && rows[0].script==preserved);
    auto invalid_flag=binary;
    invalid_flag[4+36+4+9]=2;
    assert(!parse_legacy_mapping_rows(invalid_flag,rows));
    std::string old;
    field(old,"OLD_FIELD"); old.append("\1\0\0\0\0",5); field(old,"");
    assert(parse_legacy_mapping_rows(old,rows) && rows[0].guid.empty() && rows[0].script.empty());
}
