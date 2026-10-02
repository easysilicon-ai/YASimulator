// DESCRIPTION: Verilator: Four-state display formatting
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  logic [4:0] value;
  logic signed [4:0] signed_value;
  logic scalar_value;
  logic [31:0] word_value;
  logic [64:0] wide_value;
  string actual;
  string expected;

  function automatic logic [4:0] runtime_value();
    if (bit'($urandom_range(0, 0))) return 5'b0z1x0;
    return 5'b1x0z1;
  endfunction

  task automatic check(input string tag, input string got, input string exp);
    if (got != exp) $fatal(1, "%s: got='%s' exp='%s'", tag, got, exp);
  endtask

  initial begin
    value = runtime_value();
    check("binary", $sformatf("%b", value), "1x0z1");
    check("hex", $sformatf("%h", value), "1X");
    check("octal", $sformatf("%o", value), "XZ");
    check("decimal", $sformatf("%0d", value), "X");
    check("pattern", $sformatf("%p", value), "X");
    check("strength", $sformatf("%v", value), "St1 StX St0 StZ St1 ");

    value = 5'bzzzzz;
    check("all-z binary", $sformatf("%b", value), "zzzzz");
    check("all-z hex", $sformatf("%h", value), "zz");
    check("all-z decimal", $sformatf("%0d", value), "z");

    signed_value = 5'sb1x001;
    check("signed unknown", $sformatf("%0d", signed_value), "X");
    signed_value = -5'sd3;
    check("signed known", $sformatf("%0d", signed_value), "-3");

    // Leave a nonzero second word in the allocator slot reused by the following scalar format.
    // This makes an out-of-bounds 64-bit read of a one-word four-state value deterministic.
    wide_value = {1'bx, 31'b0, 1'b1, 31'b0, 1'bz};
    actual = $sformatf("%0b", wide_value);
    expected = "x";
    repeat (31) expected = {expected, "0"};
    expected = {expected, "1"};
    repeat (31) expected = {expected, "0"};
    expected = {expected, "z"};
    check("wide binary", actual, expected);

    scalar_value = 1'b1;
    word_value = 32'd23;
    check("known mixed", $sformatf("%s:%0d:%0d", "value", scalar_value, word_value),
          "value:1:23");

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
