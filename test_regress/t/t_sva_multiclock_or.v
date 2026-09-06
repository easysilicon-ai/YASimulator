// DESCRIPTION: Verilator: multiclock sequence-or endpoint multiplicity
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

`define stop $stop
`define checkd(gotv, expv) do if ((gotv) !== (expv)) begin \
  $write("%%Error: %s:%0d: got=%0d exp=%0d\n", \
         `__FILE__, `__LINE__, (gotv), (expv)); \
  `stop; \
end while (0)

module t;
  bit clk0 = 0;
  bit clk1 = 0;
  bit clk2 = 0;
  bit start = 0;
  bit end1 = 0;
  bit end2 = 0;
  int hits = 0;
  time time_sum = 0;
  int followed_hits = 0;
  int followed_fails = 0;
  time followed_time_sum = 0;
  int delayed_hits = 0;
  int delayed_fails = 0;
  time delayed_time_sum = 0;
  int nonoverlap_hits = 0;
  int nonoverlap_fails = 0;
  time nonoverlap_time_sum = 0;

  // A cover sequence consumes every endpoint. The two branches cross to different semantic
  // clocks, so a Boolean OR result would lose one action and its endpoint time.
  c_multiclock_or: cover sequence (@(posedge clk0)
                                   (start ##1 @(posedge clk1) end1)
                                   or (start ##1 @(posedge clk2) end2)) begin
    hits++;
    time_sum += $time;
  end

  // A fixed-linear sequence-or is also an endpoint producer for followed-by. Each branch
  // completes on its destination clock and produces a separate action.
  a_multiclock_or_followed: assert property (@(posedge clk0)
                                             ((start ##1 @(posedge clk1) end1)
                                              or (start ##1 @(posedge clk2) end2)) #-# 1'b1) begin
    followed_hits++;
    followed_time_sum += $time;
  end
  else followed_fails++;

  // A temporal unclocked RHS also inherits the branch endpoint domain.  Its explicit ##1 is
  // therefore equivalent to the #=# constant case below, but exercises clock flow inside the
  // consequence rather than on the followed-by operator itself.
  a_multiclock_or_delayed_rhs: assert property (@(posedge clk0)
                                                ((start ##1 @(posedge clk1) end1)
                                                 or (start ##1 @(posedge clk2) end2)) #-#
                                                (1'b1 ##1 1'b1)) begin
    delayed_hits++;
    delayed_time_sum += $time;
  end
  else delayed_fails++;

  // An unclocked nonoverlapped consequence inherits each branch endpoint's semantic clock.  It
  // therefore completes on the next clk1 and clk2 edge respectively, not on another clk0 edge.
  a_multiclock_or_nonoverlap: assert property (@(posedge clk0)
                                               ((start ##1 @(posedge clk1) end1)
                                                or (start ##1 @(posedge clk2) end2)) #=# 1'b1) begin
    nonoverlap_hits++;
    nonoverlap_time_sum += $time;
  end
  else nonoverlap_fails++;

  initial begin
    #1 start = 1;
    #1 clk0 = 1;
    #1 clk0 = 0;
    start = 0;
    end1 = 1;
    #1 clk1 = 1;
    #1 clk1 = 0;
    end1 = 0;
    #1 clk1 = 1;
    #1 clk1 = 0;
    end2 = 1;
    #1 clk2 = 1;
    #1 clk2 = 0;
    end2 = 0;
    #1 clk2 = 1;
    #1 clk2 = 0;
    #1;
    `checkd(hits, 2);
    `checkd(time_sum, 12);
    `checkd(followed_hits, 2);
    `checkd(followed_fails, 0);
    `checkd(followed_time_sum, 12);
    `checkd(delayed_hits, 2);
    `checkd(delayed_fails, 0);
    `checkd(delayed_time_sum, 16);
    `checkd(nonoverlap_hits, 2);
    `checkd(nonoverlap_fails, 0);
    `checkd(nonoverlap_time_sum, 16);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
