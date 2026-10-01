// DESCRIPTION: Verilator: Stable output groups with high-fanout RTL changes
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkh(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got=%0x exp=%0x (%s !== %s)\n", `__FILE__,`__LINE__, (gotv), (expv), `"gotv`", `"expv`"); `stop; end while(0);
// verilog_format: on

module basic_noinline #(
  parameter int WIDTH = 7
) (
  input logic [WIDTH-1:0] in_data,
`ifdef CHANGE_LAYOUT
  input logic [WIDTH-1:0] tweak,
`endif
  output logic [WIDTH-1:0] out_data
);
  // verilator no_inline_module
  always_comb begin
`ifdef CHANGE_NOINLINE
    out_data = (in_data + WIDTH'(11)) ^ (in_data << 1);
`else
    out_data = (in_data + WIDTH'(3)) ^ (in_data >> 2);
`endif
`ifdef CHANGE_LAYOUT
    out_data ^= tweak;
`endif
  end
endmodule

module basic_inline #(
  parameter int WIDTH = 7
) (
  input logic [WIDTH-1:0] in_data,
  output logic [WIDTH-1:0] out_data
);
  // verilator inline_module
  always_comb begin
`ifdef CHANGE_INLINE
    out_data = (in_data ^ WIDTH'(23)) + (in_data >> 1);
`else
    out_data = (in_data ^ WIDTH'(5)) + (in_data << 2);
`endif
  end
endmodule

module fanout_parent #(
  parameter int ID = 0
) (
  input logic [30:0] in_data,
  output logic [30:0] out_data
);
  // verilator no_inline_module
  logic [6:0] noinline7[6];
  logic [14:0] noinline15[6];
  logic [30:0] noinline31[6];
  logic [6:0] inline7[6];
  logic [14:0] inline15[6];
  logic [30:0] inline31[6];

  for (genvar index = 0; index < 6; ++index) begin : gen_leaves
    basic_noinline #(.WIDTH(7)) noinline_7 (
      .in_data(in_data[6:0] ^ 7'(ID * 9 + index)),
`ifdef CHANGE_LAYOUT
      .tweak(in_data[13:7] ^ 7'(ID + index + 1)),
`endif
      .out_data(noinline7[index])
    );
    basic_noinline #(.WIDTH(15)) noinline_15 (
      .in_data(in_data[14:0] ^ 15'(ID * 17 + index)),
`ifdef CHANGE_LAYOUT
      .tweak(in_data[29:15] ^ 15'(ID + index + 3)),
`endif
      .out_data(noinline15[index])
    );
    basic_noinline #(.WIDTH(31)) noinline_31 (
      .in_data(in_data ^ 31'(ID * 31 + index)),
`ifdef CHANGE_LAYOUT
      .tweak({in_data[14:0], in_data[30:15]} ^ 31'(ID + index + 7)),
`endif
      .out_data(noinline31[index])
    );
    basic_inline #(.WIDTH(7)) inline_7 (
      .in_data(in_data[6:0] ^ 7'(ID * 7 + index)),
      .out_data(inline7[index])
    );
    basic_inline #(.WIDTH(15)) inline_15 (
      .in_data(in_data[14:0] ^ 15'(ID * 13 + index)),
      .out_data(inline15[index])
    );
    basic_inline #(.WIDTH(31)) inline_31 (
      .in_data(in_data ^ 31'(ID * 29 + index)),
      .out_data(inline31[index])
    );
  end

  always_comb begin
    out_data = 31'(ID);
    for (int index = 0; index < 6; ++index) begin
      out_data ^= {{24{1'b0}}, noinline7[index]};
      out_data ^= {{16{1'b0}}, noinline15[index]};
      out_data ^= noinline31[index];
      out_data ^= {{24{1'b0}}, inline7[index]};
      out_data ^= {{16{1'b0}}, inline15[index]};
      out_data ^= inline31[index];
    end
  end
endmodule

module t(clk);
  input clk;
  logic [30:0] stimulus = 31'h135_79bd;
  logic [30:0] parent_result[8];
  logic [30:0] combined_result;
  int cycle = 0;

`ifdef CHANGE_LAYOUT
  localparam int BUILD_VERSION = 3;
`elsif CHANGE_INLINE
  localparam int BUILD_VERSION = 2;
`elsif CHANGE_NOINLINE
  localparam int BUILD_VERSION = 1;
`else
  localparam int BUILD_VERSION = 0;
`endif

  for (genvar parent_index = 0; parent_index < 8; ++parent_index) begin : gen_parents
    fanout_parent #(.ID(parent_index)) parent (
      .in_data(stimulus),
      .out_data(parent_result[parent_index])
    );
  end

  function automatic logic [6:0] ref_noinline7(input logic [6:0] value,
                                                input logic [6:0] tweak);
`ifdef CHANGE_NOINLINE
    ref_noinline7 = (value + 7'(11)) ^ (value << 1);
`else
    ref_noinline7 = (value + 7'(3)) ^ (value >> 2);
`endif
`ifdef CHANGE_LAYOUT
    ref_noinline7 ^= tweak;
`endif
  endfunction

  function automatic logic [14:0] ref_noinline15(input logic [14:0] value,
                                                  input logic [14:0] tweak);
`ifdef CHANGE_NOINLINE
    ref_noinline15 = (value + 15'(11)) ^ (value << 1);
`else
    ref_noinline15 = (value + 15'(3)) ^ (value >> 2);
`endif
`ifdef CHANGE_LAYOUT
    ref_noinline15 ^= tweak;
`endif
  endfunction

  function automatic logic [30:0] ref_noinline31(input logic [30:0] value,
                                                  input logic [30:0] tweak);
`ifdef CHANGE_NOINLINE
    ref_noinline31 = (value + 31'(11)) ^ (value << 1);
`else
    ref_noinline31 = (value + 31'(3)) ^ (value >> 2);
`endif
`ifdef CHANGE_LAYOUT
    ref_noinline31 ^= tweak;
`endif
  endfunction

  function automatic logic [6:0] ref_inline7(input logic [6:0] value);
`ifdef CHANGE_INLINE
    ref_inline7 = (value ^ 7'(23)) + (value >> 1);
`else
    ref_inline7 = (value ^ 7'(5)) + (value << 2);
`endif
  endfunction

  function automatic logic [14:0] ref_inline15(input logic [14:0] value);
`ifdef CHANGE_INLINE
    ref_inline15 = (value ^ 15'(23)) + (value >> 1);
`else
    ref_inline15 = (value ^ 15'(5)) + (value << 2);
`endif
  endfunction

  function automatic logic [30:0] ref_inline31(input logic [30:0] value);
`ifdef CHANGE_INLINE
    ref_inline31 = (value ^ 31'(23)) + (value >> 1);
`else
    ref_inline31 = (value ^ 31'(5)) + (value << 2);
`endif
  endfunction

  function automatic logic [30:0] ref_parent(input logic [30:0] value, input int id);
    logic [30:0] result;
    result = 31'(id);
    for (int index = 0; index < 6; ++index) begin
      result ^= {{24{1'b0}},
                 ref_noinline7(value[6:0] ^ 7'(id * 9 + index),
                               value[13:7] ^ 7'(id + index + 1))};
      result ^= {{16{1'b0}},
                 ref_noinline15(value[14:0] ^ 15'(id * 17 + index),
                                value[29:15] ^ 15'(id + index + 3))};
      result ^= ref_noinline31(value ^ 31'(id * 31 + index),
                               {value[14:0], value[30:15]} ^ 31'(id + index + 7));
      result ^= {{24{1'b0}}, ref_inline7(value[6:0] ^ 7'(id * 7 + index))};
      result ^= {{16{1'b0}}, ref_inline15(value[14:0] ^ 15'(id * 13 + index))};
      result ^= ref_inline31(value ^ 31'(id * 29 + index));
    end
    return result;
  endfunction

  always_comb begin
    combined_result = '0;
    for (int index = 0; index < 8; ++index) combined_result ^= parent_result[index];
  end

  always @(posedge clk) begin
    for (int index = 0; index < 8; ++index) begin
      `checkh(parent_result[index], ref_parent(stimulus, index));
    end
    if (cycle == 19) begin
      $write("BUILD_VERSION=%0d RESULT=%0x\n", BUILD_VERSION, combined_result);
      $write("*-* All Finished *-*\n");
      $finish;
    end
    stimulus <= {stimulus[29:0], stimulus[30] ^ stimulus[27]};
    cycle <= cycle + 1;
  end
endmodule
