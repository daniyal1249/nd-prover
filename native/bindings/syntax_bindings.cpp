#include "python_syntax.hpp"

#include <variant>

namespace nb = nanobind;

namespace nd_prover::port {
namespace {

nb::list collect_terms(PythonSyntax& syntax,
                       nb::handle root,
                       TermSelection selection,
                       bool free = true) {
    return syntax.to_terms(syntax.core().collect_terms(syntax.from_python(root), selection, free));
}

} // namespace

void bind_python_syntax(nb::module_& module) {
    using nb::literals::operator""_a;

    nb::enum_<TermOrder>(module, "TermOrder")
        .value("printed", TermOrder::printed)
        .value("length_then_printed", TermOrder::length_then_printed)
        .value("length_then_repr", TermOrder::length_then_repr);

    nb::class_<PythonSyntax>(module, "Syntax")
        .def(nb::init<>())
        .def("round_trip",
             [](PythonSyntax& syntax, nb::handle root) {
                 return syntax.to_python(syntax.from_python(root));
             })
        .def("structurally_equal",
             [](PythonSyntax& syntax, nb::handle left, nb::handle right) {
                 return syntax.from_python(left) == syntax.from_python(right);
             })
        .def("is_ground_term",
             [](PythonSyntax& syntax, nb::handle node) {
                 const auto value = syntax.from_python(node);
                 const auto* term = std::get_if<TermId>(&value);
                 return term && syntax.core().is_ground(*term);
             })
        .def(
            "terms",
            [](PythonSyntax& syntax, nb::handle root, bool free) {
                return collect_terms(syntax, root, TermSelection::all, free);
            },
            "root"_a,
            "free"_a = true)
        .def("constants",
             [](PythonSyntax& syntax, nb::handle root) {
                 return collect_terms(syntax, root, TermSelection::constants);
             })
        .def("ground_terms",
             [](PythonSyntax& syntax, nb::handle root) {
                 return collect_terms(syntax, root, TermSelection::ground);
             })
        .def("free_vars",
             [](PythonSyntax& syntax, nb::handle root) {
                 return collect_terms(syntax, root, TermSelection::variables);
             })
        .def(
            "substitute",
            [](PythonSyntax& syntax,
               nb::handle root,
               nb::handle source,
               nb::handle replacement,
               nb::iterable ignore) {
                const auto binders = syntax.from_terms(ignore);
                return syntax.to_python(syntax.core().substitute(syntax.from_python(root),
                                                                 syntax.from_term(source),
                                                                 syntax.from_term(replacement),
                                                                 binders));
            },
            "root"_a,
            "source"_a,
            "replacement"_a,
            "ignored_binders"_a = nb::tuple())
        .def("match_instance",
             [](PythonSyntax& syntax, nb::handle pattern, nb::handle var, nb::handle instance) {
                 const auto result = syntax.core().match_instance(syntax.from_formula(pattern),
                                                                  syntax.from_term(var),
                                                                  syntax.from_formula(instance));
                 return nb::make_tuple(
                     result.matches, result.witness ? syntax.to_term(*result.witness) : nb::none());
             })
        .def("matches_selective_substitution",
             [](PythonSyntax& syntax,
                nb::handle pattern,
                nb::handle source,
                nb::handle replacement,
                nb::handle instance) {
                 return syntax.core().matches_selective_substitution(syntax.from_formula(pattern),
                                                                     syntax.from_term(source),
                                                                     syntax.from_term(replacement),
                                                                     syntax.from_formula(instance));
             })
        .def("order_key", &PythonSyntax::order_key, "term"_a, "repr"_a = false)
        .def("sort_terms", [](PythonSyntax& syntax, nb::iterable nodes, TermOrder order) {
            auto ids = syntax.from_terms(nodes);
            syntax.core().sort_terms(ids, order);
            return syntax.to_terms(ids);
        });
}

} // namespace nd_prover::port
