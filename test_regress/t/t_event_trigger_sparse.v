// DESCRIPTION: Verilator: Sparse static named-event trigger groups
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got=%0d exp=%0d\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

module t;

  event sparse_event[130];
  event assigned_lhs;
  event assigned_rhs;
  int hits[130];

  // Force assignable-event lowering.  Each static control still binds its original event object
  // and should register only the trigger word containing its output bit.
  initial assigned_lhs = assigned_rhs;

  for (genvar i = 0; i < 130; ++i) begin : gen_listener
    always @(sparse_event[i]) ++hits[i];
  end

  initial begin
    #1;
    ->sparse_event[0];
    ->sparse_event[64];
    ->sparse_event[129];
    #1;
    for (int i = 0; i < 130; ++i) begin
      if (i == 0 || i == 64 || i == 129) `checkd(hits[i], 1)
      else `checkd(hits[i], 0)
    end

    ->sparse_event[64];
    #1;
    `checkd(hits[0], 1)
    `checkd(hits[64], 2)
    `checkd(hits[129], 1)
    $write("*-* All Finished *-*\n");
    $finish;
  end

endmodule
