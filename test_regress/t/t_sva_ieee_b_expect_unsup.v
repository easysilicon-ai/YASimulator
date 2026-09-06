// DESCRIPTION: Verilator: IEEE 1800 SVA-151 blocking expect statement
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0
module t;
  bit clk = 0;
  bit a = 1;
  bit b = 0;
  int pass_count = 0;
  int fail_count = 0;
  time first_return;
  time second_return;

  always #1 clk = !clk;

  initial begin
    // The first attempt starts at t=1 and succeeds at its ##1 endpoint at t=3.
    fork
      begin
        #2 b = 1;
      end
    join_none
    expect (@(posedge clk) a ##1 b) pass_count++;
    else fail_count++;
    first_return = $time;

    // The second attempt starts at t=5 and fails at its endpoint at t=7.
    b = 0;
    expect (@(posedge clk) a ##1 b) pass_count++;
    else fail_count++;
    second_return = $time;

    if (pass_count != 1 || fail_count != 1 || first_return != 3
        || second_return != 7) begin
      $error("SVA-151: pass=%0d fail=%0d first=%0t second=%0t",
             pass_count, fail_count, first_return, second_return);
      $stop;
    end
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
