// DESCRIPTION: Verilator: Filter and partition explicitly sized coverpoint bins
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkr(gotv,expv) do if ((gotv) != (expv)) begin $write("%%Error: %s:%0d: got=%f exp=%f\n", `__FILE__, `__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

package mubi_values_pkg;
  typedef enum logic [31:0] {
    TrueValue = 32'h9696_9696,
    FalseValue = 32'h6969_6969
  } mubi32_t;
endpackage

class mubi_cov #(parameter int Width = 12,
                 parameter int unsigned ValueTrue = 32'h0000_0696,
                 parameter int unsigned ValueFalse = 32'h0000_0969);
  covergroup mubi_cg with function sample(bit [Width-1:0] value);
    option.per_instance = 1;
    cp: coverpoint value {
      bins true_value = {ValueTrue};
      bins false_value = {ValueFalse};
      bins others[Width] = {[0:{Width{1'b1}}]}
          with (!(item inside {ValueTrue, ValueFalse}));
    }
  endgroup

  function new();
    mubi_cg = new;
  endfunction
endclass

module t;
  bit [2:0] value;
  bit [31:0] wide_value;

  covergroup cg;
    option.per_instance = 1;
    cp: coverpoint value {
      bins true_value = {3};
      bins false_value = {5};
      bins others[2] = {[0:7]} with (!(item inside {3, 5}));
    }
  endgroup

  covergroup filtered_default_cg;
    option.per_instance = 1;
    cp: coverpoint value {
      bins even[] = {[0:7]} with ((item & 1) == 0);
      bins remaining = default;
    }
  endgroup

  covergroup filtered_single_cg;
    option.per_instance = 1;
    cp: coverpoint value {
      bins even = {[0:7]} with ((item & 1) == 0);
      bins remaining = default;
    }
  endgroup

  covergroup wide_cg;
    option.per_instance = 1;
    cp: coverpoint wide_value {
      bins true_value = {32'h9696_9696};
      bins false_value = {32'h6969_6969};
      bins others[32] = {[0:32'hffff_ffff]}
          with (!(item inside {32'h9696_9696, 32'h6969_6969}));
    }
    cp_selector: coverpoint value {
      bins zero = {0};
      bins four = {4};
    }
    cp_cross: cross cp, cp_selector;
  endgroup

  covergroup package_cg;
    option.per_instance = 1;
    cp: coverpoint wide_value {
      bins true_value = {mubi_values_pkg::TrueValue};
      bins false_value = {mubi_values_pkg::FalseValue};
      bins others[32] = {[0:32'hffff_ffff]}
          with (!(item inside {mubi_values_pkg::TrueValue,
                              mubi_values_pkg::FalseValue}));
    }
  endgroup

  initial begin
    cg cov;
    wide_cg wide_cov;
    package_cg package_cov;
    filtered_default_cg filtered_default_cov;
    filtered_single_cg filtered_single_cov;
    mubi_cov #() param_cov;
    cov = new;
    wide_cov = new;
    package_cov = new;
    filtered_default_cov = new;
    filtered_single_cov = new;
    param_cov = new;
    value = 3;
    cov.sample();
    value = 5;
    cov.sample();
    `checkr(cov.get_inst_coverage(), 50.0);
    value = 0;
    cov.sample();
    value = 4;
    cov.sample();
    `checkr(cov.get_inst_coverage(), 100.0);

    value = 0;
    filtered_default_cov.sample();
    filtered_single_cov.sample();
    value = 1;
    filtered_default_cov.sample();
    filtered_single_cov.sample();
    value = 2;
    filtered_default_cov.sample();
    filtered_single_cov.sample();
    value = 3;
    filtered_default_cov.sample();
    filtered_single_cov.sample();
    `checkr(filtered_default_cov.get_inst_coverage(), 50.0);
    `checkr(filtered_single_cov.get_inst_coverage(), 100.0);

    wide_value = 32'h9696_9696;
    wide_cov.sample();
    package_cov.sample();
    wide_value = 32'h6969_6969;
    wide_cov.sample();
    package_cov.sample();
    wide_value = 0;
    wide_cov.sample();
    package_cov.sample();
    wide_value = 32'hffff_ffff;
    wide_cov.sample();
    package_cov.sample();

    param_cov.mubi_cg.sample(12'h696);
    param_cov.mubi_cg.sample(12'h969);
    param_cov.mubi_cg.sample(12'h000);
    param_cov.mubi_cg.sample(12'hfff);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
