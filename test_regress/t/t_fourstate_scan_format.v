// DESCRIPTION: Verilator: Four-state $sscanf and $sformat destinations
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv, expv) do if ((gotv) !== (expv)) begin \
  $write("%%Error: %s:%0d: got=%0d exp=%0d\n", \
         `__FILE__, `__LINE__, (gotv), (expv)); \
  `stop; \
end while (0)
`define checkh(gotv, expv) do if ((gotv) !== (expv)) begin \
  $write("%%Error: %s:%0d: got='h%0x exp='h%0x\n", \
         `__FILE__, `__LINE__, (gotv), (expv)); \
  `stop; \
end while (0)
// verilog_format: on

module t;
  logic [31:0] first;
  logic [31:0] second;
  logic [95:0] wide;
  logic [7:0] raw_z;
  logic [39:0] raw_z_wide;
  logic [7:0] scan_values[2];
  bit [31:0] twostate_first;
  logic [63:0] formatted;
  bit enable_scan;
  bit scan_matched;
  bit [31:0] fd;
  integer scan_fd;
  int unsigned scan_index;
  int result;

  initial begin
    first = 'x;
    result = $sscanf("42", "%d", first);
    `checkd(result, 1);
    `checkh(first, 32'd42);

    first = 'x;
    result = $sscanf("bad", "%d", first);
    `checkd(result, 0);
    `checkh(first, 32'hxxxx_xxxx);

    first = 'x;
    second = 'z;
    result = $sscanf("17 bad", "%d %d", first, second);
    `checkd(result, 1);
    `checkh(first, 32'd17);
    `checkh(second, 32'hzzzz_zzzz);

    twostate_first = '0;
    second = 'x;
    result = $sscanf("23 bad", "%d %d", twostate_first, second);
    `checkd(result, 1);
    `checkh(twostate_first, 32'd23);
    `checkh(second, 32'hxxxx_xxxx);

    first = 'z;
    enable_scan = 0;
    scan_matched = enable_scan && ($sscanf("31", "%d", first) != 0);
    `checkd(scan_matched, 0);
    `checkh(first, 32'hzzzz_zzzz);

    enable_scan = 1;
    result = enable_scan ? $sscanf("29", "%d", first) : 0;
    `checkd(result, 1);
    `checkh(first, 32'd29);

    first = '0;
    result = $sscanf("10xz_01?z", "%b", first);
    `checkd(result, 1);
    `checkh(first, 32'b10xz_01zz);

    first = '0;
    result = $sscanf("7x?", "%o", first);
    `checkd(result, 1);
    `checkh(first, 32'b111_xxx_zzz);

    first = '0;
    result = $sscanf("aXz5", "%h", first);
    `checkd(result, 1);
    `checkh(first, 32'haXz5);

    first = '0;
    result = $sscanf("x", "%d", first);
    `checkd(result, 1);
    `checkh(first, 32'hxxxx_xxxx);

    first = '0;
    result = $sscanf("z", "%d", first);
    `checkd(result, 1);
    `checkh(first, 32'hzzzz_zzzz);

    scan_values[0] = 'x;
    scan_values[1] = 'z;
    scan_index = 1;
    result = $sscanf("aX", "%h", scan_values[scan_index]);
    `checkd(result, 1);
    `checkh(scan_values[0], 8'hxx);
    `checkh(scan_values[1], 8'haX);

    scan_index = 3;
    result = $sscanf("55", "%h", scan_values[scan_index]);
    `checkd(result, 1);
    `checkh(scan_values[0], 8'hxx);
    `checkh(scan_values[1], 8'haX);

    wide = '0;
    result = $sscanf("12345678_xxxxxxxx_zzzzzzzz", "%h", wide);
    `checkd(result, 1);
    `checkh(wide, 96'h12345678_xxxxxxxx_zzzzzzzz);

    fd = $fopen("t_fourstate_scan_format.tmp", "w+");
    if (fd == 0) `stop;
    $fwrite(fd, "aXz5");
    $fclose(fd);
    fd = $fopen("t_fourstate_scan_format.tmp", "r");
    if (fd == 0) `stop;
    first = '0;
    result = $fscanf(fd, "%h", first);
    `checkd(result, 1);
    `checkh(first, 32'haXz5);
    $fclose(fd);

    // Read via a four-state integer descriptor. The last record has just one field.
    fd = $fopen("t_fourstate_scan_format.tmp", "w");
    if (fd == 0) `stop;
    $fwrite(fd, "001 10xz\n111\n");
    $fclose(fd);
    scan_fd = $fopen("t_fourstate_scan_format.tmp", "r");
    if (scan_fd == 0) `stop;
    // verilator lint_off CASTFOURSTATE
    result = $fscanf(scan_fd, "%b %b", first, wide);
    `checkd(result, 2);
    `checkh(first, 32'd1);
    `checkh(wide, 96'b10xz);
    wide = 'z;
    result = $fscanf(scan_fd, "%b %b", first, wide);
    `checkd(result, 1);
    `checkh(first, 32'd7);
    `checkh(wide, 'z);
    first = 'x;
    result = $fscanf(scan_fd, "%b %b", first, wide);
    `checkd(result, -1);
    `checkh(first, 'x);
    `checkh(wide, 'z);
    $fclose(scan_fd);
    // verilator lint_on CASTFOURSTATE

    fd = $fopen("t_fourstate_scan_format_z.tmp", "wb");
    if (fd == 0) `stop;
    raw_z = 8'b10xz_01z1;
    $fwrite(fd, "%z", raw_z);
    $fclose(fd);
    fd = $fopen("t_fourstate_scan_format_z.tmp", "rb");
    if (fd == 0) `stop;
    raw_z = '0;
    result = $fscanf(fd, "%z", raw_z);
    `checkd(result, 1);
    `checkh(raw_z, 8'b10xz_01z1);
    $fclose(fd);

    fd = $fopen("t_fourstate_scan_format_z_wide.tmp", "wb");
    if (fd == 0) `stop;
    raw_z_wide = 40'h12_xz34_zz56;
    $fwrite(fd, "%z", raw_z_wide);
    $fclose(fd);
    fd = $fopen("t_fourstate_scan_format_z_wide.tmp", "rb");
    if (fd == 0) `stop;
    raw_z_wide = '0;
    result = $fscanf(fd, "%z", raw_z_wide);
    `checkd(result, 1);
    `checkh(raw_z_wide, 40'h12_xz34_zz56);
    $fclose(fd);

    formatted = 'x;
    $sformat(formatted, "%s", "AB");
    `checkh(formatted, 64'h0000_0000_0000_4142);

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
