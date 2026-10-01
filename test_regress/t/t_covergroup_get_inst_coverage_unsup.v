// DESCRIPTION: Verilator: Nonconstant instance coverage selection is not lowered
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  int runtime_enable = 1;
  covergroup cg;
    type_option.merge_instances = 1;
    option.get_inst_coverage = runtime_enable;
    cp: coverpoint runtime_enable;
  endgroup
  cg coverage = new;
endmodule
