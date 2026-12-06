#include "search_frame.hpp"

namespace nd_prover::port {

bool SearchFrame::reiterate_goal() {
    const auto sequence = proof_.sequence();
    if (!sequence.empty()) {
        const auto* end = std::get_if<LineRef>(&sequence.back());
        if (end && (*end)->formula == LineFormula{goal()} && !(*end)->is_assumption()) {
            return true;
        }
    }
    if (const auto* line = proof_.first_line(goal())) {
        append_line(goal(), "R", {line->id});
        return true;
    }
    return false;
}

bool SearchFrame::contradict() {
    for (const auto* line : proof_.lines_of_type(LineKind::negation)) {
        const auto inner = std::get<Unary>(formula(*line)).inner;
        if (const auto* positive = proof_.first_line(inner)) {
            append_line(stage_.bottom, rules::not_e, {line->id, positive->id});
            return true;
        }
    }
    return false;
}

bool SearchFrame::eliminate_conjunction() {
    for (const auto* line : proof_.lines_of_type(LineKind::conjunction)) {
        const auto [kind, left, right] = std::get<Binary>(formula(*line));
        for (const auto conjunct : {left, right}) {
            if (!proof_.formulas().contains(conjunct)) {
                append_line(conjunct, rules::and_e, {line->id});
                return true;
            }
        }
    }
    return false;
}

bool SearchFrame::eliminate_implication() {
    for (const auto entry : proof_.ready_implications()) {
        const auto [kind, left, right] = std::get<Binary>(formula(*entry.line));
        if (!proof_.formulas().contains(right)) {
            append_line(right, rules::imp_e, {entry.line->id, proof_.first_line(left)->id});
            return true;
        }
    }
    return false;
}

bool SearchFrame::eliminate_biconditional() {
    for (const auto* line : proof_.lines_of_type(LineKind::biconditional)) {
        const auto [kind, left, right] = std::get<Binary>(formula(*line));
        const auto* left_line = proof_.first_line(left);
        const auto* right_line = proof_.first_line(right);
        if (left_line && !right_line) {
            append_line(right, rules::iff_e, {line->id, left_line->id});
            return true;
        }
        if (right_line && !left_line) {
            append_line(left, rules::iff_e, {line->id, right_line->id});
            return true;
        }
    }
    return false;
}

bool SearchFrame::disjunctive_syllogism() {
    for (const auto* line : proof_.lines_of_type(LineKind::disjunction)) {
        const auto [kind, left, right] = std::get<Binary>(formula(*line));
        if (proof_.formulas().contains(left) || proof_.formulas().contains(right)) {
            continue;
        }
        const auto not_left = proof_.first_negation(left);
        const auto not_right = proof_.first_negation(right);
        if (not_left && (!not_right || not_left->position <= not_right->position)) {
            append_line(right, "DS", {line->id, not_left->line->id});
            return true;
        }
        if (not_right) {
            append_line(left, "DS", {line->id, not_right->line->id});
            return true;
        }
    }
    return false;
}

bool SearchFrame::modus_tollens() {
    for (const auto* line : proof_.lines_of_type(LineKind::implication)) {
        const auto [kind, left, right] = std::get<Binary>(formula(*line));
        if (proof_.first_negation(left)) {
            continue;
        }
        if (const auto not_right = proof_.first_negation(right)) {
            append_line(negate(left), "MT", {line->id, not_right->line->id});
            return true;
        }
    }
    return false;
}

bool SearchFrame::eliminate_double_negation() {
    for (const auto* line : proof_.lines_of_type(LineKind::negation)) {
        const auto inner = std::get<Unary>(formula(*line)).inner;
        const auto* nested = std::get_if<Unary>(&stage_.syntax.formula(inner));
        if (nested && nested->kind == UnaryKind::negation &&
            !proof_.formulas().contains(nested->inner)) {
            append_line(nested->inner, "DNE", {line->id});
            return true;
        }
    }
    return false;
}

bool SearchFrame::de_morgan() {
    const auto& syntax = stage_.syntax;
    const auto negation_inner = [&](FormulaId id) -> std::optional<FormulaId> {
        const auto* node = std::get_if<Unary>(&syntax.formula(id));
        if (node && node->kind == UnaryKind::negation) {
            return node->inner;
        }
        return std::nullopt;
    };
    for (const auto& object : proof_.sequence()) {
        const auto* ref = std::get_if<LineRef>(&object);
        if (!ref || !std::holds_alternative<FormulaId>((*ref)->formula)) {
            continue;
        }
        const auto& line = **ref;
        const auto id = std::get<FormulaId>(line.formula);
        const auto inner = negation_inner(id);
        const auto* binary = std::get_if<Binary>(&syntax.formula(inner.value_or(id)));
        if (!binary) {
            continue;
        }
        const auto [kind, left, right] = *binary;
        std::optional<FormulaId> transformed;
        if (inner) {
            if (kind == BinaryKind::disjunction) {
                const auto not_left = negate(left);
                transformed =
                    stage_.syntax.binary(BinaryKind::conjunction, not_left, negate(right));
            } else if (kind == BinaryKind::conjunction && !stage_.options.intuitionistic) {
                const auto not_left = negate(left);
                transformed =
                    stage_.syntax.binary(BinaryKind::disjunction, not_left, negate(right));
            }
        } else if (kind == BinaryKind::conjunction || kind == BinaryKind::disjunction) {
            const auto bare_left = negation_inner(left);
            const auto bare_right = negation_inner(right);
            if (bare_left && bare_right) {
                const auto opposite = kind == BinaryKind::conjunction ? BinaryKind::disjunction
                                                                      : BinaryKind::conjunction;
                transformed = negate(stage_.syntax.binary(opposite, *bare_left, *bare_right));
            }
        }
        if (transformed && !proof_.formulas().contains(*transformed)) {
            append_line(*transformed, "DeM", {line.id});
            return true;
        }
    }
    return false;
}

} // namespace nd_prover::port
