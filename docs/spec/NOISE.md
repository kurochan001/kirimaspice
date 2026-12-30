# Integrated noise

[日本語](NOISE.ja.md) · The English version takes precedence.

For `.NOISE`, add independent power spectral densities at each sampled
frequency. For each source also form an input-referred spectrum, using
the same gain and zero-gain rule as for the total at each point.

Integrate each independent source's power separately. Between positive
samples interpolate power as a power law in frequency. Use the logarithmic
integral for exponent −1 and linear interpolation when either power is
zero. Sum the integrals for each part, element and the entire circuit.
Report the square root of each sum. Output noise is in V rms and input
noise is in V rms or A rms according to the reference source.

For a unity-gain test with power density `A + B/f`, the integrated
noise from `f1` to `f2` is `sqrt(A (f2 - f1) + B log(f2/f1))`.
Check both the sum and the individual terms at one and ten points per
decade. Use a relative tolerance of 1e-9 for binary output and 1e-5
for the printed summary.
