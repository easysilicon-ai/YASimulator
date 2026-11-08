// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain
// SPDX-FileCopyrightText: 2025 Antmicro
// SPDX-License-Identifier: CC0-1.0

// A plain (non-covergroup) class included to verify it does not interfere with covergroup handling
class PlainClass;
    int x;
endclass

class CoverageState;
  bit test;
endclass

class RefSampleOwner;
  typedef enum logic [1:0] {REF_ZERO, REF_ONE, REF_TWO, REF_THREE} RefSample;
endclass

class Coverage;
  bit start;
  covergroup cg(CoverageState st);
    coverpoint st.test;
    cp_outer_start: coverpoint start;
  endgroup
  CoverageState state;
  function new();
    state = new();
    cg = new(state);
  endfunction
endclass

// Top-level (file-scope) covergroup declared outside any module
covergroup cg_toplevel;
  cp_tl: coverpoint 0;
endgroup

module t;

  int i, j;
  logic clk = 0;
  logic start = 0;
  logic stop = 0;
  logic sample = 0;
  logic get_coverage = 0;
  logic get_inst_coverage = 0;
  logic set_inst_name = 0;

  covergroup cg(int var1, int var2 = 42);
    cp1: coverpoint i { bins lo = {[0:4]}; bins hi = {[5:9]}; }
  endgroup

  // Clocked covergroup with constructor arguments
  covergroup cg_clocked(int lim) @(posedge clk);
    cp_clocked: coverpoint i { bins lo = {[0:4]}; bins hi = {[5:9]}; }
  endgroup

  // 'with function sample' covergroup whose coverpoint references its own sample-argument
  // member.  That reference resolves to a member of the covergroup class itself and so must
  // NOT be mistaken for an unsupported enclosing-class reference (and skipped).
  covergroup cg_samp with function sample(bit [1:0] x);
    cp: coverpoint x { bins b0 = {0}; bins b3 = {3}; }
  endgroup

  // A ref formal is linked before covergroup lowering.  Its coverpoint reference must be
  // retargeted to the generated covergroup member before the raw formal is deleted.
  covergroup cg_samp_ref with function sample(ref RefSampleOwner::RefSample x);
    cp: coverpoint x {
      bins b0 = {RefSampleOwner::REF_ZERO};
      bins b3 = {RefSampleOwner::REF_THREE};
    }
  endgroup

  // Constructor ref formals are in lexical scope while coverage expressions are linked, but
  // generated sample code must reference the persistent covergroup member, not that constructor's
  // temporary function argument.
  covergroup cg_ctor_ref(ref RefSampleOwner::RefSample x);
    cp: coverpoint x {
      bins b0 = {RefSampleOwner::REF_ZERO};
      bins b3 = {RefSampleOwner::REF_THREE};
    }
  endgroup

  // The standard covergroup methods below are synthesized after parsing.  They are members of
  // the covergroup instance API, but must not shadow variables visible at the lexical point of
  // the covergroup declaration when resolving coverage expressions.
  covergroup cg_method_names;
    cp_start: coverpoint start;
    cp_stop: coverpoint stop;
    cp_sample: coverpoint sample;
    cp_get_coverage: coverpoint get_coverage;
    cp_get_inst_coverage: coverpoint get_inst_coverage;
    cp_set_inst_name: coverpoint set_inst_name;
  endgroup

  cg cov1 = new(69, 77);
  cg cov2 = new(69);
  cg_clocked cov_clocked = new(10);
  cg_samp cov_samp = new;
  cg_samp_ref cov_samp_ref = new;
  RefSampleOwner::RefSample ctor_ref_sample = RefSampleOwner::REF_ZERO;
  cg_ctor_ref cov_ctor_ref = new(ctor_ref_sample);
  cg_method_names cov_method_names = new;
  Coverage cov = new;
  PlainClass plain_inst = new;  // Non-covergroup class instance - must not affect covergroup coverage

  function void x();
    real cov_result;
    cov1.set_inst_name("the_inst_name");
    cov1.start();
    cov1.sample();
    cov1.stop();

    cov_result = cov2.get_coverage();
    if (!(cov_result >= 0.0 && cov_result <= 100.0))
      $error("%m: get_coverage() out of range: %f", cov_result);

    cov_result = cov2.get_coverage(i, j);
    if (!(cov_result >= 0.0 && cov_result <= 100.0))
      $error("%m: get_coverage(i,j) return out of range: %f", cov_result);

    cov_result = cov2.get_inst_coverage();
    if (!(cov_result >= 0.0 && cov_result <= 100.0))
      $error("%m: get_inst_coverage() out of range: %f", cov_result);

    cov_result = cov2.get_inst_coverage(i, j);
    if (!(cov_result >= 0.0 && cov_result <= 100.0))
      $error("%m: get_inst_coverage(i,j) return out of range: %f", cov_result);

    cov_result = cg::get_coverage();
    if (!(cov_result >= 0.0 && cov_result <= 100.0))
      $error("%m: cg::get_coverage() out of range: %f", cov_result);

    cov_result = cg::get_coverage(i, j);
    if (!(cov_result >= 0.0 && cov_result <= 100.0))
      $error("%m: cg::get_coverage(i,j) return out of range: %f", cov_result);
  endfunction

  initial begin
    i = 3;
    x();  // samples cov1 with i=3 -> lo bin hit
    clk = 1;  // posedge: samples cov_clocked with i=3 -> lo bin hit
    // Sample-arg coverpoint: the passed value must reach the coverpoint.  Sampling 0 then 3
    // must hit b0 and b3 respectively; if the argument were dropped (member left at its
    // default 0) b3 would never be hit.
    cov_samp.sample(2'd0);
    cov_samp.sample(2'd3);
    begin
      automatic RefSampleOwner::RefSample ref_sample = RefSampleOwner::REF_ZERO;
      cov_samp_ref.sample(ref_sample);
      cov_ctor_ref.sample();
      ref_sample = RefSampleOwner::REF_THREE;
      cov_samp_ref.sample(ref_sample);
    end
    cov_method_names.sample();
    cov.cg.sample();
    $finish;
  end

endmodule
