// DESCRIPTION: Verilator: IEEE 1800 assertion VPI API generation smoke test
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0
module t;
  bit clk = 0;
  int cyc = 0;
  always #1 clk = ~clk;
  assert property (@(posedge clk) 1'b1);
  // SVA-157: Static assertion discovery needs a C++ vpiAssert iterator client.
  // SVA-158: Attempt/success/failure callbacks need a C++ callback client.
  // SVA-159: Vacuous/disabled callback payloads need a C++ callback client.
  // SVA-160: Handle-selective API control needs a C++ VPI client.
  always @(posedge clk) begin
    cyc++;
    if (cyc == 2) begin
      $write("*-* All Finished *-*\n");
      $finish;
    end
  end
endmodule
