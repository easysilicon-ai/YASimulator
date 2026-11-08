// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
// DESCRIPTION: Verilator: Add Unknown assigns
//
// Code available from: https://verilator.org
//
//*************************************************************************
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3
// or the Perl Artistic License Version 2.0.
// SPDX-FileCopyrightText: 2003-2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0
//
//*************************************************************************

#ifndef VERILATOR_V3UNKNOWN_H_
#define VERILATOR_V3UNKNOWN_H_

#include "config_build.h"
#include "verilatedos.h"

class AstNetlist;
class AstNodeDType;
class AstNodeExpr;
class FileLine;
class V3Number;

//============================================================================

class V3Unknown final {
public:
    enum class DefaultKind : uint8_t { ONES, STANDARD, ZERO };

    // Typed default for an invalid unpacked select; ZERO/ONES describe lowered A/B planes.
    static AstNodeExpr* newArrayDefault(FileLine* flp, AstNodeDType* dtypep,
                                        DefaultKind kind = DefaultKind::STANDARD) VL_MT_DISABLED;
    static void fourStatePrepAll(AstNetlist* nodep) VL_MT_DISABLED;
    static AstNodeExpr* newFourStateUnknownMask(const AstNodeExpr* nodep) VL_MT_DISABLED;
    static AstNodeExpr* newFourStateZMask(const AstNodeExpr* nodep) VL_MT_DISABLED;
    static void unknownAll(AstNetlist* nodep) VL_MT_DISABLED;
    static bool isStaticlyGte(const V3Number& msb, const AstNodeExpr* const exprp);
};

#endif  // Guard
