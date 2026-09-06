// DESCRIPTION: Verilator: multiclock ranged antecedent endpoint multiplicity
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
  bit start = 0;
  bit antecedent_endpoint = 0;
  bit consequent = 0;
  bit same_clock_consequent = 0;
  bit next_clock_consequent = 0;
  int hits = 0;
  int unbounded_passes = 0;
  int unbounded_failures = 0;
  int unbounded_covers = 0;
  int unbounded_next_passes = 0;
  int unbounded_next_failures = 0;
  int unbounded_next_covers = 0;
  time hit_time = 0;

  // Both legal antecedent endpoints must start independent consequents. They complete
  // together on the first destination-clock tick rather than being OR-reduced to one match.
  c_range_antecedent: cover property (@(posedge clk0)
                                      start ##[1:2] antecedent_endpoint |->
                                      @(posedge clk1) consequent) begin
    hits++;
    hit_time = $time;
  end

  // One start remains active forever. Its first endpoint passes and its second endpoint fails;
  // the two outcomes must not collapse into one NFA terminal bit.
  a_unbounded_antecedent: assert property (@(posedge clk0)
                                           start ##[1:$] antecedent_endpoint |->
                                           same_clock_consequent)
    unbounded_passes++;
  else unbounded_failures++;

  c_unbounded_antecedent: cover property (@(posedge clk0)
                                          start ##[1:$] antecedent_endpoint |->
                                          same_clock_consequent)
    unbounded_covers++;

  a_unbounded_next_antecedent: assert property (@(posedge clk0)
                                                start ##[1:$] antecedent_endpoint |=>
                                                next_clock_consequent)
    unbounded_next_passes++;
  else unbounded_next_failures++;

  c_unbounded_next_antecedent: cover property (@(posedge clk0)
                                               start ##[1:$] antecedent_endpoint |=>
                                               next_clock_consequent)
    unbounded_next_covers++;

  initial begin
    $assertvacuousoff;
    #1 start = 1;
    #1 clk0 = 1;
    #1 clk0 = 0;
    start = 0;
    antecedent_endpoint = 1;
    same_clock_consequent = 1;
    #1 clk0 = 1;
    #1 clk0 = 0;
    same_clock_consequent = 0;
    next_clock_consequent = 1;
    #1 clk0 = 1;
    #1 clk0 = 0;
    next_clock_consequent = 0;
    antecedent_endpoint = 0;
    consequent = 1;
    #1 begin
      clk0 = 1;
      clk1 = 1;
    end
    #1 clk1 = 0;
    clk0 = 0;
    consequent = 0;
    #1;
    `checkd(hits, 2);
    `checkd(hit_time, 8);
    `checkd(unbounded_failures, 1);
    `checkd(unbounded_covers, 1);
    `checkd(unbounded_passes, 1);
    `checkd(unbounded_next_passes, 1);
    `checkd(unbounded_next_covers, 1);
    `checkd(unbounded_next_failures, 1);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
