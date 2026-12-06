#include "prover/stage_outcome.hpp"

#include <stdexcept>

namespace nd_prover::port {

std::string_view status_name(StageStatus status) {
    switch (status) {
    case StageStatus::success:
        return "success";
    case StageStatus::failure:
        return "failure";
    case StageStatus::timeout:
        return "timeout";
    }
    throw std::invalid_argument("Unknown proof search status");
}

std::string_view reason_name(LimitReason reason) {
    switch (reason) {
    case LimitReason::deadline:
        return "deadline";
    case LimitReason::depth_limit:
        return "depth_limit";
    case LimitReason::fresh_constants:
        return "fresh_constants";
    }
    throw std::invalid_argument("Unknown proof search limit reason");
}

} // namespace nd_prover::port
