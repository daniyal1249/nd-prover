#pragma once

#include <compare>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <variant>
#include <vector>

namespace nd_prover::port {

template <class Tag>
struct SyntaxId {
    std::uint32_t value;
    friend bool operator==(SyntaxId, SyntaxId) = default;
};

using SymbolId = SyntaxId<struct SymbolTag>;
using TermId = SyntaxId<struct TermTag>;
using FormulaId = SyntaxId<struct FormulaTag>;

struct SyntaxIdHash {
    template <class Tag>
    std::size_t operator()(SyntaxId<Tag> id) const noexcept {
        return id.value;
    }
};

struct ArgumentRange {
    std::uint32_t offset;
    std::uint32_t size;
    friend bool operator==(ArgumentRange, ArgumentRange) = default;
};

enum class TermKind : std::uint8_t {
    variable,
    function
};
enum class UnaryKind : std::uint8_t {
    negation,
    box,
    diamond
};
enum class BinaryKind : std::uint8_t {
    conjunction,
    disjunction,
    implication,
    biconditional
};
enum class QuantifierKind : std::uint8_t {
    universal,
    existential
};

struct TermNode {
    SymbolId name;
    ArgumentRange args;
    TermKind kind;
    bool ground;
};

struct Bottom {
    friend bool operator==(Bottom, Bottom) = default;
};
struct BoxMarker {
    friend bool operator==(BoxMarker, BoxMarker) = default;
};
struct Unary {
    UnaryKind kind;
    FormulaId inner;
    friend bool operator==(Unary, Unary) = default;
};
struct Binary {
    BinaryKind kind;
    FormulaId left;
    FormulaId right;
    friend bool operator==(Binary, Binary) = default;
};
struct Predicate {
    SymbolId name;
    ArgumentRange args;
    friend bool operator==(Predicate, Predicate) = default;
};
struct Equality {
    TermId left;
    TermId right;
    friend bool operator==(Equality, Equality) = default;
};
struct Quantified {
    QuantifierKind kind;
    TermId var;
    FormulaId inner;
    friend bool operator==(Quantified, Quantified) = default;
};

using FormulaNode = std::variant<Bottom, Unary, Binary, Predicate, Equality, Quantified>;
using Expression = std::variant<FormulaId, TermId, BoxMarker>;

enum class TermSelection {
    all,
    constants,
    ground,
    variables
};
enum class TermText {
    printed,
    repr
};
enum class TermOrder {
    printed,
    length_then_printed,
    length_then_repr
};

struct TermOrderKey {
    std::size_t printed_length;
    std::string_view text;
    friend auto operator<=>(const TermOrderKey&, const TermOrderKey&) = default;
};

struct InstanceMatch {
    bool matches;
    std::optional<TermId> witness;
};

class SyntaxStore {
public:
    SyntaxStore() = default;
    SyntaxStore(const SyntaxStore&) = delete;
    SyntaxStore& operator=(const SyntaxStore&) = delete;

    std::optional<SymbolId> find_symbol(std::string_view name) const;
    SymbolId intern_symbol(std::string_view name, std::string python_repr);
    std::string_view symbol_name(SymbolId id) const;

    TermId variable(SymbolId name);
    TermId function(SymbolId name, std::span<const TermId> args = {});
    FormulaId bottom();
    FormulaId unary(UnaryKind kind, FormulaId inner);
    FormulaId binary(BinaryKind kind, FormulaId left, FormulaId right);
    FormulaId predicate(SymbolId name, std::span<const TermId> args = {});
    FormulaId equality(TermId left, TermId right);
    FormulaId quantified(QuantifierKind kind, TermId var, FormulaId inner);

    // IDs are local to this store. Interning can invalidate node references and argument spans.
    const TermNode& term(TermId id) const {
        return terms_.at(id.value);
    }

    const FormulaNode& formula(FormulaId id) const {
        return formulas_.at(id.value);
    }

    std::span<const TermId> arguments(ArgumentRange range) const {
        return std::span<const TermId>{arguments_}.subspan(range.offset, range.size);
    }

    bool is_constant(TermId id) const {
        const auto& node = term(id);
        return node.kind == TermKind::function && node.args.size == 0;
    }

    bool is_ground(TermId id) const {
        return term(id).ground;
    }

    std::vector<TermId> collect_terms(Expression root,
                                      TermSelection selection,
                                      bool free = true) const;
    Expression substitute(Expression root,
                          TermId source,
                          TermId replacement,
                          std::span<const TermId> ignored_binders = {});
    InstanceMatch match_instance(FormulaId pattern, TermId var, FormulaId instance) const;
    bool matches_selective_substitution(FormulaId pattern,
                                        TermId source,
                                        TermId replacement,
                                        FormulaId instance) const;
    TermOrderKey order_key(TermId id, TermText text);
    void sort_terms(std::span<TermId> ids, TermOrder order);

private:
    struct SymbolHash {
        using is_transparent = void;
        std::size_t operator()(std::string_view name) const noexcept;
    };
    struct Symbol {
        std::string_view name;
        std::string python_repr;
    };
    struct TermRendering {
        std::string printed;
        std::size_t printed_length;
        std::optional<std::string> repr;
    };

    ArgumentRange append_arguments(std::span<const TermId> args);
    TermId intern_term(TermKind kind, SymbolId name, std::span<const TermId> args);
    FormulaId intern_formula(FormulaNode node, std::span<const TermId> args = {});
    std::vector<TermId> substitute_arguments(ArgumentRange args, TermId source, TermId replacement);
    TermId substitute_term(TermId root, TermId source, TermId replacement);
    FormulaId substitute_formula(FormulaId root,
                                 TermId source,
                                 TermId replacement,
                                 std::span<const TermId> ignored_binders);
    bool match(FormulaId pattern,
               FormulaId instance,
               TermId source,
               std::optional<TermId> replacement,
               std::optional<TermId>& witness) const;
    void append_term_text(std::string& text, TermId id, TermText format) const;

    std::unordered_map<std::string, SymbolId, SymbolHash, std::equal_to<>> symbol_ids_;
    std::vector<Symbol> symbols_;
    std::vector<TermId> arguments_;
    std::vector<TermNode> terms_;
    std::vector<FormulaNode> formulas_;
    std::unordered_multimap<std::size_t, TermId> term_ids_;
    std::unordered_multimap<std::size_t, FormulaId> formula_ids_;
    std::unordered_map<TermId, TermRendering, SyntaxIdHash> renderings_;
};

} // namespace nd_prover::port
