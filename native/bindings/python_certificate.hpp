#pragma once

#include "prover/processor.hpp"

#include <nanobind/nanobind.h>

namespace nd_prover::port {

class PythonSyntax;

struct CheckerTarget {
    nanobind::object scope;
    LineNumber first;
};

CheckerTarget active_checker_target(nanobind::handle proof);
CitationMap import_citations(nanobind::dict citations);
void apply_certificate(const CheckerTarget& target,
                       const Certificate& certificate,
                       PythonSyntax& syntax,
                       nanobind::handle logic,
                       nanobind::dict* citations = nullptr);
[[noreturn]] void raise_missing_citation(const MissingCitation& error);

} // namespace nd_prover::port
