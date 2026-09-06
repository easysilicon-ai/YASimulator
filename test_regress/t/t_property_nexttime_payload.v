// DESCRIPTION: Verilator: Per-attempt payload in nexttime implication consequences
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t (
    input clk
);
  int cyc = 0;
  int overlap_pass = 0;
  int overlap_fail = 0;
  int zero_pass = 0;
  int zero_fail = 0;
  int nonoverlap_pass = 0;
  int nonoverlap_fail = 0;
  int external_saved = -1;
  int external_pass = 0;
  int external_fail = 0;
  int ordinary_pass = 0;
  int ordinary_fail = 0;
  int disabled_pass = 0;
  int disabled_fail = 0;
  int initialized_pass = 0;
  int initialized_fail = 0;
  int cover_hit = 0;
  bit disable_now = 0;

  // Adjacent roots overlap for two clocks. Each consequence must retain the value captured by
  // its own antecedent rather than reading one module-shared temporary.
  property p_overlap;
    int saved;
    @(posedge clk) ((cyc inside {[1:2]}), saved = cyc) |->
        s_nexttime [2] (cyc == saved + 2);
  endproperty
  a_overlap: assert property (p_overlap) overlap_pass++;
  else overlap_fail++;

  // nexttime[0] evaluates on the antecedent endpoint without an extra assertion-clock wait.
  property p_zero;
    int saved;
    @(posedge clk) ((cyc == 4), saved = cyc) |-> nexttime [0] (cyc == saved);
  endproperty
  a_zero: assert property (p_zero) zero_pass++;
  else zero_fail++;

  // A nonoverlapped implication first advances to the consequent start, then nexttime[1]
  // advances once more.
  property p_nonoverlap;
    int saved;
    @(posedge clk) ((cyc == 6), saved = cyc) |=> s_nexttime [1] (cyc == saved + 2);
  endproperty
  a_nonoverlap: assert property (p_nonoverlap) nonoverlap_pass++;
  else nonoverlap_fail++;

  // Match items may write enclosing storage as well as property-local storage.
  a_external: assert property (@(posedge clk)
      ((cyc == 9), external_saved = cyc) |->
      nexttime [2] (cyc == external_saved + 2))
      external_pass++;
  else external_fail++;

  // A false endpoint rejects the root attempt exactly once.
  property p_ordinary_fail;
    int saved;
    @(posedge clk) ((cyc == 12), saved = cyc) |->
        s_nexttime [2] (cyc != saved + 2);
  endproperty
  a_ordinary_fail: assert property (p_ordinary_fail) ordinary_pass++;
  else ordinary_fail++;

  // A disable pulse between assertion clocks cancels the suspended root without an outcome.
  property p_disabled;
    int saved;
    @(posedge clk) disable iff (disable_now) ((cyc == 15), saved = cyc) |->
        s_nexttime [3] (cyc == saved + 3);
  endproperty
  a_disabled: assert property (p_disabled) disabled_pass++;
  else disabled_fail++;

  // Declaration initializers are evaluated independently for every root attempt.
  property p_initialized;
    int saved = cyc;
    @(posedge clk) (cyc == 19) |-> nexttime [1] (cyc == saved + 1);
  endproperty
  a_initialized: assert property (p_initialized) initialized_pass++;
  else initialized_fail++;

  property p_cover;
    int saved;
    @(posedge clk) ((cyc == 21), saved = cyc) |-> nexttime [2] (cyc == saved + 2);
  endproperty
  c_payload: cover property (p_cover) cover_hit++;

  // Both roots are still waiting when simulation ends. Strong nexttime must deliver two fail
  // actions; weak nexttime must deliver two pass actions. Exact repeated output is checked by
  // the golden file.
  property p_strong_eos;
    int saved;
    @(posedge clk) ((cyc inside {[25:26]}), saved = cyc) |->
        s_nexttime [5] (cyc == saved + 5);
  endproperty
  assert property (p_strong_eos)
    $display("STRONG_EOS_PASS_BAD");
  else $display("STRONG_EOS_FAIL");

  property p_weak_eos;
    int saved;
    @(posedge clk) ((cyc inside {[25:26]}), saved = cyc) |->
        nexttime [5] (cyc == saved + 5);
  endproperty
  assert property (p_weak_eos)
    $display("WEAK_EOS_PASS");
  else $display("WEAK_EOS_FAIL_BAD");

  initial $assertvacuousoff;

  always @(posedge clk) cyc <= cyc + 1;

  always @(negedge clk) begin
    if (cyc == 16) disable_now = 1;
    if (cyc == 17) disable_now = 0;
    if (cyc == 25) begin
      if (overlap_pass != 2 || overlap_fail != 0 || zero_pass != 1 || zero_fail != 0
          || nonoverlap_pass != 1 || nonoverlap_fail != 0 || external_saved != 9
          || external_pass != 1 || external_fail != 0 || ordinary_pass != 0
          || ordinary_fail != 1 || disabled_pass != 0 || disabled_fail != 0
          || initialized_pass != 1 || initialized_fail != 0 || cover_hit != 1) begin
        $write("%%Error: overlap=%0d/%0d zero=%0d/%0d nonoverlap=%0d/%0d external=%0d/%0d/%0d ordinary=%0d/%0d disabled=%0d/%0d initialized=%0d/%0d cover=%0d\n",
               overlap_pass, overlap_fail, zero_pass, zero_fail, nonoverlap_pass,
               nonoverlap_fail, external_saved, external_pass, external_fail, ordinary_pass,
               ordinary_fail, disabled_pass, disabled_fail, initialized_pass, initialized_fail,
               cover_hit);
        $stop;
      end
    end
    if (cyc == 27) begin
      $display("*-* All Finished *-*");
      $finish;
    end
  end
endmodule
