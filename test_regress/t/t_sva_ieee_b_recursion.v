// DESCRIPTION: Verilator: IEEE 1800 legal bounded recursive property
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
  int cyc = 0;
  int hits129_d0 = 0;
  int hits129_d1 = 0;
  int hits129_d2 = 0;

  // SVA-129: Legal recursion has a base case, advances time before the recursive call, and uses
  // a local formal because the recursive actual is an expression containing that formal.
  property p129(local input int depth);
    (depth == 0) or (1'b1 |=> p129(depth - 1));
  endproperty

  c_sva129_d0: cover property (@(posedge clk) p129(0)) hits129_d0++;
  c_sva129_d1: cover property (@(posedge clk) p129(1)) hits129_d1++;
  c_sva129_d2: cover property (@(posedge clk) p129(2)) hits129_d2++;

  always @(posedge clk) cyc <= cyc + 1;

  always @(negedge clk) begin
    if (cyc == 6) begin
      `checkd(hits129_d0, 6);
      `checkd(hits129_d1, 5);
      `checkd(hits129_d2, 4);
      $write("*-* All Finished *-*\n");
      $finish;
    end
  end
endmodule
