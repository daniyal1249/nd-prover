#pragma once

#include "prover/search.hpp"

#include <nanobind/nanobind.h>

namespace nd_prover::port {

class PythonSyntax;

struct PythonSearchOptions {
    nanobind::handle logic;
    nanobind::handle domain;
    nanobind::handle equality;
    nanobind::handle derived_rules;
    bool exhaustive;
    nanobind::handle timeout;
};

struct SearchTimings {
    std::chrono::nanoseconds input{};
    std::chrono::nanoseconds stage{};
    std::chrono::nanoseconds search{};
    std::chrono::nanoseconds callback{};
    std::chrono::nanoseconds callback_gil{};
    std::chrono::nanoseconds callback_conversion{};
    std::chrono::nanoseconds validity{};
    std::chrono::nanoseconds certificate{};
    std::chrono::nanoseconds checker{};
};

class ScopedTiming {
public:
    ScopedTiming(SearchTimings* timings, std::chrono::nanoseconds SearchTimings::* phase)
        : total_(timings ? &(timings->*phase) : nullptr),
          start_(total_ ? SearchClock::now() : SearchClock::time_point{}) {
    }

    ~ScopedTiming() {
        finish();
    }

    ScopedTiming(const ScopedTiming&) = delete;
    ScopedTiming& operator=(const ScopedTiming&) = delete;

    void finish() {
        if (total_) {
            *total_ +=
                std::chrono::duration_cast<std::chrono::nanoseconds>(SearchClock::now() - start_);
            total_ = nullptr;
        }
    }

private:
    std::chrono::nanoseconds* total_;
    SearchClock::time_point start_;
};

bool python_truth(nanobind::handle value);
ModalFrame modal_frame(nanobind::handle checker, nanobind::handle logic);
SearchOutcome run_stage(PythonSyntax& syntax,
                        ProofContext& context,
                        Proof& proof,
                        const PythonSearchOptions& settings,
                        const ProofIdSet& protected_ids,
                        std::vector<Proof>* root_candidates,
                        SearchWork* work = nullptr,
                        SearchTimings* timings = nullptr);

} // namespace nd_prover::port
