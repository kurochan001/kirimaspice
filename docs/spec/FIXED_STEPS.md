# FIXED_STEPS: fixed steps of a transient that are too long

[日本語](FIXED_STEPS.ja.md) · This English text is the main version; the Japanese version follows it, and where they differ, this text holds.

Status: **approved (2027-01-02).**

Fixed steps stay the default. A relaxation oscillator can run with a wrong period on
them, without a word. Two causes were found, and each gets a rule: the iterations of a
step may start at a wrong place (rule 1, a bug), and the step may be too long for the
waveform (rule 2, a warning). All numbers were measured on 2027-01-02 with circuits
written for this document, against `ADAPTIVE_STEP=1` with `LTE_RELTOL=1e-5` and `RELTOL=1e-5`.

## 1. Where the iterations of a step start

- A circuit with positive feedback, such as a comparator with hysteresis, has two
  solutions at the end of a step. Newton's iteration finds the one near its start.
- Since v0.0.3 a fixed step starts on the parabola through the last three points.
  After a jump from 0 V to 5 V the parabola goes on to 15 V, and the iteration
  ends at the other solution. The output then changes after every step or two.
  In the example below the period becomes four steps, for every step from 1 us to 20 us.
- Rule: the parabola is the start only if the last point shows that the waveforms go on.
  That is so when the straight line through the two points before came nearer to the last
  point than the last step was long, by the largest difference of all nodes.
  Otherwise the iterations start at the last point, and so they do while there are
  fewer than three points, as behind a corner of a source.
- The rule reads only the three points that are kept already, so a session of the C
  interface that takes a step back decides the same again.
- It holds for every `METHOD`. Adaptive steps stay as they are; their error
  estimate refuses such a step.

Period error of a comparator with an RC of 100 us, whose period is 216 us:

| `TSTEP` | v0.0.6 | with the rule | ngspice-47 |
| --- | --- | --- | --- |
| 10 us | −81.5 % | 1.6 % | −1.0 % |
| 1 us | −98.2 % | −0.2 % | 0.02 % |
| 0.2 us | −50.0 % | −0.06 % | −0.10 % |
| 50 ns | 0.00 % | 0.00 % | −0.03 % |

## 2. The warning

- After a transient with fixed steps, every named node is looked at, from `TSTART` on.
  A swing is a change from one turn of the waveform to the next by more than a quarter
  of the range of that node, and by more than `RELTOL` and `VNTOL` leave open. The step
  is too long when six swings in a row take fewer than five steps each, without a corner
  of a source between them. An edge that arrives over a line and the jump of a switch
  count as corners too: each has a point of its own.
- Why five: with ten steps in a period the trapezoidal rule makes an LC oscillation
  3.2 % too slow, and the error grows with the square of the step.
- One warning for a `.TRAN` line, also in a sweep, in a loop of commands or in `.MC`,
  names the node with the most such swings, the number of others, and the first time:

  ```text
  the fixed step of 1 us is too long for V(b2) and 3 other nodes: from 1.152 ms on, 12 swings take fewer than 5 steps each; give a shorter TSTEP, or .OPTIONS ADAPTIVE_STEP=1
  ```

- It is a warning. The results, the output files and the exit code stay the same.
- Nodes inside a device (`q1#base`) are not looked at. A session of the C interface
  keeps no waveform and gives no warning. In C++ `solvers::find_long_steps` judges the
  result of a transient; the program writes what it finds.

## 3. How well it works

37 astable multivibrators with random values, each with three steps. Wrong means a period
more than 5 % off:

| `TSTEP` | right in v0.0.6 | right with rule 1 | wrong, warned | wrong, no warning | right, warned |
| --- | --- | --- | --- | --- | --- |
| 5 us | 6 | 5 | 32 | 0 | 2 |
| 1 us | 3 | 21 | 16 | 0 | 1 |
| 0.2 us | 28 | 36 | 0 | 1 | 0 |

- The one without a warning has two false swings in 3 ms. No warning is no proof:
  halve the step to check.
- Converters are warned where the switched node rings faster than the steps, though the
  average output may be right. Digital circuits with edges shorter than a step are not
  warned; each edge is then known to about one step.
- None of the 17 transients among the repository's netlists is warned. All 2659 tests pass
  with rule 1 unchanged. Two of the 47 netlists, `cmos_inverter.sp` and `mos_amplifier.sp`,
  change, by less than 3 nV. Ring oscillators of 21 BSIM3 and BSIM4 inverters take as
  many iterations as before, and 400 circuits of other kinds 0.6 % fewer together.

## 4. Not done

- The step is not shortened by itself: that is `ADAPTIVE_STEP=1`, within 0.1 % for
  the multivibrator at every `TSTEP` tried.
- No option turns the warning off.
