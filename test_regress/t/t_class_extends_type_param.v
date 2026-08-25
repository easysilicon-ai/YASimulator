// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// A derived class may pass a type parameter inherited from its base class
// as a parameter argument of another parameterized class member.

class t_port #(type REQ = int, type RSP = REQ);
  REQ m_req;
  RSP m_rsp;
endclass

class driver_base #(type REQ = int, type RSP = REQ);
  t_port #(REQ, RSP) p0;
endclass

class my_tx;
  int m_data;
endclass

class my_rsp;
  int m_other;
endclass

class my_driver extends driver_base #(my_tx);
  // REQ (and RSP, defaulting to REQ) are inherited from driver_base #(my_tx)
  t_port #(REQ, RSP) p1;
endclass

class my_driver2 extends driver_base #(my_tx, my_rsp);
  t_port #(REQ, RSP) p1;
endclass

module t;
  initial begin
    my_driver d;
    my_driver2 d2;
    d = new;
    d.p1 = new;
    d.p1.m_req = new;
    d.p1.m_req.m_data = 42;
    d.p1.m_rsp = new;
    d.p1.m_rsp.m_data = 43;
    d2 = new;
    d2.p1 = new;
    d2.p1.m_rsp = new;
    d2.p1.m_rsp.m_other = 44;
    if (d.p1.m_req.m_data != 42) $stop;
    if (d.p1.m_rsp.m_data != 43) $stop;
    if (d2.p1.m_rsp.m_other != 44) $stop;
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
