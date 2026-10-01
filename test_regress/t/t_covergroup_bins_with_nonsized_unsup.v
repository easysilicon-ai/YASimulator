// DESCRIPTION: Verilator: Non-array coverage bin with a value filter
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  int limit;
  logic [15:0] wide;
  int value;

  covergroup cg_large;
    cp: coverpoint wide {
      bins filtered[2] = {[0:2000]} with (item % 2 == 0);
    }
  endgroup
  cg_large large_coverage = new;

  covergroup cg_nonconst;
    cp: coverpoint value {
      bins filtered[] = {1, 2} with (item < limit);
    }
  endgroup
  cg_nonconst nonconst_coverage = new;

  covergroup cg_wildcard_huge;
    cp: coverpoint wide {
      wildcard bins huge[] = {16'hxxxx};
    }
  endgroup
  cg_wildcard_huge wildcard_coverage = new;

  covergroup cg_indexed_item;
    cp: coverpoint value {
      bins filtered = {1, 2} with (item.index == 0);
    }
  endgroup
  cg_indexed_item indexed_item_coverage = new;
endmodule
