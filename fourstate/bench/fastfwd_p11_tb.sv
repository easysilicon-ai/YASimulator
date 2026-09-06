// DESCRIPTION: Verilator: Fastfwd representative-design four-state benchmark harness
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

`timescale 1ns/1ps
`include "ff.vh"

module fastfwd_p11_tb;
  bit clk = 0;
  bit rst_n = 0;
  logic lane_pkts_in_vld[`LANE_WIDTH];
  logic [`DATA_WID-1:0] lane_pkts_in_data[`LANE_WIDTH];
  logic [4:0] lane_pkts_in_ctrl[`LANE_WIDTH];
  logic lane_pkts_out_vld[`LANE_WIDTH];
  logic [`DATA_WID-1:0] lane_pkts_out_data[`LANE_WIDTH];
  logic pkt_in_bkpr;

`ifdef FASTFWD_P11_DIAGNOSTIC
  localparam int unsigned CYCLES = 256;
`elsif FASTFWD_P11_CYCLES
  localparam int unsigned CYCLES = `FASTFWD_P11_CYCLES;
`else
  localparam int unsigned CYCLES = 20000;
`endif
  int unsigned output_count = 0;
  int unsigned backpressure_unknown_count = 0;
  int unsigned output_valid_unknown_count = 0;
  int unsigned issq_unknown_count = 0;
  longint unsigned checksum = 64'h6a09_e667_f3bc_c909;
  logic [31:0] stimulus = 32'h243f_6a88;

  ff_core dut (.*);

  always #5 clk = ~clk;

  function automatic logic [31:0] next_stimulus(input logic [31:0] value);
    return {value[30:0], value[31] ^ value[21] ^ value[1] ^ value[0]};
  endfunction

  initial begin
    foreach (lane_pkts_in_vld[lane]) begin
      lane_pkts_in_vld[lane] = 0;
      lane_pkts_in_data[lane] = '0;
      lane_pkts_in_ctrl[lane] = '0;
    end

    repeat (6) @(negedge clk);
    rst_n = 1;

    for (int unsigned cycle = 0; cycle < CYCLES; ++cycle) begin
      @(negedge clk);
      if ($isunknown(pkt_in_bkpr)) ++backpressure_unknown_count;
      foreach (lane_pkts_out_vld[lane]) begin
        if ($isunknown(lane_pkts_out_vld[lane])) ++output_valid_unknown_count;
      end
`ifdef FASTFWD_P11_DIAGNOSTIC
      if ($isunknown({dut.u_ff_issq.issq_vld_nxt[0], dut.u_ff_issq.issq_vld_nxt[1],
                      dut.u_ff_issq.issq_vld_nxt[2], dut.u_ff_issq.issq_vld_nxt[3],
                      dut.u_ff_issq.alloc_ptr_msk_bnk_nxt[0],
                      dut.u_ff_issq.alloc_ptr_msk_bnk_nxt[1],
                      dut.u_ff_issq.alloc_ptr_msk_bnk_nxt[2],
                      dut.u_ff_issq.alloc_ptr_msk_bnk_nxt[3]})) begin
        ++issq_unknown_count;
      end
      if (cycle < 270
          || ($isunknown(pkt_in_bkpr) && backpressure_unknown_count <= 4)
          || (issq_unknown_count != 0 && issq_unknown_count <= 4)) begin
        $display("FASTFWD_DIAG cycle=%0d rst=%b bkpr=%b next=%b issq=%b conflict=%h rid_dec=%h occupied0=%h in_i0=%b accu=%b out=%b", cycle, rst_n,
                 pkt_in_bkpr, dut.pkt_in_bkpr_nxt, dut.issq_bkpr_nxt, dut.rob_conflict,
                 dut.rid_ava_dec, dut.rob_ocpyed_mat[0],
                 {dut.lane_pkts_in_vld_i0[3], dut.lane_pkts_in_vld_i0[2],
                  dut.lane_pkts_in_vld_i0[1], dut.lane_pkts_in_vld_i0[0]},
                 dut.lane_vld_accu[3],
                 {lane_pkts_out_vld[3], lane_pkts_out_vld[2], lane_pkts_out_vld[1],
                  lane_pkts_out_vld[0]});
        begin
          $display("FASTFWD_ISSQ bnk=%b vld0=%h/%h ptr0=%h/%h vld1=%h/%h ptr1=%h/%h vld2=%h/%h ptr2=%h/%h vld3=%h/%h ptr3=%h/%h",
                   dut.u_ff_issq.issq_bkpr_bnk_nxt, dut.u_ff_issq.issq_vld_nxt[0],
                   dut.u_ff_issq.issq_vld[0], dut.u_ff_issq.alloc_ptr_msk_bnk_nxt[0],
                   dut.u_ff_issq.alloc_ptr_msk_bnk[0], dut.u_ff_issq.issq_vld_nxt[1],
                   dut.u_ff_issq.issq_vld[1], dut.u_ff_issq.alloc_ptr_msk_bnk_nxt[1],
                   dut.u_ff_issq.alloc_ptr_msk_bnk[1], dut.u_ff_issq.issq_vld_nxt[2],
                   dut.u_ff_issq.issq_vld[2], dut.u_ff_issq.alloc_ptr_msk_bnk_nxt[2],
                   dut.u_ff_issq.alloc_ptr_msk_bnk[2], dut.u_ff_issq.issq_vld_nxt[3],
                   dut.u_ff_issq.issq_vld[3], dut.u_ff_issq.alloc_ptr_msk_bnk_nxt[3],
                   dut.u_ff_issq.alloc_ptr_msk_bnk[3]);
          $display("FASTFWD_ISSQ0 wren=%h picked=%h rdy=%h pickx=%h picky=%h in_vld=%b bypass=%b",
                   dut.u_ff_issq.issq_wr_en[0], dut.u_ff_issq.picked_bnk_p1[0],
                   dut.u_ff_issq.issq_rdy_pick[0], dut.u_ff_issq.pickx_vld_bnk[0],
                   dut.u_ff_issq.picky_vld_bnk[0], dut.u_ff_issq.pkts_in_vld_bnk[0],
                   dut.u_ff_issq.pkts_in_pick_bypass[0]);
          $display("FASTFWD_ISSQ1 wren=%h picked=%h rdy=%h pickx=%h picky=%h in_vld=%b bypass=%b",
                   dut.u_ff_issq.issq_wr_en[1], dut.u_ff_issq.picked_bnk_p1[1],
                   dut.u_ff_issq.issq_rdy_pick[1], dut.u_ff_issq.pickx_vld_bnk[1],
                   dut.u_ff_issq.picky_vld_bnk[1], dut.u_ff_issq.pkts_in_vld_bnk[1],
                   dut.u_ff_issq.pkts_in_pick_bypass[1]);
          $display("FASTFWD_READY0 next=%h dp_next=%h lat_next=%h dp=%h lat6=%h ctrl6=%b track=%b",
                   dut.u_ff_issq.issq_rdy_pick_nxt[0], dut.u_ff_issq.issq_dp_wkup_nxt[0],
                   dut.u_ff_issq.issq_lat_crd_nxt[0], dut.u_ff_issq.issq_dp_wkup[0],
                   dut.u_ff_issq.issq_lat_dec[0][6], dut.u_ff_issq.issq_ctrl_nxt[0][6],
                   dut.u_ff_issq.out_track_bits_p0[0]);
          $display("FASTFWD_READY1 next=%h vld_next=%h dp_next=%h lat_next=%h dp=%h lat4=%h ctrl4=%b track=%b",
                   dut.u_ff_issq.issq_rdy_pick_nxt[1], dut.u_ff_issq.issq_vld_nxt[1],
                   dut.u_ff_issq.issq_dp_wkup_nxt[1], dut.u_ff_issq.issq_lat_crd_nxt[1],
                   dut.u_ff_issq.issq_dp_wkup[1], dut.u_ff_issq.issq_lat_dec[1][4],
                   dut.u_ff_issq.issq_ctrl_nxt[1][4], dut.u_ff_issq.out_track_bits_p0[1]);
          $display("FASTFWD_WAKE0 feout=%h dprid4=%h fwdv=%b fwdrid=%h/%h/%h/%h ctrl4=%b",
                   dut.u_ff_issq.feout_wkup[0], dut.u_ff_issq.issq_dp_rid[0][4],
                   {dut.u_ff_issq.fwded_pkt_data_vld_fm1[3],
                    dut.u_ff_issq.fwded_pkt_data_vld_fm1[2],
                    dut.u_ff_issq.fwded_pkt_data_vld_fm1[1],
                    dut.u_ff_issq.fwded_pkt_data_vld_fm1[0]},
                   dut.u_ff_issq.fwded_pkt_rid_fm1[0], dut.u_ff_issq.fwded_pkt_rid_fm1[1],
                   dut.u_ff_issq.fwded_pkt_rid_fm1[2], dut.u_ff_issq.fwded_pkt_rid_fm1[3],
                   dut.u_ff_issq.issq_ctrl_nxt[0][4]);
          $display("FASTFWD_WAKE1 feout=%h dprid4=%h fwdv=%b fwdrid=%h/%h/%h/%h ctrl4=%b",
                   dut.u_ff_issq.feout_wkup[1], dut.u_ff_issq.issq_dp_rid[1][4],
                   {dut.u_ff_issq.fwded_pkt_data_vld_fm1[3],
                    dut.u_ff_issq.fwded_pkt_data_vld_fm1[2],
                    dut.u_ff_issq.fwded_pkt_data_vld_fm1[1],
                    dut.u_ff_issq.fwded_pkt_data_vld_fm1[0]},
                   dut.u_ff_issq.fwded_pkt_rid_fm1[0], dut.u_ff_issq.fwded_pkt_rid_fm1[1],
                   dut.u_ff_issq.fwded_pkt_rid_fm1[2], dut.u_ff_issq.fwded_pkt_rid_fm1[3],
                   dut.u_ff_issq.issq_ctrl_nxt[1][4]);
        end
      end
`endif
      if (!pkt_in_bkpr) begin
        foreach (lane_pkts_in_vld[lane]) begin
          stimulus = next_stimulus(stimulus ^ (32'h9e37_79b9 + lane));
          lane_pkts_in_vld[lane]
              = cycle < 64 ? 1'b1 : stimulus[lane + 3] && cycle[1:0] != lane[1:0];
          lane_pkts_in_ctrl[lane]
              = cycle < 64 ? 5'h0 : {stimulus[14:12] & 3'h3, stimulus[9:8]};
          lane_pkts_in_data[lane]
              = {stimulus ^ (32'h1111_1111 * lane), stimulus ^ 32'h89ab_cdef,
                 stimulus ^ cycle, stimulus};
        end
      end

      @(posedge clk);
      #1ps;
      foreach (lane_pkts_out_vld[lane]) begin
        if (lane_pkts_out_vld[lane]) begin
          if ($isunknown(lane_pkts_out_data[lane])) begin
            $error("Known-input Fastfwd run produced X/Z on valid lane %0d", lane);
          end
          ++output_count;
          checksum = {checksum[58:0], checksum[63:59]}
                     ^ lane_pkts_out_data[lane][63:0]
                     ^ lane_pkts_out_data[lane][127:64]
                     ^ (64'(lane) << 56);
        end
      end
    end

    @(negedge clk);
    foreach (lane_pkts_in_vld[lane]) lane_pkts_in_vld[lane] = 0;
    repeat (100) begin
      @(posedge clk);
      #1ps;
      foreach (lane_pkts_out_vld[lane]) begin
        if (lane_pkts_out_vld[lane]) begin
          if ($isunknown(lane_pkts_out_data[lane])) begin
            $error("Known-input Fastfwd drain produced X/Z on valid lane %0d", lane);
          end
          ++output_count;
          checksum = {checksum[58:0], checksum[63:59]}
                     ^ lane_pkts_out_data[lane][63:0]
                     ^ lane_pkts_out_data[lane][127:64]
                     ^ (64'(lane) << 56);
        end
      end
    end

    if (output_count == 0) $error("Fastfwd representative workload produced no output");
    $display("FASTFWD_P11 cycles=%0d outputs=%0d checksum=%016x bkpr_unknown=%0d out_valid_unknown=%0d", CYCLES, output_count, checksum,
             backpressure_unknown_count, output_valid_unknown_count);
    $finish;
  end
endmodule
