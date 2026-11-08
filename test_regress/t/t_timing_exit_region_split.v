// DESCRIPTION: Verilator: Bound functions with repeated non-local exits
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

`timescale 1ns/1ps
// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d: got=%0d exp=%0d\n", `__FILE__, `__LINE__, (gotv), (expv)); `stop; end while (0)
`define checkh(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d: got=%p exp=%p\n", `__FILE__, `__LINE__, (gotv), (expv)); `stop; end while (0)
`define field(N) \
  if (selector >= (N)) begin \
    int step = (N) + 1; \
    sum += step; \
    ++seen; \
    bits = {bits[5:0], bits[6]}; \
    if (selector == (N)) return sum; \
    sum ^= selector << 1; \
    text = {text, "x"}; \
  end
`define disabled_field(N) \
  if (selector >= (N)) begin \
    sum += (N) + 1; \
    ++seen; \
    if (selector == (N)) disable fields_scope; \
    sum ^= selector << 1; \
  end
`define loop_field(N) \
  if (selector >= (N)) begin \
    for (int k = 0; k < 4; ++k) begin \
      if (k == 1 && selector[0]) break; \
      if (k == 2) continue; \
      sum += (N) + k; \
    end \
    if (selector == (N)) return sum; \
  end
`define mixed_field(N) \
  if (selector >= (N)) begin \
    sum += (N) + 1; \
    if (selector == (N)) disable inner_scope; \
    if (selector == ((N) + 64)) disable outer_scope; \
  end
`define delayed_field(N) \
  #1; \
  total += (N) + 1; \
  if (selector == (N)) return
// verilog_format: on

class ExitFields;
  function int fields(int selector, ref int seen, ref string text, ref logic [6:0] bits);
    int sum = 0;
    `field(0);
    `field(1);
    `field(2);
    `field(3);
    `field(4);
    `field(5);
    `field(6);
    `field(7);
    `field(8);
    `field(9);
    `field(10);
    `field(11);
    `field(12);
    `field(13);
    `field(14);
    `field(15);
    `field(16);
    `field(17);
    `field(18);
    `field(19);
    `field(20);
    `field(21);
    `field(22);
    `field(23);
    `field(24);
    `field(25);
    `field(26);
    `field(27);
    `field(28);
    `field(29);
    `field(30);
    `field(31);
    `field(32);
    `field(33);
    `field(34);
    `field(35);
    `field(36);
    `field(37);
    `field(38);
    `field(39);
    `field(40);
    `field(41);
    `field(42);
    `field(43);
    `field(44);
    `field(45);
    `field(46);
    `field(47);
    `field(48);
    `field(49);
    `field(50);
    `field(51);
    `field(52);
    `field(53);
    `field(54);
    `field(55);
    `field(56);
    `field(57);
    `field(58);
    `field(59);
    `field(60);
    `field(61);
    `field(62);
    `field(63);
    return sum;
  endfunction

  function int disabled(int selector, ref int seen);
    int sum = 0;
    begin : fields_scope
      `disabled_field(0);
      `disabled_field(1);
      `disabled_field(2);
      `disabled_field(3);
      `disabled_field(4);
      `disabled_field(5);
      `disabled_field(6);
      `disabled_field(7);
      `disabled_field(8);
      `disabled_field(9);
      `disabled_field(10);
      `disabled_field(11);
      `disabled_field(12);
      `disabled_field(13);
      `disabled_field(14);
      `disabled_field(15);
      `disabled_field(16);
      `disabled_field(17);
      `disabled_field(18);
      `disabled_field(19);
      `disabled_field(20);
      `disabled_field(21);
      `disabled_field(22);
      `disabled_field(23);
      `disabled_field(24);
      `disabled_field(25);
      `disabled_field(26);
      `disabled_field(27);
      `disabled_field(28);
      `disabled_field(29);
      `disabled_field(30);
      `disabled_field(31);
      `disabled_field(32);
      `disabled_field(33);
      `disabled_field(34);
      `disabled_field(35);
      `disabled_field(36);
      `disabled_field(37);
      `disabled_field(38);
      `disabled_field(39);
      `disabled_field(40);
      `disabled_field(41);
      `disabled_field(42);
      `disabled_field(43);
      `disabled_field(44);
      `disabled_field(45);
      `disabled_field(46);
      `disabled_field(47);
      `disabled_field(48);
      `disabled_field(49);
      `disabled_field(50);
      `disabled_field(51);
      `disabled_field(52);
      `disabled_field(53);
      `disabled_field(54);
      `disabled_field(55);
      `disabled_field(56);
      `disabled_field(57);
      `disabled_field(58);
      `disabled_field(59);
      `disabled_field(60);
      `disabled_field(61);
      `disabled_field(62);
      `disabled_field(63);
    end
    return sum + 1000;
  endfunction

  function int loop_fields(int selector);
    int sum = 3;
    `loop_field(0);
    `loop_field(1);
    `loop_field(2);
    `loop_field(3);
    `loop_field(4);
    `loop_field(5);
    `loop_field(6);
    `loop_field(7);
    `loop_field(8);
    `loop_field(9);
    `loop_field(10);
    `loop_field(11);
    `loop_field(12);
    `loop_field(13);
    `loop_field(14);
    `loop_field(15);
    `loop_field(16);
    `loop_field(17);
    `loop_field(18);
    `loop_field(19);
    `loop_field(20);
    `loop_field(21);
    `loop_field(22);
    `loop_field(23);
    `loop_field(24);
    `loop_field(25);
    `loop_field(26);
    `loop_field(27);
    `loop_field(28);
    `loop_field(29);
    `loop_field(30);
    `loop_field(31);
    `loop_field(32);
    `loop_field(33);
    `loop_field(34);
    `loop_field(35);
    `loop_field(36);
    `loop_field(37);
    `loop_field(38);
    `loop_field(39);
    `loop_field(40);
    `loop_field(41);
    `loop_field(42);
    `loop_field(43);
    `loop_field(44);
    `loop_field(45);
    `loop_field(46);
    `loop_field(47);
    `loop_field(48);
    `loop_field(49);
    `loop_field(50);
    `loop_field(51);
    `loop_field(52);
    `loop_field(53);
    `loop_field(54);
    `loop_field(55);
    `loop_field(56);
    `loop_field(57);
    `loop_field(58);
    `loop_field(59);
    `loop_field(60);
    `loop_field(61);
    `loop_field(62);
    `loop_field(63);
    return sum;
  endfunction

  function int mixed(int selector);
    int sum = 0;
    begin : outer_scope
      begin : inner_scope
        `mixed_field(0);
        `mixed_field(1);
        `mixed_field(2);
        `mixed_field(3);
        `mixed_field(4);
        `mixed_field(5);
        `mixed_field(6);
        `mixed_field(7);
        `mixed_field(8);
        `mixed_field(9);
        `mixed_field(10);
        `mixed_field(11);
        `mixed_field(12);
        `mixed_field(13);
        `mixed_field(14);
        `mixed_field(15);
        `mixed_field(16);
        `mixed_field(17);
        `mixed_field(18);
        `mixed_field(19);
        `mixed_field(20);
        `mixed_field(21);
        `mixed_field(22);
        `mixed_field(23);
        `mixed_field(24);
        `mixed_field(25);
        `mixed_field(26);
        `mixed_field(27);
        `mixed_field(28);
        `mixed_field(29);
        `mixed_field(30);
        `mixed_field(31);
        `mixed_field(32);
        `mixed_field(33);
        `mixed_field(34);
        `mixed_field(35);
        `mixed_field(36);
        `mixed_field(37);
        `mixed_field(38);
        `mixed_field(39);
        `mixed_field(40);
        `mixed_field(41);
        `mixed_field(42);
        `mixed_field(43);
        `mixed_field(44);
        `mixed_field(45);
        `mixed_field(46);
        `mixed_field(47);
        `mixed_field(48);
        `mixed_field(49);
        `mixed_field(50);
        `mixed_field(51);
        `mixed_field(52);
        `mixed_field(53);
        `mixed_field(54);
        `mixed_field(55);
        `mixed_field(56);
        `mixed_field(57);
        `mixed_field(58);
        `mixed_field(59);
        `mixed_field(60);
        `mixed_field(61);
        `mixed_field(62);
        `mixed_field(63);
      end
      sum += 1000;
    end
    return sum + 10000;
  endfunction

  task delayed(int selector, output int total);
    total = 0;
    `delayed_field(0);
    `delayed_field(1);
    `delayed_field(2);
    `delayed_field(3);
    `delayed_field(4);
    `delayed_field(5);
    `delayed_field(6);
    `delayed_field(7);
    `delayed_field(8);
    `delayed_field(9);
    `delayed_field(10);
    `delayed_field(11);
    `delayed_field(12);
    `delayed_field(13);
    `delayed_field(14);
    `delayed_field(15);
    `delayed_field(16);
    `delayed_field(17);
    `delayed_field(18);
    `delayed_field(19);
    `delayed_field(20);
    `delayed_field(21);
    `delayed_field(22);
    `delayed_field(23);
    `delayed_field(24);
    `delayed_field(25);
    `delayed_field(26);
    `delayed_field(27);
    `delayed_field(28);
    `delayed_field(29);
    `delayed_field(30);
    `delayed_field(31);
    `delayed_field(32);
    `delayed_field(33);
    `delayed_field(34);
    `delayed_field(35);
    `delayed_field(36);
    `delayed_field(37);
    `delayed_field(38);
    `delayed_field(39);
    `delayed_field(40);
    `delayed_field(41);
    `delayed_field(42);
    `delayed_field(43);
    `delayed_field(44);
    `delayed_field(45);
    `delayed_field(46);
    `delayed_field(47);
    `delayed_field(48);
    `delayed_field(49);
    `delayed_field(50);
    `delayed_field(51);
    `delayed_field(52);
    `delayed_field(53);
    `delayed_field(54);
    `delayed_field(55);
    `delayed_field(56);
    `delayed_field(57);
    `delayed_field(58);
    `delayed_field(59);
    `delayed_field(60);
    `delayed_field(61);
    `delayed_field(62);
    `delayed_field(63);
  endtask
endclass

module t;
  function automatic int module_fields(int selector, ref int seen,
                                       ref string text, ref logic [6:0] bits);
    int sum = 0;
    `field(0);
    `field(1);
    `field(2);
    `field(3);
    `field(4);
    `field(5);
    `field(6);
    `field(7);
    `field(8);
    `field(9);
    `field(10);
    `field(11);
    `field(12);
    `field(13);
    `field(14);
    `field(15);
    `field(16);
    `field(17);
    `field(18);
    `field(19);
    `field(20);
    `field(21);
    `field(22);
    `field(23);
    `field(24);
    `field(25);
    `field(26);
    `field(27);
    `field(28);
    `field(29);
    `field(30);
    `field(31);
    `field(32);
    `field(33);
    `field(34);
    `field(35);
    `field(36);
    `field(37);
    `field(38);
    `field(39);
    `field(40);
    `field(41);
    `field(42);
    `field(43);
    `field(44);
    `field(45);
    `field(46);
    `field(47);
    `field(48);
    `field(49);
    `field(50);
    `field(51);
    `field(52);
    `field(53);
    `field(54);
    `field(55);
    `field(56);
    `field(57);
    `field(58);
    `field(59);
    `field(60);
    `field(61);
    `field(62);
    `field(63);
    return sum;
  endfunction
  ExitFields item;
  initial begin
    int result;
    int seen;
    int disabled_seen;
    int expected;
    int expected_seen;
    int expected_loop;
    int expected_mixed;
    int duration;
    time started;
    string text;
    string expected_text;
    logic [6:0] bits;
    logic [6:0] expected_bits;
    item = new;
    // Exercise every early return and the fallthrough path with different runtime inputs.
    for (int selector = -2; selector < 131; ++selector) begin
      seen = 0;
      disabled_seen = 0;
      text = "";
      expected_text = "";
`ifdef YVS_TEST_FOURSTATE
      bits = 7'bx10z011;
`else
      bits = 7'b1100011;
`endif
      expected_bits = bits;
      expected = 0;
      expected_seen = 0;
      expected_loop = 3;
      for (int n = 0; n < 64 && n <= selector; ++n) begin
        expected += n + 1;
        ++expected_seen;
        expected_bits = {expected_bits[5:0], expected_bits[6]};
        for (int k = 0; k < 4; ++k) begin
          if (k == 1 && selector[0]) break;
          if (k == 2) continue;
          expected_loop += n + k;
        end
        if (n == selector) break;
        expected ^= selector << 1;
        expected_text = {expected_text, "x"};
      end
      result = item.fields(selector, seen, text, bits);
      `checkd(result, expected);
      `checkd(seen, expected_seen);
      `checkh(text, expected_text);
      `checkh(bits, expected_bits);
      seen = 0;
      text = "";
`ifdef YVS_TEST_FOURSTATE
      bits = 7'bx10z011;
`else
      bits = 7'b1100011;
`endif
      result = module_fields(selector, seen, text, bits);
      `checkd(result, expected);
      `checkd(seen, expected_seen);
      `checkh(text, expected_text);
      `checkh(bits, expected_bits);
      `checkd(item.disabled(selector, disabled_seen), expected + 1000);
      `checkd(disabled_seen, expected_seen);
      `checkd(item.loop_fields(selector), expected_loop);
      expected_mixed = 0;
      for (int n = 0; n < 64 && n <= selector; ++n) begin
        expected_mixed += n + 1;
        if (selector == n || selector == n + 64) break;
      end
      if (selector < 64 || selector >= 128) expected_mixed += 1000;
      `checkd(item.mixed(selector), expected_mixed + 10000);
    end
    for (int n = 0; n < 3; ++n) begin
      automatic int selector = n == 0 ? 0 : n == 1 ? 17 : 67;
      duration = selector < 64 ? selector + 1 : 64;
      started = $time;
      item.delayed(selector, result);
      `checkd($time - started, time'(duration));
      `checkd(result, duration * (duration + 1) / 2);
    end
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
