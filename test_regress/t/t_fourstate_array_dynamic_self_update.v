// DESCRIPTION: Verilator: Test four-state dynamic array-select self update
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3
// or the Perl Artistic License 2.0.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

module t (/*AUTOARG*/);
  bit [19:0] values[4];
  integer index;
  bit [19:0] total;
  integer count;

  initial begin
    values[0] = 20'd10;
    values[1] = 20'd20;
    values[2] = 20'd30;
    values[3] = 20'd40;
    total = 20'd17;
    count = 5;

    index = 1;
    values[index] = values[index] + (total - (total / count) * count);
    if (values[1] != 20'd22) $stop;

    index = 'x;
    values[index] = values[index] + (total - (total / count) * count);
    if (values[0] != 20'd10 || values[1] != 20'd22
        || values[2] != 20'd30 || values[3] != 20'd40) $stop;

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
