// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
//
// Code available from: https://verilator.org
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3
// or the Perl Artistic License Version 2.0.
// SPDX-FileCopyrightText: 2003-2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0
//
//*************************************************************************
///
/// \file
/// \brief Verilated DPI header
///
/// This file is included automatically by Verilator at the top of all C++
/// files it generates where DPI is used.  It contains DPI interface
/// functions required by the Verilated code.
///
/// This file is not part of the Verilated public-facing API.
/// It is only for internal use.
///
//*************************************************************************

#ifndef VERILATOR_VERILATED_DPI_H_
#define VERILATOR_VERILATED_DPI_H_

#include "verilatedos.h"

#include "verilated.h"  // Also presumably included by caller
#include "verilated_sym_props.h"

#include "svdpi.h"

//===================================================================
// SETTING OPERATORS

// Convert svBitVecVal to Verilator internal data
inline void VL_SET_W_SVBV(int obits, WDataOutP owp, const svBitVecVal* lwp) VL_MT_SAFE {
    const int words = VL_WORDS_I(obits);
    for (int i = 0; i < words - 1; ++i) owp[i] = lwp[i];
    owp[words - 1] = lwp[words - 1] & VL_MASK_I(obits);
}
inline void VL_SET_Q_SVBV(int obits, QData& out, const svBitVecVal* lwp) VL_MT_SAFE {
    out = VL_MASK_Q(obits) & VL_SET_QII(lwp[1], lwp[0]);
}
inline void VL_SET_I_SVBV(int obits, IData& out, const svBitVecVal* lwp) VL_MT_SAFE {
    out = VL_MASK_I(obits) & lwp[0];
}
inline void VL_SET_S_SVBV(int obits, SData& out, const svBitVecVal* lwp) VL_MT_SAFE {
    out = VL_MASK_I(obits) & lwp[0];
}
inline void VL_SET_C_SVBV(int obits, CData& out, const svBitVecVal* lwp) VL_MT_SAFE {
    out = VL_MASK_I(obits) & lwp[0];
}

// Convert Verilator internal data to svBitVecVal
inline void VL_SET_SVBV_W(int obits, svBitVecVal* owp, const WDataInP lwp) VL_MT_SAFE {
    const int words = VL_WORDS_I(obits);
    for (int i = 0; i < words - 1; ++i) owp[i] = lwp[i];
    owp[words - 1] = lwp[words - 1] & VL_MASK_I(obits);
}
inline void VL_SET_SVBV_I(int, svBitVecVal* owp, const IData ld) VL_MT_SAFE { owp[0] = ld; }
inline void VL_SET_SVBV_Q(int, svBitVecVal* owp, const QData ld) VL_MT_SAFE {
    VL_SET_WQ(WDataOutP::external(owp), ld);
}

// Convert svLogicVecVal to Verilator internal data
// The ordinary value conversion retains aval.  The X/Z helpers below additionally extract the
// bval unknown mask and the canonical-Z subset (bval & ~aval) for --fourstate models.
inline void VL_SET_W_SVLV(int obits, WDataOutP owp, const svLogicVecVal* lwp) VL_MT_SAFE {
    const int words = VL_WORDS_I(obits);
    for (int i = 0; i < words - 1; ++i) owp[i] = lwp[i].aval;
    owp[words - 1] = lwp[words - 1].aval & VL_MASK_I(obits);
}
inline void VL_SET_Q_SVLV(int obits, QData& out, const svLogicVecVal* lwp) VL_MT_SAFE {
    out = VL_MASK_Q(obits) & VL_SET_QII(lwp[1].aval, lwp[0].aval);
}
inline void VL_SET_I_SVLV(int obits, IData& out, const svLogicVecVal* lwp) VL_MT_SAFE {
    out = VL_MASK_I(obits) & lwp[0].aval;
}
inline void VL_SET_S_SVLV(int obits, SData& out, const svLogicVecVal* lwp) VL_MT_SAFE {
    out = VL_MASK_I(obits) & lwp[0].aval;
}
inline void VL_SET_C_SVLV(int obits, CData& out, const svLogicVecVal* lwp) VL_MT_SAFE {
    out = VL_MASK_I(obits) & lwp[0].aval;
}

inline void VL_SET_W_SVLV_X(int obits, WDataOutP owp, const svLogicVecVal* lwp) VL_MT_SAFE {
    const int words = VL_WORDS_I(obits);
    for (int i = 0; i < words - 1; ++i) owp[i] = lwp[i].bval;
    owp[words - 1] = lwp[words - 1].bval & VL_MASK_I(obits);
}
inline void VL_SET_Q_SVLV_X(int obits, QData& out, const svLogicVecVal* lwp) VL_MT_SAFE {
    out = VL_MASK_Q(obits) & VL_SET_QII(lwp[1].bval, lwp[0].bval);
}
inline void VL_SET_I_SVLV_X(int obits, IData& out, const svLogicVecVal* lwp) VL_MT_SAFE {
    out = VL_MASK_I(obits) & lwp[0].bval;
}
inline void VL_SET_S_SVLV_X(int obits, SData& out, const svLogicVecVal* lwp) VL_MT_SAFE {
    out = VL_MASK_I(obits) & lwp[0].bval;
}
inline void VL_SET_C_SVLV_X(int obits, CData& out, const svLogicVecVal* lwp) VL_MT_SAFE {
    out = VL_MASK_I(obits) & lwp[0].bval;
}

inline void VL_SET_W_SVLV_Z(int obits, WDataOutP owp, const svLogicVecVal* lwp) VL_MT_SAFE {
    const int words = VL_WORDS_I(obits);
    for (int i = 0; i < words - 1; ++i) owp[i] = lwp[i].bval & ~lwp[i].aval;
    owp[words - 1] = (lwp[words - 1].bval & ~lwp[words - 1].aval) & VL_MASK_I(obits);
}
inline void VL_SET_Q_SVLV_Z(int obits, QData& out, const svLogicVecVal* lwp) VL_MT_SAFE {
    out = VL_MASK_Q(obits)
          & VL_SET_QII(lwp[1].bval & ~lwp[1].aval, lwp[0].bval & ~lwp[0].aval);
}
inline void VL_SET_I_SVLV_Z(int obits, IData& out, const svLogicVecVal* lwp) VL_MT_SAFE {
    out = VL_MASK_I(obits) & lwp[0].bval & ~lwp[0].aval;
}
inline void VL_SET_S_SVLV_Z(int obits, SData& out, const svLogicVecVal* lwp) VL_MT_SAFE {
    out = VL_MASK_I(obits) & lwp[0].bval & ~lwp[0].aval;
}
inline void VL_SET_C_SVLV_Z(int obits, CData& out, const svLogicVecVal* lwp) VL_MT_SAFE {
    out = VL_MASK_I(obits) & lwp[0].bval & ~lwp[0].aval;
}

// Convert Verilator internal data to svLogicVecVal
// The ordinary conversion produces known values.  The XZ helpers emit canonical DPI logic
// encoding from the ordinary payload, an unknown mask, and its Z subset.
inline void VL_SET_SVLV_W(int obits, svLogicVecVal* owp, const WDataInP lwp) VL_MT_SAFE {
    const int words = VL_WORDS_I(obits);
    for (int i = 0; i < words; ++i) owp[i].bval = 0;
    for (int i = 0; i < words - 1; ++i) owp[i].aval = lwp[i];
    owp[words - 1].aval = lwp[words - 1] & VL_MASK_I(obits);
}
inline void VL_SET_SVLV_I(int, svLogicVecVal* owp, const IData ld) VL_MT_SAFE {
    owp[0].aval = ld;
    owp[0].bval = 0;
}
inline void VL_SET_SVLV_Q(int, svLogicVecVal* owp, const QData ld) VL_MT_SAFE {
    VlWide<2> lwp;
    VL_SET_WQ(lwp, ld);
    owp[0].aval = lwp[0];
    owp[0].bval = 0;
    owp[1].aval = lwp[1];
    owp[1].bval = 0;
}

// Convert canonical four-state A/B planes to the DPI aval/bval representation.
inline void VL_SET_SVLV_W_AB(int obits, svLogicVecVal* owp, const WDataInP valuep,
                             const WDataInP xzp) VL_MT_SAFE {
    const int words = VL_WORDS_I(obits);
    for (int i = 0; i < words; ++i) {
        const IData mask = i == words - 1 ? VL_MASK_I(obits) : ~IData{0};
        owp[i].aval = valuep[i] & mask;
        owp[i].bval = xzp[i] & mask;
    }
}
inline void VL_SET_SVLV_I_AB(int obits, svLogicVecVal* owp, IData value,
                             IData xz) VL_MT_SAFE {
    const IData mask = VL_MASK_I(obits);
    owp[0].aval = value & mask;
    owp[0].bval = xz & mask;
}
inline void VL_SET_SVLV_S_AB(int obits, svLogicVecVal* owp, SData value,
                             SData xz) VL_MT_SAFE {
    VL_SET_SVLV_I_AB(obits, owp, value, xz);
}
inline void VL_SET_SVLV_C_AB(int obits, svLogicVecVal* owp, CData value,
                             CData xz) VL_MT_SAFE {
    VL_SET_SVLV_I_AB(obits, owp, value, xz);
}
inline void VL_SET_SVLV_Q_AB(int obits, svLogicVecVal* owp, QData value,
                             QData xz) VL_MT_SAFE {
    VlWide<2> valueWords;
    VlWide<2> xzWords;
    VL_SET_WQ(valueWords, value);
    VL_SET_WQ(xzWords, xz);
    VL_SET_SVLV_W_AB(obits, owp, valueWords, xzWords);
}
inline svLogic VL_SET_SVLOGIC_AB(CData value, CData xz) VL_MT_SAFE {
    return static_cast<svLogic>((value & 1U) | ((xz & 1U) << 1U));
}

inline void VL_SET_SVLV_W_XZ(int obits, svLogicVecVal* owp, const WDataInP valuep,
                             const WDataInP unknownp, const WDataInP zp) VL_MT_SAFE {
    const int words = VL_WORDS_I(obits);
    for (int i = 0; i < words; ++i) {
        const IData mask = i == words - 1 ? VL_MASK_I(obits) : ~IData{0};
        const IData unknown = unknownp[i] & mask;
        owp[i].aval = ((valuep[i] & ~unknown) | (unknown & ~zp[i])) & mask;
        owp[i].bval = unknown;
    }
}
inline void VL_SET_SVLV_I_XZ(int obits, svLogicVecVal* owp, IData value, IData unknown,
                             IData z) VL_MT_SAFE {
    const IData mask = VL_MASK_I(obits);
    unknown &= mask;
    owp[0].aval = ((value & ~unknown) | (unknown & ~z)) & mask;
    owp[0].bval = unknown;
}
inline void VL_SET_SVLV_S_XZ(int obits, svLogicVecVal* owp, SData value, SData unknown,
                             SData z) VL_MT_SAFE {
    VL_SET_SVLV_I_XZ(obits, owp, value, unknown, z);
}
inline void VL_SET_SVLV_C_XZ(int obits, svLogicVecVal* owp, CData value, CData unknown,
                             CData z) VL_MT_SAFE {
    VL_SET_SVLV_I_XZ(obits, owp, value, unknown, z);
}
inline void VL_SET_SVLV_Q_XZ(int obits, svLogicVecVal* owp, QData value, QData unknown,
                             QData z) VL_MT_SAFE {
    VlWide<2> valueWords;
    VlWide<2> unknownWords;
    VlWide<2> zWords;
    VL_SET_WQ(valueWords, value);
    VL_SET_WQ(unknownWords, unknown);
    VL_SET_WQ(zWords, z);
    VL_SET_SVLV_W_XZ(obits, owp, valueWords, unknownWords, zWords);
}

inline svLogic VL_SET_SVLOGIC_XZ(CData value, CData unknown, CData z) VL_MT_SAFE {
    return unknown ? (z ? sv_z : sv_x) : (value ? sv_1 : sv_0);
}
inline CData VL_SET_C_SVLOGIC_A(svLogic value) VL_MT_SAFE { return value & 1U; }
inline CData VL_SET_C_SVLOGIC_X(svLogic value) VL_MT_SAFE { return (value >> 1U) & 1U; }
inline CData VL_SET_C_SVLOGIC_Z(svLogic value) VL_MT_SAFE { return value == sv_z; }

//======================================================================

#endif  // Guard
