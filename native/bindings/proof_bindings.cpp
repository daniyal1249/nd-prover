#include "python_proof.hpp"

#include <nanobind/stl/optional.h>
#include <nanobind/stl/string.h>

namespace nb = nanobind;

namespace nd_prover::port {

void bind_python_proof(nb::module_& module) {
    using nb::literals::operator""_a;

    nb::enum_<LineKind>(module, "LineKind")
        .value("bottom", LineKind::bottom)
        .value("negation", LineKind::negation)
        .value("conjunction", LineKind::conjunction)
        .value("disjunction", LineKind::disjunction)
        .value("implication", LineKind::implication)
        .value("biconditional", LineKind::biconditional)
        .value("predicate", LineKind::predicate)
        .value("equality", LineKind::equality)
        .value("universal", LineKind::universal)
        .value("existential", LineKind::existential)
        .value("box", LineKind::box)
        .value("diamond", LineKind::diamond)
        .value("box_marker", LineKind::box_marker);

    nb::class_<PythonProof>(module, "ProofScope")
        .def(nb::init<nb::handle>())
        .def_prop_ro("id", &PythonProof::id)
        .def("to_python", &PythonProof::to_python)
        .def("score", &PythonProof::score)
        .def("non_reiteration_count", &PythonProof::non_reiteration_count)
        .def("formulas", &PythonProof::formulas)
        .def("effective_assumptions", &PythonProof::effective_assumptions)
        .def("used_constants", &PythonProof::used_constants)
        .def("subproof_ids", &PythonProof::subproof_ids)
        .def("first_line", &PythonProof::first_line)
        .def("first_negation", &PythonProof::first_negation)
        .def("lines_of_type", &PythonProof::lines_of_type)
        .def("ready_implications", &PythonProof::ready_implications)
        .def("find_subproof", &PythonProof::find_subproof)
        .def("id_to_obj", &PythonProof::id_to_obj)
        .def("id_to_citers", &PythonProof::id_to_citers)
        .def("fork", &PythonProof::fork, "goal"_a.none(), "appended"_a = nb::tuple())
        .def("copy", &PythonProof::copy)
        .def("deep_copy", &PythonProof::deep_copy)
        .def("inherit_constants", &PythonProof::inherit_constants)
        .def("replace_sequence", &PythonProof::replace_sequence)
        .def("append", &PythonProof::append)
        .def("append_line",
             &PythonProof::append_line,
             "formula"_a,
             "rule"_a,
             "citations"_a = nb::tuple())
        .def("pop_reiteration", &PythonProof::pop_reiteration, "protected_ids"_a = nb::tuple())
        .def("commit_best_branch", &PythonProof::commit_best_branch)
        .def("remove_uncited", &PythonProof::remove_uncited, "protected_ids"_a = nb::tuple())
        .def("replace_reiterations",
             &PythonProof::replace_reiterations,
             "protected_ids"_a = nb::tuple())
        .def("clean", &PythonProof::clean, "protected_ids"_a = nb::tuple())
        .def("translate",
             &PythonProof::translate,
             "target"_a,
             "logic"_a,
             "citations"_a,
             "start"_a = 0)
        .def("process", &PythonProof::process, "target"_a, "logic"_a, "premise_count"_a);
}

} // namespace nd_prover::port
