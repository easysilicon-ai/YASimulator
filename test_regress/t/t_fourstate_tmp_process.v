// DESCRIPTION: Verilator: Independent four-state process temporaries
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t(
  input logic clk0,
  input logic [30:0] a0, b0,
  output logic [30:0] q0,
  input logic clk1,
  input logic [30:0] a1, b1,
  output logic [30:0] q1,
  input logic clk2,
  input logic [30:0] a2, b2,
  output logic [30:0] q2,
  input logic clk3,
  input logic [30:0] a3, b3,
  output logic [30:0] q3,
  input logic clk4,
  input logic [30:0] a4, b4,
  output logic [30:0] q4,
  input logic clk5,
  input logic [30:0] a5, b5,
  output logic [30:0] q5,
  input logic clk6,
  input logic [30:0] a6, b6,
  output logic [30:0] q6,
  input logic clk7,
  input logic [30:0] a7, b7,
  output logic [30:0] q7
);
  always @(posedge clk0)
    q0 = a0[0] ? (b0[1] ? a0 + b0 : a0 - b0)
                   : (b0[2] ? a0 ^ b0 : a0 & b0);
  always @(posedge clk1)
    q1 = a1[0] ? (b1[1] ? a1 + b1 : a1 - b1)
                   : (b1[2] ? a1 ^ b1 : a1 & b1);
  always @(posedge clk2)
    q2 = a2[0] ? (b2[1] ? a2 + b2 : a2 - b2)
                   : (b2[2] ? a2 ^ b2 : a2 & b2);
  always @(posedge clk3)
    q3 = a3[0] ? (b3[1] ? a3 + b3 : a3 - b3)
                   : (b3[2] ? a3 ^ b3 : a3 & b3);
  always @(posedge clk4)
    q4 = a4[0] ? (b4[1] ? a4 + b4 : a4 - b4)
                   : (b4[2] ? a4 ^ b4 : a4 & b4);
  always @(posedge clk5)
    q5 = a5[0] ? (b5[1] ? a5 + b5 : a5 - b5)
                   : (b5[2] ? a5 ^ b5 : a5 & b5);
  always @(posedge clk6)
    q6 = a6[0] ? (b6[1] ? a6 + b6 : a6 - b6)
                   : (b6[2] ? a6 ^ b6 : a6 & b6);
  always @(posedge clk7)
    q7 = a7[0] ? (b7[1] ? a7 + b7 : a7 - b7)
                   : (b7[2] ? a7 ^ b7 : a7 & b7);
endmodule
