// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d: got=%0d exp=%0d\n", `__FILE__, `__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

module t (
  input clk
);
  localparam int CLOCKS = 65;
  localparam int ITERATIONS = 5;
  logic [CLOCKS-1:0] clocks = '0;
  int cycle = 0;

  always @(posedge clk) begin
    if (~|clocks) clocks[0] = 1'b1;
    else clocks = {clocks[CLOCKS-2:0], clocks[CLOCKS-1]};
    cycle <= cycle + 1;
    if (cycle == CLOCKS * ITERATIONS - 1) begin
      // Let the last clock edge and its NBA updates complete before final checks.
      #1;
      $write("*-* All Finished *-*\n");
      $finish;
    end
  end

  for (genvar n = 0; n < CLOCKS; n++) begin : gen
    process owner;
    string before_state;
    string after_state;
    int token;
    int count = 0;

    always @(posedge clocks[n]) begin
      owner = process::self();
      before_state = owner.get_randstate();
      token = $urandom;
      after_state = owner.get_randstate();
      `checkd(before_state != after_state, 1'b1);
      count <= count + 1;
    end

    final begin
      `checkd(count, ITERATIONS);
      `checkd(owner != null, 1'b1);
      // Keep the draw observable independently of the process-state assertions.
      $display("CHECK process=%0d bits=%08h", n, token);
    end
  end
endmodule
