#include "search_frame.hpp"

#include <algorithm>
#include <functional>

namespace nd_prover::port {
namespace {

QuantifierKind opposite(QuantifierKind kind) {
    return kind == QuantifierKind::universal ? QuantifierKind::existential
                                             : QuantifierKind::universal;
}

std::optional<FormulaId> quantifier_conversion(SyntaxStore& syntax,
                                               FormulaId id,
                                               bool intuitionistic) {
    const auto& formula = syntax.formula(id);
    if (const auto* quantifier = std::get_if<Quantified>(&formula)) {
        const auto* inner = std::get_if<Unary>(&syntax.formula(quantifier->inner));
        if (inner && inner->kind == UnaryKind::negation) {
            const auto dual =
                syntax.quantified(opposite(quantifier->kind), quantifier->var, inner->inner);
            return syntax.unary(UnaryKind::negation, dual);
        }
    } else if (const auto* negation = std::get_if<Unary>(&formula);
               negation && negation->kind == UnaryKind::negation) {
        const auto* quantifier = std::get_if<Quantified>(&syntax.formula(negation->inner));
        if (quantifier && (!intuitionistic || quantifier->kind == QuantifierKind::existential)) {
            const auto [kind, var, body] = *quantifier;
            return syntax.quantified(opposite(kind), var, syntax.unary(UnaryKind::negation, body));
        }
    }
    return std::nullopt;
}

} // namespace

bool SearchFrame::convert_quantifier() {
    for (const auto& object : proof_.sequence()) {
        const auto* line = std::get_if<LineRef>(&object);
        if (!line) {
            continue;
        }
        if (const auto* formula = std::get_if<FormulaId>(&(*line)->formula)) {
            const auto converted =
                quantifier_conversion(stage_.syntax, *formula, stage_.options.intuitionistic);
            if (converted && !proof_.formulas().contains(*converted)) {
                append_line(*converted, "CQ", {(*line)->id});
                return true;
            }
        }
    }
    return false;
}

bool SearchFrame::eliminate_universal() {
    const auto universals = proof_.lines_of_type(LineKind::universal);
    if (universals.empty()) {
        return false;
    }
    const auto terms = stage_.terms.candidates(proof_);
    for (const auto* line : universals) {
        const auto universal = std::get<FormulaId>(line->formula);
        for (const auto term : terms) {
            const auto instance = stage_.terms.instantiate(universal, term);
            if (!proof_.formulas().contains(instance)) {
                append_line(instance, rules::forall_e, {line->id});
                return true;
            }
        }
    }
    return false;
}

SearchStep SearchFrame::introduce_universal(FormulaId universal) {
    const auto fresh = stage_.terms.fresh_constant(proof_);
    if (!fresh) {
        note_limit(LimitReason::fresh_constants);
        co_return false;
    }
    const auto [kind, variable, body] = std::get<Quantified>(stage_.syntax.formula(universal));
    const auto instance = stage_.terms.substitute(body, variable, *fresh);
    auto child = branch(fork(instance), {.structural = true});
    if (!(co_yield child.attempt())) {
        co_return false;
    }
    const auto source = child.proof_.pop_reiteration(stage_.protected_ids);
    child.append_line(universal, rules::forall_i, {source});
    proof_.commit_branch(child.proof_);
    co_return true;
}

bool SearchFrame::introduce_existential(FormulaId existential) {
    const auto [kind, variable, body] = std::get<Quantified>(stage_.syntax.formula(existential));
    for (const auto& object : proof_.sequence()) {
        const auto* line = std::get_if<LineRef>(&object);
        if (!line) {
            continue;
        }
        if (const auto* formula = std::get_if<FormulaId>(&(*line)->formula);
            formula && stage_.syntax.match_instance(body, variable, *formula).matches) {
            append_line(existential, rules::exists_i, {(*line)->id});
            return true;
        }
    }
    if (try_existential_elimination()) {
        return true;
    }

    const auto terms = stage_.terms.candidates(proof_);
    const auto* binary = std::get_if<Binary>(&stage_.syntax.formula(body));
    if (stage_.options.exhaustive || !binary || binary->kind != BinaryKind::conjunction) {
        for (const auto term : terms) {
            if (prove_existential_instance(stage_.terms.substitute(body, variable, term))) {
                return true;
            }
        }
        return false;
    }
    struct Candidate {
        FormulaId instance;
        int supported_conjuncts;
    };
    std::vector<Candidate> candidates;
    candidates.reserve(terms.size());
    for (const auto term : terms) {
        const auto instance = stage_.terms.substitute(body, variable, term);
        const auto conjunction = std::get<Binary>(stage_.syntax.formula(instance));
        const int supported = proof_.formulas().contains(conjunction.left) +
                              proof_.formulas().contains(conjunction.right);
        candidates.push_back({instance, supported});
    }
    std::ranges::stable_sort(candidates, std::greater{}, &Candidate::supported_conjuncts);
    for (const auto& candidate : candidates) {
        if (prove_existential_instance(candidate.instance)) {
            return true;
        }
    }
    return false;
}

bool SearchFrame::prove_existential_instance(FormulaId instance) {
    auto child = branch(fork(instance));
    if (!child.prove()) {
        return false;
    }
    const auto source = child.proof_.pop_reiteration(stage_.protected_ids);
    child.append_line(goal(), rules::exists_i, {source});
    record_root_candidate(child.proof_);
    proof_.commit_branch(child.proof_);
    return true;
}

bool SearchFrame::eliminate_existential() {
    for (const auto* line : proof_.lines_of_type(LineKind::existential)) {
        const auto existential = std::get<FormulaId>(line->formula);
        const auto [kind, variable, body] =
            std::get<Quantified>(stage_.syntax.formula(existential));
        const auto matches = [&](FormulaId candidate) {
            return stage_.syntax.match_instance(body, variable, candidate).matches;
        };
        if (std::ranges::any_of(proof_.formulas(), matches)) {
            continue;
        }

        auto instance = body;
        const auto variables = stage_.syntax.collect_terms(body, TermSelection::variables);
        if (std::ranges::find(variables, variable) != variables.end()) {
            const auto excluded = stage_.context.constants(existential);
            const auto fresh = stage_.terms.fresh_constant(proof_, excluded);
            if (!fresh) {
                note_limit(LimitReason::fresh_constants);
                continue;
            }
            instance = stage_.terms.substitute(body, variable, *fresh);
        }
        auto scope = find_subproof(proof_.sequence(), instance, goal());
        std::vector<ProofObject> added;
        if (!scope) {
            auto child = branch(assume(instance, goal()));
            if (!child.prove()) {
                continue;
            }
            scope = close_subproof(child, proof_.sequence().size());
            added.emplace_back(scope);
        }
        added.emplace_back(
            stage_.context.make_line(goal(), rules::exists_e, {line->id, scope->id()}));
        const auto result = fork(goal(), added);
        record_root_candidate(result);
        proof_.commit_branch(result);
        return true;
    }
    return false;
}

} // namespace nd_prover::port
