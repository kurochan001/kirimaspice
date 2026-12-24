// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/circuit/behavioral_lines.hpp
#pragma once

#include <cstddef>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace kirimaspice::circuit {

/// The function in an expression that stands for the table of FREQ. Its
/// arguments are the input, a FrequencyFormat, the DELAY and the numbers.
inline constexpr std::string_view kFrequencyTable = "frequency__table";
/// The sum of the units of the second and the third number of each entry:
/// decibels and degrees without any
enum FrequencyFormat : int { kPlainMagnitude = 1, kRadians = 2, kRealAndImaginary = 4 };

/// The netlist with each element that is given by an expression of the
/// solution in one form, in which the parser reads it:
///
///     <name> <n+> <n-> [<parameter>=<value> ...] <V|I|R|C|Q|L>={<expression>}
///
/// These are the lines of B; those of E and G with VALUE=, VOL=, CUR=, TABLE,
/// LAPLACE or FREQ (ngspice manual, sections 5.2 and 5.3); and those of R, C and L
/// whose value calls V( or I( or reads TIME (sections 3.3.4, 3.3.9 and
/// 3.3.13). The nodes of E and G may be written (<a>,<b>), also in the
/// linear form, which then loses the brackets. The braces inside an
/// expression become parentheses, so that V={k}*V(a)+1 is one expression.
/// A call of a .FUNC whose body reads V(, I(, TIME or TEMPER or calls ddt(,
/// itself or in another .FUNC, is written out: V( is then a node of the place
/// that calls it.
/// LAPLACE {<x>} {<H>} becomes laplace(<x>, <H>), and s in the <H> of such a
/// call kLaplaceVariable. FREQ {<x>} and its table become a call of
/// kFrequencyTable.
/// Every other line, and a line that is not complete, stays as it is, so that
/// the lines keep their numbers. An error, with the line, if a function cannot
/// be written out as it calls itself.
std::string behavioral_lines(const std::string& netlist);

/// Whether a line of such a netlist names TEMPER outside the expressions of
/// that form, which read the temperature while an analysis runs: a value then
/// belongs to the temperature at which the netlist is read
bool values_read_temperature(const std::string& netlist);

/// An error in a line of the netlist, counted from 1
struct LineError : std::runtime_error {
    LineError(const std::string& message, std::size_t at) : std::runtime_error(message), line(at) {}
    std::size_t line;
};

/// One line of it, an element's
std::string behavioral_line(const std::string& line);

/// The expression of such a line: the letter before its '=', and the text
/// inside the braces
struct BehavioralForm {
    char kind = 'V';
    std::string expression;
};

/// The last of the tokens of an element line whose type is `letter`, read as
/// such an expression; nothing if the line is not in this form
std::optional<BehavioralForm> behavioral_form(const std::vector<std::string>& tokens, char letter);

/// Put another expression into the last token of a line in this form
void set_behavioral_expression(std::vector<std::string>& tokens, const std::string& expression);

} // namespace kirimaspice::circuit
