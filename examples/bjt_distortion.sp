* Distortion of a bipolar stage, without and with an emitter resistor, for 1 mV at the base
* Both transistors carry 1 mA, so gm = 1 mA/VT. RE = VT/1 mA makes gm*RE = 1: half the gain, a quarter of the second
* harmonic and a sixteenth of the third. The loads are 1 kOhm and 1 nF, 159 kHz.
Vin in 0 DISTOF1 1m
Vcc vcc 0 5
Q1 c1 in e1 qm
I1 e1 0 1m
C1 e1 0 1
RL1 vcc c1 1k
CL1 c1 0 1n
Q2 c2 in e2 qm
I2 e2 0 1m
RE e2 x 25.865
C2 x 0 1
RL2 vcc c2 1k
CL2 c2 0 1n
.model qm NPN(IS=1e-15 BF=100)
.disto dec 1 1k 10meg
.print disto v(c1) v(c2)
.end
