#pragma once

#include "first_order_terms.hpp"
#include "prover/search.hpp"
#include "search_step.hpp"

#include <initializer_list>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace nd_prover::port {

struct DeadlineReached {};

// Interned IDs are ordered for value equality, independently of the scope's hash-table order.
struct SearchKey {
    FormulaId goal;
    std::vector<FormulaId> formulas;

    SearchKey(FormulaId goal, const FormulaSet& formulas);
    friend bool operator==(const SearchKey&, const SearchKey&) = default;
};

struct SearchKeyHash {
    std::size_t operator()(const SearchKey& key) const noexcept;
};

struct ScopeState {
    std::vector<FormulaId> assumptions;
    std::vector<TermId> constants;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> subproofs;
    bool indirect_proof;

    ScopeState(const Proof& proof, bool indirect_proof);
    friend bool operator==(const ScopeState&, const ScopeState&) = default;
};

struct RepeatState {
    SearchKey key;
    std::optional<ScopeState> scope;
    friend bool operator==(const RepeatState&, const RepeatState&) = default;
};

struct RepeatStateHash {
    std::size_t operator()(const RepeatState& state) const noexcept;
};

using SeenStates = std::unordered_map<RepeatState, ProofScore, RepeatStateHash>;

struct SearchStage {
    SyntaxStore& syntax;
    ProofContext& context;
    SearchOptions options;
    const SearchLimits& limits;
    const ProofIdSet& protected_ids;
    const ValidityCheck& validity;
    const std::function<SearchClock::time_point()>& now;
    FormulaId bottom;
    FirstOrderTerms terms;
    SearchWork* work;
    std::unordered_set<SearchKey, SearchKeyHash> valid_queries;
    std::optional<LimitReason> resource_limit;
};

struct BranchOptions {
    bool copy_seen = false;
    bool structural = false;
    std::optional<bool> indirect_proof = std::nullopt;
    std::optional<std::int64_t> line_limit = std::nullopt;
};

class SearchFrame {
public:
    SearchFrame(SearchStage& stage, Proof proof, std::vector<Proof>* root_candidates = nullptr);
    bool prove();
    Proof take_proof();

private:
    Proof fork(FormulaId target, std::span<const ProofObject> appended = {}) const;
    SearchFrame branch(Proof proof, BranchOptions options = {}) const;
    void add_branch(std::vector<Proof>& branches, Proof branch) const;
    void record_root_candidate(const Proof& candidate) const;
    void check_timeout() const;
    bool within_line_limit() const;
    bool enter_state();
    bool is_invalid(FormulaId goal);
    void note_limit(LimitReason reason);
    SearchStep attempt();
    SearchStep introduce();
    bool try_strategies();
    bool try_existential_elimination();

    bool eliminate(bool reduce_equalities = false);
    bool reiterate_goal();
    bool contradict();
    bool eliminate_conjunction();
    bool eliminate_implication();
    bool eliminate_biconditional();
    bool disjunctive_syllogism();
    bool modus_tollens();
    bool eliminate_double_negation();
    bool de_morgan();
    bool convert_quantifier();
    bool eliminate_universal();
    bool eliminate_equality(bool reduce = false);
    bool eliminate_modal();
    bool eliminate_quantified_modal();
    bool convert_modal();
    bool eliminate_possibility();
    bool eliminate_reflexive_box();
    bool apply_barcan();
    bool apply_converse_barcan();
    bool box_disequality();
    bool box_identity();

    SearchStep introduce_negation(FormulaId inner);
    SearchStep introduce_conjunction(Binary formula);
    bool introduce_disjunction(Binary formula);
    SearchStep introduce_implication(Binary formula);
    SearchStep introduce_biconditional(Binary formula);
    SearchStep introduce_universal(FormulaId universal);
    bool introduce_existential(FormulaId existential);
    bool prove_existential_instance(FormulaId instance);
    bool introduce_equality(Equality formula);
    SearchStep introduce_necessity(FormulaId inner);
    SearchStep prepare_r5(FormulaId inner);
    SearchStep prepare_barcan(FormulaId inner);
    SearchStep introduce_possibility(FormulaId inner);
    bool indirect_proof(std::optional<ProofScore> best_score);

    bool force_negation();
    bool force_implication();
    bool force_biconditional();
    bool force_equality();
    bool eliminate_existential();
    bool eliminate_disjunction();

    // Scope builders keep the enclosing prefix for search and trim it when a block closes.
    Proof assume(FormulaId assumption,
                 FormulaId conclusion,
                 std::span<const ProofObject> preceding = {}) const;
    SubproofRef close_subproof(SearchFrame& child, std::size_t prefix) const;
    void append_derivation(SubproofRef new_scope, std::string rule);
    bool extends_after_reiteration(SearchFrame& child) const;
    void append_line(FormulaId formula, std::string rule, std::initializer_list<ProofId> citations);
    FormulaId goal() const;
    FormulaId negate(FormulaId formula);
    FormulaId box(FormulaId formula);
    FormulaId expand_possibility(FormulaId inner);
    std::optional<FormulaId> unary_operand(FormulaId formula, UnaryKind kind) const;
    const FormulaNode& formula(const ProofLine& line) const;

    SearchStage& stage_;
    Proof proof_;
    std::shared_ptr<SeenStates> seen_;
    std::vector<Proof>* root_candidates_;
    bool indirect_proof_;
    std::size_t depth_ = 0;
    std::optional<std::int64_t> line_limit_;
};

// Use explicit UTF-8 byte sequences for MSVC builds with a legacy execution code page.
namespace rules {
constexpr auto not_i = "\xc2\xac"
                       "I";
constexpr auto not_e = "\xc2\xac"
                       "E";
constexpr auto and_i = "\xe2\x88\xa7"
                       "I";
constexpr auto and_e = "\xe2\x88\xa7"
                       "E";
constexpr auto or_i = "\xe2\x88\xa8"
                      "I";
constexpr auto or_e = "\xe2\x88\xa8"
                      "E";
constexpr auto imp_i = "\xe2\x86\x92"
                       "I";
constexpr auto imp_e = "\xe2\x86\x92"
                       "E";
constexpr auto iff_i = "\xe2\x86\x94"
                       "I";
constexpr auto iff_e = "\xe2\x86\x94"
                       "E";
constexpr auto forall_i = "\xe2\x88\x80"
                          "I";
constexpr auto forall_e = "\xe2\x88\x80"
                          "E";
constexpr auto exists_i = "\xe2\x88\x83"
                          "I";
constexpr auto exists_e = "\xe2\x88\x83"
                          "E";
constexpr auto box_i = "\xe2\x98\x90"
                       "I";
constexpr auto box_e = "\xe2\x98\x90"
                       "E";
constexpr auto def_dia = "Def\xe2\x97\x87";
} // namespace rules
} // namespace nd_prover::port
