#pragma once

#include "prover/proof.hpp"
#include "prover/stage_outcome.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <vector>

namespace nd_prover::port {

enum class ValidityStatus {
    valid,
    invalid,
    unknown,
};

struct BranchLimitReached {
    LimitReason reason;
};

using ValidityCheck = std::function<ValidityStatus(const FormulaSet&, FormulaId)>;
using SearchClock = std::chrono::steady_clock;

struct SearchLimits {
    std::optional<SearchClock::time_point> deadline;
    std::size_t speculative_depth = 48;
    std::optional<std::int64_t> line_limit;
};

// The frame order follows the inherited reflexivity and transitivity requirements.
enum class ModalFrame {
    none,
    k,
    t,
    s4,
    s5,
};

struct SearchOptions {
    bool intuitionistic = false;
    bool derived_rules = true;
    bool exhaustive = true;
    bool first_order = false;
    ModalFrame frame = ModalFrame::none;
    bool constant_domain = false;
    std::optional<std::span<const TermId>> fresh_alphabet = std::nullopt;
};

struct SearchOutcome {
    StageStatus status;
    std::optional<LimitReason> reason;
};

struct SearchWork {
    std::size_t scope_forks = 0;
    std::size_t seen_table_copies = 0;
    std::size_t seen_entries_copied = 0;
    std::size_t state_admissions = 0;
    std::size_t state_prunes = 0;
    std::size_t validity_requests = 0;
    std::size_t validity_calls = 0;
};

// All handles belong to this stage. The validity callback uses fixed logic and semantics.
SearchOutcome search_proof(SyntaxStore& syntax,
                           ProofContext& context,
                           Proof& proof,
                           SearchOptions options,
                           const SearchLimits& limits,
                           const ProofIdSet& protected_ids,
                           const ValidityCheck& validity,
                           const std::function<SearchClock::time_point()>& now = SearchClock::now,
                           SearchWork* work = nullptr,
                           std::vector<Proof>* root_candidates = nullptr);

// The enclosing proof contains the visible lines on the immediate outside of one strict boundary.
void import_strict_lines(ProofContext& context,
                         const Proof& enclosing,
                         Proof& target,
                         ModalFrame frame);

} // namespace nd_prover::port
