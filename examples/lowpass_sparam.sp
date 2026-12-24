* S-parameters of a low-pass filter (Butterworth, 3rd order, 1 GHz, 50 ohm)
* |S21| = 1 / sqrt(1 + (f / 1 GHz)^6): 0.7071 (-3.01 dB) at 1 GHz and 0.1240 (-18.1 dB) at 2 GHz.
* The filter has no loss, so |S11|^2 + |S21|^2 = 1. The result is the Touchstone file lowpass_sparam.s2p.
.port 1 in 0 Z=50
.port 2 out 0 Z=50
C1 in 0 3.1831p
L1 in out 15.9155n
C2 out 0 3.1831p
.sp lin 40 100meg 4g
.end
