// DESCRIPTION: Verilator: Per-attempt property-local payload across throughout sequences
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
  int range_pass = 0;
  int range_fail = 0;
  int rejected_pass = 0;
  int rejected_fail = 0;
  int rejected_items = 0;
  int disabled_pass = 0;
  int disabled_fail = 0;
  int disabled_items = 0;
  int initialized_pass = 0;
  int initialized_fail = 0;
  int external_saved = -1;
  int external_pass = 0;
  int external_fail = 0;
  bit disable_now = 0;

  // Adjacent starts must retain distinct saved/endpoint values while the throughout guard is
  // checked on every tick, including the otherwise empty delay tick.
  property captured_throughout;
    int saved;
    int endpoint;
    @(posedge clk) ((cyc inside {[2:4]}), saved = cyc) |->
        ((cyc <= saved + 2) throughout
         (1'b1 ##1 ((cyc == saved + 1), endpoint = cyc) ##1
          (cyc == endpoint + 1)));
  endproperty

  a_overlap: assert property (captured_throughout) overlap_pass++;
  else overlap_fail++;

  // The lower ranged endpoint rejects, while the upper endpoint retains its private payload
  // and completes the single property attempt.  A rejected alternative is not an assertion
  // failure when another endpoint succeeds.
  property ranged_throughout;
    int saved;
    int endpoint;
    @(posedge clk) ((cyc == 7), saved = cyc) |->
        ((cyc <= saved + 3) throughout
         (1'b1 ##[1:2] ((cyc == saved + 2), endpoint = cyc) ##1
          (cyc == endpoint + 1)));
  endproperty

  a_range: assert property (ranged_throughout) range_pass++;
  else range_fail++;

  // A failing throughout guard suppresses match items at that sampling point and rejects the
  // attempt exactly once.
  property rejected_throughout;
    int saved;
    @(posedge clk) ((cyc == 12), saved = cyc) |->
        ((cyc != saved + 1) throughout
         (1'b1 ##1 (1'b1, rejected_items++) ##1 1'b1));
  endproperty

  a_rejected: assert property (rejected_throughout) rejected_pass++;
  else rejected_fail++;

  // disable iff cancels the suspended attempt before either the match item or an outcome can
  // be published.
  property disabled_throughout;
    int saved;
    @(posedge clk) disable iff (disable_now) ((cyc == 16), saved = cyc) |->
        ((cyc <= saved + 2) throughout
         (1'b1 ##1 (1'b1, disabled_items++) ##1 (cyc == saved + 2)));
  endproperty

  a_disabled: assert property (disabled_throughout) disabled_pass++;
  else disabled_fail++;

  // A property-local declaration initializer also belongs to each attempt.  It must not be
  // demoted to module-shared storage merely because the property has no antecedent match item.
  property initialized_throughout;
    int saved = cyc;
    @(posedge clk) (cyc inside {[19:20]}) |->
        ((cyc <= saved + 2) throughout (1'b1 ##2 (cyc == saved + 2)));
  endproperty

  a_initialized: assert property (initialized_throughout) initialized_pass++;
  else initialized_fail++;

  // Match-item targets need not be property locals.  A direct assertion using live enclosing
  // storage still needs process lowering so the composite operator does not erase the write.
  a_external: assert property (@(posedge clk)
      ((cyc == 24), external_saved = cyc) |->
      ((cyc <= 26) throughout
       (1'b1 ##1 (cyc == external_saved + 1) ##1 (cyc == external_saved + 2))))
      external_pass++;
  else external_fail++;

  initial $assertvacuousoff;

  always @(posedge clk) cyc <= cyc + 1;

  always @(negedge clk) begin
    if (cyc == 17) disable_now = 1;
    if (cyc == 18) disable_now = 0;
    if (cyc == 30) begin
      if (overlap_pass != 3 || overlap_fail != 0 || range_pass != 1 || range_fail != 0
          || rejected_pass != 0 || rejected_fail != 1 || rejected_items != 0
          || disabled_pass != 0 || disabled_fail != 0 || disabled_items != 0
          || initialized_pass != 2 || initialized_fail != 0 || external_saved != 24
          || external_pass != 1 || external_fail != 0) begin
        $write("%%Error: overlap=%0d/%0d range=%0d/%0d rejected=%0d/%0d/%0d disabled=%0d/%0d/%0d initialized=%0d/%0d external=%0d/%0d/%0d\n",
               overlap_pass, overlap_fail, range_pass, range_fail, rejected_pass, rejected_fail,
               rejected_items, disabled_pass, disabled_fail, disabled_items, initialized_pass,
               initialized_fail, external_saved, external_pass, external_fail);
        $stop;
      end
      $write("*-* All Finished *-*\n");
      $finish;
    end
  end
endmodule
