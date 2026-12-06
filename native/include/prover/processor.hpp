#pragma once

#include "prover/proof.hpp"

#include <cstddef>
#include <span>
#include <stdexcept>
#include <unordered_map>
#include <variant>
#include <vector>

namespace nd_prover::port {

struct LineNumber {
    std::size_t value;
    friend bool operator==(LineNumber, LineNumber) = default;
};

struct SubproofRange {
    LineNumber first;
    LineNumber last;
    friend bool operator==(SubproofRange, SubproofRange) = default;
};

using Citation = std::variant<LineNumber, SubproofRange>;
using CitationMap = std::unordered_map<ProofId, Citation, ProofIdHash>;

struct CertificateLine {
    LineNumber number;
    LineRef line;
    std::vector<Citation> citations;
};

struct BeginSubproof {
    LineNumber number;
    LineRef assumption;
};

struct EndSubproof {
    ProofId id;
    SubproofRange range;
};

using CertificateEvent = std::variant<CertificateLine, BeginSubproof, EndSubproof>;
using Certificate = std::vector<CertificateEvent>;

class MissingCitation : public std::out_of_range {
public:
    explicit MissingCitation(ProofId id);
    ProofId id() const noexcept;

private:
    ProofId id_;
};

class Processor {
public:
    static void remove_uncited(Proof& proof, const ProofIdSet& protected_ids = {});
    static void replace_reiterations(Proof& proof, const ProofIdSet& protected_ids = {});
    static void clean(Proof& proof, const ProofIdSet& protected_ids = {});

    // The starting number comes from the active target. Seed citations refer to existing context.
    static Certificate translate(std::span<const ProofObject> sequence,
                                 LineNumber first,
                                 CitationMap citations = {});
    static Certificate process(Proof& proof, LineNumber first, std::size_t premise_count);
};

} // namespace nd_prover::port
