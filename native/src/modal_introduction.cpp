#include "search_frame.hpp"

#include <array>
#include <optional>
#include <utility>
#include <variant>

namespace nd_prover::port {

SearchStep SearchFrame::introduce_necessity(FormulaId inner) {
    if (const auto existing = find_subproof(proof_.sequence(), BoxMarker{}, inner)) {
        append_line(goal(), rules::box_i, {existing->id()});
        co_return true;
    }

    // A strict proof starts with an empty local context and imports only through modal rules.
    const std::array<ProofObject, 1> prefix{stage_.context.make_line(BoxMarker{}, "AS")};
    Proof strict(stage_.context, inner, prefix);
    strict.inherit_constants(proof_.used_constants());
    import_strict_lines(stage_.context, proof_, strict, stage_.options.frame);
    auto child = branch(std::move(strict), {.structural = true, .indirect_proof = true});
    if (co_yield child.attempt()) {
        append_derivation(child.proof_.snapshot(), rules::box_i);
        co_return true;
    }
    if (stage_.options.intuitionistic) {
        co_return false;
    }
    if (stage_.options.frame == ModalFrame::s5) {
        if (co_yield prepare_r5(inner)) {
            co_return true;
        }
    }
    if (stage_.options.first_order && stage_.options.constant_domain) {
        co_return co_yield prepare_barcan(inner);
    }
    co_return false;
}

SearchStep SearchFrame::prepare_r5(FormulaId inner) {
    auto unboxed = inner;
    while (const auto child = unary_operand(unboxed, UnaryKind::box)) {
        unboxed = *child;
    }
    std::optional<FormulaId> needed;
    if (const auto possible = unary_operand(unboxed, UnaryKind::diamond)) {
        needed = expand_possibility(*possible);
    } else if (const auto negative = unary_operand(unboxed, UnaryKind::negation)) {
        if (const auto boxed = unary_operand(*negative, UnaryKind::box);
            boxed && unary_operand(*boxed, UnaryKind::negation)) {
            needed = unboxed;
        }
    }
    if (!needed || proof_.formulas().contains(*needed)) {
        co_return false;
    }

    auto preparation = branch(fork(*needed), {.copy_seen = true, .indirect_proof = false});
    if (!(co_yield preparation.attempt())) {
        co_return false;
    }
    preparation.proof_.pop_reiteration(stage_.protected_ids);

    auto prepared = branch(preparation.fork(goal()), {.copy_seen = true, .structural = true});
    if (!(co_yield prepared.introduce_necessity(inner))) {
        co_return false;
    }
    proof_.commit_branch(prepared.proof_);
    co_return true;
}

SearchStep SearchFrame::prepare_barcan(FormulaId inner) {
    constexpr auto universal = QuantifierKind::universal;
    std::optional<Quantified> quantified;
    if (const auto* formula = std::get_if<Quantified>(&stage_.syntax.formula(inner));
        formula && formula->kind == universal) {
        quantified = *formula;
    } else if (stage_.options.derived_rules) {
        if (const auto negative = unary_operand(inner, UnaryKind::negation)) {
            if (const auto* existential =
                    std::get_if<Quantified>(&stage_.syntax.formula(*negative));
                existential && existential->kind == QuantifierKind::existential) {
                const auto variable = existential->var;
                quantified = Quantified{universal, variable, negate(existential->inner)};
            }
        }
    }
    if (!quantified) {
        co_return false;
    }

    const auto [kind, variable, body] = *quantified;
    const auto boxed_universal = box(stage_.syntax.quantified(kind, variable, body));
    if (proof_.formulas().contains(boxed_universal)) {
        co_return false;
    }
    const auto needed = stage_.syntax.quantified(kind, variable, box(body));
    auto preparation = branch(fork(needed), {.copy_seen = true});
    if (!(co_yield preparation.attempt())) {
        co_return false;
    }
    const auto source = preparation.proof_.pop_reiteration(stage_.protected_ids);
    preparation.append_line(boxed_universal, "BF", {source});

    if (boxed_universal == goal()) {
        proof_.commit_branch(preparation.proof_);
        co_return true;
    }
    auto prepared = branch(preparation.fork(goal()), {.copy_seen = true, .structural = true});
    if (!(co_yield prepared.introduce_necessity(inner))) {
        co_return false;
    }
    proof_.commit_branch(prepared.proof_);
    co_return true;
}

SearchStep SearchFrame::introduce_possibility(FormulaId inner) {
    auto child = branch(fork(expand_possibility(inner)),
                        {.copy_seen = true, .structural = true, .indirect_proof = false});
    if (!(co_yield child.attempt())) {
        co_return false;
    }
    const auto source = child.proof_.pop_reiteration(stage_.protected_ids);
    child.append_line(goal(), rules::def_dia, {source});
    proof_.commit_branch(child.proof_);
    co_return true;
}

} // namespace nd_prover::port
