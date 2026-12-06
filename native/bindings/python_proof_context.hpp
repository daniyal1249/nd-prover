#pragma once

#include "prover/proof.hpp"
#include "python_syntax.hpp"

#include <nanobind/nanobind.h>

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace nd_prover::port {

class PythonProofContext {
public:
    struct PublishedIds {
        ProofId last_imported{0};
        std::uint64_t offset = 0;

        std::uint64_t publish(ProofId id) const;
    };

    PythonProofContext();

    LineFormula line_formula(nanobind::handle node);
    std::optional<FormulaId> goal(nanobind::handle node);
    std::vector<ProofObject> import_objects(nanobind::iterable roots);
    Proof import_proof(nanobind::handle root);
    nanobind::object export_proof(const Proof& proof);
    nanobind::object export_proof(const Proof& proof, PublishedIds ids);
    nanobind::object export_line(const ProofLine& line);
    nanobind::list export_formulas(const FormulaSet& formulas);
    nanobind::list export_terms(const TermSet& terms);
    TermSet import_terms(nanobind::iterable terms);

    void read_python_counter();
    void update_python_counter();
    PublishedIds reserve_python_ids(ProofId last_imported);

    ProofContext& native() {
        return native_;
    }

    PythonSyntax& syntax() {
        return syntax_;
    }

private:
    std::vector<ProofObject> import_roots(std::span<const nanobind::object> roots);
    nanobind::object export_goal(std::optional<FormulaId> goal);
    nanobind::object export_tree(ProofObject root, PublishedIds ids);
    nanobind::object export_line(const ProofLine& line, PublishedIds ids);

    PythonSyntax syntax_;
    ProofContext native_;
    nanobind::object line_type_;
    nanobind::object proof_type_;
    nanobind::object proof_object_type_;
};

} // namespace nd_prover::port
