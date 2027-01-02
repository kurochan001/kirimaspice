// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/solvers/element_value.hpp
#pragma once

#include "kirimaspice/core/types.hpp"

#include <functional>
#include <optional>
#include <string>

namespace kirimaspice::circuit {
class CircuitGraph;
}

namespace kirimaspice::solvers {

/// The value of an element that an analysis can move: the DC value of a voltage
/// or current source, or the resistance of a resistor as written on its line
struct ElementValue {
    std::function<void(Real)> set;
    std::function<void()> restore;  ///< puts back what it was
    /// Where the analysis is under way, every value must be larger: 0 for a
    /// resistor whose current is not among the unknowns
    Real above;
    Real present;
    /// In a transient a waveform or a host gives the value of the source
    bool driven = false;
};

/// That of the element with this name, in either case; nothing without such an
/// element and for one of another kind
std::optional<ElementValue> element_value(const circuit::CircuitGraph& circuit, const std::string& name);

/// That of a resistor, or of a source that keeps its value in a transient.
/// @throws std::invalid_argument without such an element
ElementValue constant_element(const circuit::CircuitGraph& circuit, const std::string& name);

/// @throws std::invalid_argument for a value that the element cannot have
void check_element_value(const ElementValue& element, const std::string& name, Real value);

}  // namespace kirimaspice::solvers
