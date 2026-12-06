#pragma once

#include "prover/detail/lru_cache.hpp"
#include "prover/syntax.hpp"

#include <compare>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <variant>
#include <vector>

namespace nd_prover::port {

struct ProofId {
    std::uint64_t value;
    friend bool operator==(ProofId, ProofId) = default;
};

struct ProofIdHash {
    std::size_t operator()(ProofId id) const noexcept;
};

using FormulaSet = std::unordered_set<FormulaId, SyntaxIdHash>;
using TermSet = std::unordered_set<TermId, SyntaxIdHash>;
using ProofIdSet = std::unordered_set<ProofId, ProofIdHash>;
using LineFormula = std::variant<FormulaId, BoxMarker>;

enum class LineKind {
    bottom,
    negation,
    conjunction,
    disjunction,
    implication,
    biconditional,
    predicate,
    equality,
    universal,
    existential,
    box,
    diamond,
    box_marker,
    count,
};

struct ProofLine {
    ProofId id;
    LineFormula formula;
    std::string rule;
    std::vector<ProofId> citations;

    bool is_assumption() const;
    bool is_effective_assumption() const;
};

class Proof;
using LineRef = std::shared_ptr<const ProofLine>;
using SubproofRef = std::shared_ptr<const Proof>;
using ProofObject = std::variant<LineRef, SubproofRef>;
using CiterMap = std::unordered_map<ProofId, ProofIdSet, ProofIdHash>;
using ProofLineMap = std::unordered_map<ProofId, LineRef, ProofIdHash>;

ProofId object_id(const ProofObject& object);

struct IndexedLine {
    std::size_t position;
    const ProofLine* line;
};

struct ProofScore {
    std::size_t line_count = 0;
    std::size_t indirect_proof_count = 0;
    friend auto operator<=>(const ProofScore&, const ProofScore&) = default;
};

struct ProofWork {
    std::size_t scope_detaches = 0;
    std::size_t objects_in_detaches = 0;
    std::size_t proof_rebuilds = 0;
    std::size_t objects_in_rebuilds = 0;
    std::size_t rule_appends = 0;
};

// Owns the ID namespace and syntax-derived cache for a search stage.
class ProofContext {
public:
    explicit ProofContext(const SyntaxStore& syntax, ProofWork* work = nullptr);
    ProofContext(const ProofContext&) = delete;
    ProofContext& operator=(const ProofContext&) = delete;

    const SyntaxStore& syntax() const;
    // A cache miss can invalidate a previously returned constant set.
    const TermSet& constants(FormulaId formula);
    ProofId last_id() const;
    void reserve_id(ProofId id);
    ProofId next_id();
    LineRef make_line(LineFormula formula,
                      std::string rule,
                      std::vector<ProofId> citations = {},
                      std::optional<ProofId> imported_id = std::nullopt);
    LineRef copy_line(const ProofLine& line);

private:
    const SyntaxStore& syntax_;
    ProofId last_id_{0};
    detail::LruCache<FormulaId, TermSet, SyntaxIdHash> constants_;
#ifdef ND_PROVER_PORT_PROOF_COUNTERS
    ProofWork* work_;
    friend class Proof;
#endif
};

class Proof {
public:
    // All syntax and proof IDs in a scope belong to its context, which outlives the scope.
    Proof(ProofContext& context,
          std::optional<FormulaId> goal,
          std::span<const ProofObject> sequence = {},
          std::optional<ProofId> imported_id = std::nullopt);

    ProofId id() const;
    std::optional<FormulaId> goal() const;
    ProofScore score() const;
    std::size_t non_reiteration_count() const;
    const FormulaSet& formulas() const;
    const FormulaSet& effective_assumptions() const;
    const TermSet& inherited_constants() const;
    const TermSet& used_constants() const;

    // Scope-owned views and index entries are borrowed until the next mutation of the scope.
    std::span<const ProofObject> sequence() const;
    std::span<const SubproofRef> subproofs() const;
    const ProofLine* first_line(LineFormula formula) const;
    std::optional<IndexedLine> first_negation(FormulaId inner) const;
    std::span<const ProofLine* const> lines_of_type(LineKind kind) const;
    std::span<const ProofLine* const> lines_of_same_kind(LineFormula formula) const;
    std::span<const IndexedLine> ready_implications() const;

    // A value copy retains its logical ID. fork() and copy() create a new branch ID.
    Proof fork(std::optional<FormulaId> goal, std::span<const ProofObject> appended = {}) const;
    Proof copy() const;
    Proof deep_copy() const;
    // Attaching this snapshot as a subproof gives it its own immutable scope value with the same
    // ID.
    SubproofRef snapshot() const;
    void inherit_constants(const TermSet& constants);
    void replace_sequence(std::span<const ProofObject> sequence);
    void append(ProofObject object);
    void append(std::span<const ProofObject> objects);
    ProofId pop_reiteration(const ProofIdSet& protected_ids = {});
    void commit_branch(const Proof& branch);
    bool commit_best_branch(std::span<const Proof> branches);

    ProofLineMap id_to_obj() const;
    CiterMap id_to_citers() const;

private:
    struct State;

    State& detach();
    const TermSet* add_metadata(State& state, const ProofObject& object) const;
    void rebuild_used_constants();
    void include_used_constants(const TermSet& constants);
    void clear_indexes(State& state) const;
    void index_line(State& state, std::size_t position, const ProofLine& line) const;
    void ensure_lookups() const;
    LineKind kind(LineFormula formula) const;

    ProofContext* context_;
    ProofId id_;
    std::optional<FormulaId> goal_;
    std::shared_ptr<State> state_;
    std::shared_ptr<const TermSet> inherited_constants_;
    std::shared_ptr<TermSet> used_constants_;
};

SubproofRef find_subproof(std::span<const ProofObject> sequence,
                          LineFormula assumption,
                          LineFormula conclusion);

} // namespace nd_prover::port
