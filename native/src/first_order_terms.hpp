#pragma once

#include "prover/detail/lru_cache.hpp"
#include "prover/proof.hpp"

#include <optional>
#include <span>
#include <vector>

namespace nd_prover::port {

class FirstOrderTerms {
public:
    FirstOrderTerms(SyntaxStore& syntax,
                    ProofContext& context,
                    std::optional<std::span<const TermId>> fresh_alphabet);

    // A ground-term cache miss can invalidate a previously returned set.
    const TermSet& ground_terms(FormulaId formula);
    FormulaId instantiate(FormulaId formula, TermId term);
    FormulaId substitute(FormulaId formula, TermId source, TermId replacement);
    std::vector<TermId> candidates(const Proof& proof);
    std::optional<TermId> fresh_constant(const Proof& proof, const TermSet& excluded = {});

private:
    struct InstanceKey {
        FormulaId formula;
        TermId term;
        friend bool operator==(const InstanceKey&, const InstanceKey&) = default;
    };

    struct InstanceKeyHash {
        std::size_t operator()(InstanceKey key) const noexcept;
    };

    TermId named_constant(char name);
    const TermSet& frontier(FormulaId formula, TermId seed);

    SyntaxStore& syntax_;
    ProofContext& context_;
    std::optional<std::span<const TermId>> fresh_alphabet_;
    detail::LruCache<FormulaId, TermSet, SyntaxIdHash> ground_terms_;
    detail::LruCache<InstanceKey, FormulaId, InstanceKeyHash> instances_;
    detail::LruCache<InstanceKey, TermSet, InstanceKeyHash> frontier_;
};

} // namespace nd_prover::port
