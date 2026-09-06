// DESCRIPTION: Verilator: IEEE 1800 sequence local-formal capture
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

module t (
    input bit clk
);
  int cyc = 0;
  bit gate = 0;
  bit value = 0;
  int hits062 = 0;
  int hits060 = 0;
  int hits070 = 0;
  int hits071 = 0;
  byte history_value = 0;
  bit history_gate = 0;
  bit clk2 = 0;
  int clk2_cyc = 0;
  byte clk2_value = 0;
  bit clk2_gate = 0;
  bit check071 = 0;

  initial forever #2 clk2 = ~clk2;

  // SVA-060: A non-local sequence formal can use its declared default actual.
  sequence seq_sva_060(untyped start, untyped endpoint = 1'b1);
    start ##1 endpoint;
  endsequence
  c_sva_060: cover property (@(posedge clk) seq_sva_060(gate)) hits060++;

  // SVA-062: A local input formal captures the actual at the start of each sequence attempt.
  // The first attempt captures zero and must fail after value changes. On that same endpoint
  // tick, a second overlapping attempt captures one and later passes. Reading the actual anew at
  // the endpoint would incorrectly produce two hits.
  sequence seq_sva_062(local input bit captured, untyped start);
    start ##1 (value == captured);
  endsequence
  c_sva_062: cover property (@(posedge clk) seq_sva_062(value, gate)) hits062++;

  // SVA-070: The gating expression makes ticks count only enabled sampling events.
  c_sva_070: cover property (@(posedge clk)
                            (cyc == 4) && ($past(history_value, 2, history_gate) == 10))
    hits070++;

  // SVA-071: The explicit sampling clock, rather than this property's clock, owns the history.
  c_sva_071: cover property (@(posedge clk)
                            check071
                            && ($past(clk2_value, 2, clk2_gate,
                                      @(posedge clk2)) == 11)) begin
    hits071++;
    check071 = 0;
  end

  always @(posedge clk) cyc <= cyc + 1;
  always @(posedge clk2) clk2_cyc <= clk2_cyc + 1;

  always @(negedge clk2) begin
    case (clk2_cyc)
      1: begin clk2_gate = 1; clk2_value = 11; end
      2: begin clk2_gate = 0; clk2_value = 22; end
      3: begin clk2_gate = 1; clk2_value = 33; end
      4: begin
        clk2_gate = 0;
        clk2_value = 44;
        check071 = 1;
      end
      default: clk2_gate = 0;
    endcase
  end

  always @(negedge clk) begin
    case (cyc)
      1: begin gate = 1; value = 0; history_gate = 1; history_value = 10; end
      2: begin gate = 1; value = 1; history_gate = 0; history_value = 20; end
      3: begin gate = 0; value = 1; history_gate = 1; history_value = 30; end
      4: begin history_gate = 0; history_value = 40; end
      10: begin
        `checkd(hits060, 2);
        `checkd(hits062, 1);
        `checkd(hits070, 1);
        `checkd(hits071, 1);
        $write("*-* All Finished *-*\n");
        $finish;
      end
      default: gate = 0;
    endcase
  end
endmodule
