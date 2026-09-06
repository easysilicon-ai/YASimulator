// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3
// or the Perl Artistic License Version 2.0.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0
//
//*************************************************************************

#include "svdpi.h"

#include <cstdio>
#include <cstdlib>

namespace {

void checkLogic(const svLogicVecVal* valuep, int bit, svLogic expected) {
    const svLogic got = svGetBitselLogic(valuep, bit);
    if (got != expected) {
        std::fprintf(stderr, "%%Error: DPI bit %d got %u expected %u\n", bit,
                     static_cast<unsigned>(got), static_cast<unsigned>(expected));
        std::abort();
    }
}

void setPattern(svLogicVecVal* valuep, int width) {
    static constexpr svLogic pattern[] = {sv_0, sv_1, sv_x, sv_z};
    for (int bit = 0; bit < width; ++bit) {
        svPutBitselLogic(valuep, bit, pattern[bit % 4]);
    }
}

void setArrayPattern(svLogicVecVal* valuep, int elements, int width) {
    static constexpr svLogic pattern[] = {sv_0, sv_1, sv_x, sv_z};
    const int words = (width + 31) / 32;
    for (int element = 0; element < elements; ++element) {
        for (int bit = 0; bit < width; ++bit) {
            svPutBitselLogic(valuep + element * words, bit, pattern[(element * width + bit) % 4]);
        }
    }
}

}  // namespace

extern "C" void dpi_fourstate_export(const svLogicVecVal* input7p,
                                       svLogic input1,
                                       const svLogicVecVal* inputArrayp,
                                       svLogicVecVal* output7p,
                                       svLogic* output1p,
                                       svLogicVecVal* outputArrayp,
                                       svLogicVecVal* inout65p,
                                       const svLogicVecVal* inputStructp,
                                       svLogicVecVal* outputStructp,
                                       svLogicVecVal* inoutUnionp,
                                       const svLogicVecVal* inputMatrixp,
                                       svLogicVecVal* outputMatrixp,
                                       svLogicVecVal* inoutMatrixp);

extern "C" svLogic dpi_fourstate_export_return(svBit returnZ);

extern "C" svLogic dpi_fourstate_return(svBit returnZ) {
    return returnZ ? sv_z : sv_x;
}

extern "C" void dpi_fourstate_mutate(const svLogicVecVal* input7p,
                                      const svLogicVecVal* input65p,
                                      svLogic input1,
                                      const svLogicVecVal* inputArrayp,
                                      svLogicVecVal* output7p,
                                      svLogicVecVal* output65p,
                                      svLogic* output1p,
                                      svLogicVecVal* outputArrayp,
                                      svLogicVecVal* inout7p,
                                      svLogicVecVal* inout65p,
                                      svLogic* inout1p,
                                      svLogicVecVal* inoutArrayp,
                                      const svLogicVecVal* inputStructp,
                                      svLogicVecVal* outputStructp,
                                      svLogicVecVal* inoutUnionp,
                                      const svLogicVecVal* inputMatrixp,
                                      svLogicVecVal* outputMatrixp,
                                      svLogicVecVal* inoutMatrixp) {
    static constexpr svLogic expected7[] = {sv_1, sv_0, sv_1, sv_z, sv_x, sv_0, sv_1};
    for (int bit = 0; bit < 7; ++bit) {
        checkLogic(input7p, bit, expected7[bit]);
        checkLogic(inout7p, bit, expected7[bit]);
    }

    checkLogic(input65p, 0, sv_1);
    checkLogic(input65p, 31, sv_x);
    checkLogic(input65p, 32, sv_z);
    checkLogic(input65p, 63, sv_x);
    checkLogic(input65p, 64, sv_z);
    checkLogic(inout65p, 0, sv_1);
    checkLogic(inout65p, 31, sv_x);
    checkLogic(inout65p, 32, sv_z);
    checkLogic(inout65p, 63, sv_x);
    checkLogic(inout65p, 64, sv_z);
    if (input1 != sv_x || *inout1p != sv_z) std::abort();
    checkLogic(inputArrayp, 3, sv_z);
    checkLogic(inputArrayp, 4, sv_x);
    checkLogic(inputArrayp + 1, 3, sv_x);
    checkLogic(inputArrayp + 1, 6, sv_z);
    checkLogic(inoutArrayp, 3, sv_z);
    checkLogic(inoutArrayp + 1, 3, sv_x);
    for (int bit = 0; bit < 7; ++bit) checkLogic(inputStructp, bit, expected7[bit]);
    static constexpr svLogic inputUnion[] = {sv_0, sv_1, sv_0, sv_x, sv_1, sv_0, sv_z};
    for (int bit = 0; bit < 7; ++bit) checkLogic(inoutUnionp, bit, inputUnion[bit]);
    static constexpr svLogic inputMatrix[] = {sv_1, sv_x, sv_0, sv_0, sv_1, sv_z,
                                              sv_0, sv_z, sv_1, sv_1, sv_0, sv_x};
    for (int bit = 0; bit < 12; ++bit) {
        checkLogic(inputMatrixp + bit / 3, bit % 3, inputMatrix[bit]);
        checkLogic(inoutMatrixp + bit / 3, bit % 3, inputMatrix[bit]);
    }

    setPattern(output65p, 65);
    setPattern(inout65p, 65);
    setArrayPattern(outputArrayp, 2, 7);
    setArrayPattern(inoutArrayp, 2, 7);
    setPattern(outputStructp, 7);
    setArrayPattern(outputMatrixp, 4, 3);
    setArrayPattern(inoutMatrixp, 4, 3);
    *output1p = sv_z;
    *inout1p = sv_x;

    static constexpr svLogic result7[] = {sv_1, sv_x, sv_z, sv_0, sv_1, sv_x, sv_z};
    for (int bit = 0; bit < 7; ++bit) {
        svPutBitselLogic(output7p, bit, result7[bit]);
        svPutBitselLogic(inout7p, bit, result7[bit]);
        svPutBitselLogic(inoutUnionp, bit, result7[bit]);
    }

    svLogicVecVal exportInput7[1]{};
    svLogicVecVal exportInputArray[2]{};
    svLogicVecVal exportOutput7[1]{};
    svLogicVecVal exportOutputArray[2]{};
    svLogicVecVal exportInout65[3]{};
    svLogicVecVal exportInputStruct[1]{};
    svLogicVecVal exportOutputStruct[1]{};
    svLogicVecVal exportInoutUnion[1]{};
    svLogicVecVal exportInputMatrix[4]{};
    svLogicVecVal exportOutputMatrix[4]{};
    svLogicVecVal exportInoutMatrix[4]{};
    for (int bit = 0; bit < 7; ++bit) svPutBitselLogic(exportInput7, bit, expected7[bit]);
    for (int bit = 0; bit < 7; ++bit) {
        svPutBitselLogic(exportInputArray, bit, expected7[bit]);
    }
    static constexpr svLogic inputArray1[] = {sv_0, sv_1, sv_0, sv_x, sv_1, sv_0, sv_z};
    for (int bit = 0; bit < 7; ++bit) {
        svPutBitselLogic(exportInputArray + 1, bit, inputArray1[bit]);
    }
    setPattern(exportInout65, 65);
    for (int bit = 0; bit < 7; ++bit) {
        svPutBitselLogic(exportInputStruct, bit, expected7[bit]);
        svPutBitselLogic(exportInoutUnion, bit, inputUnion[bit]);
    }
    for (int bit = 0; bit < 12; ++bit) {
        svPutBitselLogic(exportInputMatrix + bit / 3, bit % 3, inputMatrix[bit]);
        svPutBitselLogic(exportInoutMatrix + bit / 3, bit % 3, inputMatrix[bit]);
    }
    svLogic exportOutput1 = sv_0;
    dpi_fourstate_export(exportInput7, sv_z, exportInputArray, exportOutput7, &exportOutput1,
                         exportOutputArray, exportInout65, exportInputStruct, exportOutputStruct,
                         exportInoutUnion, exportInputMatrix, exportOutputMatrix,
                         exportInoutMatrix);
    if (dpi_fourstate_export_return(0) != sv_x) std::abort();
    if (dpi_fourstate_export_return(1) != sv_z) std::abort();
    for (int bit = 0; bit < 7; ++bit) checkLogic(exportOutput7, bit, result7[bit]);
    if (exportOutput1 != sv_x) std::abort();
    static constexpr svLogic array0[] = {sv_0, sv_1, sv_x, sv_z, sv_0, sv_1, sv_x};
    static constexpr svLogic array1[] = {sv_z, sv_0, sv_1, sv_x, sv_z, sv_0, sv_1};
    for (int bit = 0; bit < 7; ++bit) {
        checkLogic(exportOutputArray, bit, array0[bit]);
        checkLogic(exportOutputArray + 1, bit, array1[bit]);
        checkLogic(exportOutputStruct, bit, array0[bit]);
        checkLogic(exportInoutUnion, bit, result7[bit]);
    }
    for (int bit = 0; bit < 65; ++bit) checkLogic(exportInout65, bit, sv_z);
    for (int bit = 0; bit < 12; ++bit) {
        static constexpr svLogic pattern[] = {sv_0, sv_1, sv_x, sv_z};
        checkLogic(exportOutputMatrix + bit / 3, bit % 3, pattern[bit % 4]);
        checkLogic(exportInoutMatrix + bit / 3, bit % 3, pattern[bit % 4]);
    }
}
