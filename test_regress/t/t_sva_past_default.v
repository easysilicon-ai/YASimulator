// DESCRIPTION: Verilator: IEEE default sampled value for insufficient $past history
//
// This file ONLY is placed under the Creative Commons Public Domain.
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
  // SVA-072: Insufficient $past history uses the IEEE default sampled value.
  bit clk = 0;
  logic data;
  logic initialized_data = 1'b1;
  logic initializer_source = 1'b1;
  logic initialized_expression = initializer_source;
  bit two_state_data;
  wire driven_net;
  bit gate = 1;
  int cycle = 0;
  int plain_unknown = 0;
  int plain_known = 0;
  int gated_unknown = 0;
  int gated_known = 0;
  int initialized_known = 0;
  int initialized_expression_known = 0;
  int two_state_known = 0;
  int net_unknown = 0;
  int net_known = 0;

  always #1 clk = ~clk;
  assign driven_net = 1'b1;

  initial begin
    // A time-zero procedural write changes the current value, but not the declaration/type
    // default sampled value used when $past asks for a time before sufficient history exists.
    data = 1'b1;
    two_state_data = 1'b1;
  end

  always @(negedge clk) begin
    gate = cycle != 1;
  end

  always @(posedge clk) begin
    if (cycle < 2) begin
      `checkd($isunknown($past(data, 2)), 1);
      plain_unknown++;
    end else begin
      `checkd($isunknown($past(data, 2)), 0);
      plain_known++;
    end

    // The false gate on the second clock does not advance either the value or validity history.
    if (cycle < 3) begin
      `checkd($isunknown($past(data, 2, gate)), 1);
      gated_unknown++;
    end else begin
      `checkd($isunknown($past(data, 2, gate)), 0);
      gated_known++;
    end

    // A declaration initializer and a two-state type have known default sampled values.
    `checkd($isunknown($past(initialized_data, 2)), 0);
    initialized_known++;
    `checkd($isunknown($past(initialized_expression, 2)), 0);
    initialized_expression_known++;
    `checkd($isunknown($past(two_state_data, 2)), 0);
    two_state_known++;

    // A net has the type-default sampled value Z even though its continuous driver is known
    // when the simulation starts.
    if (cycle < 2) begin
      `checkd($isunknown($past(driven_net, 2)), 1);
      net_unknown++;
    end else begin
      `checkd($isunknown($past(driven_net, 2)), 0);
      net_known++;
    end

    if (cycle == 3) begin
      `checkd(plain_unknown, 2);
      `checkd(plain_known, 2);
      `checkd(gated_unknown, 3);
      `checkd(gated_known, 1);
      `checkd(initialized_known, 4);
      `checkd(initialized_expression_known, 4);
      `checkd(two_state_known, 4);
      `checkd(net_unknown, 2);
      `checkd(net_known, 2);
      $write("*-* All Finished *-*\n");
      $finish;
    end
    cycle++;
  end
endmodule
