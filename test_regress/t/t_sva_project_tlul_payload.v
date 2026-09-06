// DESCRIPTION: Verilator: OpenTitan TL-UL sequence-local payload representative tests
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
  typedef struct packed {
    bit pend;
  } pending_t;

  bit clk = 0;
  int cyc = 0;
  int fixed_hits = 0;
  int goto_hits = 0;
  int changed_hits = 0;
  pending_t pend_req[4];

  wire fixed_valid = cyc inside {[1 : 3]};
  wire fixed_ready = cyc inside {1, 2};
  wire [7:0] fixed_value = cyc == 1 ? 8'h11 : 8'h22;

  wire goto_valid = cyc inside {5, 6, 9};
  wire goto_ready = cyc inside {5, 6};
  wire [3:0] goto_source = cyc == 5 ? 4'h5 : 4'h6;

  wire changed_valid = cyc inside {[1 : 6]};
  wire changed_ready = cyc inside {2, 4, 6};
  wire change_reset = cyc == 6;
  wire [7:0] changed_value = cyc == 1 ? 8'h11
      : cyc inside {2, 3, 4} ? 8'h33
      : cyc == 5 ? 8'h44
      : 8'h55;

  always #1 clk = !clk;
  always @(posedge clk) cyc <= cyc + 1;

  // Representative of OpenTitan tlul_assert::b2bReqWithSameAddr_S.  The cycle-1 attempt
  // captures 0x11 and fails against 0x22.  The overlapping cycle-2 attempt keeps its own
  // 0x22 payload and is the sole match at cycle 3.
  sequence fixed_capture;
    bit [7:0] saved;
    (fixed_valid && fixed_ready, saved = fixed_value)
        ##1 fixed_valid && saved == fixed_value;
  endsequence
  cover property (@(posedge clk) fixed_capture) fixed_hits++;

  // Representative of OpenTitan tlul_assert::b2bSameSource_S.  The first valid after the
  // capture is selected by [->1], and ##0 compares the attempt-local payload at that endpoint.
  sequence goto_capture;
    bit [3:0] saved;
    (goto_valid && goto_ready, saved = goto_source) ##1 goto_valid[->1]
        ##0 saved == goto_source;
  endsequence
  cover property (@(posedge clk) goto_capture) goto_hits++;

  // Representative of OpenTitan tlul_assert's macro-generated channel stability
  // covers.  A stalled request whose payload changes on the next sampling tick hits
  // once.  A stable payload does not hit, and disable iff cancels a changed endpoint.
  sequence changed_after_backpressure;
    changed_valid && !changed_ready ##1 changed_valid && $changed(changed_value);
  endsequence
  cover property (@(negedge clk) disable iff (change_reset) changed_after_backpressure)
      changed_hits++;

  // Representative of tlul_assert's generated pending-request final checks.  Only
  // index 2 remains pending, and OpenTitan's standard plusarg suppresses final checks.
  for (genvar ii = 0; ii < 4; ++ii) begin : gen_final_check
    final begin
      a_no_pending: assert (!pend_req[ii].pend
                            || $test$plusargs("disable_assert_final_checks"))
        else $write("TLUL_FINAL_FAIL_%0d\n", ii);
    end
  end

  initial begin
    foreach (pend_req[ii]) pend_req[ii].pend = 0;
    pend_req[2].pend = 1;
    wait (cyc == 12);
    #1;
    `checkd(fixed_hits, 1);
    `checkd(goto_hits, 1);
    `checkd(changed_hits, 1);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
