#include "search_frame.hpp"

#include <optional>
#include <variant>

namespace nd_prover::port {
namespace {

std::optional<FormulaId> operand(const SyntaxStore& syntax, FormulaId formula, UnaryKind kind) {
    if (const auto* unary = std::get_if<Unary>(&syntax.formula(formula));
        unary && unary->kind == kind) {
        return unary->inner;
    }
    return std::nullopt;
}

void append_import(
    ProofContext& context, Proof& target, FormulaId formula, const char* rule, ProofId citation) {
    if (!target.formulas().contains(formula)) {
        target.append(context.make_line(formula, rule, {citation}));
    }
}

} // namespace

void import_strict_lines(ProofContext& context,
                         const Proof& enclosing,
                         Proof& target,
                         ModalFrame frame) {
    if (frame == ModalFrame::none) {
        return;
    }
    const auto& syntax = context.syntax();
    const auto boxes = enclosing.lines_of_type(LineKind::box);
    for (const auto* line : boxes) {
        const auto id = std::get<FormulaId>(line->formula);
        append_import(
            context, target, std::get<Unary>(syntax.formula(id)).inner, rules::box_e, line->id);
    }
    if (frame >= ModalFrame::s4) {
        for (const auto* line : boxes) {
            append_import(context, target, std::get<FormulaId>(line->formula), "R4", line->id);
        }
    }
    if (frame == ModalFrame::s5) {
        for (const auto* line : enclosing.lines_of_type(LineKind::negation)) {
            const auto id = std::get<FormulaId>(line->formula);
            const auto inner = std::get<Unary>(syntax.formula(id)).inner;
            if (operand(syntax, inner, UnaryKind::box)) {
                append_import(context, target, id, "R5", line->id);
            }
        }
    }
}

std::optional<FormulaId> SearchFrame::unary_operand(FormulaId formula, UnaryKind kind) const {
    return operand(stage_.syntax, formula, kind);
}

FormulaId SearchFrame::box(FormulaId formula) {
    return stage_.syntax.unary(UnaryKind::box, formula);
}

FormulaId SearchFrame::expand_possibility(FormulaId inner) {
    return negate(box(negate(inner)));
}

bool SearchFrame::eliminate_modal() {
    return (stage_.options.derived_rules && convert_modal()) || eliminate_possibility() ||
           (stage_.options.frame >= ModalFrame::t && eliminate_reflexive_box());
}

bool SearchFrame::convert_modal() {
    for (const auto& object : proof_.sequence()) {
        const auto* line = std::get_if<LineRef>(&object);
        if (!line) {
            continue;
        }
        const auto* id = std::get_if<FormulaId>(&(*line)->formula);
        if (!id) {
            continue;
        }
        const auto* unary = std::get_if<Unary>(&stage_.syntax.formula(*id));
        if (!unary) {
            continue;
        }
        const auto [kind, inner] = *unary;
        std::optional<FormulaId> converted;
        switch (kind) {
        case UnaryKind::negation:
            if (const auto boxed = unary_operand(inner, UnaryKind::box)) {
                const auto dual = stage_.syntax.unary(UnaryKind::diamond, negate(*boxed));
                if (dual == goal()) {
                    converted = dual;
                }
            } else if (const auto possible = unary_operand(inner, UnaryKind::diamond)) {
                converted = box(negate(*possible));
            }
            break;
        case UnaryKind::diamond:
            if (const auto negative = unary_operand(inner, UnaryKind::negation)) {
                converted = negate(box(*negative));
            }
            break;
        case UnaryKind::box:
            if (const auto negative = unary_operand(inner, UnaryKind::negation)) {
                converted = negate(stage_.syntax.unary(UnaryKind::diamond, *negative));
            }
            break;
        }
        if (converted && !proof_.formulas().contains(*converted)) {
            append_line(*converted, "MC", {(*line)->id});
            return true;
        }
    }
    return false;
}

bool SearchFrame::eliminate_possibility() {
    for (const auto* line : proof_.lines_of_type(LineKind::diamond)) {
        const auto expanded = expand_possibility(std::get<Unary>(formula(*line)).inner);
        if (!proof_.formulas().contains(expanded)) {
            append_line(expanded, rules::def_dia, {line->id});
            return true;
        }
    }
    return false;
}

bool SearchFrame::eliminate_reflexive_box() {
    for (const auto* line : proof_.lines_of_type(LineKind::box)) {
        const auto inner = std::get<Unary>(formula(*line)).inner;
        if (!proof_.formulas().contains(inner)) {
            append_line(inner, "RT", {line->id});
            return true;
        }
    }
    return false;
}

bool SearchFrame::eliminate_quantified_modal() {
    return (stage_.options.constant_domain && apply_barcan()) ||
           (stage_.options.derived_rules && apply_converse_barcan()) ||
           (!stage_.options.intuitionistic &&
            (box_disequality() || (stage_.options.derived_rules && box_identity())));
}

bool SearchFrame::apply_barcan() {
    for (const auto* line : proof_.lines_of_type(LineKind::universal)) {
        const auto [kind, variable, inner] = std::get<Quantified>(formula(*line));
        if (const auto boxed = unary_operand(inner, UnaryKind::box)) {
            const auto converted = box(stage_.syntax.quantified(kind, variable, *boxed));
            if (!proof_.formulas().contains(converted)) {
                append_line(converted, "BF", {line->id});
                return true;
            }
        }
    }
    return false;
}

bool SearchFrame::apply_converse_barcan() {
    for (const auto* line : proof_.lines_of_type(LineKind::box)) {
        const auto inner = std::get<Unary>(formula(*line)).inner;
        const auto* quantified = std::get_if<Quantified>(&stage_.syntax.formula(inner));
        if (quantified && quantified->kind == QuantifierKind::universal) {
            const auto [kind, variable, body] = *quantified;
            const auto converted = stage_.syntax.quantified(kind, variable, box(body));
            if (!proof_.formulas().contains(converted)) {
                append_line(converted, "CBF", {line->id});
                return true;
            }
        }
    }
    return false;
}

bool SearchFrame::box_disequality() {
    for (const auto* line : proof_.lines_of_type(LineKind::negation)) {
        const auto inner = std::get<Unary>(formula(*line)).inner;
        if (std::holds_alternative<Equality>(stage_.syntax.formula(inner))) {
            const auto boxed = box(std::get<FormulaId>(line->formula));
            if (!proof_.formulas().contains(boxed)) {
                append_line(boxed, "ND", {line->id});
                return true;
            }
        }
    }
    return false;
}

bool SearchFrame::box_identity() {
    for (const auto* line : proof_.lines_of_type(LineKind::equality)) {
        const auto boxed = box(std::get<FormulaId>(line->formula));
        if (!proof_.formulas().contains(boxed)) {
            append_line(boxed, "NI", {line->id});
            return true;
        }
    }
    return false;
}

} // namespace nd_prover::port
