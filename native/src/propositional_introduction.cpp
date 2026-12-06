#include "search_frame.hpp"

#include <array>
#include <utility>

namespace nd_prover::port {

SearchStep SearchFrame::introduce() {
    const auto& node = stage_.syntax.formula(goal());
    if (const auto* unary = std::get_if<Unary>(&node)) {
        switch (unary->kind) {
        case UnaryKind::negation:
            co_return co_yield introduce_negation(unary->inner);
        case UnaryKind::box:
            co_return co_yield introduce_necessity(unary->inner);
        case UnaryKind::diamond:
            co_return co_yield introduce_possibility(unary->inner);
        }
    }
    if (const auto* binary = std::get_if<Binary>(&node)) {
        switch (binary->kind) {
        case BinaryKind::conjunction:
            co_return co_yield introduce_conjunction(*binary);
        case BinaryKind::disjunction:
            co_return introduce_disjunction(*binary);
        case BinaryKind::implication:
            co_return co_yield introduce_implication(*binary);
        case BinaryKind::biconditional:
            co_return co_yield introduce_biconditional(*binary);
        }
    }
    if (const auto* quantified = std::get_if<Quantified>(&node)) {
        if (quantified->kind == QuantifierKind::universal) {
            co_return co_yield introduce_universal(goal());
        }
        co_return introduce_existential(goal());
    }
    if (const auto* equality = std::get_if<Equality>(&node)) {
        co_return introduce_equality(*equality);
    }
    co_return false;
}

SearchStep SearchFrame::introduce_negation(FormulaId inner) {
    const auto existing = find_subproof(proof_.sequence(), inner, stage_.bottom);
    if (existing) {
        append_line(goal(), rules::not_i, {existing->id()});
        co_return true;
    }
    if (proof_.formulas().contains(inner)) {
        co_return false;
    }
    auto child =
        branch(assume(inner, stage_.bottom), {.structural = true, .indirect_proof = false});
    if (!(co_yield child.attempt())) {
        co_return false;
    }
    append_derivation(close_subproof(child, proof_.sequence().size()), rules::not_i);
    co_return true;
}

SearchStep SearchFrame::introduce_conjunction(Binary formula) {
    std::vector<Proof> branches;
    const std::array orders{
        std::pair{formula.left, formula.right},
        std::pair{formula.right, formula.left},
    };
    for (const auto& [first, second] : orders) {
        auto left = branch(fork(first), {.copy_seen = true, .structural = true});
        if (!(co_yield left.attempt())) {
            continue;
        }
        const auto first_id = left.proof_.pop_reiteration(stage_.protected_ids);

        // The second conjunct uses the first conjunct's deductions and the parent's repeat states.
        auto right = branch(left.fork(second), {.structural = true});
        if (!(co_yield right.attempt())) {
            continue;
        }
        const auto second_id = right.proof_.pop_reiteration(stage_.protected_ids);
        right.append_line(goal(), rules::and_i, {first_id, second_id});
        add_branch(branches, right.take_proof());
        if (!stage_.options.exhaustive) {
            break;
        }
    }
    co_return proof_.commit_best_branch(branches);
}

bool SearchFrame::introduce_disjunction(Binary formula) {
    for (const auto& object : proof_.sequence()) {
        const auto* line = std::get_if<LineRef>(&object);
        if (line && ((*line)->formula == LineFormula{formula.left} ||
                     (*line)->formula == LineFormula{formula.right})) {
            append_line(goal(), rules::or_i, {(*line)->id});
            return true;
        }
    }
    std::vector<Proof> branches;
    for (const auto disjunct : {formula.left, formula.right}) {
        if (is_invalid(disjunct)) {
            continue;
        }
        auto child = branch(fork(disjunct));
        if (child.prove()) {
            const auto id = child.proof_.pop_reiteration(stage_.protected_ids);
            child.append_line(goal(), rules::or_i, {id});
            add_branch(branches, child.take_proof());
            if (!stage_.options.exhaustive) {
                break;
            }
        }
    }
    return proof_.commit_best_branch(branches);
}

SearchStep SearchFrame::introduce_implication(Binary formula) {
    const auto existing = find_subproof(proof_.sequence(), formula.left, formula.right);
    if (existing) {
        append_line(goal(), rules::imp_i, {existing->id()});
        co_return true;
    }
    auto child =
        branch(assume(formula.left, formula.right), {.copy_seen = true, .structural = true});
    if (!(co_yield child.attempt())) {
        co_return false;
    }
    append_derivation(close_subproof(child, proof_.sequence().size()), rules::imp_i);
    co_return true;
}

SearchStep SearchFrame::introduce_biconditional(Binary formula) {
    std::vector<ProofObject> added;
    std::vector<ProofId> citations;
    const std::array directions{
        std::pair{formula.left, formula.right},
        std::pair{formula.right, formula.left},
    };
    for (const auto& [assumption, conclusion] : directions) {
        auto scope = find_subproof(proof_.sequence(), assumption, conclusion);
        if (!scope) {
            scope = find_subproof(added, assumption, conclusion);
        }
        if (!scope) {
            auto child = branch(assume(assumption, conclusion, added), {.structural = true});
            if (!(co_yield child.attempt())) {
                co_return false;
            }
            scope = close_subproof(child, proof_.sequence().size() + added.size());
            added.emplace_back(scope);
        }
        citations.push_back(scope->id());
    }
    added.emplace_back(stage_.context.make_line(goal(), rules::iff_i, std::move(citations)));
    proof_.append(added);
    co_return true;
}

bool SearchFrame::indirect_proof(std::optional<ProofScore> best_score) {
    const auto assumption = negate(goal());
    const auto existing = find_subproof(proof_.sequence(), assumption, stage_.bottom);
    if (existing) {
        append_line(goal(), "IP", {existing->id()});
        return true;
    }
    if (proof_.formulas().contains(assumption)) {
        return false;
    }
    std::optional<std::int64_t> line_limit;
    if (best_score) {
        line_limit = static_cast<std::int64_t>(best_score->line_count) - 1;
        if (proof_.score().indirect_proof_count + 1 >= best_score->indirect_proof_count) {
            --*line_limit;
        }
    }
    auto child = branch(
        assume(assumption, stage_.bottom),
        {.copy_seen = line_limit.has_value(), .indirect_proof = false, .line_limit = line_limit});
    if (!child.prove()) {
        return false;
    }
    append_derivation(close_subproof(child, proof_.sequence().size()), "IP");
    return true;
}

} // namespace nd_prover::port
