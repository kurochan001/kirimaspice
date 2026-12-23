* Series RLC step response (R = 12.649 Ohm, L = 1 mH, C = 1 uF)
* w0 = 1/sqrt(LC) = 31623 rad/s and zeta = R/2 sqrt(C/L) = 0.2, so v(out) overshoots
* 1 V by exp(-pi zeta / sqrt(1 - zeta^2)) = 0.5266 V at pi / (w0 sqrt(1 - zeta^2)) = 101.39 us.
* The poles are -zeta w0 +- j w0 sqrt(1 - zeta^2) = -6324.6 +- j 30984 1/s.
V1 in 0 DC 0 PULSE(0 1 0 1n 1n 1 2)
R1 in a 12.6491106
L1 a out 1m
C1 out 0 1u
.tran 0.5u 1m
.measure tran vpeak MAX v(out)
.pz out 0 V1 PZ
.end
