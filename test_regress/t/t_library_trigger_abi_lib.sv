// DESCRIPTION: Verilator: Library waits use a project-independent scheduler ABI
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

package trigger_library;
  class Waiter;
    static int pending[$];
    static int received[$];
    static bit pulse;
    static int rises;
    static int falls;
    static task receive();
      repeat (3) begin
        @(pending.size() != 0);
        received.push_back(pending.pop_front());
      end
    endtask
    static task count_rises();
      repeat (3) begin
        @(posedge pulse);
        ++rises;
      end
    endtask
    static task count_falls();
      repeat (3) begin
        @(negedge pulse);
        ++falls;
      end
    endtask
  endclass
endpackage
