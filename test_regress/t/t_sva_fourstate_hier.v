// DESCRIPTION: Verilator: Four-state values across hierarchical Verilation blocks
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module fourstate_hier_child (
    input  bit         clk,
    input  bit         phase,
    input  logic [4:0] in_value,
    output logic [4:0] out_value,
    output int         passes,
    output int         failures
);  /*verilator hier_block*/

  initial begin
    passes = 0;
    failures = 0;
  end

  always_comb out_value = in_value;

  a_value: assert property (
      @(posedge clk) phase ? in_value === 5'bz01x1 : in_value === 5'b10x1z
  )
    passes++;
  else failures++;

  a_unknown: assert property (@(posedge clk) $isunknown(in_value))
    passes++;
  else failures++;

endmodule

module t;
  bit clk = 0;
  bit phase = 0;
  logic [4:0] drive_value;
  logic [4:0] observed_value;
  logic [4:0] observed_pos_value;
  int child_passes;
  int child_failures;
  int child_pos_passes;
  int child_pos_failures;
  int top_passes = 0;
  int top_failures = 0;
  int top_pos_passes = 0;
  int top_pos_failures = 0;

  fourstate_hier_child u_child (
      .clk(clk),
      .phase(phase),
      .in_value(drive_value),
      .out_value(observed_value),
      .passes(child_passes),
      .failures(child_failures)
  );

  fourstate_hier_child u_child_pos (
      clk, phase, drive_value, observed_pos_value, child_pos_passes, child_pos_failures
  );

  a_value: assert property (
      @(negedge clk) phase ? observed_value === 5'bz01x1 : observed_value === 5'b10x1z
  )
    top_passes++;
  else top_failures++;

  a_pos_value: assert property (
      @(negedge clk) phase ? observed_pos_value === 5'bz01x1 : observed_pos_value === 5'b10x1z
  )
    top_pos_passes++;
  else top_pos_failures++;

  a_pos_unknown: assert property (@(negedge clk) $isunknown(observed_pos_value))
    top_pos_passes++;
  else top_pos_failures++;

  a_unknown: assert property (@(negedge clk) $isunknown(observed_value))
    top_passes++;
  else top_failures++;

  initial begin
    drive_value = 5'b10x1z;
    #1 clk = 1;
    #1 clk = 0;
    phase = 1;
    drive_value = 5'bz01x1;
    #1 clk = 1;
    #1 clk = 0;
    #1;
    if (child_passes != 4 || child_failures != 0 || child_pos_passes != 4
        || child_pos_failures != 0 || top_passes != 4 || top_failures != 0
        || top_pos_passes != 4 || top_pos_failures != 0) begin
      $error("hierarchical four-state counts named=%0d/%0d positional=%0d/%0d top_named=%0d/%0d top_positional=%0d/%0d",
             child_passes, child_failures, child_pos_passes, child_pos_failures,
             top_passes, top_failures, top_pos_passes, top_pos_failures);
    end
    $write("*-* All Finished *-*\n");
    $finish;
  end

endmodule
