#pragma once
// Runtime regressions for the original production review class, shared by
// portable/MSVC unit tests and the real foobar Win32/x64 runner fixture.
#include "../discogger_artwork_noop.h"

namespace discogger_recovery_review_qa {
inline void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}
inline std::size_t run() {
    using namespace discogger_write_safety;
    std::size_t checks = 0;
    for (int mode = 0; mode < 12; ++mode) {
        artwork_recovery_review review;
        artwork_journal previous, newer, empty;
        previous.note_plan_dispatched(); previous.begin("sidecar", "C:/review-old.jpg");
        const auto new_target = std::string("C:/") + (mode == 11 ? std::string(1000, 'N') : std::string{}) + "review-new.jpg";
        newer.note_plan_dispatched(); newer.begin("sidecar", new_target.c_str());
        if (mode != 0 && mode != 7) review.remember_failed(previous);
        int confirmations = 0, finalizations = 0, nested_confirmations = 0;
        const bool changed = mode == 4 || mode == 6 || mode == 7 || mode == 8 || mode == 11;
        const bool accepted = review.approve_new_request([&](const char* evidence) {
            ++confirmations;
            const std::string snapshot(evidence);
            require(!snapshot.empty(), "Missing review evidence");
            if (changed) review.remember_failed(newer);
            if (mode == 9) review.remember_failed(empty);
            if (mode == 5) {
                require(!review.approve_new_request([&](const char*) { ++nested_confirmations; return true; }, true),
                    "Nested review authorized a request");
            }
            // Evidence must remain alive and unchanged after the new report
            // forces a reallocation, not merely preserve an initial copy.
            require(snapshot == evidence, "Displayed review evidence changed or expired");
            if (mode == 3 || mode == 8) throw std::runtime_error("Synthetic confirmation failure");
            return mode != 2 && mode != 6;
        }, mode == 7, [&] {
            ++finalizations;
            if (mode == 10) throw std::runtime_error("Synthetic marker retirement failure");
        });
        const bool valid = mode == 0 || mode == 1 || mode == 5 || mode == 9;
        require(accepted == valid, "Stale/failed review was accepted or valid review denied");
        require(confirmations == (mode == 0 ? 0 : 1) && nested_confirmations == 0,
            "Review callback count differs");
        require(finalizations == ((mode == 1 || mode == 5 || mode == 9 || mode == 10) ? 1 : 0),
            "Persistent marker retired before a valid decision");
        require(review.pending() != valid, "Review latch lost pending evidence");
        if (!valid) {
            require(review.approve_new_request([&](const char* evidence) {
                const std::string current(evidence);
                return current.find(changed ? "review-new.jpg" : "review-old.jpg") != std::string::npos;
            }, false, [&] { ++finalizations; }), "Fresh review did not recover after refusal/exception");
            require(!review.pending(), "Fresh accepted review retained the old latch");
        }
        ++checks;
    }
    return checks;
}
} // namespace discogger_recovery_review_qa
