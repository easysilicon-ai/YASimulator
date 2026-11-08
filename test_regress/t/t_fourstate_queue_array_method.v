// DESCRIPTION: Verilator: Four-state methods on dynamically selected queue arrays
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3
// or the Perl Artistic License 2.0.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

module t (/*AUTOARG*/);
  logic [31:0] queues[2][$];
  logic index;
  logic [31:0] result;

  initial begin
    queues[0].push_back(32'h12xx_5678);
    queues[1].push_back(32'h9abc_zzzz);

    index = 0;
    if (queues[index].size() != 1) $stop;
    result = queues[index].pop_front();
    if (result !== 32'h12xx_5678) $stop;
    if (queues[0].size() != 0) $stop;

    index = 'x;
    if (queues[index].size() != 0) $stop;
    result = queues[index].pop_front();
    if (result !== 32'hxxxx_xxxx) $stop;
    if (queues[1].size() != 1) $stop;

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
