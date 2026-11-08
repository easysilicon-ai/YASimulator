// DESCRIPTION: Verilator: Preserve real NaN payloads in emitted constants.
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkh(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d: got=%h exp=%h\n", `__FILE__, `__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

module t (
    input clk
);
  localparam real NORMAL /* verilator public */ = 3.25;
  localparam real QUIET_POS /* verilator public */ = $bitstoreal(64'h7ff8000000000123);
  localparam real QUIET_NEG /* verilator public */ = $bitstoreal(64'hfff8000000000456);
  localparam real SIGNAL_POS /* verilator public */ = $bitstoreal(64'h7ff0000000000001);
  localparam real SIGNAL_NEG /* verilator public */ = $bitstoreal(64'hfff0000000000321);
  localparam real NAN_ARRAY [0:3] /* verilator public */ = '{
    $bitstoreal(64'h7ff8000000000123), $bitstoreal(64'hfff8000000000456),
    $bitstoreal(64'h7ff0000000000001), $bitstoreal(64'hfff0000000000321)
  };
  localparam real FINITE_ARRAY [0:1] /* verilator public */ = '{3.25, -2.5};
  real value /* verilator public_flat_rw */;
  int cycle = 0;

  // Keep the emitted real value observable instead of folding a bitcast roundtrip.
  function automatic bit [63:0] observe(input real item);
    return $realtobits(item);
  endfunction

  function automatic bit [63:0] expected(input int step);
    case (step)
      1: return 64'h7ff8000000000123;
      2: return 64'hfff8000000000456;
      3: return 64'h7ff0000000000001;
      4: return 64'hfff0000000000321;
      5: return 64'h7fffffffffffffff;
      6: return 64'hffffffffffffffff;
      7: return 64'h0000000000000000;
      8: return 64'h8000000000000000;
      9: return 64'h7ff0000000000000;
      10: return 64'hfff0000000000000;
      11: return 64'h0000000000000001;
      default: return 64'h400a000000000000;
    endcase
  endfunction

  always @(posedge clk) begin
    ++cycle;
    `checkh(0.0 == -0.0, 1'b1);
    `checkh(0.0 === -0.0, 1'b1);
    case (cycle)
      1: value = QUIET_POS;
      2: value = QUIET_NEG;
      3: value = SIGNAL_POS;
      4: value = SIGNAL_NEG;
      5: value = $bitstoreal(64'h7fffffffffffffff);
      6: value = $bitstoreal(64'hffffffffffffffff);
      7: value = $bitstoreal(64'h0000000000000000);
      8: value = $bitstoreal(64'h8000000000000000);
      9: value = $bitstoreal(64'h7ff0000000000000);
      10: value = $bitstoreal(64'hfff0000000000000);
      11: value = $bitstoreal(64'h0000000000000001);
      default: value = NORMAL;
    endcase
    `checkh(observe(value), expected(cycle));
    `checkh(observe(NAN_ARRAY[(cycle - 1) % 4]), expected(((cycle - 1) % 4) + 1));
    `checkh(observe(FINITE_ARRAY[cycle % 2]), (cycle % 2) != 0 ? 64'hc004000000000000 : 64'h400a000000000000);
    $display("CHECK real step=%0d bits=%h", cycle, observe(value));
    if (cycle == 12) begin
      $display("*-* All Finished *-*");
      $finish;
    end
  end
endmodule
