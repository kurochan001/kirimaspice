Periodic square-wave RC
.param period=100u step=1u
V1 in 0 PULSE(0 1 0 0 0 50u 100u)
R1 in out 1k
C1 out 0 1u
.save v(out)
.pss {period} {step}
.end
