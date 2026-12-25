* The width of a transistor from gm/ID
* gm/ID is the slope of ln(ID) over VGS. In weak inversion it is below q/kT = 38.7 per volt,
* and in strong inversion it falls below 2/(VGS - VTH). gm and ID both grow with W, so the
* sweep of one transistor gives the width for a wanted gm, here 1 mS at gm/ID = 15 per volt.
VG g 0 0.6
VD d 0 0.9
M1 d g 0 0 nch W=10u L=0.5u
.model nch nmos(level=54 vth0=0.4 toxe=3n)
.param wanted=1m ratio=15
.dc VG 0.2 1.2 0.01
.print dc id(M1) @m1[gm] par('@m1[gm]/id(M1)') @m1[vth]
.meas dc vgs when par('@m1[gm]/id(M1)')=ratio
.meas dc idrain find id(M1) when par('@m1[gm]/id(M1)')=ratio
.meas dc gain find par('@m1[gm]/@m1[gds]') when par('@m1[gm]/id(M1)')=ratio
.meas dc current param='wanted/ratio'
.meas dc width param='10u*current/idrain'
.end
