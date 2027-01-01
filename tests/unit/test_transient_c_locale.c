// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

/* A session reads its netlist alike whatever locale the host program has set,
   and leaves that locale as it was. argv[1] names a locale with a decimal
   comma; 77 if there is none of that name. tests/scripts/test_host_locale.py runs
   this in German and in Turkish, where i is not the small letter of I. */
#include "kirimaspice/transient.h"

#include <locale.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static const char* const deck =
    "numbers\n"
    ".param gain={2*1.5m} half=0.5\n"
    ".func scaled(x) {1.5k*x}\n"
    "V1 a 0 DC 1.5\n"
    "B1 b 0 V=max(0-V(a),1500u)\n" /* two arguments, not 0 and 0015 */
    "B2 c 0 V=scaled(V(a))/1k+half\n"
    "E1 d 0 a 0 {gain}\n"
    "R1 a e 4k7\n"
    "R2 e 0 4.7k\n"
    "RB b 0 1k\n"
    "RC c 0 1k\n"
    "RD d 0 1k\n"
    "i1 0 f 1.5m\n" /* an element letter, a directive and a parameter with an i */
    "rf f 0 rsmall\n"
    ".model rsmall r(r=1k)\n"
    "A1 [din] [g] dac\n"
    ".model dac dac_bridge(out_low=0.25 out_high=2.5 t_rise=1n)\n"
    "RG g 0 1k\n"
    ".options reltol=1.5m\n"
    ".tran 0.5u 1.5u\n"
    ".end\n";

static const struct {
    const char* node;
    double volts;
} expected[] = {{"a", 1.5}, {"b", 0.0015}, {"c", 2.75}, {"d", 0.0045}, {"e", 0.75}, {"f", 1.5}, {"g", 2.5}};

static int comma(void) { return strcmp(localeconv()->decimal_point, ",") == 0; }

/* The host's own function runs in the host's locale. */
static int read_input(void* context, const char* signal, kirimaspice_logic* value) {
    (void)signal;
    *(int*)context = comma();
    *value = KIRIMASPICE_LOGIC_1;
    return 0;
}

static void take_message(void* context, kirimaspice_log_level level, const char* message) {
    (void)level;
    (void)message;
    *(int*)context = comma() ? 1 : -1;
}

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    if (!setlocale(LC_ALL, argv[1]) || !comma()) return 77;

    kirimaspice_transient* session = NULL;
    kirimaspice_error error;
    kirimaspice_point point;
    double stop = 0;
    int asked_in_host_locale = 0, told_in_host_locale = 0;
    kirimaspice_set_log(KIRIMASPICE_LOG_INFO, take_message, &told_in_host_locale);
    const kirimaspice_session_inputs inputs = {.read_digital = read_input, .context = &asked_in_host_locale};
    if (kirimaspice_transient_begin_configured(deck, &inputs, &session, &error) != KIRIMASPICE_OK ||
        kirimaspice_transient_stop_time(session, &stop) != KIRIMASPICE_OK ||
        kirimaspice_transient_advance(session, stop, &error) != KIRIMASPICE_OK ||
        kirimaspice_transient_point(session, &point) != KIRIMASPICE_OK) {
        fprintf(stderr, "%s: %s\n", argv[1], error.message);
        kirimaspice_transient_end(session);
        return 1;
    }

    int wrong = fabs(stop - 1.5e-6) > 1e-18 || fabs(point.time - 0.5e-6) > 1e-18;
    if (wrong) fprintf(stderr, "%s: stop %g, first step %g\n", argv[1], stop, point.time);
    for (size_t k = 0; k < sizeof expected / sizeof expected[0]; ++k) {
        size_t i = 0;
        while (i < point.node_count && strcmp(kirimaspice_transient_node_name(session, i), expected[k].node) != 0) ++i;
        if (i == point.node_count || fabs(point.node_voltages[i] - expected[k].volts) > 1e-9) {
            fprintf(stderr, "%s: V(%s) is %g, not %g\n", argv[1], expected[k].node,
                    i < point.node_count ? point.node_voltages[i] : NAN, expected[k].volts);
            wrong = 1;
        }
    }
    kirimaspice_transient_end(session);
    if (!asked_in_host_locale || told_in_host_locale != 1 || !comma()) {
        fprintf(stderr, "%s: the host's locale has changed\n", argv[1]);
        wrong = 1;
    }
    return wrong;
}
