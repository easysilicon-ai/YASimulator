// DESCRIPTION: Verilator: Reusable Assertion VPI metrics plugin
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  bit clk = 0;
  bit rst = 1;
  bit req = 0;
  bit ack = 0;

  always #1 clk = !clk;

  a_metric: assert property (@(posedge clk) disable iff (rst) req |-> ack);

  initial begin
    @(negedge clk);
    rst = 0;
    @(negedge clk);
    req = 1;
    ack = 1;
    @(negedge clk);
    req = 0;
    ack = 0;
    @(negedge clk);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
