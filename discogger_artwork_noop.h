#pragma once
// SDK-independent exact-byte artwork preflight. No physical file is modified here.
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <utility>
#include <string>
#include <vector>
#include <map>
#include <set>
#include <functional>
#include <algorithm>

namespace discogger_write_safety {
// Missing artwork blocks are unselected, without allocating or changing state.
template<class Blocks, class Member>
bool artwork_flag_at(const Blocks& blocks, std::size_t pos,
                     std::size_t bits_per_block, Member field) noexcept {
    if (!bits_per_block || bits_per_block > 32) return false;
    const auto block = pos / bits_per_block;
    if (block >= blocks.size()) return false;
    const auto mask = std::uint32_t{1} << (pos % bits_per_block);
    return (static_cast<std::uint32_t>(blocks.at(block).*field) & mask) != 0;
}
inline bool artwork_bytes_equal(
    const void* existing, std::size_t existing_len,
    const void* desired, std::size_t desired_len) noexcept {
    // Empty/invalid data must not silently qualify as a successful idempotent write.
    if (existing_len == 0 || desired_len == 0) return false;
    if (existing_len != desired_len || existing == nullptr || desired == nullptr) return false;
    return std::memcmp(existing, desired, desired_len) == 0;
}

// Compare large existing sidecar artwork in bounded buffers; short reads fail
// closed rather than authorizing truncation of a previously valid destination.
template<class ReadChunk>
bool artwork_stream_matches(
    std::size_t old_len, const void* desired, std::size_t desired_len,
    ReadChunk&& reader) {
    if (old_len != desired_len || desired_len == 0 || desired == nullptr) return false;
    const auto* next = static_cast<const unsigned char*>(desired);
    unsigned char chunk[16384];
    std::size_t offset = 0;
    while (offset < desired_len) {
        const auto remaining = desired_len - offset;
        const auto n = remaining < sizeof(chunk) ? remaining : sizeof(chunk);
        if (std::forward<ReadChunk>(reader)(chunk, n) != n) {
            throw std::runtime_error("Short read while validating existing artwork");
        }
        if (std::memcmp(chunk, next + offset, n) != 0) return false;
        offset += n;
    }
    return true;
}

// A bounded, operation-local sample. Never persist image bytes or use this as
// overwrite authorization. Equal image bytes do not attest whole-file identity.
enum class artwork_sample_state { unavailable, absent, present };
struct artwork_sample {
    artwork_sample_state state = artwork_sample_state::unavailable;
    std::vector<unsigned char> bytes;
};
inline constexpr std::size_t artwork_sample_limit = 16u * 1024u * 1024u;
inline artwork_sample artwork_absent_sample() { return {artwork_sample_state::absent, {}}; }
template<class ReadChunk>
artwork_sample artwork_capture_sample(std::size_t size, ReadChunk&& read) {
    if (size > artwork_sample_limit) return {};
    artwork_sample result{artwork_sample_state::present, std::vector<unsigned char>(size)};
    std::size_t offset = 0;
    while (offset < size) {
        const auto remaining = size - offset;
        const auto count = remaining < 16384u ? remaining : std::size_t{16384};
        if (read(result.bytes.data() + offset, count) != count) return {};
        offset += count;
    }
    return result;
}
inline artwork_sample artwork_capture_memory(const void* data, std::size_t size) {
    if (size && !data) return {};
    std::size_t offset = 0;
    return artwork_capture_sample(size, [&](void* dest, std::size_t count) {
        std::memcpy(dest, static_cast<const unsigned char*>(data) + offset, count);
        offset += count;
        return count;
    });
}
template<class Read>
artwork_sample artwork_try_sample(Read&& read) noexcept {
    try { return read(); } catch (...) { return {}; }
}
// A second independent read following a failed writer is diagnostic only.
// Never change the commit receipt, clear the review latch, or replay a write.
enum class artwork_failure_observation { not_attempted, unavailable, desired_bytes,
    sampled_prior_bytes, sampled_prior_absence, now_absent, other_bytes };
inline artwork_failure_observation artwork_classify_failure(const artwork_sample& before,
        const artwork_sample& after, const void* desired, std::size_t desired_size) noexcept {
    using sample = artwork_sample_state;
    using observation = artwork_failure_observation;
    if (after.state == sample::unavailable) return observation::unavailable;
    if (after.state == sample::absent) return before.state == sample::absent
        ? observation::sampled_prior_absence : observation::now_absent;
    if (desired && desired_size && after.bytes.size() == desired_size &&
        std::memcmp(after.bytes.data(), desired, desired_size) == 0) return observation::desired_bytes;
    if (before.state == sample::present && after.bytes == before.bytes) return observation::sampled_prior_bytes;
    return observation::other_bytes;
}

// An operation-local receipt never retries or claims rollback. It is recorded
// before a writer can modify the destination, and updated without allocation.
enum class artwork_receipt_state {
    preflight, mutation_started, commit_returned, verified, unchanged, skipped_existing
};
struct artwork_receipt {
    std::string kind;
    std::string target;
    artwork_receipt_state state = artwork_receipt_state::preflight;
    artwork_failure_observation observation = artwork_failure_observation::not_attempted;
};
template<class Read>
void artwork_observe_failed_write(artwork_receipt* receipt, const artwork_sample& before,
        const void* desired, std::size_t desired_size, Read&& read) noexcept {
    using state = artwork_receipt_state;
    using observation = artwork_failure_observation;
    if (!receipt || (receipt->state != state::mutation_started && receipt->state != state::commit_returned) ||
        receipt->observation != observation::not_attempted) return;
    const auto after = artwork_try_sample(std::forward<Read>(read));
    receipt->observation = artwork_classify_failure(before, after, desired, desired_size);
}
inline const char* artwork_observation_label(artwork_failure_observation value) noexcept {
    using observation = artwork_failure_observation;
    switch (value) {
    case observation::desired_bytes: return "subsequent read matched requested image bytes; original failure remains";
    case observation::sampled_prior_bytes: return "subsequent read matched sampled pre-write image bytes; not whole-file rollback";
    case observation::sampled_prior_absence: return "reader again reported image absent";
    case observation::now_absent: return "subsequent reader reported image absent";
    case observation::other_bytes: return "subsequent read found other image bytes; inspect target";
    case observation::unavailable: return "subsequent image observation unavailable";
    case observation::not_attempted: return "no subsequent image observation";
    }
    return "subsequent image observation unavailable";
}

// Lexical Windows path equivalence, not a filesystem alias resolver. Never
// use it to authorize an overwrite. Same source requires exact nonempty URL.
enum class artwork_sidecar_claim { first, same_source, conflict };
inline std::string artwork_path_key(const char* path) {
    std::string key = path ? path : "";
    for (auto& ch : key) if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    if (key.size() >= 10 && key.compare(0,7,"file://") == 0 &&
        key[7] >= 'a' && key[7] <= 'z' && key[8] == ':' &&
        (key[9] == '/' || key[9] == '\\')) key.erase(0,7);
    for (auto& ch : key) if (ch == '/') ch = '\\';
    return key;
}
// The complete admitted plan remains inspectable after its actions are destroyed.
// Action completion is NOT a physical write attestation; writer receipts remain
// separate. The state is changed before dispatch, so a thrown writer or a
// failed UI refresh cannot silently make a destination look unattempted.
enum class artwork_operation_state { planned, preparing, prepared, dispatching, action_returned, skipped };
struct artwork_operation_receipt {
    std::string target, slot;
    artwork_operation_state state = artwork_operation_state::planned;
};
class artwork_journal {
    std::vector<artwork_operation_receipt> operations_;
    std::vector<artwork_receipt> entries_;
    std::map<std::string,std::string> sidecar_claims_;
    std::size_t plan_size_ = 0, plan_dispatched_ = 0;
    bool plan_sealed_ = false;
public:
    artwork_sidecar_claim claim_sidecar(const char* path, const char* source) {
        const auto key = artwork_path_key(path);
        if (key.empty()) return artwork_sidecar_claim::conflict;
        const std::string source_key = source ? source : "";
        const auto found = sidecar_claims_.find(key);
        if (found != sidecar_claims_.end()) {
            return !source_key.empty() && found->second == source_key
                ? artwork_sidecar_claim::same_source : artwork_sidecar_claim::conflict;
        }
        sidecar_claims_.emplace(key, source_key);
        return artwork_sidecar_claim::first;
    }
    artwork_receipt& begin(const char* kind, const char* target) {
        entries_.push_back({kind ? kind : "unknown", target ? target : "<invalid target>",
                            artwork_receipt_state::preflight});
        return entries_.back();
    }
    void skip_existing(const char* target) {
        begin("sidecar", target).state = artwork_receipt_state::skipped_existing;
    }
    const std::vector<artwork_receipt>& entries() const noexcept { return entries_; }
    void admit_operation(const char* target, const std::string& slot) {
        operations_.push_back({target, slot, artwork_operation_state::planned});
    }
    void operation_state(std::size_t index, artwork_operation_state state) noexcept {
        operations_[index].state = state;
    }
    const std::vector<artwork_operation_receipt>& operations() const noexcept { return operations_; }
    void note_plan_size(std::size_t size) noexcept { plan_size_ = size; }
    void note_plan_sealed() noexcept { plan_sealed_ = true; }
    void note_plan_dispatched() noexcept { ++plan_dispatched_; }
    std::size_t plan_size() const noexcept { return plan_size_; }
    std::size_t plan_dispatched() const noexcept { return plan_dispatched_; }
    bool plan_sealed() const noexcept { return plan_sealed_; }
};
// A strict lexical key for absolute local Windows destinations. This is NOT a
// filesystem alias resolver (Unicode case, junctions, hard links and 8.3 names
// require separate native evidence). Reject ambiguous syntax rather than guess.
inline std::string artwork_plan_path_key(const char* path) {
    auto key = artwork_path_key(path);
    if (key.compare(0, 7, R"(file:\\)") == 0) key.erase(0, 7);
    const bool drive = key.size() >= 4 && key[0] >= 'a' && key[0] <= 'z' &&
                       key[1] == ':' && key[2] == '\\';
    const bool unc = key.size() >= 5 && key[0] == '\\' && key[1] == '\\';
    if (!drive && !unc) return {};
    std::size_t components = 0;
    for (std::size_t pos = drive ? 3 : 2; pos < key.size();) {
        const auto end = key.find('\\', pos);
        const auto part = key.substr(pos, end == std::string::npos ? end : end - pos);
        if (part.empty() || part.back() == '.' || part.back() == ' ') return {};
        for (const unsigned char ch : part) {
            if (ch < 32 || ch == 127 || ch == ':' || ch == '?' || ch == '*' ||
                ch == '"' || ch == '<' || ch == '>' || ch == '|') return {};
        }
        const auto stem = part.substr(0, part.find('.'));
        if (stem == "con" || stem == "prn" || stem == "aux" || stem == "nul" ||
            (stem.size() == 4 && (stem.compare(0, 3, "com") == 0 || stem.compare(0, 3, "lpt") == 0) &&
             stem[3] >= '1' && stem[3] <= '9')) return {};
        ++components;
        if (end == std::string::npos) break;
        pos = end + 1;
        if (pos == key.size()) return {};
    }
    if (components < (unc ? 3u : 1u)) return {};
    return key;
}

// Keep a second, case-preserving spelling alongside the conservative
// collision key. Windows directories can be case-sensitive; a folded key
// alone cannot establish that two spellings name the same physical entry.
// Only normalize the supported file URI wrapper and slash direction.
inline std::string artwork_plan_path_spelling(const char* path) {
    std::string spelling = path ? path : "";
    auto prefix = spelling.substr(0, 7);
    for (auto& ch : prefix)
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    if (prefix == "file://") spelling.erase(0, 7);
    for (auto& ch : spelling) if (ch == '/') ch = '\\';
    return spelling;
}

class artwork_identity_error : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

enum class artwork_plan_admission { added, duplicate, rejected };
enum class artwork_plan_phase { building, rejected, executing, finished, failed };
// One ephemeral plan spans every physical target and album/artist pass. Actions
// capture their exact destination and source once; the planner cannot write.
// A rejected plan is terminal, even if a caller accidentally tries execute().
class artwork_batch_plan {
    struct operation {
        std::string source;
        bool overwrite;
        std::vector<std::size_t> refresh_indices;
        std::function<bool()> action;
        std::function<void()> prepare;
    };
    artwork_journal& journal_;
    std::set<std::string> physical_;
    std::map<std::string, std::string> target_spellings_;
    std::map<std::pair<std::string, std::string>, std::size_t> destinations_;
    std::vector<operation> operations_;
    std::function<std::string(const char*)> identity_;
    std::function<std::string(const char*)> destination_identity_;
    std::function<std::string(const char*)> version_;
    std::map<std::string, std::string> physical_identities_, sidecar_identities_;
    std::map<std::string, std::string> identity_snapshots_;
    std::map<std::string, std::string> destination_snapshots_, destination_aliases_;
    std::map<std::string, std::string> version_snapshots_;
    artwork_plan_phase phase_ = artwork_plan_phase::building;
    void release_identity_providers() noexcept {
        identity_ = {};
        destination_identity_ = {};
        version_ = {};
    }
    bool claim_spelling(const std::string& key, const char* path) {
        const auto spelling = artwork_plan_path_spelling(path);
        if (spelling.empty()) return false;
        const auto existing = target_spellings_.find(key);
        if (existing != target_spellings_.end()) return existing->second == spelling;
        // A planned file cannot also serve as a directory for another
        // destination. Check both orders, with component boundaries.
        for (auto split = key.find('\\'); split != std::string::npos;
             split = key.find('\\', split + 1)) {
            if (target_spellings_.find(key.substr(0, split)) != target_spellings_.end())
                return false;
        }
        const auto directory_prefix = key + '\\';
        const auto child = target_spellings_.lower_bound(directory_prefix);
        if (child != target_spellings_.end() &&
            child->first.compare(0, directory_prefix.size(), directory_prefix) == 0)
            return false;
        target_spellings_.emplace(key, spelling);
        return true;
    }
    std::string capture_version(const char* path) {
        if (!version_) return {};
        const auto evidence = version_(path);
        const auto snapshot = version_snapshots_.emplace(path, evidence);
        if (!snapshot.second && snapshot.first->second != evidence)
            throw artwork_identity_error("Artwork file state changed while planning; no writer authorized.");
        return evidence;
    }
    std::string capture_identity(const char* path) {
        if (!identity_) return {};
        auto id = identity_(path);
        const auto previous = identity_snapshots_.find(path);
        if (previous != identity_snapshots_.end() && previous->second != id)
            throw artwork_identity_error("Artwork file identity changed while planning; no writer authorized.");
        identity_snapshots_.emplace(path, id);
        return id;
    }
    artwork_plan_admission reject() noexcept {
        if (phase_ == artwork_plan_phase::building) {
            phase_ = artwork_plan_phase::rejected;
            // Terminal plans cannot validate again. Do not retain native file
            // reservations while a caller reports an error or starts a new plan.
            release_identity_providers();
        }
        return artwork_plan_admission::rejected;
    }
public:
    explicit artwork_batch_plan(artwork_journal& journal,
        std::function<std::string(const char*)> identity = {},
        std::function<std::string(const char*)> destination_identity = {},
        std::function<std::string(const char*)> version = {})
        : journal_(journal), identity_(std::move(identity)),
          destination_identity_(std::move(destination_identity)), version_(std::move(version)) {}
    artwork_batch_plan(const artwork_batch_plan&) = delete;
    artwork_batch_plan& operator=(const artwork_batch_plan&) = delete;
    bool protect_physical(const char* path, const std::string* reviewed_identity = nullptr) {
        if (phase_ != artwork_plan_phase::building || !operations_.empty()) {
            reject(); return false;
        }
        try {
            const auto key = artwork_plan_path_key(path);
            if (key.empty() || !claim_spelling(key, path) ||
                !physical_.insert(key).second) { reject(); return false; }
            if (reviewed_identity && !identity_) { reject(); return false; }
            if (identity_) {
                const auto id = capture_identity(path);
                if (id.empty() || (reviewed_identity && id != *reviewed_identity) ||
                    !physical_identities_.emplace(id, key).second) { reject(); return false; }
            }
            if (version_ && capture_version(path).empty()) { reject(); return false; }
            return true;
        } catch (...) { reject(); throw; }
    }
    artwork_plan_admission stage(const char* path, const std::string& slot,
                                 const char* source, bool overwrite,
                                 std::size_t refresh_index, std::function<bool()> action,
                                 std::function<void()> prepare = {}) {
        if (phase_ != artwork_plan_phase::building) return reject();
        try {
        const auto key = artwork_plan_path_key(path);
        if (key.empty() || !source || !*source || !action ||
            !claim_spelling(key, path)) return reject();
        const bool media = physical_.find(key) != physical_.end();
        if ((slot.empty() && media) || (!slot.empty() && !media)) return reject();
        capture_version(path);
        if (slot.empty() && destination_identity_) {
            const auto id = destination_identity_(path);
            if (id.empty()) throw artwork_identity_error("Cannot resolve artwork destination; no writer authorized.");
            const auto snapshot = destination_snapshots_.emplace(path, id);
            if (!snapshot.second && snapshot.first->second != id)
                throw artwork_identity_error("Artwork destination changed while planning; no writer authorized.");
            const auto alias = destination_aliases_.emplace(id, key);
            if (!alias.second && alias.first->second != key) return reject();
        }
        if (identity_) {
            const auto id = capture_identity(path);
            const auto physical = physical_identities_.find(id);
            if (!slot.empty() && (id.empty() || physical == physical_identities_.end() || physical->second != key))
                return reject();
            if (slot.empty() && !id.empty()) {
                if (physical != physical_identities_.end()) return reject();
                const auto previous = sidecar_identities_.emplace(id, key);
                // Distinct hard-link entries may diverge on SDK replacement.
                // Reject aliases instead of claiming a deduplicated write.
                if (!previous.second && previous.first->second != key) return reject();
            }
        }
        const auto destination = std::make_pair(key, slot);
        const auto found = destinations_.find(destination);
        if (found != destinations_.end()) {
            auto& previous = operations_.at(found->second);
            if (previous.source != source || previous.overwrite != overwrite) return reject();
            if (std::find(previous.refresh_indices.begin(), previous.refresh_indices.end(), refresh_index) == previous.refresh_indices.end())
                previous.refresh_indices.push_back(refresh_index);
            return artwork_plan_admission::duplicate;
        }
        // If allocation throws, invalidate the whole plan before propagating.
        operations_.push_back({source, overwrite, {refresh_index}, std::move(action), std::move(prepare)});
        destinations_.emplace(destination, operations_.size()-1);
        journal_.admit_operation(path, slot);
        journal_.note_plan_size(operations_.size());
        return artwork_plan_admission::added;
        } catch (...) { reject(); throw; }
    }
    template<class CheckAbort, class Refresh>
    void execute(CheckAbort&& check_abort, Refresh&& refresh,
                 const std::function<void()>& arm_restart_marker = {},
                 const std::function<void()>& retire_restart_marker = {}) {
        if (phase_ != artwork_plan_phase::building)
            throw std::logic_error("Artwork plan cannot execute twice or after rejection");
        phase_ = artwork_plan_phase::executing;
        journal_.note_plan_sealed();
        try {
            if (static_cast<bool>(arm_restart_marker) != static_cast<bool>(retire_restart_marker))
                throw std::invalid_argument("Artwork restart marker callbacks must be paired");
            check_abort();
            // Finish every download/conversion before final filesystem checks
            // or any writer. A failed/aborted preparation never becomes a
            // partially dispatched batch; duplicates prepare only once.
            bool prepared_any = false;
            std::size_t index = 0;
            for (auto& op : operations_) {
                if (op.prepare) {
                    check_abort();
                    journal_.operation_state(index, artwork_operation_state::preparing);
                    op.prepare();
                    prepared_any = true;
                }
                journal_.operation_state(index++, artwork_operation_state::prepared);
            }
            if (prepared_any) check_abort();
            // Validate every captured path/alias before dispatching even the
            // first action. This catches pre-dispatch replacement, deletion
            // and newly created destinations. It is not a writer-wide lock.
            if (identity_) for (const auto& snapshot : identity_snapshots_) {
                check_abort();
                if (identity_(snapshot.first.c_str()) != snapshot.second)
                    throw artwork_identity_error("Artwork file identity changed after planning. No artwork writer started.");
            }
            if (destination_identity_) for (const auto& snapshot : destination_snapshots_) {
                check_abort();
                if (destination_identity_(snapshot.first.c_str()) != snapshot.second)
                    throw artwork_identity_error("Artwork destination or parent changed after planning. No artwork writer started.");
            }
            if (version_) for (const auto& snapshot : version_snapshots_) {
                check_abort();
                if (version_(snapshot.first.c_str()) != snapshot.second)
                    throw artwork_identity_error("Artwork file state changed after planning. No artwork writer started.");
            }
            // The provider owns metadata handles that reserve file IDs during
            // preflight. Release it ONLY after every snapshot passed, but BEFORE
            // SDK replacement: a delete-pending destination can otherwise make
            // SDK file replacement fail with access denied.
            // No identity query is permitted once this plan starts dispatching.
            release_identity_providers();
            index = 0;
            for (auto& op : operations_) {
                check_abort();
                // Arm only once, after all preparation/identity checks and before
                // dispatch evidence. A failed reservation authorizes zero writers.
                if (index == 0 && arm_restart_marker) arm_restart_marker();
                journal_.operation_state(index, artwork_operation_state::dispatching);
                journal_.note_plan_dispatched();
                const bool changed_or_identical = op.action();
                journal_.operation_state(index++, changed_or_identical
                    ? artwork_operation_state::action_returned : artwork_operation_state::skipped);
                if (changed_or_identical) for (const auto i : op.refresh_indices) refresh(i);
            }
            // Keep the marker on every exceptional exit, including refresh or
            // retirement failure. Empty plans never create a marker.
            if (index != 0 && retire_restart_marker) retire_restart_marker();
            phase_ = artwork_plan_phase::finished;
        } catch (...) {
            phase_ = artwork_plan_phase::failed;
            release_identity_providers();
            throw;
        }
    }
    artwork_plan_phase phase() const noexcept { return phase_; }
};

inline const char* artwork_state_label(artwork_receipt_state state) noexcept {
    switch (state) {
    case artwork_receipt_state::preflight: return "writer not started";
    case artwork_receipt_state::mutation_started: return "mutation attempted; result uncertain";
    case artwork_receipt_state::commit_returned: return "commit returned; readback not verified";
    case artwork_receipt_state::verified: return "written and verified";
    case artwork_receipt_state::unchanged: return "identical; not written";
    case artwork_receipt_state::skipped_existing: return "existing image protected; not written";
    }
    return "unknown";
}
inline void artwork_mutation_started(artwork_receipt* receipt) noexcept {
    if (receipt) receipt->state = artwork_receipt_state::mutation_started;
}
// Error dialog only. Bound displayed rows, escape ASCII control characters,
// and prioritize uncertain physical destinations. No persistent log or URL.
inline std::string artwork_report_field(const std::string& value) {
    // Avoid cutting UTF-8 bytes at a display limit: replace an overlong field
    // entirely rather than inventing a misleading truncated destination.
    if (value.size() > 2048) return "<long destination omitted>";
    std::string result = value;
    for (auto& ch : result) {
        const auto c = static_cast<unsigned char>(ch);
        if (c < 32 || c == 127) ch = '?';
    }
    return result;
}
// Only local filesystem destinations may appear in an error popup. A provider
// or non-local URI can contain userinfo, bearer parameters, or private tokens.
inline std::string artwork_report_target(const std::string& value) {
    const auto drive_path = [](const std::string& path, std::size_t offset) {
        if (path.size() < offset+3) return false;
        const auto drive = path[offset];
        return ((drive >= 'A' && drive <= 'Z') || (drive >= 'a' && drive <= 'z')) &&
               path[offset+1] == ':' && (path[offset+2] == '/' || path[offset+2] == '\\');
    };
    if (value.compare(0,7,"file://") == 0) {
        if (!drive_path(value,7) || value.find('?') != std::string::npos)
            return "<non-local or ambiguous destination omitted>";
    } else if (value.find(':') != std::string::npos && !drive_path(value,0)) {
        return "<non-local or ambiguous destination omitted>";
    }
    return artwork_report_field(value);
}
inline std::string artwork_failure_report(const artwork_journal& journal) {
    using state = artwork_receipt_state;
    const auto& entries = journal.entries();
    std::size_t preflight=0, uncertain=0, unverified=0, verified=0, unchanged=0, skipped=0;
    for (const auto& entry : entries) {
        switch (entry.state) {
        case state::preflight: ++preflight; break;
        case state::mutation_started: ++uncertain; break;
        case state::commit_returned: ++unverified; break;
        case state::verified: ++verified; break;
        case state::unchanged: ++unchanged; break;
        case state::skipped_existing: ++skipped; break;
        }
    }
    std::string report = "\nArtwork writer receipts (not a complete write plan): verified=" +
        std::to_string(verified) + "; identical=" + std::to_string(unchanged) +
        "; protected=" + std::to_string(skipped) + "; writer not started=" +
        std::to_string(preflight) + "; uncertain mutation=" + std::to_string(uncertain) +
        "; unverified commit=" + std::to_string(unverified) + ".";
    std::size_t shown = 0;
    for (int pass=0; pass<2; ++pass) {
        for (const auto& entry : entries) {
            const bool priority = entry.state == state::mutation_started || entry.state == state::commit_returned;
            if ((pass == 0) != priority || shown >= 12) continue;
            report += "\n - ";
            report += artwork_report_field(entry.kind) + ": " + artwork_report_target(entry.target) +
                      " [" + artwork_state_label(entry.state) + "]";
            if (priority && entry.observation != artwork_failure_observation::not_attempted)
                report += " [" + std::string(artwork_observation_label(entry.observation)) + "]";
            ++shown;
        }
    }
    if (shown < entries.size()) report += "\nAdditional receipts not shown: " + std::to_string(entries.size()-shown);
    report += "\nArtwork plan: " + std::string(journal.plan_sealed() ? "complete" : "not completed") +
              "; admitted=" + std::to_string(journal.plan_size()) +
              "; dispatched=" + std::to_string(journal.plan_dispatched()) +
              "; not dispatched=" + std::to_string(journal.plan_size()-journal.plan_dispatched()) + ".";
    const auto& operations = journal.operations();
    std::size_t listed = 0;
    // Show the interrupted destination first, then undispatched work, then
    // completed actions. The report never stores or prints image source URLs.
    for (int pass = 0; pass < 3; ++pass) for (const auto& operation : operations) {
        using phase = artwork_operation_state;
        const bool interrupted = operation.state == phase::dispatching || operation.state == phase::preparing;
        const bool waiting = operation.state == phase::planned || operation.state == phase::prepared;
        if ((interrupted ? 0 : waiting ? 1 : 2) != pass || listed >= 8) continue;
        const char* label = "not dispatched";
        switch (operation.state) {
        case phase::planned: label = "not prepared or dispatched"; break;
        case phase::preparing: label = "preparation interrupted; not dispatched"; break;
        case phase::prepared: label = "prepared; not dispatched"; break;
        case phase::dispatching: label = "dispatch interrupted; inspect writer receipts"; break;
        case phase::action_returned: label = "action returned; inspect writer receipts"; break;
        case phase::skipped: label = "action skipped"; break;
        }
        report += "\n - plan target: " + artwork_report_target(operation.target);
        if (!operation.slot.empty()) report += " [slot " + artwork_report_field(operation.slot) + "]";
        report += " [" + std::string(label) + "]";
        ++listed;
    }
    if (listed < operations.size())
        report += "\nAdditional plan targets not shown: " + std::to_string(operations.size()-listed);
    report += "\nDirectory creation is not tracked. A complete plan is not a transaction. No rollback or automatic retry.";
    return report;
}

// UI-thread, session-only detailed review plus optional persisted interruption
// indication. The gate never stores executable actions, bytes, or credentials.
// A fresh request
// must build and validate its own plan even after explicit acknowledgement.
// If formatting or the confirmation callback fails, retain the review latch.
class artwork_recovery_review {
    bool pending_ = false;
    bool reviewing_ = false;
    bool changed_during_review_ = false;
    std::string report_;
public:
    bool pending() const noexcept { return pending_; }
    void remember_failed(const artwork_journal& journal) noexcept {
        if (!journal.plan_dispatched()) return; // preparation/rejection only
        pending_ = true;
        if (reviewing_) changed_during_review_ = true;
        try { report_ = artwork_failure_report(journal); }
        catch (...) { report_.clear(); }
    }
    template<class Confirm>
    bool approve_new_request(Confirm&& confirm, bool persisted_pending = false,
                             const std::function<void()>& commit_review = {}) noexcept {
        // Modal UI confirmation can pump callbacks. A nested review cannot
        // authorize work, and a newer failure invalidates the older decision.
        if (reviewing_) return false;
        if (!pending_ && !persisted_pending) return true;
        reviewing_ = true;
        changed_during_review_ = false;
        struct reset_review {
            bool& active;
            ~reset_review() { active = false; }
        } reset{reviewing_};
        try {
            // Own the displayed evidence across reentrant remember_failed(),
            // which can replace/reallocate the current report string.
            const std::string evidence = report_.empty()
                ? "Previous artwork dispatch was interrupted; details unavailable. Inspect affected files."
                : report_;
            if (!std::forward<Confirm>(confirm)(evidence.c_str()) || changed_during_review_) return false;
            // Retire persistent evidence only after the current decision is
            // accepted, and retain the latch when retirement itself fails.
            if (commit_review) commit_review();
            if (changed_during_review_) return false;
            pending_ = false;
            report_.clear();
            return true;
        } catch (...) { return false; }
    }
};

// Commit returns false for an exact no-op, true only after a completed write.
// Read back from a new reader; do not retry an uncertain commit or turn
// cancellation/IO exceptions into success. This is verification, not rollback.
enum class artwork_commit_result { unchanged, verified, unverified };
template<class Commit, class Readback>
artwork_commit_result commit_artwork_with_readback(Commit&& commit, Readback&& readback,
                                                   artwork_receipt* receipt = nullptr) {
    if (!std::forward<Commit>(commit)()) {
        if (receipt) receipt->state = artwork_receipt_state::unchanged;
        return artwork_commit_result::unchanged;
    }
    if (receipt) receipt->state = artwork_receipt_state::commit_returned;
    if (!std::forward<Readback>(readback)()) return artwork_commit_result::unverified;
    if (receipt) receipt->state = artwork_receipt_state::verified;
    return artwork_commit_result::verified;
}
}
