// DESCRIPTION: Verilator: DPI entry point for native trigger registry checks
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

void t_timing_trigger_registry_check();

extern "C" void t_timing_trigger_registry_dpi_check() { t_timing_trigger_registry_check(); }
