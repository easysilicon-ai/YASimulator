<!-- SPDX-FileCopyrightText: 2026-2026 Wilson Snyder
     SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0 -->

# Four-state candidate comparison

Date: 2026-09-05

## Locked candidates

| Candidate | Revision | Representation | Lowering owner |
|---|---|---|---|
| Current workspace | `a70be274f000ecb76fa7e8c61fa2e168c05c5866` plus preserved dirty changes | value + unknown + Z shadow | two large paths inside `V3Unknown.cpp`, run before and after fork lowering |
| Upstream PR snapshot | `b26c42a3aa7285a83d8a597bedbd497afeb2f989` | canonical A value + B/XZ complement | dedicated `V3Fourstate` pass after `V3Begin` and before `V3Tristate` |

The current workspace has useful additional coverage for SVA sampling, containers, DPI, VPI,
force/release, and hierarchy. Those tests and supported behaviors are migration acceptance gates;
they are not justification for retaining the three-plane core.

## Reproducible upstream-suite result

The fixed upstream snapshot was configured with `--enable-ccwarn` and built in its isolated
worktree. Its native `t_fourstate_*` suite produced:

| Result | Count | Classification |
|---|---:|---|
| pass | 42 | executable semantic tests |
| fail | 2 | environment-only: missing `lz4.h` in the FST builds |
| skip | 1 | upstream TODO: DFG does not recognize the generated one-hot pattern |

Running those exact test sources and harness against the current workspace binary produced:

| Result | Count |
|---|---:|
| pass | 7 |
| fail | 37 |
| skip | 1 |

Some of the 37 failures are branch-interface differences, such as the missing
`CASTFOURSTATE` diagnostic or a newer test helper provoking this branch's `SIDEEFFECT` warning.
They are not all semantic failures. Confirmed implementation gaps include arithmetic and logical
results, function/task four-state arguments, hidden function-return arguments, two-state
conversion at argument boundaries, and VCD/SAIF shape/value preservation. Hidden mask variables
also produce `MULTIDRIVEN`, showing that the shadow network is visible to unrelated analyses.

## Architecture decision

Use the fixed upstream two-plane lowering as the core architecture. Do not keep extending the
duplicated three-plane semantics in `V3Unknown.cpp`.

Migration rules:

1. Preserve the existing workspace and its tests; integrate in an isolated worktree first.
2. Merge UVM/SVA scheduling work independently from four-state lowering.
3. Keep current extra capabilities only after adapting them to the canonical A/B contract.
4. A capability that cannot yet be adapted must fail with a stable `Unsupported` diagnostic; it
   must not silently fall back to the old two-state behavior.
5. Do not copy an entire upstream file over a locally modified file. Resolve AST, timing, task,
   and trace integration by ownership.

## Integration surface

Applying the current `src/include` delta on top of the upstream candidate left four textual
conflicts: `V3AstNodeOther.h`, `V3SenExprBuilder.h`, `V3Unknown.h`, and `Verilator.cpp`. They were
resolved in the isolated worktree by preserving the current branch's SVA/runtime fields while
making `V3Fourstate` the only active four-state preparation pass. The merged compiler builds and
passes the focused core suite. This remains a controlled file-level port, not a cherry-pick into
the dirty workspace.
