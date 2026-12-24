* A reference voltage that hardly depends on the temperature (.DC TEMP, M=)
* Both branches carry 50 uA, Q2 as eight transistors in parallel. V(p) falls by about 1.65 mV
* per degree, and the difference V(p) - V(e) = (kT/q) ln 8 rises by 0.179 mV per degree.
* E1 adds 9.2 times the difference to V(p), so that the two slopes cancel.
I1 0 p 50u
Q1 0 0 p QP
I2 0 e 50u
Q2 0 0 e QP M=8
E1 ref p p e 9.2
.model QP PNP(IS=1e-16 BF=50)
.dc TEMP -40 125 5
.print dc v(p) v(p,e) v(ref)
.measure dc vmax MAX v(ref)
.measure dc vmin MIN v(ref)
.end
