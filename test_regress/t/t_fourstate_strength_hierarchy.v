// DESCRIPTION: Verilator: Preserve original strengths across module boundaries
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv, expv) do begin \
  automatic int check_got = int'(gotv); \
  if (check_got !== (expv)) begin \
    $write("%%Error: %s:%0d: got=%0d exp=%0d\n", `__FILE__, `__LINE__, check_got, (expv)); \
    `stop; \
  end \
end while (0);
// verilog_format: on

module WeakChild(output wire o);
  assign (weak0, weak1) o = 1'b0;
  assign (weak0, weak1) o = 1'b0;
endmodule

module MixedLeaf(input logic [3:0] data, input bit enable, output wire [3:0] o);
  assign (weak0, weak1) o = 4'b0000;
  assign (supply0, supply1) o = enable ? data : 4'bzzzz;
endmodule

module MixedChild(input logic [3:0] data, input bit enable, output wire [3:0] o);
  MixedLeaf leaf(data, enable, o);
  assign (pull0, pull1) o[2:1] = 2'b01;
endmodule

module SharedLeaf(input logic [3:0] data, output wire [3:0] o);
  assign (weak0, weak1) o = 4'b0000;
  assign (strong0, strong1) o = data;
endmodule

module t;
  wire weak_net;
  wire [3:0] hierarchical, flat;
  wire [3:0] shared_net, shared_flat;
  logic [3:0] data;
  bit enable;
  WeakChild weak_child(weak_net);
  assign (strong0, strong1) weak_net = 1'b1;
  MixedChild mixed_child(data, enable, hierarchical);
  assign (strong0, strong1) hierarchical = 4'b1010;
  assign (strong0, strong1) flat = 4'b1010;
  assign (weak0, weak1) flat = 4'b0000;
  assign (supply0, supply1) flat = enable ? data : 4'bzzzz;
  assign (pull0, pull1) flat[2:1] = 2'b01;
  // Both copies of one module collapse onto the same net and enclosing scope
  // when inlined. Their A/B halves must retain distinct instance identities.
  SharedLeaf shared_first(data, shared_net);
  SharedLeaf shared_second({data[1:0], data[3:2]}, shared_net);
  assign (weak0, weak1) shared_flat = 4'b0000;
  assign (strong0, strong1) shared_flat = data;
  assign (strong0, strong1) shared_flat = {data[1:0], data[3:2]};

  function automatic logic decode(input int d);
    case (d)
      0: return 1'b0;
      1: return 1'b1;
      2: return 1'bx;
      3: return 1'bz;
    endcase
  endfunction

  initial begin
    for (int e = 0; e < 2; ++e) begin
      enable = 1'(e);
      for (int d = 0; d < 256; ++d) begin
        for (int b = 0; b < 4; ++b) data[b] = decode((d >> (2*b)) & 3);
        #1;
        `checkd((weak_net !== 1'b1), 0)
        if (hierarchical !== flat) begin
          $display("enable=%b data=%b hierarchical=%b flat=%b", enable, data, hierarchical, flat);
          `stop;
        end
        for (int b = 0; b < 4; ++b) begin
          logic a_value, b_value, expected_value;
          a_value = data[b];
          b_value = data[(b + 2) % 4];
          if (a_value === 1'bz) expected_value = b_value === 1'bz ? 1'b0 : b_value;
          else if (b_value === 1'bz || a_value === b_value) expected_value = a_value;
          else expected_value = 1'bx;
          `checkd((shared_net[b] !== expected_value), 0)
          `checkd((shared_flat[b] !== expected_value), 0)
          if (!enable || data[b] === 1'bz) begin
            `checkd((hierarchical[b] !== 1'(b & 1)), 0)
          end else `checkd((hierarchical[b] !== data[b]), 0)
        end
      end
    end
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
