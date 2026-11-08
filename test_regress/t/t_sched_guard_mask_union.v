// DESCRIPTION: Verilator: Merge sensitivity masks across trigger words and batches.
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkh(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d: got=%0x exp=%0x\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

module t (
  input clk
);
  localparam int ITERATIONS = 5;
  localparam int N = 227;

  logic [N-1:0] gclk = '0;
  int cyc = 0;
  bit par = 0;

  // Keep the externally writable clock vector and its extra internal trigger.
  export "DPI-C" function toggle;
  function void toggle();
    gclk = ~gclk;
  endfunction

  always @(posedge clk) begin
    if (~|gclk) gclk[0] = 1'b1;
    else gclk = {gclk[N-2:0], gclk[N-1]};

    // The nonblocking assignment requires a pre trigger.
    par <= ^gclk;
    cyc <= cyc + 1;
    if (cyc == ITERATIONS * N - 1) begin
      $display("final cycle: %0d, par: %0d", cyc, par);
      $write("*-* All Finished *-*\n");
      $finish;
    end
  end

  for (genvar n = 0; n < N; ++n) begin : gen
    int cnt = 0;
    always @(posedge gclk[n] or posedge gclk[(n + 1) % N]) cnt <= cnt + 1;

    int cnt_plus_one;
    always_comb cnt_plus_one = cnt + 1;

    final begin
      `checkh(cnt_plus_one, 2 * ITERATIONS + 1);
    end
  end
endmodule
