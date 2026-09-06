// DESCRIPTION: Verilator: Explicit clocks on sampled value-change functions
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv, expv) do if ((gotv) !== (expv)) begin \
  $write("%%Error: %s:%0d: got=%0d exp=%0d\n", \
         `__FILE__, `__LINE__, (gotv), (expv)); \
  `stop; \
end while (0)
// verilog_format: on

module t;
  timeunit 1ns;
  timeprecision 1ps;

  bit property_clk = 0;
  bit source_clk = 0;
  bit history_clk = 0;
  bit history_enable = 0;
  bit data = 0;
  bit active = 0;
  bit start = 0;
  int rose_hits = 0;
  int fell_hits = 0;
  int stable_hits = 0;
  int changed_hits = 0;
  int inferred_rose_hits = 0;
  int inferred_fell_hits = 0;
  int inferred_stable_hits = 0;
  int inferred_changed_hits = 0;
  int procedural_rose_hits = 0;
  int procedural_fell_hits = 0;
  int procedural_stable_hits = 0;
  int procedural_changed_hits = 0;
  int named_clock_hits = 0;
  int gated_stable_hits = 0;
  int gated_changed_hits = 0;
  int dynamic_hits = 0;
  int disable_hits = 0;

  clocking history_cb @(posedge history_clk);
  endclocking

  // IEEE 1800-2023 16.9.3: The explicit clock selects the strictly prior sample. The
  // current sample still belongs to the time slot in which the function is evaluated.
  c_rose: cover property (@(posedge property_clk)
                          active && $rose(data, @(posedge history_clk)))
    rose_hits++;
  c_fell: cover property (@(posedge property_clk)
                          active && $fell(data, @(posedge history_clk)))
    fell_hits++;
  c_stable: cover property (@(posedge property_clk)
                            active && $stable(data, @(posedge history_clk)))
    stable_hits++;
  c_changed: cover property (@(posedge property_clk)
                             active && $changed(data, @(posedge history_clk)))
    changed_hits++;
  c_named_clock: cover property (@(posedge property_clk) active && $rose(data, @history_cb))
    named_clock_hits++;
  c_gated_stable: cover property (
      @(posedge property_clk) active && $stable(data, @(posedge history_clk iff history_enable)))
    gated_stable_hits++;
  c_gated_changed: cover property (
      @(posedge property_clk) active && $changed(data, @(posedge history_clk iff history_enable)))
    gated_changed_hits++;

  // Three independent domains meet here: the attempt starts on source_clk, hands off to the
  // property_clk endpoint, and obtains its strictly prior data sample from history_clk.
  c_dynamic: cover property (@(posedge source_clk)
                             start |=> @(posedge property_clk)
                                         $rose(data, @(posedge history_clk)))
    dynamic_hits++;

  // Value-change functions in an asynchronous disable condition require an explicit clock.
  // The three rising cases cancel, while the falling and stable cases remain enabled.
  c_disable: cover property (@(posedge property_clk)
                            disable iff ($rose(data, @(posedge history_clk))) active)
    disable_hits++;

  // A present but empty optional clock argument is equivalent to omitting the argument, so
  // these calls use the containing property's clock.
  c_inferred_rose: cover property (@(posedge property_clk) active && $rose(data,))
    inferred_rose_hits++;
  c_inferred_fell: cover property (@(posedge property_clk) active && $fell(data,))
    inferred_fell_hits++;
  c_inferred_stable: cover property (@(posedge property_clk) active && $stable(data,))
    inferred_stable_hits++;
  c_inferred_changed: cover property (@(posedge property_clk) active && $changed(data,))
    inferred_changed_hits++;

  // Sampled value functions are also legal in procedural expressions. Their explicit clock has
  // the same strictly-prior meaning as it has in a concurrent assertion.
  always @(posedge property_clk) begin
    if (active && $rose(data, @(posedge history_clk))) procedural_rose_hits++;
    if (active && $fell(data, @(posedge history_clk))) procedural_fell_hits++;
    if (active && $stable(data, @(posedge history_clk))) procedural_stable_hits++;
    if (active && $changed(data, @(posedge history_clk))) procedural_changed_hits++;
  end

  initial begin
    // Before the first history-clock or property-clock event, compare against the default
    // sampled value of zero.
    data = 1;
    active = 1;
    #1 property_clk = 1;
    #1 property_clk = 0;
    active = 0;
    data = 0;

    // Establish a strictly prior history-clock sample of zero.
    history_enable = 1;
    #1 history_clk = 1;
    #1 history_clk = 0;

    start = 1;
    #1 source_clk = 1;
    #1 source_clk = 0;
    start = 0;

    // Current property sample is one; prior history-clock sample is zero.
    #1 data = 1;
    active = 1;
    #1 property_clk = 1;
    #1 property_clk = 0;
    active = 0;

    // This one-valued sample is excluded from the gated history.
    history_enable = 0;
    #1 history_clk = 1;
    #1 history_clk = 0;

    start = 1;
    #1 source_clk = 1;
    #1 source_clk = 0;
    start = 0;

    // Current property sample is zero; prior history-clock sample is one.
    #1 data = 0;
    active = 1;
    #1 property_clk = 1;
    #1 property_clk = 0;
    active = 0;

    // Establish a strictly prior history-clock sample of zero, then keep data stable.
    history_enable = 1;
    #1 history_clk = 1;
    #1 history_clk = 0;
    active = 1;
    #1 property_clk = 1;
    #1 property_clk = 0;
    active = 0;

    // A simultaneous history/property edge is not its own strictly prior history sample.
    // Therefore the earlier zero history sample still makes this a rising change.
    #1 data = 1;
    active = 1;
    #1 begin
      history_clk = 1;
      property_clk = 1;
    end
    #1 begin
      history_clk = 0;
      property_clk = 0;
    end
    active = 0;

    #1;
    `checkd(rose_hits, 3);
    `checkd(fell_hits, 1);
    `checkd(stable_hits, 1);
    `checkd(changed_hits, 4);
    `checkd(inferred_rose_hits, 2);
    `checkd(inferred_fell_hits, 1);
    `checkd(inferred_stable_hits, 2);
    `checkd(inferred_changed_hits, 3);
    `checkd(procedural_rose_hits, 3);
    `checkd(procedural_fell_hits, 1);
    `checkd(procedural_stable_hits, 1);
    `checkd(procedural_changed_hits, 4);
    `checkd(named_clock_hits, 3);
    `checkd(gated_stable_hits, 2);
    `checkd(gated_changed_hits, 3);
    `checkd(dynamic_hits, 1);
    `checkd(disable_hits, 2);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
