* Cutoff frequency of an RC low-pass whose parts vary (Monte Carlo)
* R is 1 kohm with a standard deviation of 2 %, C is 100 nF with one of 5 %.
* The nominal cutoff is 1 / (2 pi R C) = 1591.55 Hz. For small variations its relative standard
* deviation is sqrt(2^2 + 5^2) = 5.385 %, that is 85.7 Hz.
V1 in 0 AC 1
R1 in out {gauss(1k, 0.02, 1)}
C1 out 0 {gauss(100n, 0.05, 1)}
.ac dec 200 1k 3k
.measure ac fc when vdb(out)=-3.0103
.mc 2000 ac seed=1
.end
