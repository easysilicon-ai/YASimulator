// DESCRIPTION: Verilator: reentrant automatic task with nested forks
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got=%0d exp=%0d\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

package p;
  int counter;

  task automatic read_sub(input int expected, output int value);
    int captured;
    fork
      begin
        fork
          begin
            #1;
            captured = expected;
          end
          begin
            #20;
          end
        join_any
        disable fork;
      end
    join
    value = captured;
  endtask

  task automatic begin_sub(output int value);
    begin : local_scope
      automatic int captured;
      captured = ++counter;
      fork
        begin
          #1;
          captured *= 2;
        end
        begin
          #20;
        end
      join_any
      disable fork;
      value = captured;
    end
  endtask
endpackage

module t;
  initial begin
    int results[3];
    for (int i = 0; i < 3; i++) begin
      automatic int index = i;
      fork
        begin
          automatic int result;
          p::read_sub((index + 1) * 11, result);
          results[index] = result;
        end
      join_none
    end
    wait fork;
    foreach (results[i]) begin
      `checkd(results[i], (i + 1) * 11)
    end
    for (int i = 0; i < 3; i++) begin
      automatic int index = i;
      fork
        begin
          automatic int result;
          p::begin_sub(result);
          results[index] = result;
        end
      join_none
    end
    wait fork;
    foreach (results[i]) begin
      `checkd(results[i], (i + 1) * 2)
    end
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
