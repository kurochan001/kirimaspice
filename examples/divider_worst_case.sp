* Limits of a 5 V to 3.3 V divider, and the resistor that sets it (worst case, optimization)
* v(out) = 5 R2 / (R1 + R2). With R1 = 5.1 kohm and R2 = 10 kohm it is 3.31126 V, and with both
* resistors within 5 % it lies between 5 x 9.5 / (5.355 + 9.5) = 3.19758 V and
* 5 x 10.5 / (4.845 + 10.5) = 3.42131 V.
* For 3.3 V exactly, R1 = R2 (5 / 3.3 - 1) = 5151.52 ohm.
.param r1=5.1k r2=10k
V1 in 0 5
R1 in out {r1}
R2 out 0 {r2}
.op
.wcase dc v(out) max VAR=r1:5%,r2:5%
.optimize bobyqa OBJECTIVE=v(out) TARGET=3.3 PARAM=r1:5.1k:4k:6k
.end
