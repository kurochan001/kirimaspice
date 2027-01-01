// Copyright (c) 2027 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

/* The library writes nothing to the standard output of its host. Warnings and
   errors go to standard error, or what the host asks for to its function
   (kirimaspice_set_log). Runs in a directory of its own, where it puts the two
   outputs into files. */
#include "kirimaspice/transient.h"

#include <stdio.h>
#include <string.h>

static const char* const quiet = "divider\nV1 a 0 1\nR1 a 0 1k\n.tran 1u 2u\n.end\n";
static const char* const warned = "divider\nV1 a 0 1\nR1 a 0 1k\n.unheardof 1\n.tran 1u 2u\n.end\n";

static struct {
    int count[KIRIMASPICE_LOG_OFF];
    int malformed;
    char warning[256];
} seen;

static void take(void* context, kirimaspice_log_level level, const char* message) {
    if (context != &seen || level >= KIRIMASPICE_LOG_OFF || !message[0] || strchr(message, '\n')) {
        seen.malformed = 1;
        return;
    }
    ++seen.count[level];
    if (level == KIRIMASPICE_LOG_WARNING) snprintf(seen.warning, sizeof seen.warning, "%s", message);
}

static int run(const char* deck) {
    kirimaspice_transient* session = NULL;
    kirimaspice_point point;
    const int good = kirimaspice_transient_begin(deck, &session, NULL) == KIRIMASPICE_OK &&
                     kirimaspice_transient_advance(session, 2e-6, NULL) == KIRIMASPICE_OK &&
                     kirimaspice_transient_point(session, &point) == KIRIMASPICE_OK && point.node_voltages[0] == 1.0;
    kirimaspice_transient_end(session);
    return good;
}

/* What a file has so far */
static const char* text_of(const char* path) {
    static char text[8192];
    fflush(NULL);
    FILE* file = fopen(path, "rb");
    const size_t size = file ? fread(text, 1, sizeof text - 1, file) : 0;
    if (file) fclose(file);
    text[size] = '\0';
    return text;
}

int main(void) {
    const char* const out = "transient_c_log.stdout";
    const char* const err = "transient_c_log.stderr";
    FILE* report = fopen("transient_c_log.report", "w");
    if (!report || !freopen(out, "w", stdout) || !freopen(err, "w", stderr)) return 2;
    int wrong = 0;
#define CHECK(x) do { if (!(x)) { fprintf(report, "line %d: %s\n", __LINE__, #x); wrong = 1; } } while (0)

    /* As the library is loaded: nothing for a plain run, and a warning on standard error */
    CHECK(run(quiet) && text_of(err)[0] == '\0');
    CHECK(run(warned));
    CHECK(strncmp(text_of(err), "kirimaspice: warning: ", 22) == 0 && strstr(text_of(err), ".unheardof"));
    const size_t before = strlen(text_of(err));

    /* To the host's function: the levels asked for, and nothing on standard error */
    CHECK(kirimaspice_set_log(KIRIMASPICE_LOG_WARNING, take, &seen) == KIRIMASPICE_OK);
    CHECK(run(warned) && seen.count[KIRIMASPICE_LOG_WARNING] == 1 && strstr(seen.warning, ".unheardof"));
    CHECK(seen.count[KIRIMASPICE_LOG_INFO] == 0 && seen.count[KIRIMASPICE_LOG_DEBUG] == 0);
    CHECK(kirimaspice_set_log(KIRIMASPICE_LOG_INFO, take, &seen) == KIRIMASPICE_OK);
    CHECK(run(quiet) && seen.count[KIRIMASPICE_LOG_INFO] > 0 && seen.count[KIRIMASPICE_LOG_DEBUG] == 0);
    CHECK(kirimaspice_set_log(KIRIMASPICE_LOG_DEBUG, take, &seen) == KIRIMASPICE_OK);
    CHECK(run(quiet) && seen.count[KIRIMASPICE_LOG_DEBUG] > 0);
    CHECK(!seen.malformed);

    /* A level that there is not changes nothing; off is off */
    memset(&seen, 0, sizeof seen);
    CHECK(kirimaspice_set_log((kirimaspice_log_level)(KIRIMASPICE_LOG_OFF + 1), NULL, NULL) == KIRIMASPICE_INVALID_ARGUMENT);
    CHECK(run(warned) && seen.count[KIRIMASPICE_LOG_WARNING] == 1);
    CHECK(kirimaspice_set_log(KIRIMASPICE_LOG_OFF, take, &seen) == KIRIMASPICE_OK);
    CHECK(run(warned) && seen.count[KIRIMASPICE_LOG_WARNING] == 1);
    CHECK(strlen(text_of(err)) == before);

    /* Back to standard error, with more than warnings */
    CHECK(kirimaspice_set_log(KIRIMASPICE_LOG_INFO, NULL, NULL) == KIRIMASPICE_OK);
    CHECK(run(quiet) && strstr(text_of(err) + before, "kirimaspice: info: "));

    CHECK(text_of(out)[0] == '\0');
    fclose(report);
    return wrong;
}
