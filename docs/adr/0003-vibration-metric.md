# ADR 0003: Vibration metric and RUNNING threshold

**Status:** Accepted

## Context
The board is taped to the dryer at an unknown orientation. Gravity (1 g) dominates every axis
reading. We need one number that is near zero when the dryer is off and clearly higher when it is
running.

## Decision
- Sample the MPU-6050 at 100 Hz (±2 g range, on-chip low-pass ~44 Hz).
- For each sample compute the magnitude |a| = sqrt(ax² + ay² + az²). This removes the dependence on
  how the board is mounted.
- Every 5 s window report `vib_rms_g` = standard deviation of |a| (gravity is the mean, so it drops
  out) and `vib_peak_g` = largest swing from the mean.
- `state` = RUNNING if `vib_rms_g >= 0.02 g`, else IDLE.

## Evidence
From 133,538 windows logged on the real dryer (`analysis/week_report.txt`):
- idle floor: p50 = 0.0020 g, p95 = 0.0022 g
- dryer drum turning: median 0.040-0.043 g per cycle
- the histogram has a valley between 0.010 g and 0.030 g. 0.02 g sits in it, about 10× above idle
  and 2× below the running level.
- All three dryer loads the family wrote down were detected, with the steady run starting within
  0.3 min of the noted time.

## Consequences
- Works on any machine with no wiring into it.
- Short knocks (door slams, loading) produce "blips" of 1-3 windows. The planned DONE detector must
  ignore sessions shorter than about 10 minutes (5 blips and 5 short/bursty sessions in the run).
