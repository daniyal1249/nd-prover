#include "proof_state.hpp"
#include "prover/detail/overloaded.hpp"
#include "prover/proof.hpp"

#include <algorithm>
#include <array>
#include <utility>

namespace nd_prover::port {

LineKind Proof::kind(LineFormula formula) const {
    const auto* id = std::get_if<FormulaId>(&formula);
    if (!id) {
        return LineKind::box_marker;
    }
    return std::visit(detail::Overloaded{
                          [](Bottom) { return LineKind::bottom; },
                          [](Unary node) {
                              constexpr std::array kinds{
                                  LineKind::negation, LineKind::box, LineKind::diamond};
                              return kinds[static_cast<std::size_t>(node.kind)];
                          },
                          [](Binary node) {
                              constexpr std::array kinds{LineKind::conjunction,
                                                         LineKind::disjunction,
                                                         LineKind::implication,
                                                         LineKind::biconditional};
                              return kinds[static_cast<std::size_t>(node.kind)];
                          },
                          [](Predicate) { return LineKind::predicate; },
                          [](Equality) { return LineKind::equality; },
                          [](Quantified node) {
                              return node.kind == QuantifierKind::universal ? LineKind::universal
                                                                            : LineKind::existential;
                          },
                      },
                      context_->syntax().formula(*id));
}

void Proof::clear_indexes(State& state) const {
    state.lookups.reset();
    state.lines_by_type = {};
}

void Proof::index_line(State& state, std::size_t position, const ProofLine& line) const {
    auto& index = *state.lookups;
    const auto* id = std::get_if<FormulaId>(&line.formula);
    if (!id) {
        if (!index.first_marker) {
            index.first_marker = &line;
        }
        return;
    }
    const IndexedLine entry{position, &line};
    if (index.first_lines.try_emplace(*id, &line).second) {
        const auto pending = index.pending_implications.find(*id);
        if (pending != index.pending_implications.end()) {
            for (const auto item : pending->second) {
                // A later antecedent makes an implication ready at its original sequence position.
                const auto place = std::ranges::lower_bound(
                    index.ready_implications, item.position, {}, &IndexedLine::position);
                index.ready_implications.insert(place, item);
            }
            index.pending_implications.erase(pending);
        }
    }

    const auto& node = context_->syntax().formula(*id);
    if (const auto* unary = std::get_if<Unary>(&node);
        unary && unary->kind == UnaryKind::negation) {
        index.first_negations.try_emplace(unary->inner, entry);
    }
    if (const auto* binary = std::get_if<Binary>(&node);
        binary && binary->kind == BinaryKind::implication) {
        if (index.first_lines.contains(binary->left)) {
            index.ready_implications.push_back(entry);
        } else {
            index.pending_implications[binary->left].push_back(entry);
        }
    }
}

void Proof::ensure_lookups() const {
    if (state_->lookups) {
        return;
    }
    auto& state = *state_;
    state.lookups.emplace();
    try {
        for (std::size_t position = 0; position < state.sequence.size(); ++position) {
            if (const auto* line = std::get_if<LineRef>(&state.sequence[position])) {
                index_line(state, position, **line);
            }
        }
    } catch (...) {
        state.lookups.reset();
        throw;
    }
}

const ProofLine* Proof::first_line(LineFormula formula) const {
    ensure_lookups();
    const auto& index = *state_->lookups;
    const auto* id = std::get_if<FormulaId>(&formula);
    if (!id) {
        return index.first_marker;
    }
    const auto found = index.first_lines.find(*id);
    return found == index.first_lines.end() ? nullptr : found->second;
}

std::optional<IndexedLine> Proof::first_negation(FormulaId inner) const {
    ensure_lookups();
    const auto& index = state_->lookups->first_negations;
    const auto found = index.find(inner);
    if (found == index.end()) {
        return std::nullopt;
    }
    return found->second;
}

std::span<const ProofLine* const> Proof::lines_of_type(LineKind wanted) const {
    auto& indexed = state_->lines_by_type.at(static_cast<std::size_t>(wanted));
    if (!indexed) {
        std::vector<const ProofLine*> lines;
        for (const auto& object : state_->sequence) {
            const auto* line = std::get_if<LineRef>(&object);
            if (line && kind((*line)->formula) == wanted) {
                lines.push_back(line->get());
            }
        }
        indexed = std::move(lines);
    }
    return *indexed;
}

std::span<const IndexedLine> Proof::ready_implications() const {
    ensure_lookups();
    return state_->lookups->ready_implications;
}

std::span<const ProofLine* const> Proof::lines_of_same_kind(LineFormula formula) const {
    return lines_of_type(kind(formula));
}

} // namespace nd_prover::port
