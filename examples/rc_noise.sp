* Thermal noise of an RC filter (R = 1 kOhm, C = 1 pF)
* The density at low frequency is sqrt(4kTR) = 4.0714 nV/sqrt(Hz) at 27 C. Over all frequencies
* the noise is sqrt(kT/C) = 64.374 uV, whatever R is; from 1 kHz to 100 GHz it is 64.341 uV.
V1 in 0 DC 0 AC 1
R1 in out 1k
C1 out 0 1p
.noise v(out) V1 dec 20 1k 100g
.end
