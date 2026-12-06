#include "proof_traversal.hpp"
#include "prover/processor.hpp"

#include <algorithm>
#include <cstddef>
#include <memory>
#include <unordered_map>
#include <utility>
#include <vector>

namespace nd_prover::port {
namespace {

// Track each scope's edits once so shared subproof references see the same rewritten sequence.
class ProofEdits {
public:
    std::span<const ProofObject> sequence(const Proof& proof) const {
        const auto found = sequences_.find(&proof);
        return found == sequences_.end() ? proof.sequence()
                                         : std::span<const ProofObject>{found->second};
    }

    void replace(const Proof& proof, std::vector<ProofObject> objects) {
        if (!std::ranges::equal(sequence(proof), objects)) {
            sequences_.insert_or_assign(&proof, std::move(objects));
        }
    }

    CiterMap citers(const Proof& proof) const {
        return detail::collect_citers(proof, [&](const Proof& scope) { return sequence(scope); });
    }

    ProofLineMap lines(const Proof& proof) const {
        return detail::collect_lines(proof, [&](const Proof& scope) { return sequence(scope); });
    }

    void apply(Proof& proof) const;

private:
    std::unordered_map<const Proof*, std::vector<ProofObject>> sequences_;
};

void ProofEdits::apply(Proof& proof) const {
    if (sequences_.empty()) {
        return;
    }
    struct Frame {
        const Proof* scope;
        SubproofRef source;
        std::size_t next = 0;
    };
    std::vector<Frame> pending{{&proof, {}}};
    std::unordered_map<const Proof*, SubproofRef> rebuilt;
    while (!pending.empty()) {
        auto& frame = pending.back();
        const auto objects = sequence(*frame.scope);
        if (frame.next < objects.size()) {
            const auto* subproof = std::get_if<SubproofRef>(&objects[frame.next++]);
            if (subproof && !rebuilt.contains(subproof->get())) {
                pending.push_back({subproof->get(), *subproof});
            }
            continue;
        }

        const auto* scope = frame.scope;
        const bool changed =
            sequences_.contains(scope) || std::ranges::any_of(objects, [&](const auto& object) {
                const auto* subproof = std::get_if<SubproofRef>(&object);
                return subproof && rebuilt.at(subproof->get()) != *subproof;
            });
        if (!changed) {
            rebuilt.emplace(scope, std::move(frame.source));
            pending.pop_back();
            continue;
        }

        std::vector<ProofObject> rebuilt_sequence;
        rebuilt_sequence.reserve(objects.size());
        for (const auto& object : objects) {
            if (const auto* subproof = std::get_if<SubproofRef>(&object)) {
                rebuilt_sequence.emplace_back(rebuilt.at(subproof->get()));
            } else {
                rebuilt_sequence.push_back(object);
            }
        }
        auto updated = *scope;
        updated.replace_sequence(rebuilt_sequence);
        pending.pop_back();
        if (pending.empty()) {
            proof = std::move(updated);
            return;
        }
        rebuilt.emplace(scope, updated.snapshot());
    }
}

void prune_unused(ProofEdits& edits, const Proof& proof, const ProofIdSet& protected_ids) {
    struct Frame {
        const Proof* scope;
        std::shared_ptr<const CiterMap> citers;
        std::vector<ProofObject> kept;
        std::size_t next = 0;
    };
    std::vector<Frame> pending{{&proof, std::make_shared<const CiterMap>(edits.citers(proof)), {}}};
    while (!pending.empty()) {
        auto& frame = pending.back();
        const auto objects = edits.sequence(*frame.scope);
        if (frame.next == objects.size()) {
            if (frame.kept.size() == objects.size()) {
                pending.pop_back();
            } else {
                // Match the reference's per-scope fixed point. Recompute only after this sequence
                // shrinks.
                edits.replace(*frame.scope, std::move(frame.kept));
                frame.citers = std::make_shared<const CiterMap>(edits.citers(*frame.scope));
                frame.kept.clear();
                frame.next = 0;
            }
            continue;
        }

        const auto& object = objects[frame.next++];
        if (const auto* line = std::get_if<LineRef>(&object)) {
            const auto id = (*line)->id;
            if (protected_ids.contains(id) || (*line)->is_assumption() ||
                frame.next == objects.size() || !frame.citers->at(id).empty()) {
                frame.kept.push_back(object);
            }
            continue;
        }
        const auto& subproof = std::get<SubproofRef>(object);
        if (protected_ids.contains(subproof->id()) || !frame.citers->at(subproof->id()).empty()) {
            frame.kept.push_back(object);
            pending.push_back({subproof.get(), frame.citers, {}});
        }
    }
}

void rewrite_reiterations(ProofEdits& edits, const Proof& proof, const ProofIdSet& protected_ids) {
    struct Frame {
        const Proof* scope;
        std::vector<ProofObject> kept;
        std::size_t next = 0;
    };
    const auto lines = edits.lines(proof);
    const auto citers = edits.citers(proof);
    ProofLineMap replacements;
    std::vector<Frame> pending{{&proof, {}}};
    while (!pending.empty()) {
        auto& frame = pending.back();
        const auto objects = edits.sequence(*frame.scope);
        if (frame.next == objects.size()) {
            edits.replace(*frame.scope, std::move(frame.kept));
            pending.pop_back();
            continue;
        }

        const auto& object = objects[frame.next++];
        const auto* line_ref = std::get_if<LineRef>(&object);
        if (!line_ref) {
            frame.kept.push_back(object);
            pending.push_back({std::get<SubproofRef>(object).get(), {}});
            continue;
        }
        const auto& line = **line_ref;
        if (protected_ids.contains(line.id)) {
            frame.kept.push_back(object);
            continue;
        }
        if (const auto replacement = replacements.find(line.id);
            replacement != replacements.end()) {
            // Keep the citer's identity so subsequent citations still resolve to that line.
            auto rewritten = *replacement->second;
            rewritten.id = line.id;
            frame.kept.emplace_back(std::make_shared<const ProofLine>(std::move(rewritten)));
            continue;
        }
        if (line.is_assumption() || frame.next == objects.size()) {
            frame.kept.push_back(object);
            continue;
        }
        const auto& callers = citers.at(line.id);
        const bool all_reiterations = std::ranges::all_of(callers, [&](ProofId citer) {
            return !protected_ids.contains(citer) && lines.at(citer)->rule == "R";
        });
        if (!all_reiterations) {
            frame.kept.push_back(object);
            continue;
        }
        for (const auto citer : callers) {
            replacements.insert_or_assign(citer, *line_ref);
        }
    }
}

} // namespace

void Processor::remove_uncited(Proof& proof, const ProofIdSet& protected_ids) {
    ProofEdits edits;
    prune_unused(edits, proof, protected_ids);
    edits.apply(proof);
}

void Processor::replace_reiterations(Proof& proof, const ProofIdSet& protected_ids) {
    ProofEdits edits;
    rewrite_reiterations(edits, proof, protected_ids);
    edits.apply(proof);
}

void Processor::clean(Proof& proof, const ProofIdSet& protected_ids) {
    ProofEdits edits;
    prune_unused(edits, proof, protected_ids);
    rewrite_reiterations(edits, proof, protected_ids);
    edits.apply(proof);
}

} // namespace nd_prover::port
