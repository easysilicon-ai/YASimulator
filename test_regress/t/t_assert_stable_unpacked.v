// DESCRIPTION: Verilator: Test $stable on multidimensional unpacked arrays
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
// verilog_format: on

module t;
  logic clk = 0;
  logic check_en = 0;
  logic expect_stable = 1;
  logic scalar_valid = 0;
  logic scalar_ready = 0;
  logic [31:0] scalar_data = 0;
  logic output_phase = 0;
  logic done_pulse = 0;
  logic done_reg = 0;
  logic [6:0] array [3:1][0:1];
  int aggregate_stable_hits = 0;
  int aggregate_changed_hits = 0;
  int aggregate_fails = 0;
  int scalar_stable_hits = 0;
  int scalar_changed_hits = 0;
  int scalar_fails = 0;
  int done_latch_hits = 0;
  int valid_drop_hits = 0;

  always #1 clk = !clk;

  assert property (@(posedge clk) disable iff (!check_en)
                   $stable(array) == expect_stable)
    else `stop;

  cover property (@(posedge clk) disable iff (!check_en) $stable(array))
    aggregate_stable_hits++;
  cover property (@(posedge clk) disable iff (!check_en) !$stable(array))
    aggregate_changed_hits++;

  // Representatives of AXI Matrix compute_wrapper's backpressure and aggregate
  // stability assertions.  Both success and failure paths are counted exactly.
  assert property (@(posedge clk) disable iff (!check_en)
                   $past(scalar_valid) && scalar_valid && !scalar_ready
                       |-> $stable(scalar_data))
    else scalar_fails++;
  cover property (@(posedge clk) disable iff (!check_en)
                  $past(scalar_valid) && scalar_valid && !scalar_ready
                      && $stable(scalar_data))
    scalar_stable_hits++;
  cover property (@(posedge clk) disable iff (!check_en)
                  $past(scalar_valid) && scalar_valid && !scalar_ready
                      && !$stable(scalar_data))
    scalar_changed_hits++;

  assert property (@(posedge clk) disable iff (!check_en)
                   output_phase |=> $stable(array))
    else aggregate_fails++;
  cover property (@(posedge clk) disable iff (!check_en)
                  output_phase |=> $stable(array))
    aggregate_stable_hits++;
  cover property (@(posedge clk) disable iff (!check_en)
                  output_phase |=> !$stable(array))
    aggregate_changed_hits++;

  cover property (@(posedge clk) disable iff (!check_en)
                  $rose(done_pulse) |=> done_reg)
    done_latch_hits++;
  cover property (@(posedge clk) disable iff (!check_en)
                  $fell(scalar_valid) && $past(scalar_ready))
    valid_drop_hits++;

  initial begin
    array = '{default: '0};

    @(negedge clk);
    check_en = 1;
    expect_stable = 1;
    scalar_valid = 1;
    scalar_data = 32'h1111_1111;
    output_phase = 1;
    done_pulse = 1;

    @(negedge clk);
    array[2][1] = 7'h35;
    expect_stable = 0;
    output_phase = 0;
    done_pulse = 0;
    done_reg = 1;

    @(negedge clk);
    expect_stable = 1;
    scalar_data = 32'h2222_2222;

    @(negedge clk);
    array[3][0] = 7'h62;
    expect_stable = 0;
    scalar_ready = 1;
    output_phase = 1;

    @(negedge clk);
    expect_stable = 1;
    scalar_valid = 0;
    output_phase = 0;

    @(negedge clk);
    if (aggregate_stable_hits != 4) `stop;
    if (aggregate_changed_hits != 3) `stop;
    if (aggregate_fails != 1) `stop;
    if (scalar_stable_hits != 1) `stop;
    if (scalar_changed_hits != 1) `stop;
    if (scalar_fails != 1) `stop;
    if (done_latch_hits != 1) `stop;
    if (valid_drop_hits != 1) `stop;
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
