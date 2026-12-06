#include "python_search.hpp"

#include "python_certificate.hpp"
#include "python_proof_context.hpp"
#include "python_search_stage.hpp"
#include "python_syntax.hpp"

#include <nanobind/stl/string_view.h>

#include <algorithm>
#include <optional>
#include <vector>

namespace nb = nanobind;

namespace nd_prover::port {
namespace {

nb::object python_reason(SearchOutcome outcome) {
    if (outcome.reason) {
        const auto name = reason_name(*outcome.reason);
        return nb::str(name.data(), name.size());
    }
    return nb::none();
}

template <class Check>
nb::object recover_candidate(std::vector<Proof>& candidates, Check check) {
    std::ranges::stable_sort(candidates, {}, &Proof::score);
    const auto checker = nb::module_::import_("nd_prover.checker");
    const nb::object inference_error = checker.attr("InferenceError");
    const nb::object edit_error = checker.attr("ProofEditError");
    for (const auto& snapshot : candidates) {
        auto candidate = snapshot;
        try {
            auto accepted = check(candidate);
            if (!accepted.is_none()) {
                return accepted;
            }
        } catch (const MissingCitation&) {
            // An unresolved certificate citation is the native equivalent of KeyError.
        } catch (const nb::python_error& error) {
            if (!error.matches(inference_error) && !error.matches(edit_error) &&
                !error.matches(PyExc_KeyError) && !error.matches(PyExc_IndexError) &&
                !error.matches(PyExc_RecursionError)) {
                throw;
            }
        }
    }
    return nb::none();
}

nb::object checked_problem(Proof& proof,
                           PythonSyntax& syntax,
                           nb::iterable premises,
                           nb::handle conclusion,
                           const PythonSearchOptions& settings,
                           SearchTimings* timings) {
    ScopedTiming certificate_phase(timings, &SearchTimings::certificate);
    const auto make_problem = nb::module_::import_("nd_prover.checker").attr("Problem");
    auto problem = make_problem(settings.logic,
                                premises,
                                conclusion,
                                settings.domain,
                                settings.equality,
                                settings.derived_rules);
    const auto target = active_checker_target(problem.attr("proof"));
    const auto certificate = Processor::process(proof, target.first, nb::len(premises));
    apply_certificate(target, certificate, syntax, settings.logic);
    certificate_phase.finish();
    const ScopedTiming checker_phase(timings, &SearchTimings::checker);
    if (!python_truth(problem.attr("errors")()) &&
        python_truth(problem.attr("conclusion_reached")())) {
        return problem;
    }
    return nb::none();
}

nb::object prove_impl(nb::iterable premises,
                      nb::handle conclusion,
                      const PythonSearchOptions& settings,
                      SearchWork* work,
                      ProofWork* proof_work = nullptr,
                      SearchTimings* timings = nullptr) {
    ScopedTiming input(timings, &SearchTimings::input);
    const auto prover = nb::module_::import_("nd_prover.prover");
    const auto result = prover.attr("ProofSearchResult");
    PythonSyntax syntax;
    ProofContext context(syntax.core(), proof_work);
    std::optional<Proof> root;
    try {
        std::vector<ProofObject> lines;
        for (auto formula : premises) {
            lines.emplace_back(context.make_line(syntax.from_formula(formula), "PR"));
        }
        root.emplace(context, syntax.from_formula(conclusion), lines);
    } catch (const nb::python_error& error) {
        if (error.matches(PyExc_RecursionError)) {
            return result("failure", nb::none(), "depth_limit");
        }
        throw;
    }
    input.finish();
    std::vector<Proof> candidates;
    const bool recover = settings.exhaustive && !settings.timeout.is_none();
    const auto outcome = run_stage(
        syntax, context, *root, settings, {}, recover ? &candidates : nullptr, work, timings);
    const auto check = [&](Proof& proof) {
        return checked_problem(proof, syntax, premises, conclusion, settings, timings);
    };
    if (outcome.status == StageStatus::timeout && !candidates.empty()) {
        auto accepted = recover_candidate(candidates, check);
        if (!accepted.is_none()) {
            return result("success", accepted, python_reason(outcome));
        }
    }
    if (outcome.status != StageStatus::success) {
        return result(status_name(outcome.status), nb::none(), python_reason(outcome));
    }

    try {
        auto accepted = check(*root);
        if (!accepted.is_none()) {
            return result("success", accepted);
        }
    } catch (const MissingCitation& error) {
        raise_missing_citation(error);
    } catch (const nb::python_error& error) {
        if (error.matches(PyExc_RecursionError)) {
            return result("failure", nb::none(), "depth_limit");
        }
        throw;
    }
    return result("failure");
}

nb::object prove(nb::handle logic,
                 nb::iterable premises,
                 nb::handle conclusion,
                 nb::handle domain,
                 nb::handle equality,
                 nb::handle derived_rules,
                 nb::handle exhaustive,
                 nb::handle timeout) {
    const PythonSearchOptions settings{
        logic, domain, equality, derived_rules, python_truth(exhaustive), timeout};
    return prove_impl(premises, conclusion, settings, nullptr);
}

nb::tuple measure_proof(nb::handle logic,
                        nb::iterable premises,
                        nb::handle conclusion,
                        nb::handle derived_rules,
                        nb::handle exhaustive,
                        nb::handle timeout,
                        nb::handle domain,
                        nb::handle equality) {
    SearchWork work;
    ProofWork proof_work;
    SearchTimings timings;
    const PythonSearchOptions settings{
        logic, domain, equality, derived_rules, python_truth(exhaustive), timeout};
    auto result = prove_impl(premises, conclusion, settings, &work, &proof_work, &timings);
    nb::dict counts;
    counts["scope_forks"] = work.scope_forks;
    counts["seen_table_copies"] = work.seen_table_copies;
    counts["seen_entries_copied"] = work.seen_entries_copied;
    counts["state_admissions"] = work.state_admissions;
    counts["state_prunes"] = work.state_prunes;
    counts["validity_requests"] = work.validity_requests;
    counts["validity_calls"] = work.validity_calls;
    nb::dict phases;
    phases["input_ns"] = timings.input.count();
    phases["stage_ns"] = timings.stage.count();
    phases["search_ns"] = timings.search.count();
    phases["callback_ns"] = timings.callback.count();
    phases["gil_ns"] = timings.callback_gil.count();
    phases["callback_conversion_ns"] = timings.callback_conversion.count();
    phases["validity_ns"] = timings.validity.count();
    phases["certificate_ns"] = timings.certificate.count();
    phases["checker_ns"] = timings.checker.count();
    nb::dict proof_counts;
    proof_counts["scope_detaches"] = proof_work.scope_detaches;
    proof_counts["objects_in_detaches"] = proof_work.objects_in_detaches;
    proof_counts["proof_rebuilds"] = proof_work.proof_rebuilds;
    proof_counts["objects_in_rebuilds"] = proof_work.objects_in_rebuilds;
    proof_counts["rule_appends"] = proof_work.rule_appends;
    return nb::make_tuple(result, counts, phases, proof_counts);
}

nb::object complete_proof(nb::handle logic,
                          nb::handle partial,
                          nb::handle domain,
                          nb::handle equality,
                          nb::handle derived_rules,
                          nb::handle exhaustive,
                          nb::handle timeout,
                          nb::handle validate_candidate) {
    const auto prover = nb::module_::import_("nd_prover.prover");
    const auto result = prover.attr("ProofCompletionResult");
    PythonProofContext context;
    std::optional<Proof> proof;
    ProofIdSet protected_ids;
    try {
        proof.emplace(context.import_proof(partial));
        const auto citers = proof->id_to_citers();
        protected_ids.reserve(citers.size());
        for (const auto& [id, callers] : citers) {
            protected_ids.insert(id);
        }
    } catch (const nb::python_error& error) {
        if (error.matches(PyExc_RecursionError)) {
            return result("failure", nb::none(), "depth_limit");
        }
        throw;
    }
    const auto last_imported = context.native().last_id();
    const PythonSearchOptions settings{
        logic, domain, equality, derived_rules, python_truth(exhaustive), timeout};
    std::vector<Proof> candidates;
    const bool recover = !validate_candidate.is_none() && settings.exhaustive && !timeout.is_none();
    const auto outcome = run_stage(context.syntax(),
                                   context.native(),
                                   *proof,
                                   settings,
                                   protected_ids,
                                   recover ? &candidates : nullptr);
    if (outcome.status == StageStatus::timeout && !candidates.empty()) {
        const auto ids = context.reserve_python_ids(last_imported);
        const auto check = [&](Proof& candidate) -> nb::object {
            Processor::clean(candidate, protected_ids);
            auto exported = context.export_proof(candidate, ids);
            return python_truth(validate_candidate(exported)) ? exported : nb::none();
        };
        auto accepted = recover_candidate(candidates, check);
        if (!accepted.is_none()) {
            return result("success", accepted, python_reason(outcome));
        }
    }
    if (outcome.status != StageStatus::success) {
        return result(status_name(outcome.status), nb::none(), python_reason(outcome));
    }
    try {
        Processor::clean(*proof, protected_ids);
        return result("success",
                      context.export_proof(*proof, context.reserve_python_ids(last_imported)));
    } catch (const nb::python_error& error) {
        if (error.matches(PyExc_RecursionError)) {
            return result("failure", nb::none(), "depth_limit");
        }
        throw;
    }
}

nb::object import_strict_scope(nb::handle logic, nb::handle enclosing, nb::handle target) {
    const auto checker = nb::module_::import_("nd_prover.checker");
    const auto frame = modal_frame(checker, logic);
    PythonProofContext context;
    const auto parent = context.import_proof(enclosing);
    auto scope = context.import_proof(target);
    const auto last_imported = context.native().last_id();
    import_strict_lines(context.native(), parent, scope, frame);
    return context.export_proof(scope, context.reserve_python_ids(last_imported));
}

} // namespace

void bind_python_search(nb::module_& module) {
    using nb::literals::operator""_a;

    module.def("prove",
               &prove,
               "logic"_a,
               "premises"_a,
               "conclusion"_a,
               "domain_semantics"_a = nb::none(),
               "equality_semantics"_a = nb::none(),
               "derived_rules"_a.none() = nb::bool_(true),
               "exhaustive"_a.none() = nb::bool_(true),
               "timeout"_a = nb::none());
    module.def("import_strict_lines", &import_strict_scope, "logic"_a, "enclosing"_a, "target"_a);
    module.def("_measure_proof",
               &measure_proof,
               "logic"_a,
               "premises"_a,
               "conclusion"_a,
               "derived_rules"_a.none() = nb::bool_(true),
               "exhaustive"_a.none() = nb::bool_(true),
               "timeout"_a = nb::none(),
               "domain_semantics"_a = nb::none(),
               "equality_semantics"_a = nb::none());
    module.def("complete_proof",
               &complete_proof,
               "logic"_a,
               "proof"_a,
               "domain_semantics"_a = nb::none(),
               "equality_semantics"_a = nb::none(),
               "derived_rules"_a.none() = nb::bool_(true),
               "exhaustive"_a.none() = nb::bool_(true),
               "timeout"_a = nb::none(),
               nb::kw_only(),
               "_validate_candidate"_a = nb::none());
}

} // namespace nd_prover::port
