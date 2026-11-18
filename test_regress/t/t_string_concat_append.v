// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// Concatenations that extend their own target, as in UVM printers

// verilog_format: off
`define stop $stop
`define checks(gotv,expv) do if ((gotv) != (expv)) begin $write("%%Error: %s:%0d:  got='%s' exp='%s'\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got=%0d exp=%0d\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

class Printer;
  string s;
  int calls;
  function string next();
    ++calls;
    return $sformatf("<%0d>", calls);
  endfunction
  function void build(int rows);
    string sep = "-";
    s = "";
    for (int i = 0; i < rows; ++i) begin
      s = {s, sep, $sformatf("%0d", i)};
      s = {s, "|"};
    end
  endfunction
  function void with_call();
    // The call has side effects and must be evaluated once, in order
    s = {s, next(), next()};
  endfunction
endclass

module t;
  function automatic string table_row(string name, int width);
    string row = "";
    string pad = "..........";
    row = {row, name};
    row = {row, pad.substr(1, width - name.len()), "#"};
    return row;
  endfunction

  Printer p;
  string doubled;
  string expect_build;

  initial begin
    p = new;
    p.build(13);
    expect_build = "";
    for (int i = 0; i < 13; ++i) expect_build = $sformatf("%s-%0d|", expect_build, i);
    `checks(p.s, expect_build);

    p.s = "x";
    p.with_call();
    `checks(p.s, "x<1><2>");
    `checkd(p.calls, 2);

    // Reading the target again in an appended piece
    doubled = "ab";
    doubled = {doubled, doubled};
    `checks(doubled, "abab");
    doubled = {doubled, "c", doubled};
    `checks(doubled, "ababcabab");

    `checks(table_row("abc", 7), "abc....#");
    `checks(table_row("abcdef", 7), "abcdef.#");

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
