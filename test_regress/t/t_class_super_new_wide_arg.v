// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

typedef bit [95:0] wide_t;

class Base;
   wide_t value;
   function new(wide_t arg);
      value = arg;
   endfunction
endclass

class Derived extends Base;
   function new(bit [64:0] shift);
      super.new((wide_t'(1) << shift) - 1);
   endfunction
endclass

class MultiBase;
   wide_t value;
   int total;
   string label;
   function new(int first, int second, wide_t arg, string name);
      value = arg;
      total = first + second;
      label = name;
   endfunction
endclass

class MultiDerived extends MultiBase;
   function new(bit [64:0] shift);
      super.new(2, 3, (wide_t'(1) << shift) - 1, "multi");
   endfunction
endclass

module t;
   initial begin
      Derived obj;
      MultiDerived multi;
      obj = new(65'd64);
      if (obj.value != 96'h00000000_ffffffff_ffffffff) $stop;
      multi = new(65'd64);
      if (multi.value != 96'h00000000_ffffffff_ffffffff) $stop;
      if (multi.total != 5 || multi.label != "multi") $stop;
      $write("*-* All Finished *-*\n");
      $finish;
   end
endmodule
