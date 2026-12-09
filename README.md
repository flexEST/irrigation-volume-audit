# Irrigation Volume Audit

Compare a completed irrigation plan with per-valve interval volume logs. The report separates a proven overrun or shortfall from an incomplete log, so an outage cannot masquerade as a dry valve. It also points to recorded water outside scheduled windows. The CLI is offline and read-only; it does not control valves, query a live system, or recommend irrigation amounts.

## Build and try it

Requires a C++17 compiler; no runtime dependencies.

```sh
c++ -std=c++17 -O2 -Wall -Wextra -pedantic audit.cpp -o irrigation-volume-audit
./irrigation-volume-audit demo/plans.tsv demo/evidence.tsv
```

The synthetic demo includes overlapping wall-clock times on separate valves. North is accepted at 20,000 mL (one duplicated reading counted once), west is partial with one unobserved minute, and orchard is already over its limit at 10,200 verified mL even though its log has gaps. The CLI separately reports 2,000 mL outside orchard's scheduled interval.

## Prepare two TSV files

Use a common, monotonic minute index for both files (for example UTC minutes from the start of an export period). Convert vendor exports before use. The evidence must be **volume measured over one full minute**, not a flow-rate sample or cumulative meter reading. Use an explicit 0 only when the device confirmed zero volume.

- Plan header: `event<TAB>valve<TAB>start_min<TAB>end_min<TAB>min_ml<TAB>max_ml`. Event IDs are unique. Windows are half-open: `start_min` is included; `end_min` is not. Same-valve overlaps are invalid because evidence would be ambiguous; simultaneous use of distinct valves is supported.
- Evidence header: `valve<TAB>minute<TAB>volume_ml`. Reported volume belongs to `[minute, minute+1)` on that valve. Include all expected minutes, even if the volume is zero. Files need not be sorted. No quoted fields or blank rows; headers alone are valid.
- IDs use ASCII letters, digits, hyphens and underscores, up to 48 characters. Inputs accept up to 100,000 data rows each with a 512-byte line limit; minute indexes are 0–1 billion, a planned window is 1–1,440 minutes, interval volumes are 0–1 billion mL, and target bounds are 0–1 trillion mL. Integer mL totals are exact.

## Read the result

Standard output is a TSV, sorted by valve and start minute. Volume outside all planned windows is reported on standard error as `off-plan<TAB>valve<TAB>minute<TAB>volume_ml`. Verified zeros outside the plan are not flagged; conflicting readings are flagged as `conflict`. Off-plan evidence is never credited toward an event.

Identical repeated values for the same timestamp are counted once; repeat rows for valid minutes are shown in `duplicate_rows`. If two values disagree, the entire minute is excluded and counted in `conflict_min`. A missing minute is counted separately. `verified_ml` is a lower bound assuming nonnegative volumes; it does not estimate missing water.

| Status | Meaning |
|---|---|
| `accepted` | Every minute is verified, and total falls within the inclusive bounds. |
| `shortfall` | Every minute is verified, but the total is below the lower bound. |
| `overrun` | The verified subtotal is above the upper bound, regardless of missing or conflicting minutes. |
| `partial` | Missing or conflicting minutes prevent a verdict, and the verified volume does not prove an overrun. |

Without `--strict`, a completed audit exits 0 even if it has findings. With `--strict`, any non-accepted event or off-plan evidence exits 1. Input errors exit 2. A replay by itself does not cause failure. A header-only plan does not imply the actual field schedule was empty; validate export completeness before relying on the report.

## Tests

```sh
sh tests/run.sh
```

Builds a strict C++17 binary and a second build with UndefinedBehaviorSanitizer, then runs both through nine command-line test groups. The groups cover boundary minutes, simultaneous valves, exact bounds, duplicate/conflicting evidence, ambiguous plans, off-plan evidence, maximum arithmetic, and a seeded per-minute reference comparison. The test runner needs Python 3 and a compiler supporting UBSan (GCC or Clang).

MIT licensed.
