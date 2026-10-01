// DESCRIPTION: Verilator: scoped return type in extern class method prototype
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

package p;
  class policy;
    typedef enum int { First, Second } result_e;
  endclass

  class holder;
    extern virtual function policy::result_e choose(int value);
  endclass

  function policy::result_e holder::choose(int value);
    return value != 0 ? policy::Second : policy::First;
  endfunction
endpackage

module t;
  initial begin
    p::holder h;
    h = new;
    if (h.choose(1) != p::policy::Second) $stop;
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
