// DESCRIPTION: Verilator: Order nonblocking assignments across a loop back edge
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 YAS contributors
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkh(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got=%x exp=%x (%s !== %s)\n", `__FILE__,`__LINE__, (gotv), (expv), `"gotv`", `"expv`"); `stop; end while(0);
// verilog_format: on

module t;
  bit clk;
  logic valid = 0;
  logic sampled;
  logic [94:0] data;
  int unsigned cycle = 0;
  int unsigned calls = 0;

  function automatic logic [94:0] next_data(input int unsigned n);
    ++calls;
    return {63'h123456789abcdef, n};
  endfunction

  always #1 clk = ~clk;
  always @(posedge clk) sampled <= valid;

  // A driver clears valid and then immediately starts the next iteration.
  // The send executes last in this time slot, despite appearing first in the loop.
  initial begin
    forever begin
      if (cycle[0]) begin
        valid <= 1'b1;
        data <= next_data(cycle);
      end
      @(posedge clk);
      valid <= 1'b0;
      data <= '0;
      ++cycle;
    end
  end

  // Exercise hierarchical writes inside a fork, including cycles with no update.
  sub a ();
  sub b ();
  initial
  fork
    begin
      for (int unsigned n = 0; n < 10; ++n) begin
        if (n[0]) begin
          a.x <= n;
          b.x <= ~n;
        end
        @(posedge clk);
        if (!n[0]) begin
          a.x <= 0;
          b.x <= 0;
        end
      end
    end
  join

  // The implicit loop of an always block has the same ordering requirement.
  // A partial write must preserve the other bits of the preceding whole write.
  int unsigned step = 0;
  logic [6:0] payload;
  logic [6:0] entries[3];
  logic [15:0] words[2];
  real score;
  always begin
    if (step[0]) begin
      payload[3:0] <= step[3:0];
      entries[1] <= step[6:0];
      words[step[0]][4*step[2:1]+:4] <= step[3:0];
      score <= 1.75;
    end
    @(posedge clk);
    payload <= 7'h50;
    entries[1] <= 7'h50;
    words[~step[0]] <= 16'ha55a;
    score <= 2.25;
    ++step;
  end

  // A single site in an implicit loop can write several indices before suspending.
  bit [2:0] index;
  bit alternate;
  bit [7:0] flags;
  bit [7:0] bytes_q[8];
  always begin
    flags[index] <= alternate ^ index[0];
    bytes_q[index] <= {alternate, 4'b1100, index};
    if (index == 7) begin
      @(posedge clk);
      alternate = !alternate;
    end
    ++index;
  end

  initial begin
    logic [15:0] expected;
    for (int unsigned i = 1; i <= 8; ++i) begin
      @(negedge clk);
      `checkh(sampled, !i[0]);
      `checkh(valid, i[0]);
      `checkh(data, i[0] ? {63'h123456789abcdef, i} : 95'b0);
      `checkh(calls, (i + 1) / 2);
      `checkh(a.x, i[0] ? i : i - 1);
      `checkh(b.x, ~(i[0] ? i : i - 1));
      `checkh(payload, i[0] ? {3'h5, i[3:0]} : 7'h50);
      `checkh(entries[1], i[0] ? i[6:0] : 7'h50);
      expected = 16'ha55a;
      if (i[0]) expected[4*i[2:1]+:4] = i[3:0];
      `checkh(words[i[0]], expected);
      `checkh(score == (i[0] ? 1.75 : 2.25), 1'b1);
      `checkh(flags, i[0] ? 8'h55 : 8'haa);
      for (int j = 0; j < 8; ++j) begin
        `checkh(bytes_q[j], {i[0], 4'b1100, j[2:0]});
      end
    end
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule

module sub;
  int unsigned x;
endmodule
