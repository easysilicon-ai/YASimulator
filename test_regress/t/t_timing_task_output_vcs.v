// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

`define checkd(got, expected) \
    do if ((got) !== (expected)) begin \
        $write("%%Error: %s:%0d: got=%0d expected=%0d\n", \
               `__FILE__, `__LINE__, (got), (expected)); \
        $stop; \
    end while (0)

class Result;
  int value;
endclass

class Worker;
  task automatic choose_int(output int result);
    fork
      begin
        #2 result = 42;
      end
      begin
        #5 result = 99;
      end
    join_any
    disable fork;
  endtask

  task automatic choose_object(output Result result);
    fork
      begin
        #2 result = new;
        result.value = 123;
      end
      begin
        #5 result = null;
      end
    join_any
    disable fork;
  endtask
endclass

module t;
  initial begin
    Worker worker;
    Result object_result;
    int int_result;

    worker = new;
    worker.choose_int(int_result);
    `checkd(int_result, 42);
    worker.choose_object(object_result);
    if (object_result == null) $stop;
    `checkd(object_result.value, 123);

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
