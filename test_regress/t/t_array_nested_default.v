// DESCRIPTION: Verilator: Nested fixed-array reads project typed invalid-index defaults
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkh(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d: got=%p exp=%p\n", `__FILE__, `__LINE__, (gotv), (expv)); `stop; end while (0);
// verilog_format: on

`timescale 1ns/1ps
class NestedBox;
  int value;
  function new(int data); value = data; endfunction
endclass
module t;
  typedef struct { int tag = 7; bit valid; } record_t;
  typedef int row_t[3];
  int matrix[2][3];
  int cube[2][3][2];
  int shifted[3:1][-2:1];
  real scales[2][3];
  string texts[2][3];
  NestedBox boxes[2][3];
  record_t records[2][3];
  logic [6:0] words[2][3];
  logic signed [31:0] outer_index;
  logic signed [31:0] inner_index;
  int selected;
  int outer_calls = 0;
  int inner_calls = 0;
  row_t selected_row;
  always_comb selected = matrix[outer_index][inner_index];

  function automatic int next_outer();
    outer_calls++;
    return outer_index;
  endfunction
  function automatic int next_inner();
    inner_calls++;
    return inner_index;
  endfunction

  initial begin
    foreach (matrix[i,j]) begin
      matrix[i][j] = 10*i+j+1;
      scales[i][j] = real'(10*i+j+1)/2.0;
      texts[i][j] = $sformatf("cell%0d%0d", i, j);
      boxes[i][j] = new(10*i+j+1);
      records[i][j] = '{10*i+j+11, 1'b1};
      words[i][j] = 7'(10*i+j+1);
    end
    foreach (cube[i,j,k]) cube[i][j][k] = 100*i+10*j+k+1;
    foreach (shifted[i,j]) shifted[i][j] = 100*i+j;
    for (int i = -1; i < 4; ++i) begin
      for (int j = -1; j < 5; ++j) begin
        bit valid_index;
        int expected_value;
        int call_value;
        int before_outer;
        int before_inner;
        valid_index = i >= 0 && i < 2 && j >= 0 && j < 3;
        expected_value = valid_index ? 10*i+j+1 : 0;
        outer_index=i; inner_index=j;
        #1;
        `checkh(selected, expected_value);
        before_outer=outer_calls; before_inner=inner_calls;
        call_value=matrix[next_outer()][next_inner()];
        `checkh(call_value, expected_value);
        `checkh(outer_calls, before_outer+1);
        `checkh(inner_calls, before_inner+1);
        `checkh(scales[outer_index][inner_index] == real'(expected_value)/2.0, 1'b1);
        `checkh(texts[outer_index][inner_index] == (valid_index ? $sformatf("cell%0d%0d",i,j) : ""), 1'b1);
        if (valid_index) begin
          `checkh(boxes[outer_index][inner_index].value, expected_value);
        end else begin
          `checkh(boxes[outer_index][inner_index] == null, 1'b1);
        end
        `checkh(records[outer_index][inner_index].tag, valid_index ? 10*i+j+11 : 7);
        `checkh(records[outer_index][inner_index].valid, valid_index);
        `checkh(cube[outer_index][inner_index][j & 1], valid_index ? 100*i+10*j+(j & 1)+1 : 0);
        `checkh(shifted[outer_index+2][inner_index-1], (i <= 1 && j <= 2) ? 100*(i+2)+j-1 : 0);
        selected_row=matrix[outer_index];
        foreach (selected_row[k]) begin
          `checkh(selected_row[k], (i >= 0 && i < 2) ? 10*i+k+1 : 0);
        end
`ifdef CHECK_XZ
        if (valid_index) begin
          `checkh(words[outer_index][inner_index], 7'(expected_value));
        end else begin
          `checkh(words[outer_index][inner_index], 7'bxxxxxxx);
        end
`endif
      end
    end
`ifdef CHECK_XZ
    outer_index='x;inner_index=1;
    #1;
    `checkh(selected, 0);
    `checkh(words[outer_index][inner_index], 7'bxxxxxxx);
    `checkh(records[outer_index][inner_index].tag, 7);
    `checkh(boxes[outer_index][inner_index] == null, 1'b1);
    outer_index=1;inner_index='z;
    #1;
    `checkh(selected, 0);
    `checkh(words[outer_index][inner_index], 7'bxxxxxxx);
`endif
    $write("*-* All Finished *-*\n");
    $finish;
  end
  initial begin
    #1000;
    `stop;
  end
endmodule
