// DESCRIPTION: Verilator: Preserve macro argument nesting after stringification
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d: got=%0d exp=%0d\n", `__FILE__, `__LINE__, (gotv), (expv)); `stop; end while(0);
`define REPORT(M_, ID_="") begin if ((M_) != "" && (ID_) != "") hits++; end
`define CHECK(T_, MSG_="", ID_=$sformatf("%m")) begin if (T_) ; else `REPORT($sformatf("check %s %s", `"T_`", MSG_), ID_); end
`define CHECK_FATAL(T_, MSG_="", ID_=$sformatf("%m")) `CHECK(T_, MSG_, ID_)
`define SUB(x) ((x) <= 2)
// verilog_format: on

module t;
  int value;
  int hits;

  initial begin
    value = 3;
    `CHECK_FATAL(`SUB(value));
    `checkd(hits, 1);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
