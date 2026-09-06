// DESCRIPTION: Verilator: Abort controls around process-backed finite repetitions
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got=%0d exp=%0d\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

module t;
  bit clk = 0;

  bit sa_enable = 0;
  bit sa_start = 0;
  bit sa_abort = 0;
  int sa_pass = 0;
  int sa_fail = 0;

  bit sr_enable = 0;
  bit sr_start = 0;
  bit sr_abort = 0;
  int sr_pass = 0;
  int sr_fail = 0;

  bit aa_enable = 0;
  bit aa_start = 0;
  bit aa_abort = 0;
  int aa_pass = 0;
  int aa_fail = 0;
  int aa_sync_pass = 0;
  int aa_sync_fail = 0;

  bit ar_enable = 0;
  bit ar_start = 0;
  bit ar_abort = 0;
  int ar_pass = 0;
  int ar_fail = 0;

  bit na_enable = 0;
  bit na_start = 0;
  bit na_abort = 0;
  int na_pass = 0;
  int na_fail = 0;

  bit ns_enable = 0;
  bit ns_start = 0;
  bit ns_abort = 0;
  int ns_pass = 0;
  int ns_fail = 0;

  bit dis_enable = 0;
  bit dis_start = 0;
  bit dis_abort = 0;
  int dis_pass = 0;
  int dis_fail = 0;

  bit vac_enable = 0;
  bit vac_abort = 0;
  int vac_accept_pass = 0;
  int vac_accept_fail = 0;
  int vac_reject_pass = 0;
  int vac_reject_fail = 0;
  int vac_not_pass = 0;
  int vac_not_fail = 0;

  always #5 clk = !clk;

  initial $assertvacuousoff;

  // The body rejects on the first delayed endpoint.  A synchronous accept sampled on that
  // endpoint must win.  The forced success is vacuous, so $assertvacuousoff suppresses its pass
  // action.
  a_sync_accept: assert property (@(posedge clk) disable iff (!sa_enable)
                                  sync_accept_on (sa_abort)
                                  (sa_start |-> ((1'b1 ##1 1'b0) [*2])))
    sa_pass++;
  else
    sa_fail++;

  // The repeated body completes successfully on the same clock that the synchronous reject is
  // sampled.  The reject must win regardless of coroutine scheduling order.  That clock also
  // starts a fresh assertion attempt, so reject_on produces one failure for the old pending
  // attempt and one for the new attempt.
  a_sync_reject: assert property (@(posedge clk) disable iff (!sr_enable)
                                  sync_reject_on (sr_abort)
                                  (sr_start |-> ((1'b1 ##1 1'b1) [*2])))
    sr_pass++;
  else
    sr_fail++;

  // The async and sync forms share the same stimulus.  accept_on must resolve between clocks;
  // sync_accept_on must remain pending until the next assertion clock.
  a_async_accept: assert property (@(posedge clk) disable iff (!aa_enable)
                                   accept_on (aa_abort)
                                   (aa_start |-> ((1'b1 ##1 1'b0) [*2])))
    aa_pass++;
  else
    aa_fail++;

  a_sync_accept_compare: assert property (@(posedge clk) disable iff (!aa_enable)
                                          sync_accept_on (aa_abort)
                                          (aa_start |-> ((1'b1 ##1 1'b0) [*2])))
    aa_sync_pass++;
  else
    aa_sync_fail++;

  // An asynchronous reject also resolves between clocks and suppresses the body's later pass.
  a_async_reject: assert property (@(posedge clk) disable iff (!ar_enable)
                                   reject_on (ar_abort)
                                   (ar_start |-> ((1'b1 ##1 1'b1) [*2])))
    ar_pass++;
  else
    ar_fail++;

  // Abort operators in an implication consequent affect only attempts whose antecedent matched.
  // This is the placement used by the IEEE retry/stop example in 16.12.14.
  a_nested_async_accept: assert property (@(posedge clk) disable iff (!na_enable)
                                          na_start |-> accept_on (na_abort)
                                              ((1'b1 ##1 1'b0) [*2]))
    na_pass++;
  else
    na_fail++;

  a_nested_sync_reject: assert property (@(posedge clk) disable iff (!ns_enable)
                                         ns_start |-> sync_reject_on (ns_abort)
                                             ((1'b1 ##1 1'b1) [*2]))
    ns_pass++;
  else
    ns_fail++;

  // disable iff must cancel both sides of the abort race.  Raising the abort condition after
  // cancellation must not resurrect an outcome.
  a_disabled: assert property (@(posedge clk) disable iff (!dis_enable)
                               accept_on (dis_abort)
                               (dis_start |-> ((1'b1 ##2 1'b1) [*2])))
    dis_pass++;
  else
    dis_fail++;

  // The static-NFA path must use the same abort vacuity classification as the process path.
  // Accepting a vacuous implication stays vacuous; rejecting it is an ordinary failure.
  a_vacuous_accept: assert property (@(posedge clk) disable iff (!vac_enable)
                                     sync_accept_on (vac_abort) (1'b0 |-> 1'b0))
    vac_accept_pass++;
  else
    vac_accept_fail++;

  a_vacuous_reject: assert property (@(posedge clk) disable iff (!vac_enable)
                                     sync_reject_on (vac_abort) (1'b0 |-> 1'b0))
    vac_reject_pass++;
  else
    vac_reject_fail++;

  a_vacuous_not: assert property (@(posedge clk) disable iff (!vac_enable)
                                  not(sync_reject_on (vac_abort) (1'b0 |-> 1'b0)))
    vac_not_pass++;
  else
    vac_not_fail++;

  initial begin
    // A false antecedent remains vacuous under accept_on, but reject_on forces failure.
    @(negedge clk);
    vac_enable = 1;
    vac_abort = 1;
    @(posedge clk);
    #1;
    `checkd(vac_accept_pass, 0);
    `checkd(vac_accept_fail, 0);
    `checkd(vac_reject_pass, 0);
    `checkd(vac_reject_fail, 1);
    `checkd(vac_not_pass, 0);
    `checkd(vac_not_fail, 0);
    vac_enable = 0;
    vac_abort = 0;

    // Synchronous accept coincident with a rejecting body endpoint.
    @(negedge clk);
    sa_enable = 1;
    sa_start = 1;
    @(posedge clk);
    #1 sa_start = 0;
    #2 sa_abort = 1;
    @(posedge clk);
    #1;
    `checkd(sa_pass, 0);
    `checkd(sa_fail, 0);
    sa_enable = 0;
    sa_abort = 0;

    // Synchronous reject coincident with the successful final endpoint of two repetitions.
    @(negedge clk);
    sr_enable = 1;
    sr_start = 1;
    @(posedge clk);
    #1 sr_start = 0;
    repeat (2) @(posedge clk);
    #1 sr_abort = 1;
    @(posedge clk);
    #1;
    `checkd(sr_pass, 0);
    `checkd(sr_fail, 2);
    sr_enable = 0;
    sr_abort = 0;

    // Async accept must publish before the next clock; the sync form must not.
    @(negedge clk);
    aa_enable = 1;
    aa_start = 1;
    @(posedge clk);
    #1 aa_start = 0;
    #1 aa_abort = 1;
    #1;
    `checkd(aa_pass, 0);
    `checkd(aa_fail, 0);
    `checkd(aa_sync_pass, 0);
    `checkd(aa_sync_fail, 0);
    @(posedge clk);
    #1;
    `checkd(aa_pass, 0);
    `checkd(aa_fail, 0);
    `checkd(aa_sync_pass, 0);
    `checkd(aa_sync_fail, 0);
    aa_enable = 0;
    aa_abort = 0;

    // Async reject must likewise publish before the next clock.
    @(negedge clk);
    ar_enable = 1;
    ar_start = 1;
    @(posedge clk);
    #1 ar_start = 0;
    #1 ar_abort = 1;
    #1;
    `checkd(ar_pass, 0);
    `checkd(ar_fail, 1);
    // Drop the condition before another assertion clock.  Otherwise reject_on correctly rejects
    // the fresh attempt that starts on that clock as well, obscuring the resurrection check.
    ar_abort = 0;
    @(posedge clk);
    #1;
    `checkd(ar_pass, 0);
    `checkd(ar_fail, 1);
    ar_enable = 0;

    // A nested asynchronous accept resolves the matched consequent between clocks.  Fresh
    // false-antecedent attempts never enter the abort scope.
    @(negedge clk);
    na_enable = 1;
    na_start = 1;
    @(posedge clk);
    #1 na_start = 0;
    #1 na_abort = 1;
    #1;
    `checkd(na_pass, 0);
    `checkd(na_fail, 0);
    na_abort = 0;
    na_enable = 0;

    // The synchronous reject wins over the successful final repetition endpoint, but does not
    // reject the unrelated false-antecedent attempt that starts on the same clock.
    @(negedge clk);
    ns_enable = 1;
    ns_start = 1;
    @(posedge clk);
    #1 ns_start = 0;
    repeat (2) @(posedge clk);
    #1 ns_abort = 1;
    @(posedge clk);
    #1;
    `checkd(ns_pass, 0);
    `checkd(ns_fail, 1);
    ns_enable = 0;
    ns_abort = 0;

    // Cancel a pending attempt between clocks, then prove neither abort nor normal completion
    // can publish an outcome.
    @(negedge clk);
    dis_enable = 1;
    dis_start = 1;
    @(posedge clk);
    #1 dis_start = 0;
    #1 dis_enable = 0;
    #1 dis_abort = 1;
    repeat (6) @(posedge clk);
    #1;
    `checkd(dis_pass, 0);
    `checkd(dis_fail, 0);

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
