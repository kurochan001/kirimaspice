// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/parser/inspect.hpp
// The circuit of a netlist as its lines give it, for another program that
// draws it (docs/INSPECT.md)
#pragma once

#include <iosfwd>
#include <optional>
#include <string>

namespace kirimaspice::parser {

struct Inspection {
    std::string json;                  ///< in the format kirimaspice.inspect/1, on one line
    std::optional<std::string> error;  ///< why the netlist cannot be read; `json` says so too
};

/// Reads the netlist and solves nothing: no command of a .CONTROL block runs,
/// and no file is written. With `text`, the netlist is what stands there, as
/// an editor holds it before it is saved. `path` then only names it and leads
/// to the files that it includes.
Inspection inspect_netlist(const std::string& path, std::istream* text = nullptr);

} // namespace kirimaspice::parser
