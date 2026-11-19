// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// Sense trigger words are skipped while none of their variables was written.  A suspendable
// 'always @(*)' is sensitive to the result of a static function it calls; a non-inlined call
// writes the result through a reference argument, which must still wake the waiting processes.

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got=%0d exp=%0d\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

module lane (
    input logic [7:0] in,
    input logic go,
    output logic [2:0] res,
    output logic ok
);
  function [2:0] probe;
    input [7:0] cg;
    input [1:0] tag;
    integer i;
    reg [3:0] cnt;
    begin
      cnt = 0;
      for (i = 0; i < 8; i = i + 1) if (cg[i]) cnt = cnt + 1;
      probe = {tag, cnt[0]};
    end
  endfunction

  always @(*) begin
    {res[2:1], ok} = probe(in, 2'd1);
    res[0] = ok;
    // The wait makes this block a suspendable process with an implicit sensitivity
    if (in == 8'hff) wait (go);
  end
endmodule

module t;
  // Enough lanes to fill whole trigger words
  localparam int LANES = 70;
  logic [7:0] a[LANES];
  logic go = 1'b0;
  logic [2:0] r[LANES];
  logic ok[LANES];
  int wakes[LANES];

  for (genvar i = 0; i < LANES; ++i) begin : g_lane
    lane u (
        .in(a[i]),
        .go,
        .res(r[i]),
        .ok(ok[i])
    );
    always @(r[i]) wakes[i]++;
  end

  initial begin
    for (int k = 0; k < LANES; ++k) begin
      a[k] = 0;
      wakes[k] = 0;
    end
    #1 a[3] = 8'd1;  // odd count
    #1 a[3] = 8'd3;  // even count
    #1 a[3] = 8'd7;  // odd count
    #1 go = 1'b1;
    #1;
    `checkd(r[3], 3);
    for (int k = 0; k < LANES; ++k) begin
      // Every lane wakes once at initialization
      `checkd(wakes[k], (k == 3) ? 4 : 1);
    end
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
