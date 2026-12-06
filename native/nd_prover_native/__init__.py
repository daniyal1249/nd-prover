import _nd_prover_port as _native
from nd_prover.prover import ProofCompletionResult, ProofSearchResult, _Proof


__all__ = [
    "ProofSearchResult", "ProofCompletionResult", "prove",
    "complete_proof", "strict_elim", "HintProcessor"
]


def prove(
    logic,
    premises,
    conclusion,
    domain_semantics=None,
    equality_semantics=None,
    derived_rules=True,
    exhaustive=True,
    timeout=None
):
    return _native.prove(
        logic,
        premises,
        conclusion,
        domain_semantics,
        equality_semantics,
        derived_rules,
        exhaustive,
        timeout
    )


def complete_proof(
    logic,
    proof,
    domain_semantics=None,
    equality_semantics=None,
    derived_rules=True,
    exhaustive=True,
    timeout=None,
    *,
    _validate_candidate=None
):
    return _native.complete_proof(
        logic,
        proof,
        domain_semantics,
        equality_semantics,
        derived_rules,
        exhaustive,
        timeout,
        _validate_candidate=_validate_candidate
    )


def strict_elim(prover, target):
    target.seq = _native.import_strict_lines(
        prover.logic, prover.proof, target
    ).seq


class HintProcessor:

    @staticmethod
    def clean(proof, protected=()):
        scope = _native.ProofScope(proof)
        scope.clean(protected)
        proof.seq = scope.to_python().seq

    @staticmethod
    def translate(seq, target, logic, id_to_idx):
        scope = _native.ProofScope(_Proof(list(seq), None))
        scope.translate(target, logic, id_to_idx)
