#include "prover/syntax.hpp"

#include "prover/detail/overloaded.hpp"

#include <algorithm>
#include <stdexcept>
#include <unordered_set>
#include <utility>

namespace nd_prover::port {

std::vector<TermId> SyntaxStore::collect_terms(Expression root,
                                               TermSelection selection,
                                               bool free) const {
    struct Frame {
        Expression node;
        bool leave_binder = false;
    };
    std::vector<Frame> pending{{root}};
    std::vector<TermId> bound;
    std::vector<TermId> result;
    std::unordered_set<TermId, SyntaxIdHash> seen;

    const auto push_args = [&](ArgumentRange range) {
        const auto args = arguments(range);
        for (auto child = args.rbegin(); child != args.rend(); ++child) {
            pending.push_back({*child});
        }
    };
    while (!pending.empty()) {
        const auto [node, leave_binder] = pending.back();
        pending.pop_back();
        if (leave_binder) {
            bound.pop_back();
        } else if (const auto* id = std::get_if<TermId>(&node)) {
            const auto& value = term(*id);
            const bool variable = value.kind == TermKind::variable;
            const bool selected = selection == TermSelection::all ||
                                  (selection == TermSelection::ground && value.ground) ||
                                  (selection == TermSelection::variables && variable) ||
                                  (selection == TermSelection::constants && is_constant(*id));
            // Filter bound variable occurrences while keeping their enclosing compound terms.
            if (selected && (!variable || std::ranges::find(bound, *id) == bound.end()) &&
                seen.insert(*id).second) {
                result.push_back(*id);
            }
            push_args(value.args);
        } else if (const auto* id = std::get_if<FormulaId>(&node)) {
            std::visit(detail::Overloaded{
                           [](Bottom) {},
                           [&](Unary f) { pending.push_back({f.inner}); },
                           [&](Binary f) {
                               pending.push_back({f.right});
                               pending.push_back({f.left});
                           },
                           [&](Predicate f) { push_args(f.args); },
                           [&](Equality f) {
                               pending.push_back({f.right});
                               pending.push_back({f.left});
                           },
                           [&](Quantified f) {
                               if (free && (selection == TermSelection::all ||
                                            selection == TermSelection::variables)) {
                                   bound.push_back(f.var);
                                   pending.push_back({f.var, true});
                               }
                               pending.push_back({f.inner});
                           },
                       },
                       formula(*id));
        }
    }
    return result;
}

std::vector<TermId> SyntaxStore::substitute_arguments(ArgumentRange args,
                                                      TermId source,
                                                      TermId replacement) {
    std::vector<TermId> changed;
    for (std::size_t i = 0; i < args.size; ++i) {
        // Read by index on each iteration since an inner substitution can grow the argument store.
        const auto original = arguments_[args.offset + i];
        const auto rewritten = substitute_term(original, source, replacement);
        if (changed.empty() && rewritten != original) {
            changed.reserve(args.size);
            const auto start = arguments_.begin() + args.offset;
            changed.insert(changed.end(), start, start + i);
        }
        if (rewritten != original || !changed.empty()) {
            changed.push_back(rewritten);
        }
    }
    return changed;
}

TermId SyntaxStore::substitute_term(TermId root, TermId source, TermId replacement) {
    if (root == source) {
        return replacement;
    }
    const TermNode node = term(root);
    const auto changed = substitute_arguments(node.args, source, replacement);
    return changed.empty() ? root : function(node.name, changed);
}

FormulaId SyntaxStore::substitute_formula(FormulaId root,
                                          TermId source,
                                          TermId replacement,
                                          std::span<const TermId> ignored_binders) {
    const FormulaNode node = formula(root);
    const auto rewrite = [&](FormulaId child) {
        return substitute_formula(child, source, replacement, ignored_binders);
    };
    return std::visit(
        detail::Overloaded{
            [&](Bottom) { return root; },
            [&](Unary f) {
                const auto inner = rewrite(f.inner);
                return inner == f.inner ? root : unary(f.kind, inner);
            },
            [&](Binary f) {
                const auto left = rewrite(f.left);
                const auto right = rewrite(f.right);
                return left == f.left && right == f.right ? root : binary(f.kind, left, right);
            },
            [&](Predicate f) {
                const auto changed = substitute_arguments(f.args, source, replacement);
                return changed.empty() ? root : predicate(f.name, changed);
            },
            [&](Equality f) {
                const auto left = substitute_term(f.left, source, replacement);
                const auto right = substitute_term(f.right, source, replacement);
                return left == f.left && right == f.right ? root : equality(left, right);
            },
            [&](Quantified f) {
                if (f.var == source ||
                    std::ranges::find(ignored_binders, f.var) != ignored_binders.end()) {
                    return root;
                }
                const auto inner = rewrite(f.inner);
                return inner == f.inner ? root : quantified(f.kind, f.var, inner);
            },
        },
        node);
}

Expression SyntaxStore::substitute(Expression root,
                                   TermId source,
                                   TermId replacement,
                                   std::span<const TermId> ignored_binders) {
    if (source == replacement) {
        return root;
    }
    return std::visit(
        detail::Overloaded{
            [&](FormulaId id) -> Expression {
                const std::vector<TermId> binders(ignored_binders.begin(), ignored_binders.end());
                return substitute_formula(id, source, replacement, binders);
            },
            [&](TermId id) -> Expression { return substitute_term(id, source, replacement); },
            [](BoxMarker marker) -> Expression { return marker; },
        },
        root);
}

bool SyntaxStore::match(FormulaId pattern,
                        FormulaId instance,
                        TermId source,
                        std::optional<TermId> replacement,
                        std::optional<TermId>& witness) const {
    std::vector<std::pair<Expression, Expression>> pending{{pattern, instance}};
    const auto append_args = [&](ArgumentRange left, ArgumentRange right) {
        if (left.size != right.size) {
            return false;
        }
        const auto a = arguments(left);
        const auto b = arguments(right);
        for (std::size_t i = 0; i < left.size; ++i) {
            pending.emplace_back(a[i], b[i]);
        }
        return true;
    };
    while (!pending.empty()) {
        const auto [left, right] = pending.back();
        pending.pop_back();
        // Selective replacement permits unchanged subtrees. Instance matching still checks the
        // witness.
        if (replacement && left == right) {
            continue;
        }
        if (const auto* left_id = std::get_if<TermId>(&left)) {
            const auto right_id = std::get<TermId>(right);
            if (*left_id == source) {
                if (replacement) {
                    if (right_id != source && right_id != *replacement) {
                        return false;
                    }
                } else {
                    if (!is_ground(right_id) || (witness && *witness != right_id)) {
                        return false;
                    }
                    witness = right_id;
                }
                continue;
            }
            const auto& a = term(*left_id);
            const auto& b = term(right_id);
            if (a.kind != b.kind || a.name != b.name || !append_args(a.args, b.args)) {
                return false;
            }
            continue;
        }

        const auto& a = formula(std::get<FormulaId>(left));
        const auto& b = formula(std::get<FormulaId>(right));
        if (a.index() != b.index()) {
            return false;
        }
        const bool agrees =
            std::visit(detail::Overloaded{
                           [](Bottom) { return true; },
                           [&](Unary f) {
                               const auto other = std::get<Unary>(b);
                               pending.emplace_back(f.inner, other.inner);
                               return f.kind == other.kind;
                           },
                           [&](Binary f) {
                               const auto other = std::get<Binary>(b);
                               pending.emplace_back(f.left, other.left);
                               pending.emplace_back(f.right, other.right);
                               return f.kind == other.kind;
                           },
                           [&](Predicate f) {
                               const auto other = std::get<Predicate>(b);
                               return f.name == other.name && append_args(f.args, other.args);
                           },
                           [&](Equality f) {
                               const auto other = std::get<Equality>(b);
                               pending.emplace_back(f.left, other.left);
                               pending.emplace_back(f.right, other.right);
                               return true;
                           },
                           [&](Quantified f) {
                               const auto other = std::get<Quantified>(b);
                               if (f.kind != other.kind || f.var != other.var) {
                                   return false;
                               }
                               if (f.var == source) {
                                   return f.inner == other.inner;
                               }
                               pending.emplace_back(f.inner, other.inner);
                               return true;
                           },
                       },
                       a);
        if (!agrees) {
            return false;
        }
    }
    return true;
}

InstanceMatch SyntaxStore::match_instance(FormulaId pattern, TermId var, FormulaId instance) const {
    if (term(var).kind != TermKind::variable) {
        throw std::invalid_argument("An instance pattern requires a variable");
    }
    std::optional<TermId> witness;
    const bool matches = match(pattern, instance, var, std::nullopt, witness);
    return {matches, matches ? witness : std::nullopt};
}

bool SyntaxStore::matches_selective_substitution(FormulaId pattern,
                                                 TermId source,
                                                 TermId replacement,
                                                 FormulaId instance) const {
    std::optional<TermId> witness;
    return match(pattern, instance, source, replacement, witness);
}

} // namespace nd_prover::port
