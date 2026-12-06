#include "first_order_terms.hpp"

#include <array>
#include <string>
#include <string_view>

namespace nd_prover::port {

FirstOrderTerms::FirstOrderTerms(SyntaxStore& syntax,
                                 ProofContext& context,
                                 std::optional<std::span<const TermId>> fresh_alphabet)
    : syntax_(syntax), context_(context), fresh_alphabet_(fresh_alphabet) {
}

std::size_t FirstOrderTerms::InstanceKeyHash::operator()(InstanceKey key) const noexcept {
    const std::size_t formula = key.formula.value;
    return formula ^ (key.term.value + 0x9e3779b9u + (formula << 6) + (formula >> 2));
}

const TermSet& FirstOrderTerms::ground_terms(FormulaId formula) {
    return ground_terms_.get(formula, [&] {
        const auto terms = syntax_.collect_terms(formula, TermSelection::ground);
        return TermSet(terms.begin(), terms.end());
    });
}

FormulaId FirstOrderTerms::instantiate(FormulaId formula, TermId term) {
    return instances_.get({formula, term}, [&] {
        const auto node = std::get<Quantified>(syntax_.formula(formula));
        return substitute(node.inner, node.var, term);
    });
}

FormulaId FirstOrderTerms::substitute(FormulaId formula, TermId source, TermId replacement) {
    return std::get<FormulaId>(syntax_.substitute(formula, source, replacement));
}

TermId FirstOrderTerms::named_constant(char name) {
    const std::string_view symbol(&name, 1);
    if (const auto id = syntax_.find_symbol(symbol)) {
        return syntax_.function(*id);
    }
    return syntax_.function(syntax_.intern_symbol(symbol, {'\'', name, '\''}));
}

const TermSet& FirstOrderTerms::frontier(FormulaId formula, TermId seed) {
    return frontier_.get({formula, seed}, [&] { return ground_terms(instantiate(formula, seed)); });
}

std::vector<TermId> FirstOrderTerms::candidates(const Proof& proof) {
    const auto goals = ground_terms(proof.goal().value());
    TermSet assumptions;
    for (const auto formula : proof.effective_assumptions()) {
        const auto& terms = ground_terms(formula);
        assumptions.insert(terms.begin(), terms.end());
    }
    auto seeds = goals;
    seeds.insert(assumptions.begin(), assumptions.end());
    if (seeds.empty()) {
        seeds.insert(named_constant('a'));
    }

    TermSet generated;
    for (const auto* line : proof.lines_of_type(LineKind::universal)) {
        const auto universal = std::get<FormulaId>(line->formula);
        for (const auto seed : seeds) {
            const auto& terms = frontier(universal, seed);
            generated.insert(terms.begin(), terms.end());
        }
    }
    const std::array<const TermSet*, 4> groups{&goals, &assumptions, &seeds, &generated};
    std::vector<TermId> ordered;
    TermSet seen;
    for (const auto* group : groups) {
        std::vector<TermId> terms;
        terms.reserve(group->size());
        for (const auto term : *group) {
            if (seen.insert(term).second) {
                terms.push_back(term);
            }
        }
        syntax_.sort_terms(terms, TermOrder::length_then_printed);
        ordered.insert(ordered.end(), terms.begin(), terms.end());
    }
    return ordered;
}

std::optional<TermId> FirstOrderTerms::fresh_constant(const Proof& proof, const TermSet& excluded) {
    const auto available = [&](TermId candidate) {
        return !proof.used_constants().contains(candidate) && !excluded.contains(candidate);
    };
    for (const auto& object : proof.sequence()) {
        const auto* line = std::get_if<LineRef>(&object);
        if (!line || (*line)->is_effective_assumption()) {
            continue;
        }
        if (const auto* formula = std::get_if<FormulaId>(&(*line)->formula)) {
            const auto& constants = context_.constants(*formula);
            std::vector<TermId> terms;
            for (const auto term : constants) {
                if (available(term)) {
                    terms.push_back(term);
                }
            }
            if (!terms.empty()) {
                syntax_.sort_terms(terms, TermOrder::printed);
                return terms.front();
            }
        }
    }
    if (fresh_alphabet_) {
        for (const auto constant : *fresh_alphabet_) {
            if (available(constant)) {
                return constant;
            }
        }
    } else {
        constexpr std::string_view names = "abcdefghijklmnopqr";
        for (const auto name : names) {
            const auto term = named_constant(name);
            if (available(term)) {
                return term;
            }
        }
    }
    return std::nullopt;
}

} // namespace nd_prover::port
