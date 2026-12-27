// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/measure/analysis_measures.hpp
#pragma once

#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/core/matrix_types.hpp"
#include "kirimaspice/core/types.hpp"
#include "kirimaspice/solvers/ac_solver.hpp"
#include "kirimaspice/solvers/transient_solver.hpp"

#include <map>
#include <set>
#include <string>
#include <vector>

namespace kirimaspice::measure {

/// What a PARAM measure may name beside the measures of its analysis: the
/// global parameters and the functions of the netlist
/// (SimulationConfig::global_params and global_funcs)
struct MeasureNames {
    std::map<std::string, Real> parameters;
    std::map<std::string, std::string> functions;
};

// The .MEASURE lines of one analysis among `measures`, each evaluated on the
// result of that analysis (MeasureEngine::evaluate), in the order of the
// netlist. A signal is v(<node>), v(<n1>,<n2>) or i(<voltage source>), as
// .TF and .SENS read their outputs (solvers::output_signal). A measure that
// cannot be evaluated is in the list with `success` false and its reason.
//
// A PARAM measure is evaluated after the others of its analysis, in the
// order of the netlist, as ngspice-45.2 does: it may name a measure of the
// same analysis that stands after it, and a PARAM before it, and it fails
// when it names a measure that failed or a PARAM after it. A measure hides
// a parameter of its name. A PARAM of several analyses
// (MeasureConfig::combined) is not in these lists: combined_measures().
// `waveforms` are those that the commands of a .CONTROL block have computed
// (AnalysisRequest::waveforms), of real numbers.

/// .MEASURE TRAN: x is the time
std::vector<MeasureResult> transient_measures(const std::vector<MeasureConfig>& measures,
                                              const circuit::CircuitGraph& circuit,
                                              const solvers::TransientResult& result,
                                              const MeasureNames& names = {},
                                              const ComputedWaveforms& waveforms = {});

/// .MEASURE DC: x is the value of the swept source. A sweep whose values
/// fall is measured on its points in their order, along -x: RISE and FALL
/// are those of the points as they were swept, and a delay and an integral
/// come out negative. A nested sweep is measured once for each value of its
/// outer source, on the inner sweep of the first source at that value, as
/// the single sweep with the outer source fixed there would be: the list
/// holds the measures of each inner sweep after those of the one before,
/// each with outer_sweep_value, and a PARAM names the measures of its own
/// inner sweep.
std::vector<MeasureResult> dc_sweep_measures(const std::vector<MeasureConfig>& measures,
                                             const circuit::CircuitGraph& circuit,
                                             const DCSweepResult& result,
                                             const MeasureNames& names = {},
                                             const ComputedWaveforms& waveforms = {});

/// .MEASURE AC: x is the frequency. A signal names a part of the complex
/// value by the letters after its v or i, as .PRINT AC does
/// (solvers::ac_part): vdb, vm, vp (radians), vr, vi; v(out) alone is the
/// real part, as in ngspice-45.2.
std::vector<MeasureResult> ac_measures(const std::vector<MeasureConfig>& measures,
                                       const circuit::CircuitGraph& circuit,
                                       const solvers::ACResult& result,
                                       const MeasureNames& names = {},
                                       const ComputedWaveforms& waveforms = {});

/// Those of one request that have an x of their own (MeasureConfig::over), and whose
/// signals are all among `waveforms`. An x that falls is measured as that of a DC
/// sweep, and one that does neither gives no value.
std::vector<MeasureResult> command_measures(const std::vector<MeasureConfig>& measures,
                                            const MeasureNames& names,
                                            const ComputedWaveforms& waveforms);

/// Marks the PARAM measures that name a measure of another analysis, or a
/// PARAM that does (MeasureConfig::combined). A name is that of a measure of
/// the same analysis first.
void mark_combined_measures(std::vector<MeasureConfig>& measures);

/// The analyses whose waveforms a combined measure needs, followed through
/// the measures that it names
std::set<SimMode> analyses_needed(const std::vector<MeasureConfig>& measures, const MeasureConfig& combined);

/// The combined measures, in the order of the netlist, from what the
/// analyses gave (`measured`, the lists of the functions above; of two
/// results with one name the later counts). One fails when it names a
/// measure without a value, one that a nested sweep gave several values, or
/// one that two other analyses have.
std::vector<MeasureResult> combined_measures(const std::vector<MeasureConfig>& measures,
                                             const std::map<SimMode, std::vector<MeasureResult>>& measured,
                                             const MeasureNames& names = {});

}  // namespace kirimaspice::measure
