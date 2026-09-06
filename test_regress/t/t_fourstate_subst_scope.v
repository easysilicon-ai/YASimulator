// DESCRIPTION: Verilator: Four-state temporaries shared across generated functions

// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  bit clk = 0;
  bit rst_n = 0;
  logic [11:0] state [0:3];
  wire [11:0] state_next [0:3];
  logic [11:0] alloc_mask [0:3];
  logic [3:0] input_valid;
  logic [3:0] input_bypass;
  logic [2:0] input_ctrl [0:3];
  logic [3:0] forward_valid;
  logic [6:0] forward_rid [0:3];
  logic [6:0] entry_rid [0:3][0:11];
  wire [11:0] write_enable [0:3];
  wire [11:0] wakeup [0:3];
  int assertion_fails = 0;
  int unsigned cycle = 0;
  longint unsigned checksum = 64'h1234_5678_9abc_def0;

  always #1 clk = ~clk;

  for (genvar bank = 0; bank < 4; ++bank) begin : g_bank
    for (genvar entry = 0; entry < 12; ++entry) begin : g_entry
      assign write_enable[bank][entry]
          = alloc_mask[bank][entry] & input_valid[bank] & ~input_bypass[bank];
      assign wakeup[bank][entry]
          = forward_valid[0] & (entry_rid[bank][entry][1:0] == 2'b00)
            & (forward_rid[0][6:2] == entry_rid[bank][entry][6:2])
            | forward_valid[1] & (entry_rid[bank][entry][1:0] == 2'b01)
                  & (forward_rid[1][6:2] == entry_rid[bank][entry][6:2])
            | forward_valid[2] & (entry_rid[bank][entry][1:0] == 2'b10)
                  & (forward_rid[2][6:2] == entry_rid[bank][entry][6:2])
            | forward_valid[3] & (entry_rid[bank][entry][1:0] == 2'b11)
                  & (forward_rid[3][6:2] == entry_rid[bank][entry][6:2]);
      assign state_next[bank][entry]
          = write_enable[bank][entry]
                ? (~input_ctrl[bank][2] | wakeup[bank][entry])
                : state[bank][entry] & wakeup[bank][entry] ? 1'b1
                                                          : state[bank][entry];

      a_no_overlap:
      assert property (@(posedge clk) disable iff (!rst_n)
                       write_enable[bank][entry] |-> ~state[bank][entry]);
      else assertion_fails++;
    end

    always_ff @(posedge clk or negedge rst_n) begin
      if (!rst_n) state[bank] <= '0;
      else state[bank] <= state_next[bank];
    end
  end

  always @(negedge clk) begin
    cycle <= cycle + 1;
    input_valid <= {cycle[0], cycle[3], cycle[1], cycle[2]};
    input_bypass <= {cycle[5], cycle[2], cycle[4], cycle[1]};
    forward_valid <= {cycle[4], cycle[0], cycle[3], cycle[1]};
    for (int bank = 0; bank < 4; ++bank) begin
      alloc_mask[bank] <= (12'h149 << bank) ^ cycle[11:0];
      input_ctrl[bank] <= cycle[bank +: 3];
      forward_rid[bank] <= {cycle[4:0], bank[1:0]};
      for (int entry = 0; entry < 12; ++entry) begin
        entry_rid[bank][entry] <= cycle[6:0] ^ 7'(entry * 5 + bank * 11);
      end
    end
  end

  always @(posedge clk) begin
    if (rst_n) begin
      checksum <= {checksum[62:0], checksum[63] ^ checksum[60]}
                  ^ {16'h0, state_next[0], state_next[1], state_next[2], state_next[3]};
    end
  end

  initial begin
    #4;
    rst_n = 1;
    repeat (256) @(negedge clk);
    if (checksum != 64'h4aee_a9ae_d5a7_afe9) begin
      $write("%%Error: checksum=%016x\n", checksum);
      $stop;
    end
    if (assertion_fails != 737) begin
      $write("%%Error: assertion_fails=%0d\n", assertion_fails);
      $stop;
    end
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
