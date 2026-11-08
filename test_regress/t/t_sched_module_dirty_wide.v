// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkh(gotv, expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d: got=%p exp=%p\n", `__FILE__, `__LINE__, (gotv), (expv)); `stop; end while (0)
// verilog_format: on

module t;
  timeunit 1ns;
  timeprecision 1ps;
  typedef logic [30:0] value31_t;
  typedef logic [0:64] value65_t;
  typedef logic [98:4] value95_t;
  typedef logic [0:126] value127_t;
  value31_t value0;
  value65_t value1;
  value95_t value2;
  value127_t value3;
  value31_t value4;
  value65_t value5;
  value95_t value6;
  value127_t value7;
  value31_t value8;
  value65_t value9;
  value95_t value10;
  value127_t value11;
  value31_t value12;
  value65_t value13;
  value95_t value14;
  value127_t value15;
  logic [127:0] total;
  logic [127:0] expected;
  logic [127:0] stimulus;
  always_comb total = 128'(value0) ^ 128'(value1) ^ 128'(value2) ^ 128'(value3) ^ 128'(value4) ^ 128'(value5) ^ 128'(value6) ^ 128'(value7) ^ 128'(value8) ^ 128'(value9) ^ 128'(value10) ^ 128'(value11) ^ 128'(value12) ^ 128'(value13) ^ 128'(value14) ^ 128'(value15);
  initial begin
    for (int round = 0; round < 3; ++round) begin
      stimulus = {$urandom, $urandom, $urandom, $urandom};
      expected = 0;
      for (int i = 0; i < 16; ++i) begin
        case (i % 4)
          0: expected ^= (stimulus + 128'(i)) & 128'h0000000000000000000000007fffffff;
          1: expected ^= (stimulus + 128'(i)) & 128'h0000000000000001ffffffffffffffff;
          2: expected ^= (stimulus + 128'(i)) & 128'h000000007fffffffffffffffffffffff;
          3: expected ^= (stimulus + 128'(i)) & 128'h7fffffffffffffffffffffffffffffff;
        endcase
      end
      value0 = value31_t'(stimulus + 128'(0));
      value1 = value65_t'(stimulus + 128'(1));
      value2 = value95_t'(stimulus + 128'(2));
      value3 = value127_t'(stimulus + 128'(3));
      value4 = value31_t'(stimulus + 128'(4));
      value5 = value65_t'(stimulus + 128'(5));
      value6 = value95_t'(stimulus + 128'(6));
      value7 = value127_t'(stimulus + 128'(7));
      value8 = value31_t'(stimulus + 128'(8));
      value9 = value65_t'(stimulus + 128'(9));
      value10 = value95_t'(stimulus + 128'(10));
      value11 = value127_t'(stimulus + 128'(11));
      value12 = value31_t'(stimulus + 128'(12));
      value13 = value65_t'(stimulus + 128'(13));
      value14 = value95_t'(stimulus + 128'(14));
      value15 = value127_t'(stimulus + 128'(15));
      #1;
      `checkh(total, expected);
      expected ^= ((stimulus + 128'(1)) & 128'h0000000000000001ffffffffffffffff)
        ^ 128'h0000000000000001ffffffffffffffff;
      value1 = 65'h1ffffffffffffffff;
      #1;
      `checkh(total, expected);
      value1 = 'x;
      #1;
      `checkh($isunknown(total), 1'b1);
      value1 = 65'h1ffffffffffffffff;
      #1;
      `checkh(total, expected);
      #3;
      `checkh(total, expected);
    end
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
