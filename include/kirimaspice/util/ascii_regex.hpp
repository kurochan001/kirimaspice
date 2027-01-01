// Copyright (c) 2027 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <locale>
#include <regex>

namespace kirimaspice::util {

/// A regular expression for the text of a netlist. A std::regex takes its
/// letters and blanks from the global C++ locale of the host program; this one
/// has those of ASCII (ascii.hpp). There is no icase: with libstdc++ on macOS
/// its pairs are those of the C locale that the host sets, also here.
inline std::regex ascii_regex(const char* pattern) {
    std::regex expression;
    expression.imbue(std::locale::classic());
    expression.assign(pattern);
    return expression;
}

}  // namespace kirimaspice::util
