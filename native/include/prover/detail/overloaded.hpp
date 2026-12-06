#pragma once

namespace nd_prover::port::detail {

template <class... Visitors>
struct Overloaded : Visitors... {
    using Visitors::operator()...;
};

} // namespace nd_prover::port::detail
