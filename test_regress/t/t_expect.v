// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2023 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  bit clk = 0;
  bit clk2 = 0;
  bit a = 1;
  bit b = 0;
  int pass_only = 0;
  int fail_only = 0;
  int pass_with_else = 0;
  int fail_with_else = 0;
  int vacuous_pass = 0;
  int endpoint_nba = 0;
  int observed_nba = 0;
  int ranged_value = 0;
  int ranged_pass = 0;
  int ranged_fail = 0;
  int nonlinear_pass = 0;
  int nonlinear_fail = 0;
  bit task_success1 = 0;
  bit task_success2 = 1;
  time return1;
  time return2;
  time return3;
  time return4;
  time return5;
  time return6;
  time return7;
  time return8;
  time return9;
  time return10;
  time return11;
  time return12;
  time return13;
  time return14;
  time return15;
  time return16;
  time return17;
  time return18;
  time return19;
  time return20;

  always #1 clk = !clk;
  always #2 clk2 = !clk2;
  always @(posedge clk) endpoint_nba <= endpoint_nba + 1;

  task automatic wait_for(input int value, output bit success);
    expect (@(posedge clk) ##[1:3] ranged_value == value) success = 1;
    else success = 0;
  endtask

  initial begin
    fork
      #2 b = 1;
    join_none
    expect (@(posedge clk) a ##1 b) begin
      pass_only++;
      observed_nba = endpoint_nba;
    end
    return1 = $time;

    b = 0;
    expect (@(posedge clk) a ##1 b)
    else fail_only++;
    return2 = $time;

    b = 1;
    expect (@(posedge clk) a ##1 b) pass_with_else++;
    else fail_with_else++;
    return3 = $time;

    // A false implication antecedent is a vacuous success at the start clock; it must not
    // wait for the consequent delay.
    a = 0;
    expect (@(posedge clk) a |-> ##1 b) vacuous_pass++;
    else fail_with_else++;
    return4 = $time;

    // A ranged sequence completes on its earliest successful endpoint.
    fork
      #5 ranged_value = 5;
    join_none
    expect (@(posedge clk) ##[1:3] ranged_value == 5) ranged_pass++;
    else ranged_fail++;
    return5 = $time;

    // With no matching endpoint, it fails only after the finite range is exhausted.
    ranged_value = 0;
    expect (@(posedge clk) ##[1:3] ranged_value == 5) ranged_pass++;
    else ranged_fail++;
    return6 = $time;

    // Concurrent automatic task calls retain independent expect arguments while blocked.
    fork
      wait_for(7, task_success1);
      wait_for(9, task_success2);
      #5 ranged_value = 7;
    join
    return7 = $time;

    // A single expect attempt consumes the earliest successful endpoint from a
    // finite sequence-or, then blocks through the later endpoint of sequence-and.
    expect (@(posedge clk) ((1'b1 ##1 1'b1) or (1'b1 ##2 1'b1))) nonlinear_pass++;
    else nonlinear_fail++;
    return8 = $time;
    expect (@(posedge clk) ((1'b1 ##1 1'b1) and (1'b1 ##2 1'b1))) nonlinear_pass++;
    else nonlinear_fail++;
    return9 = $time;

    // Finite repetition and the two endpoint-composition operators use the
    // same blocking/Observed-region outcome path as an ordinary linear expect.
    expect (@(posedge clk) 1'b1[*2]) nonlinear_pass++;
    else nonlinear_fail++;
    return10 = $time;
    expect (@(posedge clk) ((1'b1 ##[1:2] 1'b1) within (1'b1 ##2 1'b1)))
      nonlinear_pass++;
    else nonlinear_fail++;
    return11 = $time;
    expect (@(posedge clk) ((1'b1 ##[1:2] 1'b1) intersect
                            (1'b1 ##[2:3] 1'b1))) nonlinear_pass++;
    else nonlinear_fail++;
    return12 = $time;

    // Failure is delivered once only after all endpoint branches capable of
    // satisfying the single expect attempt have been exhausted.
    expect (@(posedge clk) ((1'b1 ##1 1'b0) or (1'b1 ##2 1'b0)))
      nonlinear_pass++;
    else nonlinear_fail++;
    return13 = $time;
    expect (@(posedge clk) ((1'b1 ##1 1'b1) and (1'b1 ##2 1'b0)))
      nonlinear_pass++;
    else nonlinear_fail++;
    return14 = $time;
    expect (@(posedge clk) ((1'b1 ##[1:2] 1'b1) within (1'b1 ##2 1'b0)))
      nonlinear_pass++;
    else nonlinear_fail++;
    return15 = $time;
    expect (@(posedge clk) ((1'b1 ##1 1'b1) intersect (1'b1 ##2 1'b1)))
      nonlinear_pass++;
    else nonlinear_fail++;
    return16 = $time;

    // Cross-clock linear expect inherits the destination semantic clock and
    // returns only after the destination Observed region.
    expect (@(posedge clk) 1'b1 ##1 @(posedge clk2) 1'b1) nonlinear_pass++;
    else nonlinear_fail++;
    return17 = $time;
    expect (@(posedge clk) 1'b1 |=> @(posedge clk2) 1'b1) nonlinear_pass++;
    else nonlinear_fail++;
    return18 = $time;

    // A nonlinear selected branch remains on the destination clock and blocks until its exact
    // endpoint outcome is delivered in the destination Observed region.
    expect (@(posedge clk) 1'b1 |->
            @(posedge clk2)
              if (1'b1) ((1'b1 ##1 1'b0) or (1'b1 ##2 1'b1))
              else 1'b0)
      nonlinear_pass++;
    else nonlinear_fail++;
    return19 = $time;
    expect (@(posedge clk) 1'b1 |=>
            @(posedge clk2)
              if (1'b1) ((1'b1 ##1 1'b1) and (1'b1 ##2 1'b1))
              else 1'b0)
      nonlinear_pass++;
    else nonlinear_fail++;
    return20 = $time;

    if (pass_only != 1 || fail_only != 1 || pass_with_else != 1
        || fail_with_else != 0 || vacuous_pass != 1 || return1 != 3
        || return2 != 7 || return3 != 11 || return4 != 13 || observed_nba != 2
        || ranged_pass != 1 || ranged_fail != 1 || return5 != 19 || return6 != 27
        || task_success1 != 1 || task_success2 != 0 || return7 != 35
        || nonlinear_pass != 9 || nonlinear_fail != 4 || return8 != 39
        || return9 != 45 || return10 != 49 || return11 != 55 || return12 != 61
        || return13 != 67 || return14 != 73 || return15 != 79 || return16 != 85
        || return17 != 90 || return18 != 94 || return19 != 106 || return20 != 118) begin
      $error("expect: p1=%0d f2=%0d p3=%0d f3=%0d vac=%0d nba=%0d range=%0d/%0d task=%0d/%0d nonlinear=%0d/%0d times=%0t/%0t/%0t/%0t/%0t/%0t/%0t/%0t/%0t/%0t/%0t/%0t/%0t/%0t/%0t/%0t/%0t/%0t/%0t/%0t",
             pass_only, fail_only, pass_with_else, fail_with_else, vacuous_pass,
             observed_nba, ranged_pass, ranged_fail, task_success1, task_success2,
             nonlinear_pass, nonlinear_fail, return1, return2, return3, return4,
             return5, return6, return7, return8, return9, return10, return11, return12,
             return13, return14, return15, return16, return17, return18, return19, return20);
      $stop;
    end
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
