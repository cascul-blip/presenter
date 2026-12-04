---
name: verify-timing-conflicts
description: "Exhaustively check Presenter Timing Conflict detection over a bounded set of Fixed Times."
disable-model-invocation: true
---

# Verify Timing Conflicts

Every Picture with an out-of-range Fixed Time, a non-positive fixed span, or a Fixed Time reversed relative to another Picture in timeline order must carry the corresponding Timing Conflict. When any conflict exists, timeline derivation must return no Zones. An undetected conflict can let an invalid timeline reach export. See [ADR 0001](../../../docs/adr/0001-derive-picture-timing-from-zones.md).

## Run

From the repository root, run `./.agents/skills/verify-timing-conflicts/verify`. It builds the production `src/timeline.cpp` with a C++20 compiler and Qt 6 Core through `pkg-config`. The baseline used GCC 16.2.1 and Qt 6.12.1. A pass prints 450,670 checked layouts. A failure prints the first Soundtrack duration, ordered Fixed Times, and disagreement.

The checker enumerates zero to three Pictures with distinct IDs, one Song with duration 1 through 4 µs, and every combination where each Fixed Time is unset or any integer from −1 µs through one microsecond past the end of the Soundtrack. The oracle compares pairs of Pictures directly. A boundary on an earlier Picture strictly later than a boundary on a later Picture gives both an overlap conflict. Equal boundaries on separate Pictures are allowed. The check covers conflict codes and suppression of Zones. Multi-Song behavior, an absent Soundtrack, larger inputs, time arithmetic near integer limits, and the export entry point are outside its scope.

## Check a change

1. Review changes to `Timeline::deriveTimeline` in `src/timeline.cpp` and its `Picture`, `Conflict`, and `Derived` contracts in `src/timeline.h` since `0454b8b6bb42429b721d8f4849f14fad6ab594d2`. `Backend::exportReady` consumes the conflict result. This checker calls timeline derivation directly.
2. Run the checker. On failure, compare the printed layout with the ADR and evaluate the printed Fixed Times by hand. If the layout violates the contract, report the affected Picture and conflict. If the contract intentionally changes, update the oracle and bounds to reflect it.
3. After changing the oracle, compile a scratch copy with a relevant guard removed by passing the copy's absolute path as the only argument to `verify`. The baseline mutation removes the reverse pass's `flagOverlap(*it)` call. The checker must report that an earlier Picture loses its overlap conflict. Rerun against the workspace source to restore the baseline result. Update the sync commit only once the check has been reconciled with the code at that commit.

Use [maintain-formal-verification-skill](https://github.com/cursor/plugins/blob/main/pstack/skills/maintain-formal-verification-skill/SKILL.md) when a covered change lands without rechecking the verifier.
