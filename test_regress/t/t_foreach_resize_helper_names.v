// DESCRIPTION: Verilator: distinct helper names for repeated resizable foreach loops
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

package p;
  class c #(int N = 1);
    int first[$];
    extern function void collect();
  endclass

  function void c::collect();
    int second[$];
    foreach (first[i]) begin
      first.push_back(first[i]);
    end
    foreach (second[i]) second.push_back(second[i]);
  endfunction
endpackage

module t;
  p::c#(1) first;
  p::c#(2) second;
endmodule
