// DESCRIPTION: Verilator: Four-state queue slices preserve X/Z planes
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3
// or the Perl Artistic License 2.0.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

module t (/*AUTOARG*/);
  logic [7:0] source[$];
  logic [7:0] result[$];
  logic [7:0] replacement[$];
  int first;

  initial begin
    source.push_back(8'h11);
    source.push_back(8'hx2);
    source.push_back(8'h3z);

    result = source[1:$];
    if (result.size() != 2) $stop;
    if (result[0] !== 8'hx2) $stop;
    if (result[1] !== 8'h3z) $stop;

    result = source[$-1:$];
    if (result.size() != 2) $stop;
    if (result[0] !== 8'hx2) $stop;
    if (result[1] !== 8'h3z) $stop;

    first = 0;
    result = source[first:1];
    if (result.size() != 2) $stop;
    if (result[0] !== 8'h11) $stop;
    if (result[1] !== 8'hx2) $stop;

    replacement.push_back(8'hz4);
    replacement.push_back(8'h5x);
    result = source;
    result[1:$] = replacement;
    if (result.size() != 3) $stop;
    if (result[0] !== 8'h11) $stop;
    if (result[1] !== 8'hz4) $stop;
    if (result[2] !== 8'h5x) $stop;

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
