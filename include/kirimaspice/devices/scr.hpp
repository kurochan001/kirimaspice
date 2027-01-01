// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/devices/scr.hpp
// Unified SCR (N/P) template class
#pragma once
#include "kirimaspice/devices/thyristor.hpp"
#include "kirimaspice/util/ascii.hpp"
#include <spdlog/spdlog.h>
#include <cmath>
#include <algorithm>

namespace kirimaspice::devices {

/// SCR Polarity type for template parameter
enum class SCRPolarity { N, P };

/// SCR (Silicon Controlled Rectifier) unified template
/// Unidirectional thyristor for AC-DC conversion and phase-control applications
///
/// Device structure:
/// - 3 terminals: T1, T2, Gate
/// - For N-type: T1=Anode, T2=Cathode, conducts A→K when triggered
/// - For P-type: T1=Cathode, T2=Anode, conducts K→A when triggered
/// - Unidirectional pnpn structure
/// - Latching behavior: once triggered, remains ON until current drops below IH
///
/// The main path, gate and latch follow docs/spec/THYRISTOR.md.
///
/// Key features:
///   - Unidirectional voltage blocking: 100V-1200V typical
///   - Unidirectional current capability: 1A-100A+
///   - Latching behavior (turn-on via gate, turn-off via current)
///   - AC phase control (rectifiers, motor speed control)
///   - Low ON-state voltage drop: 1-2V
///
/// Key parameters:
///   VBF = forward breakover voltage [V] (100-1200V typical)
///   IGT = gate trigger current [A] (5-50mA typical)
///   IH  = holding current [A] (5-50mA typical)
///   IL  = latching current [A] (typically 2-3× IH)
///   VGT = gate trigger voltage [V] (0.7-1.5V typical)
///   RON = on-state resistance [Ω] (0.01-1Ω typical)
///   VTM = on-state voltage drop [V] (1-2V typical)
///
template<SCRPolarity Pol>
class SCR : public Thyristor {
public:
    // Polarity-dependent constants
    static constexpr DeviceType device_type =
        (Pol == SCRPolarity::N) ? DeviceType::SCR_N : DeviceType::SCR_P;

    /// Constructor
    /// @param id Device ID
    /// @param name Device name
    /// @param t1 Terminal 1 (Anode for N-type, Cathode for P-type)
    /// @param t2 Terminal 2 (Cathode for N-type, Anode for P-type)
    /// @param gate Gate terminal
    /// @param vbf Forward breakover voltage [V]
    /// @param igt Gate trigger current [A]
    /// @param ih Holding current [A]
    /// @param il Latching current [A]
    /// @param vgt Gate trigger voltage [V]
    /// @param ron On-state resistance [Ω]
    /// @param vtm On-state voltage drop [V]
    /// @param dv_dt dv/dt rating [V/μs] (optional)
    /// @param tnom Nominal temperature [K]
    SCR(DeviceId id, const std::string& name,
        NodeId t1, NodeId t2, NodeId gate,
        Real vbf = 400.0,      // Forward breakover voltage [V]
        Real igt = 20e-3,      // Gate trigger current [A]
        Real ih = 10e-3,       // Holding current [A]
        Real il = 30e-3,       // Latching current [A]
        Real vgt = 1.0,        // Gate trigger voltage [V]
        Real ron = 0.1,        // On-state resistance [Ω]
        Real vtm = 1.5,        // On-state voltage drop [V]
        Real dv_dt = 10.0,     // dv/dt rating [V/μs]
        Real tnom = 300.15)    // Nominal temperature [K]
        : Thyristor(id, name, device_type, t1, t2, gate, vbf, igt, ih, vgt, ron, vtm, tnom),
          il_(il), dv_dt_(dv_dt), tnom_(tnom) {
        if constexpr (Pol == SCRPolarity::N) {
            spdlog::trace("SCR_N {} created: VBF={} V, IGT={} A, IH={} A, RON={} Ω",
                          name, breakover_, igt_, ih_, ron_);
        } else {
            spdlog::trace("SCR_P {} created: VBF={} V, IGT={} A, IH={} A, RON={} Ω",
                          name, breakover_, igt_, ih_, ron_);
        }
    }

    ~SCR() override = default;

    Checkpoint checkpoint() override { return checkpoint_fields(*this); }

    // Parameter access
    std::optional<Real> get_parameter(const std::string& param_name) const override {
        std::string lower_name = param_name;
        std::transform(lower_name.begin(), lower_name.end(), lower_name.begin(), util::to_lower);

        if (lower_name == "vbf") return breakover_;
        if (lower_name == "igt") return igt_;
        if (lower_name == "ih") return ih_;
        if (lower_name == "il") return il_;
        if (lower_name == "vgt") return vgt_;
        if (lower_name == "ron") return ron_;
        if (lower_name == "vtm") return vtm_;
        if (lower_name == "dv_dt") return dv_dt_;
        if (lower_name == "tnom") return tnom_;

        return std::nullopt;
    }

    bool set_parameter(const std::string& param_name, Real value) override {
        std::string lower_name = param_name;
        std::transform(lower_name.begin(), lower_name.end(), lower_name.begin(), util::to_lower);

        auto log_name = []() {
            if constexpr (Pol == SCRPolarity::N) return "SCR_N";
            else return "SCR_P";
        };

        if (lower_name == "vbf") {
            if (value <= 0.0) {
                spdlog::warn("{} {}: VBF must be positive (attempted: {})", log_name(), name(), value);
                return false;
            }
            breakover_ = value;
            spdlog::trace("{} {}: VBF set to {}", log_name(), name(), value);
            return true;
        }

        if (lower_name == "igt") {
            if (value <= 0.0) {
                spdlog::warn("{} {}: IGT must be positive (attempted: {})", log_name(), name(), value);
                return false;
            }
            igt_ = value;
            spdlog::trace("{} {}: IGT set to {}", log_name(), name(), value);
            return true;
        }

        if (lower_name == "ih") {
            if (value <= 0.0) {
                spdlog::warn("{} {}: IH must be positive (attempted: {})", log_name(), name(), value);
                return false;
            }
            ih_ = value;
            spdlog::trace("{} {}: IH set to {}", log_name(), name(), value);
            return true;
        }

        if (lower_name == "il") {
            if (value <= 0.0) {
                spdlog::warn("{} {}: IL must be positive (attempted: {})", log_name(), name(), value);
                return false;
            }
            il_ = value;
            spdlog::trace("{} {}: IL set to {}", log_name(), name(), value);
            return true;
        }

        if (lower_name == "ron") {
            if (value <= 0.0) {
                spdlog::warn("{} {}: RON must be positive (attempted: {})", log_name(), name(), value);
                return false;
            }
            ron_ = value;
            spdlog::trace("{} {}: RON set to {}", log_name(), name(), value);
            return true;
        }

        if (lower_name == "vtm") {
            if (value <= 0.0) {
                spdlog::warn("{} {}: VTM must be positive (attempted: {})", log_name(), name(), value);
                return false;
            }
            vtm_ = value;
            spdlog::trace("{} {}: VTM set to {}", log_name(), name(), value);
            return true;
        }

        spdlog::warn("{} {}: Unknown parameter '{}'", log_name(), name(), param_name);
        return false;
    }

    std::vector<std::string> get_perturbable_parameters() const override {
        return {"VBF", "IGT", "IH", "RON"};
    }

    // Accessors
    NodeId t1() const { return nodes_[0]; }
    NodeId t2() const { return nodes_[1]; }
    NodeId gate() const { return nodes_[2]; }
    Real vbf() const { return breakover_; }
    Real igt() const { return igt_; }
    Real ih() const { return ih_; }
    Real il() const { return il_; }
    Real ron() const { return ron_; }
    Real vtm() const { return vtm_; }

private:
    Real il_;      // Latching current parameter [A]
    Real dv_dt_;   // dv/dt rating [V/us]
    Real tnom_;    // Nominal temperature [K]
};

// Type aliases for backward compatibility
using SCR_N = SCR<SCRPolarity::N>;
using SCR_P = SCR<SCRPolarity::P>;

} // namespace kirimaspice::devices
