// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got=%0d exp=%0d (%s !== %s)\n", `__FILE__,`__LINE__, (gotv), (expv), `"gotv`", `"expv`"); `stop; end while(0);
// verilog_format: on

module t (
    input clk
);

  int cyc = 0;
  logic trig = 1'b0;
  logic p = 1'b0;
  logic q = 1'b0;
  logic trig2 = 1'b0;
  logic p2 = 1'b0;
  logic q2 = 1'b0;

  int fail_su = 0;
  int fail_suw = 0;

  // Strong until as implication consequent (IEEE 1800-2023 16.12.12):
  // p must hold at every tick until q holds (for s_until_with: including
  // the q tick), and q must eventually occur -- an attempt still waiting
  // at $finish is a liveness failure reported from a final block.
  assert property (@(posedge clk) trig |-> p s_until q)
  else begin
    fail_su = fail_su + 1;
    $display("FAIL_SU cyc=%0d", cyc);
  end

  assert property (@(posedge clk) trig |-> p s_until_with q)
  else begin
    fail_suw = fail_suw + 1;
    $display("FAIL_SUW cyc=%0d", cyc);
  end

  // Weak variants for contrast: identical stimulus, but no liveness
  // obligation, so the attempt left waiting at $finish does not fire.
  int fail_wu = 0;
  int fail_wuw = 0;
  assert property (@(posedge clk) trig |-> p until q)
  else fail_wu = fail_wu + 1;
  assert property (@(posedge clk) trig |-> p until_with q)
  else fail_wuw = fail_wuw + 1;

  // Strong until in sequence context (##1 prefix), as enabled for the
  // '##' sexpr cases:
  //   attempt1: until region starts S(4); q2 at S(6) with p2 held -> match
  //   attempt2: until region starts S(10); S(11) has p2=0 q2=1 ->
  //             s_until matches on q2 alone, s_until_with rejects (needs p2)
  // The pass action also fires on vacuous antecedent-false ticks, so
  // pass_seq/pass_seqw include one vacuous pass per idle tick, and a
  // same-tick real failure masks that tick's vacuous pass.
  int fail_seq = 0;
  int pass_seq = 0;
  int fail_seqw = 0;
  int pass_seqw = 0;
  assert property (@(posedge clk) trig2 |-> ##1 (p2 s_until q2)) pass_seq = pass_seq + 1;
  else fail_seq = fail_seq + 1;
  assert property (@(posedge clk) trig2 |-> ##1 (p2 s_until_with q2)) pass_seqw = pass_seqw + 1;
  else fail_seqw = fail_seqw + 1;

  // Stimulus, by sampled cycle S(n) (values NBA-assigned when old cyc==n-1):
  //   S(2): trig, p=1 q=0  - attempts start, keep waiting
  //   S(4): p=1 q=1        - all four match (no failure)
  //   S(5): trig, p=1 q=0  - attempts start
  //   S(6): p=0 q=0        - all four reject (p false before q)
  //   S(7): trig, p=1 q=0  - attempts start
  //   S(8): p=0 q=1        - s_until/until match on q; *_with reject
  //   S(9): trig, p=1 q=0  - attempts start, then q never comes:
  //                         strong forms fire a liveness error at $finish,
  //                         weak forms stay silent.
  always @(posedge clk) begin
    cyc <= cyc + 1;
    trig <= 1'b0;
    trig2 <= 1'b0;
    case (cyc)
      0: begin
        p <= 1'b0;
        q <= 1'b0;
      end
      1: begin
        trig <= 1'b1;
        p <= 1'b1;
        p2 <= 1'b1;
      end
      2: trig2 <= 1'b1;
      3: q <= 1'b1;
      4: begin
        trig <= 1'b1;
        q <= 1'b0;
      end
      5: begin
        p <= 1'b0;
        q2 <= 1'b1;
      end
      6: begin
        trig <= 1'b1;
        p <= 1'b1;
        q2 <= 1'b0;
      end
      7: begin
        p <= 1'b0;
        q <= 1'b1;
      end
      8: begin
        trig <= 1'b1;
        p <= 1'b1;
        q <= 1'b0;
        trig2 <= 1'b1;
      end
      10: begin
        p2 <= 1'b0;
        q2 <= 1'b1;
      end
      11: q2 <= 1'b0;
      20: begin
        `checkd(fail_su, 1);
        `checkd(fail_suw, 2);
        `checkd(fail_wu, 1);
        `checkd(fail_wuw, 2);
        `checkd(pass_seq, 21);
        `checkd(fail_seq, 0);
        `checkd(pass_seqw, 19);
        `checkd(fail_seqw, 1);
        $write("*-* All Finished *-*\n");
        $finish;
      end
      default: ;
    endcase
  end

endmodule
