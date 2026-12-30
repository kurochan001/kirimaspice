// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/devices/triac.hpp
#pragma once
#include "kirimaspice/devices/thyristor.hpp"

namespace kirimaspice::devices {

/// TRIAC (Triode for Alternating Current)
/// Bidirectional thyristor for AC control and phase-control applications
///
/// Device structure:
/// - 3 terminals: MT1 (Main Terminal 1), MT2 (Main Terminal 2), Gate (G)
/// - Bidirectional pnpn structure (two antiparallel SCRs)
/// - Latching behavior in both directions: once triggered, remains ON until current drops below IH
///
/// The main path, gate and latch follow docs/spec/THYRISTOR.md.
///
/// Key features:
///   - Bidirectional voltage blocking: 100V-800V typical
///   - Bidirectional current capability: 1A-40A+
///   - Latching behavior in both directions (AC control)
///   - AC phase control (dimming, heating, motor speed control)
///   - Low ON-state voltage drop: 1-2V
///
/// Key parameters:
///   VBO = breakover voltage [V] (100-800V typical, both directions)
///   IGT = gate trigger current [A] (5-50mA typical, both directions)
///   IH  = holding current [A] (5-50mA typical, both directions)
///   VGT = gate trigger voltage [V] (0.7-1.5V typical)
///   RON = on-state resistance [Ω] (0.01-1Ω typical)
///   VTM = on-state voltage drop [V] (1-2V typical)
///   DV_DT = dv/dt rating [V/μs] (optional, for snubber circuit design)
///
/// Note: This is a simplified static model for educational/research purposes.
/// For production use, consider dynamic models with di/dt, dv/dt, commutation effects.
class TRIAC : public Thyristor {
public:
    TRIAC(DeviceId id, const std::string& name,
          NodeId mt2, NodeId mt1, NodeId gate,
          // Basic TRIAC parameters
          Real vbo = 400.0,      // Breakover voltage [V] (100-800V typical)
          Real igt = 20e-3,      // Gate trigger current [A] (5-50mA typical)
          Real ih = 10e-3,       // Holding current [A] (5-50mA typical)
          Real vgt = 1.0,        // Gate trigger voltage [V] (0.7-1.5V typical)
          Real ron = 0.1,        // On-state resistance [Ω] (0.01-1Ω typical)
          Real vtm = 1.5,        // On-state voltage drop [V] (1-2V typical)
          Real dv_dt = 10.0,     // dv/dt rating [V/μs] (optional, future use)
          // Temperature parameters
          Real tnom = 300.15);   // Nominal temperature [K] (27°C)

    ~TRIAC() override = default;

    Checkpoint checkpoint() override { return checkpoint_fields(*this); }

    // Parameter access
    std::optional<Real> get_parameter(const std::string& param_name) const override;
    bool set_parameter(const std::string& param_name, Real value) override;
    std::vector<std::string> get_perturbable_parameters() const override;

private:
    Real dv_dt_;   // dv/dt rating [V/us]
    Real tnom_;    // Nominal temperature [K]
};

} // namespace kirimaspice::devices
