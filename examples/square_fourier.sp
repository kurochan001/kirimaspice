* Harmonics of a square wave before and after an RC low-pass filter
* The odd harmonics of a 0 V / 1 V square wave have the amplitude 2 / (pi n), the even ones none.
* The filter (cutoff 1 / (2 pi R C) = 1 kHz) multiplies harmonic n by 1 / sqrt(1 + n^2).
V1 in 0 DC 0 PULSE(0 1 0 1n 1n 0.499999m 1m)
R1 in out 1k
C1 out 0 0.159154943u
.tran 1u 10m
.four 1k v(in) v(out)
.end
