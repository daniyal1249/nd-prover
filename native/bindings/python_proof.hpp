#pragma once

#include "prover/proof.hpp"

#include <nanobind/nanobind.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>

namespace nd_prover::port {

class PythonProofContext;

// Experimental adapter for differential checks of the internal Python proof representation.
class PythonProof {
public:
    explicit PythonProof(nanobind::handle proof);

    nanobind::object to_python() const;
    std::uint64_t id() const;
    nanobind::tuple score() const;
    std::size_t non_reiteration_count() const;
    nanobind::list formulas() const;
    nanobind::list effective_assumptions() const;
    nanobind::list used_constants() const;
    nanobind::list subproof_ids() const;
    std::optional<std::uint64_t> first_line(nanobind::handle formula) const;
    nanobind::object first_negation(nanobind::handle inner) const;
    nanobind::list lines_of_type(LineKind kind) const;
    nanobind::list ready_implications() const;
    std::optional<std::uint64_t> find_subproof(nanobind::handle assumption,
                                               nanobind::handle conclusion) const;
    nanobind::dict id_to_obj() const;
    nanobind::dict id_to_citers() const;

    PythonProof fork(nanobind::handle goal, nanobind::iterable appended) const;
    PythonProof copy() const;
    PythonProof deep_copy() const;
    void inherit_constants(nanobind::iterable constants);
    void replace_sequence(nanobind::iterable objects);
    void append(nanobind::iterable objects);
    std::uint64_t append_line(nanobind::handle formula,
                              std::string rule,
                              nanobind::iterable citations);
    std::uint64_t pop_reiteration(nanobind::iterable protected_ids);
    bool commit_best_branch(nanobind::iterable branches);

    void remove_uncited(nanobind::iterable protected_ids);
    void replace_reiterations(nanobind::iterable protected_ids);
    void clean(nanobind::iterable protected_ids);
    void translate(nanobind::handle target,
                   nanobind::handle logic,
                   nanobind::dict citations,
                   std::size_t start) const;
    void process(nanobind::handle target, nanobind::handle logic, std::size_t premise_count);

private:
    PythonProof(std::shared_ptr<PythonProofContext> context, Proof proof);

    std::shared_ptr<PythonProofContext> context_;
    Proof proof_;
};

void bind_python_proof(nanobind::module_& module);

} // namespace nd_prover::port
