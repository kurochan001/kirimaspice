// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
#include "kirimaspice/transient.h"

#include <stdio.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "line %d: %s\n", __LINE__, #x); return 1; } } while (0)

int main(void) {
    const char* deck = "RC\nV1 in 0 1\nR1 in out 1k\nC1 out 0 1u\n.tran 100u 1m uic\n.end\n";
    kirimaspice_transient* s = NULL;
    kirimaspice_error error;
    kirimaspice_point point;
    double stop = 0;
    CHECK(kirimaspice_transient_begin(NULL, &s, &error) == KIRIMASPICE_INVALID_ARGUMENT);
    CHECK(!s && error.message[0]);
    CHECK(kirimaspice_transient_begin("missing analysis\nR1 a 0 1k\n.end\n", &s, &error) != KIRIMASPICE_OK);
    CHECK(!s && error.message[0]);
    /* A session takes fixed steps and refuses the variable step */
    CHECK(kirimaspice_transient_begin("adaptive\nV1 a 0 1\nR1 a 0 1k\n.options adaptive_step=1\n.tran 1u 1m\n.end\n",
                                      &s, &error) == KIRIMASPICE_INVALID_ARGUMENT);
    CHECK(!s && error.message[0]);
    /* A netlist that cannot be read is an input error. A B expression that
       fails in the operating point, here by nesting 200 calls at V(a) = 200 V,
       stops the analysis as a failed step does. */
    CHECK(kirimaspice_transient_begin("bad\nR1 a 0\n.tran 1u 10u\n.end\n", &s, &error) == KIRIMASPICE_INPUT_ERROR);
    CHECK(!s && error.message[0]);
    CHECK(kirimaspice_transient_begin("deep\n.func f(x) {x > 0 ? f(x-1) : 0}\nV1 a 0 200\nB1 b 0 V={f(V(a))}\n"
                                      "R1 b 0 1k\n.tran 1u 10u\n.end\n", &s, &error) == KIRIMASPICE_SOLVE_FAILED);
    CHECK(!s && strstr(error.message, "B1"));
    CHECK(kirimaspice_transient_begin(deck, &s, &error) == KIRIMASPICE_OK);
    CHECK(s && !error.message[0]);
    CHECK(kirimaspice_transient_stop_time(s, &stop) == KIRIMASPICE_OK && stop == 1e-3);
    CHECK(kirimaspice_transient_point(s, &point) == KIRIMASPICE_OK);
    CHECK(point.time == 0 && point.node_count == 2 && point.branch_count == 1);
    CHECK(strcmp(kirimaspice_transient_node_name(s, 1), "out") == 0);
    CHECK(kirimaspice_transient_branch_name(s, 0) && !kirimaspice_transient_node_name(s, 2));
    CHECK(kirimaspice_transient_advance(s, stop, &error) == KIRIMASPICE_OK);
    CHECK(kirimaspice_transient_point(s, &point) == KIRIMASPICE_OK);
    CHECK(point.node_voltages[1] > 0.09090 && point.node_voltages[1] < 0.09092);
    CHECK(point.branch_currents[0] < 0);
    const double first = point.time;
    CHECK(kirimaspice_transient_commit(s, &error) == KIRIMASPICE_OK);
    CHECK(kirimaspice_transient_advance(s, stop, &error) == KIRIMASPICE_OK);
    CHECK(kirimaspice_transient_advance(s, stop, &error) == KIRIMASPICE_OK);
    CHECK(kirimaspice_transient_rollback(s, &error) == KIRIMASPICE_OK);
    CHECK(kirimaspice_transient_point(s, &point) == KIRIMASPICE_OK && point.time == first);
    CHECK(kirimaspice_transient_advance(s, -1, &error) == KIRIMASPICE_INVALID_ARGUMENT && error.message[0]);
    kirimaspice_transient_end(s);
    /* ITL5 counts accepted steps. Rolling back the second step frees its slot. */
    CHECK(kirimaspice_transient_begin("step budget\nV1 in 0 1\nR1 in out 1k\nC1 out 0 1u\n"
                                      ".options itl5=2\n.tran 10u 100u\n.end\n", &s, &error) == KIRIMASPICE_OK);
    CHECK(kirimaspice_transient_stop_time(s, &stop) == KIRIMASPICE_OK);
    CHECK(kirimaspice_transient_advance(s, stop, &error) == KIRIMASPICE_OK);
    CHECK(kirimaspice_transient_commit(s, &error) == KIRIMASPICE_OK);
    CHECK(kirimaspice_transient_advance(s, stop, &error) == KIRIMASPICE_OK);
    CHECK(kirimaspice_transient_advance(s, stop, &error) == KIRIMASPICE_SOLVE_FAILED);
    CHECK(strstr(error.message, "ITL5") && strstr(error.message, "2 steps"));
    const kirimaspice_error budget = error;
    CHECK(kirimaspice_transient_advance(s, stop, &error) == KIRIMASPICE_SOLVE_FAILED);
    CHECK(strcmp(error.message, budget.message) == 0);
    CHECK(kirimaspice_transient_rollback(s, &error) == KIRIMASPICE_OK);
    CHECK(kirimaspice_transient_advance(s, stop, &error) == KIRIMASPICE_OK && !error.message[0]);
    kirimaspice_transient_end(s);

    /* The driven source changes after initialization. One Newton iteration
       takes the current of B1 at its new voltage from the slope at the old one,
       which is wrong however short the step is after halving. */
    CHECK(kirimaspice_transient_begin("Newton limit\nV1 in 0 0\nB1 in 0 I=1m*v(in)^3\nR1 in out 1k\nC1 out 0 1u\n"
                                      ".options itl4=1\n.tran 10u 100u\n.end\n", &s, &error) == KIRIMASPICE_OK);
    CHECK(kirimaspice_transient_stop_time(s, &stop) == KIRIMASPICE_OK);
    CHECK(kirimaspice_transient_drive_voltage(s, "V1", 1, &error) == KIRIMASPICE_OK);
    CHECK(kirimaspice_transient_advance(s, stop, &error) == KIRIMASPICE_SOLVE_FAILED);
    CHECK(strstr(error.message, "Newton") && strstr(error.message, "step 1") && strstr(error.message, "t=0"));
    CHECK(!strstr(error.message, "ITL5"));
    CHECK(kirimaspice_transient_rollback(s, &error) == KIRIMASPICE_OK);
    CHECK(kirimaspice_transient_drive_voltage(s, "V1", 0, &error) == KIRIMASPICE_OK);
    CHECK(kirimaspice_transient_advance(s, stop, &error) == KIRIMASPICE_OK && !error.message[0]);
    kirimaspice_transient_end(s);

    /* UIC starts without factoring this singular pair of ideal sources. */
    CHECK(kirimaspice_transient_begin("singular\nV1 n 0 0\nV2 n 0 0\nR1 n out 1k\nC1 out 0 1p\n"
                                      ".tran 1n 4n uic\n.end\n", &s, &error) == KIRIMASPICE_OK);
    CHECK(kirimaspice_transient_advance(s, 1e-9, &error) == KIRIMASPICE_SOLVE_FAILED);
    CHECK(strstr(error.message, "singular matrix") && strstr(error.message, "step 1"));
    kirimaspice_transient_end(s);

    CHECK(kirimaspice_transient_begin("expression during advance\n.func f(x) {x > 0 ? f(x-1) : 0}\n"
                                      "V1 in 0 0\nB1 b 0 V={f(V(in))}\nC1 b 0 1p\n.tran 1n 4n\n.end\n",
                                      &s, &error) == KIRIMASPICE_OK);
    CHECK(kirimaspice_transient_drive_voltage(s, "V1", 200, &error) == KIRIMASPICE_OK);
    CHECK(kirimaspice_transient_advance(s, 1e-9, &error) == KIRIMASPICE_SOLVE_FAILED);
    CHECK(strstr(error.message, "B1"));
    CHECK(kirimaspice_transient_advance(s, 1e-9, &error) == KIRIMASPICE_SOLVE_FAILED);
    CHECK(strstr(error.message, "B1"));
    kirimaspice_transient_end(s);

    const char* mixed = "C bridges\nA1 [d] [v] dac\nA2 [v] [q] adc\nR1 v 0 1k\n"
        ".model dac dac_bridge(t_rise=1n)\n.model adc adc_bridge(in_low=.2 in_high=.8)\n.tran .1n 2n\n.end\n";
    const kirimaspice_drive initial = {"d", KIRIMASPICE_LOGIC_0};
    CHECK(kirimaspice_transient_begin_with_inputs(mixed, &initial, 1, &s, &error) == KIRIMASPICE_OK);
    CHECK(strcmp(kirimaspice_transient_input_name(s, 0), "d") == 0 && !kirimaspice_transient_input_name(s, 1));
    CHECK(strcmp(kirimaspice_transient_output_name(s, 0), "q") == 0);
    kirimaspice_digital_sample sample;
    CHECK(kirimaspice_transient_sample(s, 0, &sample) == KIRIMASPICE_OK && sample.value == KIRIMASPICE_LOGIC_0);
    CHECK(kirimaspice_transient_drive(s, "d", KIRIMASPICE_LOGIC_1, &error) == KIRIMASPICE_OK);
    CHECK(kirimaspice_transient_stop_time(s, &stop) == KIRIMASPICE_OK);
    unsigned steps = 0;
    do {
        CHECK(++steps < 50);
        CHECK(kirimaspice_transient_advance(s, stop, &error) == KIRIMASPICE_OK);
        CHECK(kirimaspice_transient_sample(s, 0, &sample) == KIRIMASPICE_OK);
    } while (sample.value == KIRIMASPICE_LOGIC_0);
    CHECK(sample.value == KIRIMASPICE_LOGIC_X && sample.time >= .2e-9 && sample.time < .202e-9);
    CHECK(kirimaspice_transient_rollback(s, &error) == KIRIMASPICE_OK);
    CHECK(kirimaspice_transient_sample(s, 0, &sample) == KIRIMASPICE_OK && sample.value == KIRIMASPICE_LOGIC_0);
    kirimaspice_transient_end(s);
    kirimaspice_transient_end(NULL);
    const char* divider = "C voltage drive\nV1 in 0 9\nR1 in out 1k\nR2 out 0 1k\n.tran 1n 4n\n.end\n";
    kirimaspice_source_voltage bias = {"v1", 3.5};
    kirimaspice_session_inputs inputs = {0};
    inputs.voltages = &bias;
    inputs.voltage_count = 1;
    CHECK(kirimaspice_transient_begin_configured(divider, &inputs, &s, &error) == KIRIMASPICE_OK);
    CHECK(kirimaspice_transient_point(s, &point) == KIRIMASPICE_OK && point.node_voltages[1] == 1.75);
    CHECK(kirimaspice_transient_drive_voltage(s, "V1", -1.0, &error) == KIRIMASPICE_OK);
    CHECK(kirimaspice_transient_advance(s, 1e-9, &error) == KIRIMASPICE_OK);
    CHECK(kirimaspice_transient_point(s, &point) == KIRIMASPICE_OK && point.node_voltages[1] == -.5);
    CHECK(kirimaspice_transient_drive_voltage(s, "V1", 0, &error) == KIRIMASPICE_INVALID_STATE);
    kirimaspice_transient_end(s);
    inputs.voltages = NULL;
    CHECK(kirimaspice_transient_begin_configured(divider, &inputs, &s, &error) == KIRIMASPICE_INVALID_ARGUMENT);
    CHECK(!s);
    return 0;
}
