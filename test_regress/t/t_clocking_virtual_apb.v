// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

interface apb_if(input logic pclk);
   wire [31:0] paddr;
   wire        psel;
   wire        penable;
   wire [31:0] prdata;

   clocking master_cb @(posedge pclk);
      default input #1step output #0;
      output paddr, psel, penable;
      input prdata;
   endclocking
endinterface

class ApbMaster;
   virtual apb_if vif;

   task reset();
      vif.master_cb.paddr <= '0;
      vif.master_cb.psel <= 1'b0;
      vif.master_cb.penable <= 1'b0;
   endtask

   task read(input logic [31:0] addr, output logic [31:0] data);
      vif.master_cb.paddr <= addr;
      vif.master_cb.psel <= 1'b1;
      @(vif.master_cb);
      vif.master_cb.penable <= 1'b1;
      @(vif.master_cb);
      data = vif.master_cb.prdata;
      vif.master_cb.psel <= 1'b0;
      vif.master_cb.penable <= 1'b0;
   endtask
endclass

// Accessing clockvars only through a typedef of a virtual interface must
// still keep the clocking block's sampling process alive
interface apb2_if(input logic pclk);
   wire [31:0] paddr;
   wire        psel;
   wire        penable;
   wire [31:0] prdata;

   clocking master_cb @(posedge pclk);
      default input #1step output #0;
      output paddr, psel, penable;
      input prdata;
   endclocking
endinterface

typedef virtual apb2_if apb_vif_t;

class ApbMasterTypedef;
   apb_vif_t vif;

   task read(input logic [31:0] addr, output logic [31:0] data);
      vif.master_cb.paddr <= addr;
      vif.master_cb.psel <= 1'b1;
      @(vif.master_cb);
      vif.master_cb.penable <= 1'b1;
      @(vif.master_cb);
      data = vif.master_cb.prdata;
      vif.master_cb.psel <= 1'b0;
      vif.master_cb.penable <= 1'b0;
   endtask
endclass

module ApbSlave(apb_if apb);
   logic [31:0] read_data = '0;
   int          transfer_phase = 0;

   assign apb.prdata = (apb.psel && apb.penable) ? read_data : 'z;

   always @(posedge apb.pclk) begin
      if (apb.psel && !apb.penable) begin
         if (transfer_phase != 0) $stop;
         transfer_phase = 1;
         read_data <= 32'h03;
      end else if (apb.psel && apb.penable) begin
         if (transfer_phase != 1) $stop;
         transfer_phase = 2;
      end
   end
endmodule

module ApbSlave2(apb2_if apb);
   logic [31:0] read_data = '0;

   assign apb.prdata = (apb.psel && apb.penable) ? read_data : 'z;

   always @(posedge apb.pclk) begin
      if (apb.psel && !apb.penable) begin
         read_data <= 32'h05;
      end
   end
endmodule

program ApbTest(apb_if apb);
   initial begin
      ApbMaster master;
      logic [31:0] data;
      master = new;
      master.vif = apb;
      #10;
      master.reset();
      #100;
      master.read(32'h0, data);
      if (data !== 32'h03) $stop;
      $display("*-* All Finished *-*");
      $finish;
   end
endprogram

program ApbTestTypedef(apb2_if apb);
   initial begin
      ApbMasterTypedef master;
      logic [31:0] data;
      master = new;
      master.vif = apb;
      #10;
      master.read(32'h0, data);
      if (data !== 32'h05) $stop;
      $display("*-* All Finished *-*");
      $finish;
   end
endprogram

module t;
   logic clk = 1'b0;
   apb_if apb[2](clk);
   apb2_if apb2(clk);
   ApbSlave slave(apb[1]);
   ApbTest test_program(apb[1]);
   ApbSlave2 slave2(apb2);
   ApbTestTypedef test_program2(apb2);

   always #10 clk = ~clk;

   initial begin
      #1000;
      $stop;
   end
endmodule
