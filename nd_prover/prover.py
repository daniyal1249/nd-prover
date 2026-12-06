# Copyright 2026 Daniyal Akif

# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at

#     http://www.apache.org/licenses/LICENSE-2.0

# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.

from bisect import insort
from copy import copy, deepcopy
from functools import cached_property, lru_cache

from .sat import *
from .sat import _ValiditySession


_SEARCH_CACHE_SIZE = 4096
_MAX_SPECULATIVE_DEPTH = 48


@lru_cache(maxsize=_SEARCH_CACHE_SIZE)
def _constants(formula):
    return frozenset(constants(formula))


class ProverError(Exception):
    pass


@dataclass
class ProofSearchResult:
    status: str
    problem: Problem = None
    reason: str = None


@dataclass
class ProofCompletionResult:
    status: str
    proof: "_Proof" = None
    reason: str = None


class _ProofObject:
    count = 0

    def __init__(self):
        _ProofObject.count += 1
        self.id = _ProofObject.count

    def is_line(self):
        return isinstance(self, _Line)


@dataclass
class _Line(_ProofObject):
    formula: Formula
    rule: str
    citations: tuple

    def __post_init__(self):
        self.is_assumption = self.rule in {"PR", "AS"}
        self.is_eff_assumption = self.rule in {"PR", "AS", "☐E", "R4", "R5"}
        super().__init__()

    def copy(self):
        return _Line(self.formula, self.rule, self.citations)


@dataclass
class _Proof(_ProofObject):
    _seq: list[_ProofObject]
    goal: Formula

    def __post_init__(self):
        self._inherited_constants = frozenset()
        self.seq = self._seq
        super().__init__()

    @property
    def seq(self):
        return self._seq

    @seq.setter
    def seq(self, new_seq):
        self._seq = list(new_seq)
        self.init()

    def init(self):
        self._shared = False
        self.formulas = set()
        self.eff_assumptions = set()
        self.line_count = self.ip_count = 0
        self._reset_indexes()
        subproofs = []

        for obj in self.seq:
            if obj.is_line():
                self.formulas.add(obj.formula)
                if obj.is_eff_assumption:
                    self.eff_assumptions.add(obj.formula)
                self.line_count += 1
                self.ip_count += obj.rule == "IP"
            else:
                subproofs.append(obj)
                self.line_count += obj.line_count
                self.ip_count += obj.ip_count

        marker = BoxMarker()
        self.formulas.discard(marker)
        self.eff_assumptions.discard(marker)
        self._subproofs = tuple(subproofs)
        self._assumption_constants = set()

        for formula in self.eff_assumptions:
            self._assumption_constants.update(_constants(formula))
        self.used_constants = self._assumption_constants.union(
            _constants(self.goal), self._inherited_constants
        )

    def copy(self):
        return self.fork(self.goal)

    def __deepcopy__(self, memo):
        stack = [(self, False)]
        while stack:
            obj, children_copied = stack.pop()
            key = id(obj)

            if key in memo:
                continue
            if obj.is_line():
                memo[key] = copy(obj)
            elif children_copied:
                proof = copy(obj)
                proof.seq = [memo[id(child)] for child in obj.seq]
                memo[key] = proof
            else:
                stack.append((obj, True))
                stack.extend((child, False) for child in obj.seq)

        return memo[id(self)]

    def fork(self, goal, *objs):
        branch = copy(self)
        _ProofObject.__init__(branch)
        self._shared = branch._shared = True

        if goal != self.goal:
            branch.goal = goal
            branch.used_constants = self._assumption_constants.union(
                _constants(goal), self._inherited_constants
            )
        if objs:
            branch.add(*objs)
        return branch

    def _detach(self):
        if self._shared:
            self._seq = self.seq.copy()
            self.formulas = self.formulas.copy()
            self.eff_assumptions = self.eff_assumptions.copy()
            self._assumption_constants = self._assumption_constants.copy()
            self.used_constants = self.used_constants.copy()
            self._lines_by_type = self._lines_by_type.copy()

            if self._first_lines is not None:
                self._first_lines = self._first_lines.copy()
                self._first_negations = self._first_negations.copy()
                self._pending_implications = self._pending_implications.copy()
                self._ready_implications = self._ready_implications.copy()

            self._shared = False

    def inherit_constants(self, constants):
        self._inherited_constants = self._inherited_constants.union(constants)
        self.used_constants = self.used_constants.union(constants)

    def add(self, *objs):
        self._detach()
        for obj in objs:
            if obj.is_line():
                f = obj.formula
                if not isinstance(f, BoxMarker):
                    self.formulas.add(f)

                    if obj.is_eff_assumption:
                        self.eff_assumptions.add(f)
                        found = _constants(f)
                        self._assumption_constants.update(found)
                        self.used_constants.update(found)

                self.line_count += 1
                if obj.rule == "IP":
                    self.ip_count += 1
                if self._first_lines is not None:
                    self._index_line(len(self.seq), obj)
                for kind, lines in self._lines_by_type.items():
                    if isinstance(f, kind):
                        self._lines_by_type[kind] = (*lines, obj)

            else:
                self.line_count += obj.line_count
                self.ip_count += obj.ip_count
                self._subproofs += (obj,)
            self.seq.append(obj)

    def _reset_indexes(self):
        self._first_lines = self._first_negations = None
        self._pending_implications = self._ready_implications = None
        self._lines_by_type = {}

    def _index_line(self, position, line):
        f = line.formula
        if f not in self._first_lines:
            self._first_lines[f] = line
            for implication in self._pending_implications.pop(f, ()):
                insort(self._ready_implications, implication)

        if isinstance(f, Not):
            self._first_negations.setdefault(f.inner, (position, line))
        if isinstance(f, Imp):
            implication = (position, line)
            if f.left in self._first_lines:
                self._ready_implications.append(implication)
            else:
                pending = self._pending_implications.get(f.left, ())
                self._pending_implications[f.left] = (*pending, implication)

    def _index_lines(self):
        self._first_lines = {}
        self._first_negations = {}
        self._pending_implications = {}
        self._ready_implications = []

        for position, obj in enumerate(self.seq):
            if obj.is_line():
                self._index_line(position, obj)

    def first_line(self, formula):
        if self._first_lines is None:
            self._index_lines()
        return self._first_lines.get(formula)

    def first_negation(self, formula):
        if self._first_lines is None:
            self._index_lines()
        return self._first_negations.get(formula)

    def lines_of_type(self, kind):
        lines = self._lines_by_type.get(kind)
        if lines is None:
            lines = tuple(
                obj for obj in self.seq
                if obj.is_line() and isinstance(obj.formula, kind)
            )
            self._lines_by_type[kind] = lines
        return lines

    def ready_implications(self):
        if self._first_lines is None:
            self._index_lines()
        return self._ready_implications

    def id_to_obj(self):
        id_to_obj = {}
        for obj in self.seq:
            if obj.is_line():
                id_to_obj[obj.id] = obj
            else:
                id_to_obj.update(obj.id_to_obj())
        return id_to_obj

    def id_to_citers(self):
        id_to_citers = {}
        for obj in self.seq:
            if obj.is_line():
                for c in obj.citations:
                    citers = id_to_citers.setdefault(c, set())
                    citers.add(obj.id)
                id_to_citers[obj.id] = set()

            else:
                for k, v in obj.id_to_citers().items():
                    citers = id_to_citers.setdefault(k, set())
                    citers.update(v)
                id_to_citers[obj.id] = set()
        return id_to_citers

    def pop_reiteration(self, protected=()):
        end = self.seq[-1]
        if end.is_line() and end.rule == "R" and end.id not in protected:
            first = self.first_line(end.formula)
            self._detach()
            self.seq.pop()
            if first is end:
                self.init()
            else:
                self.line_count -= 1
                self._reset_indexes()
            return end.citations[0]
        return end.id

    def commit_best_branch(self, branches):
        if not branches:
            return False
        self.seq = min(branches, key=_Proof.score).seq
        return True

    def score(self):
        return self.line_count, self.ip_count

    def non_reiteration_count(self):
        return sum(
            obj.rule != "R"
            if obj.is_line() else obj.non_reiteration_count()
            for obj in self.seq
        )


class Eliminator:

    @staticmethod
    def elim(prover, reduce_equalities=False):
        while True:
            prover.check_timeout()

            if Eliminator.R(prover):
                return True
            if Eliminator.X(prover):
                return True
            if Eliminator.NotE(prover):
                continue
            if Eliminator.AndE(prover):
                continue
            if Eliminator.ImpE(prover):
                continue
            if Eliminator.IffE(prover):
                continue

            if prover.derived_rules:
                if Eliminator.DS(prover):
                    continue
                if Eliminator.MT(prover):
                    continue
                if not prover.intuitionistic and Eliminator.DNE(prover):
                    continue
                if Eliminator.DeM(prover):
                    continue

            if prover.first_order:
                if prover.derived_rules and Eliminator.CQ(prover):
                    continue
                if Eliminator.ForallE(prover):
                    continue
                if Eliminator.EqE(prover):
                    continue
                if reduce_equalities and Eliminator.EqE(prover, reduce=True):
                    continue

            if prover.modal:
                if prover.derived_rules and Eliminator.MC(prover):
                    continue
                if Eliminator.DefDia(prover):
                    continue
                if prover.reflexive and Eliminator.RT(prover):
                    continue

            if prover.first_order and prover.modal:
                ds = prover.domain_semantics
                if ds == "constant" and Eliminator.BF(prover):
                    continue
                if prover.derived_rules and Eliminator.CBF(prover):
                    continue
                if not prover.intuitionistic:
                    if Eliminator.ND(prover):
                        continue
                    if prover.derived_rules and Eliminator.NI(prover):
                        continue

            return False

    @staticmethod
    def strict_elim(prover, subproof):
        if prover.modal:
            Eliminator.BoxE(prover, subproof)
        if prover.transitive:
            Eliminator.R4(prover, subproof)
        if prover.s5:
            Eliminator.R5(prover, subproof)

    @staticmethod
    def R(prover):
        proof = prover.proof
        if proof.seq and (end := proof.seq[-1]).is_line():
            if end.formula == proof.goal and not end.is_assumption:
                return True

        obj = proof.first_line(proof.goal)
        if obj is not None:
            line = _Line(obj.formula, "R", (obj.id,))
            proof.add(line)
            return True
        return False

    @staticmethod
    def X(prover):
        proof = prover.proof
        for obj in proof.lines_of_type(Bot):
            line = _Line(proof.goal, "X", (obj.id,))
            proof.add(line)
            return True
        return False

    @staticmethod
    def NotE(prover):
        proof = prover.proof
        for obj in proof.lines_of_type(Not):
            obj2 = proof.first_line(obj.formula.inner)
            if obj2 is not None:
                line = _Line(Bot(), "¬E", (obj.id, obj2.id))
                proof.add(line)
                return True
        return False

    @staticmethod
    def AndE(prover):
        proof = prover.proof
        for obj in proof.lines_of_type(And):
            f = obj.formula
            for conjunct in (f.left, f.right):
                if conjunct not in proof.formulas:
                    line = _Line(conjunct, "∧E", (obj.id,))
                    proof.add(line)
                    return True
        return False

    @staticmethod
    def ImpE(prover):
        proof = prover.proof
        for _, obj in proof.ready_implications():
            f = obj.formula
            if f.right in proof.formulas:
                continue

            obj2 = proof.first_line(f.left)
            line = _Line(f.right, "→E", (obj.id, obj2.id))
            proof.add(line)
            return True
        return False

    @staticmethod
    def IffE(prover):
        proof = prover.proof
        for obj in proof.lines_of_type(Iff):
            f = obj.formula
            have_left = f.left in proof.formulas
            have_right = f.right in proof.formulas

            if have_left == have_right:
                continue
            source = f.left if have_left else f.right
            target = f.right if have_left else f.left
            obj2 = proof.first_line(source)

            if obj2 is not None:
                line = _Line(target, "↔E", (obj.id, obj2.id))
                proof.add(line)
                return True
        return False

    @staticmethod
    def DS(prover):
        proof = prover.proof
        for obj in proof.lines_of_type(Or):
            f = obj.formula
            if f.left in proof.formulas or f.right in proof.formulas:
                continue
            left = proof.first_negation(f.left)
            right = proof.first_negation(f.right)

            if left is None and right is None:
                continue
            if left is not None and (right is None or left[0] <= right[0]):
                obj2, conclusion = left[1], f.right
            else:
                obj2, conclusion = right[1], f.left

            proof.add(_Line(conclusion, "DS", (obj.id, obj2.id)))
            return True
        return False

    @staticmethod
    def MT(prover):
        proof = prover.proof
        for obj in proof.lines_of_type(Imp):
            f = obj.formula
            if Not(f.left) in proof.formulas:
                continue

            negation = proof.first_negation(f.right)
            if negation is not None:
                line = _Line(Not(f.left), "MT", (obj.id, negation[1].id))
                proof.add(line)
                return True
        return False

    @staticmethod
    def DNE(prover):
        proof = prover.proof
        for obj in proof.seq:
            if not (obj.is_line() and isinstance(f := obj.formula, Not) 
                    and isinstance(f.inner, Not)):
                continue

            if f.inner.inner not in proof.formulas:
                line = _Line(f.inner.inner, "DNE", (obj.id,))
                proof.add(line)
                return True
        return False

    @staticmethod
    def DeM(prover):
        proof = prover.proof
        for obj in proof.seq:
            if not obj.is_line():
                continue

            match obj.formula:
                case Not(Or(a, b)):
                    transformed = And(Not(a), Not(b))
                case And(Not(a), Not(b)):
                    transformed = Not(Or(a, b))
                case Not(And(a, b)) if not prover.intuitionistic:
                    transformed = Or(Not(a), Not(b))
                case Or(Not(a), Not(b)):
                    transformed = Not(And(a, b))
                case _:
                    continue

            if transformed not in proof.formulas:
                line = _Line(transformed, "DeM", (obj.id,))
                proof.add(line)
                return True
        return False

    @staticmethod
    def CQ(prover):
        proof = prover.proof
        for obj in proof.seq:
            if not obj.is_line():
                continue

            match obj.formula:
                case Forall(v, Not(b)):
                    transformed = Not(Exists(v, b))
                case Not(Exists(v, b)):
                    transformed = Forall(v, Not(b))
                case Exists(v, Not(b)):
                    transformed = Not(Forall(v, b))
                case Not(Forall(v, b)) if not prover.intuitionistic:
                    transformed = Exists(v, Not(b))
                case _:
                    continue

            if transformed not in proof.formulas:
                line = _Line(transformed, "CQ", (obj.id,))
                proof.add(line)
                return True
        return False

    @staticmethod
    def ForallE(prover):
        proof = prover.proof
        candidates = None
        for obj in proof.lines_of_type(Forall):
            f = obj.formula
            if candidates is None:
                candidates = _ground_terms(proof, prover._cache)

            for term in candidates:
                inner = prover._cache.instantiate(f, term)
                if inner not in proof.formulas:
                    line = _Line(inner, "∀E", (obj.id,))
                    proof.add(line)
                    return True
        return False

    @staticmethod
    def EqE(prover, reduce=False):
        proof = prover.proof
        goal = proof.goal
        if not reduce:
            if isinstance(goal, Bot):
                return False
            if isinstance(goal, Eq) and goal.left == goal.right:
                return False

        sources = proof.seq if reduce else proof.lines_of_type(type(goal))
        for eq, larger, smaller in _oriented_equalities(proof):
            for obj in sources:
                if not obj.is_line():
                    continue

                prover.check_timeout()
                terms = prover._cache.ground_terms(obj.formula)

                if reduce:
                    if larger not in terms:
                        continue
                    inner = sub_term(obj.formula, larger, lambda: smaller)
                    if isinstance(inner, Eq) and inner.left == inner.right:
                        continue
                    if inner in proof.formulas:
                        continue

                else:
                    if larger not in terms and smaller not in terms:
                        continue
                    schemas = prover.logic.EqE((eq, obj))
                    if not any(goal == schema for schema in schemas):
                        continue
                    inner = goal

                line = _Line(inner, "=E", (eq.id, obj.id))
                proof.add(line)
                return True
        return False

    @staticmethod
    def MC(prover):
        proof = prover.proof
        for obj in proof.seq:
            if not obj.is_line():
                continue

            match obj.formula:
                case Not(Box(b)):
                    transformed = Dia(Not(b))
                    if transformed != proof.goal:
                        continue
                case Dia(Not(b)):
                    transformed = Not(Box(b))
                case Not(Dia(b)):
                    transformed = Box(Not(b))
                case Box(Not(b)):
                    transformed = Not(Dia(b))
                case _:
                    continue

            if transformed not in proof.formulas:
                line = _Line(transformed, "MC", (obj.id,))
                proof.add(line)
                return True
        return False

    @staticmethod
    def DefDia(prover):
        proof = prover.proof
        for obj in proof.seq:
            if not (obj.is_line() and isinstance(f := obj.formula, Dia)):
                continue

            expanded = Not(Box(Not(f.inner)))
            if expanded not in proof.formulas:
                line = _Line(expanded, "Def◇", (obj.id,))
                proof.add(line)
                return True
        return False

    @staticmethod
    def RT(prover):
        proof = prover.proof
        for obj in proof.seq:
            if not (obj.is_line() and isinstance(f := obj.formula, Box)):
                continue

            if f.inner not in proof.formulas:
                line = _Line(f.inner, "RT", (obj.id,))
                proof.add(line)
                return True
        return False

    @staticmethod
    def BF(prover):
        proof = prover.proof
        for obj in proof.seq:
            if not (obj.is_line() and isinstance(f := obj.formula, Forall) 
                    and isinstance(f.inner, Box)):
                continue

            box_forall = Box(Forall(f.var, f.inner.inner))
            if box_forall not in proof.formulas:
                line = _Line(box_forall, "BF", (obj.id,))
                proof.add(line)
                return True
        return False

    @staticmethod
    def CBF(prover):
        proof = prover.proof
        for obj in proof.seq:
            if not (obj.is_line() and isinstance(f := obj.formula, Box) 
                    and isinstance(f.inner, Forall)):
                continue

            forall_box = Forall(f.inner.var, Box(f.inner.inner))
            if forall_box not in proof.formulas:
                line = _Line(forall_box, "CBF", (obj.id,))
                proof.add(line)
                return True
        return False

    @staticmethod
    def ND(prover):
        proof = prover.proof
        for obj in proof.lines_of_type(Not):
            if not isinstance(obj.formula.inner, Eq):
                continue
            box = Box(obj.formula)
            if box not in proof.formulas:
                proof.add(_Line(box, "ND", (obj.id,)))
                return True
        return False

    @staticmethod
    def NI(prover):
        proof = prover.proof
        for obj in proof.lines_of_type(Eq):
            box = Box(obj.formula)
            if box not in proof.formulas:
                proof.add(_Line(box, "NI", (obj.id,)))
                return True
        return False

    @staticmethod
    def BoxE(prover, subproof):
        proof = prover.proof
        for obj in proof.seq:
            if not (obj.is_line() and isinstance(f := obj.formula, Box)):
                continue

            if f.inner not in subproof.formulas:
                line = _Line(f.inner, "☐E", (obj.id,))
                subproof.add(line)

    @staticmethod
    def R4(prover, subproof):
        proof = prover.proof
        for obj in proof.seq:
            if not (obj.is_line() and isinstance(f := obj.formula, Box)):
                continue

            if f not in subproof.formulas:
                line = _Line(f, "R4", (obj.id,))
                subproof.add(line)

    @staticmethod
    def R5(prover, subproof):
        proof = prover.proof
        for obj in proof.seq:
            if not (obj.is_line() and isinstance(f := obj.formula, Not) 
                    and isinstance(f.inner, Box)):
                continue

            if f not in subproof.formulas:
                line = _Line(f, "R5", (obj.id,))
                subproof.add(line)

    @staticmethod
    def OrE(prover):
        proof = prover.proof
        goal = proof.goal
        branches = []

        for obj in proof.lines_of_type(Or):
            f = obj.formula
            if f.left in proof.formulas or f.right in proof.formulas:
                continue

            objs = []
            subproof1 = _find_subproof(proof.seq, f.left, goal)

            if subproof1 is None:
                assumption1 = _Line(f.left, "AS", ())
                subproof1 = proof.fork(goal, assumption1)
                p1 = prover.new(subproof1)
                if not p1.prove():
                    continue
                subproof1.seq = subproof1.seq[len(proof.seq):]
                objs.append(subproof1)

            seq = proof.seq + objs
            subproof2 = _find_subproof(seq, f.right, goal)

            if subproof2 is None:
                assumption2 = _Line(f.right, "AS", ())
                subproof2 = proof.fork(goal, *objs, assumption2)
                p2 = prover.new(subproof2, copy_seen=True)
                if not p2.prove():
                    continue
                subproof2.seq = subproof2.seq[len(seq):]
                objs.append(subproof2)

            line = _Line(goal, "∨E", (obj.id, subproof1.id, subproof2.id))
            objs.append(line)
            branch = proof.fork(goal, *objs)
            prover.add_branch(branches, branch)
            if not prover.exhaustive:
                break

        return proof.commit_best_branch(branches)

    @staticmethod
    def ExistsE(prover):
        proof = prover.proof
        goal = proof.goal
        branches = []

        for obj in proof.lines_of_type(Exists):
            f = obj.formula
            m = Metavar(is_ground_term)
            schema = sub_term(f.inner, f.var, lambda: m)

            matched = False
            for formula in proof.formulas:
                if formula == schema:
                    matched = True
                    break
                m.value = None

            if matched:
                continue

            inner = f.inner
            if f.var in free_vars(inner):
                c = _fresh_constant(proof, _constants(f))
                if c is None:
                    prover.note_limit("fresh_constants")
                    continue
                inner = sub_term(inner, f.var, lambda: c)
            subproof = _find_subproof(proof.seq, inner, goal)

            objs = []
            if subproof is None:
                assumption = _Line(inner, "AS", ())
                subproof = proof.fork(goal, assumption)
                p = prover.new(subproof)
                if not p.prove():
                    continue
                subproof.seq = subproof.seq[len(proof.seq):]
                objs.append(subproof)

            line = _Line(goal, "∃E", (obj.id, subproof.id))
            objs.append(line)
            branch = proof.fork(goal, *objs)
            prover.add_branch(branches, branch)
            break

        return proof.commit_best_branch(branches)

    @staticmethod
    def NotE_force(prover):
        proof = prover.proof
        negations = proof.lines_of_type(Not)
        if not negations:
            return False
        if prover._is_invalid(Bot()):
            return False

        branches = []
        for obj in negations:
            branch = proof.fork(obj.formula.inner)
            p = prover.new(branch)
            if not p.prove():
                continue

            branch.pop_reiteration(prover.protected)
            if branch.seq != proof.seq:
                prover.add_branch(branches, branch)
                if not prover.exhaustive:
                    break

        return proof.commit_best_branch(branches)

    @staticmethod
    def ImpE_force(prover):
        proof = prover.proof
        for obj in proof.lines_of_type(Imp):
            f = obj.formula
            if f.right in proof.formulas:
                continue

            if not prover._is_invalid(f.left):
                branch = proof.fork(f.left)
                p = prover.new(branch)
                if p.prove():
                    branch.pop_reiteration(prover.protected)
                    if branch.seq != proof.seq:
                        proof.seq = branch.seq
                        return True
        return False

    @staticmethod
    def IffE_force(prover):
        proof = prover.proof
        for obj in proof.lines_of_type(Iff):
            f = obj.formula
            if f.left in proof.formulas or f.right in proof.formulas:
                continue

            if prover._is_invalid(f.left):
                continue

            branches = []
            for formula in (f.left, f.right):
                branch = proof.fork(formula)
                p = prover.new(branch, copy_seen=True)
                if not p.prove():
                    continue

                branch.pop_reiteration(prover.protected)
                if branch.seq != proof.seq:
                    prover.add_branch(branches, branch)
                    # FIX: consider always breaking
                    if not prover.exhaustive:
                        break

            if proof.commit_best_branch(branches):
                return True
        return False

    @staticmethod
    def EqE_force(prover):
        proof = prover.proof
        if not proof.lines_of_type(Eq):
            return False
        goal = proof.goal
        terms = prover._cache.ground_terms(goal)

        for eq, larger, smaller in _oriented_equalities(proof):
            if larger not in terms:
                continue
            inner = sub_term(goal, larger, lambda: smaller)
            branch = proof.fork(inner)
            p = prover.new(branch, copy_seen=True)

            if p.prove():
                source = branch.pop_reiteration(prover.protected)
                branch.add(_Line(goal, "=E", (eq.id, source)))
                proof.seq = branch.seq
                return True
        return False


def _run_steps(steps):
    stack = [steps]
    result = None
    while stack:
        try:
            child = stack[-1].send(result)
        except StopIteration as done:
            stack.pop()
            result = done.value
        else:
            stack.append(child._attempt())
            result = None
    return result


class Introducer:

    @staticmethod
    def intro(prover):
        return _run_steps(Introducer._intro(prover))

    @staticmethod
    def _intro(prover):
        match prover.proof.goal:
            case Not():
                return (yield from Introducer._not_i(prover))
            case And():
                return (yield from Introducer._and_i(prover))
            case Or():
                return Introducer.OrI(prover)
            case Imp():
                return (yield from Introducer._imp_i(prover))
            case Iff():
                return (yield from Introducer._iff_i(prover))
            case Forall():
                return (yield from Introducer._forall_i(prover))
            case Exists():
                return Introducer.ExistsI(prover)
            case Eq():
                return Introducer.EqI(prover)
            case Box():
                return (yield from Introducer._box_i(prover))
            case Dia():
                return (yield from Introducer._def_dia(prover))
        return False

    @staticmethod
    def EqI(prover):
        proof = prover.proof
        goal = proof.goal
        if goal.left != goal.right or not is_ground_term(goal.left):
            return False
        proof.add(_Line(goal, "=I", ()))
        return True

    @staticmethod
    def NotI(prover):
        return _run_steps(Introducer._not_i(prover))

    @staticmethod
    def _not_i(prover):
        proof = prover.proof
        inner = proof.goal.inner
        subproof = _find_subproof(proof.seq, inner, Bot())
        found = subproof is not None

        if not found:
            if inner in proof.formulas:
                return False

            # ds, es = prover.domain_semantics, prover.equality_semantics
            # result = check_validity(
            #     prover.logic, proof.eff_assumptions, inner, ds, es
            # )
            # if result.status == "valid":
            #     return False

            assumption = _Line(inner, "AS", ())
            subproof = proof.fork(Bot(), assumption)
            p = prover.new(subproof, ip=False, structural=True)
            if not (yield p):
                return False
            subproof.seq = subproof.seq[len(proof.seq):]

        line = _Line(proof.goal, "¬I", (subproof.id,))
        objs = (line,) if found else (subproof, line)
        proof.add(*objs)
        return True

    @staticmethod
    def AndI(prover):
        return _run_steps(Introducer._and_i(prover))

    @staticmethod
    def _and_i(prover):
        proof = prover.proof
        left, right = proof.goal.left, proof.goal.right
        branches = []

        for conjunct1, conjunct2 in [(left, right), (right, left)]:
            branch1 = proof.fork(conjunct1)
            p1 = prover.new(branch1, copy_seen=True, structural=True)
            if not (yield p1):
                continue
            conjunct1_id = branch1.pop_reiteration(prover.protected)

            branch2 = branch1.fork(conjunct2)
            p2 = prover.new(branch2, structural=True)
            if not (yield p2):
                continue
            conjunct2_id = branch2.pop_reiteration(prover.protected)

            line = _Line(proof.goal, "∧I", (conjunct1_id, conjunct2_id))
            branch2.add(line)
            prover.add_branch(branches, branch2)
            if not prover.exhaustive:
                break

        return proof.commit_best_branch(branches)

    @staticmethod
    def OrI(prover):
        proof = prover.proof
        left, right = proof.goal.left, proof.goal.right
        branches = []

        # For efficiency
        for obj in proof.seq:
            if obj.is_line() and obj.formula in (left, right):
                line = _Line(proof.goal, "∨I", (obj.id,))
                proof.add(line)
                return True

        for disjunct in (left, right):
            if not prover._is_invalid(disjunct):
                branch = proof.fork(disjunct)
                p = prover.new(branch)
                if not p.prove():
                    continue

                disjunct_id = branch.pop_reiteration(prover.protected)
                line = _Line(proof.goal, "∨I", (disjunct_id,))
                branch.add(line)
                prover.add_branch(branches, branch)
                if not prover.exhaustive:
                    break

        return proof.commit_best_branch(branches)

    @staticmethod
    def ImpI(prover):
        return _run_steps(Introducer._imp_i(prover))

    @staticmethod
    def _imp_i(prover):
        proof = prover.proof
        left, right = proof.goal.left, proof.goal.right
        subproof = _find_subproof(proof.seq, left, right)
        found = subproof is not None

        if not found:
            assumption = _Line(left, "AS", ())
            subproof = proof.fork(right, assumption)
            p = prover.new(subproof, copy_seen=True, structural=True)
            if not (yield p):
                return False
            subproof.seq = subproof.seq[len(proof.seq):]

        line = _Line(proof.goal, "→I", (subproof.id,))
        objs = (line,) if found else (subproof, line)
        proof.add(*objs)
        return True

    @staticmethod
    def IffI(prover):
        return _run_steps(Introducer._iff_i(prover))

    @staticmethod
    def _iff_i(prover):
        proof = prover.proof
        left, right = proof.goal.left, proof.goal.right

        objs = []
        subproof1 = _find_subproof(proof.seq, left, right)

        if subproof1 is None:
            assumption1 = _Line(left, "AS", ())
            subproof1 = proof.fork(right, assumption1)
            p1 = prover.new(subproof1, structural=True)
            if not (yield p1):
                return False
            subproof1.seq = subproof1.seq[len(proof.seq):]
            objs.append(subproof1)

        seq = proof.seq + objs
        subproof2 = _find_subproof(seq, right, left)

        if subproof2 is None:
            assumption2 = _Line(right, "AS", ())
            subproof2 = proof.fork(left, *objs, assumption2)
            p2 = prover.new(subproof2, structural=True)
            if not (yield p2):
                return False
            subproof2.seq = subproof2.seq[len(seq):]
            objs.append(subproof2)

        line = _Line(proof.goal, "↔I", (subproof1.id, subproof2.id))
        objs.append(line)
        proof.add(*objs)
        return True

    @staticmethod
    def ForallI(prover):
        return _run_steps(Introducer._forall_i(prover))

    @staticmethod
    def _forall_i(prover):
        proof = prover.proof
        c = _fresh_constant(proof)
        if c is None:
            prover.note_limit("fresh_constants")
            return False

        inner = sub_term(proof.goal.inner, proof.goal.var, lambda: c)
        branch = proof.fork(inner)
        p = prover.new(branch, structural=True)
        if not (yield p):
            return False

        inner_id = branch.pop_reiteration(prover.protected)
        line = _Line(proof.goal, "∀I", (inner_id,))
        branch.add(line)
        proof.seq = branch.seq
        return True

    @staticmethod
    def ExistsI(prover):
        proof = prover.proof
        branches = []

        exists, m = proof.goal, Metavar(is_ground_term)
        schema = sub_term(exists.inner, exists.var, lambda: m)

        for obj in proof.seq:
            if obj.is_line() and obj.formula == schema:
                line = _Line(exists, "∃I", (obj.id,))
                proof.add(line)
                return True
            m.value = None

        if prover.try_exists_elim():
            return True
        instances = (
            sub_term(exists.inner, exists.var, lambda: t)
            for t in _ground_terms(proof, prover._cache)
        )

        if not prover.exhaustive and isinstance(exists.inner, And):
            def supported(formula):
                left_supported = formula.left in proof.formulas
                right_supported = formula.right in proof.formulas
                return left_supported + right_supported
            instances = sorted(instances, key=supported, reverse=True)

        for inner in instances:
            branch = proof.fork(inner)
            p = prover.new(branch)
            if not p.prove():
                continue

            inner_id = branch.pop_reiteration(prover.protected)
            line = _Line(exists, "∃I", (inner_id,))
            branch.add(line)
            prover.add_branch(branches, branch)
            # if not prover.exhaustive:  # FIX: break?
            break

        return proof.commit_best_branch(branches)

    @staticmethod
    def BoxI(prover):
        return _run_steps(Introducer._box_i(prover))

    @staticmethod
    def _box_i(prover):
        proof = prover.proof
        subproof = _find_subproof(proof.seq, BoxMarker(), proof.goal.inner)
        found = subproof is not None

        if not found:
            assumption = _Line(BoxMarker(), "AS", ())
            subproof = _Proof([assumption], proof.goal.inner)
            subproof.inherit_constants(proof.used_constants)
            Eliminator.strict_elim(prover, subproof)
            p = prover.new(subproof, ip=True, structural=True)  # FIX: copy?

            if not (yield p):
                if prover.intuitionistic:
                    return False
                if prover.s5 and (yield from Introducer._box_i_r5(prover)):
                    return True
                if prover.first_order and prover.domain_semantics == "constant":
                    return (yield from Introducer._box_i_barcan(prover))
                return False

        line = _Line(proof.goal, "☐I", (subproof.id,))
        objs = (line,) if found else (subproof, line)
        proof.add(*objs)
        return True

    @staticmethod
    def _box_i_r5(prover):
        proof = prover.proof
        inner = proof.goal.inner
        while isinstance(inner, Box):
            inner = inner.inner

        match inner:
            case Dia(formula):
                needed = Not(Box(Not(formula)))
            case Not(Box(Not())):
                needed = inner
            case _:
                return False

        if needed in proof.formulas:
            return False

        branch = proof.fork(needed)
        p = prover.new(branch, ip=False, copy_seen=True)
        if not (yield p):
            return False
        branch.pop_reiteration(prover.protected)

        branch = branch.fork(proof.goal)
        p = prover.new(branch, copy_seen=True, structural=True)
        if not (yield from Introducer._box_i(p)):
            return False
        proof.seq = branch.seq
        return True

    @staticmethod
    def _box_i_barcan(prover):
        proof = prover.proof
        match proof.goal.inner:
            case Forall() as universal:
                pass
            case Not(Exists(var, inner)) if prover.derived_rules:
                universal = Forall(var, Not(inner))
            case _:
                return False

        box = Box(universal)
        if box in proof.formulas:
            return False

        needed = Forall(universal.var, Box(universal.inner))
        branch = proof.fork(needed)
        p = prover.new(branch, copy_seen=True)
        if not (yield p):
            return False
        needed_id = branch.pop_reiteration(prover.protected)
        branch.add(_Line(box, "BF", (needed_id,)))

        if box != proof.goal:
            branch = branch.fork(proof.goal)
            p = prover.new(branch, copy_seen=True, structural=True)
            if not (yield from Introducer._box_i(p)):
                return False
        proof.seq = branch.seq
        return True

    @staticmethod
    def DefDia(prover):
        return _run_steps(Introducer._def_dia(prover))

    @staticmethod
    def _def_dia(prover):
        proof = prover.proof
        expanded = Not(Box(Not(proof.goal.inner)))
        branch = proof.fork(expanded)
        p = prover.new(branch, ip=False, copy_seen=True, structural=True)
        if not (yield p):
            return False

        expanded_id = branch.pop_reiteration(prover.protected)
        line = _Line(proof.goal, "Def◇", (expanded_id,))
        branch.add(line)
        proof.seq = branch.seq
        return True

    @staticmethod
    def IP(prover, best_score=None):
        proof = prover.proof
        not_goal = Not(proof.goal)
        subproof = _find_subproof(proof.seq, not_goal, Bot())
        found = subproof is not None

        if not found:
            if not_goal in proof.formulas:
                return False

            # ds, es = prover.domain_semantics, prover.equality_semantics
            # result = check_validity(
            #     prover.logic, proof.eff_assumptions, not_goal, ds, es
            # )
            # if result.status == "valid":
            #     return False

            assumption = _Line(not_goal, "AS", ())
            subproof = proof.fork(Bot(), assumption)
            line_limit = None
            if best_score is not None:
                best_lines, best_ip = best_score
                line_limit = best_lines - 1
                if proof.ip_count + 1 >= best_ip:
                    line_limit -= 1

            copy_seen = line_limit is not None
            p = prover.new(
                subproof, ip=False, copy_seen=copy_seen, line_limit=line_limit
            )
            if not p.prove():
                return False
            subproof.seq = subproof.seq[len(proof.seq):]

        line = _Line(proof.goal, "IP", (subproof.id,))
        objs = (line,) if found else (subproof, line)
        proof.add(*objs)
        return True


class _SearchCache:

    def __init__(self):
        self.resource_limit = None

    @cached_property
    def validity_session(self):
        return _ValiditySession()

    @cached_property
    def valid_queries(self):
        return set()

    @cached_property
    def ground_terms(self):
        return lru_cache(maxsize=_SEARCH_CACHE_SIZE)(ground_terms)

    @cached_property
    def instantiate(self):
        @lru_cache(maxsize=_SEARCH_CACHE_SIZE)
        def instantiate(formula, term):
            return sub_term(formula.inner, formula.var, lambda: term)
        return instantiate

    @cached_property
    def frontier_terms(self):
        terms, instantiate = self.ground_terms, self.instantiate

        @lru_cache(maxsize=_SEARCH_CACHE_SIZE)
        def frontier_terms(formula, term):
            return terms(instantiate(formula, term))
        return frontier_terms


class Prover:

    def __init__(
        self,
        logic,
        proof,
        domain_semantics=None,
        equality_semantics=None,
        derived_rules=True,
        ip=None,
        exhaustive=True,
        seen=None,
        deadline=None,
        protected=(),
        _cache=None,
        _speculative_depth=0,
        _root_candidates=None,
        _line_limit=None
    ):
        self.logic = logic
        self.intuitionistic = intuitionistic(logic)
        self.first_order = first_order(logic)
        self.modal = modal(logic)
        self.reflexive = reflexive(logic)
        self.transitive = transitive(logic)
        self.s5 = s5(logic)

        self.proof = proof
        self.domain_semantics, self.equality_semantics = resolve_semantics(
            logic, domain_semantics, equality_semantics
        )

        self.derived_rules = derived_rules
        self.ip = not self.intuitionistic if ip is None else ip
        self.exhaustive = exhaustive
        self.seen = {} if seen is None else seen
        self.deadline = deadline
        self.protected = protected
        self._cache = _SearchCache() if _cache is None else _cache
        self._speculative_depth = _speculative_depth
        self._root_candidates = _root_candidates
        self._line_limit = _line_limit

    def prove(self):
        return _run_steps(self._attempt())

    def _attempt(self):
        self.check_timeout()
        if self._speculative_depth >= _MAX_SPECULATIVE_DEPTH:
            self.note_limit("depth_limit")
            return False

        try:
            proved = yield from self._prove()
            if proved and self._line_limit is not None:
                return self.within_line_limit()
            return proved
        except RecursionError:
            self.note_limit("depth_limit")
            return False

    def _prove(self):
        if Eliminator.elim(self):
            return True
        if self._line_limit is not None and not self.within_line_limit():
            return False
        if not self.enter_state():
            return False

        goal = self.proof.goal
        witness_first = isinstance(goal, (Bot, Exists))
        if self.first_order and isinstance(goal, Bot) and self.try_exists_elim():
            return True
        if (yield from Introducer._intro(self)):
            return True

        if self.first_order and Eliminator.EqE(self, reduce=True):
            if Eliminator.elim(self, reduce_equalities=True):
                return True
            return (yield from self._prove())

        strategies = (
            lambda p: Eliminator.NotE_force(p) and p.prove(),
            lambda p: Eliminator.ImpE_force(p) and p.prove(),
            lambda p: Eliminator.IffE_force(p) and p.prove(),
            lambda p: p.first_order and Eliminator.EqE_force(p),
            lambda p: p.first_order and not witness_first and Eliminator.ExistsE(p),
            lambda p: Eliminator.OrE(p),
        )

        branches = []
        for strategy in strategies:
            p = self.new()
            if strategy(p):
                self.add_branch(branches, p.proof)
                if not p.exhaustive:
                    break

        if self.ip and (self.exhaustive or not branches):
            p = self.new()
            best_score = min((b.score() for b in branches), default=None)
            if Introducer.IP(p, best_score):
                self.add_branch(branches, p.proof)

        return self.proof.commit_best_branch(branches)

    def within_line_limit(self):
        limit = self._line_limit
        if limit is None or self.proof.line_count <= limit:
            return True
        return self.proof.non_reiteration_count() <= limit

    def try_exists_elim(self):
        if not self.first_order or not self.proof.lines_of_type(Exists):
            return False
        branch = self.new(copy_seen=True)
        if not Eliminator.ExistsE(branch):
            return False
        self.proof.seq = branch.proof.seq
        return True

    def add_branch(self, branches, branch):
        branches.append(branch)
        if self._root_candidates is not None:
            end = branch.seq[-1]
            if end.is_line() and end.formula == self.proof.goal:
                self._root_candidates.append(branch.copy())

    def note_limit(self, reason):
        if self._cache.resource_limit is None:
            self._cache.resource_limit = reason

    def new(
        self, proof=None, ip=None, copy_seen=False, *,
        line_limit=None, structural=False
    ):
        proof = self.proof.copy() if proof is None else proof
        ip = self.ip if ip is None else ip
        seen = self.seen.copy() if copy_seen else self.seen

        if line_limit is None:
            line_limit = self._line_limit
        elif self._line_limit is not None:
            line_limit = min(line_limit, self._line_limit)

        speculative_depth = self._speculative_depth
        if not structural:
            speculative_depth += 1

        return Prover(
            self.logic,
            proof,
            self.domain_semantics,
            self.equality_semantics,
            self.derived_rules,
            ip,
            self.exhaustive,
            seen,
            self.deadline,
            self.protected,
            _cache=self._cache,
            _speculative_depth=speculative_depth,
            _line_limit=line_limit
        )

    def _is_invalid(self, goal):
        assumptions = self.proof.eff_assumptions
        ds, es = self.domain_semantics, self.equality_semantics
        query = (self.logic, frozenset(assumptions), goal, ds, es)
        valid_queries = self._cache.valid_queries
        if query in valid_queries:
            return False

        result = check_validity(
            self.logic, assumptions, goal, ds, es,
            _session=self._cache.validity_session, _deadline=self.deadline
        )

        if result.status == "valid":
            if len(valid_queries) >= _SEARCH_CACHE_SIZE:
                valid_queries.clear()
            valid_queries.add(query)
        return result.status == "invalid"

    def check_timeout(self):
        if self.deadline is not None and time.monotonic() > self.deadline:
            raise TimeoutError()

    def enter_state(self):
        proof = self.proof
        state = (frozenset(proof.formulas), proof.goal)
        cost = proof.score()

        if self.first_order or self.modal:
            subproofs = frozenset(
                (p.seq[0].formula, p.seq[-1].formula)
                for p in proof._subproofs
                if len(p.seq) > 1 and p.seq[-1].is_line()
            )
            state += (
                frozenset(proof.eff_assumptions),
                frozenset(proof.used_constants),
                subproofs,
                self.ip
            )

        old_cost = self.seen.get(state)
        if old_cost is None or cost < old_cost:
            self.seen[state] = cost
            return True
        return False


class Processor:

    @staticmethod
    def process(proof, target, logic, premise_count):
        Processor.clean(proof)

        premises = proof.seq[:premise_count]
        id_to_idx = {line.id: idx for idx, line in enumerate(premises, 1)}
        Processor.translate(proof.seq[premise_count:], target, logic, id_to_idx)

    @staticmethod
    def clean(proof, protected=()):
        Processor.remove_uncited(proof, proof.id_to_citers(), protected)
        id_to_obj, id_to_citers = proof.id_to_obj(), proof.id_to_citers()
        Processor.replace_reiterations(
            proof, id_to_obj, id_to_citers, {}, protected
        )

    @staticmethod
    def remove_uncited(proof, id_to_citers, protected=()):
        while True:
            seq, n = [], len(proof.seq)
            for idx, obj in enumerate(proof.seq):

                if not obj.is_line():
                    if obj.id in protected or id_to_citers[obj.id]:
                        Processor.remove_uncited(obj, id_to_citers, protected)
                        seq.append(obj)
                    continue
                if obj.id in protected or obj.is_assumption or idx == n - 1:
                    seq.append(obj)
                    continue
                if id_to_citers[obj.id]:
                    seq.append(obj)

            proof.seq = seq
            if len(seq) == n:
                break
            id_to_citers = proof.id_to_citers()

    @staticmethod
    def replace_reiterations(
        proof,
        id_to_obj,
        id_to_citers,
        replace,
        protected=()
    ):
        seq, n = [], len(proof.seq)
        for idx, obj in enumerate(proof.seq):

            if not obj.is_line():
                Processor.replace_reiterations(
                    obj, id_to_obj, id_to_citers, replace, protected
                )
                seq.append(obj)
                continue

            if obj.id in protected:
                seq.append(obj)
                continue

            line = replace.get(obj.id)
            if line is not None:
                replacement = line.copy()
                replacement.id = obj.id
                seq.append(replacement)
                continue
            if obj.is_assumption or idx == n - 1:
                seq.append(obj)
                continue

            citers = id_to_citers[obj.id]
            if not all(
                c not in protected and id_to_obj[c].rule == "R"
                for c in citers
            ):
                seq.append(obj)
                continue
            for c in citers:
                replace[c] = obj

        proof.seq = seq

    @staticmethod
    def translate(seq, target, logic, id_to_idx):
        while target.seq and target.seq[-1].is_subproof():
            target = target.seq[-1]

        stack = [(target, iter(seq), None)]
        while stack:
            target, objects, subproof_id = stack[-1]
            obj = next(objects, None)

            if obj is None:
                stack.pop()
                if subproof_id is not None:
                    id_to_idx[subproof_id] = target.idx
                continue

            if obj.is_line():
                rule = getattr(Rules, obj.rule, None)
                if rule is None:
                    func_name = Rules.rules[obj.rule]
                    rule = Rule(obj.rule, getattr(logic, func_name))

                citations = tuple(id_to_idx[c] for c in obj.citations)
                j = Justification(rule, citations)
                target._add_line_current(obj.formula, j)
                id_to_idx[obj.id] = target.seq[-1].idx
                continue

            assumption = obj.seq[0]
            target._begin_subproof_current(assumption.formula)
            subproof = target.seq[-1]
            id_to_idx[assumption.id] = subproof.seq[0].idx
            stack.append((subproof, iter(obj.seq[1:]), obj.id))


def _find_subproof(seq, assumption, conclusion):
    for obj in seq:
        if obj.is_line() or len(obj.seq) == 1:
            continue
        start, end = obj.seq[0], obj.seq[-1]
        if not end.is_line():
            continue
        if start.formula == assumption and end.formula == conclusion:
            return obj
    return None


def _oriented_equalities(proof):
    def order(term):
        return len(str(term)), repr(term)

    equalities = []
    for obj in proof.lines_of_type(Eq):
        left, right = obj.formula.left, obj.formula.right
        if left == right or not (is_ground_term(left) and is_ground_term(right)):
            continue
        smaller, larger = sorted((left, right), key=order)
        equalities.append((obj, larger, smaller))
    # Reducing to smaller terms prevents growth from identities such as a = f(a)
    return sorted(equalities, key=lambda eq: order(eq[2]))


def _ground_terms(proof, cache=None):
    cache = _SearchCache() if cache is None else cache
    ground_terms, frontier_terms = cache.ground_terms, cache.frontier_terms
    goal_terms = ground_terms(proof.goal)
    assumption_terms = set()

    for formula in proof.eff_assumptions:
        assumption_terms.update(ground_terms(formula))

    seed = goal_terms.union(assumption_terms)
    if not seed:
        seed = {Func("a", ())}

    frontier = set()
    for obj in proof.lines_of_type(Forall):
        for term in seed:
            frontier.update(frontier_terms(obj.formula, term))

    result, seen = [], set()
    for group in (goal_terms, assumption_terms, seed, frontier):
        for term in sorted(group, key=lambda t: (len(s := str(t)), s)):
            if term not in seen:
                result.append(term)
                seen.add(term)

    return result


def _fresh_constant(proof, excluded=()):
    used = proof.used_constants
    if excluded:
        used = used.union(excluded)

    for obj in proof.seq:
        if not (obj.is_line() and not obj.is_eff_assumption):
            continue
        for c in sorted(constants(obj.formula), key=str):
            if c not in used:
                return c

    for name in Func.names:
        c = Func(name, ())
        if c not in used:
            return c
    return None


def _search(
    logic,
    proof,
    domain_semantics,
    equality_semantics,
    derived_rules,
    exhaustive,
    timeout,
    protected=(),
    root_candidates=None
):
    deadline = None
    if timeout is not None:
        deadline = time.monotonic() + timeout / 1000

    p = Prover(
        logic,
        proof,
        domain_semantics,
        equality_semantics,
        derived_rules,
        exhaustive=exhaustive,
        deadline=deadline,
        protected=protected,
        _root_candidates=root_candidates
    )

    try:
        proved = p.prove()
    except TimeoutError:
        return ProofCompletionResult("timeout", reason="deadline")
    except RecursionError:
        return ProofCompletionResult("failure", reason="depth_limit")
    except Exception:
        return ProofCompletionResult("failure")

    if not proved:
        return ProofCompletionResult("failure", reason=p._cache.resource_limit)
    return ProofCompletionResult("success", proof)


def _recover_candidate(candidates, check):
    for candidate in sorted(candidates, key=_Proof.score):
        try:
            result = check(deepcopy(candidate))
        except (
            InferenceError,
            ProofEditError,
            KeyError,
            IndexError,
            RecursionError
        ):
            continue
        if result is not None:
            return result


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
    # Preserve the input proof and its existing objects
    try:
        proof = deepcopy(proof)
        protected = frozenset(proof.id_to_citers())
    except RecursionError:
        return ProofCompletionResult("failure", reason="depth_limit")

    candidates = None
    if _validate_candidate is not None and exhaustive and timeout is not None:
        candidates = []

    result = _search(
        logic,
        proof,
        domain_semantics,
        equality_semantics,
        derived_rules,
        exhaustive,
        timeout,
        protected,
        root_candidates=candidates
    )

    if result.status == "success":
        try:
            Processor.clean(proof, protected)
        except RecursionError:
            return ProofCompletionResult("failure", reason="depth_limit")

    elif result.status == "timeout" and candidates:
        def checked_completion(candidate):
            Processor.clean(candidate, protected)
            if _validate_candidate(candidate):
                return candidate

        candidate = _recover_candidate(candidates, checked_completion)
        if candidate is not None:
            return ProofCompletionResult("success", candidate, result.reason)
    return result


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
    seq = [_Line(p, "PR", ()) for p in premises]
    try:
        proof = _Proof(seq, conclusion)
    except RecursionError:
        return ProofSearchResult("failure", reason="depth_limit")
    candidates = [] if exhaustive and timeout is not None else None

    result = _search(
        logic,
        proof,
        domain_semantics,
        equality_semantics,
        derived_rules,
        exhaustive,
        timeout,
        root_candidates=candidates
    )

    def checked_problem(candidate):
        problem = Problem(
            logic,
            premises,
            conclusion,
            domain_semantics,
            equality_semantics,
            derived_rules
        )
        Processor.process(candidate, problem.proof, logic, len(premises))
        if not problem.errors() and problem.conclusion_reached():
            return problem

    if result.status == "timeout" and candidates:
        problem = _recover_candidate(candidates, checked_problem)
        if problem is not None:
            return ProofSearchResult("success", problem, result.reason)
    if result.status != "success":
        return ProofSearchResult(result.status, reason=result.reason)

    try:
        problem = checked_problem(result.proof)
    except RecursionError:
        return ProofSearchResult("failure", reason="depth_limit")
    if problem is None:
        return ProofSearchResult("failure")
    return ProofSearchResult("success", problem)
