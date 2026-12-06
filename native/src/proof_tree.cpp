#include "proof_traversal.hpp"
#include "prover/proof.hpp"

#include <cstddef>
#include <unordered_map>
#include <vector>

namespace nd_prover::port {

Proof Proof::deep_copy() const {
    struct Frame {
        const Proof* proof;
        std::size_t next = 0;
    };
    std::vector<Frame> pending{{this}};
    std::unordered_map<const ProofLine*, LineRef> copied_lines;
    std::unordered_map<const Proof*, SubproofRef> copied_subproofs;
    while (!pending.empty()) {
        auto& frame = pending.back();
        const auto sequence = frame.proof->sequence();
        if (frame.next < sequence.size()) {
            const auto& object = sequence[frame.next++];
            if (const auto* line = std::get_if<LineRef>(&object)) {
                if (!copied_lines.contains(line->get())) {
                    copied_lines.emplace(line->get(), std::make_shared<const ProofLine>(**line));
                }
            } else {
                const auto& subproof = std::get<SubproofRef>(object);
                if (!copied_subproofs.contains(subproof.get())) {
                    pending.push_back({subproof.get()});
                }
            }
            continue;
        }

        std::vector<ProofObject> copied;
        copied.reserve(sequence.size());
        for (const auto& object : sequence) {
            if (const auto* line = std::get_if<LineRef>(&object)) {
                copied.emplace_back(copied_lines.at(line->get()));
            } else {
                copied.emplace_back(copied_subproofs.at(std::get<SubproofRef>(object).get()));
            }
        }
        const auto* source = frame.proof;
        auto result = *source;
        result.replace_sequence(copied);
        pending.pop_back();
        if (pending.empty()) {
            return result;
        }
        copied_subproofs.emplace(source, result.snapshot());
    }
    return *this;
}

ProofLineMap Proof::id_to_obj() const {
    return detail::collect_lines(*this, &Proof::sequence);
}

CiterMap Proof::id_to_citers() const {
    return detail::collect_citers(*this, &Proof::sequence);
}

SubproofRef find_subproof(std::span<const ProofObject> sequence,
                          LineFormula assumption,
                          LineFormula conclusion) {
    for (const auto& object : sequence) {
        const auto* subproof = std::get_if<SubproofRef>(&object);
        if (!subproof || (*subproof)->sequence().size() < 2) {
            continue;
        }
        const auto contents = (*subproof)->sequence();
        const auto* first = std::get_if<LineRef>(&contents.front());
        const auto* last = std::get_if<LineRef>(&contents.back());
        if (first && last && (*first)->formula == assumption && (*last)->formula == conclusion) {
            return *subproof;
        }
    }
    return {};
}

} // namespace nd_prover::port
