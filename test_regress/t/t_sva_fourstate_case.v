// DESCRIPTION: Verilator: Four-state procedural case feeds assertion results
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv, expv) do if ((gotv) !== (expv)) begin \
  $write("%%Error: %s:%0d: got=%0d exp=%0d\n", \
         `__FILE__, `__LINE__, (gotv), (expv)); \
  `stop; \
end while (0)
// verilog_format: on

module t;
  logic [3:0] selector;
  logic [3:0] unique_z_selector = 4'b0101;
  logic [3:0] unique_x_selector = 4'b0101;
  int decoded;
  int decoded_z;
  int decoded_x;
  int decoded_inside;
  int decoded_unique_z;
  int decoded_unique_x;
  int assertion_hits = 0;
  int inside_assertion_hits = 0;

  // Ordinary case uses exact four-state equality. X and Z are distinct values, and the
  // ordinary payload bits underneath an unknown mask must not affect which item matches.
  always_comb begin
    decoded = 99;
    // verilator lint_off CASEWITHX
    unique case (selector)
      4'bx001: decoded = 1;
      4'bz001: decoded = 2;
      4'b0001: decoded = 3;
      4'bx010, 4'bz010: decoded = 4;
      default: decoded = 5;
    endcase
    // verilator lint_on CASEWITHX
  end

  // casez treats Z/? in either operand as wildcards, while X remains an exact value.
  always_comb begin
    decoded_z = 12;
    casez (selector)
      4'bx101: decoded_z = 10;
      4'b0101: decoded_z = 11;
      default: decoded_z = 12;
    endcase
  end

  // casex treats both X and Z in either operand as wildcards.
  always_comb begin
    decoded_x = 22;
    // verilator lint_off CASEX
    casex (selector)
      4'b0101: decoded_x = 20;
      4'b1010: decoded_x = 21;
      default: decoded_x = 22;
    endcase
    // verilator lint_on CASEX
  end

  // case-inside uses asymmetric wildcard matching: X/Z in an item are don't-cares, but an
  // unknown selector bit in a cared position does not match. Ranges use ordinary relational
  // comparisons and therefore also reject an X/Z result.
  always_comb begin
    decoded_inside = 33;
    case (selector) inside
      4'b?001: decoded_inside = 30;
      [4'b0100 : 4'b0111]: decoded_inside = 31;
      4'b10?z: decoded_inside = 32;
      default: decoded_inside = 33;
    endcase
  end

  // The implicit checker generated for unique case must use exactly the same symmetric wildcard
  // semantics as the statement.  In casez, X is not a wildcard; in casex, a Z/X in the selector
  // is a wildcard just as it is in an item.
  always_comb begin
    decoded_unique_z = 42;
    // verilator lint_off CASEWITHX
    unique casez (unique_z_selector)
      4'bx101: decoded_unique_z = 40;
      4'b0101: decoded_unique_z = 41;
    endcase
    // verilator lint_on CASEWITHX
  end

  always_comb begin
    decoded_unique_x = 52;
    // verilator lint_off CASEX
    unique casex (unique_x_selector)
      4'b0101: decoded_unique_x = 50;
      4'b1010: decoded_unique_x = 51;
    endcase
    // verilator lint_on CASEX
  end

  task automatic check_decode(input logic [3:0] value, input int expected);
    selector = value;
    #1;
    `checkd(decoded, expected);
    assert (decoded == expected) assertion_hits++;
    else $error("four-state case result did not reach the assertion");
  endtask

  task automatic check_inside(input logic [3:0] value, input int expected);
    selector = value;
    #1;
    `checkd(decoded_inside, expected);
    assert (decoded_inside == expected) inside_assertion_hits++;
    else $error("four-state case-inside result did not reach the assertion");
  endtask

  initial begin
    check_decode(4'bx001, 1);
    check_decode(4'bz001, 2);
    check_decode(4'b0001, 3);
    check_decode(4'bx010, 4);
    check_decode(4'bz010, 4);
    check_decode(4'b1010, 5);

    selector = 4'bx101;
    #1;
    `checkd(decoded_z, 10);
    `checkd(decoded_x, 20);
    selector = 4'b0101;
    #1;
    `checkd(decoded_z, 11);
    `checkd(decoded_x, 20);
    selector = 4'bz101;
    #1;
    `checkd(decoded_z, 10);
    `checkd(decoded_x, 20);
    selector = 4'bz010;
    #1;
    `checkd(decoded_z, 12);
    `checkd(decoded_x, 21);
    selector = 4'b1111;
    #1;
    `checkd(decoded_z, 12);
    `checkd(decoded_x, 22);

    check_inside(4'bx001, 30);
    check_inside(4'bz001, 30);
    check_inside(4'b0001, 30);
    check_inside(4'b1001, 30);
    check_inside(4'b0101, 31);
    check_inside(4'b10xz, 32);
    check_inside(4'b0x01, 33);
    check_inside(4'b1111, 33);
    #1;
    `checkd(decoded_unique_z, 41);
    `checkd(decoded_unique_x, 50);
    unique_x_selector = 4'bz101;
    #1;
    `checkd(decoded_unique_x, 50);
    `checkd(assertion_hits, 6);
    `checkd(inside_assertion_hits, 8);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
