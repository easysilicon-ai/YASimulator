// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

typedef class Helper;

class State;
  static int count = 41;
endclass

class Holder;
  Helper helper;

  function new;
  endfunction

  function void take_helper(Helper value);
    helper = value;
  endfunction

  function int state_count;
    return State::count;
  endfunction
endclass

class Helper;
  Holder holder;

  function new;
  endfunction
endclass

class Derived extends Holder;
  function new;
    super.new;
  endfunction

  function int exercise;
    take_helper(null);
    return state_count() + 1;
  endfunction
endclass

module t;
  Derived object;

  initial begin
    object = new;
    if (object.exercise() != 42) $stop;
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
