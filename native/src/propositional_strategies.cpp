#include "search_frame.hpp"

namespace nd_prover::port {

bool SearchFrame::force_negation() {
    const auto negations = proof_.lines_of_type(LineKind::negation);
    if (negations.empty() || is_invalid(stage_.bottom)) {
        return false;
    }
    std::vector<Proof> branches;
    for (const auto* line : negations) {
        const auto inner = std::get<Unary>(formula(*line)).inner;
        auto child = branch(fork(inner));
        if (!child.prove()) {
            continue;
        }
        if (extends_after_reiteration(child)) {
            add_branch(branches, child.take_proof());
            if (!stage_.options.exhaustive) {
                break;
            }
        }
    }
    return proof_.commit_best_branch(branches);
}

bool SearchFrame::force_implication() {
    for (const auto* line : proof_.lines_of_type(LineKind::implication)) {
        const auto [kind, left, right] = std::get<Binary>(formula(*line));
        if (proof_.formulas().contains(right) || is_invalid(left)) {
            continue;
        }
        auto child = branch(fork(left));
        if (child.prove() && extends_after_reiteration(child)) {
            proof_.commit_branch(child.proof_);
            return true;
        }
    }
    return false;
}

bool SearchFrame::force_biconditional() {
    for (const auto* line : proof_.lines_of_type(LineKind::biconditional)) {
        const auto [kind, left, right] = std::get<Binary>(formula(*line));
        if (proof_.formulas().contains(left) || proof_.formulas().contains(right) ||
            is_invalid(left)) {
            continue;
        }
        std::vector<Proof> branches;
        for (const auto side : {left, right}) {
            auto child = branch(fork(side), {.copy_seen = true});
            if (!child.prove()) {
                continue;
            }
            if (extends_after_reiteration(child)) {
                add_branch(branches, child.take_proof());
                if (!stage_.options.exhaustive) {
                    break;
                }
            }
        }
        if (proof_.commit_best_branch(branches)) {
            return true;
        }
    }
    return false;
}

bool SearchFrame::eliminate_disjunction() {
    std::vector<Proof> branches;
    for (const auto* line : proof_.lines_of_type(LineKind::disjunction)) {
        const auto [kind, left, right] = std::get<Binary>(formula(*line));
        if (proof_.formulas().contains(left) || proof_.formulas().contains(right)) {
            continue;
        }
        std::vector<ProofObject> added;
        auto first = find_subproof(proof_.sequence(), left, goal());
        if (!first) {
            auto child = branch(assume(left, goal()));
            if (!child.prove()) {
                continue;
            }
            first = close_subproof(child, proof_.sequence().size());
            added.emplace_back(first);
        }
        auto second = find_subproof(proof_.sequence(), right, goal());
        if (!second) {
            second = find_subproof(added, right, goal());
        }
        if (!second) {
            auto child = branch(assume(right, goal(), added), {.copy_seen = true});
            if (!child.prove()) {
                continue;
            }
            second = close_subproof(child, proof_.sequence().size() + added.size());
            added.emplace_back(second);
        }
        added.emplace_back(
            stage_.context.make_line(goal(), rules::or_e, {line->id, first->id(), second->id()}));
        add_branch(branches, fork(goal(), added));
        if (!stage_.options.exhaustive) {
            break;
        }
    }
    return proof_.commit_best_branch(branches);
}

} // namespace nd_prover::port
