// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
#include "kirimaspice/transient.h"
#include "kirimaspice/devices/device_evaluation_error.hpp"
#include "kirimaspice/solvers/transient_session.hpp"

#include <cstdio>
#include <stdexcept>
#include <utility>

#ifndef _WIN32
#include <locale.h>
#if __has_include(<xlocale.h>)
#include <xlocale.h>  // macOS
#endif
#endif

using kirimaspice::devices::Logic;
using kirimaspice::parser::NetlistParser;
using kirimaspice::solvers::TransientSession;

struct kirimaspice_transient {
    TransientSession session;
};

namespace {
#ifndef _WIN32
// The locale of the calling thread for as long as this stands. A session works
// in the C locale, as the program does: in the locale that the host has set
// with setlocale, i may not be the small letter of I (Turkish). The host's
// locale is back when a function returns and while its reader is called.
class ThreadLocale {
public:
    explicit ThreadLocale(locale_t locale) : before_(uselocale(locale)) {}
    ~ThreadLocale() { uselocale(before_); }
    ThreadLocale(const ThreadLocale&) = delete;
    ThreadLocale& operator=(const ThreadLocale&) = delete;

    static locale_t present() { return uselocale(locale_t{}); }
    static locale_t plain() {
        static const locale_t c = newlocale(LC_ALL_MASK, "C", locale_t{});
        return c;
    }

private:
    locale_t before_;
};
#else
struct ThreadLocale {
    explicit ThreadLocale(int) {}
    static int present() { return 0; }
    static int plain() { return 0; }
};
#endif

kirimaspice_status report(kirimaspice_error* error, kirimaspice_status status, const char* message) noexcept {
    if (error) std::snprintf(error->message, sizeof(error->message), "%s", message);
    return status;
}

template<class F>
kirimaspice_status checked(kirimaspice_error* error, F&& action) noexcept {
    try {
        if (error) error->message[0] = '\0';
        const ThreadLocale working(ThreadLocale::plain());
        return action();
    } catch (const kirimaspice::solvers::TransientInitializationError& e) {
        return report(error, KIRIMASPICE_SOLVE_FAILED, e.what());
    } catch (const kirimaspice::devices::DeviceEvaluationError& e) {
        return report(error, KIRIMASPICE_SOLVE_FAILED, e.what());
    } catch (const kirimaspice::parser::ParseError& e) {
        return report(error, KIRIMASPICE_INPUT_ERROR, e.what());
    } catch (const std::invalid_argument& e) {
        return report(error, KIRIMASPICE_INVALID_ARGUMENT, e.what());
    } catch (const std::logic_error& e) {
        return report(error, KIRIMASPICE_INVALID_STATE, e.what());
    } catch (const std::exception& e) {
        return report(error, KIRIMASPICE_INTERNAL_ERROR, e.what());
    } catch (...) {
        return report(error, KIRIMASPICE_INTERNAL_ERROR, "unknown exception");
    }
}

Logic logic(kirimaspice_logic value) {
    switch (value) {
        case KIRIMASPICE_LOGIC_0: return Logic::zero;
        case KIRIMASPICE_LOGIC_1: return Logic::one;
        case KIRIMASPICE_LOGIC_X: return Logic::x;
        case KIRIMASPICE_LOGIC_Z: return Logic::z;
        default: throw std::invalid_argument("invalid digital logic value");
    }
}

kirimaspice_status begin(const char* input, bool file, const kirimaspice_session_inputs& initial,
                        kirimaspice_transient** out, kirimaspice_error* error) {
    if (out) *out = nullptr;
    if (!input || !out || (initial.digital_count && !initial.digital) || (initial.voltage_count && !initial.voltages))
        return report(error, KIRIMASPICE_INVALID_ARGUMENT, "missing input or output handle");
    const auto host = ThreadLocale::present();
    return checked(error, [&] {
        std::vector<kirimaspice::solvers::DigitalDrive> drives;
        for (size_t i = 0; i < initial.digital_count; ++i) {
            const auto& drive = initial.digital[i];
            if (!drive.signal) throw std::invalid_argument("missing digital signal name");
            drives.push_back({drive.signal, logic(drive.value)});
        }
        std::vector<kirimaspice::solvers::SourceVoltage> voltages;
        for (size_t i = 0; i < initial.voltage_count; ++i) {
            const auto& drive = initial.voltages[i];
            if (!drive.source) throw std::invalid_argument("missing voltage source name");
            voltages.push_back({drive.source, drive.volts});
        }
        NetlistParser parser;
        try {
            auto deck = file ? parser.parse_file(input) : parser.parse_string(input);
            TransientSession::InitialInputReader read_input;
            if (initial.read_digital) {
                read_input = [&initial, host](const std::string& name) {
                    const ThreadLocale calling(host);
                    kirimaspice_logic value = KIRIMASPICE_LOGIC_X;
                    if (initial.read_digital(initial.context, name.c_str(), &value) != 0)
                        throw std::invalid_argument("could not resolve D/A input: " + name);
                    return logic(value);
                };
            }
            *out = new kirimaspice_transient{TransientSession(std::move(deck), drives, read_input, voltages)};
        } catch (const kirimaspice::solvers::TransientInitializationError&) {
            throw;
        } catch (const kirimaspice::devices::DeviceEvaluationError&) {
            // A device equation that fails at the operating point stops the
            // analysis, as in advance and in the program (exit code 1).
            throw;
        } catch (const std::runtime_error& e) {
            // Includes unreadable files and errors expanding subcircuits.
            return report(error, KIRIMASPICE_INPUT_ERROR, e.what());
        }
        return KIRIMASPICE_OK;
    });
}
} // namespace

kirimaspice_status kirimaspice_transient_begin(const char* netlist, kirimaspice_transient** out, kirimaspice_error* error) {
    return begin(netlist, false, {}, out, error);
}
kirimaspice_status kirimaspice_transient_begin_file(const char* path, kirimaspice_transient** out, kirimaspice_error* error) {
    return begin(path, true, {}, out, error);
}
kirimaspice_status kirimaspice_transient_begin_with_inputs(const char* netlist, const kirimaspice_drive* inputs,
        size_t count, kirimaspice_transient** out, kirimaspice_error* error) {
    return begin(netlist, false, {inputs, count, nullptr, nullptr, nullptr, 0}, out, error);
}
kirimaspice_status kirimaspice_transient_begin_file_with_inputs(const char* path, const kirimaspice_drive* inputs,
        size_t count, kirimaspice_transient** out, kirimaspice_error* error) {
    return begin(path, true, {inputs, count, nullptr, nullptr, nullptr, 0}, out, error);
}
kirimaspice_status kirimaspice_transient_begin_file_with_reader(const char* path,
        kirimaspice_initial_input_reader reader, void* context, kirimaspice_transient** out, kirimaspice_error* error) {
    if (!reader) {
        if (out) *out = nullptr;
        return report(error, KIRIMASPICE_INVALID_ARGUMENT, "missing initial input reader");
    }
    return begin(path, true, {nullptr, 0, reader, context, nullptr, 0}, out, error);
}
kirimaspice_status kirimaspice_transient_begin_configured(const char* netlist, const kirimaspice_session_inputs* inputs,
        kirimaspice_transient** out, kirimaspice_error* error) {
    return begin(netlist, false, inputs ? *inputs : kirimaspice_session_inputs{}, out, error);
}
kirimaspice_status kirimaspice_transient_begin_file_configured(const char* path, const kirimaspice_session_inputs* inputs,
        kirimaspice_transient** out, kirimaspice_error* error) {
    return begin(path, true, inputs ? *inputs : kirimaspice_session_inputs{}, out, error);
}
kirimaspice_status kirimaspice_transient_drive_voltage(kirimaspice_transient* s, const char* source, double volts,
                                                      kirimaspice_error* error) {
    if (!s || !source) return report(error, KIRIMASPICE_INVALID_ARGUMENT, "missing session or voltage source");
    return checked(error, [&] { s->session.drive_voltage(source, volts); return KIRIMASPICE_OK; });
}
const char* kirimaspice_transient_input_name(const kirimaspice_transient* s, size_t index) {
    return s && index < s->session.input_names().size() ? s->session.input_names()[index].c_str() : nullptr;
}
const char* kirimaspice_transient_output_name(const kirimaspice_transient* s, size_t index) {
    return s && index < s->session.output_names().size() ? s->session.output_names()[index].c_str() : nullptr;
}
kirimaspice_status kirimaspice_transient_drive(kirimaspice_transient* s, const char* signal, kirimaspice_logic value,
                                               kirimaspice_error* error) {
    if (!s || !signal) return report(error, KIRIMASPICE_INVALID_ARGUMENT, "missing session or signal");
    return checked(error, [&] { s->session.drive(signal, logic(value)); return KIRIMASPICE_OK; });
}
kirimaspice_status kirimaspice_transient_sample(const kirimaspice_transient* s, size_t index,
                                               kirimaspice_digital_sample* out) {
    if (!s || !out || index >= s->session.output_names().size()) return KIRIMASPICE_INVALID_ARGUMENT;
    const auto& sample = s->session.sample(index);
    const auto value = sample.value == Logic::one ? KIRIMASPICE_LOGIC_1 :
                       sample.value == Logic::zero ? KIRIMASPICE_LOGIC_0 : KIRIMASPICE_LOGIC_X;
    *out = {value, sample.time, sample.delay};
    return KIRIMASPICE_OK;
}
kirimaspice_status kirimaspice_transient_stop_time(const kirimaspice_transient* s, double* out) {
    if (!s || !out) return KIRIMASPICE_INVALID_ARGUMENT;
    *out = s->session.stop_time();
    return KIRIMASPICE_OK;
}
kirimaspice_status kirimaspice_transient_point(const kirimaspice_transient* s, kirimaspice_point* out) {
    if (!s || !out) return KIRIMASPICE_INVALID_ARGUMENT;
    const auto& p = s->session.point();
    *out = {p.time, p.node_voltages.data(), p.node_voltages.size(), p.branch_currents.data(), p.branch_currents.size()};
    return KIRIMASPICE_OK;
}
const char* kirimaspice_transient_node_name(const kirimaspice_transient* s, size_t index) {
    return s && index < s->session.node_names().size() ? s->session.node_names()[index].c_str() : nullptr;
}
const char* kirimaspice_transient_branch_name(const kirimaspice_transient* s, size_t index) {
    return s && index < s->session.branch_names().size() ? s->session.branch_names()[index].c_str() : nullptr;
}
kirimaspice_status kirimaspice_transient_advance(kirimaspice_transient* s, double limit, kirimaspice_error* error) {
    if (!s) return report(error, KIRIMASPICE_INVALID_ARGUMENT, "missing session");
    return checked(error, [&] {
        if (s->session.advance(limit) != kirimaspice::ConvergenceStatus::SUCCESS) {
            const auto& cause = s->session.step_error();
            const auto message = (cause.empty() ? "transient step failed" : cause) + "; rollback before retry";
            return report(error, KIRIMASPICE_SOLVE_FAILED, message.c_str());
        }
        return KIRIMASPICE_OK;
    });
}
kirimaspice_status kirimaspice_transient_commit(kirimaspice_transient* s, kirimaspice_error* error) {
    if (!s) return report(error, KIRIMASPICE_INVALID_ARGUMENT, "missing session");
    return checked(error, [&] { s->session.commit(); return KIRIMASPICE_OK; });
}
kirimaspice_status kirimaspice_transient_rollback(kirimaspice_transient* s, kirimaspice_error* error) {
    if (!s) return report(error, KIRIMASPICE_INVALID_ARGUMENT, "missing session");
    return checked(error, [&] { s->session.rollback(); return KIRIMASPICE_OK; });
}
void kirimaspice_transient_end(kirimaspice_transient* s) { delete s; }
