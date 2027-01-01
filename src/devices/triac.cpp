// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/devices/triac.cpp
#include "kirimaspice/devices/triac.hpp"
#include "kirimaspice/core/matrix_types.hpp"
#include "kirimaspice/util/ascii.hpp"
#include <spdlog/spdlog.h>
#include <cmath>
#include <algorithm>

namespace kirimaspice::devices {

TRIAC::TRIAC(DeviceId id, const std::string& name,
             NodeId mt2, NodeId mt1, NodeId gate,
             Real vbo, Real igt, Real ih, Real vgt, Real ron, Real vtm, Real dv_dt, Real tnom)
    : Thyristor(id, name, DeviceType::TRIAC, mt2, mt1, gate, vbo, igt, ih, vgt, ron, vtm, tnom),
      dv_dt_(dv_dt), tnom_(tnom) {
    // Parameter validation
    if (breakover_ <= 0.0) {
        spdlog::warn("TRIAC {}: VBO must be positive, using default 400V", name);
        breakover_ = 400.0;
    }
    if (igt_ <= 0.0) {
        spdlog::warn("TRIAC {}: IGT must be positive, using default 20mA", name);
        igt_ = 20e-3;
    }
    if (ih_ <= 0.0) {
        spdlog::warn("TRIAC {}: IH must be positive, using default 10mA", name);
        ih_ = 10e-3;
    }
    if (ron_ <= 0.0) {
        spdlog::warn("TRIAC {}: RON must be positive, using default 0.1Ω", name);
        ron_ = 0.1;
    }

    spdlog::trace("TRIAC {} created: MT2={}, MT1={}, G={}, VBO={}V, IGT={}mA, IH={}mA, RON={}Ω",
                  name, mt2, mt1, gate, breakover_, igt_*1000, ih_*1000, ron_);
}

std::optional<Real> TRIAC::get_parameter(const std::string& param_name) const {
    std::string param_lower = param_name;
    std::transform(param_lower.begin(), param_lower.end(), param_lower.begin(), util::to_lower);

    if (param_lower == "vbo") return breakover_;
    if (param_lower == "igt") return igt_;
    if (param_lower == "ih") return ih_;
    if (param_lower == "vgt") return vgt_;
    if (param_lower == "ron") return ron_;
    if (param_lower == "vtm") return vtm_;
    if (param_lower == "dv_dt" || param_lower == "dvdt") return dv_dt_;
    if (param_lower == "tnom") return tnom_;

    return std::nullopt;
}

bool TRIAC::set_parameter(const std::string& param_name, Real value) {
    std::string param_lower = param_name;
    std::transform(param_lower.begin(), param_lower.end(), param_lower.begin(), util::to_lower);

    if (param_lower == "vbo") {
        if (value <= 0.0) {
            spdlog::warn("TRIAC {}: VBO must be positive", name());
            return false;
        }
        breakover_ = value;
        return true;
    }
    if (param_lower == "igt") {
        if (value <= 0.0) {
            spdlog::warn("TRIAC {}: IGT must be positive", name());
            return false;
        }
        igt_ = value;
        return true;
    }
    if (param_lower == "ih") {
        if (value <= 0.0) {
            spdlog::warn("TRIAC {}: IH must be positive", name());
            return false;
        }
        ih_ = value;
        return true;
    }
    if (param_lower == "vgt") {
        vgt_ = value;
        return true;
    }
    if (param_lower == "ron") {
        if (value <= 0.0) {
            spdlog::warn("TRIAC {}: RON must be positive", name());
            return false;
        }
        ron_ = value;
        return true;
    }
    if (param_lower == "vtm") {
        vtm_ = value;
        return true;
    }
    if (param_lower == "dv_dt" || param_lower == "dvdt") {
        dv_dt_ = value;
        return true;
    }
    if (param_lower == "tnom") {
        tnom_ = value;
        return true;
    }

    spdlog::warn("TRIAC {}: Unknown parameter '{}'", name(), param_name);
    return false;
}

std::vector<std::string> TRIAC::get_perturbable_parameters() const {
    return {"VBO", "IGT", "IH", "RON"};
}

} // namespace kirimaspice::devices
