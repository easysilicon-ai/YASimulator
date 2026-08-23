// DESCRIPTION: Verilator: C++ executed as part of SystemVerilog DPI test
//
// This file ONLY is placed under the Creative Commons Public Domain
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

#include "verilated.h"

extern "C" void dpi_finish() { VL_FINISH_MT(__FILE__, __LINE__, "dpi_finish"); }
