#pragma once

#include "prover/proof.hpp"

#include <array>
#include <cstddef>
#include <optional>
#include <unordered_map>
#include <vector>

namespace nd_prover::port {

struct Proof::State {
    struct Lookups {
        const ProofLine* first_marker = nullptr;
        std::unordered_map<FormulaId, const ProofLine*, SyntaxIdHash> first_lines;
        std::unordered_map<FormulaId, IndexedLine, SyntaxIdHash> first_negations;
        std::unordered_map<FormulaId, std::vector<IndexedLine>, SyntaxIdHash> pending_implications;
        std::vector<IndexedLine> ready_implications;
    };

    using TypeIndex = std::array<std::optional<std::vector<const ProofLine*>>,
                                 static_cast<std::size_t>(LineKind::count)>;

    std::vector<ProofObject> sequence;
    std::vector<SubproofRef> subproofs;
    FormulaSet formulas;
    FormulaSet assumptions;
    TermSet assumption_constants;
    ProofScore score;
    std::size_t non_reiterations = 0;
    std::optional<Lookups> lookups;
    TypeIndex lines_by_type;
};

} // namespace nd_prover::port
