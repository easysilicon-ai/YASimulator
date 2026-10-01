// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

class VeryLongParameterizedClassNameForStableOutput #(
    string VALUE = "default"
);
  function string value();
    return VALUE;
  endfunction
endclass

module t;
`ifdef INSERT_EXTRA_SPECIALIZATION
  VeryLongParameterizedClassNameForStableOutput #("inserted extra") extra;
`endif
  VeryLongParameterizedClassNameForStableOutput #("stable alpha") alpha;
  VeryLongParameterizedClassNameForStableOutput #("stable beta") beta;
  VeryLongParameterizedClassNameForStableOutput #("stable gamma") gamma;
endmodule
