#pragma once

#include "prover/proof.hpp"

#include <cstddef>
#include <functional>
#include <utility>
#include <vector>

namespace nd_prover::port::detail {

inline void merge_citers(CiterMap& destination, CiterMap& source) {
    // Move the smaller map into the larger one so deep nesting avoids copying citations.
    if (destination.size() < source.size()) {
        destination.swap(source);
    }
    for (auto& [id, citers] : source) {
        auto [found, inserted] = destination.try_emplace(id, std::move(citers));
        if (!inserted) {
            found->second.merge(citers);
        }
    }
}

template <class SequenceOf>
ProofLineMap collect_lines(const Proof& proof, SequenceOf sequence_of) {
    struct Frame {
        std::span<const ProofObject> sequence;
        std::size_t next = 0;
    };
    std::vector<Frame> pending{{std::invoke(sequence_of, proof)}};
    ProofLineMap result;
    while (!pending.empty()) {
        auto& frame = pending.back();
        if (frame.next == frame.sequence.size()) {
            pending.pop_back();
            continue;
        }
        const auto& object = frame.sequence[frame.next++];
        if (const auto* line = std::get_if<LineRef>(&object)) {
            result.insert_or_assign((*line)->id, *line);
        } else {
            pending.push_back({std::invoke(sequence_of, *std::get<SubproofRef>(object))});
        }
    }
    return result;
}

template <class SequenceOf>
CiterMap collect_citers(const Proof& proof, SequenceOf sequence_of) {
    struct Frame {
        const Proof* proof;
        std::span<const ProofObject> sequence;
        std::size_t next = 0;
        CiterMap citers;
    };
    std::vector<Frame> pending{{&proof, std::invoke(sequence_of, proof), 0, {}}};
    while (!pending.empty()) {
        auto& frame = pending.back();
        if (frame.next < frame.sequence.size()) {
            const auto& object = frame.sequence[frame.next++];
            if (const auto* line = std::get_if<LineRef>(&object)) {
                for (const auto citation : (*line)->citations) {
                    frame.citers[citation].insert((*line)->id);
                }
                frame.citers.insert_or_assign((*line)->id, ProofIdSet{});
            } else {
                const auto subproof = std::get<SubproofRef>(object).get();
                pending.push_back({subproof, std::invoke(sequence_of, *subproof), 0, {}});
            }
            continue;
        }

        auto citers = std::move(frame.citers);
        const auto completed_id = frame.proof->id();
        pending.pop_back();
        if (pending.empty()) {
            return citers;
        }
        auto& parent = pending.back().citers;
        merge_citers(parent, citers);
        parent.insert_or_assign(completed_id, ProofIdSet{});
    }
    return {};
}

} // namespace nd_prover::port::detail
