// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// The names of signals in the files the program writes: v(<node>) and
// i(<source>), in lower case, as ngspice-47 writes them in both raw forms
// ("v(out)", "i(v1)"), and the operating values of devices, "@m1[gm]" and
// "v(@m1[vth])". The ASCII and binary raw writers and the SSF writer all take
// them from here.

#pragma once

#include <cctype>
#include <string>

namespace kirimaspice::output {

inline std::string lower_case(std::string name) {
    for (char& c : name) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return name;
}

inline std::string voltage_signal(const std::string& node) { return "v(" + lower_case(node) + ")"; }

inline std::string current_signal(const std::string& source) {
    return "i(" + lower_case(source) + ")";
}

/// A signal of a file with its quantity and unit
struct FileSignal {
    std::string name;
    std::string quantity;
    std::string unit;
};

/// The signal of one of SavedSignals::branch_names: the current of a branch,
/// or, for a name @<device>[<value>], that operating value, whose first letter
/// tells the quantity (devices::OperatingValue). ngspice-47's raw files have
/// the same names and quantities.
inline FileSignal branch_signal(const std::string& name) {
    const auto open = name.find('[');
    if (!name.starts_with('@') || open == std::string::npos) return {current_signal(name), "current", "A"};
    switch (std::tolower(static_cast<unsigned char>(name[open + 1]))) {
        case 'v': return {voltage_signal(name), "voltage", "V"};
        case 'g': return {lower_case(name), "admittance", "S"};
        case 'c': return {lower_case(name), "capacitance", "F"};
        default: return {current_signal(name), "current", "A"};
    }
}

}  // namespace kirimaspice::output
