// Copyright (c) 2027 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// include/kirimaspice/util/definition_order.hpp
#pragma once

#include "kirimaspice/util/expression_constants.hpp"
#include "kirimaspice/util/expression_names.hpp"
#include "kirimaspice/util/string_utils.hpp"

#include <algorithm>
#include <cstddef>
#include <exception>
#include <functional>
#include <iterator>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace kirimaspice::util {

/// A name and the expressions that give its value
struct NamedExpression {
    std::string name;
    std::string text;  ///< Several are separated by line breaks
};

/// Solve definitions that read one another, whatever their order: the .PARAM
/// lines of a netlist and of a subcircuit body. solve(k) gives definition k
/// its value or throws, as it does where a name that k reads has no value yet.
/// The definitions are tried in their order, and those left again, until all
/// are solved. One that reads another is not tried before that one is solved,
/// so that the time is in proportion to their number. One that has failed is
/// tried again only after another one has been solved: it may draw random
/// numbers.
/// @return the message of each definition that cannot be solved, by its index
inline std::map<std::size_t, std::string> solve_definitions(const std::vector<NamedExpression>& definitions,
                                                            const std::function<void(std::size_t)>& solve) {
    std::map<std::string_view, std::size_t, LessIcase> places;
    std::set<std::size_t> left, round;
    for (std::size_t k = 0; k < definitions.size(); ++k) {
        places.emplace(definitions[k].name, k);
        left.insert(k);
    }
    // These names are the constants in every expression, whatever defines them
    for (const auto& constant : kExpressionConstants) places.erase(constant.name);
    std::vector<std::set<std::size_t>> waits_for(definitions.size()), readers(definitions.size());
    for (const std::size_t k : left) {
        for_each_value_name(definitions[k].text, [&](std::string_view name) {
            const auto place = places.find(name);
            if (place == places.end() || place->second == k) return;
            waits_for[k].insert(place->second);
            readers[place->second].insert(k);
        });
        if (waits_for[k].empty()) round.insert(k);
    }

    std::map<std::size_t, std::string> errors;
    std::set<std::size_t> failed;  // since one was solved
    while (!left.empty()) {
        std::set<std::size_t> next;
        bool progress = false;
        while (!round.empty()) {
            const std::size_t k = *round.begin();
            round.erase(round.begin());
            try {
                solve(k);
            } catch (const std::exception& e) {
                errors[k] = e.what();
                next.insert(k);
                continue;
            }
            progress = true;
            left.erase(k);
            errors.erase(k);
            for (const std::size_t reader : readers[k]) {
                waits_for[reader].erase(k);
                if (waits_for[reader].empty() && left.contains(reader)) (reader > k ? round : next).insert(reader);
            }
        }
        failed.merge(next);
        if (progress) {
            round = std::exchange(failed, {});
            if (!round.empty()) continue;
        }
        // Only definitions that wait for one another, or for one that failed.
        // They are tried as they stand: a name may not be read after all, and
        // each that fails has its message
        std::ranges::set_difference(left, failed, std::inserter(round, round.end()));
        if (round.empty()) break;
    }
    return errors;
}

}  // namespace kirimaspice::util
