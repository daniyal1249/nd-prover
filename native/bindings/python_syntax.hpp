#pragma once

#include "prover/syntax.hpp"

#include <nanobind/nanobind.h>

#include <array>
#include <cstddef>
#include <span>
#include <unordered_map>
#include <vector>

namespace nd_prover::port {

// Owns the Python references for one syntax store. Use while holding the GIL.
class PythonSyntax {
public:
    PythonSyntax();

    SyntaxStore& core() {
        return core_;
    }
    Expression from_python(nanobind::handle node);
    FormulaId from_formula(nanobind::handle node);
    TermId from_term(nanobind::handle node);
    std::vector<TermId> from_terms(nanobind::iterable nodes);
    nanobind::object to_python(Expression node);
    nanobind::object to_formula(FormulaId id);
    nanobind::object to_term(TermId id);
    nanobind::list to_terms(std::span<const TermId> ids);
    nanobind::tuple order_key(nanobind::handle term, bool repr);

private:
    enum class AstKind {
        bottom,
        negation,
        conjunction,
        disjunction,
        implication,
        biconditional,
        function,
        variable,
        predicate,
        equality,
        universal,
        existential,
        box,
        diamond,
        marker,
        count,
    };
    struct Imported {
        nanobind::object owner;
        Expression node;
    };

    const nanobind::object& python_type(AstKind kind) const;
    Expression import_node(nanobind::handle node);
    std::vector<TermId> import_arguments(nanobind::handle node);
    SymbolId import_name(nanobind::handle node);
    nanobind::str export_name(SymbolId id);
    nanobind::tuple export_arguments(ArgumentRange range);

    SyntaxStore core_;
    std::array<nanobind::object, static_cast<std::size_t>(AstKind::count)> types_;
    std::unordered_map<PyTypeObject*, AstKind> kinds_;
    std::unordered_map<PyObject*, Imported> imported_;
    std::unordered_map<SymbolId, nanobind::str, SyntaxIdHash> names_;
    std::unordered_map<FormulaId, nanobind::object, SyntaxIdHash> exported_formulas_;
    std::unordered_map<TermId, nanobind::object, SyntaxIdHash> exported_terms_;
};

void bind_python_syntax(nanobind::module_& module);

} // namespace nd_prover::port
