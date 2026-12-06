#include "prover/syntax.hpp"

#include "prover/detail/overloaded.hpp"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <utility>

namespace nd_prover::port {
namespace {

std::uint32_t checked_size(std::size_t size) {
    if (size > std::numeric_limits<std::uint32_t>::max()) {
        throw std::length_error("Native syntax store is full");
    }
    return static_cast<std::uint32_t>(size);
}

std::size_t mix(std::size_t seed, std::size_t value) {
    return seed ^ (value + 0x9e3779b9U + (seed << 6) + (seed >> 2));
}

std::size_t hash_arguments(std::size_t seed, std::span<const TermId> args) {
    for (TermId id : args) {
        seed = mix(seed, id.value);
    }
    return seed;
}

std::size_t hash_formula(const FormulaNode& formula, std::span<const TermId> args) {
    const auto tag = formula.index();
    return std::visit(
        detail::Overloaded{
            [&](Bottom) { return tag; },
            [&](Unary node) {
                return mix(mix(tag, static_cast<std::size_t>(node.kind)), node.inner.value);
            },
            [&](Binary node) {
                const auto connective = mix(tag, static_cast<std::size_t>(node.kind));
                return mix(mix(connective, node.left.value), node.right.value);
            },
            [&](Predicate node) { return hash_arguments(mix(tag, node.name.value), args); },
            [&](Equality node) { return mix(mix(tag, node.left.value), node.right.value); },
            [&](Quantified node) {
                const auto quantifier = mix(tag, static_cast<std::size_t>(node.kind));
                return mix(mix(quantifier, node.var.value), node.inner.value);
            },
        },
        formula);
}

} // namespace

std::size_t SyntaxStore::SymbolHash::operator()(std::string_view name) const noexcept {
    return std::hash<std::string_view>{}(name);
}

std::optional<SymbolId> SyntaxStore::find_symbol(std::string_view name) const {
    const auto found = symbol_ids_.find(name);
    if (found == symbol_ids_.end()) {
        return std::nullopt;
    }
    return found->second;
}

SymbolId SyntaxStore::intern_symbol(std::string_view name, std::string python_repr) {
    if (const auto id = find_symbol(name)) {
        return *id;
    }
    const SymbolId id{checked_size(symbols_.size())};
    const auto entry = symbol_ids_.emplace(name, id).first;
    try {
        symbols_.push_back({entry->first, std::move(python_repr)});
    } catch (...) {
        symbol_ids_.erase(entry);
        throw;
    }
    return id;
}

std::string_view SyntaxStore::symbol_name(SymbolId id) const {
    return symbols_.at(id.value).name;
}

ArgumentRange SyntaxStore::append_arguments(std::span<const TermId> args) {
    const ArgumentRange range{checked_size(arguments_.size()), checked_size(args.size())};
    if (args.empty()) {
        return range;
    }
    checked_size(arguments_.size() + args.size());
    // A caller may construct a node from another node's argument range in this store.
    std::less<const TermId*> before;
    if (!arguments_.empty() && !before(args.data(), arguments_.data()) &&
        before(args.data(), arguments_.data() + arguments_.size())) {
        const auto source = args.data() - arguments_.data();
        const auto count = args.size();
        arguments_.resize(arguments_.size() + count);
        std::copy_n(arguments_.begin() + source, count, arguments_.begin() + range.offset);
    } else {
        arguments_.insert(arguments_.end(), args.begin(), args.end());
    }
    return range;
}

TermId SyntaxStore::intern_term(TermKind kind, SymbolId name, std::span<const TermId> args) {
    const auto hash = hash_arguments(mix(static_cast<std::size_t>(kind), name.value), args);
    const auto [first, end] = term_ids_.equal_range(hash);
    for (auto candidate = first; candidate != end; ++candidate) {
        const auto& node = term(candidate->second);
        if (node.kind == kind && node.name == name &&
            std::ranges::equal(arguments(node.args), args)) {
            return candidate->second;
        }
    }
    const TermId id{checked_size(terms_.size())};
    const bool ground = kind == TermKind::function &&
                        std::ranges::all_of(args, [&](TermId child) { return is_ground(child); });
    terms_.push_back({name, append_arguments(args), kind, ground});
    term_ids_.emplace(hash, id);
    return id;
}

FormulaId SyntaxStore::intern_formula(FormulaNode node, std::span<const TermId> args) {
    const auto hash = hash_formula(node, args);
    const auto [first, end] = formula_ids_.equal_range(hash);
    for (auto candidate = first; candidate != end; ++candidate) {
        const auto& existing = formula(candidate->second);
        if (const auto* pred = std::get_if<Predicate>(&node)) {
            const auto* other = std::get_if<Predicate>(&existing);
            if (other && other->name == pred->name &&
                std::ranges::equal(arguments(other->args), args)) {
                return candidate->second;
            }
        } else if (existing == node) {
            return candidate->second;
        }
    }
    const FormulaId id{checked_size(formulas_.size())};
    if (auto* pred = std::get_if<Predicate>(&node)) {
        pred->args = append_arguments(args);
    }
    formulas_.push_back(node);
    formula_ids_.emplace(hash, id);
    return id;
}

TermId SyntaxStore::variable(SymbolId name) {
    return intern_term(TermKind::variable, name, {});
}
TermId SyntaxStore::function(SymbolId name, std::span<const TermId> args) {
    return intern_term(TermKind::function, name, args);
}
FormulaId SyntaxStore::bottom() {
    return intern_formula(Bottom{});
}
FormulaId SyntaxStore::unary(UnaryKind kind, FormulaId inner) {
    return intern_formula(Unary{kind, inner});
}
FormulaId SyntaxStore::binary(BinaryKind kind, FormulaId left, FormulaId right) {
    return intern_formula(Binary{kind, left, right});
}
FormulaId SyntaxStore::predicate(SymbolId name, std::span<const TermId> args) {
    return intern_formula(Predicate{name, {}}, args);
}
FormulaId SyntaxStore::equality(TermId left, TermId right) {
    return intern_formula(Equality{left, right});
}
FormulaId SyntaxStore::quantified(QuantifierKind kind, TermId var, FormulaId inner) {
    if (term(var).kind != TermKind::variable) {
        throw std::invalid_argument("A quantifier binder must be a variable");
    }
    return intern_formula(Quantified{kind, var, inner});
}

} // namespace nd_prover::port
