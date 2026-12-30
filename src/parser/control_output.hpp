// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Plot operations, file requests and display commands.
#pragma once

#include "control_bindings.hpp"

namespace kirimaspice::parser {

void request_data_file(ControlBindings& bindings, const ControlCommand& cmd);
void request_touchstone_file(ControlBindings& bindings, const ControlCommand& cmd);
void load_files(ControlBindings& bindings, const ControlCommand& cmd);
void print_signals(ControlBindings& bindings, const ControlCommand& cmd);
void display(ControlBindings& bindings, const ControlCommand& cmd);
std::optional<std::vector<std::string>> measured_waveforms(ControlBindings& bindings, std::vector<std::string> args,
                                                           const ControlBindings::Plot& plot);
void echo(ControlBindings& bindings, const ControlCommand& cmd);
void compare_texts(ControlBindings& bindings, const ControlCommand& cmd);
void compose(ControlBindings& bindings, const ControlCommand& cmd);
void save_signals(ControlBindings& bindings, const ControlCommand& cmd);
void set_scale(ControlBindings& bindings, const ControlCommand& cmd);
void set_quantity(ControlBindings& bindings, const ControlCommand& cmd);
void linearize(ControlBindings& bindings, const ControlCommand& cmd);
void add_spectrum(ControlBindings& bindings, const ControlCommand& cmd);
void print_fourier(ControlBindings& bindings, const ControlCommand& cmd);

} // namespace kirimaspice::parser
