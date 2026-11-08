// DESCRIPTION: Verilator: Library provenance survives preprocessor source locations
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

`line 1 "shared_source_location.svh" 0
package origin_library;
  typedef enum int { ANSWER = 42 } answer_t;

  function int package_value(answer_t value);
    // verilator no_inline_task
    return int'(value);
  endfunction

  class Registry #(type T = int);
    static function T echo(T value);
      return value;
    endfunction
  endclass

  function int registry_value(int value);
    return Registry#(int)::echo(value);
  endfunction

  class Worker;
    answer_t value = ANSWER;

    function int get_value();
      return registry_value(package_value(value));
    endfunction
  endclass
endpackage
