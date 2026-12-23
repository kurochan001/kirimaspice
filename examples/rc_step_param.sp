* RC step response for three capacitors (R = 1 kOhm, C = 0.5, 1 and 2 uF)
* v(out) reaches 0.5 V at RC ln 2 = 0.346574, 0.693147 and 1.386294 ms.
V1 in 0 DC 0 PULSE(0 1 0 1n 1n 1 2)
R1 in out 1k
C1 out 0 {CVAL}
.tran 5u 5m
.step param CVAL list 0.5u 1u 2u
.measure tran t50 WHEN v(out)=0.5
.end
