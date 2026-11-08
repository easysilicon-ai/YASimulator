// DESCRIPTION: Verilator: Lifted temporaries passed to fork coroutines retain their lifetime
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

class Runner;
  task automatic run();
    fork : outer
      begin
        fork : inner
          begin
            #1;
          end
          begin
            #2;
          end
        join_any
        disable inner;
        disable outer;
      end
      begin
        #20;
        $stop;
      end
    join
  endtask
endclass

module t;
  initial begin
    Runner runner;
    runner = new;
    runner.run();
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
