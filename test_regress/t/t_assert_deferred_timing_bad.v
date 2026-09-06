// DESCRIPTION: Verilator: Observed deferred assertion requiring timing

// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

module t;
  initial assert #0 (1'b1);
endmodule
