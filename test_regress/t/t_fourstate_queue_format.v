// DESCRIPTION: Verilator: Four-state queue and dynamic-array pattern formatting
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  typedef logic [3:0] logic_queue_t[$];

  logic [3:0] queue[$];
  logic [3:0] dynamic_array[];
  logic [63:0] quad_queue[$];
  logic [64:0] wide_queue[$];
  logic_queue_t nested_queue[$];
  logic_queue_t nested_value;
  int queue_index = 1;
  string formatted;

  task automatic check(input string tag, input string got, input string expected);
    if (got != expected) $fatal(1, "%s: got='%s' expected='%s'", tag, got, expected);
  endtask

  initial begin
    check("empty queue", $sformatf("%p", queue), "'{}");

    queue.push_back(4'bxxxx);
    queue.push_back(4'bzzzz);
    queue.push_back(4'h5);
    queue[queue_index] = 4'bzzzz;
    formatted = $sformatf("%p", queue);
    check("queue", formatted, "'{'hx, 'hz, 'h5}");

    dynamic_array = new[3];
    dynamic_array[0] = 4'bxxxx;
    dynamic_array[1] = 4'bzzzz;
    dynamic_array[2] = 4'ha;
    formatted = $sformatf("%p", dynamic_array);
    check("dynamic array", formatted, "'{'hx, 'hz, 'ha}");

    quad_queue.push_back(64'bx);
    quad_queue.push_back(64'bz);
    quad_queue.push_back(64'h5);
    formatted = $sformatf("%p", quad_queue);
    check("quad queue", formatted,
          "'{'hxxxxxxxxxxxxxxxx, 'hzzzzzzzzzzzzzzzz, 'h5}");

    wide_queue.push_back(65'bx);
    wide_queue.push_back(65'bz);
    wide_queue.push_back(65'h5);
    formatted = $sformatf("%p", wide_queue);
    check("wide queue", formatted,
          "'{'hxxxxxxxxxxxxxxxxx, 'hzzzzzzzzzzzzzzzzz, 'h5}");

    nested_value.push_back(4'bxxxx);
    nested_value.push_back(4'bzzzz);
    nested_queue.push_back(nested_value);
    formatted = $sformatf("%p", nested_queue);
    check("nested queue", formatted, "'{'{'hx, 'hz}}");

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
