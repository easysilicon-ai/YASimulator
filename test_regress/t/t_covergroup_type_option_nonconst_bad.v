// DESCRIPTION: Verilator: Type coverage merge policy requires a constant
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  int runtime_merge = 1;
  covergroup cg;
    type_option.merge_instances = runtime_merge;
    cp: coverpoint runtime_merge;
  endgroup
  cg coverage = new;
endmodule
