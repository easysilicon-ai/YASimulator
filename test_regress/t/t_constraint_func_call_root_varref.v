// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 PlanV GmbH
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got=%0d exp=%0d\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

class FassignBody;
  rand int b1;
  rand int b2;
  function int F(input int d);
    F = d;
  endfunction
  constraint c1 {b1 inside {[4'd1 : 4'd9]};}
  constraint c2 {b2 == F(b1);}
endclass

class Freturn;
  rand int b1;
  rand int b2;
  function int F(input int d);
    return d;
  endfunction
  constraint c1 {b1 inside {[4'd1 : 4'd9]};}
  constraint c2 {b2 == F(b1);}
endclass

class Fmultiarg;
  rand int b1;
  rand int b2;
  rand int b3;
  function int F(input int x, input int y);
    F = y;
  endfunction
  constraint c1 {b1 inside {[4'd1 : 4'd9]};}
  constraint c2 {b2 inside {[8'd20 : 8'd40]};}
  constraint c3 {b3 == F(b1, b2);}
endclass

class Fnonrand;
  rand int b2;
  int k;
  function int F(input int d);
    F = d;
  endfunction
  constraint c {b2 == F(k);}
endclass

class Fconfig;
  int width = 64;
  function int bytes();
    return width / 8;
  endfunction
endclass

class Fconditional;
  Fconfig cfg;
  rand int values[];
  constraint c {
    if (64 / cfg.bytes() == 0) {
      values.size() == 1;
      foreach (values[i]) values[i] == 1;
    } else {
      values.size() == 64 / cfg.bytes();
      foreach (values[i]) values[i] inside {[1:64 / cfg.bytes()]};
    }
  }
  function new();
    cfg = new;
  endfunction
endclass

module t;
  FassignBody o1;
  Freturn o2;
  Fmultiarg o3;
  Fnonrand o4;
  Fconditional o5;
  int rand_ok;

  initial begin
`ifdef VERILATOR
    // Constraint expressions can be reused after registering them with either API.
    $c("{ VlRandomizer randomizer; std::string expression{\"#b1\"};",
       "const std::string fixed{\"#b1\"};",
       "randomizer.hard(expression); randomizer.soft(expression);",
       "randomizer.hard(fixed); randomizer.soft(fixed);",
       "if (expression != \"#b1\") VL_FATAL_MT(__FILE__, __LINE__, \"\", \"Consumed expression\"); }");
`endif
    o1 = new;
    o2 = new;
    o3 = new;
    o4 = new;
    o5 = new;

    repeat (20) begin
      rand_ok = o1.randomize();
      `checkd(rand_ok, 1)
      `checkd(o1.b2, o1.b1)

      rand_ok = o2.randomize();
      `checkd(rand_ok, 1)
      `checkd(o2.b2, o2.b1)

      rand_ok = o3.randomize();
      `checkd(rand_ok, 1)
      `checkd(o3.b3, o3.b2)

      o4.k = $urandom_range(32'd100, 32'd1);
      rand_ok = o4.randomize();
      `checkd(rand_ok, 1)
      `checkd(o4.b2, o4.k)

      o5.cfg.width = 64;
      rand_ok = o5.randomize();
      `checkd(rand_ok, 1)
      `checkd(o5.values.size(), 8)
      foreach (o5.values[i]) begin
        `checkd(o5.values[i] inside {[1:8]}, 1)
      end
      o5.cfg.width = 1024;
      rand_ok = o5.randomize();
      `checkd(rand_ok, 1)
      `checkd(o5.values.size(), 1)
      `checkd(o5.values[0], 1)
    end

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
