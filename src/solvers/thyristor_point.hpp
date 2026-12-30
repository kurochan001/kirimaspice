// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include "kirimaspice/devices/thyristor.hpp"
#include <span>

namespace kirimaspice::solvers {

// Each region has its own linearization. A failed solve discards the
// trial regions. A transient can still reject a successful Newton solve,
// so only its usual accept_solution call commits the latch.
class ThyristorPoint {
public:
    explicit ThyristorPoint(std::span<devices::Thyristor* const> devices) : devices_(devices) {
        for (auto* device : devices_) device->begin_point();
    }
    ThyristorPoint(const ThyristorPoint&) = delete;
    ThyristorPoint& operator=(const ThyristorPoint&) = delete;
    ~ThyristorPoint() { finish(false); }

    bool settled(const DenseVector& x) {
        bool changed = false;
        for (auto* device : devices_) changed |= device->reconsider(x);
        return !changed;
    }

    void accept_dc() {
        for (auto* device : devices_) device->accept_dc();
        finish(true);
    }

    void finish(bool success) {
        for (auto* device : devices_) device->end_point(success);
        devices_ = {};
    }

private:
    std::span<devices::Thyristor* const> devices_;
};

}  // namespace kirimaspice::solvers
