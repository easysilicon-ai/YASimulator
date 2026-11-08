// DESCRIPTION: Verilator: Library dynamic frames retain their lexical class owner
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

package fork_library;
  int results[5];

  class Worker #(int N = 1);
    task start();
      int local_value = N;
      fork
        begin
          #1;
          local_value += 10;
          results[N] = local_value;
        end
      join_none
    endtask
  endclass
endpackage
