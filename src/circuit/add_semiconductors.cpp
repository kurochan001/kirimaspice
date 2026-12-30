// Copyright (c) 2026 The kirimaspice Authors
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Semiconductor models, contacts and internal nodes of the circuit.
#include "kirimaspice/circuit/circuit_graph.hpp"
#include "kirimaspice/devices/resistor.hpp"
#include "kirimaspice/devices/diode.hpp"
#include "kirimaspice/devices/bjt_npn.hpp"
#include "kirimaspice/devices/bjt_pnp.hpp"
#include "kirimaspice/devices/epitaxial_layer.hpp"
#include "kirimaspice/devices/piecewise_diode.hpp"
#include "kirimaspice/devices/power_mosfet.hpp"
#include "kirimaspice/devices/mosfet_level1.hpp"  // Unified MOSFET Level 1
#include "kirimaspice/devices/mosfet_level3.hpp"  // Unified MOSFET Level 3
#include "kirimaspice/devices/mosfet_bsim3.hpp"  // Unified BSIM3 template
#include "kirimaspice/devices/bsim4_access_resistance.hpp"
#include "kirimaspice/devices/mosfet_bsim4.hpp"  // Unified BSIM4 template
#include "kirimaspice/devices/mosfet_sic.hpp"    // Unified SiC MOSFET
#include "kirimaspice/devices/gan_hemt.hpp"      // Unified GaN HEMT
#include "kirimaspice/devices/finfet.hpp"        // Unified FinFET
#include "kirimaspice/devices/vdmos.hpp"         // Unified VDMOS
#include "kirimaspice/devices/igbt.hpp"          // Unified IGBT
#include "kirimaspice/devices/scr.hpp"           // Unified SCR
#include "kirimaspice/devices/triac.hpp"
#include "kirimaspice/devices/mesfet.hpp"
#include "kirimaspice/devices/jfet.hpp"
#include "kirimaspice/devices/jfet_level2.hpp"

#include <spdlog/spdlog.h>

#include <memory>
#include <optional>
#include <string>
#include <utility>

namespace kirimaspice::circuit {

void CircuitGraph::add_diode(const std::string& name, const std::string& anode, const std::string& cathode,
                             const devices::DiodeParams& card) {
    const NodeId anode_id = add_node(anode), cathode_id = add_node(cathode);
    const NodeId charge = card.soft_recovery() ? add_node(name + "#qp") : NODE_GND;
    const DeviceId id = next_device_id_++;
    register_device(name, std::make_shared<devices::Diode>(id, name, anode_id, cathode_id, card, charge));
    if (auto [edge, success] = boost::add_edge(anode_id, cathode_id, graph_); success) {
        graph_[edge].device_id = id;
    }
    spdlog::debug("Added diode: {} {} {} Is={:.3e}A N={:.3f}", name, anode, cathode, card.is, card.n);
}

void CircuitGraph::add_piecewise_diode(const std::string& name, const std::string& anode, const std::string& cathode,
                                       const devices::PiecewiseDiodeParams& params) {
    const NodeId anode_id = add_node(anode), cathode_id = add_node(cathode);
    const DeviceId id = next_device_id_++;
    register_device(name, std::make_shared<devices::PiecewiseDiode>(id, name, anode_id, cathode_id, params));
    if (auto [edge, success] = boost::add_edge(anode_id, cathode_id, graph_); success) {
        graph_[edge].device_id = id;
    }
}

void CircuitGraph::add_diode(const std::string& name,
                             const std::string& anode,
                             const std::string& cathode,
                             Real is,
                             Real n,
                             Real cj0,
                             Real vj,
                             Real m,
                             Real xti,
                             Real eg,
                             Real tnom) {
    devices::DiodeParams card;
    card.is = is;
    card.n = n;
    card.cjo = cj0;
    card.vj = vj;
    card.m = m;
    card.xti = xti;
    card.eg = eg;
    card.tnom = tnom;
    add_diode(name, anode, cathode, card);
}

NodeId CircuitGraph::series_resistor_node(const std::string& device, const std::string& terminal,
                                          const char* node, const char* resistor, Real resistance) {
    if (!(resistance > 0.0)) {
        return add_node(terminal);
    }
    const std::string inner = device + "#" + node;
    add_resistor(device + "#" + resistor, terminal, inner, resistance);
    return add_node(inner);
}

std::pair<std::string, std::string> CircuitGraph::add_fet_contacts(
    const std::string& device, const std::string& drain, const std::string& source, Real rd, Real rs) {
    auto contact = [&](const std::string& terminal, const char* node, const char* resistor, Real r) {
        if (!(r > 0.0)) return terminal;
        const NodeId inner = series_resistor_node(device, terminal, node, resistor, r);
        return node_names_.at(inner);
    };
    return {contact(drain, "drain", "rd", rd), contact(source, "source", "rs", rs)};
}

void CircuitGraph::add_bjt(const std::string& name, const std::string& collector,
                           const std::string& base, const std::string& emitter, bool pnp,
                           const devices::BJTParams& p, const std::optional<std::string>& substrate) {
    // Keep the external terminals in netlist order, then add internal nodes
    // for the contacts that have a series resistance.
    add_node(collector);
    const NodeId contact = add_node(base);
    add_node(emitter);
    const auto substrate_id = substrate ? std::optional(add_node(*substrate)) : std::nullopt;
    const auto contact_node = [&](const std::string& terminal, const char* node, const char* resistor, Real resistance,
                                  Real first, Real second) {
        const NodeId inner = series_resistor_node(name, terminal, node, resistor, resistance / p.emitter_size());
        if (resistance > 0.0 && (first != 0.0 || second != 0.0)) {
            static_cast<devices::Resistor&>(*get_device(name + "#" + resistor))
                .set_temperature_coefficients(first, second, p.tnom);
        }
        return inner;
    };
    // With quasi-saturation the epitaxial layer lies between RC and the
    // intrinsic collector
    const bool layer = p.rco > 0.0;
    const NodeId contact_side = contact_node(collector, layer ? "collcx" : "collector", "rc", p.rc, p.trc1, p.trc2);
    const NodeId collector_id = layer ? add_node(name + "#collector") : contact_side;
    const NodeId emitter_id = contact_node(emitter, "emitter", "re", p.re, p.tre1, p.tre2);
    const NodeId intrinsic_base = p.rb > 0.0 ? add_node(name + "#base") : contact;
    const DeviceId id = next_device_id_++;
    std::shared_ptr<devices::Device> bjt;
    if (pnp) {
        bjt = std::make_shared<devices::BJT_PNP>(
            id, name, collector_id, intrinsic_base, emitter_id, p, contact, substrate_id);
    } else {
        bjt = std::make_shared<devices::BJT_NPN>(
            id, name, collector_id, intrinsic_base, emitter_id, p, contact, substrate_id);
    }
    register_device(name, bjt);
    auto [edge, success] = boost::add_edge(collector_id, emitter_id, graph_);
    if (success) {
        graph_[edge].device_id = id;
    }
    if (layer) {
        const DeviceId layer_id = next_device_id_++;
        register_device(name + "#rco", std::make_shared<devices::EpitaxialLayer>(layer_id, name + "#rco", contact_side,
                                                                                collector_id, intrinsic_base, pnp, p));
        auto [layer_edge, added] = boost::add_edge(contact_side, collector_id, graph_);
        if (added) graph_[layer_edge].device_id = layer_id;
    }
}

void CircuitGraph::add_power_mosfet(const std::string& name, const std::string& drain, const std::string& gate,
                                    const std::string& source, const devices::PowerMosfetParams& p) {
    for (const auto& terminal : {drain, gate, source}) add_node(terminal);
    const auto resistor = [&](const std::string& suffix, const std::string& from, const std::string& to, Real resistance,
                              Real first, Real second) {
        add_resistor(name + suffix, from, to, resistance / p.copies);
        static_cast<devices::Resistor&>(*get_device(name + suffix)).set_temperature_coefficients(first, second, p.tnom);
    };
    // The inner end of a resistance, or the terminal without one
    const auto inner = [&](const std::string& terminal, const char* node, Real resistance) {
        return resistance > 0.0 ? name + "#" + node : terminal;
    };
    const std::string inner_drain = inner(drain, "drain", p.rd), inner_gate = inner(gate, "gate", p.rg);
    const std::string inner_source = inner(source, "source", p.rs), body = inner(source, "bodyend", p.rb);
    if (p.rg > 0.0) resistor("#rg", gate, inner_gate, p.rg, p.trg1, p.trg2);
    if (p.rs > 0.0) resistor("#rs", source, inner_source, p.rs, p.trs1, p.trs2);
    if (p.rds > 0.0) resistor("#rds", drain, source, p.rds, 0.0, 0.0);
    const auto place = [&](const std::string& element, NodeId from, NodeId to, const auto& make) {
        const DeviceId id = next_device_id_++;
        register_device(element, make(id));
        if (auto [edge, success] = boost::add_edge(from, to, graph_); success) graph_[edge].device_id = id;
    };
    const NodeId d = add_node(drain), s = add_node(source);
    const NodeId channel_drain = add_node(inner_drain), channel_source = add_node(inner_source);
    if (p.has_drift_law()) {
        place(name + "#rd", d, channel_drain, [&](DeviceId id) {
            return std::make_shared<devices::DriftResistance>(id, name + "#rd", d, channel_drain, s, p);
        });
    } else if (p.rd > 0.0) {
        resistor("#rd", drain, inner_drain, p.rd, p.trd1, p.trd2);
    }
    place(name, channel_drain, channel_source, [&](DeviceId id) {
        return std::make_shared<devices::PowerMosfet>(id, name, channel_drain, add_node(inner_gate), channel_source, p);
    });

    // The body diode, with RB at the source, lies beside the channel and RD
    // and RS. It conducts from the source of an N channel to its drain
    if (p.rb > 0.0) resistor("#rb", source, body, p.rb, p.trb1, p.trb2);
    if (p.p_channel) add_diode(name + "#body", drain, body, p.body_diode());
    else add_diode(name + "#body", body, drain, p.body_diode());
    get_device(name + "#body")->set_parallel_copies(p.copies);
}

void CircuitGraph::add_bjt_npn(const std::string& name,
                               const std::string& collector,
                               const std::string& base,
                               const std::string& emitter,
                               Real is,
                               Real beta_f,
                               Real n,
                               Real kf,
                               Real af,
                               Real ff,
                               Real ise,
                               Real ne,
                               Real isc_leak,
                               Real nc) {
    NodeId collector_id = add_node(collector);
    NodeId base_id = add_node(base);
    NodeId emitter_id = add_node(emitter);

    DeviceId id = next_device_id_++;
    auto bjt = std::make_shared<devices::BJT_NPN>(id, name, collector_id, base_id, emitter_id,
                                                    is, beta_f, n,
                                                    -1.0, 1.0, 1.0,  // isc, beta_r, nr (defaults)
                                                    0.0, 0.0,        // vaf, var (Early effect, defaults to no effect)
                                                    0.0, 0.0,        // ikf, ikr (high-current effect, defaults to no effect)
                                                    0.0, 0.0, 0.0,   // rb, rbm, irb (base resistance, defaults to no resistance)
                                                    ise, ne, isc_leak, nc,  // ise, ne, isc_leak, nc (non-ideal currents)
                                                    0.0, 0.75, 0.33,  // cje, vje, mje
                                                    0.0, 0.75, 0.33,  // cjc, vjc, mjc
                                                    0.0, 0.0,         // tf, tr
                                                    kf, af, ff);      // Noise parameters

    register_device(name, bjt);

    // Add edges: C-B and B-E (BJT is a 3-terminal device)
    auto [edge_cb, success_cb] = boost::add_edge(collector_id, base_id, graph_);
    if (success_cb) {
        graph_[edge_cb].device_id = id;
    }

    auto [edge_be, success_be] = boost::add_edge(base_id, emitter_id, graph_);
    if (success_be) {
        graph_[edge_be].device_id = id;
    }

    spdlog::debug("Added BJT_NPN: {} C={} B={} E={} Is={:.3e}A βF={:.1f} N={:.3f} Kf={:.3e} AF={:.2f} FF={:.2f}",
                  name, collector, base, emitter, is, beta_f, n, kf, af, ff);
}

void CircuitGraph::add_bjt_pnp(const std::string& name,
                               const std::string& collector,
                               const std::string& base,
                               const std::string& emitter,
                               Real is,
                               Real beta_f,
                               Real n,
                               Real kf,
                               Real af,
                               Real ff,
                               Real ise,
                               Real ne,
                               Real isc_leak,
                               Real nc) {
    NodeId collector_id = add_node(collector);
    NodeId base_id = add_node(base);
    NodeId emitter_id = add_node(emitter);

    DeviceId id = next_device_id_++;
    auto bjt = std::make_shared<devices::BJT_PNP>(id, name, collector_id, base_id, emitter_id,
                                                    is, beta_f, n,
                                                    -1.0, 1.0, 1.0,  // isc, beta_r, nr (defaults)
                                                    0.0, 0.0,        // vaf, var (Early effect, defaults to no effect)
                                                    0.0, 0.0,        // ikf, ikr (high-current effect, defaults to no effect)
                                                    0.0, 0.0, 0.0,   // rb, rbm, irb (base resistance, defaults to no resistance)
                                                    ise, ne, isc_leak, nc,  // ise, ne, isc_leak, nc (non-ideal currents)
                                                    0.0, 0.75, 0.33,  // cje, vje, mje
                                                    0.0, 0.75, 0.33,  // cjc, vjc, mjc
                                                    0.0, 0.0,         // tf, tr
                                                    kf, af, ff);      // Noise parameters

    register_device(name, bjt);

    // Add edges: C-B and B-E (BJT is a 3-terminal device)
    auto [edge_cb, success_cb] = boost::add_edge(collector_id, base_id, graph_);
    if (success_cb) {
        graph_[edge_cb].device_id = id;
    }

    auto [edge_be, success_be] = boost::add_edge(base_id, emitter_id, graph_);
    if (success_be) {
        graph_[edge_be].device_id = id;
    }

    spdlog::debug("Added BJT_PNP: {} C={} B={} E={} Is={:.3e}A βF={:.1f} N={:.3f} Kf={:.3e} AF={:.2f} FF={:.2f}",
                  name, collector, base, emitter, is, beta_f, n, kf, af, ff);
}

void CircuitGraph::add_mosfet_n(const std::string& name,
                                const std::string& drain,
                                const std::string& gate,
                                const std::string& source,
                                Real kp,
                                Real w,
                                Real l,
                                Real vth,
                                Real cgso,
                                Real cgdo,
                                Real cgbo,
                                Real kf,
                                Real af,
                                Real gamma,
                                Real kt1,
                                Real kt2,
                                Real ute,
                                Real tnom) {
    NodeId drain_id = add_node(drain);
    NodeId gate_id = add_node(gate);
    NodeId source_id = add_node(source);

    DeviceId id = next_device_id_++;
    auto mosfet = std::make_shared<devices::MOSFET_N>(id, name, drain_id, gate_id, source_id,
                                                        kp, w, l, vth,
                                                        cgso, cgdo, cgbo,  // Overlap capacitances
                                                        kf, af, gamma,     // Noise parameters
                                                        kt1, kt2, ute, tnom); // Temperature parameters

    register_device(name, mosfet);

    // Add edges: D-G and G-S (MOSFET is a 3-terminal device)
    auto [edge_dg, success_dg] = boost::add_edge(drain_id, gate_id, graph_);
    if (success_dg) {
        graph_[edge_dg].device_id = id;
    }

    auto [edge_gs, success_gs] = boost::add_edge(gate_id, source_id, graph_);
    if (success_gs) {
        graph_[edge_gs].device_id = id;
    }

    Real beta = kp * w / l;
    spdlog::info("Added MOSFET_N: {} DevID={} D={}({}) G={}({}) S={}({}) Kp={:.3e} W={:.3e} L={:.3e} Vth={:.3f} β={:.3e}",
                  name, id, drain, drain_id, gate, gate_id, source, source_id, kp, w, l, vth, beta);
}

void CircuitGraph::add_mosfet_p(const std::string& name,
                                const std::string& drain,
                                const std::string& gate,
                                const std::string& source,
                                Real kp,
                                Real w,
                                Real l,
                                Real vth,
                                Real cgso,
                                Real cgdo,
                                Real cgbo,
                                Real kf,
                                Real af,
                                Real gamma,
                                Real kt1,
                                Real kt2,
                                Real ute,
                                Real tnom) {
    NodeId drain_id = add_node(drain);
    NodeId gate_id = add_node(gate);
    NodeId source_id = add_node(source);

    DeviceId id = next_device_id_++;
    auto mosfet = std::make_shared<devices::MOSFET_P>(id, name, drain_id, gate_id, source_id,
                                                        kp, w, l, vth,
                                                        cgso, cgdo, cgbo,  // Overlap capacitances
                                                        kf, af, gamma,     // Noise parameters
                                                        kt1, kt2, ute, tnom); // Temperature parameters

    register_device(name, mosfet);

    // Add edges: D-G and G-S (MOSFET is a 3-terminal device)
    auto [edge_dg, success_dg] = boost::add_edge(drain_id, gate_id, graph_);
    if (success_dg) {
        graph_[edge_dg].device_id = id;
    }

    auto [edge_gs, success_gs] = boost::add_edge(gate_id, source_id, graph_);
    if (success_gs) {
        graph_[edge_gs].device_id = id;
    }

    Real beta = kp * w / l;
    spdlog::info("Added MOSFET_P: {} DevID={} D={}({}) G={}({}) S={}({}) Kp={:.3e} W={:.3e} L={:.3e} Vth={:.3f} β={:.3e}",
                  name, id, drain, drain_id, gate, gate_id, source, source_id, kp, w, l, vth, beta);
}

//==============================================================================
// MOSFET Level 3
//==============================================================================

void CircuitGraph::add_mosfet_level3_n(const std::string& name,
                                         const std::string& drain,
                                         const std::string& gate,
                                         const std::string& source,
                                         const std::string& bulk,
                                         const devices::MOSFETLevel3Params& params) {
    // The terminals first, so that a device without RD and RS has the nodes
    // it had; then RD and RS (series_resistor_node), between the drain and
    // the source and the nodes of the channel
    add_node(drain);
    NodeId gate_id = add_node(gate);
    add_node(source);
    NodeId bulk_id = add_node(bulk);
    const auto [rd, rs] = params.contact_resistances();
    NodeId drain_id = series_resistor_node(name, drain, "drain", "rd", rd);
    NodeId source_id = series_resistor_node(name, source, "source", "rs", rs);

    DeviceId id = next_device_id_++;
    auto mosfet = std::make_shared<devices::MOSFET_Level3_N>(id, name, drain_id, gate_id, source_id, bulk_id, params);

    register_device(name, mosfet);

    // Add edges: D-G and G-S
    auto [edge_dg, success_dg] = boost::add_edge(drain_id, gate_id, graph_);
    if (success_dg) {
        graph_[edge_dg].device_id = id;
    }

    auto [edge_gs, success_gs] = boost::add_edge(gate_id, source_id, graph_);
    if (success_gs) {
        graph_[edge_gs].device_id = id;
    }

    spdlog::debug("Added MOSFET_Level3_N: {} D={} G={} S={} B={} W={:.3e}m L={:.3e}m VTO={:.3f}V",
                  name, drain, gate, source, bulk, params.w, params.l, params.vto);
}

void CircuitGraph::add_mosfet_level3_p(const std::string& name,
                                         const std::string& drain,
                                         const std::string& gate,
                                         const std::string& source,
                                         const std::string& bulk,
                                         const devices::MOSFETLevel3Params& params) {
    // The terminals first, so that a device without RD and RS has the nodes
    // it had; then RD and RS (series_resistor_node), between the drain and
    // the source and the nodes of the channel
    add_node(drain);
    NodeId gate_id = add_node(gate);
    add_node(source);
    NodeId bulk_id = add_node(bulk);
    const auto [rd, rs] = params.contact_resistances();
    NodeId drain_id = series_resistor_node(name, drain, "drain", "rd", rd);
    NodeId source_id = series_resistor_node(name, source, "source", "rs", rs);

    DeviceId id = next_device_id_++;
    auto mosfet = std::make_shared<devices::MOSFET_Level3_P>(id, name, drain_id, gate_id, source_id, bulk_id, params);

    register_device(name, mosfet);

    // Add edges: D-G and G-S
    auto [edge_dg, success_dg] = boost::add_edge(drain_id, gate_id, graph_);
    if (success_dg) {
        graph_[edge_dg].device_id = id;
    }

    auto [edge_gs, success_gs] = boost::add_edge(gate_id, source_id, graph_);
    if (success_gs) {
        graph_[edge_gs].device_id = id;
    }

    spdlog::debug("Added MOSFET_Level3_P: {} D={} G={} S={} B={} W={:.3e}m L={:.3e}m VTO={:.3f}V",
                  name, drain, gate, source, bulk, params.w, params.l, params.vto);
}

//==============================================================================
// BSIM3 MOSFETs
//==============================================================================

template <class Mosfet>
void CircuitGraph::add_mosfet_bsim3(const std::string& name, const std::string& drain, const std::string& gate,
                                    const std::string& source, const std::string& bulk,
                                    const devices::BSIM3Params& params) {
    const NodeId drain_id = series_resistor_node(name, drain, "drain", "rd", params.diffusion_resistance(false));
    const NodeId gate_id = add_node(gate);
    const NodeId source_id = series_resistor_node(name, source, "source", "rs", params.diffusion_resistance(true));
    const NodeId bulk_id = add_node(bulk);

    const DeviceId id = next_device_id_++;
    register_device(name, std::make_shared<Mosfet>(id, name, drain_id, gate_id, source_id, bulk_id, params));
    for (const auto& [from, to] : {std::pair{drain_id, gate_id}, {gate_id, source_id}}) {
        const auto [edge, added] = boost::add_edge(from, to, graph_);
        if (added) graph_[edge].device_id = id;
    }
    spdlog::debug("Added BSIM3: {} D={} G={} S={} B={} W={:.3e}m L={:.3e}m", name, drain, gate, source, bulk,
                  params.w, params.l);
}

void CircuitGraph::add_mosfet_bsim3_n(const std::string& name, const std::string& drain, const std::string& gate,
                                      const std::string& source, const std::string& bulk,
                                      const devices::BSIM3Params& params) {
    add_mosfet_bsim3<devices::MOSFET_BSIM3_N>(name, drain, gate, source, bulk, params);
}

void CircuitGraph::add_mosfet_bsim3_p(const std::string& name, const std::string& drain, const std::string& gate,
                                      const std::string& source, const std::string& bulk,
                                      const devices::BSIM3Params& params) {
    add_mosfet_bsim3<devices::MOSFET_BSIM3_P>(name, drain, gate, source, bulk, params);
}

template<class Mosfet>
void CircuitGraph::add_mosfet_bsim4(const std::string& name, const std::string& drain, const std::string& gate,
                                    const std::string& source, const std::string& bulk,
                                    const devices::BSIM4Params& card) {
    // The resistances below take the parameters of this size and polarity
    devices::BSIM4Params params = card;
    params.type = Mosfet::device_type == DeviceType::MOSFET_BSIM4_N ? 1.0 : -1.0;
    params.compute_derived_params();
    for (const auto& correction : params.corrections) {
        if (warned_corrections_.insert(correction).second) spdlog::warn("{}: BSIM4 {}", name, correction);
    }
    const Real gate_resistance = params.gate_electrode_resistance();
    const bool external_ldd = params.rdsmod == 1;
    const NodeId drain_id = external_ldd ? add_node(name + "#drain")
        : series_resistor_node(name, drain, "drain", "rd", params.diffusion_resistance(false));
    const NodeId contact = series_resistor_node(name, gate, "gate", "rg", gate_resistance);
    const bool input_resistance = params.has_intrinsic_gate_resistance();
    const NodeId gate_id = input_resistance ? add_node(name + "#gate_intrinsic") : contact;
    const NodeId source_id = external_ldd ? add_node(name + "#source")
        : series_resistor_node(name, source, "source", "rs", params.diffusion_resistance(true));
    NodeId bulk_id = add_node(bulk);
    std::optional<typename Mosfet::JunctionBodies> junction_bodies;
    if (const auto conductances = params.body_conductances()) {
        const std::string body = name + "#body", at_drain = name + "#drain_body", at_source = name + "#source_body";
        bulk_id = add_node(body);
        junction_bodies = {add_node(at_drain), add_node(at_source)};
        const auto connect = [&](const char* resistor, const std::string& from, const std::string& to, Real conductance) {
            if (conductance > 0.0) add_resistor(name + resistor, from, to, 1.0 / conductance);
        };
        connect("#rbpb", body, bulk, conductances->bulk);
        connect("#rbps", body, at_source, conductances->source);
        connect("#rbpd", body, at_drain, conductances->drain);
        connect("#rbsb", at_source, bulk, conductances->source_to_bulk);
        connect("#rbdb", at_drain, bulk, conductances->drain_to_bulk);
    }
    if (external_ldd) {
        const auto model = std::make_shared<const devices::BSIM4Params>(params);
        auto add_access = [&](const std::string& terminal, NodeId inner, bool is_source) {
            const NodeId outer = add_node(terminal);
            const auto branch = static_cast<BranchId>(voltage_sources_.size());
            const auto access_name = name + (is_source ? "#rs" : "#rd");
            auto access = std::make_shared<devices::BSIM4AccessResistance>(
                next_device_id_++, access_name, outer, inner, gate_id, bulk_id, branch, model, is_source, params.type);
            voltage_sources_.push_back(access);
            register_device(access_name, access);
            auto [edge, added] = boost::add_edge(outer, inner, graph_);
            if (added) graph_[edge].device_id = access->id();
        };
        add_access(drain, drain_id, false);
        add_access(source, source_id, true);
    }

    DeviceId id = next_device_id_++;
    auto mosfet = std::make_shared<Mosfet>(id, name, drain_id, gate_id, source_id, bulk_id, params,
                                           input_resistance ? std::optional<NodeId>(contact) : std::nullopt,
                                           junction_bodies);

    register_device(name, mosfet);

    // Add edges: D-G and G-S
    auto [edge_dg, success_dg] = boost::add_edge(drain_id, gate_id, graph_);
    if (success_dg) {
        graph_[edge_dg].device_id = id;
    }

    auto [edge_gs, success_gs] = boost::add_edge(gate_id, source_id, graph_);
    if (success_gs) {
        graph_[edge_gs].device_id = id;
    }

    if (input_resistance) {
        auto [edge, added] = boost::add_edge(contact, gate_id, graph_);
        if (added) graph_[edge].device_id = id;
    }
    spdlog::debug("Added BSIM4: {} D={} G={} S={} B={} W={:.3e}m L={:.3e}m VTH0={:.3f}V",
                  name, drain, gate, source, bulk, params.w, params.l, params.vth0);
}

void CircuitGraph::add_mosfet_bsim4_n(const std::string& name,
                                       const std::string& drain,
                                       const std::string& gate,
                                       const std::string& source,
                                       const std::string& bulk,
                                       const devices::BSIM4Params& params) {
    add_mosfet_bsim4<devices::MOSFET_BSIM4_N>(name, drain, gate, source, bulk, params);
}

void CircuitGraph::add_mosfet_bsim4_p(const std::string& name,
                                       const std::string& drain,
                                       const std::string& gate,
                                       const std::string& source,
                                       const std::string& bulk,
                                       const devices::BSIM4Params& params) {
    add_mosfet_bsim4<devices::MOSFET_BSIM4_P>(name, drain, gate, source, bulk, params);
}

//==============================================================================
// SiC MOSFET
//==============================================================================

void CircuitGraph::add_mosfet_sic_n(const std::string& name,
                                     const std::string& drain,
                                     const std::string& gate,
                                     const std::string& source,
                                     Real kp, Real w, Real l, Real vth,
                                     Real theta, Real rdrift, Real nfs, Real vbd,
                                     Real cgso, Real cgdo, Real cgbo,
                                     Real cjo, Real pb, Real mj,
                                     Real kf, Real af, Real ef, Real gamma,
                                     Real kt1, Real kt2, Real ute, Real rdtemp, Real tnom) {
    NodeId drain_id = add_node(drain);
    NodeId gate_id = add_node(gate);
    NodeId source_id = add_node(source);

    DeviceId id = next_device_id_++;
    auto mosfet = std::make_shared<devices::MOSFET_SiC_N>(
        id, name, drain_id, gate_id, source_id,
        kp, w, l, vth,
        theta, rdrift, nfs, vbd,
        cgso, cgdo, cgbo,
        cjo, pb, mj,
        kf, af, ef, gamma,
        kt1, kt2, ute, rdtemp, tnom);

    register_device(name, mosfet);

    // Add edges: D-G and G-S
    auto [edge_dg, success_dg] = boost::add_edge(drain_id, gate_id, graph_);
    if (success_dg) {
        graph_[edge_dg].device_id = id;
    }

    auto [edge_gs, success_gs] = boost::add_edge(gate_id, source_id, graph_);
    if (success_gs) {
        graph_[edge_gs].device_id = id;
    }

    spdlog::debug("Added MOSFET_SiC_N: {} D={} G={} S={} Kp={:.3e}A/V² W={:.3e}m L={:.3e}m "
                  "Vth={:.3f}V β={:.3e}A/V² Rdrift={:.3e}Ω THETA={:.3e}V⁻¹ Vbd={:.1f}V",
                  name, drain, gate, source, kp, w, l, vth, kp * w / l, rdrift, theta, vbd);
}

void CircuitGraph::add_mosfet_sic_p(const std::string& name,
                                     const std::string& drain,
                                     const std::string& gate,
                                     const std::string& source,
                                     Real kp, Real w, Real l, Real vth,
                                     Real theta, Real rdrift, Real nfs, Real vbd,
                                     Real cgso, Real cgdo, Real cgbo,
                                     Real cjo, Real pb, Real mj,
                                     Real kf, Real af, Real ef, Real gamma,
                                     Real kt1, Real kt2, Real ute, Real rdtemp, Real tnom) {
    NodeId drain_id = add_node(drain);
    NodeId gate_id = add_node(gate);
    NodeId source_id = add_node(source);

    DeviceId id = next_device_id_++;
    auto mosfet = std::make_shared<devices::MOSFET_SiC_P>(
        id, name, drain_id, gate_id, source_id,
        kp, w, l, vth,
        theta, rdrift, nfs, vbd,
        cgso, cgdo, cgbo,
        cjo, pb, mj,
        kf, af, ef, gamma,
        kt1, kt2, ute, rdtemp, tnom);

    register_device(name, mosfet);

    // Add edges: D-G and G-S
    auto [edge_dg, success_dg] = boost::add_edge(drain_id, gate_id, graph_);
    if (success_dg) {
        graph_[edge_dg].device_id = id;
    }

    auto [edge_gs, success_gs] = boost::add_edge(gate_id, source_id, graph_);
    if (success_gs) {
        graph_[edge_gs].device_id = id;
    }

    spdlog::debug("Added MOSFET_SiC_P: {} D={} G={} S={} Kp={:.3e}A/V² W={:.3e}m L={:.3e}m "
                  "Vth={:.3f}V β={:.3e}A/V² Rdrift={:.3e}Ω THETA={:.3e}V⁻¹ Vbd={:.1f}V",
                  name, drain, gate, source, kp, w, l, vth, kp * w / l, rdrift, theta, vbd);
}

//==============================================================================
// GaN HEMT
//==============================================================================

void CircuitGraph::add_gan_hemt_n(const std::string& name,
                                   const std::string& drain,
                                   const std::string& gate,
                                   const std::string& source,
                                   Real beta, Real vth, Real lambda,
                                   Real rs, Real rd, Real vbd, Real trap,
                                   Real cgs, Real cgd, Real cds,
                                   Real kf, Real af, Real ef,
                                   Real kt1, Real kt2, Real ute, Real tnom) {
    NodeId drain_id = add_node(drain);
    NodeId gate_id = add_node(gate);
    NodeId source_id = add_node(source);

    DeviceId id = next_device_id_++;
    auto hemt = std::make_shared<devices::GaN_HEMT_N>(
        id, name, drain_id, gate_id, source_id,
        beta, vth, lambda,
        rs, rd, vbd, trap,
        cgs, cgd, cds,
        kf, af, ef,
        kt1, kt2, ute, tnom);

    register_device(name, hemt);

    // Add edges: D-G and G-S
    auto [edge_dg, success_dg] = boost::add_edge(drain_id, gate_id, graph_);
    if (success_dg) {
        graph_[edge_dg].device_id = id;
    }

    auto [edge_gs, success_gs] = boost::add_edge(gate_id, source_id, graph_);
    if (success_gs) {
        graph_[edge_gs].device_id = id;
    }

    spdlog::debug("Added GaN_HEMT_N: {} D={} G={} S={} β={:.3e}A/V² Vth={:.3f}V λ={:.3e}V⁻¹ "
                  "RS={:.3e}Ω RD={:.3e}Ω Vbd={:.1f}V",
                  name, drain, gate, source, beta, vth, lambda, rs, rd, vbd);
}

void CircuitGraph::add_gan_hemt_p(const std::string& name,
                                   const std::string& drain,
                                   const std::string& gate,
                                   const std::string& source,
                                   Real beta, Real vth, Real lambda,
                                   Real rs, Real rd, Real vbd, Real trap,
                                   Real cgs, Real cgd, Real cds,
                                   Real kf, Real af, Real ef,
                                   Real kt1, Real kt2, Real ute, Real tnom) {
    NodeId drain_id = add_node(drain);
    NodeId gate_id = add_node(gate);
    NodeId source_id = add_node(source);

    DeviceId id = next_device_id_++;
    auto hemt = std::make_shared<devices::GaN_HEMT_P>(
        id, name, drain_id, gate_id, source_id,
        beta, vth, lambda,
        rs, rd, vbd, trap,
        cgs, cgd, cds,
        kf, af, ef,
        kt1, kt2, ute, tnom);

    register_device(name, hemt);

    // Add edges: D-G and G-S
    auto [edge_dg, success_dg] = boost::add_edge(drain_id, gate_id, graph_);
    if (success_dg) {
        graph_[edge_dg].device_id = id;
    }

    auto [edge_gs, success_gs] = boost::add_edge(gate_id, source_id, graph_);
    if (success_gs) {
        graph_[edge_gs].device_id = id;
    }

    spdlog::debug("Added GaN_HEMT_P: {} D={} G={} S={} β={:.3e}A/V² Vth={:.3f}V λ={:.3e}V⁻¹ "
                  "RS={:.3e}Ω RD={:.3e}Ω Vbd={:.1f}V",
                  name, drain, gate, source, beta, vth, lambda, rs, rd, vbd);
}

void CircuitGraph::add_finfet_n(const std::string& name,
                                 const std::string& drain,
                                 const std::string& gate,
                                 const std::string& source,
                                 int nfin, Real hfin, Real tfin,
                                 Real vth, Real u0, Real vsat, Real ss, Real dibl, Real tox,
                                 Real cgs, Real cgd,
                                 Real kf, Real af, Real kt1, Real tnom, Real l) {
    NodeId drain_id = add_node(drain);
    NodeId gate_id = add_node(gate);
    NodeId source_id = add_node(source);

    DeviceId id = next_device_id_++;
    auto finfet = std::make_shared<devices::FinFET_N>(
        id, name, drain_id, gate_id, source_id,
        nfin, hfin, tfin, vth, u0, vsat, ss, dibl, tox,
        cgs, cgd, kf, af, kt1, tnom, l);

    register_device(name, finfet);

    // Add edges: D-G and G-S
    auto [edge_dg, success_dg] = boost::add_edge(drain_id, gate_id, graph_);
    if (success_dg) {
        graph_[edge_dg].device_id = id;
    }

    auto [edge_gs, success_gs] = boost::add_edge(gate_id, source_id, graph_);
    if (success_gs) {
        graph_[edge_gs].device_id = id;
    }

    spdlog::debug("Added FinFET_N: {} D={} G={} S={} NFin={} Hfin={:.1f}nm Vth={:.3f}V "
                  "SS={:.1f}mV/dec DIBL={:.3f}V/V",
                  name, drain, gate, source, nfin, hfin * 1e9, vth, ss * 1e3, dibl);
}

void CircuitGraph::add_finfet_p(const std::string& name,
                                 const std::string& drain,
                                 const std::string& gate,
                                 const std::string& source,
                                 int nfin, Real hfin, Real tfin,
                                 Real vth, Real u0, Real vsat, Real ss, Real dibl, Real tox,
                                 Real cgs, Real cgd,
                                 Real kf, Real af, Real kt1, Real tnom, Real l) {
    NodeId drain_id = add_node(drain);
    NodeId gate_id = add_node(gate);
    NodeId source_id = add_node(source);

    DeviceId id = next_device_id_++;
    auto finfet = std::make_shared<devices::FinFET_P>(
        id, name, drain_id, gate_id, source_id,
        nfin, hfin, tfin, vth, u0, vsat, ss, dibl, tox,
        cgs, cgd, kf, af, kt1, tnom, l);

    register_device(name, finfet);

    // Add edges: D-G and G-S
    auto [edge_dg, success_dg] = boost::add_edge(drain_id, gate_id, graph_);
    if (success_dg) {
        graph_[edge_dg].device_id = id;
    }

    auto [edge_gs, success_gs] = boost::add_edge(gate_id, source_id, graph_);
    if (success_gs) {
        graph_[edge_gs].device_id = id;
    }

    spdlog::debug("Added FinFET_P: {} D={} G={} S={} NFin={} Hfin={:.1f}nm Vth={:.3f}V "
                  "SS={:.1f}mV/dec DIBL={:.3f}V/V",
                  name, drain, gate, source, nfin, hfin * 1e9, vth, ss * 1e3, dibl);
}

void CircuitGraph::add_vdmos_n(const std::string& name,
                                const std::string& drain,
                                const std::string& gate,
                                const std::string& source,
                                Real vto, Real kp, Real rds, Real vbd, Real lambda,
                                Real cgs, Real cgdmax, Real cgdmin, Real cds,
                                Real kf, Real af, Real ef, Real gamma,
                                Real kt1, Real kt2, Real ute, Real rtc, Real tnom) {
    NodeId drain_id = add_node(drain);
    NodeId gate_id = add_node(gate);
    NodeId source_id = add_node(source);

    DeviceId id = next_device_id_++;
    auto vdmos = std::make_shared<devices::VDMOS_N>(
        id, name, drain_id, gate_id, source_id,
        vto, kp, rds, vbd, lambda,
        cgs, cgdmax, cgdmin, cds,
        kf, af, ef, gamma,
        kt1, kt2, ute, rtc, tnom);

    register_device(name, vdmos);

    // Add edges: D-G and G-S
    auto [edge_dg, success_dg] = boost::add_edge(drain_id, gate_id, graph_);
    if (success_dg) {
        graph_[edge_dg].device_id = id;
    }

    auto [edge_gs, success_gs] = boost::add_edge(gate_id, source_id, graph_);
    if (success_gs) {
        graph_[edge_gs].device_id = id;
    }

    spdlog::debug("Added VDMOS_N: {} D={} G={} S={} VTO={:.3f}V KP={:.3e}A/V² "
                  "RDS={:.3e}Ω VBD={:.1f}V λ={:.3e}V⁻¹",
                  name, drain, gate, source, vto, kp, rds, vbd, lambda);
}

void CircuitGraph::add_vdmos_p(const std::string& name,
                                const std::string& drain,
                                const std::string& gate,
                                const std::string& source,
                                Real vto, Real kp, Real rds, Real vbd, Real lambda,
                                Real cgs, Real cgdmax, Real cgdmin, Real cds,
                                Real kf, Real af, Real ef, Real gamma,
                                Real kt1, Real kt2, Real ute, Real rtc, Real tnom) {
    NodeId drain_id = add_node(drain);
    NodeId gate_id = add_node(gate);
    NodeId source_id = add_node(source);

    DeviceId id = next_device_id_++;
    auto vdmos = std::make_shared<devices::VDMOS_P>(
        id, name, drain_id, gate_id, source_id,
        vto, kp, rds, vbd, lambda,
        cgs, cgdmax, cgdmin, cds,
        kf, af, ef, gamma,
        kt1, kt2, ute, rtc, tnom);

    register_device(name, vdmos);

    // Add edges: D-G and G-S
    auto [edge_dg, success_dg] = boost::add_edge(drain_id, gate_id, graph_);
    if (success_dg) {
        graph_[edge_dg].device_id = id;
    }

    auto [edge_gs, success_gs] = boost::add_edge(gate_id, source_id, graph_);
    if (success_gs) {
        graph_[edge_gs].device_id = id;
    }

    spdlog::debug("Added VDMOS_P: {} D={} G={} S={} VTO={:.3f}V KP={:.3e}A/V² "
                  "RDS={:.3e}Ω VBD={:.1f}V λ={:.3e}V⁻¹",
                  name, drain, gate, source, vto, kp, rds, vbd, lambda);
}

void CircuitGraph::add_igbt_n(const std::string& name,
                               const std::string& collector,
                               const std::string& gate,
                               const std::string& emitter,
                               Real vge_th, Real kp, Real vce_sat, Real tau, Real area,
                               Real cge, Real cce,
                               Real kf, Real af,
                               Real kt1, Real kt2, Real ute, Real tcv, Real tnom) {
    NodeId collector_id = add_node(collector);
    NodeId gate_id = add_node(gate);
    NodeId emitter_id = add_node(emitter);

    DeviceId id = next_device_id_++;
    auto igbt = std::make_shared<devices::IGBT_N>(
        id, name, collector_id, gate_id, emitter_id,
        vge_th, kp, vce_sat, tau, area,
        cge, cce,
        kf, af,
        kt1, kt2, ute, tcv, tnom);

    register_device(name, igbt);

    // Add edges: C-G and G-E
    auto [edge_cg, success_cg] = boost::add_edge(collector_id, gate_id, graph_);
    if (success_cg) {
        graph_[edge_cg].device_id = id;
    }

    auto [edge_ge, success_ge] = boost::add_edge(gate_id, emitter_id, graph_);
    if (success_ge) {
        graph_[edge_ge].device_id = id;
    }

    spdlog::debug("Added IGBT_N: {} C={} G={} E={} VGE_TH={:.3f}V KP={:.3e}A/V² "
                  "VCE_SAT={:.3f}V TAU={:.3e}s AREA={}",
                  name, collector, gate, emitter, vge_th, kp, vce_sat, tau, area);
}

void CircuitGraph::add_igbt_p(const std::string& name,
                               const std::string& collector,
                               const std::string& gate,
                               const std::string& emitter,
                               Real veg_th, Real kp, Real vce_sat, Real tau, Real area,
                               Real ceg, Real cec,
                               Real kf, Real af,
                               Real kt1, Real kt2, Real ute, Real tcv, Real tnom) {
    NodeId collector_id = add_node(collector);
    NodeId gate_id = add_node(gate);
    NodeId emitter_id = add_node(emitter);

    DeviceId id = next_device_id_++;
    auto igbt = std::make_shared<devices::IGBT_P>(
        id, name, collector_id, gate_id, emitter_id,
        veg_th, kp, vce_sat, tau, area,
        ceg, cec,
        kf, af,
        kt1, kt2, ute, tcv, tnom);

    register_device(name, igbt);

    // Add edges: C-G and G-E
    auto [edge_cg, success_cg] = boost::add_edge(collector_id, gate_id, graph_);
    if (success_cg) {
        graph_[edge_cg].device_id = id;
    }

    auto [edge_ge, success_ge] = boost::add_edge(gate_id, emitter_id, graph_);
    if (success_ge) {
        graph_[edge_ge].device_id = id;
    }

    spdlog::debug("Added IGBT_P: {} C={} G={} E={} VEG_TH={:.3f}V KP={:.3e}A/V² "
                  "VCE_SAT={:.3f}V TAU={:.3e}s AREA={}",
                  name, collector, gate, emitter, veg_th, kp, vce_sat, tau, area);
}

//==============================================================================
// SCR (Silicon Controlled Rectifier / Thyristor)
//==============================================================================

void CircuitGraph::add_scr_n(const std::string& name,
                              const std::string& anode,
                              const std::string& cathode,
                              const std::string& gate,
                              Real vbf, Real igt, Real ih, Real il, Real vgt,
                              Real ron, Real vtm, Real dv_dt, Real tnom) {
    NodeId anode_id = add_node(anode);
    NodeId cathode_id = add_node(cathode);
    NodeId gate_id = add_node(gate);

    DeviceId id = next_device_id_++;
    auto scr = std::make_shared<devices::SCR_N>(
        id, name, anode_id, cathode_id, gate_id,
        vbf, igt, ih, il, vgt, ron, vtm, dv_dt, tnom);

    register_device(name, scr);

    // Add edges: A-K (main power path) and G-K (gate control)
    auto [edge_ak, success_ak] = boost::add_edge(anode_id, cathode_id, graph_);
    if (success_ak) {
        graph_[edge_ak].device_id = id;
    }

    auto [edge_gk, success_gk] = boost::add_edge(gate_id, cathode_id, graph_);
    if (success_gk) {
        graph_[edge_gk].device_id = id;
    }

    spdlog::debug("Added SCR_N: {} A={} K={} G={} VBF={:.1f}V IGT={:.3e}A "
                  "IH={:.3e}A IL={:.3e}A VGT={:.3f}V RON={:.3f}Ω VTM={:.3f}V",
                  name, anode, cathode, gate, vbf, igt, ih, il, vgt, ron, vtm);
}

void CircuitGraph::add_scr_p(const std::string& name,
                              const std::string& cathode,
                              const std::string& anode,
                              const std::string& gate,
                              Real vbf, Real igt, Real ih, Real il, Real vgt,
                              Real ron, Real vtm, Real dv_dt, Real tnom) {
    NodeId cathode_id = add_node(cathode);
    NodeId anode_id = add_node(anode);
    NodeId gate_id = add_node(gate);

    DeviceId id = next_device_id_++;
    auto scr = std::make_shared<devices::SCR_P>(
        id, name, cathode_id, anode_id, gate_id,
        vbf, igt, ih, il, vgt, ron, vtm, dv_dt, tnom);

    register_device(name, scr);

    // Add edges: K-A (main power path, reverse polarity) and G-A (gate control)
    auto [edge_ka, success_ka] = boost::add_edge(cathode_id, anode_id, graph_);
    if (success_ka) {
        graph_[edge_ka].device_id = id;
    }

    auto [edge_ga, success_ga] = boost::add_edge(gate_id, anode_id, graph_);
    if (success_ga) {
        graph_[edge_ga].device_id = id;
    }

    spdlog::debug("Added SCR_P: {} K={} A={} G={} VBF={:.1f}V IGT={:.3e}A "
                  "IH={:.3e}A IL={:.3e}A VGT={:.3f}V RON={:.3f}Ω VTM={:.3f}V",
                  name, cathode, anode, gate, vbf, igt, ih, il, vgt, ron, vtm);
}

//==============================================================================
// TRIAC
//==============================================================================

void CircuitGraph::add_triac(const std::string& name,
                              const std::string& mt2,
                              const std::string& mt1,
                              const std::string& gate,
                              Real vbo, Real igt, Real ih, Real vgt,
                              Real ron, Real vtm, Real dv_dt, Real tnom) {
    NodeId mt2_id = add_node(mt2);
    NodeId mt1_id = add_node(mt1);
    NodeId gate_id = add_node(gate);

    DeviceId id = next_device_id_++;
    auto triac = std::make_shared<devices::TRIAC>(
        id, name, mt2_id, mt1_id, gate_id,
        vbo, igt, ih, vgt, ron, vtm, dv_dt, tnom);

    register_device(name, triac);

    // Add edges: MT2-MT1 (main power path, bidirectional) and G-MT1 (gate control)
    auto [edge_mt, success_mt] = boost::add_edge(mt2_id, mt1_id, graph_);
    if (success_mt) {
        graph_[edge_mt].device_id = id;
    }

    auto [edge_g, success_g] = boost::add_edge(gate_id, mt1_id, graph_);
    if (success_g) {
        graph_[edge_g].device_id = id;
    }

    spdlog::debug("Added TRIAC: {} MT2={} MT1={} G={} VBO={:.1f}V IGT={:.3e}A "
                  "IH={:.3e}A VGT={:.3f}V RON={:.3f}Ω VTM={:.3f}V DV_DT={:.1f}V/μs",
                  name, mt2, mt1, gate, vbo, igt, ih, vgt, ron, vtm, dv_dt);
}

//==============================================================================
// MESFET
//==============================================================================

void CircuitGraph::add_jfet(const std::string& name, const std::string& drain,
                            const std::string& gate, const std::string& source, bool p_channel,
                            Real beta, Real vto, Real lambda, Real is, Real n, Real cgs, Real cgd,
                            Real pb, Real fc, Real tnom, Real eg, Real vto_per_kelvin, Real bex,
                            std::optional<Real> betatce, Real kf, Real af, Real doping_tail) {
    const NodeId drain_id = add_node(drain);
    const NodeId gate_id = add_node(gate);
    const NodeId source_id = add_node(source);
    const DeviceId id = next_device_id_++;
    std::shared_ptr<devices::Device> device;
    auto make = [&](auto jfet) {
        jfet->set_nominal_temperature(tnom);
        jfet->set_energy_gap(eg);
        jfet->set_temperature_coefficients(vto_per_kelvin, bex, betatce);
        jfet->set_temperature(tnom);
        jfet->set_flicker_noise(kf, af);
        device = jfet;
    };
    if (p_channel) {
        make(std::make_shared<devices::JFET_P>(id, name, drain_id, gate_id, source_id, beta, vto, lambda, is,
                                               n, cgs, cgd, pb, fc, doping_tail));
    } else {
        make(std::make_shared<devices::JFET_N>(id, name, drain_id, gate_id, source_id, beta, vto, lambda, is,
                                               n, cgs, cgd, pb, fc, doping_tail));
    }
    register_device(name, device);
    auto [edge_dg, success_dg] = boost::add_edge(drain_id, gate_id, graph_);
    if (success_dg) {
        graph_[edge_dg].device_id = id;
    }
    auto [edge_gs, success_gs] = boost::add_edge(gate_id, source_id, graph_);
    if (success_gs) {
        graph_[edge_gs].device_id = id;
    }
    spdlog::debug("Added {}: {} D={} G={} S={} BETA={:.3e} VTO={:.3f} LAMBDA={:.3f}",
                  p_channel ? "JFET_P" : "JFET_N", name, drain, gate, source, beta, vto, lambda);
}

void CircuitGraph::add_jfet_level2(const std::string& name, const std::string& drain, const std::string& gate,
                                   const std::string& source, bool p_channel, const devices::JfetLevel2Card& card,
                                   Real size) {
    const NodeId drain_id = add_node(drain), gate_id = add_node(gate), source_id = add_node(source);
    devices::JfetLevel2::SlowNodes slow;
    if (card.has_slow_voltages()) {
        const NodeId gate_source = add_node(name + "#vgs");
        slow.voltages = {gate_source, add_node(name + "#vgd")};
    }
    if (card.has_slow_power()) slow.power = add_node(name + "#power");
    const DeviceId id = next_device_id_++;
    const auto device = std::make_shared<devices::JfetLevel2>(id, name, p_channel, drain_id, gate_id, source_id, slow,
                                                              card, size);
    register_device(name, device);
    const auto connect = [&](NodeId a, NodeId b) {
        if (auto [edge, success] = boost::add_edge(a, b, graph_); success) graph_[edge].device_id = id;
    };
    connect(drain_id, gate_id);
    connect(gate_id, source_id);
    for (std::size_t k = 3; k < device->nodes().size(); ++k) connect(device->nodes()[k], NODE_GND);
}

void CircuitGraph::add_mesfet_n(const std::string& name,
                                 const std::string& drain,
                                 const std::string& gate,
                                 const std::string& source,
                                 int model,
                                 Real beta, Real vto, Real lambda, Real alpha, Real b, Real vp,
                                 Real cgs, Real cgd, Real cds,
                                 Real kf, Real af, Real ef, Real tnom) {
    // Convert node names to IDs
    NodeId drain_id = add_node(drain);
    NodeId gate_id = add_node(gate);
    NodeId source_id = add_node(source);

    // Generate device ID
    DeviceId id = next_device_id_++;

    // Create MESFET_N device with appropriate model
    devices::MESFETModel mesfet_model = (model == 1) ?
        devices::MESFETModel::CURTICE : devices::MESFETModel::STATZ;

    auto mesfet = std::make_shared<devices::MESFET_N>(
        id, name, drain_id, gate_id, source_id,
        mesfet_model, beta, vto, lambda, alpha, b, vp,
        cgs, cgd, cds, kf, af, ef, tnom);

    // Add to devices list
    register_device(name, mesfet);

    // Add graph edges: D-G and G-S
    auto [edge_dg, success_dg] = boost::add_edge(drain_id, gate_id, graph_);
    if (success_dg) {
        graph_[edge_dg].device_id = id;
    }

    auto [edge_gs, success_gs] = boost::add_edge(gate_id, source_id, graph_);
    if (success_gs) {
        graph_[edge_gs].device_id = id;
    }

    // Log debug message
    std::string model_str = (model == 1) ? "Curtice" : "Statz";
    spdlog::debug("Added MESFET_N: {} D={} G={} S={} model={} BETA={:.3e}A/V² "
                  "VTO={:.3f}V LAMBDA={:.3f}/V CGS={:.3e}F CGD={:.3e}F",
                  name, drain, gate, source, model_str, beta, vto, lambda, cgs, cgd);
}

void CircuitGraph::add_mesfet_p(const std::string& name,
                                 const std::string& drain,
                                 const std::string& gate,
                                 const std::string& source,
                                 int model,
                                 Real beta, Real vto, Real lambda, Real alpha, Real b, Real vp,
                                 Real cgs, Real cgd, Real cds,
                                 Real kf, Real af, Real ef, Real tnom) {
    // Convert node names to IDs
    NodeId drain_id = add_node(drain);
    NodeId gate_id = add_node(gate);
    NodeId source_id = add_node(source);

    // Generate device ID
    DeviceId id = next_device_id_++;

    // Create MESFET_P device with appropriate model
    devices::MESFETModel mesfet_model = (model == 1) ?
        devices::MESFETModel::CURTICE : devices::MESFETModel::STATZ;

    auto mesfet = std::make_shared<devices::MESFET_P>(
        id, name, drain_id, gate_id, source_id,
        mesfet_model, beta, vto, lambda, alpha, b, vp,
        cgs, cgd, cds, kf, af, ef, tnom);

    // Add to devices list
    register_device(name, mesfet);

    // Add graph edges: D-G and G-S
    auto [edge_dg, success_dg] = boost::add_edge(drain_id, gate_id, graph_);
    if (success_dg) {
        graph_[edge_dg].device_id = id;
    }

    auto [edge_gs, success_gs] = boost::add_edge(gate_id, source_id, graph_);
    if (success_gs) {
        graph_[edge_gs].device_id = id;
    }

    // Log debug message
    std::string model_str = (model == 1) ? "Curtice" : "Statz";
    spdlog::debug("Added MESFET_P: {} D={} G={} S={} model={} BETA={:.3e}A/V² "
                  "VTO={:.3f}V LAMBDA={:.3f}/V CGS={:.3e}F CGD={:.3e}F",
                  name, drain, gate, source, model_str, beta, vto, lambda, cgs, cgd);
}

} // namespace kirimaspice::circuit
