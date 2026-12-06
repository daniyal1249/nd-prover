#include "python_proof.hpp"

#include "python_certificate.hpp"
#include "python_proof_context.hpp"

#include <nanobind/stl/string.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <limits>
#include <stdexcept>
#include <unordered_map>
#include <utility>
#include <vector>

namespace nb = nanobind;

namespace nd_prover::port {
namespace {

std::vector<nb::object> python_objects(nb::iterable iterable) {
    std::vector<nb::object> objects;
    for (auto object : iterable) {
        objects.push_back(nb::borrow<nb::object>(object));
    }
    return objects;
}

std::vector<ProofId> proof_ids(nb::iterable iterable) {
    std::vector<ProofId> ids;
    for (auto id : iterable) {
        ids.push_back({nb::cast<std::uint64_t>(id)});
    }
    return ids;
}

ProofIdSet proof_id_set(nb::iterable iterable) {
    ProofIdSet ids;
    for (auto id : iterable) {
        ids.insert({nb::cast<std::uint64_t>(id)});
    }
    return ids;
}

const void* native_key(const ProofObject& object) {
    return std::visit([](const auto& value) -> const void* { return value.get(); }, object);
}

} // namespace

PythonProofContext::PythonProofContext() : native_(syntax_.core()) {
    const auto prover = nb::module_::import_("nd_prover.prover");
    line_type_ = prover.attr("_Line");
    proof_type_ = prover.attr("_Proof");
    proof_object_type_ = prover.attr("_ProofObject");
    read_python_counter();
}

void PythonProofContext::read_python_counter() {
    native_.reserve_id({nb::cast<std::uint64_t>(proof_object_type_.attr("count"))});
}

void PythonProofContext::update_python_counter() {
    const auto current = nb::cast<std::uint64_t>(proof_object_type_.attr("count"));
    if (current < native_.last_id().value) {
        proof_object_type_.attr("count") = nb::int_(native_.last_id().value);
    }
}

LineFormula PythonProofContext::line_formula(nb::handle node) {
    const auto syntax = syntax_.from_python(node);
    if (const auto* formula = std::get_if<FormulaId>(&syntax)) {
        return *formula;
    }
    if (std::holds_alternative<BoxMarker>(syntax)) {
        return BoxMarker{};
    }
    throw nb::type_error("A proof line needs a formula or a box marker");
}

std::optional<FormulaId> PythonProofContext::goal(nb::handle node) {
    if (node.is_none()) {
        return std::nullopt;
    }
    return syntax_.from_formula(node);
}

TermSet PythonProofContext::import_terms(nb::iterable terms) {
    const auto ids = syntax_.from_terms(terms);
    return TermSet(ids.begin(), ids.end());
}

std::vector<ProofObject> PythonProofContext::import_objects(nb::iterable roots) {
    return import_roots(python_objects(roots));
}

Proof PythonProofContext::import_proof(nb::handle root) {
    const std::array roots{nb::borrow<nb::object>(root)};
    const auto converted = import_roots(roots);
    const auto* proof = std::get_if<SubproofRef>(&converted.front());
    if (!proof) {
        throw nb::type_error("A native proof must be constructed from an internal Python proof");
    }
    return **proof;
}

std::vector<ProofObject> PythonProofContext::import_roots(std::span<const nb::object> roots) {
    struct Frame {
        nb::object node;
        bool children_imported = false;
    };
    std::vector<Frame> pending;
    for (auto root = roots.rbegin(); root != roots.rend(); ++root) {
        pending.push_back({*root});
    }
    std::unordered_map<PyObject*, ProofObject> converted;
    while (!pending.empty()) {
        auto [node, children_imported] = std::move(pending.back());
        pending.pop_back();
        if (converted.contains(node.ptr())) {
            continue;
        }
        if (nb::isinstance(node, line_type_)) {
            const ProofId id{nb::cast<std::uint64_t>(node.attr("id"))};
            auto citations = proof_ids(nb::borrow<nb::iterable>(node.attr("citations")));
            auto rule = nb::cast<std::string>(node.attr("rule"));
            auto line = native_.make_line(
                line_formula(node.attr("formula")), std::move(rule), std::move(citations), id);
            converted.emplace(node.ptr(), std::move(line));
            continue;
        }
        if (!nb::isinstance(node, proof_type_)) {
            throw nb::type_error("Expected an internal ND-Prover proof or line");
        }
        const auto sequence = nb::borrow<nb::iterable>(node.attr("seq"));
        if (!children_imported) {
            pending.push_back({node, true});
            const auto children = python_objects(sequence);
            for (auto child = children.rbegin(); child != children.rend(); ++child) {
                pending.push_back({*child});
            }
            continue;
        }
        std::vector<ProofObject> children;
        for (auto child : sequence) {
            children.push_back(converted.at(child.ptr()));
        }
        const ProofId id{nb::cast<std::uint64_t>(node.attr("id"))};
        Proof proof(native_, goal(node.attr("goal")), children, id);
        proof.inherit_constants(
            import_terms(nb::borrow<nb::iterable>(node.attr("_inherited_constants"))));
        converted.emplace(node.ptr(), proof.snapshot());
    }

    std::vector<ProofObject> result;
    result.reserve(roots.size());
    for (const auto& root : roots) {
        result.push_back(converted.at(root.ptr()));
    }
    return result;
}

nb::object PythonProofContext::export_goal(std::optional<FormulaId> goal) {
    return goal ? syntax_.to_formula(*goal) : nb::none();
}

nb::list PythonProofContext::export_formulas(const FormulaSet& formulas) {
    nb::list result;
    for (const auto formula : formulas) {
        result.append(syntax_.to_formula(formula));
    }
    return result;
}

nb::list PythonProofContext::export_terms(const TermSet& terms) {
    nb::list result;
    for (const auto term : terms) {
        result.append(syntax_.to_term(term));
    }
    return result;
}

nb::object PythonProofContext::export_line(const ProofLine& line) {
    return export_line(line, {});
}

std::uint64_t PythonProofContext::PublishedIds::publish(ProofId id) const {
    return id.value + (id.value > last_imported.value ? offset : 0);
}

nb::object PythonProofContext::export_line(const ProofLine& line, PublishedIds ids) {
    const auto formula =
        std::visit([&](auto value) { return syntax_.to_python(value); }, line.formula);
    nb::list citations;
    for (const auto citation : line.citations) {
        citations.append(nb::int_(ids.publish(citation)));
    }
    auto result = line_type_(formula, line.rule, nb::tuple(citations));
    result.attr("id") = nb::int_(ids.publish(line.id));
    return result;
}

PythonProofContext::PublishedIds PythonProofContext::reserve_python_ids(ProofId last_imported) {
    // One reservation keeps shared lines at the same IDs across alternative certificates.
    const auto current = nb::cast<std::uint64_t>(proof_object_type_.attr("count"));
    const auto offset = std::max(current, last_imported.value) - last_imported.value;
    const PublishedIds ids{last_imported, offset};
    if (offset > std::numeric_limits<std::uint64_t>::max() - native_.last_id().value) {
        throw std::overflow_error("Proof object IDs are exhausted");
    }
    const auto last = std::max(current, ids.publish(native_.last_id()));
    proof_object_type_.attr("count") = nb::int_(last);
    return ids;
}

nb::object PythonProofContext::export_proof(const Proof& proof) {
    update_python_counter();
    return export_proof(proof, {});
}

nb::object PythonProofContext::export_proof(const Proof& proof, PublishedIds ids) {
    return export_tree(proof.snapshot(), ids);
}

nb::object PythonProofContext::export_tree(ProofObject root, PublishedIds ids) {
    struct Frame {
        ProofObject object;
        bool children_exported = false;
    };
    std::vector<Frame> pending{{root}};
    std::unordered_map<const void*, nb::object> converted;
    while (!pending.empty()) {
        auto [object, children_exported] = std::move(pending.back());
        pending.pop_back();
        const auto key = native_key(object);
        if (converted.contains(key)) {
            continue;
        }
        if (const auto* line = std::get_if<LineRef>(&object)) {
            converted.emplace(key, export_line(**line, ids));
            continue;
        }

        const auto& proof = std::get<SubproofRef>(object);
        const auto sequence = proof->sequence();
        if (!children_exported) {
            pending.push_back({object, true});
            for (auto child = sequence.rbegin(); child != sequence.rend(); ++child) {
                pending.push_back({*child});
            }
            continue;
        }
        nb::list children;
        for (const auto& child : sequence) {
            children.append(converted.at(native_key(child)));
        }
        auto result = proof_type_(children, export_goal(proof->goal()));
        result.attr("id") = nb::int_(ids.publish(proof->id()));
        if (!proof->inherited_constants().empty()) {
            result.attr("inherit_constants")(export_terms(proof->inherited_constants()));
        }
        converted.emplace(key, std::move(result));
    }
    return converted.at(native_key(root));
}

PythonProof::PythonProof(nb::handle proof)
    : context_(std::make_shared<PythonProofContext>()), proof_(context_->import_proof(proof)) {
}

PythonProof::PythonProof(std::shared_ptr<PythonProofContext> context, Proof proof)
    : context_(std::move(context)), proof_(std::move(proof)) {
}

nb::object PythonProof::to_python() const {
    return context_->export_proof(proof_);
}

std::uint64_t PythonProof::id() const {
    return proof_.id().value;
}

nb::tuple PythonProof::score() const {
    const auto score = proof_.score();
    return nb::make_tuple(score.line_count, score.indirect_proof_count);
}

std::size_t PythonProof::non_reiteration_count() const {
    return proof_.non_reiteration_count();
}

nb::list PythonProof::formulas() const {
    return context_->export_formulas(proof_.formulas());
}

nb::list PythonProof::effective_assumptions() const {
    return context_->export_formulas(proof_.effective_assumptions());
}

nb::list PythonProof::used_constants() const {
    return context_->export_terms(proof_.used_constants());
}

nb::list PythonProof::subproof_ids() const {
    nb::list result;
    for (const auto& subproof : proof_.subproofs()) {
        result.append(nb::int_(subproof->id().value));
    }
    return result;
}

std::optional<std::uint64_t> PythonProof::first_line(nb::handle formula) const {
    if (const auto* line = proof_.first_line(context_->line_formula(formula))) {
        return line->id.value;
    }
    return std::nullopt;
}

nb::object PythonProof::first_negation(nb::handle inner) const {
    const auto value = context_->line_formula(inner);
    const auto* formula = std::get_if<FormulaId>(&value);
    if (formula) {
        if (const auto entry = proof_.first_negation(*formula)) {
            return nb::make_tuple(entry->position, entry->line->id.value);
        }
    }
    return nb::none();
}

nb::list PythonProof::lines_of_type(LineKind kind) const {
    nb::list result;
    for (const auto* line : proof_.lines_of_type(kind)) {
        result.append(nb::int_(line->id.value));
    }
    return result;
}

nb::list PythonProof::ready_implications() const {
    nb::list result;
    for (const auto entry : proof_.ready_implications()) {
        result.append(nb::make_tuple(entry.position, entry.line->id.value));
    }
    return result;
}

std::optional<std::uint64_t> PythonProof::find_subproof(nb::handle assumption,
                                                        nb::handle conclusion) const {
    if (const auto found = nd_prover::port::find_subproof(proof_.sequence(),
                                                          context_->line_formula(assumption),
                                                          context_->line_formula(conclusion))) {
        return found->id().value;
    }
    return std::nullopt;
}

nb::dict PythonProof::id_to_obj() const {
    context_->update_python_counter();
    nb::dict result;
    for (const auto& [id, line] : proof_.id_to_obj()) {
        result[nb::int_(id.value)] = context_->export_line(*line);
    }
    return result;
}

nb::dict PythonProof::id_to_citers() const {
    nb::dict result;
    for (const auto& [id, citers] : proof_.id_to_citers()) {
        nb::set ids;
        for (const auto citer : citers) {
            ids.add(nb::int_(citer.value));
        }
        result[nb::int_(id.value)] = ids;
    }
    return result;
}

PythonProof PythonProof::fork(nb::handle goal, nb::iterable appended) const {
    const auto objects = context_->import_objects(appended);
    context_->read_python_counter();
    auto branch = proof_.fork(context_->goal(goal), objects);
    context_->update_python_counter();
    return PythonProof(context_, std::move(branch));
}

PythonProof PythonProof::copy() const {
    context_->read_python_counter();
    auto copy = proof_.copy();
    context_->update_python_counter();
    return PythonProof(context_, std::move(copy));
}

PythonProof PythonProof::deep_copy() const {
    return PythonProof(context_, proof_.deep_copy());
}

void PythonProof::inherit_constants(nb::iterable constants) {
    proof_.inherit_constants(context_->import_terms(constants));
}

void PythonProof::replace_sequence(nb::iterable objects) {
    proof_.replace_sequence(context_->import_objects(objects));
}

void PythonProof::append(nb::iterable objects) {
    proof_.append(context_->import_objects(objects));
}

std::uint64_t PythonProof::append_line(nb::handle formula,
                                       std::string rule,
                                       nb::iterable citations) {
    context_->read_python_counter();
    const auto line = context_->native().make_line(
        context_->line_formula(formula), std::move(rule), proof_ids(citations));
    proof_.append(line);
    context_->update_python_counter();
    return line->id.value;
}

std::uint64_t PythonProof::pop_reiteration(nb::iterable protected_ids) {
    return proof_.pop_reiteration(proof_id_set(protected_ids)).value;
}

bool PythonProof::commit_best_branch(nb::iterable branches) {
    std::vector<Proof> native;
    for (auto branch : branches) {
        const auto& proof = nb::cast<const PythonProof&>(branch);
        if (proof.context_ != context_) {
            throw std::invalid_argument("A branch must belong to this proof context");
        }
        native.push_back(proof.proof_);
    }
    return proof_.commit_best_branch(native);
}

void PythonProof::remove_uncited(nb::iterable protected_ids) {
    Processor::remove_uncited(proof_, proof_id_set(protected_ids));
}

void PythonProof::replace_reiterations(nb::iterable protected_ids) {
    Processor::replace_reiterations(proof_, proof_id_set(protected_ids));
}

void PythonProof::clean(nb::iterable protected_ids) {
    Processor::clean(proof_, proof_id_set(protected_ids));
}

void PythonProof::translate(nb::handle target,
                            nb::handle logic,
                            nb::dict citations,
                            std::size_t start) const {
    const auto checker = active_checker_target(target);
    const auto sequence = proof_.sequence();
    try {
        const auto certificate =
            Processor::translate(sequence.subspan(std::min(start, sequence.size())),
                                 checker.first,
                                 import_citations(citations));
        apply_certificate(checker, certificate, context_->syntax(), logic, &citations);
    } catch (const MissingCitation& error) {
        raise_missing_citation(error);
    }
}

void PythonProof::process(nb::handle target, nb::handle logic, std::size_t premise_count) {
    const auto checker = active_checker_target(target);
    try {
        const auto certificate = Processor::process(proof_, checker.first, premise_count);
        apply_certificate(checker, certificate, context_->syntax(), logic);
    } catch (const MissingCitation& error) {
        raise_missing_citation(error);
    }
}

} // namespace nd_prover::port
