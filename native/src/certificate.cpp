#include "prover/processor.hpp"

#include <algorithm>
#include <limits>
#include <optional>
#include <string>
#include <utility>

namespace nd_prover::port {
namespace {

LineNumber take_number(LineNumber& next) {
    if (next.value == std::numeric_limits<std::size_t>::max()) {
        throw std::overflow_error("Public proof line numbers are exhausted");
    }
    const auto number = next;
    ++next.value;
    return number;
}

} // namespace

MissingCitation::MissingCitation(ProofId id)
    : std::out_of_range("Unknown proof citation ID " + std::to_string(id.value)), id_(id) {
}

ProofId MissingCitation::id() const noexcept {
    return id_;
}

Certificate Processor::translate(std::span<const ProofObject> sequence,
                                 LineNumber first,
                                 CitationMap citations) {
    struct Block {
        ProofId id;
        LineNumber first;
    };
    struct Frame {
        std::span<const ProofObject> objects;
        std::size_t next;
        std::optional<Block> block;
    };
    if (first.value == 0) {
        throw std::invalid_argument("A public proof line number must be positive");
    }
    auto next = first;
    Certificate result;
    std::vector<Frame> pending{{sequence, 0, std::nullopt}};
    while (!pending.empty()) {
        auto& frame = pending.back();
        if (frame.next == frame.objects.size()) {
            if (frame.block) {
                const SubproofRange range{frame.block->first, {next.value - 1}};
                citations.insert_or_assign(frame.block->id, range);
                result.emplace_back(EndSubproof{frame.block->id, range});
            }
            pending.pop_back();
            continue;
        }

        const auto& object = frame.objects[frame.next++];
        if (const auto* line_ref = std::get_if<LineRef>(&object)) {
            const auto& line = **line_ref;
            std::vector<Citation> resolved;
            resolved.reserve(line.citations.size());
            for (const auto citation : line.citations) {
                const auto found = citations.find(citation);
                if (found == citations.end()) {
                    throw MissingCitation(citation);
                }
                resolved.push_back(found->second);
            }
            const auto number = take_number(next);
            result.emplace_back(CertificateLine{number, *line_ref, std::move(resolved)});
            citations.insert_or_assign(line.id, number);
            continue;
        }

        const auto& subproof = std::get<SubproofRef>(object);
        const auto children = subproof->sequence();
        if (children.empty() || !std::holds_alternative<LineRef>(children.front())) {
            throw std::invalid_argument("A subproof must open with an assumption line");
        }
        const auto& assumption = std::get<LineRef>(children.front());
        const auto number = take_number(next);
        citations.insert_or_assign(assumption->id, number);
        result.emplace_back(BeginSubproof{number, assumption});
        pending.push_back({children, 1, Block{subproof->id(), number}});
    }
    return result;
}

Certificate Processor::process(Proof& proof, LineNumber first, std::size_t premise_count) {
    clean(proof);

    CitationMap citations;
    const auto sequence = proof.sequence();
    const auto premises = std::min(premise_count, sequence.size());
    citations.reserve(premises);
    for (std::size_t index = 0; index < premises; ++index) {
        citations.insert_or_assign(object_id(sequence[index]), LineNumber{index + 1});
    }
    return translate(sequence.subspan(premises), first, std::move(citations));
}

} // namespace nd_prover::port
