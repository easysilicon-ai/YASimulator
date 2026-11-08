// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkh(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d: got=%p exp=%p\n", `__FILE__, `__LINE__, (gotv), (expv)); `stop; end while (0)
// verilog_format: on

interface sample_if;
  logic [6:0] data = 0;
  bit pulse = 0;
endinterface

interface unused_if;
  logic [6:0] data = 0;
endinterface

class Driver;
  virtual sample_if vif;

  function void drive(logic [6:0] data, bit pulse);
    vif.data = data;
    vif.pulse = pulse;
  endfunction
endclass

module receiver #(parameter int ID = 0) (output bit done, output logic [6:0] observed);
  sample_if intf ();
  virtual sample_if reader = intf;
  int edges = 0;

  assign observed = reader.data;
  always @(posedge intf.pulse) ++edges;

  initial begin
    automatic Driver driver = new;
    driver.vif = intf;
    for (int i = 0; i < 12; ++i) begin
      driver.drive(7'(i + ID * 7), i[0]);
      #1;
      `checkh(observed, 7'(i + ID * 7));
      `checkh(edges, (i + 1) / 2);
    end
`ifdef TEST_FOURSTATE
    driver.drive(7'b1xz01zx, 0);
    #1;
    `checkh(observed, 7'b1xz01zx);
    driver.drive(7'b1xz01zx, 0);
    #1;
    `checkh(observed, 7'b1xz01zx);
    driver.drive(7'b1zx01xz, 0);
    #1;
    `checkh(observed, 7'b1zx01xz);
`endif
    done = 1;
  end
endmodule

module t (output logic [15:0][6:0] observed);
  bit [15:0] done;
  unused_if unused_intf();
  virtual unused_if unused_vif = unused_intf;
  for (genvar i = 0; i < 16; ++i) begin : g
    receiver #(.ID(i)) receiver_inst (.done(done[i]), .observed(observed[i]));
  end

  initial unused_vif.data = 7'h55;

  initial begin
    wait (&done);
    $write("*-* All Finished *-*\n");
    $finish;
  end

  initial begin
    #100;
    `stop;
  end
endmodule
