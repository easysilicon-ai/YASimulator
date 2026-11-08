// DESCRIPTION: Verilator: Four-state queue array dynamic selection
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3
// or the Perl Artistic License 2.0.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

class TwostateQueueArray;
  bit [9:0] queues[32][$];
endclass

module t (/*AUTOARG*/);
  TwostateQueueArray queue_array;
  logic [4:0] index;

  initial begin
    queue_array = new;
    index = 1;
    queue_array.queues[index].push_back(10'b0011001100);
    index = 'x;
    queue_array.queues[index].push_back(10'h155);
    if (queue_array.queues[index].pop_front() != 0) $stop;
    index = 1;
    if (queue_array.queues[index].pop_front() != 10'b0011001100) $stop;
    if (queue_array.queues[index].size() != 0) $stop;
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
