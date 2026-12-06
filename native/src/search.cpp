#include "prover/search.hpp"

#include "search_frame.hpp"

#include <algorithm>
#include <utility>

namespace nd_prover::port {
namespace {

template <class Set>
auto sorted_ids(const Set& set) {
    using Id = typename Set::value_type;
    std::vector<Id> sorted(set.begin(), set.end());
    std::ranges::sort(sorted, {}, &Id::value);
    return sorted;
}

void hash_combine(std::size_t& hash, std::size_t value) {
    hash ^= value + 0x9e3779b9u + (hash << 6) + (hash >> 2);
}

std::uint64_t endpoint_key(LineFormula formula) {
    if (const auto* id = std::get_if<FormulaId>(&formula)) {
        return id->value;
    }
    // The strict-scope marker is outside the 32-bit formula ID space.
    return std::uint64_t{1} << 32;
}

} // namespace

SearchKey::SearchKey(FormulaId goal, const FormulaSet& formulas)
    : goal(goal), formulas(sorted_ids(formulas)) {
}

std::size_t SearchKeyHash::operator()(const SearchKey& key) const noexcept {
    std::size_t hash = key.goal.value;
    for (const auto id : key.formulas) {
        hash_combine(hash, id.value);
    }
    return hash;
}

ScopeState::ScopeState(const Proof& proof, bool indirect_proof)
    : assumptions(sorted_ids(proof.effective_assumptions())),
      constants(sorted_ids(proof.used_constants())), indirect_proof(indirect_proof) {
    for (const auto& scope : proof.subproofs()) {
        const auto sequence = scope->sequence();
        if (sequence.size() < 2) {
            continue;
        }
        const auto* first = std::get_if<LineRef>(&sequence.front());
        const auto* last = std::get_if<LineRef>(&sequence.back());
        if (first && last) {
            subproofs.emplace_back(endpoint_key((*first)->formula), endpoint_key((*last)->formula));
        }
    }
    std::ranges::sort(subproofs);
    const auto duplicate = std::ranges::unique(subproofs);
    subproofs.erase(duplicate.begin(), duplicate.end());
}

std::size_t RepeatStateHash::operator()(const RepeatState& state) const noexcept {
    auto hash = SearchKeyHash{}(state.key);
    if (const auto& scope = state.scope) {
        hash_combine(hash, scope->assumptions.size());
        for (const auto id : scope->assumptions) {
            hash_combine(hash, id.value);
        }
        hash_combine(hash, scope->constants.size());
        for (const auto id : scope->constants) {
            hash_combine(hash, id.value);
        }
        for (const auto& [assumption, conclusion] : scope->subproofs) {
            hash_combine(hash, static_cast<std::size_t>(assumption));
            hash_combine(hash, static_cast<std::size_t>(conclusion));
        }
        hash_combine(hash, scope->indirect_proof);
    }
    return hash;
}

SearchFrame::SearchFrame(SearchStage& stage, Proof proof, std::vector<Proof>* root_candidates)
    : stage_(stage), proof_(std::move(proof)), seen_(std::make_shared<SeenStates>()),
      root_candidates_(root_candidates), indirect_proof_(!stage.options.intuitionistic),
      line_limit_(stage.limits.line_limit) {
}

Proof SearchFrame::fork(FormulaId target, std::span<const ProofObject> appended) const {
    if (stage_.work) {
        ++stage_.work->scope_forks;
    }
    return proof_.fork(target, appended);
}

SearchFrame SearchFrame::branch(Proof proof, BranchOptions options) const {
    auto child = *this;
    child.proof_ = std::move(proof);
    child.root_candidates_ = nullptr;
    if (options.copy_seen) {
        if (stage_.work) {
            ++stage_.work->seen_table_copies;
            stage_.work->seen_entries_copied += seen_->size();
        }
        child.seen_ = std::make_shared<SeenStates>(*seen_);
    }
    child.depth_ += !options.structural;
    child.indirect_proof_ = options.indirect_proof.value_or(indirect_proof_);
    if (options.line_limit && (!line_limit_ || *options.line_limit < *line_limit_)) {
        child.line_limit_ = options.line_limit;
    }
    return child;
}

void SearchFrame::add_branch(std::vector<Proof>& branches, Proof branch) const {
    branches.push_back(std::move(branch));
    record_root_candidate(branches.back());
}

void SearchFrame::record_root_candidate(const Proof& candidate) const {
    if (!root_candidates_ || candidate.sequence().empty()) {
        return;
    }
    const auto* end = std::get_if<LineRef>(&candidate.sequence().back());
    if (end && (*end)->formula == LineFormula{goal()}) {
        if (stage_.work) {
            ++stage_.work->scope_forks;
        }
        root_candidates_->push_back(candidate.copy());
    }
}

bool SearchFrame::prove() {
    return attempt().run();
}

Proof SearchFrame::take_proof() {
    return std::move(proof_);
}

void SearchFrame::check_timeout() const {
    if (stage_.limits.deadline && stage_.now() > *stage_.limits.deadline) {
        throw DeadlineReached{};
    }
}

bool SearchFrame::within_line_limit() const {
    if (!line_limit_) {
        return true;
    }
    if (*line_limit_ < 0) {
        return false;
    }
    const auto limit = static_cast<std::uint64_t>(*line_limit_);
    return proof_.score().line_count <= limit || proof_.non_reiteration_count() <= limit;
}

bool SearchFrame::enter_state() {
    const auto score = proof_.score();
    RepeatState state{SearchKey{goal(), proof_.formulas()}, std::nullopt};
    if (stage_.options.first_order || stage_.options.frame != ModalFrame::none) {
        state.scope.emplace(proof_, indirect_proof_);
    }
    const auto [entry, inserted] = seen_->try_emplace(std::move(state), score);
    if (inserted || score < entry->second) {
        if (stage_.work) {
            ++stage_.work->state_admissions;
        }
        entry->second = score;
        return true;
    }
    if (stage_.work) {
        ++stage_.work->state_prunes;
    }
    return false;
}

bool SearchFrame::is_invalid(FormulaId target) {
    constexpr std::size_t validity_cache_size = 4096;
    const auto& assumptions = proof_.effective_assumptions();
    // Logic, domain, and equality are fixed by the stage's callback.
    SearchKey query{target, assumptions};
    if (stage_.work) {
        ++stage_.work->validity_requests;
    }
    if (stage_.valid_queries.contains(query)) {
        return false;
    }
    if (stage_.work) {
        ++stage_.work->validity_calls;
    }
    const auto result = stage_.validity(assumptions, target);
    if (result == ValidityStatus::valid) {
        if (stage_.valid_queries.size() >= validity_cache_size) {
            stage_.valid_queries.clear();
        }
        stage_.valid_queries.insert(std::move(query));
    }
    return result == ValidityStatus::invalid;
}

void SearchFrame::note_limit(LimitReason reason) {
    if (!stage_.resource_limit) {
        stage_.resource_limit = reason;
    }
}

SearchStep SearchFrame::attempt() {
    check_timeout();
    if (depth_ >= stage_.limits.speculative_depth) {
        note_limit(LimitReason::depth_limit);
        co_return false;
    }
    try {
        while (true) {
            if (eliminate()) {
                co_return within_line_limit();
            }
            if (!within_line_limit() || !enter_state()) {
                co_return false;
            }
            if (stage_.options.first_order && goal() == stage_.bottom &&
                try_existential_elimination()) {
                co_return within_line_limit();
            }
            if (co_yield introduce()) {
                co_return within_line_limit();
            }
            if (!stage_.options.first_order || !eliminate_equality(true)) {
                break;
            }
            if (eliminate(true)) {
                co_return within_line_limit();
            }
        }
        co_return try_strategies() && within_line_limit();
    } catch (const BranchLimitReached& limit) {
        note_limit(limit.reason);
        co_return false;
    }
}

bool SearchFrame::try_strategies() {
    using Strategy = bool (SearchFrame::*)();
    constexpr Strategy forcing[] = {
        &SearchFrame::force_negation,
        &SearchFrame::force_implication,
        &SearchFrame::force_biconditional,
    };
    std::vector<Proof> branches;
    for (const auto force : forcing) {
        auto child = branch(fork(goal()));
        if ((child.*force)() && child.prove()) {
            add_branch(branches, child.take_proof());
            if (!stage_.options.exhaustive) {
                return proof_.commit_best_branch(branches);
            }
        }
    }
    if (stage_.options.first_order) {
        auto equality = branch(fork(goal()));
        if (equality.force_equality()) {
            add_branch(branches, equality.take_proof());
            if (!stage_.options.exhaustive) {
                return proof_.commit_best_branch(branches);
            }
        }
        const auto* quantified = std::get_if<Quantified>(&stage_.syntax.formula(goal()));
        const bool witness_first = goal() == stage_.bottom ||
                                   (quantified && quantified->kind == QuantifierKind::existential);
        if (!witness_first) {
            auto existential = branch(fork(goal()));
            if (existential.eliminate_existential()) {
                add_branch(branches, existential.take_proof());
                if (!stage_.options.exhaustive) {
                    return proof_.commit_best_branch(branches);
                }
            }
        }
    }
    auto cases = branch(fork(goal()));
    if (cases.eliminate_disjunction()) {
        add_branch(branches, cases.take_proof());
    }
    if (indirect_proof_ && (stage_.options.exhaustive || branches.empty())) {
        auto child = branch(fork(goal()));
        std::optional<ProofScore> best_score;
        if (!branches.empty()) {
            best_score = std::ranges::min_element(branches, {}, &Proof::score)->score();
        }
        if (child.indirect_proof(best_score)) {
            add_branch(branches, child.take_proof());
        }
    }
    return proof_.commit_best_branch(branches);
}

bool SearchFrame::try_existential_elimination() {
    if (!stage_.options.first_order || proof_.lines_of_type(LineKind::existential).empty()) {
        return false;
    }
    auto child = branch(fork(goal()), {.copy_seen = true});
    if (!child.eliminate_existential()) {
        return false;
    }
    proof_.commit_branch(child.proof_);
    return true;
}

bool SearchFrame::eliminate(bool reduce_equalities) {
    while (true) {
        check_timeout();
        if (reiterate_goal()) {
            return true;
        }
        const auto bottom_lines = proof_.lines_of_type(LineKind::bottom);
        if (!bottom_lines.empty()) {
            append_line(goal(), "X", {bottom_lines.front()->id});
            return true;
        }
        if (contradict() || eliminate_conjunction() || eliminate_implication() ||
            eliminate_biconditional()) {
            continue;
        }
        if (stage_.options.derived_rules &&
            (disjunctive_syllogism() || modus_tollens() ||
             (!stage_.options.intuitionistic && eliminate_double_negation()) || de_morgan())) {
            continue;
        }
        if (stage_.options.first_order &&
            ((stage_.options.derived_rules && convert_quantifier()) || eliminate_universal() ||
             eliminate_equality() || (reduce_equalities && eliminate_equality(true)))) {
            continue;
        }
        if (stage_.options.frame != ModalFrame::none &&
            (eliminate_modal() || (stage_.options.first_order && eliminate_quantified_modal()))) {
            continue;
        }
        return false;
    }
}

Proof SearchFrame::assume(FormulaId assumption,
                          FormulaId conclusion,
                          std::span<const ProofObject> preceding) const {
    const auto line = stage_.context.make_line(assumption, "AS");
    auto proof = fork(conclusion, preceding);
    proof.append(line);
    return proof;
}

SubproofRef SearchFrame::close_subproof(SearchFrame& child, std::size_t prefix) const {
    auto& proof = child.proof_;
    proof.replace_sequence(proof.sequence().subspan(prefix));
    return proof.snapshot();
}

void SearchFrame::append_derivation(SubproofRef new_scope, std::string rule) {
    const auto citation = new_scope->id();
    proof_.append(std::move(new_scope));
    append_line(goal(), std::move(rule), {citation});
}

bool SearchFrame::extends_after_reiteration(SearchFrame& child) const {
    child.proof_.pop_reiteration(stage_.protected_ids);
    return !std::ranges::equal(child.proof_.sequence(), proof_.sequence());
}

void SearchFrame::append_line(FormulaId formula,
                              std::string rule,
                              std::initializer_list<ProofId> citations) {
    proof_.append(stage_.context.make_line(formula, std::move(rule), citations));
}

FormulaId SearchFrame::goal() const {
    return proof_.goal().value();
}

FormulaId SearchFrame::negate(FormulaId formula) {
    return stage_.syntax.unary(UnaryKind::negation, formula);
}

const FormulaNode& SearchFrame::formula(const ProofLine& line) const {
    return stage_.syntax.formula(std::get<FormulaId>(line.formula));
}

SearchOutcome search_proof(SyntaxStore& syntax,
                           ProofContext& context,
                           Proof& proof,
                           SearchOptions options,
                           const SearchLimits& limits,
                           const ProofIdSet& protected_ids,
                           const ValidityCheck& validity,
                           const std::function<SearchClock::time_point()>& now,
                           SearchWork* work,
                           std::vector<Proof>* root_candidates) {
    SearchStage stage{syntax,
                      context,
                      options,
                      limits,
                      protected_ids,
                      validity,
                      now,
                      syntax.bottom(),
                      FirstOrderTerms(syntax, context, options.fresh_alphabet),
                      work,
                      {},
                      std::nullopt};
    SearchFrame root(stage, proof, root_candidates);
    try {
        const bool proved = root.prove();
        proof = root.take_proof();
        if (proved) {
            return {StageStatus::success, std::nullopt};
        }
    } catch (const DeadlineReached&) {
        return {StageStatus::timeout, LimitReason::deadline};
    }
    return {StageStatus::failure, stage.resource_limit};
}

} // namespace nd_prover::port
