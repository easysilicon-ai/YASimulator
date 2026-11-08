// DESCRIPTION: Verilator: Four-state queue unique preserves X/Z values
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3
// or the Perl Artistic License 2.0.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

module t (/*AUTOARG*/);
  logic [3:0] source[$];
  logic [3:0] result[$];
  logic [3:0] keyed_result[$];
  logic [3:0] fixed_source[0:4];
  int fixed_indices[$];

  initial begin
    source.push_back(4'b00x1);
    source.push_back(4'b00x1);
    source.push_back(4'b00z1);
    source.push_back(4'b0001);
    source.push_back(4'b00z1);

    result = source.unique();
    if (result.size() != 3) $stop;
    if (result[0] !== 4'b00x1) $stop;
    if (result[1] !== 4'b00z1) $stop;
    if (result[2] !== 4'b0001) $stop;

    keyed_result = source.unique() with (item[0]);
    if (keyed_result.size() != 1) $stop;
    if (keyed_result[0] !== 4'b00x1) $stop;

    fixed_source = '{4'b00x1, 4'b00x1, 4'b00z1, 4'b0001, 4'b00z1};
    result = fixed_source.unique();
    if (result.size() != 3) $stop;
    if (result[0] !== 4'b00x1) $stop;
    if (result[1] !== 4'b00z1) $stop;
    if (result[2] !== 4'b0001) $stop;

    fixed_indices = fixed_source.find_first_index() with (item === 4'b00z1);
    if (fixed_indices.size() != 1) $stop;
    if (fixed_indices[0] != 2) $stop;

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
