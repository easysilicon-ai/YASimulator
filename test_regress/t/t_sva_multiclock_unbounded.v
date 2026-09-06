// DESCRIPTION: Verilator: multiclock unbounded linear consequent
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

`define stop $stop
`define checkd(gotv, expv) do if ((gotv) !== (expv)) begin \
  $write("%%Error: %s:%0d: got=%0d exp=%0d\n", \
         `__FILE__, `__LINE__, (gotv), (expv)); \
  `stop; \
end while (0)

module t;
  bit clk0 = 0;
  bit clk1 = 0;
  bit start = 0;
  bit prefix = 0;
  bit endpoint = 0;
  bit cancel_start = 0;
  bit cancel_reset = 0;
  int hits = 0;
  int cancel_hits = 0;
  time hit_time = 0;

  c_unbounded: cover property (@(posedge clk0) start |->
                               @(posedge clk1) (prefix ##[1:$] endpoint)) begin
    hits++;
    hit_time = $time;
  end

  c_cancel: cover property (@(posedge clk0) disable iff (cancel_reset)
                            cancel_start |->
                            @(posedge clk1) (prefix ##[1:$] endpoint))
    cancel_hits++;

  initial begin
    #1 start = 1;
    #1 clk0 = 1;
    #1 clk0 = 0;
    start = 0;
    prefix = 1;
    #1 clk1 = 1;
    #1 clk1 = 0;
    start = 1;
    prefix = 1;
    #1 clk0 = 1;
    clk1 = 1;
    #1 clk0 = 0;
    clk1 = 0;
    start = 0;
    prefix = 0;
    #1 clk1 = 1;
    #1 clk1 = 0;
    endpoint = 1;
    #1 clk1 = 1;
    #1 clk1 = 0;
    endpoint = 0;
    cancel_start = 1;
    #1 clk0 = 1;
    #1 clk0 = 0;
    cancel_start = 0;
    prefix = 1;
    #1 clk1 = 1;
    #1 clk1 = 0;
    prefix = 0;
    cancel_reset = 1;
    endpoint = 1;
    #1 clk1 = 1;
    #1 clk1 = 0;
    endpoint = 0;
    cancel_reset = 0;
    #1;
    `checkd(hits, 2);
    `checkd(hit_time, 10);
    `checkd(cancel_hits, 0);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
