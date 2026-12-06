# forall x: Calgary proof benchmark

This compares generated proofs with official solutions to
[*forall x: Calgary*](https://forallx.openlogicproject.org/). It uses the
Fall 2025 text with official corrections through October 22, 2026, pinned to
[commit bb86fe9](https://github.com/rzach/forallx-yyc/tree/bb86fe926ec3cd5d64255070c8f92ace8bf5cb7d).
This revision includes post-release corrections; it is not a release tag.

## Corpus

The benchmark contains 112 problems with 113 checked reference proofs:
44 TFL, 51 FOL, 10 K, 2 T, 3 S4, and 2 S5. One problem has two official proofs.
The shortest reference is selected, breaking ties by maximum subproof depth.
Only problems with a checked official reference enter the run. Identity was
outside the scope of the original run. C++ runs use the same 112 problems.

`problems.json` contains the paired corpus. `coverage.json` accounts for all
137 displayed derivations: four deliberately incorrect examples, two incomplete
metatheoretic sketches, and 11 unresolved references are excluded. Another 11
checked references involve identity and are retained only in the inventory.
Identity entries carry an `unsupported_features` field, including those that
also have unresolved reference errors. The manual's substitution instructions
for Celerant, Darii, Celaront, and Darapti supply four
additional references. Exercise groups 20D, 21B, 22A, 22B, and 36G have no complete
formal references and remain outside the benchmark.

Printed arguments and equivalence formulas determine the problems. For exercises
presented as proofs to annotate or rule schemes, the displayed proof defines the
premises and conclusion. Each available equivalence direction is a separate case.
Case IDs identify instances within an exercise group, not printed item numbers.
References retain their source locations and raw LaTeX. Notation and citation
order are normalized; formulas and proof steps are not repaired locally.

Unresolved references are retained in the coverage inventory with diagnostics:

| Case ID | Reason |
| --- | --- |
| `36D:4` | Felapton drops a negation in its final conclusion |
| `38B:3`, `38C:1`, `39C:3` | Undefined citations |
| `38C:10` | Conditional elimination is used to discharge a subproof |
| `39A:5` | Equality elimination cites a double-negated equality |
| `39A:9`, `39C:1` | Malformed formulas |
| `39D:1` | DS uses a shortcut beyond the textbook's displayed rule |
| `43C:1` | Modus tollens cites the wrong lines |
| `43F:2` | Missing justification |

`source.json` records the revision and checksums. The source clone is kept in
`benchmark_data/forallx`, outside the benchmark package.

## Run

From the repository root, with the package installed (`python -m pip install -e .`):

```sh
python -m benchmarks.forallx.run setup
python -m benchmarks.forallx.run audit-corpus --source-dir benchmark_data/forallx
python -m benchmarks.forallx.run run
```

For C++ runs, install both packages with `python -m pip install . ./native` and
run `python -m benchmarks.forallx.run run --backend cpp`. This saves
`results/local/forallx-cpp-5s.jsonl` and its sidecars. The metadata records the
backend and identifies the compiled extension used for the run.

Use AC power for timing measurements. Defaults match Crotts-Tate: derived rules
enabled, exhaustive search followed by fast search after failure or timeout,
5 seconds per stage, and a 12-second process watchdog. `--case-id` selects a case;
`--start` and `--end` select corpus indices. Completed cases are saved immediately.
Repeating the command resumes a run when its code, inputs, and settings match.
Use `--no-resume` to restart a local run.

Audit the results and export the comparison:

```sh
python -m benchmarks.forallx.run audit benchmarks/forallx/results/local/forallx-5s.jsonl
python -m benchmarks.forallx.run report benchmarks/forallx/results/local/forallx-5s.jsonl --csv benchmarks/forallx/results/local/comparison.csv
```

Results have `.metadata.json`, `.inputs.json`, and `.summary.json` sidecars with
the same filename stem. New runs go into ignored `results/local/`; recorded
results in `results/` have checksums and are protected against replacement.
CSV exports are generated on request and are not committed. To reproduce the
corpus in a separate directory and run the tests:

```sh
python -m benchmarks.forallx.run import --output-dir .build/forallx-import
python -m unittest discover -s benchmarks -t .
```

## Metrics

Proof length includes premises and subproof assumptions, matching Crotts-Tate.
Generated lines exclude premises. Maximum subproof depth starts at zero; ordinary
and modal subproofs each add one level. Subproof counts, assumptions, and distinct
rules are also recorded; distinct rules exclude `PR` and `AS`.

Comparisons use successful generated proofs paired with their selected official
references. Reports give the mean differences and counts of lower, equal, or
higher values, plus the median line ratio. Differences are generated minus
official. Unsuccessful cases stay in the success-rate denominator and contribute
no proof-size measurements.
A `failure` means search did not return a proof; it may include an exception
handled inside the generator and does not establish unprovability.

Search uses the full enabled rule set throughout the suite, regardless of
chapter-specific exercise instructions. Proof-size comparisons use that
configuration. Timings cover input parsing and generation with internal checks;
they exclude worker startup and result serialization.

## Results

### Python run

The recorded run uses ND-Prover 3.2.0, Python 3.14.2, and cvc5 1.3.4 with the
default staged search and derived rules enabled. All 110 successful proofs pass
the audit. The two failures are `forallx:36B:1` and `forallx:38C:12`; neither
reaches its time limit. There are no input errors or final timeouts.

| Subset | Solved | Mean lines, generated / official | Mean maximum depth, generated / official |
| --- | ---: | ---: | ---: |
| All | 110 / 112 | 7.99 / 8.78 | 1.05 / 1.24 |
| TFL | 44 / 44 | 7.82 / 8.73 | 1.14 / 1.30 |
| FOL | 49 / 51 | 8.12 / 8.53 | 0.96 / 1.04 |
| K | 10 / 10 | 6.30 / 8.60 | 0.80 / 1.50 |
| T | 2 / 2 | 10.00 / 8.50 | 1.00 / 1.00 |
| S4 | 3 / 3 | 11.33 / 11.33 | 2.00 / 2.00 |
| S5 | 2 / 2 | 10.00 / 13.50 | 1.50 / 2.50 |

Proof-size means use matched successful pairs. Overall success is 98.21%.

In eight cases, the enabled derived rules give direct solutions to exercises
that ask for their justification or prohibit their use: both 21A cases use DeM,
both 40A cases use CQ, and all four 43B cases use MC. Excluding these eight pairs
from the proof-size comparison gives mean lengths of 8.46 / 8.80 and mean maximum
depths of 1.14 / 1.21, generated / official. This does not change the success rate.

The saved Python run is `results/forallx-5s.jsonl`. Its metadata retains the
implementation hash from collection and records the later identifier
normalization. Measurements and proofs were preserved. Audit or
report this run with `python -m benchmarks.forallx.run audit` or `report`.

### C++ run

The December 6, 2026 Windows x64 Release run (GCC 13.2.0) solved 111 of 112
problems (99.11%), up from 110. It solved `forallx:36B:1`, and
`forallx:38C:12` was the only failure. All 111 saved proofs passed the audit.
[Saved C++ results](results/forallx-cpp-5s.jsonl)

Across the 111 matched pairs, generated proofs averaged 7.97 lines and the
official solutions averaged 8.77. Mean maximum subproof depths were 1.05 and
1.23, respectively.

Total case time fell from 46.061 s to 0.151 s, and median case time fell from
0.748 ms to 0.270 ms. The earlier Python run spent 25.006 s in timed-out search
stages. The C++ run had zero timeouts. Both runs used the same inputs and search
settings, and the timing comparison includes changes between prover revisions.

## Attribution

The textbook and solutions are by P. D. Magnus, Tim Button, Robert Trueman,
and Richard Zach, with contributions by J. Robert Loftis and Aaron Thomas-Bolduc,
under [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/).
The benchmark translates the pinned LaTeX, expands the four stated substitution
recipes, and normalizes notation and citation order. The upstream license remains
in the source clone.
