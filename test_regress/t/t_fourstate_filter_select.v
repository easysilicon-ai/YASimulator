// DESCRIPTION: Verilator: Four-state selects in find-index predicates
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  logic [127:0] stream_gates[$];
  logic [127:0] stream_filters[$];
  int indices[$];

  initial begin
    stream_gates.push_back(128'h1234);
    stream_filters.push_back('0);
    stream_filters[0][66:35] = 32'h1234;
    indices = stream_gates.find_first_index with
        (item[31:0] == stream_filters[0][66:35]);
    if (indices.size() != 1 || indices[0] != 0) $stop;

    stream_gates[0][0] = 1'bx;
    indices = stream_gates.find_first_index with
        (item[31:0] == stream_filters[0][66:35]);
    if (indices.size() != 0) $stop;

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
