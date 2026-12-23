* Common-source amplifier with a level 1 NMOS
* KP W/L = 1 mA/V^2 and VOV = 1 - 0.7 = 0.3 V. With the channel-length modulation
* V(d) = 1.8 - RD ID and ID = KP/2 W/L VOV^2 (1 + LAMBDA V(d)) give V(d) = 1.320293 V, and then
* gm = 2 ID / VOV = 0.319804 mS, ro = 1/(LAMBDA KP/2 W/L VOV^2) = 444.4 kOhm,
* and the gain is -gm (RD || ro) = -3.12767. With CL it falls by 3 dB at 16.27 MHz.
VDD vdd 0 1.8
VIN g 0 DC 1 AC 1 SIN(1 10m 1meg)
RD vdd d 10k
M1 d g 0 0 NCH W=10u L=1u
CL d 0 1p
.model NCH NMOS(LEVEL=1 VTO=0.7 KP=100u LAMBDA=0.05)
.op
.tf v(d) VIN
.dc VIN 0 1.8 0.02
.tran 5n 3u
.ac dec 10 10k 1g
.end
