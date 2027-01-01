// Copyright (c) 2027 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#ifndef _WIN32
#include <locale.h>
#if __has_include(<xlocale.h>)
#include <xlocale.h>  // macOS
#endif
#endif

namespace kirimaspice::util {

#ifndef _WIN32
/// The locale of the calling thread for as long as this stands. The library's
/// own code reads texts alike in every locale (ascii.hpp, units.hpp); this is
/// for code of others that does not: ExprTk folds names with tolower, and in
/// the Turkish locale of a host program i is not the small letter of I.
class ThreadLocale {
public:
    explicit ThreadLocale(locale_t locale = plain()) : before_(uselocale(locale)) {}
    ~ThreadLocale() { uselocale(before_); }
    ThreadLocale(const ThreadLocale&) = delete;
    ThreadLocale& operator=(const ThreadLocale&) = delete;

    static locale_t present() { return uselocale(locale_t{}); }
    /// The C locale
    static locale_t plain() {
        static const locale_t c = newlocale(LC_ALL_MASK, "C", locale_t{});
        return c;
    }

private:
    locale_t before_;
};
#else
struct ThreadLocale {
    explicit ThreadLocale(int = 0) {}
    ~ThreadLocale() {}
    static int present() { return 0; }
    static int plain() { return 0; }
};
#endif

}  // namespace kirimaspice::util
