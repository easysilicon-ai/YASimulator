// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
// DESCRIPTION: Verilator: Four-state VPI value and mask access
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3
// or the Perl Artistic License Version 2.0.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0
//*************************************************************************

#include "verilated_vpi.h"

#include <cstdint>
#include <cstdio>
#include <cstring>

static unsigned callbackCount = 0;
static int callbackStatus = 0;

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

static PLI_INT32 valueCallback(p_cb_data cbDatap) {
    ++callbackCount;
    if (!cbDatap || !cbDatap->value || cbDatap->value->format != vpiScalarVal) {
        callbackStatus = __LINE__;
    } else if (cbDatap->value->value.scalar != vpiZ) {
        callbackStatus = __LINE__;
    }
    return 0;
}

extern "C" int mon_check(int phase) {
    vpiHandle valuep = findHandle("value");
    vpiHandle scalarp = findHandle("scalar");
    vpiHandle maskOnlyp = findHandle("mask_only");
    vpiHandle binValuep = findHandle("bin_value");
    vpiHandle mem1p = findHandle("mem[1]");
    vpiHandle widep = findHandle("wide");
    if (!valuep || !scalarp || !maskOnlyp || !binValuep || !mem1p || !widep) return __LINE__;

    s_vpi_value value{};
    if (phase == 0) {
        value.format = vpiVectorVal;
        vpi_get_value(valuep, &value);
        if (value.value.vector[0].aval != 0xaU || value.value.vector[0].bval != 0x3U) {
            return __LINE__;
        }

        value.format = vpiBinStrVal;
        vpi_get_value(valuep, &value);
        if (std::strcmp(value.value.str, "10xz")) return __LINE__;

        vpiHandle valueBitp = findHandle("value[0]");
        if (!valueBitp) return __LINE__;
        value.format = vpiScalarVal;
        vpi_get_value(valueBitp, &value);
        if (value.value.scalar != vpiZ) return __LINE__;

        value.format = vpiScalarVal;
        vpi_get_value(scalarp, &value);
        if (value.value.scalar != vpiX) return __LINE__;

        t_vpi_vecval valueWord{0x3U, 0x9U};
        value.format = vpiVectorVal;
        value.value.vector = &valueWord;
        if (!vpi_put_value(valuep, &value, nullptr, vpiNoDelay)) return __LINE__;

        value.format = vpiScalarVal;
        vpi_get_value(valueBitp, &value);
        if (value.value.scalar != vpiX) return __LINE__;
        value.value.scalar = vpiZ;
        if (!vpi_put_value(valueBitp, &value, nullptr, vpiNoDelay)) return __LINE__;
        vpi_release_handle(valueBitp);

        s_vpi_value scalarValue{};
        scalarValue.format = vpiScalarVal;
        scalarValue.value.scalar = vpiZ;
        if (!vpi_put_value(scalarp, &scalarValue, nullptr, vpiNoDelay)) return __LINE__;

        t_vpi_vecval wideWords[2]{{0x89abcdefU, 0x3U}, {0x5aU, 0xa0U}};
        s_vpi_value wideValue{};
        wideValue.format = vpiVectorVal;
        wideValue.value.vector = wideWords;
        if (!vpi_put_value(widep, &wideValue, nullptr, vpiNoDelay)) return __LINE__;

        s_vpi_value binValue{};
        binValue.format = vpiBinStrVal;
        binValue.value.str = const_cast<char*>("x1z0");
        if (!vpi_put_value(binValuep, &binValue, nullptr, vpiNoDelay)) return __LINE__;

        t_vpi_vecval memWord{0x9U, 0xaU};
        s_vpi_value memValue{};
        memValue.format = vpiVectorVal;
        memValue.value.vector = &memWord;
        if (!vpi_put_value(mem1p, &memValue, nullptr, vpiNoDelay)) return __LINE__;

        s_vpi_value callbackValue{};
        callbackValue.format = vpiScalarVal;
        s_cb_data cbData{};
        cbData.reason = cbValueChange;
        cbData.cb_rtn = valueCallback;
        cbData.obj = maskOnlyp;
        cbData.value = &callbackValue;
        if (!vpi_register_cb(&cbData)) return __LINE__;
    } else {
        if (callbackStatus != 0) return callbackStatus;
        if (callbackCount != 1) return __LINE__;
        value.format = vpiBinStrVal;
        vpi_get_value(valuep, &value);
        if (std::strcmp(value.value.str, "z01z")) return __LINE__;

        value.format = vpiBinStrVal;
        vpi_get_value(binValuep, &value);
        if (std::strcmp(value.value.str, "x1z0")) return __LINE__;

        value.format = vpiHexStrVal;
        vpi_get_value(binValuep, &value);
        if (std::strcmp(value.value.str, "x")) return __LINE__;

        value.format = vpiHexStrVal;
        value.value.str = const_cast<char*>("z");
        if (!vpi_put_value(binValuep, &value, nullptr, vpiNoDelay)) return __LINE__;
        value.format = vpiBinStrVal;
        vpi_get_value(binValuep, &value);
        if (std::strcmp(value.value.str, "zzzz")) return __LINE__;

        value.format = vpiOctStrVal;
        value.value.str = const_cast<char*>("xz");
        if (!vpi_put_value(binValuep, &value, nullptr, vpiNoDelay)) return __LINE__;
        value.format = vpiOctStrVal;
        vpi_get_value(binValuep, &value);
        if (std::strcmp(value.value.str, "xz")) return __LINE__;

        value.format = vpiVectorVal;
        vpi_get_value(mem1p, &value);
        if (value.value.vector[0].aval != 0x9U || value.value.vector[0].bval != 0xaU) {
            return __LINE__;
        }

        value.format = vpiVectorVal;
        vpi_get_value(widep, &value);
        if (value.value.vector[0].aval != 0x89abcdefU || value.value.vector[0].bval != 0x3U
            || value.value.vector[1].aval != 0x5aU || value.value.vector[1].bval != 0xa0U) {
            return __LINE__;
        }

        value.format = vpiIntVal;
        value.value.integer = 5;
        if (!vpi_put_value(valuep, &value, nullptr, vpiNoDelay)) return __LINE__;
        value.format = vpiVectorVal;
        vpi_get_value(valuep, &value);
        if (value.value.vector[0].aval != 5U || value.value.vector[0].bval != 0U) return __LINE__;
    }

    vpi_release_handle(widep);
    vpi_release_handle(mem1p);
    vpi_release_handle(binValuep);
    vpi_release_handle(maskOnlyp);
    vpi_release_handle(scalarp);
    vpi_release_handle(valuep);
    return 0;
}
