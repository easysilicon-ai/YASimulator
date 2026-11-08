// DESCRIPTION: Verilator: Library coverage counters use the symbol-table ABI
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

package coverage_library;
  class Counter;
    function int choose(int value);
      if (value > 0) begin
        return 11;  // hit_count: 3
      end else begin
        return 22;  // hit_count: 2
      end
    endfunction

    function int early_case(int value);
      case (value)
        1: begin
          return 31;  // hit_count: 2
        end
        default: begin
          return 41;  // hit_count: 1
        end
      endcase
    endfunction

    function int early_loop();
      int sum = 0;
      for (int i = 0; i < 5; i++) begin  // hit_count: 4
        if (i == 1) begin
          continue;  // hit_count: 1
        end
        if (i == 3) begin
          break;  // hit_count: 1
        end
        sum += i;  // hit_count: 2
      end
      return sum;
    endfunction
  endclass

  class RandomCounter;  // hit_count: 1
    rand bit [6:0] value;
    int pre_calls;
    int post_calls;
    function void pre_randomize();
      ++pre_calls;  // hit_count: 3
    endfunction
    function void post_randomize();
      ++post_calls;  // hit_count: 3
    endfunction
  endclass

  class ProjectCounter;
    virtual ProjectLink link;

    function int get_value();
      return link.value;
    endfunction
  endclass
endpackage
