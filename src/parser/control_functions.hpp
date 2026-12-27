// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// src/parser/control_functions.hpp
//
// What the expressions in a .CONTROL block call besides the functions of every
// expression: those of the command define, the random numbers of sgauss() and
// its like, and the unit of angles that set units= gives.
#pragma once

#include "kirimaspice/util/random_sequence.hpp"

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace kirimaspice::parser {

class CommandFunctions {
public:
    /// f(a,b) a+2*b, the text behind define. As in ngspice-47 (run 2026-12-27)
    /// a name has one function for each number of arguments, and a function that
    /// the expression calls is the one of that moment.
    /// @throws std::runtime_error when it is none, or names a function of ngspice itself
    void define(const std::string& text);

    /// Those of a name, or with * all. Whether there was one
    bool undefine(const std::string& name);

    /// A line for each function of the name, or for each one: f(a, b) = a+2*b
    std::string list(const std::string& name) const;

    /// The expression with every call of these functions written out
    std::string written_out(const std::string& expression) const;

    /// sgauss, sunif, rnd, poisson or exponential
    static bool is_random(const std::string& name);

    /// The next number: sgauss() has the mean 0 and the standard deviation 1,
    /// sunif() lies between -1 and 1, rnd(n) is a whole number from 0 to n - 1,
    /// and poisson(x) and exponential(x) have the mean x
    Real random(const std::string& name, Real x);

    /// The numbers of compose: `points` of them (lin, or evenly in the logarithm log, dec and
    /// oct), those from start to stop by step, or random ones (unif, gauss)
    /// @param parameters by their names in lower case
    /// @throws std::runtime_error when they do not go together
    std::vector<Real> compose(const std::map<std::string, Real>& parameters);

    /// The numbers from here on; without a seed those from the beginning of the block
    void set_seed(std::optional<std::uint64_t> seed) { numbers_ = util::RandomSequence(seed.value_or(kSeed)); }

    bool degrees = false;  ///< set units=degrees

    /// The size of an angle of 1 rad
    Real radian() const;

private:
    struct Definition {
        std::string name;
        std::vector<std::string> arguments;
        std::string text;  ///< without calls of such functions
    };
    static constexpr std::uint64_t kSeed = 1;
    std::vector<Definition> definitions_;
    util::RandomSequence numbers_{kSeed};
};

}  // namespace kirimaspice::parser
