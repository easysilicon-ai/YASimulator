// DESCRIPTION: Verilator: Temporal property/sequence operands of bounded always
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got=%0d exp=%0d\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

module t (
    input clk
);

  int cyc = 0;
  int implication_pass = 0;
  int implication_fail = 0;
  int delayed_fail_pass = 0;
  int delayed_fail = 0;
  int sequence_pass = 0;
  int sequence_fail = 0;
  int nonoverlap_pass = 0;
  int nonoverlap_fail = 0;

  task automatic arm_implication_pass;
    a_implication_pass: assert property (
        @(posedge clk) always [0:2] ((cyc <= 2) |-> ##2 (cyc <= 4)))
      implication_pass++;
    else
      implication_fail++;
  endtask

  task automatic arm_delayed_fail;
    // Offset zero completes at cyc=2. Offset one then fails at cyc=3; the outer always must
    // report exactly one failure and cancel its still-live offset-two branch.
    a_delayed_fail: assert property (
        @(posedge clk) always [0:2] ((cyc <= 2) |-> ##2 (cyc != 3)))
      delayed_fail_pass++;
    else
      delayed_fail++;
  endtask

  task automatic arm_sequence_pass;
    a_sequence_pass: assert property (
        @(posedge clk) always [0:2] (1'b1 ##1 (cyc <= 3)))
      sequence_pass++;
    else
      sequence_fail++;
  endtask

  task automatic arm_nonoverlap_pass;
    a_nonoverlap_pass: assert property (
        @(posedge clk) always [0:1] ((cyc <= 1) |=> (cyc <= 2)))
      nonoverlap_pass++;
    else
      nonoverlap_fail++;
  endtask

  initial begin
    arm_implication_pass();
    arm_delayed_fail();
    arm_sequence_pass();
    arm_nonoverlap_pass();
  end

  always @(posedge clk) cyc <= cyc + 1;

  always @(negedge clk) begin
    if (cyc == 6) begin
      `checkd(implication_pass, 1);
      `checkd(implication_fail, 0);
      `checkd(delayed_fail_pass, 0);
      `checkd(delayed_fail, 1);
      `checkd(sequence_pass, 1);
      `checkd(sequence_fail, 0);
      `checkd(nonoverlap_pass, 1);
      `checkd(nonoverlap_fail, 0);
      $write("*-* All Finished *-*\n");
      $finish;
    end
  end

endmodule
