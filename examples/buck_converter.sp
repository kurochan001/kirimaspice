* Buck converter: 12 V down to 4.68 V at 100 kHz, and where its power goes
* M1 connects L1 to the input for 4.167 us of each 10 us; in between D1 carries its
* current. So V(out) is 0.4167 times 12 V, less the drops of M1, D1 and RL.
* i(L1), id(M1) are currents of elements; par('...') multiplies voltages and currents.
* THERMAL lets D1 heat itself: V(tj) is its temperature rise, RTH0 times its power.
VIN in 0 12
VG g sw PULSE(0 10 0 20n 20n 4.147u 10u)
RG g gi 5
M1 in gi sw QN
D1 0 sw tj DS THERMAL
L1 sw lr 47u
RL lr out 50m
C1 out 0 47u
R1 out 0 2.5
.model QN VDMOS(VTO=3 KP=20 RD=20m RS=5m CGS=1n CGDMAX=0.5n CGDMIN=50p CJO=0.3n)
.model DS D(IS=1u N=1.05 RS=20m CJO=0.3n RTH0=60 CTH0=3u)
.ic v(out)=4.68 v(lr)=4.68
.param t1=1.9m t2=2m
.options adaptive_step=1 itl5=0
.tran 20n {t2} 0 100n
.measure tran vout    avg v(out) from=t1 to=t2
.measure tran ripple  pp i(L1) from=t1 to=t2
.measure tran pin     avg par('-v(in)*i(VIN)') from=t1 to=t2
.measure tran pgate   avg par('-v(g,sw)*i(VG)') from=t1 to=t2
.measure tran pload   avg par('v(out)*i(R1)') from=t1 to=t2
.measure tran pm1     avg par('v(in,sw)*id(M1) + v(g,sw)*ig(M1)') from=t1 to=t2
.measure tran pd1     avg par('v(0,sw)*i(D1)') from=t1 to=t2
.measure tran prl     avg par('v(lr,out)*i(RL)') from=t1 to=t2
.measure tran warmer  avg v(tj) from=t1 to=t2
.measure tran eff     param='pload/(pin + pgate)'
.end
