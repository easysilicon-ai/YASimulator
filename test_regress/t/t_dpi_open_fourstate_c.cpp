// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
// DESCRIPTION: Verilator: Four-state DPI open array test implementation
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3
// or the Perl Artistic License Version 2.0.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0
//*************************************************************************

#include "Vt_dpi_open_fourstate__Dpi.h"
#include "svdpi.h"

static int s_errors = 0;

#define CHECK_EQ(got, expected) \
    do { \
        if ((got) != (expected)) ++s_errors; \
    } while (false)

int dpi_open_fourstate_errors() { return s_errors; }

void dpi_open_fourstate_scalar(const svOpenArrayHandle i, const svOpenArrayHandle o) {
    CHECK_EQ(svDimensions(i), 1);
    CHECK_EQ(svLeft(i, 1), -1);
    CHECK_EQ(svRight(i, 1), 0);
    CHECK_EQ(svGetArrayPtr(i), nullptr);
    CHECK_EQ(svGetArrElemPtr1(i, -1), nullptr);
    CHECK_EQ(svGetLogicArrElem1(i, -1), sv_x);
    CHECK_EQ(svGetLogicArrElem1(i, 0), sv_z);
    svPutLogicArrElem1(o, sv_z, -1);
    svPutLogicArrElem1(o, sv_x, 0);
}

void dpi_open_fourstate_vector(const svOpenArrayHandle i, const svOpenArrayHandle o) {
    CHECK_EQ(svDimensions(i), 1);
    CHECK_EQ(svLeft(i, 0), 1);
    CHECK_EQ(svRight(i, 0), -2);
    CHECK_EQ(svLeft(i, 1), -1);
    CHECK_EQ(svRight(i, 1), 0);
    CHECK_EQ(svGetArrayPtr(i), nullptr);
    CHECK_EQ(svGetArrElemPtr1(i, -1), nullptr);
    svLogicVecVal value[1];
    svGetLogicArrElem1VecVal(value, i, -1);
    CHECK_EQ(value[0].aval, 0x6U);
    CHECK_EQ(value[0].bval, 0x3U);
    svGetLogicArrElem1VecVal(value, i, 0);
    CHECK_EQ(value[0].aval, 0x5U);
    CHECK_EQ(value[0].bval, 0x9U);
    value[0].aval = 0xaU;
    value[0].bval = 0xcU;
    svPutLogicArrElem1VecVal(o, value, -1);
    value[0].aval = 0x3U;
    value[0].bval = 0x5U;
    svPutLogicArrElem1VecVal(o, value, 0);
}

void dpi_open_fourstate_wide(const svOpenArrayHandle i, const svOpenArrayHandle o) {
    CHECK_EQ(svLeft(i, 0), 64);
    CHECK_EQ(svRight(i, 0), 0);
    CHECK_EQ(svGetArrElemPtr1(i, -1), nullptr);
    svLogicVecVal value[3];
    svGetLogicArrElem1VecVal(value, i, -1);
    CHECK_EQ(value[0].aval, 0x00000001U);
    CHECK_EQ(value[0].bval, 0x00000001U);
    CHECK_EQ(value[1].aval, 0x00000003U);
    CHECK_EQ(value[1].bval, 0x00000002U);
    CHECK_EQ(value[2].aval, 0x00000000U);
    CHECK_EQ(value[2].bval, 0x00000001U);
    value[0].aval = 0x80000000U;
    value[0].bval = 0x80000001U;
    value[1].aval = 0x00000002U;
    value[1].bval = 0x00000003U;
    value[2].aval = 0x00000001U;
    value[2].bval = 0x00000000U;
    svPutLogicArrElem1VecVal(o, value, -1);
}
