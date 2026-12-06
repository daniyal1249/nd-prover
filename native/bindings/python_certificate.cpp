#include "python_certificate.hpp"

#include "prover/detail/overloaded.hpp"
#include "python_syntax.hpp"

#include <cstddef>
#include <stdexcept>
#include <utility>
#include <vector>

namespace nb = nanobind;

namespace nd_prover::port {
namespace {

nb::object last_object(nb::handle scope) {
    const auto sequence = nb::borrow<nb::list>(scope.attr("seq"));
    return sequence[nb::len(sequence) - 1];
}

nb::object python_citation(Citation citation) {
    return std::visit(detail::Overloaded{
                          [](LineNumber line) -> nb::object { return nb::int_(line.value); },
                          [](SubproofRange range) -> nb::object {
                              return nb::make_tuple(range.first.value, range.last.value);
                          },
                      },
                      citation);
}

Citation native_citation(nb::handle citation) {
    if (nb::isinstance<nb::tuple>(citation)) {
        const auto range = nb::borrow<nb::tuple>(citation);
        if (nb::len(range) != 2) {
            throw nb::value_error("A subproof citation must contain two line numbers");
        }
        return SubproofRange{{nb::cast<std::size_t>(range[0])}, {nb::cast<std::size_t>(range[1])}};
    }
    return LineNumber{nb::cast<std::size_t>(citation)};
}

nb::object python_formula(PythonSyntax& syntax, LineFormula formula) {
    return std::visit([&](auto value) { return syntax.to_python(value); }, formula);
}

void check_line_number(nb::handle line, LineNumber expected) {
    if (nb::cast<std::size_t>(line.attr("idx")) != expected.value) {
        throw std::logic_error("Native certificate line number differs from the checker target");
    }
}

} // namespace

CheckerTarget active_checker_target(nb::handle proof) {
    auto scope = nb::borrow<nb::object>(proof);
    while (true) {
        const nb::object sequence = scope.attr("seq");
        const auto size = nb::len(sequence);
        if (size == 0) {
            const nb::object context = scope.attr("context");
            return {std::move(scope), {nb::len(context) + 1}};
        }
        auto last = last_object(scope);
        if (!nb::cast<bool>(last.attr("is_subproof")())) {
            return {std::move(scope), {nb::cast<std::size_t>(last.attr("idx")) + 1}};
        }
        scope = std::move(last);
    }
}

CitationMap import_citations(nb::dict citations) {
    CitationMap imported;
    imported.reserve(nb::len(citations));
    for (auto [id, citation] : citations) {
        imported.emplace(ProofId{nb::cast<std::uint64_t>(id)}, native_citation(citation));
    }
    return imported;
}

void apply_certificate(const CheckerTarget& target,
                       const Certificate& certificate,
                       PythonSyntax& syntax,
                       nb::handle logic,
                       nb::dict* citations) {
    if (certificate.empty()) {
        return;
    }
    struct Scope {
        nb::object proof;
        LineNumber first;
    };
    const auto checker = nb::module_::import_("nd_prover.checker");
    const nb::object rules = checker.attr("Rules");
    const auto rule_names = nb::borrow<nb::dict>(rules.attr("rules"));
    const nb::object make_rule = checker.attr("Rule");
    const nb::object justify = checker.attr("Justification");
    std::vector<Scope> scopes{{target.scope, target.first}};
    auto last_number = target.first;

    const auto record = [&](ProofId id, Citation value) {
        if (citations) {
            (*citations)[nb::int_(id.value)] = python_citation(value);
        }
    };
    const auto write_line = [&](const CertificateLine& event) {
        const auto& line = *event.line;
        const nb::str name(line.rule.c_str());
        auto rule = nb::getattr(rules, name, nb::none());
        if (rule.is_none()) {
            const nb::object method = rule_names[name];
            rule = make_rule(name, nb::getattr(logic, method));
        }
        nb::list entries;
        for (const auto citation : event.citations) {
            entries.append(python_citation(citation));
        }
        const auto& target_scope = scopes.back().proof;
        target_scope.attr("_add_line_current")(python_formula(syntax, line.formula),
                                               justify(rule, nb::tuple(entries)));
        check_line_number(last_object(target_scope), event.number);
        last_number = event.number;
        record(line.id, event.number);
    };
    const auto open_subproof = [&](const BeginSubproof& event) {
        const auto& parent = scopes.back().proof;
        parent.attr("_begin_subproof_current")(python_formula(syntax, event.assumption->formula));
        auto child = last_object(parent);
        check_line_number(last_object(child), event.number);
        scopes.push_back({std::move(child), event.number});
        last_number = event.number;
        record(event.assumption->id, event.number);
    };
    const auto close_subproof = [&](const EndSubproof& event) {
        if (scopes.size() < 2 || scopes.back().first != event.range.first ||
            last_number != event.range.last) {
            throw std::logic_error(
                "Native certificate subproof range differs from the checker target");
        }
        scopes.pop_back();
        record(event.id, event.range);
    };

    const auto writer = detail::Overloaded{write_line, open_subproof, close_subproof};
    for (const auto& event : certificate) {
        std::visit(writer, event);
    }
}

void raise_missing_citation(const MissingCitation& error) {
    const auto id = nb::int_(error.id().value);
    PyErr_SetObject(PyExc_KeyError, id.ptr());
    throw nb::python_error();
}

} // namespace nd_prover::port
