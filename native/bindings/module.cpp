#include "prover/stage_outcome.hpp"
#include "python_proof.hpp"
#include "python_search.hpp"
#include "python_syntax.hpp"

#include <nanobind/nanobind.h>
#include <nanobind/stl/string_view.h>

namespace nb = nanobind;
namespace port = nd_prover::port;

NB_MODULE(_nd_prover_port, module) {
    using port::LimitReason;
    using port::StageStatus;

    nb::enum_<StageStatus>(module, "StageStatus")
        .value("success", StageStatus::success)
        .value("failure", StageStatus::failure)
        .value("timeout", StageStatus::timeout);
    nb::enum_<LimitReason>(module, "LimitReason")
        .value("deadline", LimitReason::deadline)
        .value("depth_limit", LimitReason::depth_limit)
        .value("fresh_constants", LimitReason::fresh_constants);
    module.def("status_name", &port::status_name);
    module.def("reason_name", &port::reason_name);
    port::bind_python_syntax(module);
    port::bind_python_proof(module);
    port::bind_python_search(module);

    module.def("build_info", [] {
        nb::dict info;
        info["configuration"] = PORT_BUILD_CONFIG;
        info["compiler"] = PORT_COMPILER;
        info["cmake"] = PORT_CMAKE_VERSION;
        info["system"] = PORT_TARGET_SYSTEM;
        info["architecture"] = PORT_TARGET_ARCHITECTURE;
        return info;
    });
}
