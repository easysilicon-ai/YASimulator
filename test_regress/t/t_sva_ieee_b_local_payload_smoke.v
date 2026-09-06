// DESCRIPTION: Verilator: IEEE 1800 local assertion payload behavior
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define checkd(gotv, expv) do if ((gotv) !== (expv)) begin \
  $write("%%Error: %s:%0d: got=%0d exp=%0d\n", \
         `__FILE__, `__LINE__, (gotv), (expv)); \
  $stop; \
end while (0)
// verilog_format: on

module t;
  bit clk = 0;
  int cyc = 0;
  wire a = cyc inside {1, 2};
  wire b = cyc inside {[2 : 4]};
  int pass093 = 0;
  int fail093 = 0;
  int pass095 = 0;
  int fail095 = 0;

  always #1 clk = ~clk;

  // SVA-093: Update one attempt-local variable at two successive match endpoints.
  property p093;
    int count;
    @(posedge clk) (a, count = 0) |->
        ##1 (b, count = count + 1) ##1 (b, count = count + 1) ##1 (count == 2);
  endproperty
  a_sva093: assert property (p093) pass093++;
  else fail093++;

  // SVA-095: Two overlapping attempts retain different captured cycle payloads.
  property p095;
    int saved;
    @(posedge clk) (a, saved = cyc) |-> ##3 (cyc == saved + 3);
  endproperty
  a_sva095: assert property (p095) pass095++;
  else fail095++;

  initial $assertvacuousoff;
  always @(posedge clk) cyc <= cyc + 1;

  initial begin
    wait (cyc == 8);
    #1;
    `checkd(pass093, 2);
    `checkd(fail093, 0);
    `checkd(pass095, 2);
    `checkd(fail095, 0);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
