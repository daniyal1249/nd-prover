#pragma once

#include <string_view>

namespace nd_prover::port {

enum class StageStatus {
    success,
    failure,
    timeout
};
enum class LimitReason {
    deadline,
    depth_limit,
    fresh_constants
};

std::string_view status_name(StageStatus status);
std::string_view reason_name(LimitReason reason);

} // namespace nd_prover::port
