// DESCRIPTION: Verilator: Split helpers preserve locally allocated process context
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv, expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d: got=%0d exp=%0d\n", `__FILE__, `__LINE__, (gotv), (expv)); `stop; end while (0);
// verilog_format: on

class reporter;
  static process observed;
  static function void report();
    observed = process::self();
  endfunction
endclass
class worker;
  int value;
  task run();
    if (value == 0) begin
      value = value * 3 + 0;
      value = value * 3 + 1;
      value = value * 3 + 2;
      value = value * 3 + 3;
      value = value * 3 + 4;
      value = value * 3 + 5;
      value = value * 3 + 6;
      value = value * 3 + 7;
      value = value * 3 + 8;
      value = value * 3 + 9;
      value = value * 3 + 10;
      value = value * 3 + 11;
      value = value * 3 + 12;
      value = value * 3 + 13;
      value = value * 3 + 14;
      value = value * 3 + 15;
      value = value * 3 + 16;
      value = value * 3 + 17;
      value = value * 3 + 18;
      value = value * 3 + 19;
      value = value * 3 + 20;
      value = value * 3 + 21;
      value = value * 3 + 22;
      value = value * 3 + 23;
      value = value * 3 + 24;
      value = value * 3 + 25;
      value = value * 3 + 26;
      value = value * 3 + 27;
      value = value * 3 + 28;
      value = value * 3 + 29;
      value = value * 3 + 30;
      value = value * 3 + 31;
      value = value * 3 + 32;
      value = value * 3 + 33;
      value = value * 3 + 34;
      value = value * 3 + 35;
      value = value * 3 + 36;
      value = value * 3 + 37;
      value = value * 3 + 38;
      value = value * 3 + 39;
      value = value * 3 + 40;
      value = value * 3 + 41;
      value = value * 3 + 42;
      value = value * 3 + 43;
      value = value * 3 + 44;
      value = value * 3 + 45;
      value = value * 3 + 46;
      value = value * 3 + 47;
      value = value * 3 + 48;
      value = value * 3 + 49;
      value = value * 3 + 50;
      value = value * 3 + 51;
      value = value * 3 + 52;
      value = value * 3 + 53;
      value = value * 3 + 54;
      value = value * 3 + 55;
      value = value * 3 + 56;
      value = value * 3 + 57;
      value = value * 3 + 58;
      value = value * 3 + 59;
      value = value * 3 + 60;
      value = value * 3 + 61;
      value = value * 3 + 62;
      value = value * 3 + 63;
      value = value * 3 + 64;
      value = value * 3 + 65;
      value = value * 3 + 66;
      value = value * 3 + 67;
      value = value * 3 + 68;
      value = value * 3 + 69;
      value = value * 3 + 70;
      value = value * 3 + 71;
      value = value * 3 + 72;
      value = value * 3 + 73;
      value = value * 3 + 74;
      value = value * 3 + 75;
      value = value * 3 + 76;
      value = value * 3 + 77;
      value = value * 3 + 78;
      value = value * 3 + 79;
      reporter::report();
    end
    fork
      #1;
    join
    `checkd(reporter::observed.status(), process::RUNNING);
  endtask
  task run_deep();
    if (value != 111) begin
      if (value != 110) begin
        if (value != 109) begin
          if (value != 108) begin
            if (value != 107) begin
              if (value != 106) begin
                if (value != 105) begin
                  if (value != 104) begin
                    if (value != 103) begin
                      if (value != 102) begin
                        if (value != 101) begin
                          if (value != 100) begin
                            reporter::report();
                          end
                        end
                      end
                    end
                  end
                end
              end
            end
          end
        end
      end
    end
    fork
      #1;
    join
  endtask
endclass

module t;
  initial begin
    worker w;
    w = new;
    // Keep the unused method emitted, and give its callee a live process context.
    reporter::report();
    `checkd(reporter::observed.status(), process::RUNNING);
    $display("*-* All Finished *-*");
    $finish;
  end
endmodule
