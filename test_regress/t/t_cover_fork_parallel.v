// DESCRIPTION: Verilator: Coverage preserves concurrent fork branches after loop exits
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d: got=%0d exp=%0d\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

module t;
  bit clk;
  bit request;
  bit service_request;
  int cycles;
  int completed;

  always #1 clk = ~clk;
  always @(posedge clk) begin
    cycles++;
    if (cycles == 1000) request = 1;
    if (cycles == 2000) service_request = 1;
  end

  initial begin
    fork
      begin
        while (!request) begin
          @(posedge clk);
          continue;
        end
      end
      begin
        #3;
        completed = 1;
      end
      begin
        wait(service_request);
        completed = 2;
      end
    join_any
    disable fork;
    `checkd(completed, 1);

    completed = 0;
    fork
      begin
        wait(request);
      end
      begin
        fork
          begin
            while (!request) begin
              @(posedge clk);
              if (service_request) break;
              continue;
            end
          end
          begin
            wait(service_request);
          end
        join
      end
      begin
        #3;
        completed = 3;
      end
      begin
        wait(service_request);
        completed = 4;
      end
    join_any
    disable fork;
    `checkd(completed, 3);
    $display("*-* All Finished *-*");
    $finish;
  end

  initial begin
    #20;
    $fatal(1, "Coverage serialized concurrent fork branches");
  end
endmodule
