// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// BSIM3v3.3 (LEVEL 8 and 49) against reference runs of ngspice-47, made on
// 2026-12-24 with
//
//   VD d 0 ... / VG g 0 ... / VB b 0 ... / M1 d g 0 b mm <instance>
//   .model mm nmos level=8 <card>          (pmos for the P device)
//   .options temp=<temperature> gmin=1e-15 reltol=1e-9 abstol=1e-18 vntol=1e-12
//
// The values are the device's own (@m1[id], @m1[gm], ...), and the noise is
// that of .noise at 1 THz (thermal) and 1 Hz (flicker). Voltages, currents
// and thresholds of the P device are written in its own polarity here.

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "kirimaspice/devices/bsim3_core.hpp"
#include "kirimaspice/devices/device_evaluation_error.hpp"
#include "kirimaspice/devices/mosfet_bsim3.hpp"
#include "kirimaspice/parser/netlist_parser.hpp"
#include "kirimaspice/solvers/dc_solver.hpp"

using namespace kirimaspice;
using devices::BSIM3Core;
using devices::BSIM3Params;
using devices::BSIM3Voltages;

namespace {

TEST(BSIM3Diagnostics, TemperatureInKelvinKeepsSixDecimalPlaces) {
    BSIM3Params card;
    card.at = 1e6;  // VSAT - AT * (T / TNOM - 1) is negative at 350 K.
    BSIM3Core device(card, false);
    try {
        device.set_temperature(350.0);
        FAIL() << "Expected a nonpositive saturation velocity";
    } catch (const devices::DeviceEvaluationError& error) {
        EXPECT_TRUE(std::string(error.what()).ends_with(" at 350.000000 K")) << error.what();
    }
}

#define SHORT_CARD "tox=4e-9 vth0=0.45 k1=0.5 k2=0.01 nch=2.3e17 vsat=1e5"

struct ChannelPoint {
    Real vgs, vds, vbs;
    Real id, gm, gds, gmbs, vth, vdsat;
};
struct ChannelCase {
    const char* name;
    const char* card;
    const char* instance;
    bool p_channel;
    Real celsius;
    std::vector<ChannelPoint> points;
};
struct ChargePoint {
    Real vgs, vds, vbs;
    Real qg, qd, qb, cgg, cgd, dqg_dvbs;
};
struct ChargeCase {
    int capmod;
    Real xpart;
    std::vector<ChargePoint> points;
};
struct JunctionPoint {
    Real vbd, vbs;
    Real ibd, ibs, cbd, cbs;
};
struct JunctionCase {
    const char* card;
    Real celsius;
    std::vector<JunctionPoint> points;
};
struct NoisePoint {
    Real vgs, vds, vbs;
    Real thermal, flicker;
};
struct NoiseCase {
    int noimod;
    std::vector<NoisePoint> points;
};

// clang-format off
const ChannelCase kChannel[] = {
    {"Defaults", "", "w=10u l=1u", false, 27,
     {
         {0.5, 0.1, 0, 1.03887507e-20, 2.56888774e-19, 5.56746676e-21, 2.46064011e-19, 1.81647614, 0.0277057724},
         {1, 0.05, 0, 2.28059748e-15, 5.63915904e-14, 7.31268284e-15, 4.80708822e-14, 1.8165145, 0.0277057741},
         {2, 1, 0, 1.13157814e-05, 0.000108477702, 9.66604235e-07, 7.31562934e-05, 1.81578573, 0.120113065},
         {3, 3, 0, 0.000327952238, 0.000465312681, 6.72461945e-06, 0.0002725148, 1.81425148, 0.577170254},
         {2, 1, -2, 5.04779448e-14, 1.48793236e-12, 9.81482953e-15, 3.6699936e-13, 2.60522781, 0.0390490629},
     }},
    {"Short", SHORT_CARD, "w=2u l=0.25u", false, 27,
     {
         {0.2, 1, 0, 1.04487072e-11, 3.43113736e-10, 6.61000142e-12, 9.12446475e-11, 0.600788476, 0.043516549},
         {0.45, 1, 0, 3.45539587e-08, 1.07549335e-06, 2.13470061e-08, 2.64179101e-07, 0.600788476, 0.0438302626},
         {0.8, 0.05, 0, 1.85105777e-05, 0.000112791759, 0.000306076213, 2.98263304e-05, 0.60870322, 0.180132209},
         {1.2, 0.6, 0, 0.00028362676, 0.000685854902, 7.84413012e-05, 0.000175547691, 0.604121, 0.416393346},
         {1.8, 1.8, 0, 0.000864942207, 0.00092840329, 6.60173238e-05, 0.000227021169, 0.594123428, 0.695705066},
         {1.8, 1.8, -1, 0.000679988388, 0.000894342395, 6.6206169e-05, 0.000152456388, 0.778322225, 0.683207416},
         {1.2, 0.6, 0.4, 0.000340509265, 0.00071150791, 9.35865645e-05, 0.000113833853, 0.526050546, 0.430928978},
         {1.8, -0.6, -1, -0.000977189013, -0.000505688691, 0.00159819913, -0.000163752006, 0.690556014, 0.948245983},
     }},
    {"Narrow", SHORT_CARD " dvt0w=2 dvt1w=1e6 dvt2w=-0.3 k3=20 k3b=2 w0=1e-6 nlx=1e-7 dwg=1e-8 dwb=2e-8 b0=1e-7 b1=2e-8 wint=2e-8 lint=1e-8 wl=1e-15 ww=2e-15 ll=1e-15", "w=0.6u l=0.25u", false, 27,
     {
         {0.6, 1, 0, 9.12385344e-06, 0.000111980885, 3.93463768e-06, 1.64990373e-05, 0.472722261, 0.127412236},
         {1.2, 0.6, -1, 8.96558221e-05, 0.000196745925, 3.11713665e-05, 1.52281323e-05, 0.578472743, 0.435955552},
         {1.8, 1.8, 0, 0.000287890989, 0.000252825777, 2.41866955e-05, 4.08521363e-05, 0.463567049, 0.680641459},
     }},
    {"Mobility2", SHORT_CARD " mobmod=2 ua=3e-9 ub=1e-18 uc=1e-10", "w=2u l=0.25u", false, 27,
     {
         {0.8, 0.05, 0, 2.94388465e-05, 0.000170256654, 0.000475027386, 3.99757156e-05, 0.60870322, 0.166516117},
         {1.8, 1.8, -1, 0.000884298629, 0.00100503289, 7.34475515e-05, 0.000113520682, 0.778322225, 0.583505444},
     }},
    {"Mobility3", SHORT_CARD " mobmod=3 ngate=1e20 rdsw=300 prwg=0.1 prwb=-0.3 wr=0.8", "w=2u l=0.25u", false, 27,
     {
         {0.8, 0.05, 0, 1.59595696e-05, 9.69844306e-05, 0.000263984126, 2.62835607e-05, 0.60870322, 0.171616731},
         {1.8, 0.6, -1, 0.000434385414, 0.000463731807, 0.000300480936, 9.66964889e-05, 0.79706737, 0.680284014},
         {1.8, 1.8, 0, 0.000690054578, 0.000676897501, 5.55327429e-05, 0.000158072554, 0.594123428, 0.723487331},
     }},
    {"OutputResistance", SHORT_CARD " pclm=0.7 pdiblc1=0.5 pdiblc2=0.01 pdiblcb=-0.2 drout=0.4 pscbe1=3e8 pscbe2=1e-6 pvag=2 a1=0.1 a2=0.8 a0=1.5 ags=0.3 keta=-0.02 delta=0.02", "w=2u l=0.25u", false, 27,
     {
         {0.6, 1.8, 0, 7.30609159e-06, 0.000159052876, 5.77701309e-06, 3.37264057e-05, 0.574630731, 0.0656917147},
         {1.2, 0.3, 0, 0.000222211238, 0.000459226882, 0.000346087735, 0.000126402349, 0.60337161, 0.380536009},
         {1.2, 2.5, 0, 0.000390678641, 0.000741966953, 8.47400021e-05, 0.000139190491, 0.561218321, 0.396822248},
         {1.8, 2.5, -1, 0.00074713082, 0.000835102097, 0.000120046398, 0.000103971436, 0.716626142, 0.648056257},
     }},
    {"Subthreshold", SHORT_CARD " voff=-0.12 nfactor=1.4 cit=1e-3 cdsc=1e-3 cdscb=2e-4 cdscd=3e-4 eta0=0.12 etab=-0.1 dsub=0.4", "w=2u l=0.25u", false, 27,
     {
         {0, 1.8, 0, 2.52427412e-12, 7.07220274e-11, 2.93940143e-12, 1.71955773e-11, 0.557386204, 0.0434672072},
         {0.3, 0.05, 0, 1.14367654e-09, 3.17533763e-08, 7.58072187e-09, 8.36219371e-09, 0.607682742, 0.0435418425},
         {0.3, 1.8, -1, 9.21692983e-11, 2.7054628e-09, 1.77389457e-10, 3.5966654e-10, 0.711596529, 0.0479073938},
     }},
    {"Hot", SHORT_CARD " tnom=50 kt1=-0.2 kt1l=1e-8 kt2=0.1 ute=-2 ua1=1e-9 ub1=-1e-18 uc1=1e-10 at=5e4 prt=100 rdsw=300", "w=2u l=0.25u", false, 125,
     {
         {0.3, 1.8, 0, 8.16440202e-09, 1.97339316e-07, 3.88592309e-09, 4.50217889e-08, 0.550379532, 0.0576442461},
         {1.2, 0.6, 0, 0.00020838112, 0.000446396223, 7.00368514e-05, 0.000100779525, 0.56011285, 0.488214948},
         {1.8, 1.8, -1, 0.000500244254, 0.000600826868, 4.87507136e-05, 7.93995302e-05, 0.711812262, 0.814685886},
     }},
    {"Binned", SHORT_CARD " u0=0.04 lvth0=0.02 wvth0=-0.01 pvth0=0.003 lk1=0.05 wu0=0.001 lvsat=1e3 pketa=0.002 lpclm=0.1 wint=3e-8 lint=2e-8", "w=2u l=0.25u", false, 60,
     {
         {0.6, 1, 0, 1.8114977e-08, 5.0896101e-07, 1.15721925e-08, 1.81142508e-07, 0.759872103, 0.0471835911},
         {1.8, 1.8, -1, 0.000285687882, 0.00055566465, 4.52396142e-05, 0.000134979231, 1.01765969, 0.635826889},
     }},
    {"PChannelCold", "tox=4e-9 vth0=-0.45 k1=0.55 k2=0.01 nch=3e17 vsat=9e4 u0=90 rdsw=500", "w=4u l=0.25u m=2", true, -40,
     {
         {0.4, 1.8, 0, 4.6841246e-10, 1.92150854e-08, 2.19415287e-10, 5.48886739e-09, 0.626392417, 0.0342520577},
         {1.2, 0.3, 0, 0.000189002729, 0.000382693264, 0.000360888467, 0.000135381307, 0.63684892, 0.48552595},
         {1.8, 1.8, -1, 0.000546738206, 0.000826292482, 5.06863918e-05, 0.000188518053, 0.843005732, 0.871182158},
     }},
};

const ChargeCase kCharge[] = {
    {0, 0,
     {
         {-1.5, 0.4, 0, -2.15820812e-15, 0, 2.15820812e-15, 4.31641625e-15, 0, -4.3164155e-15},
         {0.3, 1, -1, 2.77770583e-15, 0, -2.77770583e-15, 7.02065156e-16, 0, -7.020652e-16},
         {0.9, 0.2, 0, 4.13312715e-15, -7.93729917e-16, -2.29582194e-15, 4.15203262e-15, -1.35476882e-15, -3.11e-17},
         {1.8, 1.8, -1, 7.28129587e-15, -1.45135728e-15, -3.65290266e-15, 3.44181229e-15, 0, -7.96418e-17},
     }},
    {0, 0.5,
     {
         {-1.5, 0.4, 0, -2.15820812e-15, 0, 2.15820812e-15, 4.31641625e-15, 0, -4.3164155e-15},
         {0.3, 1, -1, 2.77770583e-15, 0, -2.77770583e-15, 7.02065156e-16, 0, -7.020652e-16},
         {0.9, 0.2, 0, 4.13312715e-15, -9.18652605e-16, -2.29582194e-15, 4.15203262e-15, -1.35476882e-15, -3.11e-17},
         {1.8, 1.8, -1, 7.28129587e-15, -1.8141966e-15, -3.65290266e-15, 3.44181229e-15, 0, -7.96418e-17},
     }},
    {0, 1,
     {
         {-1.5, 0.4, 0, -2.15820812e-15, 0, 2.15820812e-15, 4.31641625e-15, 0, -4.3164155e-15},
         {0.3, 1, -1, 2.77770583e-15, 0, -2.77770583e-15, 7.02065156e-16, 0, -7.020652e-16},
         {0.9, 0.2, 0, 4.13312715e-15, -2.55321556e-16, -2.29582194e-15, 4.15203262e-15, -1.35476882e-15, -3.11e-17},
         {1.8, 1.8, -1, 7.28129587e-15, 0, -3.65290266e-15, 3.44181229e-15, 0, -7.96418e-17},
     }},
    {1, 0,
     {
         {-1.5, 0.4, 0, -3.4032843e-15, 9.33006714e-32, 3.4032843e-15, 4.31641625e-15, 0, -4.3162715e-15},
         {0.3, 1, -1, 2.56857801e-15, -1.53932338e-24, -2.56857801e-15, 7.49303122e-16, 1.93603224e-24, -7.492763e-16},
         {0.9, 0.2, 0, 3.02754161e-15, -3.36736296e-16, -2.18570087e-15, 3.52196224e-15, 2.16936196e-17, -2.54995e-16},
         {1.8, 1.8, -1, 6.42483156e-15, -1.17599641e-15, -3.48484053e-15, 3.44181229e-15, 4.32131896e-17, -1.87305217e-16},
     }},
    {1, 0.5,
     {
         {-1.5, 0.4, 0, -3.4032843e-15, 7.77505595e-32, 3.4032843e-15, 4.31641625e-15, 0, -4.3162715e-15},
         {0.3, 1, -1, 2.56857801e-15, -1.92415422e-24, -2.56857801e-15, 7.49303122e-16, 1.93603224e-24, -7.492763e-16},
         {0.9, 0.2, 0, 3.02754161e-15, -4.2092037e-16, -2.18570087e-15, 3.52196224e-15, 2.16936196e-17, -2.54995e-16},
         {1.8, 1.8, -1, 6.42483156e-15, -1.46999552e-15, -3.48484053e-15, 3.44181229e-15, 4.32131896e-17, -1.87305217e-16},
     }},
    {1, 1,
     {
         {-1.5, 0.4, 0, -3.4032843e-15, 1.55501119e-31, 3.4032843e-15, 4.31641625e-15, 0, -4.3162715e-15},
         {0.3, 1, -1, 2.56857801e-15, -1.98502866e-33, -2.56857801e-15, 7.49303122e-16, 1.93603224e-24, -7.492763e-16},
         {0.9, 0.2, 0, 3.02754161e-15, 2.95822839e-31, -2.18570087e-15, 3.52196224e-15, 2.16936196e-17, -2.54995e-16},
         {1.8, 1.8, -1, 6.42483156e-15, 7.88860905e-31, -3.48484053e-15, 3.44181229e-15, 4.32131896e-17, -1.87305217e-16},
     }},
    {2, 0,
     {
         {-1.5, 0.4, 0, -3.4032843e-15, 9.32316471e-32, 3.4032843e-15, 4.31641625e-15, 0, -4.3162715e-15},
         {0.3, 1, -1, 2.54367118e-15, -1.54047869e-24, -2.54367118e-15, 7.60223908e-16, 1.93569807e-24, -7.60196717e-16},
         {0.9, 0.2, 0, 3.01567496e-15, -3.61156899e-16, -2.14189744e-15, 3.70912711e-15, -2.28326067e-16, -2.352305e-16},
         {1.8, 1.8, -1, 6.41065609e-15, -1.17662677e-15, -3.46987389e-15, 3.44689172e-15, 4.24538513e-17, -1.90759717e-16},
     }},
    {2, 0.5,
     {
         {-1.5, 0.4, 0, -3.4032843e-15, 7.77433682e-32, 3.4032843e-15, 4.31641625e-15, 0, -4.3162715e-15},
         {0.3, 1, -1, 2.54367118e-15, -1.92487978e-24, -2.54367118e-15, 7.60223908e-16, 1.93569807e-24, -7.60196717e-16},
         {0.9, 0.2, 0, 3.01567496e-15, -4.36888758e-16, -2.14189744e-15, 3.70912711e-15, -2.28326067e-16, -2.352305e-16},
         {1.8, 1.8, -1, 6.41065609e-15, -1.4703911e-15, -3.46987389e-15, 3.44689172e-15, 4.24538513e-17, -1.90759717e-16},
     }},
    {2, 1,
     {
         {-1.5, 0.4, 0, -3.4032843e-15, 1.5550831e-31, 3.4032843e-15, 4.31641625e-15, 0, -4.3162715e-15},
         {0.3, 1, -1, 2.54367118e-15, -2.17665977e-27, -2.54367118e-15, 7.60223908e-16, 1.93569807e-24, -7.60196717e-16},
         {0.9, 0.2, 0, 3.01567496e-15, -4.79051626e-17, -2.14189744e-15, 3.70912711e-15, -2.28326067e-16, -2.352305e-16},
         {1.8, 1.8, -1, 6.41065609e-15, -1.18674591e-18, -3.46987389e-15, 3.44689172e-15, 4.24538513e-17, -1.90759717e-16},
     }},
    {3, 0,
     {
         {-1.5, 0.4, 0, -3.14815599e-15, 8.8399215e-32, 3.14815599e-15, 4.31287181e-15, -9.0240855e-34, -4.3127285e-15},
         {0.3, 1, -1, 2.05659271e-15, -1.46931402e-24, -2.05659271e-15, 6.14595284e-16, 1.92203484e-24, -6.14573183e-16},
         {0.9, 0.2, 0, 2.44785787e-15, -2.92095577e-16, -1.73647428e-15, 3.18464001e-15, -1.36829988e-16, -1.522785e-16},
         {1.8, 1.8, -1, 5.45501965e-15, -1.04227484e-15, -2.84997721e-15, 3.20575396e-15, 3.9757189e-17, -9.61426167e-17},
     }},
    {3, 0.5,
     {
         {-1.5, 0.4, 0, -3.14815599e-15, 7.38162658e-32, 3.14815599e-15, 4.31287181e-15, -9.0240855e-34, -4.3127285e-15},
         {0.3, 1, -1, 2.05659271e-15, -1.8359571e-24, -2.05659271e-15, 6.14595284e-16, 1.92203484e-24, -6.14573183e-16},
         {0.9, 0.2, 0, 2.44785787e-15, -3.55691798e-16, -1.73647428e-15, 3.18464001e-15, -1.36829988e-16, -1.522785e-16},
         {1.8, 1.8, -1, 5.45501965e-15, -1.30252122e-15, -2.84997721e-15, 3.20575396e-15, 3.9757189e-17, -9.61426167e-17},
     }},
    {3, 1,
     {
         {-1.5, 0.4, 0, -3.14815599e-15, 1.47171077e-31, 3.14815599e-15, 4.31287181e-15, -9.0240855e-34, -4.3127285e-15},
         {0.3, 1, -1, 2.05659271e-15, -2.07628604e-27, -2.05659271e-15, 6.14595284e-16, 1.92203484e-24, -6.14573183e-16},
         {0.9, 0.2, 0, 2.44785787e-15, -3.07083151e-17, -1.73647428e-15, 3.18464001e-15, -1.36829988e-16, -1.522785e-16},
         {1.8, 1.8, -1, 5.45501965e-15, -9.74610025e-19, -2.84997721e-15, 3.20575396e-15, 3.9757189e-17, -9.61426167e-17},
     }},
};

const JunctionCase kJunction[] = {
    {SHORT_CARD, 27,
     {
         {-2, -2, -3e-15, -3.2e-15, 1.05417069e-14, 1.18149622e-14},
         {-1.2, -0.2, -2.2e-15, -1.39947409e-15, 1.18509475e-14, 1.67765229e-14},
         {0.5, 0.5, 2.4869813e-07, 2.98437756e-07, 1.9065e-14, 2.148e-14},
         {0.2, 0.7, 2.28095499e-12, 0.000680961838, 1.7226e-14, 2.2872e-14},
         {0.9, 0.9, 0.35609594, 0.374328096, 2.1517e-14, 2.4264e-14},
     }},
    {SHORT_CARD " js=1e-3 jsw=1e-9 nj=1.1 cj=1e-3 mj=0.4 pb=0.8 cjsw=3e-10 mjsw=0.3 pbsw=0.9 cjswg=5e-10 mjswg=0.25 pbswg=0.7", 27,
     {
         {-2, -2, -3.4e-14, -3.8e-14, 1.21607196e-14, 1.37948222e-14},
         {-1.2, -0.2, -3.32e-14, -3.61681338e-14, 1.36188466e-14, 1.96254586e-14},
         {0.5, 0.5, 1.37271232e-06, 1.54430136e-06, 2.25928571e-14, 2.57928571e-14},
         {0.2, 0.7, 3.61193239e-11, 0.00174463223, 2.01971429e-14, 2.763e-14},
         {0.9, 0.9, 0.386331797, 0.3981101, 2.57871429e-14, 2.94671429e-14},
     }},
    {SHORT_CARD " js=1e-3 jsw=1e-9 ijth=1e-6", 27,
     {
         {-2, -2, -3.4e-14, -3.8e-14, 1.05417069e-14, 1.18149622e-14},
         {-1.2, -0.2, -3.32e-14, -3.61842227e-14, 1.18509475e-14, 1.67765229e-14},
         {0.5, 0.5, 3.07422049e-06, 3.19200354e-06, 1.9065e-14, 2.148e-14},
         {0.2, 0.7, 7.29843595e-11, 1.0924704e-05, 1.7226e-14, 2.2872e-14},
         {0.9, 0.9, 1.85396213e-05, 1.86574044e-05, 2.1517e-14, 2.4264e-14},
     }},
    {SHORT_CARD " js=1e-3 jsw=1e-9 xti=4 tnom=40 tcj=1e-3 tpb=1e-3 tcjsw=5e-4 tpbsw=2e-3 tcjswg=2e-4 tpbswg=1e-3", 110,
     {
         {-2, -2, -2.48844505e-10, -2.79949819e-10, 1.0662921e-14, 1.19619303e-14},
         {-1.2, -0.2, -2.48843705e-10, -2.79292939e-10, 1.20468513e-14, 1.73405165e-14},
         {0.5, 0.5, 0.000939467012, 0.00105690039, 2.01591417e-14, 2.27503516e-14},
         {0.2, 0.7, 1.06093788e-07, 0.250777188, 1.80416567e-14, 2.43564923e-14},
         {0.9, 0.9, 0.844759019, 0.856537323, 2.2982455e-14, 2.5962633e-14},
     }},
};

const NoiseCase kNoise[] = {
    {1,
     {
         {0.4, 1, 0, 3.42170016e-27, 3.35434056e-20},
         {0.62, 1, 0, 1.3224869e-24, 6.48256844e-17},
         {1.2, 0.2, 0, 9.9204939e-24, 5.17101118e-15},
         {1.8, 1.8, -1, 1.05037545e-23, 2.58905569e-14},
     }},
    {2,
     {
         {0.4, 1, 0, 1.14591732e-27, 2.56212479e-23},
         {0.62, 1, 0, 6.96393666e-25, 3.98069044e-18},
         {1.2, 0.2, 0, 1.21232397e-23, 1.48229516e-17},
         {1.8, 1.8, -1, 1.47278258e-23, 1.47069606e-16},
     }},
    {3,
     {
         {0.4, 1, 0, 3.42170016e-27, 2.56212479e-23},
         {0.62, 1, 0, 1.3224869e-24, 3.98069044e-18},
         {1.2, 0.2, 0, 9.9204939e-24, 1.48229516e-17},
         {1.8, 1.8, -1, 1.05037545e-23, 1.47069606e-16},
     }},
    {4,
     {
         {0.4, 1, 0, 1.14591732e-27, 3.35434056e-20},
         {0.62, 1, 0, 6.96393666e-25, 6.48256844e-17},
         {1.2, 0.2, 0, 1.21232397e-23, 5.17101118e-15},
         {1.8, 1.8, -1, 1.47278258e-23, 2.58905569e-14},
     }},
    {5,
     {
         {0.4, 1, 0, 3.42170016e-27, 3.35434056e-20},
         {0.62, 1, 0, 1.3224869e-24, 6.48256844e-17},
         {1.2, 0.2, 0, 1.2561164e-23, 5.17101118e-15},
         {1.8, 1.8, -1, 1.05037545e-23, 2.58905569e-14},
     }},
    {6,
     {
         {0.4, 1, 0, 3.42170016e-27, 2.56212479e-23},
         {0.62, 1, 0, 1.3224869e-24, 3.98069044e-18},
         {1.2, 0.2, 0, 1.2561164e-23, 1.48229516e-17},
         {1.8, 1.8, -1, 1.05037545e-23, 1.47069606e-16},
     }},
};
// clang-format on

/// "name=value ..." with the suffixes n, u and p of an element line
std::map<std::string, Real> values(const std::string& text) {
    std::map<std::string, Real> result;
    std::istringstream in(text);
    for (std::string word; in >> word;) {
        const auto equals = word.find('=');
        std::size_t read = 0;
        const std::string number = word.substr(equals + 1);
        Real value = std::stod(number, &read);
        if (read < number.size()) value *= number[read] == 'u' ? 1e-6 : number[read] == 'n' ? 1e-9 : 1e-12;
        result[word.substr(0, equals)] = value;
    }
    return result;
}

BSIM3Params device(const std::string& card, const std::string& instance, bool p_channel = false) {
    std::vector<std::string> unused;
    BSIM3Params params = devices::bsim3_params_from_card(values(card), p_channel, &unused);
    EXPECT_TRUE(unused.empty()) << unused.front();
    for (const auto& [name, value] : values(instance)) {
        EXPECT_TRUE(devices::set_bsim3_instance_parameter(params, name, value)) << name;
    }
    return params;
}

void expect_relative(Real value, Real expected, Real tolerance, const std::string& what) {
    EXPECT_NEAR(value, expected, tolerance * std::abs(expected)) << what;
}

std::string at(Real vgs, Real vds, Real vbs) {
    std::ostringstream out;
    out << " at VGS " << vgs << ", VDS " << vds << ", VBS " << vbs;
    return out.str();
}

constexpr Real kBoltzmann = 1.38064852e-23;

}  // namespace

// ============================================================================
// Against ngspice-47
// ============================================================================

class BSIM3Channel : public ::testing::TestWithParam<ChannelCase> {};

// Drain current, conductances, threshold and saturation voltage. For VDS < 0
// ngspice gives the conductances with drain and source exchanged, and for
// VBS > 0 a gmbs that departs from the slope of its current by 3e-5; here
// they are those of the current in VGS, VDS and VBS.
TEST_P(BSIM3Channel, AgreesWithNgspice) {
    const auto& c = GetParam();
    const BSIM3Core core(device(c.card, c.instance, c.p_channel), c.p_channel, c.celsius + 273.15);
    for (const auto& p : c.points) {
        const auto op = core.evaluate({p.vgs, p.vds, p.vbs});
        const std::string where = at(p.vgs, p.vds, p.vbs);
        expect_relative(op.ids.value, p.id, 1e-6, "ID" + where);
        expect_relative(op.ids.slope[0], p.gm, 1e-6, "gm" + where);
        expect_relative(op.ids.slope[1], p.gds, 1e-6, "gds" + where);
        expect_relative(op.ids.slope[2], p.gmbs, 1e-6, "gmbs" + where);
        expect_relative(op.vth, p.vth, 1e-7, "VTH" + where);
        expect_relative(op.vdsat, p.vdsat, 1e-7, "VDSAT" + where);
    }
}
INSTANTIATE_TEST_SUITE_P(Cards, BSIM3Channel, ::testing::ValuesIn(kChannel),
                         [](const auto& info) { return std::string(info.param.name); });

// Charges of the channel and the gate's capacitances, for each CAPMOD and
// charge partition. The card has no overlap and no fringing capacitance.
// dQG/dVBS is a difference of ngspice's charges: its own derivative departs
// from them by up to 1e-3 of CGG.
TEST(BSIM3Reference, ChannelCharges) {
    for (const auto& c : kCharge) {
        std::ostringstream card;
        card << SHORT_CARD " cgso=0 cgdo=0 cf=0 capmod=" << c.capmod << " xpart=" << c.xpart;
        const BSIM3Core core(device(card.str(), "w=2u l=0.25u"), false);
        for (const auto& p : c.points) {
            const auto q = core.gate_charges({p.vgs, p.vds, p.vbs});
            const std::string where = card.str() + at(p.vgs, p.vds, p.vbs);
            const Real scale = 1e-6 * std::abs(p.qg), capacitance = 1e-6 * p.cgg;
            EXPECT_NEAR(q[devices::kBsim3Gate].value, p.qg, scale) << "QG, " << where;
            EXPECT_NEAR(q[devices::kBsim3Drain].value, p.qd, scale) << "QD, " << where;
            EXPECT_NEAR(q[devices::kBsim3Bulk].value, p.qb, scale) << "QB, " << where;
            const auto& slope = q[devices::kBsim3Gate].slope;
            EXPECT_NEAR(slope[0], p.cgg, capacitance) << "CGG, " << where;
            EXPECT_NEAR(slope[1], p.cgd, capacitance) << "CGD, " << where;
            EXPECT_NEAR(slope[2], p.dqg_dvbs, 1e-5 * p.cgg) << "dQG/dVBS, " << where;
        }
    }
}

// Currents and capacitances of the junctions. ngspice's current holds that
// of GMIN = 1e-15 S.
TEST(BSIM3Reference, Junctions) {
    for (const auto& c : kJunction) {
        const BSIM3Core core(device(c.card, "w=10u l=1u ad=10p as=12p pd=22u ps=24u"), false, c.celsius + 273.15);
        for (const auto& p : c.points) {
            const std::string where = std::string(c.card) + ", VBD " + std::to_string(p.vbd);
            const auto current = [&](bool source, Real v) { return core.junction_current(source, v).first + 1e-15 * v; };
            expect_relative(current(false, p.vbd), p.ibd, 1e-6, "IBD, " + where);
            expect_relative(current(true, p.vbs), p.ibs, 1e-6, "IBS, " + where);
            expect_relative(core.junction_charge(false, p.vbd).second, p.cbd, 1e-6, "CBD, " + where);
            expect_relative(core.junction_charge(true, p.vbs).second, p.cbs, 1e-6, "CBS, " + where);
        }
    }
}

// Thermal and flicker noise for each NOIMOD. ngspice's constants differ in
// the fourth digit between its noise and its currents.
TEST(BSIM3Reference, Noise) {
    for (const auto& c : kNoise) {
        const std::string card =
            SHORT_CARD " kf=1e-25 af=1.2 ef=1.1 rdsw=300 noimod=" + std::to_string(c.noimod);
        const BSIM3Core core(device(card, "w=2u l=0.25u"), false);
        for (const auto& p : c.points) {
            const auto noise = core.noise({p.vgs, p.vds, p.vbs});
            const std::string where = card + at(p.vgs, p.vds, p.vbs);
            expect_relative(4.0 * kBoltzmann * 300.15 * noise.thermal_conductance, p.thermal, 1e-6, "thermal, " + where);
            expect_relative(noise.flicker_power, p.flicker, 5e-4, "flicker, " + where);
        }
    }
}

// Impact ionization: ngspice's current of VB without that of GMIN and of the
// junctions, which is 1e-14 A each in reverse for a device without areas
TEST(BSIM3Reference, SubstrateCurrent) {
    struct Point { Real vgs, vds, vbs, isub; };
    const BSIM3Core core(device(SHORT_CARD " alpha0=1e-6 alpha1=5 beta0=25 rdsw=300", "w=2u l=0.25u"), false);
    for (const auto& p : {
             Point{0.6, 2, 0, 1.8709486e-10},
             Point{1.1, 3, 0, 4.8085802e-07},
             Point{1.1, 3, -1, 3.5963351e-07},
             Point{1.6, 4, -1, 1.0615877e-05}}) {
        const auto op = core.evaluate({p.vgs, p.vds, p.vbs});
        expect_relative(op.drain_substrate.value, p.isub, 1e-6, "ISUB" + at(p.vgs, p.vds, p.vbs));
        EXPECT_EQ(op.source_substrate.value, 0.0);
    }
}

// A CMOS inverter with series resistances: RSH NRD and RSH NRS are those of
// M parallel devices, and both polarities stamp the same solution.
TEST(BSIM3Reference, InverterWithSeriesResistances) {
    const char* netlist = R"(inverter
VDD vdd 0 1.8
VIN in 0 0.85
MP out in vdd vdd pch W=2u L=0.18u M=2 AD=1p AS=1p PD=5u PS=5u NRD=0.3 NRS=0.4
MN out in 0 0 nch W=2u L=0.18u AD=1p AS=1p PD=5u PS=5u NRD=0.3 NRS=0.3
.model nch nmos level=8 tox=4e-9 vth0=0.42 k1=0.5 k2=0.01 nch=2.3e17 u0=350 vsat=1.1e5 rdsw=180 lint=1e-8 wint=5e-9 pclm=1.1 rsh=60
.model pch pmos level=49 tox=4e-9 vth0=-0.42 k1=0.55 k2=0.02 nch=3e17 u0=90 vsat=9e4 rdsw=500 lint=1e-8 wint=5e-9 rsh=80
.options reltol=1e-9 abstol=1e-14 vntol=1e-12
.op
.end
)";
    parser::NetlistParser parser;
    const auto parsed = parser.parse_string(netlist);
    solvers::DCSolver solver(*parsed.circuit, parsed.config);
    DenseVector solution;
    SolverStats stats;
    ASSERT_EQ(solver.solve(solution, stats), ConvergenceStatus::SUCCESS);
    EXPECT_NEAR(solution[parsed.circuit->get_node_id("out") - 1], 0.333817301, 1e-7);
    EXPECT_NEAR(solver.get_branch_current("VDD").value(), -7.368373011e-05, 1e-10);
}

// ============================================================================
// Properties of the equations
// ============================================================================

namespace {

const char* const kConsistent[] = {
    SHORT_CARD,
    SHORT_CARD " mobmod=3 ngate=1e20 rdsw=300 prwg=0.1 prwb=-0.3 dwg=1e-8 dwb=2e-8 capmod=0",
    SHORT_CARD " mobmod=2 a1=0.1 a2=0.8 pvag=2 alpha0=1e-6 beta0=20 capmod=1 xpart=1",
    SHORT_CARD " cgsl=1e-10 cgdl=2e-10 ckappa=0.4 capmod=2 xpart=0.5",
};

}  // namespace

// The analytic derivatives of every current and charge are those of the value
TEST(BSIM3Equations, DerivativesFollowTheValues) {
    constexpr Real h = 1e-5;
    for (const char* card : kConsistent) {
        const BSIM3Core core(device(card, "w=2u l=0.25u ad=1p as=1p pd=5u ps=5u"), false);
        for (const Real vgs : {-0.7, 0.35, 0.6, 1.1, 1.8}) {
            for (const Real vds : {-1.3, -0.21, 0.13, 1.7}) {
                for (const Real vbs : {-1.6, -0.33, 0.21}) {
                    const auto quantities = [&](const BSIM3Voltages& v) {
                        const auto op = core.evaluate(v);
                        const auto q = core.charges(v);
                        return std::array{op.ids, op.drain_substrate, op.source_substrate, q[0], q[1], q[2], q[3]};
                    };
                    const auto here = quantities({vgs, vds, vbs});
                    for (std::size_t k = 0; k < 3; ++k) {
                        const auto moved = [&](Real d) {
                            return quantities({vgs + (k == 0) * d, vds + (k == 1) * d, vbs + (k == 2) * d});
                        };
                        const auto up = moved(h), down = moved(-h);
                        for (std::size_t i = 0; i < here.size(); ++i) {
                            const Real difference = (up[i].value - down[i].value) / (2.0 * h);
                            const Real floor = i < 3 ? 1e-9 : 1e-19;
                            EXPECT_NEAR(here[i].slope[k], difference, 1e-4 * std::abs(difference) + floor)
                                << card << at(vgs, vds, vbs) << ", quantity " << i << ", voltage " << k;
                        }
                    }
                }
            }
        }
    }
}

// The four charges sum to zero, and so do their derivatives
TEST(BSIM3Equations, ChargeIsConserved) {
    for (const char* card : kConsistent) {
        const BSIM3Core core(device(card, "w=2u l=0.25u ad=1p as=1p pd=5u ps=5u"), false);
        for (const Real vgs : {-1.0, 0.4, 1.8}) {
            for (const Real vds : {-1.0, 0.0, 1.8}) {
                const auto q = core.charges({vgs, vds, -0.5});
                const auto sum = q[0] + q[1] + q[2] + q[3];
                EXPECT_NEAR(sum.value, 0.0, 1e-28) << card;
                for (const Real slope : sum.slope) EXPECT_NEAR(slope, 0.0, 1e-28) << card;
            }
        }
    }
}

// The charges are the same with the threshold voltage of the current and with
// their own
TEST(BSIM3Equations, ChargesFromTheThresholdOfTheCurrent) {
    for (const char* card : kConsistent) {
        const BSIM3Core core(device(card, "w=2u l=0.25u ad=1p as=1p pd=5u ps=5u"), false);
        for (const BSIM3Voltages v : {BSIM3Voltages{0.4, 1.2, 0.0}, {1.8, 0.3, -0.7}, {1.8, -0.9, -1.0}, {-0.6, 1.0, 0.2}}) {
            const auto op = core.evaluate(v);
            const auto shared = core.charges(v, &op), own = core.charges(v);
            for (std::size_t i = 0; i < own.size(); ++i) {
                expect_relative(shared[i].value, own[i].value, 1e-13, card + at(v.vgs, v.vds, v.vbs));
                for (std::size_t j = 0; j < 3; ++j) {
                    EXPECT_NEAR(shared[i].slope[j], own[i].slope[j], 1e-27) << card << at(v.vgs, v.vds, v.vbs);
                }
            }
        }
    }
}

// Drain and source change places for VDS < 0
TEST(BSIM3Equations, ReversedDevice) {
    const BSIM3Core core(device(SHORT_CARD " alpha0=1e-6 beta0=20", "w=2u l=0.25u"), false);
    const auto forward = core.evaluate({1.5, 1.2, -0.4});
    const auto reversed = core.evaluate({0.3, -1.2, -1.6});
    EXPECT_NEAR(reversed.ids.value, -forward.ids.value, 1e-14 * forward.ids.value);
    EXPECT_NEAR(reversed.source_substrate.value, forward.drain_substrate.value,
                1e-12 * forward.drain_substrate.value);
    EXPECT_EQ(reversed.drain_substrate.value, 0.0);
}

// Without IJTH the exponential of a junction goes on along its tangent far
// above any current of a circuit, so that a Newton step cannot overflow
TEST(BSIM3Equations, JunctionCurrentStaysFinite) {
    const BSIM3Core core(device(SHORT_CARD " ijth=0", "w=2u l=0.25u ad=1p as=1p pd=5u ps=5u"), false);
    const auto [current, conductance] = core.junction_current(true, 100.0);
    EXPECT_TRUE(std::isfinite(current));
    EXPECT_TRUE(std::isfinite(conductance));
}

// ============================================================================
// The card
// ============================================================================

TEST(BSIM3Card, NamesOutsideTheModelAreReported) {
    std::vector<std::string> unused;
    devices::bsim3_params_from_card({{"vth0", 0.5}, {"toxe", 4e-9}, {"acm", 3.0}, {"nqsmod", 0.0}}, false, &unused);
    std::ranges::sort(unused);
    EXPECT_EQ(unused, (std::vector<std::string>{"acm", "toxe"}));
}

// The threshold follows from VFB on a card without VTH0, and K1 and K2 from
// GAMMA1 and GAMMA2 on a card without them
TEST(BSIM3Card, ThresholdFromFlatBand) {
    const BSIM3Core core(device("vfb=-0.9 k1=0.6 k2=0 nch=1.7e17", "w=10u l=10u"), false);
    const Real phi = 2.0 * 8.617087e-5 * 300.15 *
                     std::log(1.7e17 / (1.45e10 * std::exp(21.5565981 - (1.16 - 7.02e-4 * 300.15 * 300.15 / 1408.15) /
                                                                            (2.0 * 8.617087e-5 * 300.15))));
    EXPECT_NEAR(core.params().vth0, -0.9 + phi + 0.6 * std::sqrt(phi), 1e-12);
}

TEST(BSIM3Card, ValuesTheModelCannotTakeAreErrors) {
    for (const char* card : {"tox=0", "u0=-1", "mobmod=4", "capmod=5", "noimod=0", "lint=1e-6"}) {
        EXPECT_FALSE(device(card, "w=2u l=1u").validate()) << card;
        EXPECT_THROW(BSIM3Core(device(card, "w=2u l=1u"), false), std::domain_error) << card;
    }
    const std::string netlist = "t\nM1 d g 0 0 n1 W=2u L=1u\nVD d 0 1\nVG g 0 1\n.model n1 nmos level=8 lint=1u\n.op\n.end\n";
    parser::NetlistParser parser;
    EXPECT_THROW(parser.parse_string(netlist), parser::ParseError);
}

// A binning term of a doping has the unit of the doping, per cm^3 or, above
// the same limit, per m^3. Drain current and threshold of ngspice-47 (run of
// 2026-12-25) at VGS = VDS = 1 V and VBS = -0.5 V.
TEST(BSIM3Card, BinningTermsOfTheDopings) {
    const struct {
        const char* terms;
        Real id, vth;
    } cases[] = {
        {"", 3.516414291756e-09, 1.220059440069},
        {"lnch=1e16", 2.760134352818e-10, 1.321297361121},
        {"lnch=1e22", 2.760134352818e-10, 1.321297361121},
        {"wnch=1e22", 1.888331742276e-09, 1.244874919517},
        {"pnch=1e22", 1.003339113654e-09, 1.270026548832},
        {"ngate=5e19 lngate=5e18", 2.549030175026e-09, 1.220059440069},
        {"ngate=5e19 lngate=5e24", 2.549030175026e-09, 1.220059440069},
        {"ngate=5e19 pngate=5e24", 2.476271568016e-09, 1.220059440069},
    };
    for (const auto& c : cases) {
        const BSIM3Core core(device(std::string("nch=1.7e17 vth0=0.5 ") + c.terms, "w=2u l=0.5u"), false, 300.15);
        const auto op = core.evaluate({1.0, 1.0, -0.5});
        expect_relative(op.ids.value, c.id, 1e-6, std::string("ID with ") + c.terms);
        expect_relative(op.vth, c.vth, 1e-7, std::string("VTH with ") + c.terms);
    }
}

// The limits of the parameters hold with the binning terms added
TEST(BSIM3Card, BinnedValuesTheModelCannotTakeAreErrors) {
    for (const char* card : {"ngate=5e19 lngate=-1e20", "nch=1.7e17 lnch=-1e18", "vsat=8e4 wvsat=-1e6", "u0=0.05 lu0=-1"}) {
        EXPECT_THROW(BSIM3Core(device(card, "w=2u l=0.5u"), false), std::domain_error) << card;
    }
}

// A parameter set on a device moves the current as the same card does, and a
// value the model cannot take changes nothing
TEST(BSIM3Card, ParametersCanBeSet) {
    devices::MOSFET_BSIM3_N mosfet(0, "M1", 1, 2, 0, 0, device(SHORT_CARD, "w=2u l=0.25u"));
    const Real before = mosfet.get_drain_current(1.2, 1.0, 0.0);
    ASSERT_TRUE(mosfet.set_parameter("TOX", 4.2e-9));
    EXPECT_EQ(mosfet.get_parameter("tox"), 4.2e-9);
    const BSIM3Core other(device("tox=4.2e-9 vth0=0.45 k1=0.5 k2=0.01 nch=2.3e17 vsat=1e5", "w=2u l=0.25u"), false);
    EXPECT_EQ(mosfet.get_drain_current(1.2, 1.0, 0.0), other.evaluate({1.2, 1.0, 0.0}).ids.value);
    EXPECT_NE(mosfet.get_drain_current(1.2, 1.0, 0.0), before);
    EXPECT_FALSE(mosfet.set_parameter("TOX", 0.0));
    EXPECT_EQ(mosfet.get_parameter("TOX"), 4.2e-9);
    EXPECT_FALSE(mosfet.set_parameter("NOSUCH", 1.0));
}
