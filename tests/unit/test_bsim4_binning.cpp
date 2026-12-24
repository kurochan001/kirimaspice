// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// The binning terms of a BSIM4 card: LP, WP and PP of a parameter P make it
// P + LP / Leff + WP / Weff + PP / (Leff Weff) (BSIM4 manual, appendix A).

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <string>
#include <vector>

#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/devices/bsim4_core.hpp"
#include "kirimaspice/devices/mosfet_bsim4_params.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/ac_solver.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"
#include "kirimaspice/solvers/temperature_utils.hpp"

using namespace kirimaspice;
using devices::BSIM4Params;

namespace {

using Card = std::map<std::string, Real>;

// The parameters of an NMOS (or PMOS) with L = 0.13 um and W = 1.4 um in two
// fingers: Leff = 0.12 um and Weff = 0.68 um with these LINT and WINT
constexpr Real kLeff = 0.12, kWeff = 0.68;  // [um]
BSIM4Params binned(Card card, bool p_channel = false, std::vector<std::string>* unused = nullptr) {
    card.insert({{"lint", 5e-9}, {"wint", 1e-8}, {"version", 4.83}});
    BSIM4Params p = devices::bsim4_params_from_model(card, "m", unused);
    p.type = p_channel ? -1.0 : 1.0;
    p.l = 0.13e-6;
    p.w = 1.4e-6;
    p.nf = 2.0;
    p.compute_derived_params();
    return p;
}

struct Term {
    const char* name;
    Real BSIM4Params::* member;
};
#define TERM(name) {#name, &BSIM4Params::name}
const Term kTerms[] = {
    TERM(a0), TERM(a1), TERM(a2), TERM(acde), TERM(agidl), TERM(agisl), TERM(ags), TERM(aigbacc), TERM(aigbinv),
    TERM(aigc), TERM(aigd), TERM(aigs), TERM(at), TERM(b0), TERM(b1), TERM(bgidl), TERM(bgisl), TERM(bigbacc),
    TERM(bigbinv), TERM(bigc), TERM(bigd), TERM(bigs), TERM(cdsc), TERM(cdscb), TERM(cdscd), TERM(cf), TERM(cgdl),
    TERM(cgidl), TERM(cgisl), TERM(cgsl), TERM(cigbacc), TERM(cigbinv), TERM(cigc), TERM(cigd), TERM(cigs),
    TERM(cit), TERM(ckappad), TERM(ckappas), TERM(clc), TERM(cle), TERM(delta), TERM(drout), TERM(dsub), TERM(dvt0),
    TERM(dvt0w), TERM(dvt1), TERM(dvt1w), TERM(dvt2), TERM(dvt2w), TERM(dvtp0), TERM(dvtp1), TERM(dvtp2),
    TERM(dvtp3), TERM(dvtp4), TERM(dvtp5), TERM(egidl), TERM(egisl), TERM(eigbinv), TERM(eta0), TERM(etab),
    TERM(eu), TERM(fgidl), TERM(fgisl), TERM(fprout), TERM(gamma1), TERM(gamma2), TERM(k1), TERM(k2), TERM(k3),
    TERM(k3b), TERM(keta), TERM(kgidl), TERM(kgisl), TERM(kt1), TERM(kt1l), TERM(kt2), TERM(lp), TERM(lpe0),
    TERM(lpeb), TERM(minv), TERM(minvcv), TERM(moin), TERM(ndep), TERM(nfactor), TERM(ngate), TERM(nigbacc),
    TERM(nigbinv), TERM(nigc), TERM(noff), TERM(nsd), TERM(nsub), TERM(ntox), TERM(pclm), TERM(pdiblc1),
    TERM(pdiblc2), TERM(pdiblcb), TERM(pdits), TERM(pditsd), TERM(phin), TERM(pigcd), TERM(poxedge), TERM(prt),
    TERM(prwb), TERM(prwg), TERM(pscbe1), TERM(pscbe2), TERM(pvag), TERM(rdsw), TERM(rdw), TERM(rgidl), TERM(rgisl),
    TERM(rsw), TERM(teta0), TERM(tnfactor), TERM(tvfbsdoff), TERM(tvoff), TERM(tvoffcv), TERM(u0), TERM(ua),
    TERM(ua1), TERM(ub), TERM(ub1), TERM(uc), TERM(uc1), TERM(ucs), TERM(ucste), TERM(ud), TERM(ud1), TERM(up),
    TERM(ute), TERM(vbm), TERM(vbx), TERM(vfb), TERM(vfbcv), TERM(vfbsdoff), TERM(voff), TERM(voffcv), TERM(vsat),
    TERM(vth0), TERM(w0), TERM(wr), TERM(xj), TERM(xrcrg1), TERM(xrcrg2), TERM(xt),
};
#undef TERM

struct Reference {
    const char* sources;
    std::string card;
    std::array<Real, 6> dc;                 ///< i(vd), i(vg), i(vb), i(vd2), i(vg2), i(vb2) [A]
    std::array<std::complex<Real>, 3> ac;   ///< i(vd), i(vg), i(vb) at 1 GHz [A/V]
};

// Reference runs of ngspice-47 with level=14 (`print v(o0)` ... with
// numdgt=12) of the netlist that run() below writes. Every term is a tenth of
// its parameter at this size, so the currents differ from those of the card
// without them by up to a factor of 90.

// RDSMOD=1, MOBMOD=3, TEMPMOD=2, IGCMOD=2 and the gate resistance; L, W and P terms in turn
const Reference kBiasDependentResistance{
    "vd d 0 1.0\nvg g 0 0.8 ac 1\nvb b 0 -0.3\nvd2 d2 0 1.0\nvg2 g2 0 -.8\nvb2 b2 0 -0.3\n.options temp=85\n",
    "igcmod=2 igbmod=1 agidl=1e-6 bgidl=1e9 kgidl=.1 gidlmod=1 rgidl=.9 ngate=1e20 vth0=0.4 capmod=2 rdsmod=1 "
    "tempmod=2 mobmod=3 ud=0.1 rgatemod=2 dvtp0=1e-8 dvtp1=.1 dvtp2=1e-9 dvtp4=1 dvtp5=.01 cgsl=1e-10 "
    "cgdl=1e-10 at=1e-3 prt=1e-3 ua1=1e-3 ub1=1e-3 uc1=1e-3 b0=1e-8 cdscb=1e-5 k3=1 k3b=.1 version=4.8.3 "
    "fprout=100 pdits=.05 a1=.02 a2=.9 "
    "la0=0.012 wa1=0.0034 pacde=0.00816 lagidl=1.2e-08 wagisl=6.8e-11 pags=0.00163 laigbacc=0.000163 "
    "waigbinv=0.000755 paigc=0.000111 laigd=0.000163 waigs=0.000925 pat=8.16e-06 lb0=1.2e-10 wb1=6.8e-10 "
    "pbgidl=8.16e+06 lbgisl=2.76e+07 wbigbacc=0.000116 pbigbinv=7.74e-06 lbigc=2.05e-05 wbigd=0.000116 "
    "pbigs=1.4e-05 lcdsc=2.88e-06 wcdscb=6.8e-07 pcdscd=8.16e-07 lcf=1.2e-12 wcgdl=6.8e-12 pcgidl=0.00408 "
    "lcgisl=0.006 wcgsl=6.8e-12 pcigbacc=0.000612 lcigbinv=7.2e-05 wcigc=0.0051 pcigd=0.000612 lcigs=0.0009 "
    "wcit=6.8e-06 pckappad=0.0049 lckappas=0.0072 wclc=6.8e-09 pcle=0.0049 ldelta=0.00012 wdrout=0.0381 "
    "pdsub=0.00457 ldvt0=0.0264 wdvt0w=0.068 pdvt1=0.00432 ldvt1w=6.36e+04 wdvt2=-0.00218 pdvt2w=-0.000261 "
    "ldvtp0=1.2e-10 wdvtp1=0.0068 pdvtp2=8.16e-12 ldvtp3=0.012 wdvtp4=0.068 pdvtp5=8.16e-05 legidl=0.0096 "
    "wegisl=0.0544 peigbinv=0.00898 leta0=0.00096 wetab=-0.00476 peu=0.0136 lfgidl=0.012 wfgisl=0.068 "
    "pfprout=0.816 lk1=0.006 wk2=-0.00136 pk3=0.00816 lk3b=0.0012 wketa=-0.0032 pkgidl=0.000816 lkgisl=0.0012 "
    "wkt1=-0.00748 pkt1l=8.16e-12 lkt2=0.000264 wlp=6.8e-10 plpe0=1.42e-09 llpeb=1.2e-10 wminv=0.0136 "
    "pminvcv=0.00163 lmoin=0.18 wndep=1.16e+16 pnfactor=0.00816 lngate=1.2e+18 wnigbacc=0.068 pnigbinv=0.0245 "
    "lnigc=0.012 wnoff=0.068 pnsd=8.16e+17 lnsub=7.2e+14 wntox=0.068 ppclm=0.0106 lpdiblc1=0.00468 "
    "wpdiblc2=0.000585 ppdiblcb=0.000816 lpdits=0.0006 wpditsd=0.034 pphin=0.000408 lpigcd=0.012 "
    "wpoxedge=0.068 pprt=8.16e-06 lprwb=0.0012 wprwg=0.068 ppscbe1=8.16e+05 lpscbe2=1.2e-07 wpvag=0.034 "
    "prdsw=1.63 lrdw=1.2 wrgidl=0.0612 prgisl=0.00816 lrsw=1.2 wteta0=0.00068 ptnfactor=0.00163 "
    "ltvfbsdoff=1.2e-05 wtvoff=6.8e-05 ptvoffcv=8.16e-06 lu0=0.000804 wua=6.8e-11 pua1=8.16e-06 lub=1.2e-21 "
    "wub1=6.8e-05 puc=-3.79e-13 luc1=1.2e-05 wucs=0.114 pucste=-3.9e-05 lud=0.0012 wud1=0.0068 pup=8.16e-05 "
    "lute=-0.018 wvbm=-0.204 pvfbcv=-0.00816 lvfbsdoff=0.00024 wvoff=-0.00544 pvoffcv=0.000163 lvsat=960 "
    "wvth0=0.0272 pw0=2.04e-08 lwr=0.012 wxj=1.02e-08 pxrcrg1=0.0979 lxrcrg2=0.012 wxt=1.05e-08 ",
    {-4.65747442e-05, -4.61221089e-19, 1.59604977e-15, -1.39754843e-09, 7.99517143e-17, 1.39754865e-09},
    {{{-0.000461486882, 8.29253475e-06}, {-4.12593688e-08, -1.45345939e-05}, {-5.11603004e-09, 8.29558736e-07}}}};

// Gate tunnelling and GIDL with a thin oxide, MOBMOD=2; the terms in another turn
const Reference kLeakage{
    "vd d 0 1.2\nvg g 0 1.1 ac 1\nvb b 0 -0.4\nvd2 d2 0 1.2\nvg2 g2 0 -2\nvb2 b2 0 -0.4\n.options temp=60\n",
    "igcmod=1 igbmod=1 toxe=1.5n toxref=2n pigcd=.5 vth0=.3 k1=.5 k2=-.02 agidl=1e-6 bgidl=1e9 agisl=2e-6 "
    "bgisl=8e8 cgisl=.4 egisl=.7 rgisl=.8 kgisl=.1 fgisl=.9 gidlmod=1 kgidl=.1 fgidl=.9 rgidl=.9 minvcv=.3 "
    "cvchargemod=1 voffcv=-.05 tvoffcv=1e-3 tvfbsdoff=1e-3 vfbsdoff=.05 cgsl=1e-9 cgdl=1e-9 ckappad=.5 "
    "dvt0w=1 dvt1w=1e6 up=.3 lp=1e-7 mobmod=2 eu=1.5 b0=1e-7 b1=1e-7 ags=.1 dvtp0=1e-8 dvtp2=1e-9 dvtp3=1 "
    "dvtp4=1 pscbe1=1e8 pscbe2=1e-6 ngate=1e20 nsd=2e20 cgidl=.4 a2=.9 version=4.8.3 "
    "wa0=0.068 pa1=0.000408 lacde=0.012 wagidl=6.8e-08 pagisl=1.63e-08 lags=0.0012 waigbacc=0.000925 "
    "paigbinv=9.06e-05 laigc=0.000163 waigd=0.000925 paigs=0.000111 lat=396 wb0=6.8e-09 pb1=8.16e-10 "
    "lbgidl=1.2e+07 wbgisl=5.44e+07 pbigbacc=1.4e-05 lbigbinv=1.14e-05 wbigc=0.000116 pbigd=1.4e-05 "
    "lbigs=2.05e-05 wcdsc=1.63e-05 pcdscb=8.16e-07 lcdscd=1.2e-06 wcf=6.8e-12 pcgdl=8.16e-12 lcgidl=0.0048 "
    "wcgisl=0.0272 pcgsl=8.16e-12 lcigbacc=0.0009 wcigbinv=0.000408 pcigc=0.000612 lcigd=0.0009 wcigs=0.0051 "
    "pcit=8.16e-07 lckappad=0.006 wckappas=0.0408 pclc=8.16e-10 lcle=0.0072 wdelta=0.00068 pdrout=0.00457 "
    "ldsub=0.00672 wdvt0=0.15 pdvt0w=0.00816 ldvt1=0.00636 wdvt1w=6.8e+04 pdvt2=-0.000261 ldvt2w=-0.000384 "
    "wdvtp0=6.8e-10 pdvtp1=0.00408 ldvtp2=1.2e-11 wdvtp3=0.068 pdvtp4=0.00816 ldvtp5=0.00012 wegidl=0.0544 "
    "pegisl=0.00571 leigbinv=0.0132 weta0=0.00544 petab=-0.000571 leu=0.018 wfgidl=0.0612 pfgisl=0.00734 "
    "lfprout=12 wk1=0.034 pk2=-0.000163 lk3=0.96 wk3b=0.034 pketa=-0.000384 lkgidl=0.0012 wkgisl=0.0068 "
    "pkt1=-0.000898 lkt1l=1.2e-11 wkt2=0.0015 plp=8.16e-10 llpe0=2.09e-09 wlpeb=6.8e-10 pminv=0.00163 "
    "lminvcv=0.0036 wmoin=1.02 pndep=1.39e+15 lnfactor=0.012 wngate=6.8e+18 pnigbacc=0.00816 lnigbinv=0.036 "
    "wnigc=0.068 pnoff=0.00816 lnsd=2.4e+18 wnsub=4.08e+15 pntox=0.00816 lpclm=0.0156 wpdiblc1=0.0265 "
    "ppdiblc2=7.02e-05 lpdiblcb=0.0012 wpdits=0.0068 ppditsd=0.00408 lphin=0.0006 wpigcd=0.034 "
    "ppoxedge=0.00816 lprt=0.12 wprwb=0.0068 pprwg=0.00816 lpscbe1=1.2e+06 wpscbe2=6.8e-08 ppvag=0.00408 "
    "lrdsw=2.4 wrdw=6.8 prgidl=0.00734 lrgisl=0.0096 wrsw=6.8 pteta0=8.16e-05 ltnfactor=0.0024 "
    "wtvfbsdoff=6.8e-05 ptvoff=8.16e-06 ltvoffcv=1.2e-05 wu0=0.00456 pua=8.16e-12 lua1=1.2e-11 wub=6.8e-21 "
    "pub1=-8.16e-21 luc=-5.58e-13 wuc1=-3.81e-12 pucs=0.0136 lucste=-5.73e-05 wud=6.8e+12 pud1=8.16e+07 "
    "lup=0.00012 wute=-0.102 pvbm=-0.0245 lvfbcv=-0.012 wvfbsdoff=0.0034 pvoff=-0.000653 lvoffcv=-0.0006 "
    "wvsat=5.44e+03 pvth0=0.00245 lw0=3e-08 wwr=0.068 pxj=1.22e-09 lxrcrg1=0.144 wxrcrg2=0.068 pxt=1.26e-09 ",
    {-1.64986798e-09, -1.85426024e-09, 2.46809537e-12, -4.26182304e-05, 4.14091251e-08, 4.77215514e-05},
    {{{-8.05592287e-09, 1.56147201e-05}, {-5.28730744e-09, -3.52957045e-05}, {2.584551e-11, 1.75939575e-06}}}};

// The same card in metres (BINUNIT=2), the terms in the third turn
const Reference kLeakageInMetres{
    "vd d 0 1.2\nvg g 0 1.1 ac 1\nvb b 0 -0.4\nvd2 d2 0 1.2\nvg2 g2 0 -2\nvb2 b2 0 -0.4\n.options temp=60\n",
    "igcmod=1 igbmod=1 toxe=1.5n toxref=2n pigcd=.5 vth0=.3 k1=.5 k2=-.02 agidl=1e-6 bgidl=1e9 agisl=2e-6 "
    "bgisl=8e8 cgisl=.4 egisl=.7 rgisl=.8 kgisl=.1 fgisl=.9 gidlmod=1 kgidl=.1 fgidl=.9 rgidl=.9 minvcv=.3 "
    "cvchargemod=1 voffcv=-.05 tvoffcv=1e-3 tvfbsdoff=1e-3 vfbsdoff=.05 cgsl=1e-9 cgdl=1e-9 ckappad=.5 "
    "dvt0w=1 dvt1w=1e6 up=.3 lp=1e-7 mobmod=2 eu=1.5 b0=1e-7 b1=1e-7 ags=.1 dvtp0=1e-8 dvtp2=1e-9 dvtp3=1 "
    "dvtp4=1 pscbe1=1e8 pscbe2=1e-6 ngate=1e20 nsd=2e20 cgidl=.4 a2=.9 version=4.8.3 "
    "binunit=2 pa0=8.16e-15 la1=6e-10 wacde=6.8e-08 pagidl=8.16e-21 lagisl=2.4e-14 wags=6.8e-09 "
    "paigbacc=1.11e-16 laigbinv=1.33e-10 waigc=9.25e-10 paigd=1.11e-16 laigs=1.63e-10 wat=0.00224 "
    "pb0=8.16e-22 lb1=1.2e-15 wbgidl=68 pbgisl=6.53e-06 lbigbacc=2.05e-11 wbigbinv=6.45e-11 pbigc=1.4e-17 "
    "lbigd=2.05e-11 wbigs=1.16e-10 pcdsc=1.96e-18 lcdscb=1.2e-12 wcdscd=6.8e-12 pcf=8.16e-25 lcgdl=1.2e-17 "
    "wcgidl=2.72e-08 pcgisl=3.26e-15 lcgsl=1.2e-17 wcigbacc=5.1e-09 pcigbinv=4.9e-17 lcigc=9e-10 "
    "wcigd=5.1e-09 pcigs=6.12e-16 lcit=1.2e-12 wckappad=3.4e-08 pckappas=4.9e-15 lclc=1.2e-15 wcle=4.08e-08 "
    "pdelta=8.16e-17 ldrout=6.72e-09 wdsub=3.81e-08 pdvt0=1.8e-14 ldvt0w=1.2e-08 wdvt1=3.6e-08 "
    "pdvt1w=8.16e-09 ldvt2=-3.84e-10 wdvt2w=-2.18e-09 pdvtp0=8.16e-23 ldvtp1=6e-09 wdvtp2=6.8e-17 "
    "pdvtp3=8.16e-15 ldvtp4=1.2e-08 wdvtp5=6.8e-10 pegidl=6.53e-15 legisl=8.4e-09 weigbinv=7.48e-08 "
    "peta0=6.53e-16 letab=-8.4e-10 weu=1.02e-07 pfgidl=7.34e-15 lfgisl=1.08e-08 wfprout=6.8e-05 pk1=4.08e-15 "
    "lk2=-2.4e-10 wk3=5.44e-06 pk3b=4.08e-15 lketa=-5.64e-10 wkgidl=6.8e-09 pkgisl=8.16e-16 lkt1=-1.32e-09 "
    "wkt1l=6.8e-17 pkt2=1.8e-16 llp=1.2e-15 wlpe0=1.18e-14 plpeb=8.16e-23 lminv=2.4e-09 wminvcv=2.04e-08 "
    "pmoin=1.22e-13 lndep=2.04e+09 wnfactor=6.8e-08 pngate=8.16e+05 lnigbacc=1.2e-08 wnigbinv=2.04e-07 "
    "pnigc=8.16e-15 lnoff=1.2e-08 wnsd=1.36e+13 pnsub=490 lntox=1.2e-08 wpclm=8.84e-08 ppdiblc1=3.18e-15 "
    "lpdiblc2=1.03e-10 wpdiblcb=6.8e-09 ppdits=8.16e-16 lpditsd=6e-09 wphin=3.4e-09 ppigcd=4.08e-15 "
    "lpoxedge=1.2e-08 wprt=6.8e-07 pprwb=8.16e-16 lprwg=1.2e-08 wpscbe1=6.8 ppscbe2=8.16e-21 lpvag=6e-09 "
    "wrdsw=1.36e-05 prdw=8.16e-13 lrgidl=1.08e-08 wrgisl=5.44e-08 prsw=8.16e-13 lteta0=1.2e-10 "
    "wtnfactor=1.36e-08 ptvfbsdoff=8.16e-18 ltvoff=1.2e-11 wtvoffcv=6.8e-11 pu0=5.47e-16 lua=1.2e-17 "
    "wua1=6.8e-17 pub=8.16e-34 lub1=-1.2e-26 wuc=-3.16e-18 puc1=-4.57e-25 lucs=2e-08 wucste=-3.25e-10 "
    "pud=0.816 lud1=120 wup=6.8e-10 pute=-1.22e-14 lvbm=-3.6e-08 wvfbcv=-6.8e-08 pvfbsdoff=4.08e-16 "
    "lvoff=-9.6e-10 wvoffcv=-3.4e-09 pvsat=6.53e-10 lvth0=3.6e-09 ww0=1.7e-13 pwr=8.16e-15 lxj=1.8e-15 "
    "wxrcrg1=8.16e-07 pxrcrg2=8.16e-15 lxt=1.86e-15 ",
    {-1.65218238e-09, -1.85213813e-09, 2.47826588e-12, -4.26224878e-05, 4.14046508e-08, 4.77285521e-05},
    {{{-8.05686596e-09, 1.56147831e-05}, {-5.28284436e-09, -3.52959003e-05}, {2.59502635e-11, 1.75943424e-06}}}};

}  // namespace

// Each name reaches its own parameter, with the unit of BINUNIT=1 and of
// BINUNIT=2.
TEST(BSIM4Binning, EveryTermAddsToItsParameter) {
    for (const auto& [name, member] : kTerms) {
        const std::string n = name;
        // A doping in cm^-3, else a number that no check changes
        const Real base = n == "ndep" || n == "nsd" || n == "ngate" ? 1e17 : 0.5;
        const Real a = 0.01 * base, b = 0.02 * base, c = 0.003 * base;
        const Real expected = base + a / kLeff + b / kWeff + c / (kLeff * kWeff);
        const auto micrometres = binned({{n, base}, {"l" + n, a}, {"w" + n, b}, {"p" + n, c}});
        EXPECT_NEAR(micrometres.*member, expected, 1e-12 * base) << name;
        const auto metres = binned({{n, base}, {"l" + n, a * 1e-6}, {"w" + n, b * 1e-6}, {"p" + n, c * 1e-12},
                                    {"binunit", 2.0}});
        EXPECT_NEAR(metres.*member, expected, 1e-12 * base) << name;
    }
}

TEST(BSIM4Binning, IsAppliedOnce) {
    auto p = binned({{"vth0", 0.4}, {"lvth0", 0.012}, {"lu0", 1e-3}, {"leu", 0.012}});
    EXPECT_NEAR(p.vth0, 0.5, 1e-12);
    // U0 and EU of this card are the defaults of the polarity
    EXPECT_NEAR(p.u0, 0.067 + 1e-3 / kLeff, 1e-12);
    EXPECT_NEAR(p.eu, 1.67 + 0.1, 1e-12);
    p.compute_derived_params();
    EXPECT_NEAR(p.vth0, 0.5, 1e-12);
    EXPECT_NEAR(p.u0, 0.067 + 1e-3 / kLeff, 1e-12);
    EXPECT_NEAR(p.eu, 1.67 + 0.1, 1e-12);
    const auto hole = binned({{"lu0", 1e-3}, {"laigc", 1.2e-4}}, true);
    EXPECT_NEAR(hole.u0, 0.025 + 1e-3 / kLeff, 1e-12);
    EXPECT_NEAR(hole.aigc, 9.80e-3 + 1e-3, 1e-12);
}

// b4set.c: a term of GISL that the card does not give is that of GIDL
TEST(BSIM4Binning, GislTakesTheTermsOfGidl) {
    const auto p = binned({{"agidl", 1e-9}, {"lagidl", 0.12e-9}, {"wagidl", 0.68e-9}, {"wagisl", 0.0},
                           {"egisl", 0.9}, {"legidl", 0.012}});
    EXPECT_NEAR(p.agidl, 3e-9, 1e-20);
    EXPECT_NEAR(p.agisl, 2e-9, 1e-20);
    EXPECT_NEAR(p.egidl, 0.9, 1e-12);
    EXPECT_NEAR(p.egisl, 1.0, 1e-12);
}

// b4set.c: the terms of AIGSD count for source and drain, and those of AIGS
// and AIGD do not, unless the card gives AIGS or AIGD and not AIGSD
TEST(BSIM4Binning, TermsOfTheOverlapTunnelling) {
    std::vector<std::string> unused;
    auto p = binned({{"laigsd", 1.2e-4}, {"laigs", 12.0}}, false, &unused);
    EXPECT_NEAR(p.aigs, 1.36e-2 + 1e-3, 1e-12);
    EXPECT_NEAR(p.aigd, 1.36e-2 + 1e-3, 1e-12);
    EXPECT_EQ(unused, std::vector<std::string>{"laigs"});

    unused.clear();
    p = binned({{"aigs", 0.01}, {"laigsd", 12.0}, {"laigs", 1.2e-4}, {"laigd", 2.4e-4}}, false, &unused);
    EXPECT_NEAR(p.aigs, 0.011, 1e-12);
    EXPECT_NEAR(p.aigd, 1.36e-2 + 2e-3, 1e-12);
    EXPECT_EQ(unused, std::vector<std::string>{"laigsd"});
}

// A parameter that the card leaves out and that follows from others has no
// value for a term to change (b4temp.c): K1 and K2 from the doping, and VFB
// from VTH0 or the reverse
TEST(BSIM4Binning, TermsOfComputedParameters) {
    const auto plain = binned({{"vth0", 0.4}});
    const auto terms = binned({{"vth0", 0.4}, {"lk1", 0.1}, {"lk2", 0.1}, {"lvfb", 0.1}, {"lgamma1", 0.1}});
    EXPECT_DOUBLE_EQ(terms.k1, plain.k1);
    EXPECT_DOUBLE_EQ(terms.k2, plain.k2);
    EXPECT_DOUBLE_EQ(terms.poly_onset, plain.poly_onset);
    const auto flat_band = binned({{"k1", 0.5}});
    const auto shifted = binned({{"k1", 0.5}, {"lvth0", 0.1}, {"lvfb", 0.1}});
    EXPECT_DOUBLE_EQ(shifted.vth0, flat_band.vth0);
}

// U0 above 1 is in cm^2/Vs, and so are its terms; the terms of a doping have
// the rule of the doping (b4mpar.c)
TEST(BSIM4Binning, UnitsOfTheTerms) {
    EXPECT_NEAR(binned({{"u0", 300.0}, {"lu0", 12.0}}).u0, 0.04, 1e-12);
    EXPECT_NEAR(binned({{"ndep", 1e23}, {"lndep", 1.2e21}}).ndep, 1.1e17, 1e6);
}

TEST(BSIM4Binning, NamesThatAreNotUsed) {
    std::vector<std::string> unused;
    binned({{"lmin", 1e-7}, {"lmax", 2e-7}, {"wmin", 1e-7}, {"wmax", 1e-5}, {"lvth0", 0.0}, {"lalpha0", 1.0},
            {"ltoxe", 1.0}, {"pqqq", 1.0}}, false, &unused);
    std::ranges::sort(unused);
    EXPECT_EQ(unused, (std::vector<std::string>{"lalpha0", "ltoxe", "pqqq"}));
}

TEST(BSIM4Binning, SizeWithoutAChannel) {
    BSIM4Params p = devices::bsim4_params_from_model({{"lint", 1e-7}, {"lvth0", 0.1}, {"version", 4.83}}, "m");
    p.l = 0.15e-6;
    EXPECT_THROW(p.compute_derived_params(), std::domain_error);
}

class BSIM4BinningAgainstNgspice : public testing::TestWithParam<const Reference*> {};

TEST_P(BSIM4BinningAgainstNgspice, Currents) {
    const Reference& r = *GetParam();
    std::string netlist = "t\n" + std::string(r.sources) +
                          "m1 d g 0 b nm l=0.13u w=0.7u\nm2 d2 g2 0 b2 nm l=0.13u w=0.7u\n"
                          ".options reltol=1e-9 abstol=1e-15 gmin=1e-15 vntol=1e-12\n"
                          ".model nm nmos level=54 lint=5n wint=10n " + r.card + "\n.ac lin 1 1g 1g\n";
    int k = 0;
    for (const char* source : {"vd", "vg", "vb", "vd2", "vg2", "vb2"}) {
        netlist += "h" + std::to_string(k) + " o" + std::to_string(k) + " 0 " + source + " 1\n";
        ++k;
    }
    parser::NetlistParser parser;
    auto parsed = parser.parse_string(netlist + ".end\n");
    const auto node = [&](int i) { return parsed.circuit->get_node_id("o" + std::to_string(i)) - 1; };

    solvers::apply_temperature_to_devices(*parsed.circuit, parsed.config.temperature);
    solvers::DCSolver dc(*parsed.circuit, parsed.config);
    DenseVector x;
    SolverStats stats;
    ASSERT_EQ(dc.solve(x, stats), ConvergenceStatus::SUCCESS);
    for (int i = 0; i < 6; ++i) {
        // 2e-5 of the current, or the rounding of the gate's branch equations
        EXPECT_NEAR(x.at(node(i)), r.dc[i], 2e-5 * std::abs(r.dc[i]) + 2e-15) << i;
    }
    solvers::ACSolver ac(*parsed.circuit, parsed.config);
    const auto sweep = ac.solve();
    ASSERT_EQ(sweep.status, ConvergenceStatus::SUCCESS);
    for (int i = 0; i < 3; ++i) {
        const auto value = sweep.frequency_points.at(0).solution.at(node(i));
        EXPECT_NEAR(std::abs(value - r.ac[i]), 0.0, 2e-5 * std::abs(r.ac[i])) << i;
    }
}

INSTANTIATE_TEST_SUITE_P(Cards, BSIM4BinningAgainstNgspice,
                         testing::Values(&kBiasDependentResistance, &kLeakage, &kLeakageInMetres));
