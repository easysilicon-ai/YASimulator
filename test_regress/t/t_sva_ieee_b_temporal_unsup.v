// DESCRIPTION: Verilator: IEEE 1800 property local-formal capture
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

module t (
    input bit clk
);
  bit a;
  bit value;
  int cyc = 0;
  int hits132 = 0;

  // SVA-132: Adjacent attempts capture different actual values and retain them through ##2.
  property prop_sva132(local input bit captured);
    a |-> ##2 value == captured;
  endproperty
  cover property (@(posedge clk) prop_sva132(value)) hits132++;

  always @(posedge clk) cyc <= cyc + 1;

  always @(negedge clk) begin
    case (cyc)
      1: begin a = 1; value = 0; end
      2: begin a = 1; value = 1; end
      3: a = 0;
      7: begin
        `checkd(hits132, 1);
        $write("*-* All Finished *-*\n");
        $finish;
      end
      default: a = 0;
    endcase
  end

endmodule
