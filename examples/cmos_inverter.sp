* CMOS inverter with level 1 transistors
* Both have KP W/L = 200 uA/V^2 and |VTO| = 0.5 V, so the switching point is VDD/2 = 0.9 V.
VDD vdd 0 1.8
VIN in 0 DC 0 PULSE(0 1.8 1n 0.1n 0.1n 4n 10n)
MP out in vdd vdd PCH W=5u L=1u
MN out in 0 0 NCH W=2u L=1u
CL out 0 20f
.model NCH NMOS(LEVEL=1 VTO=0.5 KP=100u LAMBDA=0.05)
.model PCH PMOS(LEVEL=1 VTO=-0.5 KP=40u LAMBDA=0.05)
.dc VIN 0 1.8 0.01
.tran 10p 10n
.measure dc vm WHEN v(out)=v(in)
.measure tran tphl TRIG v(in) VAL=0.9 RISE=1 TARG v(out) VAL=0.9 FALL=1
.measure tran tplh TRIG v(in) VAL=0.9 FALL=1 TARG v(out) VAL=0.9 RISE=1
.end
