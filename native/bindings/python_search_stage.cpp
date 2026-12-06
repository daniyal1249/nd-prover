#include "python_search_stage.hpp"

#include "python_syntax.hpp"

#include <nanobind/stl/string_view.h>

#include <chrono>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace nb = nanobind;

namespace nd_prover::port {
namespace {

struct Deadlines {
    std::optional<SearchClock::time_point> native;
    nb::object python = nb::none();
};

Deadlines stage_deadlines(nb::handle timeout) {
    if (timeout.is_none()) {
        return {};
    }
    const auto monotonic = nb::module_::import_("time").attr("monotonic");
    const auto native_start = SearchClock::now();
    const auto python_start = monotonic();
    const auto offset =
        nb::steal<nb::object>(PyNumber_TrueDivide(timeout.ptr(), nb::int_(1000).ptr()));
    if (!offset.is_valid()) {
        throw nb::python_error();
    }
    auto deadline = nb::steal<nb::object>(PyNumber_Add(python_start.ptr(), offset.ptr()));
    if (!deadline.is_valid()) {
        throw nb::python_error();
    }
    using Seconds = std::chrono::duration<double>;
    const auto target =
        Seconds(native_start.time_since_epoch()) + Seconds(nb::cast<double>(offset));
    if (target <= Seconds(SearchClock::duration::min())) {
        return {SearchClock::time_point::min(), deadline};
    }
    if (target < Seconds(SearchClock::duration::max())) {
        return {SearchClock::time_point(std::chrono::duration_cast<SearchClock::duration>(target)),
                deadline};
    }
    // Positive infinity and NaN are never exceeded in the Python deadline comparison.
    return {std::nullopt, deadline};
}

class PythonValidity {
public:
    PythonValidity(PythonSyntax& syntax,
                   nb::handle logic,
                   nb::tuple semantics,
                   nb::handle deadline,
                   SearchTimings* timings)
        : syntax_(syntax), logic_(logic), semantics_(semantics), deadline_(deadline),
          timings_(timings) {
    }

    ValidityStatus check(const FormulaSet& assumptions, FormulaId goal) {
        using nb::literals::operator""_a;

        ScopedTiming callback(timings_, &SearchTimings::callback);
        ScopedTiming acquiring_gil(timings_, &SearchTimings::callback_gil);
        nb::gil_scoped_acquire gil;
        acquiring_gil.finish();
        try {
            if (!session_.is_valid()) {
                const auto sat = nb::module_::import_("nd_prover.sat");
                check_ = sat.attr("check_validity");
                session_ = sat.attr("_ValiditySession")();
            }
            ScopedTiming conversion(timings_, &SearchTimings::callback_conversion);
            nb::set premises;
            for (const auto id : assumptions) {
                premises.add(syntax_.to_formula(id));
            }
            const auto target = syntax_.to_formula(goal);
            conversion.finish();
            ScopedTiming validity(timings_, &SearchTimings::validity);
            const auto result = check_(logic_,
                                       premises,
                                       target,
                                       semantics_[0],
                                       semantics_[1],
                                       "_session"_a = session_,
                                       "_deadline"_a = deadline_);
            validity.finish();
            const nb::object status_object = result.attr("status");
            const auto status = nb::cast<std::string_view>(status_object);
            if (status == "valid") {
                return ValidityStatus::valid;
            }
            if (status == "invalid") {
                return ValidityStatus::invalid;
            }
            return ValidityStatus::unknown;
        } catch (const nb::python_error& error) {
            if (error.matches(PyExc_RecursionError)) {
                throw BranchLimitReached{LimitReason::depth_limit};
            }
            throw;
        }
    }

private:
    PythonSyntax& syntax_;
    nb::handle logic_;
    nb::tuple semantics_;
    nb::handle deadline_;
    SearchTimings* timings_;
    nb::object check_;
    nb::object session_;
};

std::optional<std::vector<TermId>> fresh_alphabet(PythonSyntax& syntax) {
    const nb::object func = nb::module_::import_("nd_prover.syntax").attr("Func");
    const nb::object names = func.attr("names");
    if (nb::isinstance<nb::str>(names) &&
        PyUnicode_CompareWithASCIIString(names.ptr(), "abcdefghijklmnopqr") == 0) {
        return std::nullopt;
    }
    std::vector<TermId> constants;
    for (auto name : nb::borrow<nb::iterable>(names)) {
        constants.push_back(syntax.from_term(func(name, nb::tuple())));
    }
    return constants;
}

} // namespace

bool python_truth(nb::handle value) {
    const int truth = PyObject_IsTrue(value.ptr());
    if (truth < 0) {
        throw nb::python_error();
    }
    return truth != 0;
}

ModalFrame modal_frame(nb::handle checker, nb::handle logic) {
    if (!nb::cast<bool>(checker.attr("modal")(logic))) {
        return ModalFrame::none;
    }
    if (nb::cast<bool>(checker.attr("s5")(logic))) {
        return ModalFrame::s5;
    }
    if (nb::cast<bool>(checker.attr("transitive")(logic))) {
        return ModalFrame::s4;
    }
    if (nb::cast<bool>(checker.attr("reflexive")(logic))) {
        return ModalFrame::t;
    }
    return ModalFrame::k;
}

SearchOutcome run_stage(PythonSyntax& syntax,
                        ProofContext& context,
                        Proof& proof,
                        const PythonSearchOptions& settings,
                        const ProofIdSet& protected_ids,
                        std::vector<Proof>* root_candidates,
                        SearchWork* work,
                        SearchTimings* timings) {
    ScopedTiming stage(timings, &SearchTimings::stage);
    const auto deadlines = stage_deadlines(settings.timeout);
    const auto logic = settings.logic;
    const auto checker = nb::module_::import_("nd_prover.checker");
    const auto semantics = nb::cast<nb::tuple>(
        checker.attr("resolve_semantics")(logic, settings.domain, settings.equality));
    const bool first_order = nb::cast<bool>(checker.attr("first_order")(logic));
    const bool intuitionistic = nb::cast<bool>(checker.attr("intuitionistic")(logic));
    const auto alphabet = first_order ? fresh_alphabet(syntax) : std::nullopt;
    const nb::object resolved_domain = semantics[0];
    const bool constant_domain =
        first_order && nb::cast<std::string_view>(resolved_domain) == "constant";
    const SearchOptions options{
        .intuitionistic = intuitionistic,
        .derived_rules = python_truth(settings.derived_rules),
        .exhaustive = settings.exhaustive,
        .first_order = first_order,
        .frame = modal_frame(checker, logic),
        .constant_domain = constant_domain,
        .fresh_alphabet =
            alphabet ? std::optional<std::span<const TermId>>(*alphabet) : std::nullopt,
    };
    const SearchLimits limits{.deadline = deadlines.native, .line_limit = std::nullopt};
    PythonValidity adapter(syntax, logic, semantics, deadlines.python, timings);
    const ValidityCheck validity = [&](const FormulaSet& assumptions, FormulaId goal) {
        return adapter.check(assumptions, goal);
    };
    try {
        ScopedTiming search(timings, &SearchTimings::search);
        nb::gil_scoped_release release;
        return search_proof(syntax.core(),
                            context,
                            proof,
                            options,
                            limits,
                            protected_ids,
                            validity,
                            SearchClock::now,
                            work,
                            root_candidates);
    } catch (const nb::python_error& error) {
        if (error.matches(PyExc_TimeoutError)) {
            return {StageStatus::timeout, LimitReason::deadline};
        }
        if (error.matches(PyExc_RecursionError)) {
            return {StageStatus::failure, LimitReason::depth_limit};
        }
        if (error.matches(PyExc_Exception)) {
            return {StageStatus::failure, std::nullopt};
        }
        throw;
    } catch (const std::bad_optional_access&) {
        return {StageStatus::failure, std::nullopt};
    }
}

} // namespace nd_prover::port
