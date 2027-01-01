// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
#ifndef KIRIMASPICE_TRANSIENT_H
#define KIRIMASPICE_TRANSIENT_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct kirimaspice_transient kirimaspice_transient;

typedef enum kirimaspice_status {
    KIRIMASPICE_OK = 0,
    KIRIMASPICE_INVALID_ARGUMENT,
    KIRIMASPICE_INPUT_ERROR,
    KIRIMASPICE_SOLVE_FAILED,
    KIRIMASPICE_INVALID_STATE,
    KIRIMASPICE_INTERNAL_ERROR
} kirimaspice_status;

typedef struct kirimaspice_error {
    char message[256];
} kirimaspice_error;

/* What the library has to say besides the results, such as a warning about a
   line of the netlist. It never writes to standard output. Unless the host
   sets otherwise, warnings and errors go to standard error, each on a line
   that begins with "kirimaspice: ". */
typedef enum kirimaspice_log_level {
    KIRIMASPICE_LOG_DEBUG, KIRIMASPICE_LOG_INFO, KIRIMASPICE_LOG_WARNING, KIRIMASPICE_LOG_ERROR, KIRIMASPICE_LOG_OFF
} kirimaspice_log_level;
/* Receives one message in UTF-8, without its level and a line break. The
   text is valid during the call. A handler may run on a thread of the
   library, one call at a time, and must not call the library. */
typedef void (*kirimaspice_log_handler)(void* context, kirimaspice_log_level level, const char* message);
/* From now on the messages of at least this level go to the handler, or to
   standard error if it is NULL, and the others nowhere: KIRIMASPICE_LOG_OFF
   switches all off. Holds for every session of the process. Call it while no
   other thread is in the library. */
kirimaspice_status kirimaspice_set_log(kirimaspice_log_level least, kirimaspice_log_handler handler, void* context);

typedef enum kirimaspice_logic {
    KIRIMASPICE_LOGIC_0, KIRIMASPICE_LOGIC_1, KIRIMASPICE_LOGIC_X, KIRIMASPICE_LOGIC_Z
} kirimaspice_logic;

typedef struct kirimaspice_drive {
    const char* signal;
    kirimaspice_logic value;
} kirimaspice_drive;

typedef struct kirimaspice_digital_sample {
    kirimaspice_logic value;
    double time;   /* Last analog crossing or the initial point. */
    double delay;  /* Transport delay in seconds from that crossing. */
} kirimaspice_digital_sample;

typedef struct kirimaspice_point {
    double time;
    const double* node_voltages;
    size_t node_count;   /* Ground is omitted. */
    const double* branch_currents;
    size_t branch_count;
} kirimaspice_point;

/* Begin one fixed-step .TRAN (a deck with .OPTIONS ADAPTIVE_STEP=1 is
   refused with KIRIMASPICE_INVALID_ARGUMENT). Times are seconds. On failure *out is NULL.
   begin_file resolves .include relative to the deck. The optional error
   buffer is caller-owned. Each handle is used serially by its caller. */
kirimaspice_status kirimaspice_transient_begin(const char* netlist, kirimaspice_transient** out,
                                              kirimaspice_error* error);
kirimaspice_status kirimaspice_transient_begin_file(const char* path, kirimaspice_transient** out,
                                                   kirimaspice_error* error);
/* Initial drives apply during the operating point. Unspecified inputs start at X. */
kirimaspice_status kirimaspice_transient_begin_with_inputs(const char* netlist, const kirimaspice_drive* inputs,
    size_t count, kirimaspice_transient** out, kirimaspice_error* error);
kirimaspice_status kirimaspice_transient_begin_file_with_inputs(const char* path, const kirimaspice_drive* inputs,
    size_t count, kirimaspice_transient** out, kirimaspice_error* error);

/* The host can resolve names as the deck is opened, before the operating point.
   Called once per distinct D/A input, synchronously. Return zero on success. */
typedef int (*kirimaspice_initial_input_reader)(void* context, const char* name, kirimaspice_logic* out);
kirimaspice_status kirimaspice_transient_begin_file_with_reader(const char* path,
    kirimaspice_initial_input_reader reader, void* context, kirimaspice_transient** out, kirimaspice_error* error);

typedef struct kirimaspice_source_voltage {
    const char* source;
    double volts;
} kirimaspice_source_voltage;

/* Zero-initialize this struct before setting the desired initial inputs.
   Explicit digital values override the reader. All values are consumed
   before the operating point, on the caller's thread. */
typedef struct kirimaspice_session_inputs {
    const kirimaspice_drive* digital;
    size_t digital_count;
    kirimaspice_initial_input_reader read_digital;
    void* context;
    const kirimaspice_source_voltage* voltages;
    size_t voltage_count;
} kirimaspice_session_inputs;
kirimaspice_status kirimaspice_transient_begin_configured(const char* netlist,
    const kirimaspice_session_inputs* inputs, kirimaspice_transient** out, kirimaspice_error* error);
kirimaspice_status kirimaspice_transient_begin_file_configured(const char* path,
    const kirimaspice_session_inputs* inputs, kirimaspice_transient** out, kirimaspice_error* error);
/* At a committed point, set a constant independent voltage source in volts.
   The next integration step sees the change. */
kirimaspice_status kirimaspice_transient_drive_voltage(kirimaspice_transient* session, const char* source,
                                                      double volts, kirimaspice_error* error);

/* Names are available by index until NULL. Read a tentative A/D sample by output index.
   Apply its transport delay after commit. Drive a D/A at a committed point. */
const char* kirimaspice_transient_input_name(const kirimaspice_transient* session, size_t index);
const char* kirimaspice_transient_output_name(const kirimaspice_transient* session, size_t index);
kirimaspice_status kirimaspice_transient_sample(const kirimaspice_transient* session, size_t index,
                                               kirimaspice_digital_sample* out);
kirimaspice_status kirimaspice_transient_drive(kirimaspice_transient* session, const char* signal,
                                              kirimaspice_logic value, kirimaspice_error* error);
kirimaspice_status kirimaspice_transient_stop_time(const kirimaspice_transient* session, double* out);
/* Borrowed arrays remain valid until the next advancing, rollback or end call.
   Signal names remain valid until end. An invalid index returns NULL. */
kirimaspice_status kirimaspice_transient_point(const kirimaspice_transient* session, kirimaspice_point* out);
const char* kirimaspice_transient_node_name(const kirimaspice_transient* session, size_t index);
const char* kirimaspice_transient_branch_name(const kirimaspice_transient* session, size_t index);

/* Take one step up to limit. Repeat until point.time == limit for a piece
   of several steps. An off-grid limit inserts a step at that time. */
kirimaspice_status kirimaspice_transient_advance(kirimaspice_transient* session, double limit,
                                                kirimaspice_error* error);
kirimaspice_status kirimaspice_transient_commit(kirimaspice_transient* session, kirimaspice_error* error);
kirimaspice_status kirimaspice_transient_rollback(kirimaspice_transient* session, kirimaspice_error* error);
/* Release the handle, including tentative points. Accepts NULL. */
void kirimaspice_transient_end(kirimaspice_transient* session);

#ifdef __cplusplus
}
#endif
#endif
