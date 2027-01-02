# MODEL_LIBRARIES: reading the model libraries of process design kits

[日本語](MODEL_LIBRARIES.ja.md) · This English text is the main version; the Japanese version follows it, and where they differ, this text holds.

Status: **approved (2027-01-02).**

Model libraries written for ngspice use input forms that kirimaspice refuses,
or reads with another value. These rules add them. "ngspice" below is what
ngspice-47 (Homebrew, macOS arm64) did with small netlists written for this
document on 2027-01-02.

## 1. Files

- `.INCLUDE` and `.LIB` are inserted in one pass, so that each may stand in a
  file or a section that the other inserts. A path is relative to the file that
  names it, as today. A file that is not there is looked for from the directories
  of the files around that one, from the inside out to the netlist's; until now
  only `.LIB` had the netlist's. ngspice goes the other way, from the working
  directory and the netlist's inwards.
- A file or a section that inserts itself is an error, also through the other
  directive. The limit is 10 levels for both together.

## 2. Conditions in a subcircuit

- `.IF`, `.ELIF` and `.ELSE` between `.SUBCKT` and `.ENDS` are decided for each
  instance. The condition sees what the body sees: the parameters of the
  instance, the `.PARAM` lines of the body and the global parameters. A name of
  the body hides the global one.
- A `.PARAM` or `.MODEL` in a branch counts only where the branch is taken.
  Blocks are decided in the order of the text; a condition sees the `.PARAM`
  lines outside every block and those of the branches taken before it. ngspice
  takes the `.PARAM` lines of all branches, which its manual does not allow there.
- Conditions of a subcircuit without an instance, and those inside a branch not
  taken, are not evaluated. (ngspice stops at an undefined name in the latter.)
- **Before:** such a condition saw global parameters only. With a global
  parameter of the same name it chose the wrong branch without a message.

## 3. Parameters of subcircuits

- A default on a `.SUBCKT` line and a value on an `X` line may be an expression
  without braces (`r=w*1k`). A default is evaluated only when the instance
  gives no value; an undefined name is an error then.
- On the other element lines and on `.MODEL`, a value behind `=` may be an
  expression without braces and blanks (`l=l/sf`), if every name in it is a
  parameter or a function. Else the line is read as before.
- A name that the body does not define is looked up in the instance that
  contains the `X` line, then outwards, and last among the global parameters,
  as in ngspice. **Before:** the global parameters only, so that a parameter of
  the caller was an error, or gave the global value of its name.
- The names in a value of an `X` line are those around the line. ngspice takes
  first the parameters of the subcircuit that the line calls.
- `.PARAMS` is another spelling of `.PARAM`.

## 4. Definitions inside a subcircuit

- A `.SUBCKT` may stand in the body of another. Its name is known in that body
  and in the definitions inside it, and hides an outer one. Models and
  parameters of the outer body are visible; its nodes are not.
- A definition inside an `.IF` of a body is an error.
- A `.MODEL` of an unknown type in a body, as of a compact model that is not
  loaded, is an error only for an instance of that subcircuit.

## 5. Spelling of values

- In braces, one pair of quotes around the whole expression is dropped:
  `{"q*2"}` and `{'q*2'}` are `{q*2}`. `name="q*2"` without braces stays an
  error, as ngspice does not read it either.
- On `.MODEL`, `.PARAM` and element lines, a comma behind a value and before the
  next `name=`, or at the end, separates the two. Commas in brackets, braces
  and quotes are not touched. On `.SUBCKT` and `X` lines a comma stays an error.
- `agauss` and `gauss` with a sigma of 0 give the nominal value: libraries
  switch the variation off that way. A negative sigma stays an error.
- The words `VCVS`, `VCCS`, `CCCS` and `CCVS` behind the nodes of `E`, `G`, `F`
  and `H` are skipped.

## 6. `.OPTIONS SCALE`

- `SCALE=s` multiplies `W`, `L`, `PD` and `PS` of an `M` line by s and its `AD`
  and `AS` by s²; `L` and `W` of an `R` or `C` line by s; `W` and `L` of a diode
  of `LEVEL=3`, and `XW` of its card, by s.
- Not scaled, as in ngspice: default sizes (`DEFW`, and `W` and `L` that the
  line omits), `NRD`, `NRS`, `SA`, `SB`, `SD`, `SC`, `AREA`, `PJ`, and all other
  sizes on model cards.
- s must be positive. Of two options the last is used, as with every option
  here, and a warning names it; ngspice uses the first `SCALE`.
- **Before:** a warning, and the values unscaled.

## 7. Cards

- **Resistor.** `TC1R` and `TC2R` are `TC1` and `TC2`. `DW` and `DLR` are taken
  from each side: w = `W` − `NARROW` − 2 `DW`, l = `L` − `SHORT` − 2 `DLR`.
  `NARROW` and `SHORT` stay as the ngspice manual has them. `TREF` is named in a
  warning and not used, as in ngspice.
- **Capacitor.** `COX` and `CAPSW` are `CJ` and `CJSW`.
- **Resistor with an expression of voltages** (`r='...v(a,b)...'`) may also name
  a model, `L` and `W`. As in ngspice, only the expression and the `TC1`, `TC2`
  of the line count, and the resistor has no noise.
- **Diode `LEVEL=3`.** With `W` and `L` on the line: area (`W`+`XW`)(`L`+`XW`) and
  perimeter 2 (`W`+`L`+2 `XW`), in place of `AREA` and `PJ`. Without them it is
  the diode of level 1, with no warning. `M` counts once; ngspice-47 applies it
  twice here (`m=2` gives four times the current). The overlap capacitances
  (`LM`, `WM`, `LP`, `WP`, `XOM`, `XOI`, `XM`, `XP`) are named in a warning and
  not used.

## Not in this change

- VBIC and the bipolar transistor with five terminals (IHP SG13G2 `npn13G2`).
- PSP103 for the MOSFETs and `r3_cmc` for the resistors of IHP SG13G2: through
  OSDI, not confirmed.
- BSIM4 always follows version 4.8.3, also for cards of 4.5 (GF180).
- `.CSPARAM`, and resistors of zero or less.

## Checks

- New tests with exact values, or values of ngspice-47, for each rule.
- SKY130, GF180 and the capacitors and diodes of IHP SG13G2 are read
  unchanged and compared with ngspice-47 outside the repository. No text of a
  process design kit enters the repository.

## Tests whose expected values change

| Test | Now | Then |
| --- | --- | --- |
| `SubcircuitParserTest.ErrorNestedSubcircuit` | a nested `.SUBCKT` is an error | it is read |
| `test_mc_names_the_runs_that_fail_and_what_it_cannot_do` | `agauss(1k,10,0)` is an error | the error is tested with a sigma of −1 |
| `DiodeParameters.WhatTheModelCannotTake` | `LEVEL=3` gives a warning | no warning |
