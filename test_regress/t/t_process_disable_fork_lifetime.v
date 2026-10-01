// DESCRIPTION: Verilator: Disabling a fork keeps child processes alive across callbacks
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  // Keep timing support enabled for the C++ runtime test.
  initial #1;
endmodule
