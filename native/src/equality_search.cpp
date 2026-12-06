#include "search_frame.hpp"

#include <algorithm>

namespace nd_prover::port {
namespace {

struct OrientedEquality {
    const ProofLine* line;
    TermId larger;
    TermId smaller;
    TermOrderKey smaller_key;
};

std::vector<OrientedEquality> oriented_equalities(const Proof& proof, SyntaxStore& syntax) {
    std::vector<OrientedEquality> oriented;
    for (const auto* line : proof.lines_of_type(LineKind::equality)) {
        const auto [left, right] =
            std::get<Equality>(syntax.formula(std::get<FormulaId>(line->formula)));
        if (left == right || !syntax.is_ground(left) || !syntax.is_ground(right)) {
            continue;
        }
        const auto left_key = syntax.order_key(left, TermText::repr);
        const auto right_key = syntax.order_key(right, TermText::repr);
        if (right_key < left_key) {
            oriented.push_back({line, left, right, right_key});
        } else {
            oriented.push_back({line, right, left, left_key});
        }
    }
    // Reduce longer terms first within a pair and keep equal keys in original line order.
    std::ranges::stable_sort(oriented, {}, &OrientedEquality::smaller_key);
    return oriented;
}

bool reflexive(const FormulaNode& node) {
    const auto* equality = std::get_if<Equality>(&node);
    return equality && equality->left == equality->right;
}

} // namespace

bool SearchFrame::introduce_equality(Equality formula) {
    if (formula.left != formula.right || !stage_.syntax.is_ground(formula.left)) {
        return false;
    }
    append_line(goal(), "=I", {});
    return true;
}

bool SearchFrame::eliminate_equality(bool reduce) {
    const auto target = goal();
    if (!reduce && (target == stage_.bottom || reflexive(stage_.syntax.formula(target)))) {
        return false;
    }
    const auto equalities = oriented_equalities(proof_, stage_.syntax);
    if (equalities.empty()) {
        return false;
    }
    if (reduce) {
        for (const auto& equality : equalities) {
            for (const auto& object : proof_.sequence()) {
                const auto* line = std::get_if<LineRef>(&object);
                if (!line) {
                    continue;
                }
                check_timeout();
                const auto* source = std::get_if<FormulaId>(&(*line)->formula);
                if (!source || !stage_.terms.ground_terms(*source).contains(equality.larger)) {
                    continue;
                }
                const auto rewritten =
                    stage_.terms.substitute(*source, equality.larger, equality.smaller);
                if (!reflexive(stage_.syntax.formula(rewritten)) &&
                    !proof_.formulas().contains(rewritten)) {
                    append_line(rewritten, "=E", {equality.line->id, (*line)->id});
                    return true;
                }
            }
        }
        return false;
    }

    const auto sources = proof_.lines_of_same_kind(target);
    for (const auto& equality : equalities) {
        for (const auto* line : sources) {
            check_timeout();
            const auto source = std::get<FormulaId>(line->formula);
            const auto& terms = stage_.terms.ground_terms(source);
            const bool has_larger = terms.contains(equality.larger);
            const bool has_smaller = terms.contains(equality.smaller);
            const bool matches =
                (has_larger && stage_.syntax.matches_selective_substitution(
                                   source, equality.larger, equality.smaller, target)) ||
                (has_smaller && stage_.syntax.matches_selective_substitution(
                                    source, equality.smaller, equality.larger, target));
            if (matches) {
                append_line(target, "=E", {equality.line->id, line->id});
                return true;
            }
        }
    }
    return false;
}

bool SearchFrame::force_equality() {
    if (proof_.lines_of_type(LineKind::equality).empty()) {
        return false;
    }
    // Each recursive attempt can evict ground-term entries used by its parent.
    const auto terms = stage_.terms.ground_terms(goal());
    for (const auto& oriented : oriented_equalities(proof_, stage_.syntax)) {
        if (!terms.contains(oriented.larger)) {
            continue;
        }
        const auto reduced = stage_.terms.substitute(goal(), oriented.larger, oriented.smaller);
        auto child = branch(fork(reduced), {.copy_seen = true});
        if (child.prove()) {
            const auto source = child.proof_.pop_reiteration(stage_.protected_ids);
            child.append_line(goal(), "=E", {oriented.line->id, source});
            proof_.commit_branch(child.proof_);
            return true;
        }
    }
    return false;
}

} // namespace nd_prover::port
