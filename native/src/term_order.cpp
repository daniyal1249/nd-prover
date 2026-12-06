#include "prover/syntax.hpp"

#include <algorithm>
#include <utility>

namespace nd_prover::port {
namespace {

std::size_t utf8_length(std::string_view text) {
    // Each first byte represents one Python code point, including in surrogate-pass strings.
    return std::ranges::count_if(text, [](unsigned char byte) { return (byte & 0xc0) != 0x80; });
}

} // namespace

void SyntaxStore::append_term_text(std::string& text, TermId id, TermText format) const {
    const auto& node = term(id);
    const auto& symbol = symbols_[node.name.value];
    const bool repr = format == TermText::repr;
    const bool variable = node.kind == TermKind::variable;
    if (repr) {
        text += variable ? "Var(name=" : "Func(name=";
        text += symbol.python_repr;
        if (variable) {
            text += ')';
            return;
        }
        text += ", args=(";
    } else {
        text += symbol.name;
        if (node.args.size == 0) {
            return;
        }
        text += '(';
    }
    const auto args = arguments(node.args);
    for (std::size_t i = 0; i < args.size(); ++i) {
        if (i) {
            text += repr ? ", " : ",";
        }
        append_term_text(text, args[i], format);
    }
    if (repr && args.size() == 1) {
        text += ',';
    }
    text += repr ? "))" : ")";
}

TermOrderKey SyntaxStore::order_key(TermId id, TermText format) {
    auto entry = renderings_.find(id);
    if (entry == renderings_.end()) {
        std::string printed;
        append_term_text(printed, id, TermText::printed);
        const auto length = utf8_length(printed);
        entry =
            renderings_.emplace(id, TermRendering{std::move(printed), length, std::nullopt}).first;
    }
    auto& rendering = entry->second;
    if (format == TermText::printed) {
        return {rendering.printed_length, rendering.printed};
    }
    if (!rendering.repr) {
        std::string repr;
        append_term_text(repr, id, TermText::repr);
        rendering.repr = std::move(repr);
    }
    return {rendering.printed_length, *rendering.repr};
}

void SyntaxStore::sort_terms(std::span<TermId> ids, TermOrder order) {
    const auto format = order == TermOrder::length_then_repr ? TermText::repr : TermText::printed;
    std::vector<std::pair<TermOrderKey, TermId>> keyed;
    keyed.reserve(ids.size());
    for (const auto id : ids) {
        auto key = order_key(id, format);
        if (order == TermOrder::printed) {
            key.printed_length = 0;
        }
        keyed.emplace_back(key, id);
    }
    std::stable_sort(
        keyed.begin(), keyed.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::ranges::transform(keyed, ids.begin(), [](const auto& entry) { return entry.second; });
}

} // namespace nd_prover::port
