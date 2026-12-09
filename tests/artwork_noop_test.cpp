#include <cassert>
#include <algorithm>
#include <cstddef>
#include <cstring>
#include <stdexcept>
#include <utility>
#include <string>
#include <vector>
#include <memory>
// Simulate Windows.h's min() macro during SDK header compilation.
#define min(a,b) forbidden_windows_min_macro
#include "../discogger_artwork_noop.h"
#include "../discogger_metadata_targets.h"
#include "artwork_recovery_review_fixture.h"
#undef min

using discogger_write_safety::artwork_bytes_equal;
using discogger_write_safety::artwork_stream_matches;
// Exercise exactly the helper used by both production artwork writers.
void commit_readback_cases() {
    using discogger_write_safety::artwork_commit_result;
    using discogger_write_safety::commit_artwork_with_readback;
    const std::string expected = "synthetic-cover";
    for (int mode = 0; mode < 8; ++mode) {
        std::string disk = mode == 0 ? expected : "original-cover";
        int commits = 0, reads = 0;
        struct aborted {};
        bool failed = false, cancelled = false;
        auto outcome = artwork_commit_result::unverified;
        try {
            outcome = commit_artwork_with_readback([&]() {
                if (disk == expected) return false;
                ++commits;
                if (mode == 3) throw std::runtime_error("commit failed");
                if (mode != 2) disk = expected;
                if (mode == 6) disk.back() = 'x';
                if (mode == 7) disk.clear();
                return true;
            }, [&]() {
                ++reads;
                if (mode == 4) throw std::runtime_error("readback failed");
                if (mode == 5) throw aborted{};
                return artwork_bytes_equal(disk.data(),disk.size(),expected.data(),expected.size());
            });
        } catch (const std::runtime_error&) { failed = true; }
          catch (const aborted&) { cancelled = true; }
        assert(commits == (mode == 0 ? 0 : 1));
        assert(reads == (mode == 0 || mode == 3 ? 0 : 1));
        assert(failed == (mode == 3 || mode == 4));
        assert(cancelled == (mode == 5));
        if (mode == 0) assert(outcome == artwork_commit_result::unchanged && disk == expected);
        if (mode == 1) assert(outcome == artwork_commit_result::verified && disk == expected);
        if (mode == 2 || mode == 6 || mode == 7) assert(outcome == artwork_commit_result::unverified);
        if (mode == 4 || mode == 5) assert(disk == expected); // already committed; not rolled back
    }
}
void artwork_selection_cases() {
    struct block { std::uint32_t save = 0, embed = 0; };
    using discogger_write_safety::artwork_flag_at;
    std::vector<block> source(2);
    source[0].save = std::uint32_t{1} << 30;
    source[1].embed = 1;
    const auto captured = source;
    source[0].save = 0;
    source[1].embed = 0;
    source.resize(3);
    source[2].save = 1;
    assert(artwork_flag_at(captured, 30, 31, &block::save));
    assert(!artwork_flag_at(captured, 30, 31, &block::embed));
    assert(artwork_flag_at(captured, 31, 31, &block::embed));
    assert(!artwork_flag_at(captured, 31, 31, &block::save));
    // Runtime invalid indices exercise the same branch without GCC 14's
    // constant-propagated vector/member-pointer false array-bounds diagnostic.
    volatile std::size_t missing = 62;
    volatile std::size_t extreme = static_cast<std::size_t>(-1);
    assert(!artwork_flag_at(captured, missing, 31, &block::save));
    assert(artwork_flag_at(source, 62, 31, &block::save));
    assert(!artwork_flag_at(captured, extreme, 31, &block::save));
    assert(!artwork_flag_at(captured, 0, 0, &block::save));
    assert(!artwork_flag_at(captured, 0, 33, &block::save));
    assert(!artwork_flag_at(std::vector<block>{}, 0, 31, &block::save));
    assert(captured.size() == 2);
}
void destination_claim_cases() {
    using namespace discogger_write_safety;
    using claim = artwork_sidecar_claim;
    artwork_journal journal;
    assert(journal.claim_sidecar("C:/Music/Cover.jpg", "synthetic-A") == claim::first);
    assert(journal.claim_sidecar("c:/music/cover.JPG", "synthetic-A") == claim::same_source);
    assert(journal.claim_sidecar(R"(C:\Music\Cover.jpg)", "synthetic-A") == claim::same_source);
    assert(journal.claim_sidecar("FILE://C:/Music/Cover.jpg", "synthetic-A") == claim::same_source);
    assert(journal.claim_sidecar("c:/music/cover.jpg", "synthetic-B") == claim::conflict);
    assert(journal.claim_sidecar("c:/music/cover.jpg", "synthetic-A") == claim::same_source);
    assert(journal.claim_sidecar("c:/music/back.jpg", "synthetic-B") == claim::first);
    assert(journal.claim_sidecar("c:/music/unknown.jpg", "") == claim::first);
    assert(journal.claim_sidecar("c:/music/unknown.jpg", "") == claim::conflict);
    assert(journal.claim_sidecar("c:/music/unknown.jpg", "synthetic-A") == claim::conflict);
    assert(journal.claim_sidecar("", "synthetic-A") == claim::conflict);
    assert(journal.claim_sidecar(nullptr, "synthetic-A") == claim::conflict);
    // Claims alone do not allege any write or commit.
    assert(journal.entries().empty());
}
void receipt_cases() {
    using namespace discogger_write_safety;
    using state = artwork_receipt_state;
    const state expected[] = {state::unchanged, state::verified, state::preflight,
        state::mutation_started, state::commit_returned, state::commit_returned,
        state::commit_returned, state::preflight};
    for (int mode=0; mode<8; ++mode) {
        artwork_journal journal;
        auto& receipt = journal.begin("sidecar", "synthetic.jpg");
        int commits=0, reads=0;
        struct aborted {};
        bool failed=false, cancelled=false;
        auto result = artwork_commit_result::unverified;
        try {
            result = commit_artwork_with_readback([&]() {
                if (mode == 0) return false;
                if (mode == 2) throw std::runtime_error("read failed before mutation");
                if (mode == 7) throw aborted{};
                artwork_mutation_started(&receipt);
                ++commits;
                if (mode == 3) throw std::runtime_error("write failed");
                return true;
            }, [&]() {
                ++reads;
                if (mode == 4) throw std::runtime_error("readback failed");
                if (mode == 5) throw aborted{};
                return mode != 6;
            }, &receipt);
        } catch (const std::runtime_error&) { failed=true; }
          catch (const aborted&) { cancelled=true; }
        assert(journal.entries().size()==1 && receipt.state==expected[mode]);
        assert(commits==(mode==0 || mode==2 || mode==7 ? 0 : 1));
        assert(reads==(mode==1 || mode==4 || mode==5 || mode==6 ? 1 : 0));
        assert(failed==(mode==2 || mode==3 || mode==4));
        assert(cancelled==(mode==5 || mode==7));
        if(mode==0) assert(result==artwork_commit_result::unchanged);
        if(mode==1) assert(result==artwork_commit_result::verified);
        if(mode==6) assert(result==artwork_commit_result::unverified);
    }
    // A later failure must not rewrite earlier verified/no-op receipts.
    artwork_journal batch;
    batch.begin("sidecar", "first.jpg").state=state::verified;
    batch.begin("embedded front", "second.flac").state=state::unchanged;
    batch.skip_existing("protected.jpg");
    for (int i=0; i<12; ++i) batch.begin("sidecar", "other.jpg").state=state::verified;
    batch.begin("embedded back", "uncertain\n.flac").state=state::mutation_started;
    batch.begin("embedded back", "readback.flac").state=state::commit_returned;
    batch.begin("sidecar", "preflight.jpg");
    const auto report=artwork_failure_report(batch);
    assert(batch.entries().size()==18 && batch.entries()[0].state==state::verified);
    assert(report.find("verified=13; identical=1; protected=1; writer not started=1; uncertain mutation=1; unverified commit=1.")!=std::string::npos);
    assert(report.find("uncertain?.flac")<report.find("first.jpg"));
    assert(report.find("readback.flac")<report.find("first.jpg"));
    assert(report.find("Additional receipts not shown: 6")!=std::string::npos);
    assert(artwork_failure_report(artwork_journal{}).find("verified=0")!=std::string::npos);
    assert(artwork_report_field(std::string(2049,'x'))=="<long destination omitted>");
    assert(artwork_report_target("https://user:password@example.invalid/a?token=hidden") == "<non-local or ambiguous destination omitted>");
    assert(artwork_report_target("file://example.invalid/a?token=hidden") == "<non-local or ambiguous destination omitted>");
    assert(artwork_report_target("file://C:/Music/cover.jpg") == "file://C:/Music/cover.jpg");
    assert(artwork_report_target("C:/Music/cover.jpg") == "C:/Music/cover.jpg");
    artwork_journal private_target;
    private_target.begin("sidecar", "https://user:password@example.invalid/a?token=hidden").state=state::mutation_started;
    const auto private_report=artwork_failure_report(private_target);
    assert(private_report.find("<non-local or ambiguous destination omitted>")!=std::string::npos);
    assert(private_report.find("password")==std::string::npos && private_report.find("token=hidden")==std::string::npos);
    assert(artwork_report_field("\tA\rB\n")=="?A?B?");
}
void artwork_batch_plan_cases() {
    using namespace discogger_write_safety;
    using admission = artwork_plan_admission;
    using phase = artwork_plan_phase;
    assert(artwork_plan_path_key("file://C:/Music/Cover.jpg") == R"(c:\music\cover.jpg)");
    assert(artwork_plan_path_key(R"(file://\\NAS\Music\cover.jpg)") == R"(\\nas\music\cover.jpg)");
    for (const char* bad : {"", "cover.jpg", "C:cover.jpg", "C:/Music/../cover.jpg",
         "C:/Music/./cover.jpg", "C:/Music/cover.jpg.", "C:/Music/cover.jpg ",
         "C:/Music/cover.jpg:stream", "C:/Music//cover.jpg", "C:/Music/NUL.jpg",
         "C:/Music/COM1.jpg", "https://example.invalid/cover.jpg", "file://host/cover.jpg",
         R"(\\?\C:\Music\cover.jpg)", R"(\\nas\share)", "C:/Music/"})
        assert(artwork_plan_path_key(bad).empty());
    // All admission errors, including the last target, block every action.
    for (int mode = 0; mode < 7; ++mode) {
        artwork_journal journal;
        artwork_batch_plan plan(journal);
        int writes=0, refreshes=0;
        auto action=[&](){++writes; return true;};
        assert(plan.protect_physical("C:/music/a.flac"));
        assert(plan.protect_physical("C:/music/b.flac"));
        assert(plan.stage("C:/music/cover.jpg", "", "image-A", false, 0, action) == admission::added);
        assert(plan.stage("C:/music/a.flac", "front", "image-A", true, 1, action) == admission::added);
        assert(plan.stage("C:/music/b.flac", "front", "image-B", true, 2, action) == admission::added);
        assert(writes==0 && refreshes==0);
        if (mode == 0) assert(plan.stage("C:/MUSIC/cover.JPG", "", "image-B", false, 3, action)==admission::rejected);
        if (mode == 1) assert(plan.stage("C:/music/cover.jpg", "", "image-A", true, 3, action)==admission::rejected);
        if (mode == 2) assert(plan.stage("C:/music/a.flac", "front", "image-B", true, 3, action)==admission::rejected);
        if (mode == 3) assert(plan.stage("C:/music/b.flac", "", "image-B", true, 3, action)==admission::rejected);
        if (mode == 4) assert(plan.stage("C:/music/unknown.flac", "front", "image-B", true, 3, action)==admission::rejected);
        if (mode == 5) assert(plan.stage("C:/music/back.jpg", "", "", true, 3, action)==admission::rejected);
        if (mode == 6) assert(!plan.protect_physical("C:/music/c.flac"));
        assert(plan.phase()==phase::rejected);
        bool blocked=false;
        try { plan.execute([](){}, [&](std::size_t){++refreshes;}); }
        catch(const std::logic_error&) { blocked=true; }
        assert(blocked && writes==0 && refreshes==0 && !journal.plan_sealed() && journal.plan_dispatched()==0);
    }
    // Deduplication preserves every refresh index, but executes a unique target once.
    artwork_journal success;
    artwork_batch_plan plan(success);
    int writes=0;
    std::vector<std::size_t> refreshed;
    auto action=[&](){++writes;return true;};
    assert(plan.protect_physical("C:/music/a.flac"));
    assert(plan.stage("C:/music/cover.jpg", "", "image-A", false, 0, action)==admission::added);
    assert(plan.stage(R"(FILE://C:\music\cover.jpg)", "", "image-A", false, 4, action)==admission::duplicate);
    assert(plan.stage("C:/music/cover.jpg", "", "image-A", false, 4, action)==admission::duplicate);
    assert(plan.stage("C:/music/a.flac", "front", "image-A", true, 1, action)==admission::added);
    assert(plan.stage("C:/music/a.flac", "back", "image-B", true, 2, action)==admission::added);
    assert(plan.stage("C:/music/protected.jpg", "", "image-A", false, 3, [](){return false;})==admission::added);
    assert(writes==0 && success.plan_size()==4 && !success.plan_sealed());
    plan.execute([](){}, [&](std::size_t i){refreshed.push_back(i);});
    assert(writes==3 && (refreshed==std::vector<std::size_t>{0,4,1,2}) && plan.phase()==phase::finished);
    assert(success.plan_sealed() && success.plan_dispatched()==4);
    bool repeated=false;
    try {plan.execute([](){}, [](std::size_t){});} catch(const std::logic_error&){repeated=true;}
    assert(repeated && writes==3);
    // Folded lexical keys are collision guards, not equality proofs.
    // Test both same and distinct synthetic native identities as well as
    // absent targets and a case-variant embedded destination.
    assert(artwork_plan_path_spelling(R"(FILE://C:\Music\Cover.jpg)") ==
           artwork_plan_path_spelling("C:/Music/Cover.jpg"));
    assert(artwork_plan_path_spelling("C:/Music/Cover.jpg") !=
           artwork_plan_path_spelling("C:/Music/cover.jpg"));
    for (int mode = 0; mode < 4; ++mode) {
        artwork_journal collision;
        int writes_case = 0, prepares_case = 0;
        auto native_id = [&](const char* path) -> std::string {
            if (mode == 2) return {};
            if (mode == 1) return std::string(path);
            return "same-native-object";
        };
        auto prospective_id = [&](const char* path) -> std::string {
            return mode == 1 ? std::string(path) : "same-prospective-object";
        };
        artwork_batch_plan batch(collision, native_id, prospective_id);
        auto action_case = [&](){++writes_case; return true;};
        auto prepare_case = [&](){++prepares_case;};
        if (mode == 3) {
            assert(batch.protect_physical("C:/Music/Track.flac"));
            assert(batch.stage("C:/Music/track.flac", "front", "A", true, 0,
                               action_case, prepare_case) == admission::rejected);
        } else {
            assert(batch.stage("C:/Music/Cover.jpg", "", "A", true, 0,
                               action_case, prepare_case) == admission::added);
            assert(batch.stage("C:/Music/cover.jpg", "", "A", true, 1,
                               action_case, prepare_case) == admission::rejected);
        }
        bool denied = false;
        try { batch.execute([](){}, [](std::size_t){}); }
        catch (const std::logic_error&) { denied = true; }
        assert(denied && batch.phase() == phase::rejected &&
               writes_case == 0 && prepares_case == 0 && collision.plan_dispatched() == 0);
    }
    // A future file cannot also be a future parent directory.
    // Test both orders, nested paths and case-folded components; siblings
    // with a common string prefix must remain independent.
    for (int mode = 0; mode < 4; ++mode) {
        artwork_journal hierarchy;
        artwork_batch_plan batch(hierarchy);
        int writes_tree = 0, prepares_tree = 0;
        auto action_tree = [&](){++writes_tree; return true;};
        auto prepare_tree = [&](){++prepares_tree;};
        const char* first = mode == 0 ? "C:/art/cover.jpg" :
                            mode == 1 ? "C:/art/cover.jpg/deep/front.jpg" :
                            mode == 2 ? "C:/ART/COVER.JPG" : "C:/art/cover.jpg";
        const char* second = mode == 0 ? "C:/art/cover.jpg/deep/front.jpg" :
                             mode == 1 ? "C:/art/cover.jpg" :
                             mode == 2 ? "C:/art/cover.jpg/front.jpg" : "C:/art/cover.jpg2/front.jpg";
        assert(batch.stage(first, "", "A", true, 0, action_tree, prepare_tree) == admission::added);
        const auto status = batch.stage(second, "", "B", true, 1, action_tree, prepare_tree);
        assert(status == (mode == 3 ? admission::added : admission::rejected));
        bool denied = false;
        try { batch.execute([](){}, [](std::size_t){}); }
        catch (const std::logic_error&) { denied = true; }
        assert(denied == (mode != 3));
        assert(writes_tree == (mode == 3 ? 2 : 0) && prepares_tree == writes_tree);
        assert(hierarchy.plan_dispatched() == static_cast<std::size_t>(writes_tree));
    }
    // Stop before dispatch or after a partial commit; no replay of earlier work.
    for (int mode=0;mode<3;++mode) {
        artwork_journal partial;
        artwork_batch_plan batch(partial);
        int writes2=0, checks=0;
        struct aborted{};
        assert(batch.stage("C:/a.jpg", "", "A", true, 0, [&](){++writes2;return true;})==admission::added);
        assert(batch.stage("C:/b.jpg", "", "B", true, 1, [&]() -> bool {++writes2;throw std::runtime_error("writer failed");})==admission::added);
        assert(batch.stage("C:/c.jpg", "", "C", true, 2, [&](){++writes2;return true;})==admission::added);
        bool failed=false;
        try { batch.execute([&](){++checks;if((mode==0 && checks==1)||(mode==1 && checks==3))throw aborted{};}, [](std::size_t){}); }
        catch(const aborted&){failed=true;}catch(const std::runtime_error&){failed=true;}
        assert(failed && batch.phase()==phase::failed && partial.plan_sealed());
        assert(writes2==mode && partial.plan_dispatched()==static_cast<std::size_t>(mode));
        bool replay=false;
        try {batch.execute([](){}, [](std::size_t){});}catch(const std::logic_error&){replay=true;}
        assert(replay && writes2==mode);
        assert(artwork_failure_report(partial).find("not dispatched="+std::to_string(3-mode))!=std::string::npos);
    }
    artwork_journal frozen_journal;
    artwork_batch_plan frozen(frozen_journal);
    std::string source="image-original", destination="C:/original.jpg", written;
    assert(frozen.stage(destination.c_str(), "", source.c_str(), true, 0,
        [source,destination,&written](){written=destination+"|"+source;return true;})==admission::added);
    source="image-other"; destination="C:/other.jpg";
    frozen.execute([](){}, [](std::size_t){});
    assert(written=="C:/original.jpg|image-original");
    artwork_journal aliases;
    artwork_batch_plan duplicate_media(aliases);
    assert(duplicate_media.protect_physical("C:/music/a.flac"));
    assert(!duplicate_media.protect_physical("file://C:/MUSIC/A.FLAC"));
    assert(duplicate_media.phase()==phase::rejected);
}

void artwork_native_plan_cases() {
    using namespace discogger_write_safety;
    using admission = artwork_plan_admission;
    using phase = artwork_plan_phase;
    // Mixed metadata-write/no-op selection: the complete review witness
    // remains required after tag completion and at artwork plan admission.
    {
        const std::vector<std::string> expected{"first", "second"};
        std::vector<std::string> reviewed{"unchanged"};
        assert(capture_reviewed_artwork_identities(2, [&](std::size_t i){return expected[i];}, reviewed));
        assert(reviewed == expected);
        assert(!capture_reviewed_artwork_identities(2, [](std::size_t){return std::string("duplicate");}, reviewed));
        assert(reviewed == expected);
        assert(!capture_reviewed_artwork_identities(2, [](std::size_t i){return i ? std::string{} : std::string("first");}, reviewed));
        assert(!capture_reviewed_artwork_identities(0, [](std::size_t){return std::string{};}, reviewed));
        assert(reviewed == expected);
        const char* paths[] = {"C:/first.mp3", "C:/second.flac"};
        const auto path_at = [&](std::size_t i){return paths[i];};
        std::map<std::string,std::string> ids{{paths[0],expected[0]}, {paths[1],expected[1]}};
        const auto identify = [&](const char* path){return ids.at(path);};
        assert(reviewed_artwork_identities_match(reviewed, 2, path_at, identify));
        assert(!reviewed_artwork_identities_match(reviewed, 1, path_at, identify));
        assert(!reviewed_artwork_identities_match(reviewed, 0, path_at, identify));
        for (std::size_t i = 0; i < 2; ++i) {
            // Both the submitted and the untouched target can be rebound.
            ids[paths[i]] = "replacement";
            assert(!reviewed_artwork_identities_match(reviewed, 2, path_at, identify));
            artwork_journal journal;
            artwork_batch_plan batch(journal, identify);
            if (i) assert(batch.protect_physical(paths[0], &reviewed[0]));
            assert(!batch.protect_physical(paths[i], &reviewed[i]));
            assert(batch.phase() == phase::rejected);
            ids[paths[i]] = expected[i];
        }
        ids[paths[1]] = expected[0];
        assert(!reviewed_artwork_identities_match(reviewed, 2, path_at, identify));
        ids[paths[1]].clear();
        assert(!reviewed_artwork_identities_match(reviewed, 2, path_at, identify));
        ids[paths[1]] = expected[1];
        artwork_journal no_provider;
        artwork_batch_plan no_identity(no_provider);
        assert(!no_identity.protect_physical(paths[0], &reviewed[0]));
        artwork_journal ready;
        artwork_batch_plan admitted(ready, identify);
        assert(admitted.protect_physical(paths[0], &reviewed[0]));
        assert(admitted.protect_physical(paths[1], &reviewed[1]));
        int dispatched = 0;
        assert(admitted.stage(paths[0], "front", "image", true, 0, [&]{++dispatched;return true;}) == admission::added);
        // Replacement after admission still fails the original final checks.
        ids[paths[1]] = "replacement";
        bool refused = false;
        try { admitted.execute([]{}, [](std::size_t){}); } catch (const artwork_identity_error&) { refused = true; }
        assert(refused && dispatched == 0);
    }
    for (int mode = 0; mode < 13; ++mode) {
        std::map<std::string,std::string> ids = {{"C:/media.bin","media"}, {"C:/alias.bin","media"},
            {"C:/cover.jpg","cover"}, {"C:/cover-alias.jpg","cover"}, {"C:/new.jpg",""}};
        bool fail_lookup=false;
        auto identity=[&](const char* path) {
            if (fail_lookup) throw std::runtime_error("identity unavailable");
            return ids.at(path);
        };
        artwork_journal journal;
        artwork_batch_plan plan(journal, identity);
        int writers=0,refreshes=0;
        auto action=[&](){++writers;return true;};
        if (mode == 12) {
            ids["C:/media.bin"]="";
            assert(!plan.protect_physical("C:/media.bin"));
        } else {
            assert(plan.protect_physical("C:/media.bin"));
            if (mode == 1) assert(!plan.protect_physical("C:/alias.bin"));
            else if (mode == 2) assert(plan.stage("C:/alias.bin","","A",true,0,action)==admission::rejected);
            else {
                assert(plan.stage("C:/cover.jpg","","A",true,0,action)==admission::added);
                if (mode == 3) assert(plan.stage("C:/cover-alias.jpg","","A",true,1,action)==admission::rejected);
                if (mode == 4) ids["C:/media.bin"]="replacement";
                if (mode == 5) ids["C:/cover.jpg"]="replacement";
                if (mode == 6) {
                    assert(plan.stage("C:/new.jpg","","A",true,1,action)==admission::added);
                    ids["C:/new.jpg"]="created";
                }
                if (mode == 7) ids["C:/cover.jpg"]="";
                if (mode == 8) fail_lookup=true;
                if (mode == 9) {
                    ids["C:/cover.jpg"]="replacement";
                    bool rejected=false;
                    try { plan.stage("C:/cover.jpg","","A",true,1,action); }
                    catch(const std::runtime_error&){rejected=true;}
                    assert(rejected && plan.phase()==phase::rejected);
                }
                if (mode == 10) assert(plan.stage("C:/media.bin","front","A",true,1,action)==admission::added);
                if (mode == 11) assert(plan.stage("C:/cover.jpg","","A",true,1,action)==admission::duplicate);
            }
        }
        bool denied=false;
        try { plan.execute([](){},[&](std::size_t){++refreshes;}); }
        catch(const std::exception&){denied=true;}
        const bool valid=mode==0||mode==10||mode==11;
        assert(denied!=valid);
        if (!valid) assert(writers==0&&refreshes==0&&journal.plan_dispatched()==0);
        else assert(writers==(mode==10?2:1)&&refreshes==(mode==0?1:2));
    }
}


void artwork_destination_plan_cases() {
    using namespace discogger_write_safety;
    using admission = artwork_plan_admission;
    for (int mode=0;mode<8;++mode) {
        std::map<std::string,std::string> ids={{"C:/cover.jpg","parent:leaf"},{"C:/alias.jpg","parent:leaf"}};
        bool failed_lookup=false;
        artwork_journal journal;
        int writers=0,refreshes=0;
        artwork_batch_plan plan(journal,[](const char* path) {return std::string(path)=="C:/media.bin" ? std::string("existing-media") : std::string();},
            [&](const char* path) {
                if(failed_lookup) throw artwork_identity_error("destination lookup failed");
                return ids.at(path);
            });
        auto action=[&](){++writers;return true;};
        bool denied=false;
        try {
            if(mode==7) {
                assert(plan.protect_physical("C:/media.bin"));
                failed_lookup=true; // embedded slots must not query sidecar parents
                assert(plan.stage("C:/media.bin","front","A",true,0,action)==admission::added);
            } else {
                if(mode==2) ids["C:/cover.jpg"]="";
                assert(plan.stage("C:/cover.jpg","","A",true,0,action)==admission::added);
                if(mode==0) assert(plan.stage("C:/alias.jpg","","A",true,1,action)==admission::rejected);
                if(mode==1) ids["C:/cover.jpg"]="replacement-parent:leaf";
                if(mode==3) failed_lookup=true;
                if(mode==4) assert(plan.stage("C:/cover.jpg","","A",true,1,action)==admission::duplicate);
                if(mode==5) {
                    ids["C:/alias.jpg"]="parent:other-leaf";
                    assert(plan.stage("C:/alias.jpg","","A",true,1,action)==admission::added);
                }
                if(mode==6) {
                    ids["C:/cover.jpg"]="replacement-parent:leaf";
                    bool rejected=false;
                    try {plan.stage("C:/cover.jpg","","A",true,1,action);}
                    catch(const artwork_identity_error&){rejected=true;}
                    assert(rejected&&plan.phase()==artwork_plan_phase::rejected);
                }
            }
            plan.execute([](){},[&](std::size_t){++refreshes;});
        } catch(const std::exception&) {denied=true;}
        const bool valid=mode==4||mode==5||mode==7;
        assert(denied!=valid);
        if(!valid) assert(writers==0&&refreshes==0&&journal.plan_dispatched()==0);
        else assert(writers==(mode==5?2:1)&&refreshes==(mode==7?1:2));
    }
}

void artwork_version_plan_cases() {
    using namespace discogger_write_safety;
    using admission=artwork_plan_admission;
    for(int mode=0;mode<10;++mode) {
        std::map<std::string,std::string> versions={{"C:/media.bin","media-v1"},{"C:/cover.jpg","cover-v1"},{"C:/new.jpg",""}};
        bool failed_lookup=false;
        artwork_journal journal;
        artwork_batch_plan plan(journal,{}, {},[&](const char* path) {
            if(failed_lookup) throw artwork_identity_error("file state unavailable");
            return versions.at(path);
        });
        int writers=0,refreshes=0;
        auto action=[&](){++writers;return true;};
        bool denied=false;
        try {
            if(mode==5) versions["C:/media.bin"]="";
            const bool protected_media=plan.protect_physical("C:/media.bin");
            assert(protected_media!=(mode==5));
            if(mode!=5) {
                if(mode==9) failed_lookup=true;
                assert(plan.stage("C:/cover.jpg","","A",true,0,action)==admission::added);
                if(mode==1) versions["C:/media.bin"]="media-v2";
                if(mode==2) versions["C:/cover.jpg"]="cover-v2";
                if(mode==3) {
                    versions["C:/cover.jpg"]="cover-v2";
                    bool rejected=false;
                    try {plan.stage("C:/cover.jpg","","A",true,1,action);}
                    catch(const artwork_identity_error&){rejected=true;}
                    assert(rejected&&plan.phase()==artwork_plan_phase::rejected);
                }
                if(mode==4) failed_lookup=true;
                if(mode==6||mode==8) assert(plan.stage("C:/new.jpg","","A",true,1,action)==admission::added);
                if(mode==8) versions["C:/new.jpg"]="new-file";
                if(mode==7) {
                    assert(plan.stage("C:/media.bin","front","A",true,1,action)==admission::added);
                    assert(plan.stage("C:/media.bin","back","B",true,2,action)==admission::added);
                }
            }
            plan.execute([](){},[&](std::size_t){++refreshes;});
        } catch(const std::exception&){denied=true;}
        const bool valid=mode==0||mode==6||mode==7;
        assert(denied!=valid);
        if(!valid) assert(writers==0&&refreshes==0&&journal.plan_dispatched()==0);
        else assert(writers==(mode==7?3:(mode==6?2:1))&&refreshes==writers);
    }
}

void artwork_preparation_cases() {
    using namespace discogger_write_safety;
    using admission=artwork_plan_admission;
    for(int mode=0;mode<10;++mode) {
        std::string id="id-a",destination="destination-a",version="state-a";
        bool aborted=false;
        struct cancelled {};
        int prepared=0,writers=0,refreshes=0;
        artwork_journal journal;
        artwork_batch_plan plan(journal,[&](const char* path) {return std::string(path)=="C:/a.jpg"?id:std::string("id-b");},
            [&](const char* path) {return std::string(path)=="C:/a.jpg"?destination:std::string("destination-b");},
            [&](const char* path) {return std::string(path)=="C:/a.jpg"?version:std::string("state-b");});
        auto action=[&](){assert(prepared==(mode==8?0:2));++writers;return mode!=9;};
        auto prepare_a=[&](){++prepared;if(mode==7)throw std::runtime_error("first preparation failed");};
        auto prepare_b=[&](){
            ++prepared;
            if(mode==1)throw std::runtime_error("late preparation failed");
            if(mode==2)aborted=true;
            if(mode==3)version="changed-state";
            if(mode==4)id="changed-object";
            if(mode==5)destination="changed-parent";
        };
        assert(plan.stage("C:/a.jpg","","A",true,0,action,mode==8?std::function<void()>{}:prepare_a)==admission::added);
        if(mode!=8) {
            assert(plan.stage("C:/a.jpg","","A",true,1,action,[&](){assert(false);})==admission::duplicate);
            assert(plan.stage("C:/b.jpg","","B",true,2,action,prepare_b)==admission::added);
        }
        if(mode==6)assert(plan.stage("C:/a.jpg","","conflict",true,3,action,prepare_a)==admission::rejected);
        assert(prepared==0&&writers==0); // staging and deduplication never prepare
        bool denied=false;
        try {plan.execute([&](){if(aborted)throw cancelled{};},[&](std::size_t){++refreshes;});}
        catch(const cancelled&){denied=true;}catch(const std::exception&){denied=true;}
        const bool valid=mode==0||mode==8||mode==9;
        assert(denied!=valid);
        if(!valid)assert(writers==0&&refreshes==0&&journal.plan_dispatched()==0);
        else assert(writers==(mode==8?1:2)&&refreshes==(mode==9?0:(mode==8?1:3)));
        if(mode==6)assert(prepared==0);
        if(mode==7)assert(prepared==1);
        if(valid) {
            const int prior=prepared;
            bool repeated=false;
            try{plan.execute([](){},[](std::size_t){});}catch(const std::logic_error&){repeated=true;}
            assert(repeated&&prepared==prior);
        }
    }
}

void artwork_identity_lifetime_case() {
    using namespace discogger_write_safety;
    bool released=false;
    struct probe {
        bool& flag;
        explicit probe(bool& value):flag(value){}
        ~probe(){flag=true;}
    };
    auto owned=std::make_shared<probe>(released);
    std::weak_ptr<probe> weak=owned;
    artwork_journal journal;
    artwork_batch_plan plan(journal,[owned](const char*) {
        assert(!owned->flag); return std::string("file-object");
    },[owned](const char*) {
        assert(!owned->flag); return std::string("destination-object");
    },[owned](const char*) {
        assert(!owned->flag); return std::string("file-state");
    });
    owned.reset();
    int writers=0;
    assert(plan.stage("C:/cover.jpg","","image",true,0,[&]() {
        assert(released&&weak.expired()); ++writers; return true;
    })==artwork_plan_admission::added);
    assert(!released);
    plan.execute([](){},[](std::size_t){});
    assert(released&&weak.expired()&&writers==1);
}

void artwork_terminal_provider_lifetime_cases() {
    using namespace discogger_write_safety;
    for (int mode=0;mode<7;++mode) {
        bool released=false, prepared=false;
        struct reservation {
            bool& released;
            explicit reservation(bool& value):released(value){}
            ~reservation(){released=true;}
        };
        auto owned=std::make_shared<reservation>(released);
        std::weak_ptr<reservation> weak=owned;
        const auto provider=[&](int changed_mode,const char* initial) {
            return [&,owned,changed_mode,initial](const char*) {
                assert(!released);
                return std::string(prepared&&mode==changed_mode?"changed":initial);
            };
        };
        artwork_journal journal;
        artwork_batch_plan plan(journal,provider(2,"object"),provider(3,"destination"),provider(4,"state"));
        owned.reset();
        int writers=0;
        auto write=[&](){assert(released&&weak.expired());++writers;if(mode==5)throw std::runtime_error("writer failed");return true;};
        assert(plan.stage("C:/cover.jpg","","A",true,0,write,[&](){
            assert(!released&&!weak.expired());prepared=true;
            if(mode==1)throw std::runtime_error("prepare failed");
        })==artwork_plan_admission::added);
        assert(!released);
        if(mode==0) {
            assert(plan.stage("C:/cover.jpg","","conflict",true,1,write)==artwork_plan_admission::rejected);
            assert(released&&weak.expired());
        }
        bool denied=false;
        try{plan.execute([](){},[](std::size_t){});}catch(const std::exception&){denied=true;}
        assert(denied==(mode!=6)&&released&&weak.expired());
        assert(writers==(mode>=5?1:0));
        assert(plan.phase()==(mode==0?artwork_plan_phase::rejected:(mode==6?artwork_plan_phase::finished:artwork_plan_phase::failed)));
    }
}

void artwork_recovery_review_cases() {
    using namespace discogger_write_safety;
    using state = artwork_operation_state;
    using admission = artwork_plan_admission;
    artwork_recovery_review review;
    int confirmations = 0;
    auto deny = [&](const char*) { ++confirmations; return false; };
    assert(review.approve_new_request(deny) && confirmations == 0);
    for (int mode = 0; mode < 6; ++mode) {
        artwork_journal journal;
        artwork_batch_plan plan(journal);
        int writes = 0, prepares = 0;
        assert(plan.stage("C:/first.jpg", "", "private-source-A", true, 0,
            [&](){++writes;return true;}, [&](){++prepares;}) == admission::added);
        assert(plan.stage("C:/first.jpg", "", "private-source-A", true, 4,
            [&](){++writes;return true;}) == admission::duplicate);
        assert(plan.stage("C:/second.jpg", "", "private-source-B", true, 1,
            [&](){++writes;if(mode==1)throw std::runtime_error("dispatch failure");return false;},
            [&](){++prepares;if(mode==0)throw std::runtime_error("prepare failure");}) == admission::added);
        assert(plan.stage("C:/third.jpg", "", "private-source-C", true, 2,
            [&](){++writes;return true;}) == admission::added);
        assert(journal.operations().size() == 3 && journal.operations()[2].state == state::planned);
        bool failed = false;
        int refreshes = 0;
        try {
            plan.execute([&](){if(mode==2 && writes==1)throw std::runtime_error("cancelled");},
                [&](std::size_t){++refreshes;if(mode==3)throw std::runtime_error("refresh failure");});
        } catch (const std::runtime_error&) { failed=true; }
        assert(failed == (mode<4));
        const auto& ops = journal.operations();
        if (mode==0) assert(writes==0 && prepares==2 && ops[0].state==state::prepared &&
                            ops[1].state==state::preparing && ops[2].state==state::planned);
        if (mode==1) assert(writes==2 && ops[0].state==state::action_returned &&
                            ops[1].state==state::dispatching && ops[2].state==state::prepared);
        if (mode==2 || mode==3) assert(writes==1 && ops[0].state==state::action_returned &&
                                      ops[1].state==state::prepared && ops[2].state==state::prepared);
        if (mode>=4) assert(writes==3 && ops[0].state==state::action_returned &&
                            ops[1].state==state::skipped && ops[2].state==state::action_returned);
        if (!failed) continue;
        review.remember_failed(journal);
        if (mode==0) { assert(!review.pending());continue; }
        assert(review.pending());
        assert(!review.approve_new_request(deny) && review.pending());
        bool seen = false;
        assert(!review.approve_new_request([&](const char* message) -> bool {
            const std::string report(message);
            seen = report.find("C:/first.jpg") != std::string::npos &&
                   report.find("C:/third.jpg") != std::string::npos &&
                   report.find("private-source") == std::string::npos &&
                   report.find("not dispatched") != std::string::npos;
            throw std::runtime_error("dialog failure");
        }) && seen && review.pending());
        // A no-dispatch failure cannot clear an earlier incomplete-write review.
        artwork_journal empty;
        review.remember_failed(empty);
        assert(review.pending());
        assert(review.approve_new_request([](const char*){return true;}) && !review.pending());
        bool replay=false;
        try {plan.execute([](){},[](std::size_t){});} catch(const std::logic_error&){replay=true;}
        assert(replay);
    }
    assert(confirmations==3);
}

// Exercise the real plan's durable boundary, not a second implementation.
void artwork_restart_boundary_cases() {
    using namespace discogger_write_safety;
    using admission = artwork_plan_admission;
    using phase = artwork_plan_phase;
    for (int mode = 0; mode < 12; ++mode) {
        artwork_journal journal;
        int prepares = 0, versions = 0, arms = 0, retires = 0, writers = 0, refreshes = 0;
        bool marked = false;
        artwork_batch_plan plan(journal, {}, {}, [&](const char*) {
            ++versions;
            return mode == 2 && prepares == 2 ? std::string("changed") : std::string("original");
        });
        if (mode != 0) {
            for (const char* path : {"C:/one.jpg", "C:/two.jpg"}) {
                assert(plan.stage(path, {}, "synthetic", true, 0, [&] {
                    assert(marked && prepares == 2 && versions == 4 && arms == 1 && retires == 0);
                    ++writers;
                    if (mode == 5 && writers == 2) throw std::runtime_error("writer failed");
                    return mode != 10;
                }, [&] {
                    ++prepares;
                    if (mode == 1 && prepares == 2) throw std::runtime_error("prepare failed");
                }) == admission::added);
            }
        }
        auto arm = [&] {
            assert(prepares == 2 && versions == 4 && writers == 0 && !marked && journal.plan_dispatched() == 0);
            ++arms;
            if (mode == 3) throw artwork_identity_error("reserve failed");
            marked = true;
            if (mode == 4) throw artwork_identity_error("flush failed");
        };
        auto retire = [&] {
            assert(marked && writers == 2 && journal.plan_dispatched() == 2 && (refreshes == 2 || mode == 10));
            ++retires;
            if (mode == 8) throw artwork_identity_error("retire failed");
            marked = false;
        };
        auto abort = [&] {
            if (mode == 6 && writers == 1) throw std::runtime_error("cancelled");
        };
        auto refresh = [&](std::size_t) {
            ++refreshes;
            if (mode == 7) throw std::runtime_error("refresh failed");
        };
        bool failed = false;
        try {
            if (mode == 9) plan.execute(abort, refresh, arm, {});
            else plan.execute(abort, refresh, arm, retire);
        } catch (const std::exception&) { failed = true; }
        assert(failed == (mode >= 1 && mode <= 9));
        assert(plan.phase() == (failed ? phase::failed : phase::finished));
        if (mode == 0 || mode == 1 || mode == 2 || mode == 9) {
            assert(arms == 0 && writers == 0 && retires == 0 && !marked);
        } else if (mode == 3 || mode == 4) {
            assert(arms == 1 && writers == 0 && retires == 0 && marked == (mode == 4));
        } else if (mode == 5 || mode == 6 || mode == 7) {
            assert(arms == 1 && writers == (mode == 5 ? 2 : 1) && retires == 0 && marked);
        } else if (mode == 8) {
            assert(arms == 1 && writers == 2 && retires == 1 && marked);
        } else {
            assert(arms == 1 && writers == 2 && retires == 1 && !marked && refreshes == (mode == 10 ? 0 : 2));
        }
        bool replay_denied = false;
        try { plan.execute(abort, refresh, arm, retire); }
        catch (const std::logic_error&) { replay_denied = true; }
        assert(replay_denied);
    }
    // Restart: no session ledger, but a durable marker still forces review.
    artwork_recovery_review restarted;
    int calls = 0;
    auto decline = [&](const char* evidence) {
        ++calls;
        assert(std::string(evidence).find("interrupted") != std::string::npos);
        return false;
    };
    assert(restarted.approve_new_request(decline) && calls == 0);
    assert(!restarted.approve_new_request(decline, true) && calls == 1);
    assert(!restarted.approve_new_request([&](const char*) -> bool {
        ++calls; throw std::runtime_error("marker retirement failed");
    }, true) && calls == 2);
    assert(restarted.approve_new_request([&](const char*) { ++calls; return true; }, true) && calls == 3);
}

void artwork_failure_observation_cases() {
    using namespace discogger_write_safety;
    using observation = artwork_failure_observation;
    using state = artwork_receipt_state;
    const std::string old = "original-image", desired = "requested-image", other = "unexpected-image";
    const auto capture = [](const std::string& value) { return artwork_capture_memory(value.data(), value.size()); };
    const auto prior = capture(old);
    const auto absent = artwork_absent_sample();
    const auto check = [&](const artwork_sample& before, const artwork_sample& after, observation expected) {
        assert(artwork_classify_failure(before, after, desired.data(), desired.size()) == expected);
    };
    check(prior, capture(desired), observation::desired_bytes);
    check(prior, capture(old), observation::sampled_prior_bytes);
    check(prior, capture(other), observation::other_bytes);
    check(prior, absent, observation::now_absent);
    check(absent, absent, observation::sampled_prior_absence);
    check({}, absent, observation::now_absent);
    check({}, capture(desired), observation::desired_bytes);
    check(prior, {}, observation::unavailable);
    check(capture(""), capture(""), observation::sampled_prior_bytes);
    check(absent, capture(""), observation::other_bytes);
    int calls = 0;
    assert(artwork_capture_sample(artwork_sample_limit + 1, [&](void*, std::size_t n) { ++calls; return n; }).state == artwork_sample_state::unavailable);
    assert(calls == 0);
    assert(artwork_capture_memory(nullptr, 1).state == artwork_sample_state::unavailable);
    assert(artwork_capture_memory(nullptr, 0).state == artwork_sample_state::present);
    const auto short_read = artwork_capture_sample(8, [&](void*, std::size_t n) { ++calls; return n - 1; });
    assert(calls == 1 && short_read.state == artwork_sample_state::unavailable);
    const std::string large(40000, 'a');
    std::size_t offset = 0;
    const auto chunked = artwork_capture_sample(large.size(), [&](void* dst, std::size_t n) {
        assert(n <= 16384 && n <= large.size() - offset);
        std::memcpy(dst, large.data() + offset, n); offset += n; return n;
    });
    assert(offset == large.size() && chunked.bytes == capture(large).bytes);
    for (const auto initial : {state::preflight, state::mutation_started, state::commit_returned, state::verified, state::unchanged, state::skipped_existing}) {
        artwork_journal journal;
        auto& receipt = journal.begin("sidecar", "C:/synthetic.jpg");
        receipt.state = initial;
        int reads = 0;
        auto read = [&] { ++reads; return capture(desired); };
        artwork_observe_failed_write(&receipt, prior, desired.data(), desired.size(), read);
        artwork_observe_failed_write(&receipt, prior, desired.data(), desired.size(), read);
        artwork_observe_failed_write(nullptr, prior, desired.data(), desired.size(), read);
        const bool uncertain = initial == state::mutation_started || initial == state::commit_returned;
        assert(reads == (uncertain ? 1 : 0));
        assert(receipt.state == initial);
        assert(receipt.observation == (uncertain ? observation::desired_bytes : observation::not_attempted));
        const auto report = artwork_failure_report(journal);
        assert((report.find("original failure remains") != std::string::npos) == uncertain);
        assert(report.find(desired) == std::string::npos && report.find(old) == std::string::npos);
    }
    artwork_receipt uncertain{"embedded", "C:/synthetic.flac", state::mutation_started};
    artwork_observe_failed_write(&uncertain, prior, desired.data(), desired.size(), []() -> artwork_sample {
        throw std::runtime_error("read failed or cancelled");
    });
    assert(uncertain.state == state::mutation_started && uncertain.observation == observation::unavailable);
    // The failed writer remains failed even when the new reader sees desired bytes.
    artwork_receipt failed{"sidecar", "C:/synthetic.jpg"};
    int commits = 0;
    bool original_error = false;
    try {
        try {
            commit_artwork_with_readback([&]() -> bool { artwork_mutation_started(&failed); ++commits; throw std::runtime_error("original error"); }, [] { return true; }, &failed);
        } catch (...) {
            artwork_observe_failed_write(&failed, prior, desired.data(), desired.size(), [&] { return capture(desired); });
            throw;
        }
    } catch (const std::runtime_error& e) { original_error = std::string(e.what()) == "original error"; }
    assert(original_error && commits == 1 && failed.state == state::mutation_started && failed.observation == observation::desired_bytes);
}

int main() {
    assert(discogger_recovery_review_qa::run() == 12);
    artwork_failure_observation_cases();
    artwork_restart_boundary_cases();
    artwork_recovery_review_cases();
    artwork_terminal_provider_lifetime_cases();
    artwork_preparation_cases();
    artwork_version_plan_cases();
    artwork_destination_plan_cases();
    artwork_identity_lifetime_case();
    artwork_native_plan_cases();
    artwork_batch_plan_cases();
    destination_claim_cases();
    receipt_cases();
    commit_readback_cases();
    artwork_selection_cases();
    const std::string a = "jpeg data alpha";
    const std::string b = "jpeg data beta!";
    assert(artwork_bytes_equal(a.data(),a.size(),a.data(),a.size()));
    assert(!artwork_bytes_equal(a.data(),a.size(),b.data(),b.size()));
    assert(!artwork_bytes_equal(nullptr,a.size(),a.data(),a.size()));
    assert(!artwork_bytes_equal(a.data(),a.size(),nullptr,a.size()));
    assert(!artwork_bytes_equal(a.data(),0,a.data(),0));
    assert(!artwork_bytes_equal(a.data(),a.size()-1,a.data(),a.size()));
    std::size_t offset = 0, calls = 0;
    auto read = [&](void* dst, std::size_t sz) -> std::size_t {
        ++calls;
        std::memcpy(dst, a.data()+offset, sz);
        offset += sz;
        return sz;
    };
    assert(artwork_stream_matches(a.size(),a.data(),a.size(),read));
    assert(offset == a.size() && calls > 0);
    calls = 0;
    assert(!artwork_stream_matches(a.size()+1,a.data(),a.size(),read));
    assert(calls == 0);
    // Same-length but different on-disk bytes must not pass as a no-op.
    assert(b.size() == a.size());
    offset = 0;
    auto readDifferent = [&](void* dst, std::size_t sz)->std::size_t {
        std::memcpy(dst, b.data() + offset, sz); offset += sz; return sz;
    };
    assert(!artwork_stream_matches(b.size(),a.data(),a.size(),readDifferent));
    std::vector<unsigned char> big(64000);
    for (std::size_t i=0;i<big.size();++i) big[i] = static_cast<unsigned char>(i%251);
    offset = calls = 0;
    auto readBig = [&](void* dest, std::size_t n)->std::size_t {
        ++calls; std::memcpy(dest,big.data()+offset,n); offset+=n; return n;
    };
    assert(artwork_stream_matches(big.size(),big.data(),big.size(),readBig));
    assert(offset==big.size() && calls>=3);
    bool threw=false;
    try { artwork_stream_matches(a.size(),a.data(),a.size(),
        [](void*,std::size_t n)->std::size_t { return n-1; }); }
    catch(const std::runtime_error&) { threw=true; }
    assert(threw);
    // The decision must not invoke any writer for identical embedded/sidecar bytes.
    int writes=0;
    if (!artwork_bytes_equal(a.data(),a.size(),a.data(),a.size())) ++writes;
    assert(writes==0);
    if (!artwork_bytes_equal(a.data(),a.size(),b.data(),b.size())) ++writes;
    assert(writes==1);
}
