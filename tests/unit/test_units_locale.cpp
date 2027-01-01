// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Numbers have a decimal point in every locale that a program using the
// library sets (read_leading_number, write_number). argv[1] names a locale
// with a decimal comma; 77 if there is none of that name
// (tests/scripts/test_host_locale.py).

#include "kirimaspice/util/units.hpp"

#include <clocale>
#include <cstdio>
#include <string_view>

int main(int argc, char** argv) {
    using namespace kirimaspice::util;
    if (argc != 2) return 2;
    if (!std::setlocale(LC_ALL, argv[1]) || std::string_view(std::localeconv()->decimal_point) != ",") return 77;

    int wrong = 0;
    const auto check = [&](bool good, const char* what) {
        if (good) return;
        std::fprintf(stderr, "%s: %s\n", argv[1], what);
        wrong = 1;
    };
    check(parse_value_with_unit("1.5") == 1.5, "1.5");
    check(parse_value_with_unit("-2.5e-1k") == -250.0, "-2.5e-1k");
    check(parse_value_with_unit("4k7") == 4700.0, "4k7");
    check(is_number_with_unit("1.5mV"), "1.5mV is a number");
    check(expand_scale_factors("max(x,1500u)+2.5") == "max(x,0.0015)+2.5", "max(x,1500u)+2.5");
    check(distinct_labels({1.5}).at(1.5) == "1.5", "the label of 1.5");
    return wrong;
}
