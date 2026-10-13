// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
// DESCRIPTION: Verilator: Four-state VPI force and release
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3
// or the Perl Artistic License Version 2.0.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0
//*************************************************************************

#include "verilated_vpi.h"

#include <cstdio>

static void startup() {}
extern "C" {
void (*vlog_startup_routines[])() = {startup, nullptr};
}

static vpiHandle findHandle(const char* namep) {
    static const char* const formats[] = {"TOP.t.%s", "t.%s", "TOP.%s", "%s"};
    char fullname[64];
    for (const char* const formatp : formats) {
        std::snprintf(fullname, sizeof(fullname), formatp, namep);
        if (vpiHandle const handlep = vpi_handle_by_name(fullname, nullptr)) return handlep;
    }
    return nullptr;
}

static bool checkVector(vpiHandle handlep, const t_vpi_vecval* expectedp, int words) {
    s_vpi_value value{.format = vpiVectorVal, .value{}};
    vpi_get_value(handlep, &value);
    for (int i = 0; i < words; ++i) {
        if (value.value.vector[i].aval != expectedp[i].aval
            || value.value.vector[i].bval != expectedp[i].bval) {
            return false;
        }
    }
    return true;
}

extern "C" int force_check(int phase) {
    vpiHandle variablep = findHandle("variable");
    vpiHandle drivenp = findHandle("driven");
    vpiHandle mem1p = findHandle("mem[1]");
    vpiHandle widep = findHandle("wide");
    if (!variablep || !drivenp || !mem1p || !widep) return __LINE__;

    t_vpi_vecval variableValue{0xaU, 0x9U};  // x01z
    t_vpi_vecval drivenValue{0x6U, 0xaU};  // z1x0
    t_vpi_vecval memValue{0x9U, 0xaU};  // x0z1
    t_vpi_vecval wideValue[2]{{0x89abcdebU, 0x5U}, {0x12U, 0x18U}};

    if (phase == 0) {
        s_vpi_value value{.format = vpiVectorVal, .value{}};
        value.value.vector = &variableValue;
        if (!vpi_put_value(variablep, &value, nullptr, vpiForceFlag)) return __LINE__;
        value.value.vector = &drivenValue;
        if (!vpi_put_value(drivenp, &value, nullptr, vpiForceFlag)) return __LINE__;
        value.value.vector = &memValue;
        if (!vpi_put_value(mem1p, &value, nullptr, vpiForceFlag)) return __LINE__;
        value.value.vector = wideValue;
        if (!vpi_put_value(widep, &value, nullptr, vpiForceFlag)) return __LINE__;
        if (!checkVector(variablep, &variableValue, 1)) return __LINE__;
        if (!checkVector(drivenp, &drivenValue, 1)) return __LINE__;
        if (!checkVector(mem1p, &memValue, 1)) return __LINE__;
        if (!checkVector(widep, wideValue, 2)) return __LINE__;
    } else if (phase == 1) {
        if (!checkVector(variablep, &variableValue, 1)) return __LINE__;
        if (!checkVector(drivenp, &drivenValue, 1)) return __LINE__;
        if (!checkVector(mem1p, &memValue, 1)) return __LINE__;
        if (!checkVector(widep, wideValue, 2)) return __LINE__;
        s_vpi_value value{.format = vpiVectorVal, .value{}};
        value.value.vector = &variableValue;
        if (!vpi_put_value(variablep, &value, nullptr, vpiReleaseFlag)) return __LINE__;
        value.value.vector = &drivenValue;
        if (!vpi_put_value(drivenp, &value, nullptr, vpiReleaseFlag)) return __LINE__;
        value.value.vector = &memValue;
        if (!vpi_put_value(mem1p, &value, nullptr, vpiReleaseFlag)) return __LINE__;
        value.value.vector = wideValue;
        if (!vpi_put_value(widep, &value, nullptr, vpiReleaseFlag)) return __LINE__;
    } else {
        const t_vpi_vecval variableKnown{0x6U, 0U};
        const t_vpi_vecval drivenKnown{0x5U, 0U};
        const t_vpi_vecval memKnown{0x2U, 0U};
        const t_vpi_vecval wideKnown[2]{{0x55U, 0U}, {0U, 0U}};
        if (!checkVector(variablep, &variableKnown, 1)) return __LINE__;
        if (!checkVector(drivenp, &drivenKnown, 1)) return __LINE__;
        if (!checkVector(mem1p, &memKnown, 1)) return __LINE__;
        if (!checkVector(widep, wideKnown, 2)) return __LINE__;
    }

    vpi_release_handle(widep);
    vpi_release_handle(mem1p);
    vpi_release_handle(drivenp);
    vpi_release_handle(variablep);
    return 0;
}
