// DESCRIPTION: Verilator: Four-state packed-struct field drivers through an output port
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

typedef struct packed {
  logic q;
} field_t;

typedef struct packed {
  field_t first;
  field_t second;
  field_t third;
  logic qe;
} reg2hw_t;

module field_reg (
    input logic clk,
    input logic rst_n,
    input logic write,
    input logic write_data,
    output logic q
);
  always_ff @(posedge clk or negedge rst_n) begin
    if (!rst_n) q <= 1'b0;
    else if (write) q <= write_data;
  end
endmodule

module reg_top (
    input logic clk,
    input logic rst_n,
    input logic write,
    input logic [2:0] write_data,
    output reg2hw_t reg2hw
);
  field_reg u_first (
      .clk,
      .rst_n,
      .write,
      .write_data(write_data[0]),
      .q(reg2hw.first.q)
  );
  field_reg u_second (
      .clk,
      .rst_n,
      .write,
      .write_data(write_data[1]),
      .q(reg2hw.second.q)
  );
  field_reg u_third (
      .clk,
      .rst_n,
      .write,
      .write_data(write_data[2]),
      .q(reg2hw.third.q)
  );
  assign reg2hw.qe = write;
endmodule

module consumer (
    input reg2hw_t reg2hw,
    output logic [3:0] observed
);
  assign observed = {reg2hw.first.q, reg2hw.second.q, reg2hw.third.q, reg2hw.qe};
endmodule

module t;
  logic clk = 1'b0;
  logic rst_n = 1'b0;
  logic write = 1'b0;
  logic [2:0] write_data = 3'b000;
  wire reg2hw_t reg2hw;
  logic [3:0] observed;

  always #1 clk = ~clk;

  reg_top u_reg (.*);
  consumer u_consumer (.*);

  initial begin
    repeat (2) @(posedge clk);
    rst_n <= 1'b1;
    @(posedge clk);
    #1;
    assert (observed === 4'b0000);

    write_data <= 3'b101;
    write <= 1'b1;
    @(posedge clk);
    #1;
    assert (observed === 4'b1011);

    write <= 1'b0;
    @(posedge clk);
    #1;
    assert (observed === 4'b1010);

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
