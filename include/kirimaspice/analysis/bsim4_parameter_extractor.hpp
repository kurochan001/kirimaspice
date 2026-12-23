// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/analysis/bsim4_parameter_extractor.hpp
// BSIM4 Parameter Extraction Engine
// Extracts BSIM4 model parameters from measurement data
#pragma once

#include "kirimaspice/core/types.hpp"
#include "kirimaspice/devices/mosfet_bsim4_params.hpp"
#include <cstdint>
#include <string>
#include <vector>

namespace kirimaspice::analysis {

/// BSIM4 parameter extractor
/// Fits model parameters to measured drain currents. The current of a trial is
/// that of the simulator: the operating point, at 27 °C, of a circuit that has
/// the transistor once for each measurement, with a voltage source at each
/// terminal.
class BSIM4ParameterExtractor {
public:
    /// Constructor
    /// @param measurement_data Measured I-V data points, kept by reference
    /// @param initial_params Model and size of the transistor, and the start
    ///        values of the parameters to extract
    BSIM4ParameterExtractor(const BSIM4MeasurementData& measurement_data,
                            const devices::BSIM4Params& initial_params);

    /// Minimize the RMS error of the drain current
    /// @param params_to_extract Names from VTH0, U0, K1, VSAT and PCLM, in
    ///        upper or lower case
    /// @return The fitted parameters. success is false, and message says why,
    ///         for a name that cannot be extracted, without measurements, and
    ///         when the search does not converge
    BSIM4ParameterExtractionResult extract(const std::vector<std::string>& params_to_extract);

private:
    /// A parameter that can be extracted, and the range of the search
    struct Parameter {
        const char* name;
        Real devices::BSIM4Params::*member;
        Real lower, upper;
        Real range() const { return upper - lower; }
    };
    static const Parameter kParameters[];

    /// Set the parameters from the coordinates of the search, 0 at the lower
    /// and 1 at the upper bound
    void apply(const std::vector<double>& position);
    /// Simulated minus measured drain current at each point [A]
    std::vector<Real> errors() const;
    const BSIM4MeasurementData& measurement_data_;
    devices::BSIM4Params params_;           ///< Present parameters
    std::vector<Parameter> parameters_;     ///< Those being extracted
};

} // namespace kirimaspice::analysis
