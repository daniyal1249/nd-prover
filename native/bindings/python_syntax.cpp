#include "python_syntax.hpp"

#include "prover/detail/overloaded.hpp"

#include <array>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace nb = nanobind;

namespace nd_prover::port {
namespace {

class PythonRecursionGuard {
public:
    PythonRecursionGuard() {
        if (Py_EnterRecursiveCall(" while converting ND-Prover syntax") != 0) {
            throw nb::python_error();
        }
    }

    ~PythonRecursionGuard() {
        Py_LeaveRecursiveCall();
    }

    PythonRecursionGuard(const PythonRecursionGuard&) = delete;
    PythonRecursionGuard& operator=(const PythonRecursionGuard&) = delete;
};

std::string_view unicode_bytes(nb::handle value, nb::object& fallback) {
    Py_ssize_t size;
    if (const char* data = PyUnicode_AsUTF8AndSize(value.ptr(), &size)) {
        return {data, static_cast<std::size_t>(size)};
    }
    if (!PyErr_ExceptionMatches(PyExc_UnicodeEncodeError)) {
        throw nb::python_error();
    }
    // Python strings can contain lone surrogates even in an AST built without the parser.
    PyErr_Clear();
    fallback =
        nb::steal<nb::object>(PyUnicode_AsEncodedString(value.ptr(), "utf-8", "surrogatepass"));
    if (!fallback.is_valid()) {
        throw nb::python_error();
    }
    return {PyBytes_AS_STRING(fallback.ptr()),
            static_cast<std::size_t>(PyBytes_GET_SIZE(fallback.ptr()))};
}

nb::str unicode_string(std::string_view text) {
    auto value =
        nb::steal<nb::str>(PyUnicode_DecodeUTF8(text.data(), text.size(), "surrogatepass"));
    if (!value.is_valid()) {
        throw nb::python_error();
    }
    return value;
}

} // namespace

PythonSyntax::PythonSyntax() {
    constexpr std::array names{
        "Bot",
        "Not",
        "And",
        "Or",
        "Imp",
        "Iff",
        "Func",
        "Var",
        "Pred",
        "Eq",
        "Forall",
        "Exists",
        "Box",
        "Dia",
        "BoxMarker",
    };
    static_assert(names.size() == static_cast<std::size_t>(AstKind::count));
    const auto syntax = nb::module_::import_("nd_prover.syntax");
    for (std::size_t i = 0; i < names.size(); ++i) {
        types_[i] = syntax.attr(names[i]);
        kinds_.emplace(reinterpret_cast<PyTypeObject*>(types_[i].ptr()), static_cast<AstKind>(i));
    }
}

const nb::object& PythonSyntax::python_type(AstKind kind) const {
    return types_[static_cast<std::size_t>(kind)];
}

Expression PythonSyntax::from_python(nb::handle node) {
    if (const auto cached = imported_.find(node.ptr()); cached != imported_.end()) {
        return cached->second.node;
    }
    const PythonRecursionGuard recursion;
    const auto value = import_node(node);
    imported_.emplace(node.ptr(), Imported{nb::borrow<nb::object>(node), value});
    return value;
}

FormulaId PythonSyntax::from_formula(nb::handle node) {
    const auto value = from_python(node);
    if (const auto* id = std::get_if<FormulaId>(&value)) {
        return *id;
    }
    throw nb::type_error("Expected a concrete ND-Prover formula");
}

TermId PythonSyntax::from_term(nb::handle node) {
    const auto value = from_python(node);
    if (const auto* id = std::get_if<TermId>(&value)) {
        return *id;
    }
    throw nb::type_error("Expected a concrete ND-Prover term");
}

std::vector<TermId> PythonSyntax::from_terms(nb::iterable nodes) {
    std::vector<TermId> args;
    if (PyTuple_Check(nodes.ptr())) {
        args.reserve(PyTuple_GET_SIZE(nodes.ptr()));
    }
    for (auto child : nodes) {
        args.push_back(from_term(child));
    }
    return args;
}

std::vector<TermId> PythonSyntax::import_arguments(nb::handle node) {
    const nb::object args = node.attr("args");
    if (!PyTuple_Check(args.ptr())) {
        throw nb::type_error("ND-Prover arguments must be a tuple");
    }
    return from_terms(nb::borrow<nb::iterable>(args));
}

SymbolId PythonSyntax::import_name(nb::handle node) {
    const nb::object name = node.attr("name");
    if (!PyUnicode_CheckExact(name.ptr())) {
        throw nb::type_error("ND-Prover symbol names must be strings");
    }
    nb::object name_fallback;
    const auto bytes = unicode_bytes(name, name_fallback);
    if (const auto id = core_.find_symbol(bytes)) {
        return *id;
    }
    const auto repr = nb::steal<nb::str>(PyObject_Repr(name.ptr()));
    if (!repr.is_valid()) {
        throw nb::python_error();
    }
    nb::object repr_fallback;
    const auto id = core_.intern_symbol(bytes, std::string{unicode_bytes(repr, repr_fallback)});
    names_.emplace(id, nb::borrow<nb::str>(name));
    return id;
}

Expression PythonSyntax::import_node(nb::handle node) {
    const auto found = kinds_.find(Py_TYPE(node.ptr()));
    if (found == kinds_.end()) {
        throw nb::type_error("Expected a concrete ND-Prover node");
    }
    const auto unary = [&](UnaryKind kind) {
        return core_.unary(kind, from_formula(node.attr("inner")));
    };
    const auto binary = [&](BinaryKind kind) {
        const auto left = from_formula(node.attr("left"));
        return core_.binary(kind, left, from_formula(node.attr("right")));
    };
    const auto quantified = [&](QuantifierKind kind) {
        const auto var = from_term(node.attr("var"));
        return core_.quantified(kind, var, from_formula(node.attr("inner")));
    };
    switch (found->second) {
    case AstKind::bottom:
        return core_.bottom();
    case AstKind::negation:
        return unary(UnaryKind::negation);
    case AstKind::box:
        return unary(UnaryKind::box);
    case AstKind::diamond:
        return unary(UnaryKind::diamond);
    case AstKind::conjunction:
        return binary(BinaryKind::conjunction);
    case AstKind::disjunction:
        return binary(BinaryKind::disjunction);
    case AstKind::implication:
        return binary(BinaryKind::implication);
    case AstKind::biconditional:
        return binary(BinaryKind::biconditional);
    case AstKind::universal:
        return quantified(QuantifierKind::universal);
    case AstKind::existential:
        return quantified(QuantifierKind::existential);
    case AstKind::marker:
        return BoxMarker{};
    case AstKind::variable:
        return core_.variable(import_name(node));
    case AstKind::function:
        return core_.function(import_name(node), import_arguments(node));
    case AstKind::predicate:
        return core_.predicate(import_name(node), import_arguments(node));
    case AstKind::equality: {
        const auto left = from_term(node.attr("left"));
        return core_.equality(left, from_term(node.attr("right")));
    }
    case AstKind::count:
        break;
    }
    throw std::logic_error("Invalid ND-Prover syntax type");
}

nb::str PythonSyntax::export_name(SymbolId id) {
    if (const auto cached = names_.find(id); cached != names_.end()) {
        return cached->second;
    }
    auto value = unicode_string(core_.symbol_name(id));
    names_.emplace(id, value);
    return value;
}

nb::tuple PythonSyntax::export_arguments(ArgumentRange range) {
    auto args = nb::steal<nb::tuple>(PyTuple_New(range.size));
    if (!args.is_valid()) {
        throw nb::python_error();
    }
    const auto ids = core_.arguments(range);
    for (std::size_t i = 0; i < ids.size(); ++i) {
        // PyTuple_SET_ITEM takes ownership of the released reference.
        PyTuple_SET_ITEM(args.ptr(), i, to_term(ids[i]).release().ptr());
    }
    return args;
}

nb::object PythonSyntax::to_term(TermId id) {
    if (const auto cached = exported_terms_.find(id); cached != exported_terms_.end()) {
        return cached->second;
    }
    const PythonRecursionGuard recursion;
    const auto node = core_.term(id);
    const auto name = export_name(node.name);
    auto value = node.kind == TermKind::variable
                     ? python_type(AstKind::variable)(name)
                     : python_type(AstKind::function)(name, export_arguments(node.args));
    exported_terms_.emplace(id, value);
    return value;
}

nb::object PythonSyntax::to_formula(FormulaId id) {
    if (const auto cached = exported_formulas_.find(id); cached != exported_formulas_.end()) {
        return cached->second;
    }
    const PythonRecursionGuard recursion;
    const auto value = std::visit(
        detail::Overloaded{
            [&](Bottom) { return python_type(AstKind::bottom)(); },
            [&](Unary node) {
                constexpr std::array kinds{AstKind::negation, AstKind::box, AstKind::diamond};
                return python_type(kinds[static_cast<std::size_t>(node.kind)])(
                    to_formula(node.inner));
            },
            [&](Binary node) {
                constexpr std::array kinds{AstKind::conjunction,
                                           AstKind::disjunction,
                                           AstKind::implication,
                                           AstKind::biconditional};
                return python_type(kinds[static_cast<std::size_t>(node.kind)])(
                    to_formula(node.left), to_formula(node.right));
            },
            [&](Predicate node) {
                return python_type(AstKind::predicate)(export_name(node.name),
                                                       export_arguments(node.args));
            },
            [&](Equality node) {
                return python_type(AstKind::equality)(to_term(node.left), to_term(node.right));
            },
            [&](Quantified node) {
                const auto kind = node.kind == QuantifierKind::universal ? AstKind::universal
                                                                         : AstKind::existential;
                return python_type(kind)(to_term(node.var), to_formula(node.inner));
            },
        },
        core_.formula(id));
    exported_formulas_.emplace(id, value);
    return value;
}

nb::object PythonSyntax::to_python(Expression node) {
    return std::visit(detail::Overloaded{
                          [&](FormulaId id) { return to_formula(id); },
                          [&](TermId id) { return to_term(id); },
                          [&](BoxMarker) { return python_type(AstKind::marker)(); },
                      },
                      node);
}

nb::list PythonSyntax::to_terms(std::span<const TermId> ids) {
    nb::list result;
    for (const auto id : ids) {
        result.append(to_term(id));
    }
    return result;
}

nb::tuple PythonSyntax::order_key(nb::handle term, bool repr) {
    const auto format = repr ? TermText::repr : TermText::printed;
    const auto key = core_.order_key(from_term(term), format);
    return nb::make_tuple(key.printed_length, unicode_string(key.text));
}

} // namespace nd_prover::port
