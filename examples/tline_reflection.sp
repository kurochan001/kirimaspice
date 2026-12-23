* Step into a mismatched lossless line (Z0 = 50 Ohm, TD = 10 ns)
* RS = 25 Ohm sends 2/3 V into the line. The load of 150 Ohm reflects (150-50)/(150+50) = 1/2
* of each wave, and the source (25-50)/(25+50) = -1/3 of it. The far end steps to 1 V at 10 ns,
* 0.833333 V at 30 ns, 0.861111 V at 50 ns, and settles at 150/175 = 0.857143 V.
V1 in 0 DC 0 PULSE(0 1 0 1p 1p 1 2)
RS in near 25
T1 near 0 far 0 Z0=50 TD=10n
RL far 0 150
.tran 0.1n 100n
.end
