// DESCRIPTION: Verilator: Four-state hierarchical enum array selection
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3
// or the Perl Artistic License 2.0.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

package types_pkg;
  typedef enum logic [1:0] {FOUR_ZERO, FOUR_ONE, FOUR_TWO} four_enum_t;
  typedef enum bit [1:0] {TWO_ZERO, TWO_ONE, TWO_TWO} two_enum_t;
endpackage

module child;
  import types_pkg::*;
  four_enum_t states[4];
endmodule

module t (/*AUTOARG*/);
  import types_pkg::*;
  child child_i();
  two_enum_t observed[4];

  for (genvar index = 0; index < 4; ++index) begin : gen_observed
    assign observed[index] = two_enum_t'(child_i.states[index]);
  end

  initial begin
    child_i.states[0] = FOUR_ZERO;
    child_i.states[1] = FOUR_ONE;
    child_i.states[2] = FOUR_TWO;
    child_i.states[3] = four_enum_t'('x);
    #1;
    if (observed[0] != TWO_ZERO || observed[1] != TWO_ONE || observed[2] != TWO_TWO) $stop;
    if (observed[3] != TWO_ZERO) $stop;
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
