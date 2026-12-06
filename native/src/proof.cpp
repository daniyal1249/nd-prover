#include "prover/proof.hpp"

#include "proof_state.hpp"

#include <algorithm>
#include <functional>
#include <limits>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace nd_prover::port {
namespace {

constexpr std::string_view box_elimination = "\xe2\x98\x90"
                                             "E";

const TermSet& empty_term_set() {
    static const TermSet empty;
    return empty;
}

} // namespace

std::size_t ProofIdHash::operator()(ProofId id) const noexcept {
    return std::hash<std::uint64_t>{}(id.value);
}

bool ProofLine::is_assumption() const {
    return rule == "PR" || rule == "AS";
}

bool ProofLine::is_effective_assumption() const {
    return is_assumption() || rule == box_elimination || rule == "R4" || rule == "R5";
}

ProofId object_id(const ProofObject& object) {
    if (const auto* line = std::get_if<LineRef>(&object)) {
        return (*line)->id;
    }
    return std::get<SubproofRef>(object)->id();
}

ProofContext::ProofContext(const SyntaxStore& syntax, [[maybe_unused]] ProofWork* work)
    : syntax_(syntax)
#ifdef ND_PROVER_PORT_PROOF_COUNTERS
      ,
      work_(work)
#endif
{
}

const SyntaxStore& ProofContext::syntax() const {
    return syntax_;
}

const TermSet& ProofContext::constants(FormulaId formula) {
    return constants_.get(formula, [&] {
        const auto terms = syntax_.collect_terms(formula, TermSelection::constants);
        return TermSet(terms.begin(), terms.end());
    });
}

ProofId ProofContext::last_id() const {
    return last_id_;
}

void ProofContext::reserve_id(ProofId id) {
    last_id_.value = std::max(last_id_.value, id.value);
}

ProofId ProofContext::next_id() {
    if (last_id_.value == std::numeric_limits<std::uint64_t>::max()) {
        throw std::overflow_error("Proof object IDs are exhausted");
    }
    return ProofId{++last_id_.value};
}

LineRef ProofContext::make_line(LineFormula formula,
                                std::string rule,
                                std::vector<ProofId> citations,
                                std::optional<ProofId> imported_id) {
    // A citation to the enclosing scope also reserves its ID in an imported partial proof.
    for (const auto citation : citations) {
        reserve_id(citation);
    }
    const auto id = imported_id ? *imported_id : next_id();
    reserve_id(id);
    return std::make_shared<const ProofLine>(
        ProofLine{id, formula, std::move(rule), std::move(citations)});
}

LineRef ProofContext::copy_line(const ProofLine& line) {
    return make_line(line.formula, line.rule, line.citations);
}

Proof::Proof(ProofContext& context,
             std::optional<FormulaId> goal,
             std::span<const ProofObject> sequence,
             std::optional<ProofId> imported_id)
    : context_(&context), id_(imported_id ? *imported_id : context.next_id()), goal_(goal) {
    context.reserve_id(id_);
    replace_sequence(sequence);
}

ProofId Proof::id() const {
    return id_;
}

std::optional<FormulaId> Proof::goal() const {
    return goal_;
}

ProofScore Proof::score() const {
    return state_->score;
}

std::size_t Proof::non_reiteration_count() const {
    return state_->non_reiterations;
}

const FormulaSet& Proof::formulas() const {
    return state_->formulas;
}

const FormulaSet& Proof::effective_assumptions() const {
    return state_->assumptions;
}

const TermSet& Proof::inherited_constants() const {
    return inherited_constants_ ? *inherited_constants_ : empty_term_set();
}

const TermSet& Proof::used_constants() const {
    return used_constants_ ? *used_constants_ : empty_term_set();
}

std::span<const ProofObject> Proof::sequence() const {
    return state_->sequence;
}

std::span<const SubproofRef> Proof::subproofs() const {
    return state_->subproofs;
}

Proof Proof::fork(std::optional<FormulaId> goal, std::span<const ProofObject> appended) const {
    Proof branch = *this;
    branch.id_ = context_->next_id();
    if (goal != goal_) {
        branch.goal_ = goal;
        branch.rebuild_used_constants();
    }
    branch.append(appended);
    return branch;
}

Proof Proof::copy() const {
    return fork(goal_);
}

SubproofRef Proof::snapshot() const {
    return std::make_shared<const Proof>(*this);
}

Proof::State& Proof::detach() {
    if (state_.use_count() != 1) {
#ifdef ND_PROVER_PORT_PROOF_COUNTERS
        if (auto* work = context_->work_) {
            ++work->scope_detaches;
            work->objects_in_detaches += state_->sequence.size();
        }
#endif
        state_ = std::make_shared<State>(*state_);
    }
    return *state_;
}

void Proof::inherit_constants(const TermSet& constants) {
    if (constants.empty()) {
        return;
    }
    auto inherited = std::make_shared<TermSet>(inherited_constants());
    inherited->insert(constants.begin(), constants.end());
    include_used_constants(constants);
    inherited_constants_ = std::move(inherited);
}

void Proof::include_used_constants(const TermSet& constants) {
    if (constants.empty() || &constants == used_constants_.get()) {
        return;
    }
    if (!used_constants_) {
        used_constants_ = std::make_shared<TermSet>(constants);
    } else {
        if (used_constants_.use_count() != 1) {
            used_constants_ = std::make_shared<TermSet>(*used_constants_);
        }
        used_constants_->insert(constants.begin(), constants.end());
    }
}

void Proof::rebuild_used_constants() {
    used_constants_.reset();
    include_used_constants(state_->assumption_constants);
    include_used_constants(inherited_constants());
    if (goal_) {
        include_used_constants(context_->constants(*goal_));
    }
}

const TermSet* Proof::add_metadata(State& state, const ProofObject& object) const {
    if (const auto* line_ref = std::get_if<LineRef>(&object)) {
        if (!*line_ref) {
            throw std::invalid_argument("A proof line cannot be null");
        }
        const auto& line = **line_ref;
        ++state.score.line_count;
        state.score.indirect_proof_count += line.rule == "IP";
        state.non_reiterations += line.rule != "R";
        if (const auto* formula = std::get_if<FormulaId>(&line.formula)) {
            state.formulas.insert(*formula);
            if (line.is_effective_assumption() && state.assumptions.insert(*formula).second) {
                const auto& constants = context_->constants(*formula);
                state.assumption_constants.insert(constants.begin(), constants.end());
                return &constants;
            }
        }
    } else {
        const auto& subproof = std::get<SubproofRef>(object);
        if (!subproof || subproof->context_ != context_) {
            throw std::invalid_argument("The subproof must belong to this proof context");
        }
        state.subproofs.push_back(subproof);
        state.score.line_count += subproof->score().line_count;
        state.score.indirect_proof_count += subproof->score().indirect_proof_count;
        state.non_reiterations += subproof->non_reiteration_count();
    }
    return nullptr;
}

void Proof::replace_sequence(std::span<const ProofObject> sequence) {
#ifdef ND_PROVER_PORT_PROOF_COUNTERS
    if (auto* work = context_->work_) {
        ++work->proof_rebuilds;
        work->objects_in_rebuilds += sequence.size();
    }
#endif
    auto replacement = std::make_shared<State>();
    replacement->sequence.assign(sequence.begin(), sequence.end());
    for (const auto& object : replacement->sequence) {
        add_metadata(*replacement, object);
    }
    state_ = std::move(replacement);
    rebuild_used_constants();
}

void Proof::append(ProofObject object) {
    append(std::span<const ProofObject>{&object, 1});
}

void Proof::append(std::span<const ProofObject> objects) {
    if (objects.empty()) {
        return;
    }
    // An append may borrow a slice of its own sequence. Keep the source alive across detach.
    std::shared_ptr<State> source;
    const auto sequence = this->sequence();
    const std::less<const ProofObject*> before;
    if (!sequence.empty() && !before(objects.data(), sequence.data()) &&
        before(objects.data(), sequence.data() + sequence.size())) {
        source = state_;
    }
    auto& state = detach();
    for (const auto& object : objects) {
        if (const auto* constants = add_metadata(state, object)) {
            include_used_constants(*constants);
        }
        if (const auto* line = std::get_if<LineRef>(&object)) {
#ifdef ND_PROVER_PORT_PROOF_COUNTERS
            if (auto* work = context_->work_) {
                ++work->rule_appends;
            }
#endif
            if (state.lookups) {
                index_line(state, state.sequence.size(), **line);
            }
            if (auto& indexed =
                    state.lines_by_type[static_cast<std::size_t>(kind((*line)->formula))]) {
                indexed->push_back(line->get());
            }
        }
        state.sequence.push_back(object);
    }
}

ProofId Proof::pop_reiteration(const ProofIdSet& protected_ids) {
    if (state_->sequence.empty()) {
        throw std::out_of_range("Cannot pop a reiteration from an empty scope");
    }
    const auto& last = state_->sequence.back();
    const auto* line_ref = std::get_if<LineRef>(&last);
    if (!line_ref || (*line_ref)->rule != "R" || protected_ids.contains((*line_ref)->id)) {
        return object_id(last);
    }
    const auto line = *line_ref;
    const bool first_occurrence = first_line(line->formula) == line.get();
    auto& state = detach();
    state.sequence.pop_back();
    if (first_occurrence) {
        replace_sequence(state.sequence);
    } else {
        --state.score.line_count;
        clear_indexes(state);
    }
    return line->citations.at(0);
}

void Proof::commit_branch(const Proof& branch) {
    if (branch.context_ != context_) {
        throw std::invalid_argument("A branch must belong to this proof context");
    }
    // The sequence, indexes, and scores are independent of the owning scope's goal.
    state_ = branch.state_;
    rebuild_used_constants();
}

bool Proof::commit_best_branch(std::span<const Proof> branches) {
    const auto best = std::ranges::min_element(branches, {}, &Proof::score);
    if (best == branches.end()) {
        return false;
    }
    commit_branch(*best);
    return true;
}

} // namespace nd_prover::port
