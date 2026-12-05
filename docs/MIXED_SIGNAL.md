# Digital and analog mixed-signal simulation

[日本語](MIXED_SIGNAL.ja.md) · [Documentation guide](README.md) · [Original development plan](notes/mixed-signal-cosim-plan.md)

When a GPIO releases a pin, the digital driver goes to high impedance (Z) at that instant. The pin voltage takes time to rise through a pull-up resistor. To find when a receiver will read 1, a mixed-signal simulation puts logic events and circuit voltages on the same time axis.

kirimasim advances the SystemVerilog event queue and kirimaspice solves the voltages and currents in a SPICE netlist. Synchronizing the two simulators is called **co-simulation**. This guide describes the M1–M5 implementation verified on 2026-12-03 and reviewed against kirimaspice `60c52d5` on 2026-12-06.

## Choose a signal connection

![SystemVerilog is on the left and kirimaspice on the right. Logic and real drives travel to SPICE. Logic decisions and committed node voltages travel back to HDL.](figures/mixed-signal-bridge.svg)

The HDL host loads a Verilog Procedural Interface (VPI) plugin. The plugin is not in this repository, and where it is published is not confirmed (decision D1 of the [plan](notes/mixed-signal-cosim-plan.md#decisions-for-a-person)); the plusargs below are those of the plugin used for the runs recorded here. The plugin calls the C API, backed by a fixed-step C++ transient session. The digital host writes the FST waveform file. The FST examples below use kirimasim.

| Signal path | Connection | What the receiver sees |
| --- | --- | --- |
| Logic output → analog pin | `dac_bridge` | 0, 1 and X map to voltages. Z connects the output to ground through a high resistance, allowing the external circuit to set the voltage |
| Analog pin → logic input | `adc_bridge` | With thresholds in the usual order the region between them gives X. Reversing them selects hysteresis and holds the last value between thresholds |
| HDL `real` → voltage source | `+ams_drive=Vbias:stimulus` | Independent DC source `Vbias` takes the value of `stimulus` in volts and holds it until the next change |
| Node voltage → HDL `real` | `+ams_probe=vin:vin` | The HDL variable receives the committed node voltage. With `+ams_delta`, a subsequent update requires a change **greater than** that voltage since the last published value |

`+ams_scope` selects the HDL module instance. Digital pin names on an `A` element match signals directly inside that scope, ignoring case. An initial real-valued drive also applies to the DC operating point. [Boundary-element syntax and defaults](spec/NETLIST_CONVENTIONS.md#6-mixed-signal-boundary-elements)

## Observe a sine crossing

Save these two files in the same directory. A 1 MHz sine wave with amplitude 1 V drives a comparator. Setting both thresholds to 0.25 V and both propagation delays to zero lets us compare the transitions on `q` directly with the analytic crossing times.

**comparator.cir**

```spice
Sine comparator
Vsig vin 0 SIN(0 1 1Meg)
Aread [vin] [q] cmp
.model cmp adc_bridge(in_low=.25 in_high=.25 rise_delay=0 fall_delay=0 cross_tol=.1p)
.tran 4n 2u
.end
```

**comparator.sv**

```systemverilog
`timescale 1ps/1ps
module top;
  reg q;
  real vin;
  always @(q) $display("%0d ps  q=%b", $time, q);
  final $display("Final probe voltage: %g V", vin);
endmodule
```

With kirimasim and a built VPI bridge available, set `VPI_PLUGIN` to the path of the plugin and run this command from the directory containing the two files. The dynamic loader must be able to find the kirimaspice shared library and SuiteSparse.

```sh
kirimasim --top=top --vpi="$VPI_PLUGIN" --wave=comparator.fst comparator.sv \
  +ams_scope=top +ams_netlist=comparator.cir +ams_probe=vin:vin
```

The first rising crossing is at `asin(0.25)/(2πf)` ≈ 40,215.31 ps and the falling crossing is at 459,784.69 ps. Both kirimasim and Icarus Verilog 13.0 reported **40,216 ps** and **459,785 ps**. Open `surfer comparator.fst` and select `top.vin` and `top.q` to see the logic switch as the voltage crosses the threshold.

To exercise the kirimaspice side alone, run the following in a configured build. The `MixedSignal` tests check the RC response, threshold times and delays. The `transient_c_api` test drives and reads the same interface from C. A netlist containing these `A` elements needs a host connected to the session. [C API embedding instructions](USER_MANUAL.md#embed-a-transient-session)

```sh
cmake --build build --target test_transient_session test_transient_c
ctest --test-dir build -R '^(MixedSignal[.]|transient_c_api$)' --output-on-failure --no-tests=error
```

## When an input changes during an analog step

![HDL time moves forward from T₀. When an input changes at Tₓ before a tentative analog endpoint T₁, SPICE replays T₀ to Tₓ with the old input and uses the new input from Tₓ onward.](figures/mixed-signal-replay.svg)

1. **At T₀** both sides agree. The analog session tries its next point T₁. The bridge schedules a callback on the HDL host for T₁. If the host reaches it without an earlier input change, the bridge commits the trial.
2. **An input changes at Tₓ, where T₀ < Tₓ < T₁.** The bridge cancels the callback. The analog session rolls device history back to T₀, solves up to Tₓ with the **old input**, and commits. Replay runs in a writable HDL phase so a newly discovered A/D event can be delivered in that slot.
3. **At the end of the Tₓ slot** the bridge reads the settled logic and real inputs. The next analog interval uses those values. A/D events are published after commit, with the crossing time plus transport delay rounded up to a digital tick.

At time zero, an A/D result from the initial operating point can cause HDL to change a drive in the same slot. The bridge repeats the operating-point solve until the drives settle and reports an error if they still change after 64 solves.

## Drive and release a bidirectional GPIO

![Output enable selects pad or Z for the D/A. A series resistor connects the D/A to the pulled-up bus. The A/D senses the bus and returns its value weakly to the HDL pad.](figures/mixed-signal-gpio-circuit.svg)

A 1 kΩ resistor pulls the bus up to 1 V. A 1 nF capacitor connects the bus to ground. The digital output drives low through a second 1 kΩ resistor. Releasing the output enable sends Z to the D/A and the bus charges. The A/D monitors the bus continuously and drives its value back onto the HDL pad with weak strength. On a shared bus, assert the output enable whenever any digital driver is active.

![GPIO time relative to release. The upper trace is the analytic bus voltage and the lower trace is the observed sense bit. The voltage falls through 0.65 V while driven low, then rises through 0.75 V about 0.675 µs after release.](figures/mixed-signal-gpio.svg)

| Interval | Analog bus | HDL observation |
| --- | --- | --- |
| Drive low | The two 1 kΩ resistors form a divider. The bus approaches 0.5 V with a 0.5 µs time constant | `pad` goes low immediately at 12,345 ps. `sense` goes low at 614,334 ps when the voltage reaches 0.65 V |
| Release at 2,012,345 ps | From about 0.509 V the bus charges mainly through the pull-up toward 1 V with a time constant of about 1 µs | When the bus reaches 0.75 V both `sense` and `pad` go high. Measured **2,687,008 ps**, analytic **2,687,006.74 ps** |

The reversed settings `in_low=.75 in_high=.65` give different rising and falling thresholds. The plot uses time relative to release. The table gives absolute simulation times.

## Verification results

| Milestone | What was checked |
| --- | --- |
| M1–M2 — session and boundary elements | Compared whole, split and replayed waveforms. Checked D/A ramps and A/D thresholds against analytic results and ngspice-47 reference circuits |
| M3 — host synchronization | kirimasim and Icarus Verilog 13.0 agreed on sine comparator and RC oscillator edge times and all eight three-bit SAR ADC codes |
| M4 — waveform recording | Compared FST voltages with the C API at all eleven committed RC times. Exercised the voltage-filter boundary and early HDL finish |
| M5 — real drives and bidirectional pins | One real source gave 322 observations with maximum RC error 3.51 µV. For two simultaneously changing sources all 300 observations matched. The GPIO release is shown above |

The macOS arm64 and Ubuntu aarch64 runs used kirimaspice `9b1e259`, kirimasim `e8812898f6c5` and Icarus Verilog 13.0. Both hosts agreed on digital events and real voltages. The seven FST files written by kirimasim on each OS yielded the same times and values. At kirimaspice `60c52d5` on macOS arm64 (2026-12-06), the `MixedSignal` and `transient_c_api` tests passed, and the comparator netlist above, run through the C API, crossed 0.25 V at 40,215.33 ps and 459,784.73 ps; the runs with the hosts were not repeated. [Boundary-element tests](../tests/unit/test_mixed_signal.cpp) · [C caller example](../tests/unit/test_transient_c.c)
