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
// V3Unknown's Transformations:
//
// Each module:
//      TBD: Eliminate tristates by adding __in, __inen, __en wires in parallel
//          Need __en in changed list if a signal is on the LHS of a assign
//      Constants:
//          RHS, Replace 5'bx_1_x with a module global we init to a random value
//              CONST(5'bx_1_x) -> VARREF(_{numberedtemp})
//                              -> VAR(_{numberedtemp})
//                              -> INITIAL(VARREF(_{numberedtemp}),
//                                         OR(5'bx_1_x,AND(random,5'b0_1_x))
//              OPTIMIZE: Must not collapse this initial back into the equation.
//
//*************************************************************************

#include "V3PchAstNoMT.h"  // VL_MT_DISABLED_CODE_UNIT

#include "V3Unknown.h"

#include "V3Const.h"
#include "V3LiftExpr.h"
#include "V3LinkLValue.h"
#include "V3Stats.h"
#include "V3UniqueNames.h"

VL_DEFINE_DEBUG_FUNCTIONS;

//######################################################################

namespace {

struct FourStateShadow final {
    AstVar* unknownp = nullptr;  // One for every X or Z bit
    AstVar* zp = nullptr;  // One for every Z bit (and therefore also present in unknownp)
};

using FourStateShadowMap = std::unordered_map<const AstVar*, FourStateShadow>;

static bool isQueuePopMethod(VCMethod method) {
    return method == VCMethod::ARRAY_POP_BACK || method == VCMethod::ARRAY_POP_FRONT
           || method == VCMethod::DYN_POP || method == VCMethod::DYN_POP_FRONT;
}

static bool isQueuePushMethod(VCMethod method) {
    return method == VCMethod::ARRAY_PUSH_BACK || method == VCMethod::ARRAY_PUSH_FRONT
           || method == VCMethod::DYN_PUSH || method == VCMethod::DYN_PUSH_FRONT;
}

static AstNodeExpr* resizeToTwoStateBits(AstNodeExpr* exprp, int width) {
    FileLine* const flp = exprp->fileline();
    if (exprp->width() < width) {
        exprp = new AstExtend{flp, exprp, width};
    } else if (exprp->width() > width) {
        exprp = new AstSel{flp, exprp, 0, width};
    }
    exprp->dtypeSetBitSized(width, VSigning::UNSIGNED);
    return exprp;
}

static AstConst* newBitMaskConst(FileLine* flp, int width, bool ones) {
    V3Number num{flp, width, 0};
    if (ones) {
        num.setAllBits1();
    } else {
        num.setAllBits0();
    }
    return new AstConst{flp, num};
}

template <typename T_LeafBuilder>
static AstNodeExpr* buildFixedUnpackedElementwiseAnd(const AstNodeExpr* lhsp,
                                                     const AstNodeExpr* rhsp,
                                                     const T_LeafBuilder& leafBuilder) {
    const AstUnpackArrayDType* const lhsDTypep
        = VN_CAST(lhsp->dtypep()->skipRefp(), UnpackArrayDType);
    if (!lhsDTypep) return leafBuilder(lhsp, rhsp);

    const AstUnpackArrayDType* const rhsDTypep
        = VN_CAST(rhsp->dtypep()->skipRefp(), UnpackArrayDType);
    UASSERT_OBJ(rhsDTypep && lhsDTypep->elementsConst() == rhsDTypep->elementsConst(), lhsp,
                "Mismatched fixed-unpacked operands after width checking");

    FileLine* const flp = lhsp->fileline();
    AstNodeExpr* resultp = nullptr;
    for (int index = 0; index < lhsDTypep->elementsConst(); ++index) {
        // V3Width has already normalized fixed-unpacked selects to C++ storage indices.  New
        // selects created here are post-width, so use the normalized index on both operands.
        AstNodeExpr* const lhsElementp
            = new AstArraySel{flp, const_cast<AstNodeExpr*>(lhsp)->cloneTreePure(false), index};
        AstNodeExpr* const rhsElementp
            = new AstArraySel{flp, const_cast<AstNodeExpr*>(rhsp)->cloneTreePure(false), index};
        AstNodeExpr* const equalp
            = buildFixedUnpackedElementwiseAnd(lhsElementp, rhsElementp, leafBuilder);
        resultp
            = resultp ? static_cast<AstNodeExpr*>(new AstLogAnd{flp, resultp, equalp}) : equalp;
    }
    UASSERT_OBJ(resultp, lhsp, "Empty fixed-unpacked array comparison");
    return resultp;
}

static AstAssocArrayDType* newAssocMaskDType(const AstNodeExpr* exprp) {
    const AstAssocArrayDType* const sourcep = VN_AS(exprp->dtypep()->skipRefp(), AssocArrayDType);
    const AstNodeDType* const leafp = sourcep->subDTypep()->skipRefp();
    AstNodeDType* const maskLeafp
        = v3Global.rootp()->findBitDType(leafp->width(), leafp->width(), VSigning::UNSIGNED);
    AstAssocArrayDType* const maskDTypep
        = new AstAssocArrayDType{exprp->fileline(), maskLeafp, sourcep->keyDTypep()};
    v3Global.rootp()->typeTablep()->addTypesp(maskDTypep);
    return maskDTypep;
}

static AstVar* fourStateLValueBaseVar(const AstNodeExpr* exprp) {
    if (const AstVarXRef* const refp = VN_CAST(exprp, VarXRef)) return refp->varp();
    if (const AstVarRef* const refp = VN_CAST(exprp, VarRef)) return refp->varp();
    if (const AstMemberSel* const selp = VN_CAST(exprp, MemberSel)) return selp->varp();
    if (const AstArraySel* const selp = VN_CAST(exprp, ArraySel)) {
        return fourStateLValueBaseVar(selp->fromp());
    }
    if (const AstAssocSel* const selp = VN_CAST(exprp, AssocSel)) {
        return fourStateLValueBaseVar(selp->fromp());
    }
    if (const AstSel* const selp = VN_CAST(exprp, Sel)) {
        return fourStateLValueBaseVar(selp->fromp());
    }
    if (const AstCMethodHard* const methodp = VN_CAST(exprp, CMethodHard)) {
        if (methodp->method() == VCMethod::ARRAY_AT || methodp->method() == VCMethod::ARRAY_AT_BACK
            || methodp->method() == VCMethod::ARRAY_AT_WRITE
            || methodp->method() == VCMethod::DYN_AT_WRITE_APPEND
            || methodp->method() == VCMethod::DYN_AT_WRITE_APPEND_BACK) {
            return fourStateLValueBaseVar(methodp->fromp());
        }
    }
    return nullptr;
}

static AstNodeExpr* cloneFourStateShadowLValue(const AstNodeExpr* exprp, AstVar* shadowp,
                                               bool allowFourStateIndex) {
    if (const AstVarXRef* const refp = VN_CAST(exprp, VarXRef)) {
        AstVarXRef* const newp
            = new AstVarXRef{exprp->fileline(), shadowp, refp->dotted(), VAccess::WRITE};
        newp->inlinedDots(refp->inlinedDots());
        newp->containsGenBlock(refp->containsGenBlock());
        return newp;
    }
    if (const AstVarRef* const refp = VN_CAST(exprp, VarRef)) {
        return new AstVarRef{exprp->fileline(), refp->classOrPackagep(), shadowp, VAccess::WRITE};
    }
    if (const AstMemberSel* const selp = VN_CAST(exprp, MemberSel)) {
        if (!selp->fromp()->isPure()) return nullptr;
        AstMemberSel* const newp
            = new AstMemberSel{exprp->fileline(), selp->fromp()->cloneTreePure(false), shadowp};
        newp->access(VAccess::WRITE);
        return newp;
    }
    if (const AstArraySel* const selp = VN_CAST(exprp, ArraySel)) {
        if (!selp->bitp()->isPure()) return nullptr;
        AstNodeExpr* const fromp
            = cloneFourStateShadowLValue(selp->fromp(), shadowp, allowFourStateIndex);
        if (!fromp) return nullptr;
        return new AstArraySel{exprp->fileline(), fromp, selp->bitp()->cloneTreePure(false)};
    }
    if (const AstAssocSel* const selp = VN_CAST(exprp, AssocSel)) {
        if (!selp->bitp()->isPure()) return nullptr;
        AstNodeExpr* const fromp
            = cloneFourStateShadowLValue(selp->fromp(), shadowp, allowFourStateIndex);
        if (!fromp) return nullptr;
        return new AstAssocSel{exprp->fileline(), fromp, selp->bitp()->cloneTreePure(false)};
    }
    if (const AstSel* const selp = VN_CAST(exprp, Sel)) {
        const AstConst* const indexp = VN_CAST(selp->lsbp(), Const);
        if (!selp->lsbp()->isPure()) return nullptr;
        if (!allowFourStateIndex && selp->lsbp()->dtypep()->isFourstate()
            && (!indexp || indexp->num().isFourState())) {
            return nullptr;
        }
        AstNodeExpr* const fromp
            = cloneFourStateShadowLValue(selp->fromp(), shadowp, allowFourStateIndex);
        if (!fromp) return nullptr;
        return new AstSel{exprp->fileline(), fromp, selp->lsbp()->cloneTreePure(false),
                          selp->widthConst()};
    }
    if (const AstCMethodHard* const methodp = VN_CAST(exprp, CMethodHard)) {
        if (methodp->method() != VCMethod::ARRAY_AT && methodp->method() != VCMethod::ARRAY_AT_BACK
            && methodp->method() != VCMethod::ARRAY_AT_WRITE
            && methodp->method() != VCMethod::DYN_AT_WRITE_APPEND
            && methodp->method() != VCMethod::DYN_AT_WRITE_APPEND_BACK) {
            return nullptr;
        }
        if (!methodp->pinsp() || methodp->pinsp()->nextp() || !methodp->pinsp()->isPure()) {
            return nullptr;
        }
        AstNodeExpr* const fromp
            = cloneFourStateShadowLValue(methodp->fromp(), shadowp, allowFourStateIndex);
        if (!fromp) return nullptr;
        AstCMethodHard* const newp = new AstCMethodHard{
            exprp->fileline(), fromp, methodp->method(), methodp->pinsp()->cloneTreePure(false)};
        newp->dtypeSetBitSized(exprp->width(), VSigning::UNSIGNED);
        newp->didWidth(true);
        newp->protect(false);
        return newp;
    }
    return nullptr;
}

// Create a compact two-mask domain for packed four-state variables. The ordinary Verilated
// value remains the fast two-state payload; these masks are only emitted with --fourstate and
// let assertion truth, sampled-value functions, $isunknown, and case equality retain X/Z.
// Fixed unpacked dimensions use the same shape for both masks, so an element select remains a
// normal AstArraySel and does not require flattening the user's storage. A one-dimensional
// dynamic array, queue, or associative array of packed integral, packed-array, or packed
// struct/union elements similarly owns a dynamic mask container. Nested dynamically sized or
// unpacked element storage is intentionally left for later stages.
class FourStateShadowPrepVisitor final : public VNVisitor {
    FourStateShadowMap& m_shadows;
    const bool m_createMissing;
    V3UniqueNames m_unknownNames{"__VfourstateUnknown"};
    V3UniqueNames m_zNames{"__VfourstateZ"};
    AstNodeModule* m_modp = nullptr;
    AstNodeFTask* m_ftaskp = nullptr;
    std::vector<std::pair<AstVar*, FourStateShadow>>* m_pendingp = nullptr;
    AstBegin* m_beginp = nullptr;
    std::vector<std::pair<AstVar*, FourStateShadow>>* m_localPendingp = nullptr;

    static AstConst* maskConst(FileLine* flp, int width, bool ones) {
        return newBitMaskConst(flp, width, ones);
    }

    static bool isSupportedStorageDType(const AstNodeDType* dtypep) {
        dtypep = dtypep->skipRefp();
        while (const AstUnpackArrayDType* const arrayp = VN_CAST(dtypep, UnpackArrayDType)) {
            dtypep = arrayp->subDTypep()->skipRefp();
        }
        if (const AstDynArrayDType* const arrayp = VN_CAST(dtypep, DynArrayDType)) {
            dtypep = arrayp->subDTypep()->skipRefp();
            if (VN_IS(dtypep, UnpackArrayDType) || VN_IS(dtypep, DynArrayDType)
                || VN_IS(dtypep, QueueDType) || VN_IS(dtypep, AssocArrayDType)) {
                return false;
            }
        } else if (const AstQueueDType* const arrayp = VN_CAST(dtypep, QueueDType)) {
            dtypep = arrayp->subDTypep()->skipRefp();
            if (VN_IS(dtypep, UnpackArrayDType) || VN_IS(dtypep, DynArrayDType)
                || VN_IS(dtypep, QueueDType) || VN_IS(dtypep, AssocArrayDType)) {
                return false;
            }
        } else if (const AstAssocArrayDType* const arrayp = VN_CAST(dtypep, AssocArrayDType)) {
            dtypep = arrayp->subDTypep()->skipRefp();
            if (VN_IS(dtypep, UnpackArrayDType) || VN_IS(dtypep, DynArrayDType)
                || VN_IS(dtypep, QueueDType) || VN_IS(dtypep, AssocArrayDType)) {
                return false;
            }
        }
        const AstBasicDType* const basicp = dtypep->isCompound() ? nullptr : dtypep->basicp();
        return basicp && basicp->isFourstate() && dtypep->width() > 0;
    }

    static AstVar* newMaskVar(AstVar* sourcep, VVarType varType, const string& name) {
        const AstNodeDType* const dtypep = sourcep->dtypep()->skipRefp();
        AstVar* varp = nullptr;
        if (const AstDynArrayDType* const arrayp = VN_CAST(dtypep, DynArrayDType)) {
            const AstNodeDType* const leafp = arrayp->subDTypep()->skipRefp();
            AstNodeDType* const maskLeafp = v3Global.rootp()->findBitDType(
                leafp->width(), leafp->width(), VSigning::UNSIGNED);
            AstDynArrayDType* const maskDTypep
                = new AstDynArrayDType{sourcep->fileline(), maskLeafp};
            v3Global.rootp()->typeTablep()->addTypesp(maskDTypep);
            varp = new AstVar{sourcep->fileline(), varType, name, maskDTypep};
        } else if (const AstQueueDType* const arrayp = VN_CAST(dtypep, QueueDType)) {
            const AstNodeDType* const leafp = arrayp->subDTypep()->skipRefp();
            AstNodeDType* const maskLeafp = v3Global.rootp()->findBitDType(
                leafp->width(), leafp->width(), VSigning::UNSIGNED);
            AstQueueDType* const maskDTypep = new AstQueueDType{
                sourcep->fileline(), maskLeafp,
                arrayp->boundp() ? arrayp->boundp()->cloneTreePure(false) : nullptr};
            v3Global.rootp()->typeTablep()->addTypesp(maskDTypep);
            varp = new AstVar{sourcep->fileline(), varType, name, maskDTypep};
        } else if (const AstAssocArrayDType* const arrayp = VN_CAST(dtypep, AssocArrayDType)) {
            const AstNodeDType* const leafp = arrayp->subDTypep()->skipRefp();
            AstNodeDType* const maskLeafp = v3Global.rootp()->findBitDType(
                leafp->width(), leafp->width(), VSigning::UNSIGNED);
            AstAssocArrayDType* const maskDTypep
                = new AstAssocArrayDType{sourcep->fileline(), maskLeafp, arrayp->keyDTypep()};
            v3Global.rootp()->typeTablep()->addTypesp(maskDTypep);
            varp = new AstVar{sourcep->fileline(), varType, name, maskDTypep};
        } else if (VN_IS(dtypep, UnpackArrayDType)) {
            std::vector<const AstUnpackArrayDType*> dimensions;
            const AstNodeDType* leafp = dtypep;
            while (const AstUnpackArrayDType* const arrayp = VN_CAST(leafp, UnpackArrayDType)) {
                dimensions.push_back(arrayp);
                leafp = arrayp->subDTypep()->skipRefp();
            }
            AstNodeDType* maskDTypep = v3Global.rootp()->findBitDType(
                leafp->width(), leafp->width(), VSigning::UNSIGNED);
            for (auto it = dimensions.rbegin(); it != dimensions.rend(); ++it) {
                AstRange* const rangep = (*it)->rangep()->cloneTreePure(false);
                maskDTypep = new AstUnpackArrayDType{sourcep->fileline(), maskDTypep, rangep};
                v3Global.rootp()->typeTablep()->addTypesp(maskDTypep);
            }
            varp = new AstVar{sourcep->fileline(), varType, name, maskDTypep};
        } else {
            varp = new AstVar{sourcep->fileline(), varType, name, VFlagBitPacked{},
                              sourcep->width()};
        }
        varp->fourStateMask(true);
        return varp;
    }

    static AstNode* maskInitAssignments(AstVar* sourcep, AstVar* maskp, bool ones) {
        FileLine* const flp = sourcep->fileline();
        const AstNodeDType* dtypep = sourcep->dtypep()->skipRefp();
        if (const AstDynArrayDType* const arrayp = VN_CAST(dtypep, DynArrayDType)) {
            AstCMethodHard* const callp = new AstCMethodHard{
                flp, new AstVarRef{flp, maskp, VAccess::WRITE}, VCMethod::DYN_DEFAULT_SET,
                maskConst(flp, arrayp->subDTypep()->width(), ones)};
            callp->dtypeSetVoid();
            callp->didWidth(true);
            callp->protect(false);
            return callp->makeStmt();
        }
        if (const AstQueueDType* const arrayp = VN_CAST(dtypep, QueueDType)) {
            AstCMethodHard* const callp = new AstCMethodHard{
                flp, new AstVarRef{flp, maskp, VAccess::WRITE}, VCMethod::DYN_DEFAULT_SET,
                maskConst(flp, arrayp->subDTypep()->width(), ones)};
            callp->dtypeSetVoid();
            callp->didWidth(true);
            callp->protect(false);
            return callp->makeStmt();
        }
        if (const AstAssocArrayDType* const arrayp = VN_CAST(dtypep, AssocArrayDType)) {
            AstCMethodHard* const callp = new AstCMethodHard{
                flp, new AstVarRef{flp, maskp, VAccess::WRITE}, VCMethod::ASSOC_DEFAULT_SET,
                maskConst(flp, arrayp->subDTypep()->width(), ones)};
            callp->dtypeSetVoid();
            callp->didWidth(true);
            callp->protect(false);
            return callp->makeStmt();
        }
        std::vector<int> dimensions;
        while (const AstUnpackArrayDType* const arrayp = VN_CAST(dtypep, UnpackArrayDType)) {
            dimensions.push_back(arrayp->elementsConst());
            dtypep = arrayp->subDTypep()->skipRefp();
        }
        if (dimensions.empty()) {
            return new AstAssign{flp, new AstVarRef{flp, maskp, VAccess::WRITE},
                                 maskConst(flp, sourcep->width(), ones)};
        }

        size_t total = 1;
        for (const int elements : dimensions) total *= static_cast<size_t>(elements);
        AstNode* initsp = nullptr;
        for (size_t flatIndex = 0; flatIndex < total; ++flatIndex) {
            AstNodeExpr* lhsp = new AstVarRef{flp, maskp, VAccess::WRITE};
            size_t stride = total;
            for (const int elements : dimensions) {
                stride /= static_cast<size_t>(elements);
                const int index
                    = static_cast<int>((flatIndex / stride) % static_cast<size_t>(elements));
                lhsp = new AstArraySel{flp, lhsp, index};
            }
            initsp = AstNode::addNext(
                initsp, new AstAssign{flp, lhsp, maskConst(flp, dtypep->width(), ones)});
        }
        return initsp;
    }

public:
    static AstNode* fixedUnpackedMaskInitAssignments(AstVar* sourcep, AstVar* maskp, bool ones) {
        return maskInitAssignments(sourcep, maskp, ones);
    }

private:
    void visit(AstNodeModule* nodep) override {
        // V3Fork already moves a source variable and its existing shadow variables into these
        // generated frames as one lifetime unit.  Re-preparing the generated class would treat
        // cloned task ports as new user class members while their shadow links still identify the
        // pre-clone ports.  Leave those frames to V3Fork's capture mapping.
        if (m_createMissing && VN_IS(nodep, Class)
            && nodep->name().find("__VDynScope_") != string::npos) {
            return;
        }
        VL_RESTORER(m_modp);
        VL_RESTORER(m_pendingp);
        m_modp = nodep;
        m_unknownNames.reset();
        m_zNames.reset();
        std::vector<std::pair<AstVar*, FourStateShadow>> pending;
        m_pendingp = &pending;
        iterateChildren(nodep);

        for (const auto& item : pending) {
            AstVar* const sourcep = item.first;
            AstVar* const unknownp = item.second.unknownp;
            AstVar* const zp = item.second.zp;
            FileLine* const flp = sourcep->fileline();
            const bool publicInput = sourcep->isIO() && sourcep->direction() == VDirection::INPUT;
            AstNode* initsp
                = maskInitAssignments(sourcep, unknownp, !publicInput && !sourcep->isNet());
            initsp = AstNode::addNext(
                initsp, maskInitAssignments(sourcep, zp, !publicInput && sourcep->isNet()));
            AstNode* const initialp
                = sourcep->isClassMember()
                      ? static_cast<AstNode*>(new AstInitialAutomatic{flp, initsp})
                      : static_cast<AstNode*>(new AstInitialStatic{flp, initsp});

            // Shadow initialization must precede declaration initializers as well as user
            // initial blocks. A declaration initializer or later procedural/continuous
            // assignment then overwrites both masks, just as it overwrites the ordinary value.
            if (AstNode* const afterp = nodep->stmtsp()) {
                AstNode* const restp = afterp->unlinkFrBackWithNext();
                nodep->addStmtsp(unknownp);
                nodep->addStmtsp(zp);
                nodep->addStmtsp(initialp);
                nodep->addStmtsp(restp);
            } else {
                nodep->addStmtsp(unknownp);
                nodep->addStmtsp(zp);
                nodep->addStmtsp(initialp);
            }
        }
    }
    void visit(AstNodeFTask* nodep) override {
        VL_RESTORER(m_ftaskp);
        m_ftaskp = nodep;

        // Task/function packed and fixed-unpacked ports need an explicit mask ABI.  The ordinary
        // value may be copied into a dynamic scope and then into a detached assertion process,
        // while an output/inout/ref must also return its masks to the caller.  Hidden ports let
        // the normal task and fork lowering apply the same direction and lifetime rules to all
        // three parts.  DPI import wrappers keep these hidden ports on their internal call only
        // and translate them to/from svLogicVecVal bval at the external ABI boundary.
        const bool dpiFourStateAbi = nodep->dpiImport() || nodep->dpiExport();
        if (m_createMissing && !VN_IS(nodep, Let) && !VN_IS(nodep, Property)
            && !VN_IS(nodep, Sequence)
            && (dpiFourStateAbi
                || (!nodep->taskPublic() && !nodep->prototype() && !nodep->isExternProto()
                    && !nodep->isExternDef()))) {
            std::vector<AstVar*> sources;
            if (AstVar* const returnp = VN_CAST(nodep->fvarp(), Var)) {
                const AstNodeDType* const dtypep = returnp->dtypep()->skipRefp();
                const AstBasicDType* const basicp
                    = dtypep->isCompound() ? nullptr : dtypep->basicp();
                if (!returnp->fourStateUnknownp() && !returnp->fourStateZp() && basicp
                    && basicp->isFourstate() && returnp->width() > 0) {
                    sources.push_back(returnp);
                }
            }
            AstVar* lastPortp = nullptr;
            for (AstNode* stmtp = nodep->stmtsp(); stmtp; stmtp = stmtp->nextp()) {
                AstVar* const varp = VN_CAST(stmtp, Var);
                if (!varp || (!varp->isIO() && !varp->isFuncReturn())) continue;
                lastPortp = varp;
                if (varp->fourStateUnknownp() || varp->fourStateZp()) { continue; }
                if (isSupportedStorageDType(varp->dtypep())) sources.push_back(varp);
            }
            AstVar* hiddenPortsp = nullptr;
            for (AstVar* const sourcep : sources) {
                AstVar* const unknownp = newMaskVar(sourcep, VVarType::BLOCKTEMP,
                                                    m_unknownNames.get(sourcep->name()));
                AstVar* const zp
                    = newMaskVar(sourcep, VVarType::BLOCKTEMP, m_zNames.get(sourcep->name()));
                for (AstVar* const maskp : {unknownp, zp}) {
                    const VDirection direction = sourcep->isFuncReturn()
                                                     ? VDirection{VDirection::OUTPUT}
                                                     : sourcep->direction();
                    const VDirection declDirection = sourcep->isFuncReturn()
                                                         ? VDirection{VDirection::OUTPUT}
                                                         : sourcep->declDirection();
                    maskp->direction(direction);
                    maskp->declDirection(declDirection);
                    maskp->funcLocal(true);
                    maskp->isInternal(true);
                    maskp->lifetime(sourcep->lifetime());
                    maskp->noReset(true);
                    maskp->trace(false);
                }
                sourcep->fourStateUnknownp(unknownp);
                sourcep->fourStateZp(zp);
                m_shadows.emplace(sourcep, FourStateShadow{unknownp, zp});
                hiddenPortsp = AstNode::addNext(hiddenPortsp, unknownp);
                hiddenPortsp = AstNode::addNext(hiddenPortsp, zp);
            }
            if (hiddenPortsp) {
                if (lastPortp) {
                    lastPortp->addNextHere(hiddenPortsp);
                } else if (AstNode* const afterp = nodep->stmtsp()) {
                    AstNode* const restp = afterp->unlinkFrBackWithNext();
                    nodep->addStmtsp(hiddenPortsp);
                    nodep->addStmtsp(restp);
                } else {
                    nodep->addStmtsp(hiddenPortsp);
                }
            }

            std::vector<AstVar*> localSources;
            AstVar* lastVarp = nullptr;
            for (AstNode* stmtp = nodep->stmtsp(); stmtp; stmtp = stmtp->nextp()) {
                AstVar* const varp = VN_CAST(stmtp, Var);
                if (!varp) continue;
                lastVarp = varp;
                if (varp->isIO() || varp->isFuncReturn() || !varp->lifetime().isAutomatic()
                    || varp->fourStateUnknownp() || varp->fourStateZp()) {
                    continue;
                }
                if (isSupportedStorageDType(varp->dtypep())) localSources.push_back(varp);
            }
            AstVar* localDeclsp = nullptr;
            AstNode* localInitsp = nullptr;
            for (AstVar* const sourcep : localSources) {
                AstVar* const unknownp = newMaskVar(sourcep, VVarType::BLOCKTEMP,
                                                    m_unknownNames.get(sourcep->name()));
                AstVar* const zp
                    = newMaskVar(sourcep, VVarType::BLOCKTEMP, m_zNames.get(sourcep->name()));
                for (AstVar* const maskp : {unknownp, zp}) {
                    maskp->funcLocal(true);
                    maskp->isInternal(true);
                    maskp->lifetime(sourcep->lifetime());
                    maskp->noReset(true);
                    maskp->trace(false);
                }
                sourcep->fourStateUnknownp(unknownp);
                sourcep->fourStateZp(zp);
                m_shadows.emplace(sourcep, FourStateShadow{unknownp, zp});
                localDeclsp = AstNode::addNext(localDeclsp, unknownp);
                localDeclsp = AstNode::addNext(localDeclsp, zp);
                localInitsp
                    = AstNode::addNext(localInitsp, maskInitAssignments(sourcep, unknownp, true));
                localInitsp
                    = AstNode::addNext(localInitsp, maskInitAssignments(sourcep, zp, false));
            }
            if (localDeclsp) {
                UASSERT_OBJ(lastVarp, nodep, "Four-state task masks require a source variable");
                AstNode::addNext(static_cast<AstNode*>(localDeclsp), localInitsp);
                lastVarp->addNextHere(localDeclsp);
            }
        }
        iterateChildren(nodep);
    }
    void visit(AstBegin* nodep) override {
        VL_RESTORER(m_beginp);
        VL_RESTORER(m_localPendingp);
        m_beginp = nodep;
        std::vector<std::pair<AstVar*, FourStateShadow>> pending;
        m_localPendingp = &pending;
        iterateChildren(nodep);

        AstNode* initsp = nullptr;
        for (const auto& item : pending) {
            AstVar* const sourcep = item.first;
            AstVar* const unknownp = item.second.unknownp;
            AstVar* const zp = item.second.zp;
            nodep->addDeclsp(unknownp);
            nodep->addDeclsp(zp);
            initsp = AstNode::addNext(initsp, maskInitAssignments(sourcep, unknownp, true));
            initsp = AstNode::addNext(initsp, maskInitAssignments(sourcep, zp, false));
        }
        if (initsp) {
            AstNode* const oldStmtsp
                = nodep->stmtsp() ? nodep->stmtsp()->unlinkFrBackWithNext() : nullptr;
            nodep->addStmtsp(initsp);
            nodep->addStmtsp(oldStmtsp);
        }
    }
    void visit(AstVar* nodep) override {
        if (!m_modp || !m_pendingp || nodep->isParam()) return;
        const AstNodeDType* const dtypep = nodep->dtypep()->skipRefp();
        if (!isSupportedStorageDType(dtypep)) return;
        const bool automaticLocal = m_beginp && m_localPendingp && nodep->lifetime().isAutomatic();

        // V3Fork moves automatic assertion locals and their shadows into a generated task.
        // A later read-only discovery pass must retain that association so assignment and
        // expression lowering use the per-invocation masks.  Do not create new task-local
        // shadows here: ordinary task argument/result mask transport is a separate ABI concern.
        if (nodep->fourStateUnknownp() && nodep->fourStateZp()) {
            m_shadows.emplace(nodep,
                              FourStateShadow{nodep->fourStateUnknownp(), nodep->fourStateZp()});
            return;
        }
        // Direct task/function locals and ports are handled by visit(AstNodeFTask), but nested
        // automatic block variables (including procedural assertion activation snapshots) are
        // not in that node's flat declaration list and need masks in their owning AstBegin.
        if (m_ftaskp && !automaticLocal) return;
        if (!m_createMissing) return;

        const VVarType shadowVarType = automaticLocal           ? VVarType::BLOCKTEMP
                                       : nodep->isClassMember() ? VVarType::MEMBER
                                                                : VVarType::MODULETEMP;
        AstVar* const unknownp
            = newMaskVar(nodep, shadowVarType, m_unknownNames.get(nodep->name()));
        AstVar* const zp = newMaskVar(nodep, shadowVarType, m_zNames.get(nodep->name()));
        unknownp->isInternal(true);
        unknownp->lifetime(nodep->lifetime().isNone() ? VLifetime{VLifetime::STATIC_EXPLICIT}
                                                      : nodep->lifetime());
        unknownp->noReset(true);
        unknownp->trace(false);
        zp->isInternal(true);
        zp->lifetime(nodep->lifetime().isNone() ? VLifetime{VLifetime::STATIC_EXPLICIT}
                                                : nodep->lifetime());
        zp->noReset(true);
        zp->trace(false);
        if (v3Global.opt.vpi() && nodep->isSigUserRdPublic()) {
            // VPI exposes the source as one four-state object.  Retain the hidden masks through
            // dead-code elimination, but do not set their user-public flags: they are metadata
            // for the source variable, not separately discoverable VPI variables.
            unknownp->sigPublic(true);
            zp->sigPublic(true);
        }
        if (nodep->isIO()) {
            for (AstVar* const maskp : {unknownp, zp}) {
                maskp->direction(nodep->direction());
                maskp->declDirection(nodep->declDirection());
                if (!v3Global.opt.libCreate().empty() && nodep->isPrimaryIO()) {
                    // Protect-library code accesses the shadow through the generated model
                    // object while transporting it across the SV boundary in svLogicVecVal.
                    maskp->primaryIO(true);
                }
            }
        }
        if (automaticLocal) {
            // An automatic block variable in a module procedure is later lifted by V3Begin
            // into module storage, whereas an automatic variable in a task/function remains a
            // C++ local.  Keep each mask in the same storage domain as its source; forcing the
            // masks function-local leaves lifted mask references without a vlSelf qualification.
            unknownp->funcLocal(m_ftaskp != nullptr);
            unknownp->lifetime(nodep->lifetime());
            zp->funcLocal(m_ftaskp != nullptr);
            zp->lifetime(nodep->lifetime());
        }
        FourStateShadow shadow{unknownp, zp};
        nodep->fourStateUnknownp(unknownp);
        nodep->fourStateZp(zp);
        m_shadows.emplace(nodep, shadow);
        if (automaticLocal) {
            m_localPendingp->emplace_back(nodep, shadow);
        } else {
            m_pendingp->emplace_back(nodep, shadow);
        }
    }
    void visit(AstNode* nodep) override { iterateChildren(nodep); }

public:
    FourStateShadowPrepVisitor(AstNetlist* nodep, FourStateShadowMap& shadows, bool createMissing)
        : m_shadows{shadows}
        , m_createMissing{createMissing} {
        iterate(nodep);
    }
};

// A packed four-state function result uses two hidden output arguments for its X and Z masks.
// Hoist a pure call into a value temporary before the containing procedural statement, so the
// function executes exactly once and the ordinary result plus both masks remain one atomic
// evaluation.  Keep an impure call in an AstExprStmt at its original expression position; the
// later expression-lifting pass then preserves conditional and short-circuit evaluation while
// sequencing the same atomic value/mask capture.  The later mask lowering can treat the value
// temporary like any other four-state variable.  Calls from function/task bodies use automatic
// locals; calls from module procedures use call-site-unique module temporaries, which are safe
// because a SystemVerilog function cannot suspend while producing the captured result.
class FourStateFunctionReturnPrepVisitor final : public VNVisitor {
    FourStateShadowMap& m_shadows;
    V3UniqueNames m_valueNames{"__VfourstateFuncValue"};
    V3UniqueNames m_unknownNames{"__VfourstateFuncUnknown"};
    V3UniqueNames m_zNames{"__VfourstateFuncZ"};
    AstNodeModule* m_modp = nullptr;
    AstNodeFTask* m_ftaskp = nullptr;
    AstNodeProcedure* m_procedurep = nullptr;
    AstSenItem* m_senItemp = nullptr;
    AstNodeStmt* m_stmtp = nullptr;
    AstBegin* m_beginp = nullptr;
    AstFork* m_forkp = nullptr;
    std::vector<AstVar*>* m_modulePendingp = nullptr;
    std::vector<AstVar*>* m_ftaskPendingp = nullptr;
    std::vector<AstVar*>* m_beginPendingp = nullptr;

    static bool hasNamedArg(const AstNodeFTaskRef* nodep, const string& name) {
        for (const AstArg* argp = nodep->argsp(); argp; argp = VN_AS(argp->nextp(), Arg)) {
            if (argp->name() == name) return true;
        }
        return false;
    }

    void visit(AstNodeModule* nodep) override {
        if (VN_IS(nodep, Class)) return;
        VL_RESTORER(m_modp);
        VL_RESTORER(m_modulePendingp);
        m_modp = nodep;
        m_valueNames.reset();
        m_unknownNames.reset();
        m_zNames.reset();
        std::vector<AstVar*> pending;
        m_modulePendingp = &pending;
        iterateChildren(nodep);
        for (AstVar* const varp : pending) nodep->addStmtsp(varp);
    }
    void visit(AstNodeFTask* nodep) override {
        VL_RESTORER(m_ftaskp);
        VL_RESTORER(m_ftaskPendingp);
        m_ftaskp = nodep;
        std::vector<AstVar*> pending;
        m_ftaskPendingp = &pending;
        iterateChildren(nodep);
        for (AstVar* const varp : pending) nodep->addStmtsp(varp);
    }
    void visit(AstNodeProcedure* nodep) override {
        VL_RESTORER(m_procedurep);
        m_procedurep = nodep;
        iterateChildren(nodep);
    }
    void visit(AstSenItem* nodep) override {
        VL_RESTORER(m_senItemp);
        m_senItemp = nodep;
        iterateChildren(nodep);
    }
    void visit(AstBegin* nodep) override {
        VL_RESTORER(m_beginp);
        VL_RESTORER(m_beginPendingp);
        m_beginp = nodep;
        std::vector<AstVar*> pending;
        m_beginPendingp = &pending;
        iterateChildren(nodep);
        for (AstVar* const varp : pending) nodep->addDeclsp(varp);
    }
    void visit(AstFork* nodep) override {
        VL_RESTORER(m_forkp);
        m_forkp = nodep;
        iterateChildren(nodep);
    }
    void visit(AstNodeStmt* nodep) override {
        VL_RESTORER(m_stmtp);
        m_stmtp = nodep;
        iterateChildren(nodep);
    }
    void visit(AstNodeFTaskRef* nodep) override {
        iterateChildren(nodep);  // Hoist nested argument calls first.
        if ((!VN_IS(nodep, FuncRef) && !VN_IS(nodep, MethodCall)) || !nodep->taskp()) return;
        AstVar* const returnp = VN_CAST(nodep->taskp()->fvarp(), Var);
        if (!returnp || !returnp->fourStateUnknownp() || !returnp->fourStateZp()) return;
        AstVar* const returnUnknownp = returnp->fourStateUnknownp();
        AstVar* const returnZp = returnp->fourStateZp();
        if (hasNamedArg(nodep, returnUnknownp->name()) && hasNamedArg(nodep, returnZp->name())) {
            return;  // The first preparation pass already hoisted this call.
        }
        UASSERT_OBJ(m_modp, nodep, "Four-state function return without a module");
        const bool pure = nodep->isPure();

        FileLine* const flp = nodep->fileline();
        const bool automaticBegin = m_beginp && m_forkp;
        const bool automaticLocal = automaticBegin || m_ftaskp;
        const VVarType varType = automaticLocal ? VVarType::BLOCKTEMP : VVarType::MODULETEMP;
        AstVar* const valuep = new AstVar{flp, varType, m_valueNames.get(nodep), nodep->dtypep()};
        AstVar* const unknownp = new AstVar{flp, varType, m_unknownNames.get(nodep),
                                            VFlagBitPacked{}, nodep->width()};
        AstVar* const zp
            = new AstVar{flp, varType, m_zNames.get(nodep), VFlagBitPacked{}, nodep->width()};
        for (AstVar* const varp : {valuep, unknownp, zp}) {
            varp->isInternal(true);
            varp->noReset(true);
            varp->trace(false);
            if (automaticLocal) {
                varp->funcLocal(true);
                varp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
                if (automaticBegin) {
                    m_beginPendingp->push_back(varp);
                } else {
                    m_ftaskPendingp->push_back(varp);
                }
            } else {
                m_modulePendingp->push_back(varp);
            }
        }
        valuep->fourStateUnknownp(unknownp);
        valuep->fourStateZp(zp);
        m_shadows.emplace(valuep, FourStateShadow{unknownp, zp});

        AstVarRef* const unknownRefp = new AstVarRef{flp, unknownp, VAccess::WRITE};
        AstVarRef* const zRefp = new AstVarRef{flp, zp, VAccess::WRITE};
        V3LinkLValue::linkLValueSet(unknownRefp);
        V3LinkLValue::linkLValueSet(zRefp);
        nodep->addArgsp(new AstArg{flp, returnUnknownp->name(), unknownRefp});
        nodep->addArgsp(new AstArg{flp, returnZp->name(), zRefp});

        VNRelinker relinker;
        AstNodeFTaskRef* const callp = nodep->unlinkFrBack(&relinker);
        AstAssign* const callAssignp
            = new AstAssign{flp, new AstVarRef{flp, valuep, VAccess::WRITE}, callp};
        // The hidden output arguments already write the two shadows as part of this call.
        callAssignp->fourStateShadowsAdded(true);
        AstVarRef* const valueRefp = new AstVarRef{flp, valuep, VAccess::READ};
        if (m_senItemp) {
            // A sensitivity expression has no preceding statement position.  Keep the call
            // and its three-part result snapshot in an expression-local wrapper; the
            // four-state sensitivity lowering below turns that snapshot into one encoded
            // transition value for the scheduler.
            relinker.relink(new AstExprStmt{flp, callAssignp, valueRefp});
        } else if (pure && m_stmtp && (m_procedurep || m_ftaskp)) {
            relinker.relink(valueRefp);
            m_stmtp->addHereThisAsNext(callAssignp);
        } else {
            // AstExprStmt is evaluated only if control reaches this exact expression.  This is
            // required for calls in module expressions such as instance pins, which have no
            // preceding procedural statement position.  It also preserves selected-arm and
            // short-circuit semantics for impure procedural calls.
            relinker.relink(new AstExprStmt{flp, callAssignp, valueRefp});
        }
    }
    void visit(AstNode* nodep) override { iterateChildren(nodep); }

public:
    FourStateFunctionReturnPrepVisitor(AstNetlist* nodep, FourStateShadowMap& shadows)
        : m_shadows{shadows} {
        iterate(nodep);
    }
};

static AstConst* newFourStateValueWithoutZ(const AstConst* constp) {
    V3Number zMask{constp->fileline(), constp->width(), 0};
    zMask.opBitsZ(constp->num());
    V3Number nonZ{constp->fileline(), constp->width(), 0};
    nonZ.opNot(zMask);
    V3Number value{constp->fileline(), constp->width(), 0};
    value.opAnd(constp->num(), nonZ);
    return new AstConst{constp->fileline(), value};
}

class FourStateZSanitizeVisitor final : public VNVisitor {
    void visit(AstConst* nodep) override {
        if (!nodep->num().hasZ()) return;
        AstConst* const newp = newFourStateValueWithoutZ(nodep);
        nodep->replaceWith(newp);
        VL_DO_DANGLING(pushDeletep(nodep), nodep);
    }
    void visit(AstNode* nodep) override { iterateChildren(nodep); }

public:
    explicit FourStateZSanitizeVisitor(AstNodeExpr* nodep) { iterate(nodep); }
};

static AstNodeExpr* cloneFourStateValueWithoutZ(const AstNodeExpr* exprp,
                                                bool requirePure = true) {
    if (const AstConst* const constp = VN_CAST(exprp, Const)) {
        return newFourStateValueWithoutZ(constp);
    }
    AstNodeExpr* const clonep = requirePure ? const_cast<AstNodeExpr*>(exprp)->cloneTreePure(false)
                                            : const_cast<AstNodeExpr*>(exprp)->cloneTree(false);
    { FourStateZSanitizeVisitor{clonep}; }
    return clonep;
}

static AstConst* newFourStateKnownPayload(const AstConst* constp) {
    V3Number value{constp->fileline(), constp->width(), 0};
    value.opBitsOne(constp->num());
    return new AstConst{constp->fileline(), value};
}

class FourStateKnownPayloadVisitor final : public VNVisitor {
    void visit(AstConst* nodep) override {
        if (!nodep->num().isFourState()) return;
        AstConst* const newp = newFourStateKnownPayload(nodep);
        nodep->replaceWith(newp);
        VL_DO_DANGLING(pushDeletep(nodep), nodep);
    }
    void visit(AstNode* nodep) override { iterateChildren(nodep); }

public:
    explicit FourStateKnownPayloadVisitor(AstNodeExpr* nodep) { iterate(nodep); }
};

static AstNodeExpr* cloneFourStateKnownPayload(const AstNodeExpr* exprp) {
    if (const AstConst* const constp = VN_CAST(exprp, Const)) {
        return newFourStateKnownPayload(constp);
    }
    AstNodeExpr* const clonep = const_cast<AstNodeExpr*>(exprp)->cloneTreePure(false);
    { FourStateKnownPayloadVisitor{clonep}; }
    return clonep;
}

class FourStatePreTristateVisitor final : public VNVisitor {
    const FourStateShadowMap& m_shadows;

    enum class MaskKind : uint8_t { UNKNOWN, Z };

    static AstConst* maskConst(const AstNodeExpr* exprp, bool ones) {
        V3Number num{exprp->fileline(), exprp->width(), 0};
        if (ones) num.setAllBits1();
        return new AstConst{exprp->fileline(), num};
    }

    FourStateShadow findShadow(const AstVar* varp) const {
        const auto it = m_shadows.find(varp);
        if (it != m_shadows.end()) return it->second;
        return FourStateShadow{varp->fourStateUnknownp(), varp->fourStateZp()};
    }

    AstNodeExpr* truthUnknown(const AstNodeExpr* exprp) const {
        FileLine* const flp = exprp->fileline();
        AstNodeExpr* const unknownp = mask(exprp, MaskKind::UNKNOWN);
        AstNodeExpr* const knownOnep
            = new AstRedOr{flp, new AstAnd{flp, cloneFourStateValueWithoutZ(exprp),
                                           new AstNot{flp, unknownp->cloneTreePure(false)}}};
        return new AstLogAnd{flp, new AstRedOr{flp, unknownp}, new AstLogNot{flp, knownOnep}};
    }

    AstNodeExpr* truthKnownTrue(const AstNodeExpr* exprp) const {
        FileLine* const flp = exprp->fileline();
        AstNodeExpr* const unknownp = mask(exprp, MaskKind::UNKNOWN);
        return new AstRedOr{
            flp, new AstAnd{flp, cloneFourStateValueWithoutZ(exprp), new AstNot{flp, unknownp}}};
    }

    AstNodeExpr* truthKnownFalse(const AstNodeExpr* exprp) const {
        FileLine* const flp = exprp->fileline();
        AstNodeExpr* const unknownp = mask(exprp, MaskKind::UNKNOWN);
        AstNodeExpr* const knownOnep
            = new AstRedOr{flp, new AstAnd{flp, cloneFourStateValueWithoutZ(exprp),
                                           new AstNot{flp, unknownp->cloneTreePure(false)}}};
        return new AstLogAnd{flp, new AstLogNot{flp, new AstRedOr{flp, unknownp}},
                             new AstLogNot{flp, knownOnep}};
    }

    AstNodeExpr* reductionAndUnknown(const AstNodeExpr* exprp) const {
        FileLine* const flp = exprp->fileline();
        AstNodeExpr* const unknownp = mask(exprp, MaskKind::UNKNOWN);
        AstNodeExpr* const knownZerop = new AstRedOr{
            flp, new AstAnd{flp, new AstNot{flp, cloneFourStateValueWithoutZ(exprp)},
                            new AstNot{flp, unknownp->cloneTreePure(false)}}};
        return new AstLogAnd{flp, new AstRedOr{flp, unknownp}, new AstLogNot{flp, knownZerop}};
    }

    AstNodeExpr* shiftMask(const AstNodeBiop* shiftp, MaskKind kind) const {
        FileLine* const flp = shiftp->fileline();
        AstNodeExpr* const lhsMaskp = mask(shiftp->lhsp(), kind);
        AstNodeExpr* const rhsValuep = cloneFourStateValueWithoutZ(shiftp->rhsp());
        AstNodeExpr* shiftedp = nullptr;
        if (VN_IS(shiftp, ShiftL)) {
            shiftedp = new AstShiftL{flp, lhsMaskp, rhsValuep, shiftp->width()};
        } else if (VN_IS(shiftp, ShiftR)) {
            shiftedp = new AstShiftR{flp, lhsMaskp, rhsValuep, shiftp->width()};
        } else {
            UASSERT_OBJ(VN_IS(shiftp, ShiftRS), shiftp, "Unexpected four-state shift");
            shiftedp = new AstShiftRS{flp, lhsMaskp, rhsValuep, shiftp->width()};
        }
        return new AstCond{flp, new AstRedOr{flp, mask(shiftp->rhsp(), MaskKind::UNKNOWN)},
                           maskConst(shiftp, kind == MaskKind::UNKNOWN), shiftedp};
    }

    AstNodeExpr* wildEqUnknown(const AstNodeBiop* nodep) const {
        FileLine* const flp = nodep->fileline();
        AstNodeExpr* const lUnknownp = mask(nodep->lhsp(), MaskKind::UNKNOWN);
        AstNodeExpr* const rUnknownp = mask(nodep->rhsp(), MaskKind::UNKNOWN);
        AstNodeExpr* const carep = new AstNot{flp, rUnknownp};
        AstNodeExpr* const unknownRelevantp
            = new AstAnd{flp, lUnknownp->cloneTreePure(false), carep->cloneTreePure(false)};
        AstNodeExpr* const knownMismatchp
            = new AstAnd{flp,
                         new AstAnd{flp,
                                    new AstXor{flp, cloneFourStateValueWithoutZ(nodep->lhsp()),
                                               cloneFourStateValueWithoutZ(nodep->rhsp())},
                                    carep},
                         new AstNot{flp, lUnknownp}};
        return new AstLogAnd{flp, new AstRedOr{flp, unknownRelevantp},
                             new AstLogNot{flp, new AstRedOr{flp, knownMismatchp}}};
    }

    AstNodeExpr* wildEqKnown(const AstNodeExpr* lhsp, const AstNodeExpr* rhsp) const {
        FileLine* const flp = lhsp->fileline();
        AstNodeExpr* const lUnknownp = mask(lhsp, MaskKind::UNKNOWN);
        AstNodeExpr* const rUnknownp = mask(rhsp, MaskKind::UNKNOWN);
        AstNodeExpr* const carep = new AstNot{flp, rUnknownp};
        AstNodeExpr* const unknownRelevantp
            = new AstAnd{flp, lUnknownp->cloneTreePure(false), carep->cloneTreePure(false)};
        AstNodeExpr* const knownMismatchp
            = new AstAnd{flp,
                         new AstAnd{flp,
                                    new AstXor{flp, cloneFourStateValueWithoutZ(lhsp),
                                               cloneFourStateValueWithoutZ(rhsp)},
                                    carep},
                         new AstNot{flp, lUnknownp}};
        return new AstLogNot{flp,
                             new AstRedOr{flp, new AstOr{flp, knownMismatchp, unknownRelevantp}}};
    }

    AstNodeExpr* wildEq(const AstNodeBiop* nodep, bool neq) const {
        FileLine* const flp = nodep->fileline();
        AstNodeExpr* const unknownp = wildEqUnknown(nodep);
        AstNodeExpr* knownp = wildEqKnown(nodep->lhsp(), nodep->rhsp());
        if (neq) knownp = new AstLogNot{flp, knownp};
        V3Number xValue{flp, 1, 0};
        xValue.setAllBitsX();
        return new AstCond{flp, unknownp, new AstConst{flp, xValue}, knownp};
    }

    static bool containsZ(const AstNode* nodep) {
        return nodep->exists([](const AstNode* const itemp) {
            const AstConst* const constp = VN_CAST(itemp, Const);
            return constp && constp->num().hasZ();
        });
    }

    AstNodeExpr* maskImpl(const AstNodeExpr* exprp, MaskKind kind) const {
        if (const AstConst* const constp = VN_CAST(exprp, Const)) {
            V3Number num{exprp->fileline(), exprp->width(), 0};
            if (kind == MaskKind::UNKNOWN) {
                num.opBitsXZ(constp->num());
            } else {
                num.opBitsZ(constp->num());
            }
            return new AstConst{exprp->fileline(), num};
        }
        if (const AstExprStmt* const holderp = VN_CAST(exprp, ExprStmt)) {
            // Four-state function calls in expression-only contexts store their value and masks
            // in one atomic expression-local statement.  Consumers of the mask must read that
            // snapshot rather than treating the wrapper itself as an unknown expression or
            // cloning the call and executing it again.
            return mask(holderp->resultp(), kind);
        }
        if (const AstConsAssoc* const consp = VN_CAST(exprp, ConsAssoc)) {
            const AstAssocArrayDType* const sourcep
                = VN_AS(exprp->dtypep()->skipRefp(), AssocArrayDType);
            AstNodeExpr* const defaultp
                = consp->defaultp()
                      ? mask(consp->defaultp(), kind)
                      : static_cast<AstNodeExpr*>(newBitMaskConst(exprp->fileline(),
                                                                  sourcep->subDTypep()->width(),
                                                                  kind == MaskKind::UNKNOWN));
            AstConsAssoc* const newp = new AstConsAssoc{exprp->fileline(), defaultp};
            newp->dtypep(newAssocMaskDType(exprp));
            return newp;
        }
        if (const AstSetAssoc* const setp = VN_CAST(exprp, SetAssoc)) {
            AstNodeExpr* const lhsp = mask(setp->lhsp(), kind);
            AstSetAssoc* const newp
                = new AstSetAssoc{exprp->fileline(), lhsp,
                                  setp->keyp() ? setp->keyp()->cloneTreePure(false) : nullptr,
                                  mask(setp->valuep(), kind)};
            newp->dtypeFrom(lhsp);
            return newp;
        }
        // Logical equality has a four-state result whenever either operand is unknown, even if
        // an earlier width/type pass has represented the one-bit result itself as a two-state
        // value.  Inspect the operands before the generic result-dtype shortcut below.
        if (const AstEq* const eqp = VN_CAST(exprp, Eq)) {
            if (kind == MaskKind::Z) return maskConst(exprp, false);
            return new AstRedOr{exprp->fileline(),
                                new AstOr{exprp->fileline(), mask(eqp->lhsp(), MaskKind::UNKNOWN),
                                          mask(eqp->rhsp(), MaskKind::UNKNOWN)}};
        }
        if (const AstNeq* const neqp = VN_CAST(exprp, Neq)) {
            if (kind == MaskKind::Z) return maskConst(exprp, false);
            return new AstRedOr{exprp->fileline(),
                                new AstOr{exprp->fileline(), mask(neqp->lhsp(), MaskKind::UNKNOWN),
                                          mask(neqp->rhsp(), MaskKind::UNKNOWN)}};
        }
        if (VN_IS(exprp, EqWild) || VN_IS(exprp, NeqWild)) {
            if (kind == MaskKind::Z) return maskConst(exprp, false);
            return wildEqUnknown(VN_AS(exprp, NodeBiop));
        }
        // These bit-vector system functions always produce a known count or predicate, even
        // when their argument contains X or Z bits.  Handle this before the generic dtype
        // fallback, as width analysis represents their result using a four-state integer or
        // logic type.
        if (VN_IS(exprp, CountBits) || VN_IS(exprp, CountOnes) || VN_IS(exprp, IsUnknown)
            || VN_IS(exprp, OneHot) || VN_IS(exprp, OneHot0)) {
            return maskConst(exprp, false);
        }
        if (const AstLogNot* const notp = VN_CAST(exprp, LogNot)) {
            if (kind == MaskKind::Z) return maskConst(exprp, false);
            return truthUnknown(notp->lhsp());
        }
        if (const AstLogAnd* const andp = VN_CAST(exprp, LogAnd)) {
            if (kind == MaskKind::Z) return maskConst(exprp, false);
            AstNodeExpr* const lUnknownp = truthUnknown(andp->lhsp());
            AstNodeExpr* const rUnknownp = truthUnknown(andp->rhsp());
            return new AstLogOr{
                exprp->fileline(),
                new AstLogAnd{exprp->fileline(), lUnknownp,
                              new AstLogNot{exprp->fileline(), truthKnownFalse(andp->rhsp())}},
                new AstLogAnd{exprp->fileline(), rUnknownp,
                              new AstLogNot{exprp->fileline(), truthKnownFalse(andp->lhsp())}}};
        }
        if (const AstLogOr* const orp = VN_CAST(exprp, LogOr)) {
            if (kind == MaskKind::Z) return maskConst(exprp, false);
            AstNodeExpr* const lUnknownp = truthUnknown(orp->lhsp());
            AstNodeExpr* const rUnknownp = truthUnknown(orp->rhsp());
            return new AstLogOr{
                exprp->fileline(),
                new AstLogAnd{exprp->fileline(), lUnknownp,
                              new AstLogNot{exprp->fileline(), truthKnownTrue(orp->rhsp())}},
                new AstLogAnd{exprp->fileline(), rUnknownp,
                              new AstLogNot{exprp->fileline(), truthKnownTrue(orp->lhsp())}}};
        }
        if (VN_IS(exprp, Add) || VN_IS(exprp, Div) || VN_IS(exprp, DivS) || VN_IS(exprp, ModDiv)
            || VN_IS(exprp, ModDivS) || VN_IS(exprp, Mul) || VN_IS(exprp, Pow)
            || VN_IS(exprp, PowSS) || VN_IS(exprp, PowSU) || VN_IS(exprp, PowUS)
            || VN_IS(exprp, Sub)) {
            if (kind == MaskKind::Z) return maskConst(exprp, false);
            const AstNodeBiop* const arithmeticp = VN_AS(exprp, NodeBiop);
            // The exponent of a power expression is self-determined and can therefore have a
            // different width from both its base and result.  Reduce each operand separately;
            // constructing a bitwise OR here would leave a post-width AST with mismatched
            // operand widths, which the DFG correctly rejects.
            AstNodeExpr* const anyUnknownp = new AstLogOr{
                exprp->fileline(),
                new AstRedOr{exprp->fileline(), mask(arithmeticp->lhsp(), MaskKind::UNKNOWN)},
                new AstRedOr{exprp->fileline(), mask(arithmeticp->rhsp(), MaskKind::UNKNOWN)}};
            return new AstReplicate{exprp->fileline(), anyUnknownp,
                                    static_cast<uint32_t>(exprp->width())};
        }
        if (const AstNegate* const negatep = VN_CAST(exprp, Negate)) {
            if (kind == MaskKind::Z) return maskConst(exprp, false);
            return new AstReplicate{
                exprp->fileline(),
                new AstRedOr{exprp->fileline(), mask(negatep->lhsp(), MaskKind::UNKNOWN)},
                static_cast<uint32_t>(exprp->width())};
        }
        if (VN_IS(exprp, Gt) || VN_IS(exprp, Gte) || VN_IS(exprp, GtS) || VN_IS(exprp, GteS)
            || VN_IS(exprp, Lt) || VN_IS(exprp, Lte) || VN_IS(exprp, LtS) || VN_IS(exprp, LteS)) {
            if (kind == MaskKind::Z) return maskConst(exprp, false);
            const AstNodeBiop* const comparep = VN_AS(exprp, NodeBiop);
            return new AstRedOr{exprp->fileline(),
                                new AstOr{exprp->fileline(),
                                          mask(comparep->lhsp(), MaskKind::UNKNOWN),
                                          mask(comparep->rhsp(), MaskKind::UNKNOWN)}};
        }
        if (const AstNodeBiop* const shiftp = VN_CAST(exprp, NodeBiop)) {
            if (VN_IS(shiftp, ShiftL) || VN_IS(shiftp, ShiftR) || VN_IS(shiftp, ShiftRS)) {
                return shiftMask(shiftp, kind);
            }
        }
        if (const AstCond* const condp = VN_CAST(exprp, Cond)) {
            AstNodeExpr* const condUnknownp = truthUnknown(condp->condp());
            AstNodeExpr* const thenMaskp = mask(condp->thenp(), kind);
            AstNodeExpr* const elseMaskp = mask(condp->elsep(), kind);
            AstNodeExpr* const knownResultp
                = new AstCond{exprp->fileline(), cloneFourStateValueWithoutZ(condp->condp()),
                              thenMaskp->cloneTreePure(false), elseMaskp->cloneTreePure(false)};
            AstNodeExpr* unknownResultp = nullptr;
            if (kind == MaskKind::Z) {
                unknownResultp = new AstAnd{exprp->fileline(), thenMaskp, elseMaskp};
            } else {
                AstNodeExpr* const eitherUnknownp
                    = new AstOr{exprp->fileline(), thenMaskp->cloneTreePure(false),
                                elseMaskp->cloneTreePure(false)};
                AstNodeExpr* const knownDiffp = new AstAnd{
                    exprp->fileline(),
                    new AstXor{exprp->fileline(), cloneFourStateValueWithoutZ(condp->thenp()),
                               cloneFourStateValueWithoutZ(condp->elsep())},
                    new AstNot{exprp->fileline(), eitherUnknownp->cloneTreePure(false)}};
                unknownResultp = new AstOr{exprp->fileline(), eitherUnknownp, knownDiffp};
                VL_DO_DANGLING(thenMaskp->deleteTree(), thenMaskp);
                VL_DO_DANGLING(elseMaskp->deleteTree(), elseMaskp);
            }
            return new AstCond{exprp->fileline(), condUnknownp, unknownResultp, knownResultp};
        }
        if (const AstVarXRef* const refp = VN_CAST(exprp, VarXRef)) {
            const FourStateShadow shadow = findShadow(refp->varp());
            if (shadow.unknownp && shadow.zp) {
                AstVar* const maskp = kind == MaskKind::UNKNOWN ? shadow.unknownp : shadow.zp;
                AstVarXRef* const newp
                    = new AstVarXRef{exprp->fileline(), maskp, refp->dotted(), VAccess::READ};
                newp->inlinedDots(refp->inlinedDots());
                newp->containsGenBlock(refp->containsGenBlock());
                return newp;
            }
        }
        if (const AstVarRef* const refp = VN_CAST(exprp, VarRef)) {
            const FourStateShadow shadow = findShadow(refp->varp());
            if (shadow.unknownp && shadow.zp) {
                AstVar* const maskp = kind == MaskKind::UNKNOWN ? shadow.unknownp : shadow.zp;
                return new AstVarRef{exprp->fileline(), refp->classOrPackagep(), maskp,
                                     VAccess::READ};
            }
        }
        // Like a VarRef, a class-member select can name an aggregate whose packed leaf is
        // four-state even though the aggregate dtype itself is not.  Resolve its aggregate
        // shadow before the scalar dtype shortcut below; otherwise a subsequent AssocSel or
        // ArraySel receives a one-bit constant as its container.
        if (const AstMemberSel* const selp = VN_CAST(exprp, MemberSel)) {
            const FourStateShadow shadow = findShadow(selp->varp());
            if (shadow.unknownp && shadow.zp) {
                AstVar* const maskp = kind == MaskKind::UNKNOWN ? shadow.unknownp : shadow.zp;
                AstMemberSel* const newp = new AstMemberSel{
                    exprp->fileline(), selp->fromp()->cloneTreePure(false), maskp};
                newp->access(VAccess::READ);
                return newp;
            }
        }
        // An aggregate dtype is not itself four-state even when its packed element dtype is.
        // Preserve the sampled wrapper while selecting the aggregate's shadow; otherwise a
        // sampled dynamic-array mask becomes a scalar zero before the element select.
        if (const AstSampled* const sampledp = VN_CAST(exprp, Sampled)) {
            AstNodeExpr* const maskp = mask(VN_AS(sampledp->exprp(), NodeExpr), kind);
            return new AstSampled{exprp->fileline(), maskp, maskp->dtypep(), sampledp->internal(),
                                  sampledp->assertLive()};
        }
        if (!exprp->dtypep() || !exprp->dtypep()->isFourstate()) {
            return maskConst(exprp, false);
        }
        if (const AstVarXRef* const refp = VN_CAST(exprp, VarXRef)) {
            const FourStateShadow shadow = findShadow(refp->varp());
            if (!shadow.unknownp || !shadow.zp) {
                return maskConst(exprp, !refp->varp()->isIO() && kind == MaskKind::UNKNOWN);
            }
            AstVar* const maskp = kind == MaskKind::UNKNOWN ? shadow.unknownp : shadow.zp;
            AstVarXRef* const newp
                = new AstVarXRef{exprp->fileline(), maskp, refp->dotted(), VAccess::READ};
            newp->inlinedDots(refp->inlinedDots());
            newp->containsGenBlock(refp->containsGenBlock());
            return newp;
        }
        if (const AstVarRef* const refp = VN_CAST(exprp, VarRef)) {
            const FourStateShadow shadow = findShadow(refp->varp());
            if (!shadow.unknownp || !shadow.zp) {
                return maskConst(exprp, !refp->varp()->isIO() && kind == MaskKind::UNKNOWN);
            }
            AstVar* const maskp = kind == MaskKind::UNKNOWN ? shadow.unknownp : shadow.zp;
            return new AstVarRef{exprp->fileline(), refp->classOrPackagep(), maskp, VAccess::READ};
        }
        if (const AstArraySel* const selp = VN_CAST(exprp, ArraySel)) {
            AstNodeExpr* const selectedMaskp = new AstArraySel{
                exprp->fileline(), mask(selp->fromp(), kind), selp->bitp()->cloneTreePure(false)};
            // A select of an intermediate unpacked dimension still has aggregate type, so a
            // scalar X fallback would corrupt the next ArraySel's dtype.  Delay the fallback
            // until the packed leaf and include every index in the select chain there.
            if (!VN_IS(exprp->dtypep()->skipRefp(), BasicDType)) return selectedMaskp;
            AstNodeExpr* const indexUnknownp = lvalueIndexUnknown(exprp);
            if (!indexUnknownp) return selectedMaskp;
            return new AstCond{exprp->fileline(), indexUnknownp,
                               maskConst(exprp, kind == MaskKind::UNKNOWN), selectedMaskp};
        }
        if (const AstAssocSel* const selp = VN_CAST(exprp, AssocSel)) {
            AstNodeExpr* const selectedMaskp = new AstAssocSel{
                exprp->fileline(), mask(selp->fromp(), kind), selp->bitp()->cloneTreePure(false)};
            AstNodeExpr* const indexUnknownp = lvalueIndexUnknown(exprp);
            if (!indexUnknownp) return selectedMaskp;
            return new AstCond{exprp->fileline(), indexUnknownp,
                               maskConst(exprp, kind == MaskKind::UNKNOWN), selectedMaskp};
        }
        if (const AstCMethodHard* const methodp = VN_CAST(exprp, CMethodHard)) {
            if ((methodp->method() == VCMethod::ARRAY_AT
                 || methodp->method() == VCMethod::ARRAY_AT_BACK
                 || methodp->method() == VCMethod::ARRAY_AT_WRITE)
                && methodp->pinsp() && !methodp->pinsp()->nextp()) {
                AstCMethodHard* const selectedMaskp = new AstCMethodHard{
                    exprp->fileline(), mask(methodp->fromp(), kind),
                    methodp->method() == VCMethod::ARRAY_AT_BACK ? VCMethod::ARRAY_AT_BACK
                                                                 : VCMethod::ARRAY_AT,
                    methodp->pinsp()->cloneTreePure(false)};
                selectedMaskp->dtypeSetBitSized(exprp->width(), VSigning::UNSIGNED);
                selectedMaskp->didWidth(true);
                selectedMaskp->protect(false);
                AstNodeExpr* const indexUnknownp = lvalueIndexUnknown(exprp);
                if (!indexUnknownp) return selectedMaskp;
                return new AstCond{exprp->fileline(), indexUnknownp,
                                   maskConst(exprp, kind == MaskKind::UNKNOWN), selectedMaskp};
            }
            if (isQueuePopMethod(methodp->method()) && !methodp->pinsp()) {
                AstCMethodHard* const poppedMaskp = new AstCMethodHard{
                    exprp->fileline(), mask(methodp->fromp(), kind), methodp->method()};
                poppedMaskp->dtypeSetBitSized(exprp->width(), VSigning::UNSIGNED);
                poppedMaskp->didWidth(true);
                poppedMaskp->protect(false);
                return poppedMaskp;
            }
        }
        if (const AstSel* const selp = VN_CAST(exprp, Sel)) {
            AstNodeExpr* const selectedMaskp
                = new AstSel{exprp->fileline(), mask(selp->fromp(), kind),
                             selp->lsbp()->cloneTreePure(false), selp->widthConst()};
            AstNodeExpr* const indexUnknownp
                = new AstRedOr{exprp->fileline(), mask(selp->lsbp(), MaskKind::UNKNOWN)};
            return new AstCond{exprp->fileline(), indexUnknownp,
                               maskConst(exprp, kind == MaskKind::UNKNOWN), selectedMaskp};
        }
        if (const AstConcat* const concatp = VN_CAST(exprp, Concat)) {
            return new AstConcat{exprp->fileline(), mask(concatp->lhsp(), kind),
                                 mask(concatp->rhsp(), kind)};
        }
        if (const AstReplicate* const replicatep = VN_CAST(exprp, Replicate)) {
            return new AstReplicate{exprp->fileline(), mask(replicatep->srcp(), kind),
                                    replicatep->countp()->cloneTreePure(false)};
        }
        if (const AstStreamL* const streamp = VN_CAST(exprp, StreamL)) {
            return new AstStreamL{exprp->fileline(), mask(streamp->lhsp(), kind),
                                  streamp->rhsp() ? streamp->rhsp()->cloneTreePure(false)
                                                  : nullptr};
        }
        if (const AstStreamR* const streamp = VN_CAST(exprp, StreamR)) {
            return new AstStreamR{exprp->fileline(), mask(streamp->lhsp(), kind),
                                  streamp->rhsp() ? streamp->rhsp()->cloneTreePure(false)
                                                  : nullptr};
        }
        if (const AstCCast* const castp = VN_CAST(exprp, CCast)) {
            return resizeToTwoStateBits(mask(castp->lhsp(), kind), exprp->width());
        }
        if (const AstCastWrap* const castp = VN_CAST(exprp, CastWrap)) {
            return new AstCastWrap{exprp->fileline(), mask(castp->lhsp(), kind)};
        }
        if (const AstExtend* const extendp = VN_CAST(exprp, Extend)) {
            return new AstExtend{exprp->fileline(), mask(extendp->lhsp(), kind), exprp->width()};
        }
        if (const AstExtendS* const extendp = VN_CAST(exprp, ExtendS)) {
            return new AstExtendS{exprp->fileline(), mask(extendp->lhsp(), kind), exprp->width()};
        }
        if (const AstNot* const notp = VN_CAST(exprp, Not)) {
            if (kind == MaskKind::Z) return maskConst(exprp, false);
            return mask(notp->lhsp(), kind);
        }
        if (const AstXor* const xorp = VN_CAST(exprp, Xor)) {
            if (kind == MaskKind::Z) return maskConst(exprp, false);
            return new AstOr{exprp->fileline(), mask(xorp->lhsp(), kind),
                             mask(xorp->rhsp(), kind)};
        }
        if (const AstAnd* const andp = VN_CAST(exprp, And)) {
            if (kind == MaskKind::Z) return maskConst(exprp, false);
            AstNodeExpr* const lUnknownp = mask(andp->lhsp(), kind);
            AstNodeExpr* const rUnknownp = mask(andp->rhsp(), kind);
            return new AstOr{
                exprp->fileline(),
                new AstAnd{exprp->fileline(), lUnknownp->cloneTreePure(false),
                           new AstOr{exprp->fileline(), rUnknownp->cloneTreePure(false),
                                     cloneFourStateValueWithoutZ(andp->rhsp())}},
                new AstAnd{exprp->fileline(), rUnknownp,
                           new AstOr{exprp->fileline(), lUnknownp,
                                     cloneFourStateValueWithoutZ(andp->lhsp())}}};
        }
        if (const AstOr* const orp = VN_CAST(exprp, Or)) {
            if (kind == MaskKind::Z) return maskConst(exprp, false);
            AstNodeExpr* const lUnknownp = mask(orp->lhsp(), kind);
            AstNodeExpr* const rUnknownp = mask(orp->rhsp(), kind);
            return new AstOr{
                exprp->fileline(),
                new AstAnd{exprp->fileline(), lUnknownp->cloneTreePure(false),
                           new AstOr{exprp->fileline(), rUnknownp->cloneTreePure(false),
                                     new AstNot{exprp->fileline(),
                                                cloneFourStateValueWithoutZ(orp->rhsp())}}},
                new AstAnd{exprp->fileline(), rUnknownp,
                           new AstOr{exprp->fileline(), lUnknownp,
                                     new AstNot{exprp->fileline(),
                                                cloneFourStateValueWithoutZ(orp->lhsp())}}}};
        }
        if (const AstRedAnd* const redp = VN_CAST(exprp, RedAnd)) {
            if (kind == MaskKind::Z) return maskConst(exprp, false);
            return reductionAndUnknown(redp->lhsp());
        }
        if (const AstRedOr* const redp = VN_CAST(exprp, RedOr)) {
            if (kind == MaskKind::Z) return maskConst(exprp, false);
            return truthUnknown(redp->lhsp());
        }
        if (const AstRedXor* const redp = VN_CAST(exprp, RedXor)) {
            if (kind == MaskKind::Z) return maskConst(exprp, false);
            return new AstRedOr{exprp->fileline(), mask(redp->lhsp(), MaskKind::UNKNOWN)};
        }
        return maskConst(exprp, kind == MaskKind::UNKNOWN);
    }

    AstNodeExpr* mask(const AstNodeExpr* exprp, MaskKind kind) const {
        AstNodeExpr* const resultp = maskImpl(exprp, kind);
        if (exprp->dtypep() && exprp->dtypep()->skipRefp()->isIntegralOrPacked()) {
            resultp->dtypeSetBitSized(exprp->width(), VSigning::UNSIGNED);
        }
        return resultp;
    }

    void addTaskMaskDefaults(AstNodeFTask* nodep) const {
        for (AstNode* stmtp = nodep->stmtsp(); stmtp; stmtp = stmtp->nextp()) {
            AstVar* const sourcep = VN_CAST(stmtp, Var);
            if (!sourcep || sourcep->direction() != VDirection::INPUT
                || !sourcep->fourStateUnknownp() || !sourcep->fourStateZp()
                || !sourcep->valuep()) {
                continue;
            }
            const AstNodeExpr* const valuep = VN_CAST(sourcep->valuep(), NodeExpr);
            if (!valuep) continue;
            if (!sourcep->fourStateUnknownp()->valuep()) {
                sourcep->fourStateUnknownp()->valuep(mask(valuep, MaskKind::UNKNOWN));
            }
            if (!sourcep->fourStateZp()->valuep()) {
                sourcep->fourStateZp()->valuep(mask(valuep, MaskKind::Z));
            }
        }
    }

    void addTaskMaskArgs(AstNodeFTaskRef* nodep) {
        AstNodeFTask* const taskp = nodep->taskp();
        if (!taskp) return;

        std::set<const AstVar*> hiddenPorts;
        std::set<std::string> hiddenNames;
        for (AstNode* stmtp = taskp->stmtsp(); stmtp; stmtp = stmtp->nextp()) {
            const AstVar* const sourcep = VN_CAST(stmtp, Var);
            if (!sourcep || !sourcep->isIO() || !sourcep->fourStateUnknownp()
                || !sourcep->fourStateZp()) {
                continue;
            }
            hiddenPorts.emplace(sourcep->fourStateUnknownp());
            hiddenPorts.emplace(sourcep->fourStateZp());
            hiddenNames.emplace(sourcep->fourStateUnknownp()->name());
            hiddenNames.emplace(sourcep->fourStateZp()->name());
        }
        if (hiddenPorts.empty()) return;

        std::vector<AstVar*> visiblePorts;
        std::map<std::string, AstVar*> visibleByName;
        for (AstNode* stmtp = taskp->stmtsp(); stmtp; stmtp = stmtp->nextp()) {
            AstVar* const portp = VN_CAST(stmtp, Var);
            if (!portp || !portp->isIO() || hiddenPorts.count(portp)) continue;
            visiblePorts.push_back(portp);
            visibleByName.emplace(portp->name(), portp);
        }

        std::map<const AstVar*, AstArg*> actuals;
        std::set<std::string> presentNames;
        size_t position = 0;
        for (AstArg* argp = nodep->argsp(); argp; argp = VN_AS(argp->nextp(), Arg)) {
            if (!argp->name().empty()) {
                presentNames.emplace(argp->name());
                if (hiddenNames.count(argp->name())) continue;
                const auto it = visibleByName.find(argp->name());
                if (it != visibleByName.end()) actuals.emplace(it->second, argp);
            } else if (position < visiblePorts.size()) {
                actuals.emplace(visiblePorts[position++], argp);
            }
        }

        for (AstVar* const sourcep : visiblePorts) {
            if (sourcep->isFuncReturn() || !sourcep->fourStateUnknownp()
                || !sourcep->fourStateZp()) {
                continue;
            }
            const auto it = actuals.find(sourcep);
            if (it == actuals.end() || !it->second->exprp()) continue;
            const AstNodeExpr* const actualp = it->second->exprp();
            AstVar* const unknownp = sourcep->fourStateUnknownp();
            AstVar* const zp = sourcep->fourStateZp();
            if (!presentNames.count(unknownp->name())) {
                AstNodeExpr* const maskp = mask(actualp, MaskKind::UNKNOWN);
                if (sourcep->isWritable()) V3LinkLValue::linkLValueSet(maskp);
                nodep->addArgsp(new AstArg{nodep->fileline(), unknownp->name(), maskp});
            }
            if (!presentNames.count(zp->name())) {
                AstNodeExpr* const maskp = mask(actualp, MaskKind::Z);
                if (sourcep->isWritable()) V3LinkLValue::linkLValueSet(maskp);
                nodep->addArgsp(new AstArg{nodep->fileline(), zp->name(), maskp});
            }
            // V3Tristate must not see the Z payload after its explicit mask has been split out.
            // Dynamic values already carry a sanitized ordinary payload through their source
            // assignment; constants and compound actuals still need sanitizing at this call.
            if (sourcep->direction().isNonOutput() && containsZ(actualp)) {
                AstNodeExpr* const valuep = cloneFourStateValueWithoutZ(actualp);
                AstNodeExpr* const oldp = it->second->exprp();
                oldp->replaceWith(valuep);
                VL_DO_DANGLING(pushDeletep(oldp), oldp);
            }
        }
    }

    AstNodeExpr* caseEq(const AstNodeExpr* lhsp, const AstNodeExpr* rhsp) const {
        return buildFixedUnpackedElementwiseAnd(
            lhsp, rhsp,
            [this](const AstNodeExpr* const lhsLeafp, const AstNodeExpr* const rhsLeafp) {
                FileLine* const flp = lhsLeafp->fileline();
                AstNodeExpr* const lUnknownp = mask(lhsLeafp, MaskKind::UNKNOWN);
                AstNodeExpr* const rUnknownp = mask(rhsLeafp, MaskKind::UNKNOWN);
                AstNodeExpr* const lZp = mask(lhsLeafp, MaskKind::Z);
                AstNodeExpr* const rZp = mask(rhsLeafp, MaskKind::Z);
                AstNodeExpr* const eitherUnknownp = new AstOr{flp, lUnknownp->cloneTreePure(false),
                                                              rUnknownp->cloneTreePure(false)};
                AstNodeExpr* const knownDiffp
                    = new AstAnd{flp,
                                 new AstXor{flp, cloneFourStateKnownPayload(lhsLeafp),
                                            cloneFourStateKnownPayload(rhsLeafp)},
                                 new AstNot{flp, eitherUnknownp}};
                return new AstLogAnd{
                    flp, new AstEq{flp, lUnknownp, rUnknownp},
                    new AstLogAnd{flp, new AstEq{flp, lZp, rZp},
                                  new AstLogNot{flp, new AstRedOr{flp, knownDiffp}}}};
            });
    }

    AstNodeExpr* wildcardCaseEq(const AstNodeExpr* lhsp, const AstNodeExpr* rhsp,
                                bool casex) const {
        FileLine* const flp = lhsp->fileline();
        AstNodeExpr* const lUnknownp = mask(lhsp, MaskKind::UNKNOWN);
        AstNodeExpr* const rUnknownp = mask(rhsp, MaskKind::UNKNOWN);
        AstNodeExpr* carep = nullptr;
        if (casex) {
            // casex treats X, Z, and ? in either operand as a don't-care bit.
            carep = new AstNot{flp, new AstOr{flp, lUnknownp->cloneTreePure(false),
                                              rUnknownp->cloneTreePure(false)}};
        } else {
            // casez treats only Z and ? in either operand as don't-care.  An X is still an
            // ordinary four-state value, so mismatched X masks reject the item.
            carep = new AstNot{flp,
                               new AstOr{flp, mask(lhsp, MaskKind::Z), mask(rhsp, MaskKind::Z)}};
        }
        AstNodeExpr* const unknownDiffp
            = casex ? static_cast<AstNodeExpr*>(maskConst(lhsp, false))
                    : static_cast<AstNodeExpr*>(
                          new AstAnd{flp,
                                     new AstXor{flp, lUnknownp->cloneTreePure(false),
                                                rUnknownp->cloneTreePure(false)},
                                     carep->cloneTreePure(false)});
        AstNodeExpr* const knownCarep
            = new AstAnd{flp, carep, new AstNot{flp, new AstOr{flp, lUnknownp, rUnknownp}}};
        AstNodeExpr* const valueDiffp = new AstAnd{
            flp,
            new AstXor{flp, cloneFourStateKnownPayload(lhsp), cloneFourStateKnownPayload(rhsp)},
            knownCarep};
        return new AstLogNot{flp, new AstRedOr{flp, new AstOr{flp, unknownDiffp, valueDiffp}}};
    }

    static bool needsFourStateCase(const AstCase* nodep) {
        if (nodep->exprp()->dtypep() && nodep->exprp()->dtypep()->isFourstate()) return true;
        for (AstCaseItem* itemp = nodep->itemsp(); itemp;
             itemp = VN_AS(itemp->nextp(), CaseItem)) {
            for (AstNodeExpr* condp = itemp->condsp(); condp;
                 condp = VN_AS(condp->nextp(), NodeExpr)) {
                if ((condp->dtypep() && condp->dtypep()->isFourstate())
                    || condp->exists([](const AstConst* const constp) {
                           return constp->num().isFourState();
                       })) {
                    return true;
                }
            }
        }
        return false;
    }

    AstNodeExpr* logicalEq(const AstNodeExpr* lhsp, const AstNodeExpr* rhsp, bool neq) const {
        if (VN_IS(lhsp->dtypep()->skipRefp(), UnpackArrayDType)) {
            AstNodeExpr* const equalp = buildFixedUnpackedElementwiseAnd(
                lhsp, rhsp,
                [this](const AstNodeExpr* const lhsLeafp, const AstNodeExpr* const rhsLeafp) {
                    return logicalEq(lhsLeafp, rhsLeafp, false);
                });
            return neq ? static_cast<AstNodeExpr*>(new AstLogNot{lhsp->fileline(), equalp})
                       : equalp;
        }

        FileLine* const flp = lhsp->fileline();
        AstNodeExpr* const unknownBitsp
            = new AstOr{flp, mask(lhsp, MaskKind::UNKNOWN), mask(rhsp, MaskKind::UNKNOWN)};
        AstNodeExpr* const knownMismatchp
            = new AstRedOr{flp, new AstAnd{flp,
                                           new AstXor{flp, cloneFourStateValueWithoutZ(lhsp),
                                                      cloneFourStateValueWithoutZ(rhsp)},
                                           new AstNot{flp, unknownBitsp->cloneTreePure(false)}}};
        AstNodeExpr* const anyUnknownp = new AstRedOr{flp, unknownBitsp};
        AstNodeExpr* const unknownResultp = new AstLogAnd{
            flp, anyUnknownp, new AstLogNot{flp, knownMismatchp->cloneTreePure(false)}};
        AstNodeExpr* const knownResultp
            = neq ? knownMismatchp : static_cast<AstNodeExpr*>(new AstLogNot{flp, knownMismatchp});
        V3Number xValue{flp, 1, 0};
        xValue.setAllBitsX();
        return new AstCond{flp, unknownResultp, new AstConst{flp, xValue}, knownResultp};
    }

    AstNodeExpr* lvalueIndexUnknown(const AstNodeExpr* exprp) const {
        const AstNodeExpr* fromp = nullptr;
        AstNodeExpr* indexp = nullptr;
        if (const AstSel* const selp = VN_CAST(exprp, Sel)) {
            fromp = selp->fromp();
            indexp = selp->lsbp();
        } else if (const AstArraySel* const selp = VN_CAST(exprp, ArraySel)) {
            fromp = selp->fromp();
            indexp = selp->bitp();
        } else if (const AstAssocSel* const selp = VN_CAST(exprp, AssocSel)) {
            fromp = selp->fromp();
            indexp = selp->bitp();
        } else if (const AstCMethodHard* const methodp = VN_CAST(exprp, CMethodHard)) {
            if ((methodp->method() != VCMethod::ARRAY_AT
                 && methodp->method() != VCMethod::ARRAY_AT_BACK
                 && methodp->method() != VCMethod::ARRAY_AT_WRITE
                 && methodp->method() != VCMethod::DYN_AT_WRITE_APPEND
                 && methodp->method() != VCMethod::DYN_AT_WRITE_APPEND_BACK)
                || !methodp->pinsp() || methodp->pinsp()->nextp()) {
                return nullptr;
            }
            fromp = methodp->fromp();
            indexp = methodp->pinsp();
        } else {
            return nullptr;
        }
        AstNodeExpr* resultp = lvalueIndexUnknown(fromp);
        if (indexp->dtypep()->isFourstate()) {
            AstNodeExpr* const currentp
                = new AstRedOr{exprp->fileline(), mask(indexp, MaskKind::UNKNOWN)};
            resultp = resultp ? static_cast<AstNodeExpr*>(
                                    new AstLogOr{exprp->fileline(), resultp, currentp})
                              : currentp;
        }
        return resultp;
    }

    AstNodeExpr* knownOneBits(const AstNodeExpr* exprp, AstNodeExpr* unknownp = nullptr) const {
        FileLine* const flp = exprp->fileline();
        if (!unknownp) unknownp = mask(exprp, MaskKind::UNKNOWN);
        AstNodeExpr* const resultp = new AstAnd{flp, cloneFourStateValueWithoutZ(exprp, false),
                                                new AstNot{flp, unknownp}};
        return resizeToTwoStateBits(resultp, exprp->width());
    }

    AstNodeExpr* countBitsStateMask(const AstNodeExpr* exprp, unsigned state) const {
        FileLine* const flp = exprp->fileline();
        switch (state) {
        case 0:
            return resizeToTwoStateBits(
                new AstAnd{flp, new AstNot{flp, cloneFourStateValueWithoutZ(exprp)},
                           new AstNot{flp, mask(exprp, MaskKind::UNKNOWN)}},
                exprp->width());
        case 1: return knownOneBits(exprp);
        case 2:
            return resizeToTwoStateBits(new AstAnd{flp, mask(exprp, MaskKind::UNKNOWN),
                                                   new AstNot{flp, mask(exprp, MaskKind::Z)}},
                                        exprp->width());
        case 3: return resizeToTwoStateBits(mask(exprp, MaskKind::Z), exprp->width());
        default: VL_UNREACHABLE;
        }
    }

    AstConst* countBitsControlValue(FileLine* flp, unsigned state) const {
        V3Number value{flp, 1, 0};
        if (state == 1) {
            value.setAllBits1();
        } else if (state == 2) {
            value.setAllBitsX();
        } else if (state == 3) {
            value.setAllBitsZ();
        }
        return new AstConst{flp, value};
    }

    AstNodeExpr* countBitsControlMask(const AstNodeExpr* exprp,
                                      const AstNodeExpr* controlp) const {
        FileLine* const flp = exprp->fileline();
        if (const AstConst* const constp = VN_CAST(controlp, Const)) {
            const unsigned state = constp->num().bitIsX(0)   ? 2
                                   : constp->num().bitIsZ(0) ? 3
                                   : constp->num().bitIs1(0) ? 1
                                                             : 0;
            return countBitsStateMask(exprp, state);
        }
        AstNodeExpr* selectedp = maskConst(exprp, false);
        for (unsigned state = 0; state < 4; ++state) {
            AstConst* const statep = countBitsControlValue(controlp->fileline(), state);
            AstNodeExpr* const equalp = caseEq(controlp, statep);
            VL_DO_DANGLING(statep->deleteTree(), statep);
            AstNodeExpr* const matchp = new AstCCast{flp, equalp, 1};
            selectedp = new AstOr{flp, selectedp,
                                  new AstCond{flp, matchp, countBitsStateMask(exprp, state),
                                              maskConst(exprp, false)}};
        }
        return selectedp;
    }

    // Carry the two hidden X/Z masks through an ordinary module connection.  The public
    // top-level input remains two-state, so its locally initialized masks are zero; below the
    // wrapper every packed port receives the exact masks of the connected parent expression.
    // Output masks use the same lvalue shape as the visible output connection.  V3Inst later
    // lowers these synthetic pins together with the source pins, preserving the usual module
    // scheduling and inlining paths.
    void addModuleMaskPins(AstCell* nodep) {
        std::set<const AstVar*> connectedPorts;
        for (const AstPin* pinp = nodep->pinsp(); pinp; pinp = VN_AS(pinp->nextp(), Pin)) {
            if (pinp->modVarp()) connectedPorts.emplace(pinp->modVarp());
        }

        struct PendingPin final {
            const AstPin* sourcePinp;
            AstVar* portp;
            AstNodeExpr* actualp;
        };
        std::vector<PendingPin> pending;
        for (const AstPin* pinp = nodep->pinsp(); pinp; pinp = VN_AS(pinp->nextp(), Pin)) {
            AstVar* const sourcep = pinp->modVarp();
            if (!sourcep || sourcep->isInout() || !sourcep->fourStateUnknownp()
                || !sourcep->fourStateZp()) {
                continue;
            }
            for (const auto& item : {std::pair{MaskKind::UNKNOWN, sourcep->fourStateUnknownp()},
                                     std::pair{MaskKind::Z, sourcep->fourStateZp()}}) {
                AstVar* const portp = item.second;
                if (connectedPorts.count(portp)) continue;
                AstNodeExpr* actualp = nullptr;
                if (pinp->exprp()) {
                    const AstNodeExpr* const sourceActualp = VN_AS(pinp->exprp(), NodeExpr);
                    if (sourcep->isNonOutput()) {
                        actualp = mask(sourceActualp, item.first);
                    } else {
                        AstVar* const basep = fourStateLValueBaseVar(sourceActualp);
                        const auto it = basep ? m_shadows.find(basep) : m_shadows.end();
                        if (it == m_shadows.end()) continue;
                        AstVar* const parentMaskp = item.first == MaskKind::UNKNOWN
                                                        ? it->second.unknownp
                                                        : it->second.zp;
                        actualp = cloneFourStateShadowLValue(sourceActualp, parentMaskp, true);
                        if (!actualp) continue;
                        V3LinkLValue::linkLValueSet(actualp);
                    }
                }
                pending.push_back(PendingPin{pinp, portp, actualp});
            }
        }
        for (const PendingPin& item : pending) {
            AstPin* const pinp = new AstPin{item.sourcePinp->fileline(), item.sourcePinp->pinNum(),
                                            item.portp->name(), item.actualp};
            pinp->modVarp(item.portp);
            nodep->addPinsp(pinp);
        }
    }

    AstNodeExpr* sensitivitySignature(const AstNodeExpr* exprp) const {
        FileLine* const flp = exprp->fileline();
        const int width = exprp->width();
        AstNodeExpr* const unknownp = resizeToTwoStateBits(mask(exprp, MaskKind::UNKNOWN), width);
        AstNodeExpr* const zp = resizeToTwoStateBits(mask(exprp, MaskKind::Z), width);
        AstNodeExpr* const valuep
            = resizeToTwoStateBits(cloneFourStateValueWithoutZ(exprp), width);
        AstNodeExpr* const knownPayloadp
            = resizeToTwoStateBits(new AstAnd{flp, valuep->cloneTreePure(false),
                                              new AstNot{flp, unknownp->cloneTreePure(false)}},
                                   width);
        AstNodeExpr* const knownOnep = resizeToTwoStateBits(
            new AstAnd{
                flp, resizeToTwoStateBits(new AstSel{flp, valuep, 0, 1}, 1),
                new AstNot{flp, resizeToTwoStateBits(
                                    new AstSel{flp, unknownp->cloneTreePure(false), 0, 1}, 1)}},
            1);
        AstNodeExpr* const knownZerop = resizeToTwoStateBits(
            new AstAnd{
                flp,
                new AstNot{flp, resizeToTwoStateBits(
                                    new AstSel{flp,
                                               resizeToTwoStateBits(
                                                   cloneFourStateValueWithoutZ(exprp), width),
                                               0, 1},
                                    1)},
                new AstNot{flp, resizeToTwoStateBits(
                                    new AstSel{flp, unknownp->cloneTreePure(false), 0, 1}, 1)}},
            1);

        // The low two bits are exact scalar state predicates consumed by SenExprBuilder:
        // bit 0 means known zero, bit 1 means known one.  The full known payload and X/Z masks
        // make a plain change event observe every four-state value transition, including X<->Z,
        // while ignoring irrelevant payload changes underneath an X/Z mask.
        AstNodeExpr* const stateBitsp
            = resizeToTwoStateBits(new AstConcat{flp, knownOnep, knownZerop}, 2);
        AstNodeExpr* const payloadAndStatep
            = resizeToTwoStateBits(new AstConcat{flp, knownPayloadp, stateBitsp}, width + 2);
        AstNodeExpr* const unknownPayloadAndStatep
            = resizeToTwoStateBits(new AstConcat{flp, unknownp, payloadAndStatep}, 2 * width + 2);
        return resizeToTwoStateBits(new AstConcat{flp, zp, unknownPayloadAndStatep},
                                    3 * width + 2);
    }

    void visit(AstSenItem* nodep) override {
        iterateChildren(nodep);
        if (!nodep->sensp()
            || (nodep->edgeType() != VEdgeType::ET_CHANGED
                && nodep->edgeType() != VEdgeType::ET_BOTHEDGE
                && nodep->edgeType() != VEdgeType::ET_POSEDGE
                && nodep->edgeType() != VEdgeType::ET_NEGEDGE)) {
            return;
        }

        AstExprStmt* const holderp = VN_CAST(nodep->sensp(), ExprStmt);
        const AstNodeExpr* const exprp = holderp ? holderp->resultp() : nodep->sensp();
        if (!exprp->dtypep()->isFourstate()
            || !exprp->dtypep()->skipRefp()->isIntegralOrPacked()) {
            return;
        }

        AstNodeExpr* const signaturep = sensitivitySignature(exprp);
        if (holderp) {
            AstNode* const stmtsp
                = holderp->stmtsp() ? holderp->stmtsp()->unlinkFrBackWithNext() : nullptr;
            AstNodeExpr* const oldResultp = holderp->resultp()->unlinkFrBack();
            AstExprStmt* const newp = new AstExprStmt{holderp->fileline(), stmtsp, signaturep};
            holderp->replaceWith(newp);
            VL_DO_DANGLING(pushDeletep(oldResultp), oldResultp);
            VL_DO_DANGLING(pushDeletep(holderp), holderp);
        } else {
            AstNodeExpr* const oldp = nodep->sensp();
            oldp->replaceWith(signaturep);
            VL_DO_DANGLING(pushDeletep(oldp), oldp);
        }
        nodep->fourStateEdge(true);
    }

    void visit(AstIsUnknown* nodep) override {
        AstNodeExpr* const newp
            = new AstRedOr{nodep->fileline(), mask(nodep->lhsp(), MaskKind::UNKNOWN)};
        nodep->replaceWith(newp);
        VL_DO_DANGLING(pushDeletep(nodep), nodep);
        iterateChildren(newp);
    }

    void visit(AstOneHot* nodep) override {
        iterateChildren(nodep);
        if (!nodep->lhsp()->dtypep()->isFourstate()) return;
        AstNodeExpr* const unknownp = mask(nodep->lhsp(), MaskKind::UNKNOWN);
        UASSERT_OBJ(unknownp->isPure(), nodep,
                    "Impure four-state $onehot expression should have been lifted");
        // The ordinary value expression occurs exactly once in knownOneBits. Side effects are
        // therefore safe when the separately derived unknown-mask expression is pure.
        AstOneHot* const newp
            = new AstOneHot{nodep->fileline(), knownOneBits(nodep->lhsp(), unknownp)};
        newp->dtypep(
            nodep->findBitDType(nodep->width(), nodep->widthMin(), nodep->dtypep()->numeric()));
        nodep->replaceWith(newp);
        VL_DO_DANGLING(pushDeletep(nodep), nodep);
    }
    void visit(AstOneHot0* nodep) override {
        iterateChildren(nodep);
        if (!nodep->lhsp()->dtypep()->isFourstate()) return;
        AstNodeExpr* const unknownp = mask(nodep->lhsp(), MaskKind::UNKNOWN);
        UASSERT_OBJ(unknownp->isPure(), nodep,
                    "Impure four-state $onehot0 expression should have been lifted");
        AstOneHot0* const newp
            = new AstOneHot0{nodep->fileline(), knownOneBits(nodep->lhsp(), unknownp)};
        newp->dtypep(
            nodep->findBitDType(nodep->width(), nodep->widthMin(), nodep->dtypep()->numeric()));
        nodep->replaceWith(newp);
        VL_DO_DANGLING(pushDeletep(nodep), nodep);
    }
    void visit(AstCountOnes* nodep) override {
        iterateChildren(nodep);
        if (!nodep->lhsp()->dtypep()->isFourstate()) return;
        AstNodeExpr* const unknownp = mask(nodep->lhsp(), MaskKind::UNKNOWN);
        UASSERT_OBJ(unknownp->isPure(), nodep,
                    "Impure four-state $countones expression should have been lifted");
        AstCountOnes* const newp
            = new AstCountOnes{nodep->fileline(), knownOneBits(nodep->lhsp(), unknownp)};
        newp->dtypep(
            nodep->findBitDType(nodep->width(), nodep->widthMin(), nodep->dtypep()->numeric()));
        nodep->replaceWith(newp);
        VL_DO_DANGLING(pushDeletep(nodep), nodep);
    }
    void visit(AstCountBits* nodep) override {
        iterateChildren(nodep);
        if (!nodep->lhsp()->dtypep()->isFourstate()) return;
        bool impure = !nodep->lhsp()->isPure();
        for (uint8_t i = 0; i < nodep->controlCount(); ++i) {
            impure = impure || !nodep->controlp(i)->isPure();
        }
        UASSERT_OBJ(!impure, nodep,
                    "Impure four-state $countbits expression should have been lifted");
        AstNodeExpr* selectedp = nullptr;
        for (uint8_t i = 0; i < nodep->controlCount(); ++i) {
            AstNodeExpr* const controlMaskp
                = countBitsControlMask(nodep->lhsp(), nodep->controlp(i));
            selectedp = selectedp ? static_cast<AstNodeExpr*>(
                                        new AstOr{nodep->fileline(), selectedp, controlMaskp})
                                  : controlMaskp;
        }
        UASSERT_OBJ(selectedp, nodep, "$countbits requires at least one control expression");
        AstCountOnes* const newp = new AstCountOnes{
            nodep->fileline(), resizeToTwoStateBits(selectedp, nodep->lhsp()->width())};
        newp->dtypep(
            nodep->findBitDType(nodep->width(), nodep->widthMin(), nodep->dtypep()->numeric()));
        nodep->replaceWith(newp);
        VL_DO_DANGLING(pushDeletep(nodep), nodep);
    }

    void visit(AstNodeFTask* nodep) override {
        addTaskMaskDefaults(nodep);
        iterateChildren(nodep);
    }
    void visit(AstNodeFTaskRef* nodep) override {
        addTaskMaskArgs(nodep);
        iterateChildren(nodep);
    }
    void visit(AstCell* nodep) override {
        iterateChildren(nodep);
        addModuleMaskPins(nodep);
    }
    void visit(AstIf* nodep) override {
        // First lower case equality, function returns, and other four-state operations within
        // the condition.  Their result masks are inputs to the procedural truth conversion
        // below; inspecting the raw source tree would conservatively turn a known result into
        // X.  Visit the statement arms separately so neither their actions nor nested ifs are
        // processed twice.
        iterateAndNextNull(nodep->condp());
        AstNodeExpr* const oldCondp = nodep->condp();
        AstExprStmt* const holderp = VN_CAST(oldCondp, ExprStmt);
        const AstNodeExpr* const valuep = holderp ? holderp->resultp() : oldCondp;
        if ((!valuep->dtypep() || !valuep->dtypep()->isFourstate())
            && !valuep->exists([](const AstConst* const constp) {
                   return constp->num().isFourState();
               })) {
            iterateAndNextNull(nodep->thensp());
            iterateAndNextNull(nodep->elsesp());
            return;
        }

        // IEEE 1800 treats a procedural condition as true only when its four-state Boolean
        // value is known one; zero, X, and Z all select the else branch.  Lower that truth
        // test before V3Tristate so a Z in an assertion or ordinary if condition is not
        // mistaken for an unhandled electrical high-impedance driver.  Preserve any lifted
        // prerequisite statements exactly once around the new two-state predicate.
        AstNodeExpr* newCondp = truthKnownTrue(valuep);
        if (holderp) {
            AstNode* const stmtsp
                = holderp->stmtsp() ? holderp->stmtsp()->unlinkFrBackWithNext() : nullptr;
            newCondp = new AstExprStmt{oldCondp->fileline(), stmtsp, newCondp};
        }
        oldCondp->replaceWith(newCondp);
        VL_DO_DANGLING(pushDeletep(oldCondp), oldCondp);
        iterateAndNextNull(nodep->condp());
        iterateAndNextNull(nodep->thensp());
        iterateAndNextNull(nodep->elsesp());
    }
    void visit(AstCase* nodep) override {
        if (nodep->fourStateLowered()) {
            iterateChildren(nodep);
            return;
        }
        if (!needsFourStateCase(nodep)) {
            iterateChildren(nodep);
            return;
        }
        UASSERT_OBJ(!nodep->caseMatches(), nodep,
                    "case matches should have been rejected before four-state lowering");
        bool hasImpureItem = false;
        for (AstCaseItem* itemp = nodep->itemsp(); itemp;
             itemp = VN_AS(itemp->nextp(), CaseItem)) {
            for (AstNodeExpr* condp = itemp->condsp(); condp;
                 condp = VN_AS(condp->nextp(), NodeExpr)) {
                // V3LiftExpr leaves prerequisite statements local to a case item so its
                // expression remains lazy.  The resulting value must be pure because exact
                // four-state matching clones it for the value and X/Z mask paths.
                AstNodeExpr* const valuep
                    = VN_IS(condp, ExprStmt) ? VN_AS(condp, ExprStmt)->resultp() : condp;
                // A two-state item has no derived X/Z expression, so V3Case's ordered impure
                // path can evaluate it directly once.  A four-state item must have been lifted
                // to a pure value shared with its masks.
                if (!valuep->isPure() && valuep->dtypep() && valuep->dtypep()->isFourstate()) {
                    hasImpureItem = true;
                }
            }
        }
        UASSERT_OBJ(nodep->exprp()->isPure() && !hasImpureItem, nodep,
                    "Impure four-state procedural case expression should have been lifted");

        AstNodeExpr* const oldExprp = nodep->exprp();
        for (AstCaseItem* itemp = nodep->itemsp(); itemp;
             itemp = VN_AS(itemp->nextp(), CaseItem)) {
            for (AstNodeExpr* condp = itemp->condsp(); condp;) {
                AstNodeExpr* const nextp = VN_AS(condp->nextp(), NodeExpr);
                AstExprStmt* const exprstmtp = VN_CAST(condp, ExprStmt);
                AstNodeExpr* const valuep = exprstmtp ? exprstmtp->resultp() : condp;
                AstNodeExpr* matchp = nullptr;
                if (nodep->caseInside()) {
                    if (AstInsideRange* const rangep = VN_CAST(valuep, InsideRange)) {
                        AstNodeExpr* const rangetestp = rangep->newAndFromInside(
                            oldExprp->cloneTreePure(false), rangep->lhsp()->cloneTreePure(false),
                            rangep->rhsp()->cloneTreePure(false));
                        // A range comparison that evaluates to X is not a case-inside match.
                        matchp = truthKnownTrue(rangetestp);
                        VL_DO_DANGLING(rangetestp->deleteTree(), rangetestp);
                    } else {
                        // `inside` uses asymmetric wildcard equality: X/Z bits in the item are
                        // don't-cares, while X/Z in a cared selector bit cannot match.
                        matchp = wildEqKnown(oldExprp, valuep);
                    }
                } else {
                    matchp = nodep->casex() || nodep->casez()
                                 ? wildcardCaseEq(oldExprp, valuep, nodep->casex())
                                 : caseEq(oldExprp, valuep);
                }
                // The rewritten case is deliberately two-state. Logical comparisons retain a
                // four-state result dtype through width checking, so cast the exact match to a
                // bit here; otherwise the second four-state preparation pass would treat the
                // generated case as new source syntax and repeatedly expand it.
                AstNodeExpr* newp = new AstCCast{condp->fileline(), matchp, 1};
                if (exprstmtp && exprstmtp->stmtsp()) {
                    newp = new AstExprStmt{condp->fileline(),
                                           exprstmtp->stmtsp()->unlinkFrBackWithNext(), newp};
                }
                condp->replaceWith(newp);
                VL_DO_DANGLING(pushDeletep(condp), condp);
                condp = nextp;
            }
        }
        AstCaseItem* const itemsp
            = nodep->itemsp() ? nodep->itemsp()->unlinkFrBackWithNext() : nullptr;
        AstNode* const notParallelp
            = nodep->notParallelp() ? nodep->notParallelp()->unlinkFrBackWithNext() : nullptr;
        oldExprp->unlinkFrBack();
        AstCase* const newp
            = new AstCase{nodep->fileline(), VCaseType::CT_CASE,
                          new AstConst{nodep->fileline(), AstConst::BitTrue{}}, itemsp};
        newp->addNotParallelp(notParallelp);
        newp->fullPragma(nodep->fullPragma());
        newp->parallelPragma(nodep->parallelPragma());
        newp->uniquePragma(nodep->uniquePragma());
        newp->unique0Pragma(nodep->unique0Pragma());
        newp->priorityPragma(nodep->priorityPragma());
        newp->fourStateLowered(true);
        nodep->replaceWith(newp);
        VL_DO_DANGLING(pushDeletep(oldExprp), oldExprp);
        VL_DO_DANGLING(pushDeletep(nodep), nodep);
        iterateChildren(newp);
    }
    void visit(AstEq* nodep) override {
        iterateChildren(nodep);
        if ((!nodep->lhsp()->dtypep() || !nodep->lhsp()->dtypep()->isFourstate())
            && (!nodep->rhsp()->dtypep() || !nodep->rhsp()->dtypep()->isFourstate())) {
            return;
        }
        AstNodeExpr* const newp = logicalEq(nodep->lhsp(), nodep->rhsp(), false);
        nodep->replaceWith(newp);
        VL_DO_DANGLING(pushDeletep(nodep), nodep);
        iterateChildren(newp);
    }
    void visit(AstNeq* nodep) override {
        iterateChildren(nodep);
        if ((!nodep->lhsp()->dtypep() || !nodep->lhsp()->dtypep()->isFourstate())
            && (!nodep->rhsp()->dtypep() || !nodep->rhsp()->dtypep()->isFourstate())) {
            return;
        }
        AstNodeExpr* const newp = logicalEq(nodep->lhsp(), nodep->rhsp(), true);
        nodep->replaceWith(newp);
        VL_DO_DANGLING(pushDeletep(nodep), nodep);
        iterateChildren(newp);
    }
    void visit(AstEqWild* nodep) override {
        iterateChildren(nodep);
        if ((!nodep->lhsp()->dtypep() || !nodep->lhsp()->dtypep()->isFourstate())
            && (!nodep->rhsp()->dtypep() || !nodep->rhsp()->dtypep()->isFourstate())) {
            return;
        }
        AstNodeExpr* const newp = wildEq(nodep, false);
        nodep->replaceWith(newp);
        VL_DO_DANGLING(pushDeletep(nodep), nodep);
        iterateChildren(newp);
    }
    void visit(AstNeqWild* nodep) override {
        iterateChildren(nodep);
        if ((!nodep->lhsp()->dtypep() || !nodep->lhsp()->dtypep()->isFourstate())
            && (!nodep->rhsp()->dtypep() || !nodep->rhsp()->dtypep()->isFourstate())) {
            return;
        }
        AstNodeExpr* const newp = wildEq(nodep, true);
        nodep->replaceWith(newp);
        VL_DO_DANGLING(pushDeletep(nodep), nodep);
        iterateChildren(newp);
    }

    void visit(AstEqCase* nodep) override {
        iterateChildren(nodep);
        if ((!nodep->lhsp()->dtypep() || !nodep->lhsp()->dtypep()->isFourstate())
            && (!nodep->rhsp()->dtypep() || !nodep->rhsp()->dtypep()->isFourstate())) {
            return;
        }
        AstNodeExpr* const newp = caseEq(nodep->lhsp(), nodep->rhsp());
        nodep->replaceWith(newp);
        VL_DO_DANGLING(nodep->deleteTree(), nodep);
        iterateChildren(newp);
    }
    void visit(AstNeqCase* nodep) override {
        iterateChildren(nodep);
        if ((!nodep->lhsp()->dtypep() || !nodep->lhsp()->dtypep()->isFourstate())
            && (!nodep->rhsp()->dtypep() || !nodep->rhsp()->dtypep()->isFourstate())) {
            return;
        }
        AstNodeExpr* const newp
            = new AstLogNot{nodep->fileline(), caseEq(nodep->lhsp(), nodep->rhsp())};
        nodep->replaceWith(newp);
        VL_DO_DANGLING(nodep->deleteTree(), nodep);
        iterateChildren(newp);
    }
    void visit(AstNodeAssign* nodep) override {
        AstCMethodHard* const queuePopp = VN_CAST(nodep->rhsp(), CMethodHard);
        const bool queuePop
            = queuePopp && isQueuePopMethod(queuePopp->method()) && !queuePopp->pinsp();
        if (queuePop) {
            if (AstVar* const varp = fourStateLValueBaseVar(nodep->lhsp())) {
                if (m_shadows.find(varp) != m_shadows.end()) {
                    // The parent assignment consumes the value and both masks together.  Do not
                    // also treat this pop as a discarded standalone queue mutation.
                    queuePopp->fourStateShadowsAdded(true);
                }
            }
        }
        iterateChildren(nodep);
        if (!nodep->fourStateShadowsAdded() && !nodep->timingControlp()
            && (nodep->rhsp()->isPure() || queuePop)
            && (VN_IS(nodep, Assign) || VN_IS(nodep, AssignDly) || VN_IS(nodep, AssignCont)
                || VN_IS(nodep, AssignW))) {
            if (AstVar* const varp = fourStateLValueBaseVar(nodep->lhsp())) {
                const auto it = m_shadows.find(varp);
                if (it != m_shadows.end()) {
                    // V3Tristate resolves every driver of a tristate net together and writes
                    // the final X/Z masks.  Per-assignment shadow writes would race that
                    // resolved result, particularly when the net is an interface member.
                    if (varp->isTristate()) return;
                    AstNode* shadowAssignsp = nullptr;
                    const bool aggregateCReset
                        = VN_IS(nodep->rhsp(), CReset) && VN_IS(nodep->lhsp(), VarRef)
                          && (VN_IS(varp->dtypep()->skipRefp(), UnpackArrayDType)
                              || VN_IS(varp->dtypep()->skipRefp(), DynArrayDType)
                              || VN_IS(varp->dtypep()->skipRefp(), QueueDType)
                              || VN_IS(varp->dtypep()->skipRefp(), AssocArrayDType));
                    if (aggregateCReset) {
                        shadowAssignsp
                            = FourStateShadowPrepVisitor::fixedUnpackedMaskInitAssignments(
                                varp, it->second.unknownp, true);
                        shadowAssignsp = AstNode::addNext(
                            shadowAssignsp,
                            FourStateShadowPrepVisitor::fixedUnpackedMaskInitAssignments(
                                varp, it->second.zp, false));
                    } else {
                        AstNodeExpr* const unknownLhsp
                            = cloneFourStateShadowLValue(nodep->lhsp(), it->second.unknownp, true);
                        AstNodeExpr* const zLhsp
                            = cloneFourStateShadowLValue(nodep->lhsp(), it->second.zp, true);
                        if (!unknownLhsp || !zLhsp) {
                            if (unknownLhsp) {
                                VL_DO_DANGLING(unknownLhsp->deleteTree(), unknownLhsp);
                            }
                            if (zLhsp) VL_DO_DANGLING(zLhsp->deleteTree(), zLhsp);
                            return;
                        }
                        AstNodeAssign* const unknownAssignp = nodep->cloneType(
                            unknownLhsp, mask(nodep->rhsp(), MaskKind::UNKNOWN));
                        unknownAssignp->addNext(
                            nodep->cloneType(zLhsp, mask(nodep->rhsp(), MaskKind::Z)));
                        shadowAssignsp = unknownAssignp;
                    }
                    // V3Tristate still needs to see the original Z bits of a net driver in
                    // order to derive its per-bit enable.  The explicit shadow assignments
                    // above preserve the X/Z payload, while V3Tristate consumes and replaces
                    // the visible net assignment before the ordinary unknown-lowering pass.
                    // Non-net variables have no later electrical-resolution pass, so sanitize
                    // their ordinary payload here as usual.
                    if (!varp->isNet()) {
                        AstNodeExpr* const oldRhsp = nodep->rhsp();
                        AstNodeExpr* const valuep = cloneFourStateValueWithoutZ(oldRhsp);
                        oldRhsp->replaceWith(valuep);
                        VL_DO_DANGLING(pushDeletep(oldRhsp), oldRhsp);
                    }
                    nodep->fourStateShadowsAdded(true);
                    if (AstNodeExpr* const indexUnknownp = lvalueIndexUnknown(nodep->lhsp())) {
                        VNRelinker relinker;
                        nodep->unlinkFrBack(&relinker);
                        AstNode::addNext(shadowAssignsp, nodep);
                        relinker.relink(new AstIf{nodep->fileline(),
                                                  new AstLogNot{nodep->fileline(), indexUnknownp},
                                                  shadowAssignsp});
                    } else {
                        nodep->addHereThisAsNext(shadowAssignsp);
                    }
                }
            }
        }
    }
    void visit(AstCMethodHard* nodep) override {
        iterateChildren(nodep);
        if (nodep->fourStateShadowsAdded()) return;
        if (nodep->method() != VCMethod::DYN_CLEAR && nodep->method() != VCMethod::DYN_RENEW
            && nodep->method() != VCMethod::DYN_RENEW_COPY && !isQueuePushMethod(nodep->method())
            && !isQueuePopMethod(nodep->method()) && nodep->method() != VCMethod::DYN_INSERT
            && nodep->method() != VCMethod::DYN_ERASE && nodep->method() != VCMethod::ASSOC_CLEAR
            && nodep->method() != VCMethod::ASSOC_ERASE) {
            return;
        }
        AstVar* const varp = fourStateLValueBaseVar(nodep->fromp());
        const auto it = varp ? m_shadows.find(varp) : m_shadows.end();
        if (it == m_shadows.end() || varp->isNet()) return;
        AstStmtExpr* const stmtp = VN_CAST(nodep->backp(), StmtExpr);
        if (!stmtp) return;

        AstNode* calls = nullptr;
        for (const auto& item : {std::pair{MaskKind::UNKNOWN, it->second.unknownp},
                                 std::pair{MaskKind::Z, it->second.zp}}) {
            AstNodeExpr* const targetp
                = cloneFourStateShadowLValue(nodep->fromp(), item.second, true);
            if (!targetp) {
                if (calls) VL_DO_DANGLING(calls->deleteTree(), calls);
                return;
            }
            AstCMethodHard* callp = nullptr;
            if (nodep->method() == VCMethod::DYN_CLEAR
                || nodep->method() == VCMethod::ASSOC_CLEAR) {
                callp = new AstCMethodHard{nodep->fileline(), targetp, nodep->method()};
            } else if (isQueuePopMethod(nodep->method())) {
                UASSERT_OBJ(!nodep->pinsp(), nodep, "Queue pop with an argument");
                callp = new AstCMethodHard{nodep->fileline(), targetp, nodep->method()};
            } else if (isQueuePushMethod(nodep->method())) {
                UASSERT_OBJ(nodep->pinsp() && !nodep->pinsp()->nextp(), nodep,
                            "Queue push without one value");
                callp = new AstCMethodHard{nodep->fileline(), targetp, nodep->method(),
                                           mask(nodep->pinsp(), item.first)};
            } else if (nodep->method() == VCMethod::DYN_INSERT) {
                AstNodeExpr* const indexp = nodep->pinsp();
                AstNodeExpr* const valuep = indexp ? VN_CAST(indexp->nextp(), NodeExpr) : nullptr;
                UASSERT_OBJ(valuep && !valuep->nextp(), nodep,
                            "Queue insert without index and value");
                callp = new AstCMethodHard{nodep->fileline(), targetp, VCMethod::DYN_INSERT,
                                           indexp->cloneTreePure(false)};
                callp->addPinsp(mask(valuep, item.first));
            } else if (nodep->method() == VCMethod::DYN_ERASE
                       || nodep->method() == VCMethod::ASSOC_ERASE) {
                UASSERT_OBJ(nodep->pinsp() && !nodep->pinsp()->nextp(), nodep,
                            "Queue erase without one index");
                callp = new AstCMethodHard{nodep->fileline(), targetp, VCMethod::DYN_ERASE,
                                           nodep->pinsp()->cloneTreePure(false)};
            } else {
                AstNodeExpr* const sizeFromp = nodep->fromp()->cloneTreePure(false);
                V3LinkLValue::linkLValueSet(sizeFromp, false);
                AstCMethodHard* const sizep
                    = new AstCMethodHard{nodep->fileline(), sizeFromp, VCMethod::DYN_SIZE};
                sizep->dtypeSetInt();
                sizep->didWidth(true);
                sizep->protect(false);
                const AstDynArrayDType* const dtypep
                    = VN_AS(varp->dtypep()->skipRefp(), DynArrayDType);
                V3Number fillNumber{nodep->fileline(), dtypep->subDTypep()->width(), 0};
                if (item.first == MaskKind::UNKNOWN) fillNumber.setAllBits1();
                AstNodeExpr* const fillp = new AstConst{nodep->fileline(), fillNumber};
                if (nodep->method() == VCMethod::DYN_RENEW) {
                    callp = new AstCMethodHard{nodep->fileline(), targetp,
                                               VCMethod::DYN_RENEW_FILL, sizep};
                    callp->addPinsp(fillp);
                } else {
                    AstNodeExpr* const sizeArgp = nodep->pinsp();
                    AstNodeExpr* const sourcep
                        = sizeArgp ? VN_CAST(sizeArgp->nextp(), NodeExpr) : nullptr;
                    UASSERT_OBJ(sourcep && !sourcep->nextp(), nodep,
                                "Dynamic renew-copy without source array");
                    callp = new AstCMethodHard{nodep->fileline(), targetp,
                                               VCMethod::DYN_RENEW_COPY_FILL, sizep};
                    callp->addPinsp(mask(sourcep, item.first));
                    callp->addPinsp(fillp);
                }
            }
            callp->dtypeSetVoid();
            callp->didWidth(true);
            callp->protect(false);
            calls = AstNode::addNext(calls, callp->makeStmt());
        }
        AstNodeExpr* valueArgp = nullptr;
        if (isQueuePushMethod(nodep->method())) {
            valueArgp = nodep->pinsp();
        } else if (nodep->method() == VCMethod::DYN_INSERT) {
            valueArgp = nodep->pinsp() ? VN_CAST(nodep->pinsp()->nextp(), NodeExpr) : nullptr;
        }
        if (valueArgp) {
            AstNodeExpr* const valuep = cloneFourStateValueWithoutZ(valueArgp);
            valueArgp->replaceWith(valuep);
            VL_DO_DANGLING(pushDeletep(valueArgp), valueArgp);
        }
        nodep->fourStateShadowsAdded(true);
        stmtp->addNextHere(calls);
    }
    void visit(AstNode* nodep) override { iterateChildren(nodep); }

public:
    static AstNodeExpr* newMaskExpression(const AstNodeExpr* nodep, bool zMask) {
        const FourStateShadowMap emptyShadows;
        const FourStatePreTristateVisitor visitor{emptyShadows};
        return visitor.mask(nodep, zMask ? MaskKind::Z : MaskKind::UNKNOWN);
    }

    FourStatePreTristateVisitor(AstNetlist* nodep, const FourStateShadowMap& shadows)
        : m_shadows{shadows} {
        iterate(nodep);
    }

private:
    explicit FourStatePreTristateVisitor(const FourStateShadowMap& shadows)
        : m_shadows{shadows} {}
};

class FourStateTristateLinkClearVisitor final : public VNVisitor {
    bool m_keepTaskMaskLinks = false;  // Keep DPI-import masks until V3Task emits the ABI bridge

    void visit(AstNodeFTask* nodep) override {
        VL_RESTORER(m_keepTaskMaskLinks);
        m_keepTaskMaskLinks = nodep->dpiImport() || nodep->dpiExport();
        iterateChildren(nodep);
    }
    void visit(AstVar* nodep) override {
        const bool keepProtectLibPortLinks
            = !v3Global.opt.libCreate().empty() && nodep->isPrimaryIO();
        if (!m_keepTaskMaskLinks && !keepProtectLibPortLinks
            && !(v3Global.opt.vpi() && nodep->isSigUserRdPublic())) {
            nodep->fourStateUnknownp(nullptr);
            nodep->fourStateZp(nullptr);
        }
        nodep->tristateEnp(nullptr);
        iterateChildren(nodep);
    }
    void visit(AstNode* nodep) override { iterateChildren(nodep); }

public:
    explicit FourStateTristateLinkClearVisitor(AstNetlist* nodep) { iterate(nodep); }
};

}  // namespace

//######################################################################

class UnknownVisitor final : public VNVisitor {
    // NODE STATE
    // Cleared on Netlist
    //  AstSel::user()          -> bool.  Set true if already processed
    //  AstArraySel::user()     -> bool.  Set true if already processed
    //  AstNode::user2p()       -> AstIf* Inserted if assignment for conditional
    const VNUser1InUse m_inuser1;
    const VNUser2InUse m_inuser2;
    // AstNodeAssign: shadows inserted; AstNodeExpr: bounded LHS receivers captured
    const VNUser3InUse m_inuser3;
    static const std::string s_xrandPrefix;

    // STATE - across all visitors
    VDouble0 m_statUnkVars;  // Statistic of xrand variable created
    VDouble0 m_statElses;  // Statistic of else branches created for array selects
    VDouble0 m_statBoundReceivers;  // Dynamic receivers captured before bounds checks
    V3UniqueNames m_lvboundNames;  // For generating unique temporary variable names
    std::unique_ptr<V3UniqueNames> m_xrandNames;  // For generating unique temporary variable names
    const FourStateShadowMap& m_fourStateShadows;

    // STATE - for current visit position (use VL_RESTORER)
    AstNodeModule* m_modp = nullptr;  // Current module
    AstNodeFTask* m_ftaskp = nullptr;  // Current function/task
    AstCMethodHard* m_methodp = nullptr;  // Method whose receiver is being lowered
    AstNodeExpr* m_methodValidp = nullptr;  // Bounds condition for a borrowed receiver
    bool m_constXCvt = false;  // Convert X's
    bool m_allowXUnique = true;  // Allow unique assignments

    // METHODS

    void addVar(AstVar* varp) {
        if (m_ftaskp) {
            varp->funcLocal(true);
            varp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
            if (m_ftaskp->stmtsp())
                m_ftaskp->stmtsp()->addHereThisAsNext(varp);
            else
                m_ftaskp->addStmtsp(varp);
        } else {
            if (m_modp->stmtsp())
                m_modp->stmtsp()->addHereThisAsNext(varp);
            else
                m_modp->addStmtsp(varp);
        }
    }

    void captureBoundReceivers(AstNodeExpr* const lhsp, AstNodeExpr* const condp) {
        // Several dimensions can guard one lvalue. Inspect its receivers only once, and
        // retain their evaluation even when one of those dimensions is out of range.
        if (lhsp->user3SetOnce()) return;
        const auto hasSideEffects = [](AstNode* const np) { return !np->isPure(); };
        if (!lhsp->exists(hasSideEffects) && !condp->exists(hasSideEffects)) return;
        AstNode* stmtp = lhsp->backp();
        while (!VN_IS(stmtp, NodeStmt)) stmtp = stmtp->backp();
        lhsp->foreach([&](AstMemberSel* const memberp) {
            AstNodeExpr* const receiverp = memberp->fromp();
            bool dynamic = receiverp->isClassHandleValue();
            if (const AstIfaceRefDType* const ifacep
                = VN_CAST(receiverp->dtypep()->skipRefp(), IfaceRefDType)) {
                dynamic = ifacep->isVirtual();
            }
            if (!dynamic) return;
            AstVar* const varp = new AstVar{receiverp->fileline(), VVarType::MODULETEMP,
                                            m_lvboundNames.get(memberp), receiverp->dtypep()};
            varp->isInternal(true);
            varp->noReset(true);
            varp->liftedTemp(true);
            addVar(varp);
            receiverp->replaceWith(new AstVarRef{receiverp->fileline(), varp, VAccess::READ});
            V3LinkLValue::linkLValueSet(receiverp, false);
            stmtp->addHereThisAsNext(new AstAssign{
                receiverp->fileline(), new AstVarRef{receiverp->fileline(), varp, VAccess::WRITE},
                receiverp});
            ++m_statBoundReceivers;
        });
    }

    void replaceBoundLvalue(AstNodeExpr* nodep, AstNodeExpr* condp) {
        // Spec says a out-of-range LHS SEL results in a NOP.
        // We wrap the expression into IF
        AstNodeExpr* prep = nodep;

        // Scan back to put the condlvalue above all selects (IE top of the lvalue)
        while (VN_IS(prep->backp(), NodeSel) || VN_IS(prep->backp(), Sel)
               || VN_IS(prep->backp(), MemberSel) || VN_IS(prep->backp(), StructSel)) {
            prep = VN_AS(prep->backp(), NodeExpr);
        }
        if (VN_IS(prep->backp(), AssignForce) || VN_IS(prep->backp(), Release)) {
            // The conversion done in this function breaks force and release statements
            nodep->v3warn(E_UNSUPPORTED,
                          "Unsupported: Force / release statement with complex select expression");
            VL_DO_DANGLING(condp->deleteTree(), condp);
            return;
        }
        captureBoundReceivers(prep, condp);
        FileLine* const fl = nodep->fileline();
        VL_DANGLING(nodep);  // Zap it so we don't use it by mistake - use prep

        // Already exists; rather than IF(a,... IF(b... optimize to IF(a&&b,
        // Saves us teaching V3Const how to optimize, and it won't be needed again.
        if (const AstIf* const ifp = VN_AS(prep->user2p(), If)) {
            VNRelinker replaceHandle;
            AstNodeExpr* const earliercondp = ifp->condp()->unlinkFrBack(&replaceHandle);
            AstNodeExpr* const newp = new AstLogAnd{condp->fileline(), condp, earliercondp};
            UINFO(4, "Edit BOUNDLVALUE " << newp);
            replaceHandle.relink(newp);
        } else {
            AstNode* stmtp = prep->backp();  // Grab above point before we replace 'prep'
            while (!VN_IS(stmtp, NodeStmt)) stmtp = stmtp->backp();
            VNRelinker replaceHandle;
            AstNode* const origStmtp = stmtp->unlinkFrBack(&replaceHandle);
            AstNode* elseStmtp = nullptr;
            const bool hasSideEffects = origStmtp->exists(
                [](AstNode* const np) { return !np->isPure() || np->isTimingControl(); });
            if (hasSideEffects) {
                // Copy original statement and replace `prep` with reference to tmp var to make
                // sure that side effect will take place
                m_statElses++;
                elseStmtp = origStmtp->cloneTree(false);
                AstVar* const varp = new AstVar{fl, VVarType::MODULETEMP, m_lvboundNames.get(prep),
                                                prep->dtypep()};
                addVar(varp);
                AstNode* const prepCopyp = prep->clonep();
                prepCopyp->replaceWith(new AstVarRef{fl, varp, VAccess::WRITE});
                pushDeletep(prepCopyp);
            }
            AstIf* const newp = new AstIf{fl, condp, origStmtp, elseStmtp};
            replaceHandle.relink(newp);
            newp->branchPred(VBranchPred::BP_LIKELY);
            newp->isBoundsCheck(true);
            prep->user2p(newp);  // Save so we may LogAnd it next time
        }
    }

    AstVar* createAddTemp(const AstNodeExpr* const nodep) {
        AstVar* const varp = new AstVar{nodep->fileline(), VVarType::XTEMP,
                                        m_xrandNames->get(nodep), nodep->dtypep()};
        addVar(varp);
        return varp;
    }

    // Returns true if it is known at compile time that `msbConstp` is greater than or equal
    // `exprp`
    static bool isStaticlyGte(AstConst* const msbConstp, const AstNodeExpr* const exprp) {
        // If the bound is at least the maximum value the index expression can
        // represent, the select is always in range. '(1 << width)' is undefined
        // behavior for width >= 31, so compare with 64-bit unsigned arithmetic
        if (msbConstp->width() >= exprp->width() && exprp->width() < 64
            && msbConstp->num().toUQuad() >= (1ULL << exprp->width()) - 1) {
            return true;
        }
        if (const AstConst* const constp = VN_CAST(exprp, Const)) {
            if (V3Number{msbConstp}.opGte(msbConstp->num(), constp->num()).isNeqZero()) {
                return true;
            }
        }
        return false;
    }
    AstNodeExpr* newExprStmtOrClone(AstNodeExpr*& exprp) {
        if (!exprp->isPure()) {
            AstVar* const varp = createAddTemp(exprp);
            FileLine* const fl = exprp->fileline();
            exprp = new AstExprStmt{
                fl, new AstAssign{fl, new AstVarRef{fl, varp, VAccess::WRITE}, exprp},
                new AstVarRef{fl, varp, VAccess::READ}};
            return new AstVarRef{fl, varp, VAccess::READ};
        }
        return exprp->cloneTreePure(false);
    }

    enum class FourStateMaskKind : uint8_t { UNKNOWN, Z };

    struct FourStateTruth final {
        AstNodeExpr* knownTruep;
        AstNodeExpr* knownFalsep;
        AstNodeExpr* unknownp;
    };

    static AstConst* fourStateMaskConst(const AstNodeExpr* exprp, bool ones) {
        V3Number num{exprp->fileline(), exprp->width(), 0};
        if (ones) {
            num.setAllBits1();
        } else {
            num.setAllBits0();
        }
        return new AstConst{exprp->fileline(), num};
    }

    FourStateTruth fourStateTruth(const AstNodeExpr* exprp) const {
        FileLine* const flp = exprp->fileline();

        // Build all three truth states together.  Building each state independently makes a
        // long left-associated &&/|| chain expand exponentially because every parent asks for
        // both the unknown and known-false/known-true form of the same child.
        if (const AstLogNot* const notp = VN_CAST(exprp, LogNot)) {
            FourStateTruth state = fourStateTruth(notp->lhsp());
            std::swap(state.knownTruep, state.knownFalsep);
            return state;
        }
        if (const AstLogAnd* const andp = VN_CAST(exprp, LogAnd)) {
            FourStateTruth lhs = fourStateTruth(andp->lhsp());
            FourStateTruth rhs = fourStateTruth(andp->rhsp());
            AstNodeExpr* const lhsFalseForUnknownp = lhs.knownFalsep->cloneTreePure(false);
            AstNodeExpr* const rhsFalseForUnknownp = rhs.knownFalsep->cloneTreePure(false);
            AstNodeExpr* const knownTruep
                = new AstLogAnd{flp, lhs.knownTruep, rhs.knownTruep};
            AstNodeExpr* const knownFalsep
                = new AstLogOr{flp, lhs.knownFalsep, rhs.knownFalsep};
            AstNodeExpr* const unknownp = new AstLogOr{
                flp,
                new AstLogAnd{flp, lhs.unknownp,
                              new AstLogNot{flp, rhsFalseForUnknownp}},
                new AstLogAnd{flp, rhs.unknownp,
                              new AstLogNot{flp, lhsFalseForUnknownp}}};
            return {knownTruep, knownFalsep, unknownp};
        }
        if (const AstLogOr* const orp = VN_CAST(exprp, LogOr)) {
            FourStateTruth lhs = fourStateTruth(orp->lhsp());
            FourStateTruth rhs = fourStateTruth(orp->rhsp());
            AstNodeExpr* const lhsTrueForUnknownp = lhs.knownTruep->cloneTreePure(false);
            AstNodeExpr* const rhsTrueForUnknownp = rhs.knownTruep->cloneTreePure(false);
            AstNodeExpr* const knownTruep
                = new AstLogOr{flp, lhs.knownTruep, rhs.knownTruep};
            AstNodeExpr* const knownFalsep
                = new AstLogAnd{flp, lhs.knownFalsep, rhs.knownFalsep};
            AstNodeExpr* const unknownp = new AstLogOr{
                flp,
                new AstLogAnd{flp, lhs.unknownp, new AstLogNot{flp, rhsTrueForUnknownp}},
                new AstLogAnd{flp, rhs.unknownp, new AstLogNot{flp, lhsTrueForUnknownp}}};
            return {knownTruep, knownFalsep, unknownp};
        }

        AstNodeExpr* const unknownp = fourStateMask(exprp, FourStateMaskKind::UNKNOWN);
        AstNodeExpr* const unknownForFalsep = unknownp->cloneTreePure(false);
        AstNodeExpr* const unknownForTruep = unknownp->cloneTreePure(false);
        AstNodeExpr* const knownOnep = new AstRedOr{
            flp, new AstAnd{flp, const_cast<AstNodeExpr*>(exprp)->cloneTreePure(false),
                            new AstNot{flp, unknownForTruep}}};
        AstNodeExpr* const knownFalsep = new AstLogAnd{
            flp, new AstLogNot{flp, new AstRedOr{flp, unknownForFalsep}},
            new AstLogNot{flp, knownOnep->cloneTreePure(false)}};
        AstNodeExpr* const truthUnknownp
            = new AstLogAnd{flp, new AstRedOr{flp, unknownp},
                            new AstLogNot{flp, knownOnep->cloneTreePure(false)}};
        return {knownOnep, knownFalsep, truthUnknownp};
    }

    AstNodeExpr* fourStateTruthUnknown(const AstNodeExpr* exprp) const {
        FourStateTruth state = fourStateTruth(exprp);
        VL_DO_DANGLING(state.knownTruep->deleteTree(), state.knownTruep);
        VL_DO_DANGLING(state.knownFalsep->deleteTree(), state.knownFalsep);
        return state.unknownp;
    }

    AstNodeExpr* fourStateReductionAndUnknown(const AstNodeExpr* exprp) const {
        FileLine* const flp = exprp->fileline();
        AstNodeExpr* const unknownp = fourStateMask(exprp, FourStateMaskKind::UNKNOWN);
        AstNodeExpr* const knownZerop = new AstRedOr{
            flp,
            new AstAnd{flp, new AstNot{flp, const_cast<AstNodeExpr*>(exprp)->cloneTreePure(false)},
                       new AstNot{flp, unknownp->cloneTreePure(false)}}};
        return new AstLogAnd{flp, new AstRedOr{flp, unknownp}, new AstLogNot{flp, knownZerop}};
    }

    AstNodeExpr* fourStateShiftMask(const AstNodeBiop* shiftp, FourStateMaskKind kind) const {
        FileLine* const flp = shiftp->fileline();
        AstNodeExpr* const lhsMaskp = fourStateMask(shiftp->lhsp(), kind);
        AstNodeExpr* const rhsValuep = shiftp->rhsp()->cloneTreePure(false);
        AstNodeExpr* shiftedp = nullptr;
        if (VN_IS(shiftp, ShiftL)) {
            shiftedp = new AstShiftL{flp, lhsMaskp, rhsValuep, shiftp->width()};
        } else if (VN_IS(shiftp, ShiftR)) {
            shiftedp = new AstShiftR{flp, lhsMaskp, rhsValuep, shiftp->width()};
        } else {
            UASSERT_OBJ(VN_IS(shiftp, ShiftRS), shiftp, "Unexpected four-state shift");
            shiftedp = new AstShiftRS{flp, lhsMaskp, rhsValuep, shiftp->width()};
        }
        return new AstCond{
            flp, new AstRedOr{flp, fourStateMask(shiftp->rhsp(), FourStateMaskKind::UNKNOWN)},
            fourStateMaskConst(shiftp, kind == FourStateMaskKind::UNKNOWN), shiftedp};
    }

    AstNodeExpr* fourStateWildEqUnknown(const AstNodeBiop* nodep) const {
        FileLine* const flp = nodep->fileline();
        AstNodeExpr* const lUnknownp = fourStateMask(nodep->lhsp(), FourStateMaskKind::UNKNOWN);
        AstNodeExpr* const rUnknownp = fourStateMask(nodep->rhsp(), FourStateMaskKind::UNKNOWN);
        AstNodeExpr* const carep = new AstNot{flp, rUnknownp};
        AstNodeExpr* const unknownRelevantp
            = new AstAnd{flp, lUnknownp->cloneTreePure(false), carep->cloneTreePure(false)};
        AstNodeExpr* const knownMismatchp
            = new AstAnd{flp,
                         new AstAnd{flp,
                                    new AstXor{flp, nodep->lhsp()->cloneTreePure(false),
                                               nodep->rhsp()->cloneTreePure(false)},
                                    carep},
                         new AstNot{flp, lUnknownp}};
        return new AstLogAnd{flp, new AstRedOr{flp, unknownRelevantp},
                             new AstLogNot{flp, new AstRedOr{flp, knownMismatchp}}};
    }

    AstNodeExpr* fourStateWildEq(const AstNodeBiop* nodep, bool neq) const {
        FileLine* const flp = nodep->fileline();
        AstNodeExpr* const unknownp = fourStateWildEqUnknown(nodep);
        AstNodeExpr* const lUnknownp = fourStateMask(nodep->lhsp(), FourStateMaskKind::UNKNOWN);
        AstNodeExpr* const rUnknownp = fourStateMask(nodep->rhsp(), FourStateMaskKind::UNKNOWN);
        AstNodeExpr* const carep = new AstNot{flp, rUnknownp};
        AstNodeExpr* const unknownRelevantp
            = new AstAnd{flp, lUnknownp->cloneTreePure(false), carep->cloneTreePure(false)};
        AstNodeExpr* const knownMismatchp
            = new AstAnd{flp,
                         new AstAnd{flp,
                                    new AstXor{flp, nodep->lhsp()->cloneTreePure(false),
                                               nodep->rhsp()->cloneTreePure(false)},
                                    carep},
                         new AstNot{flp, lUnknownp}};
        AstNodeExpr* knownp = new AstLogNot{
            flp, new AstRedOr{flp, new AstOr{flp, knownMismatchp, unknownRelevantp}}};
        if (neq) knownp = new AstLogNot{flp, knownp};
        V3Number xValue{flp, 1, 0};
        xValue.setAllBitsX();
        return new AstCond{flp, unknownp, new AstConst{flp, xValue}, knownp};
    }

    AstNodeExpr* fourStateIndexUnknown(const AstNodeExpr* exprp) const {
        const AstNodeExpr* fromp = nullptr;
        AstNodeExpr* indexp = nullptr;
        if (const AstSel* const selp = VN_CAST(exprp, Sel)) {
            fromp = selp->fromp();
            indexp = selp->lsbp();
        } else if (const AstArraySel* const selp = VN_CAST(exprp, ArraySel)) {
            fromp = selp->fromp();
            indexp = selp->bitp();
        } else if (const AstAssocSel* const selp = VN_CAST(exprp, AssocSel)) {
            fromp = selp->fromp();
            indexp = selp->bitp();
        } else if (const AstCMethodHard* const methodp = VN_CAST(exprp, CMethodHard)) {
            if ((methodp->method() != VCMethod::ARRAY_AT
                 && methodp->method() != VCMethod::ARRAY_AT_BACK
                 && methodp->method() != VCMethod::ARRAY_AT_WRITE
                 && methodp->method() != VCMethod::DYN_AT_WRITE_APPEND
                 && methodp->method() != VCMethod::DYN_AT_WRITE_APPEND_BACK)
                || !methodp->pinsp() || methodp->pinsp()->nextp()) {
                return nullptr;
            }
            fromp = methodp->fromp();
            indexp = methodp->pinsp();
        } else {
            return nullptr;
        }
        AstNodeExpr* resultp = fourStateIndexUnknown(fromp);
        if (indexp->dtypep()->isFourstate()) {
            AstNodeExpr* const currentp = new AstRedOr{
                exprp->fileline(), fourStateMask(indexp, FourStateMaskKind::UNKNOWN)};
            resultp = resultp ? static_cast<AstNodeExpr*>(
                                    new AstLogOr{exprp->fileline(), resultp, currentp})
                              : currentp;
        }
        return resultp;
    }

    AstNodeExpr* fourStateMaskImpl(const AstNodeExpr* exprp, FourStateMaskKind kind) const {
        if (!exprp->dtypep()) return fourStateMaskConst(exprp, false);
        if (const AstConst* const constp = VN_CAST(exprp, Const)) {
            V3Number num{exprp->fileline(), exprp->width(), 0};
            if (kind == FourStateMaskKind::UNKNOWN) {
                num.opBitsXZ(constp->num());
            } else {
                num.opBitsZ(constp->num());
            }
            return new AstConst{exprp->fileline(), num};
        }
        if (const AstConsAssoc* const consp = VN_CAST(exprp, ConsAssoc)) {
            const AstAssocArrayDType* const sourcep
                = VN_AS(exprp->dtypep()->skipRefp(), AssocArrayDType);
            AstNodeExpr* const defaultp
                = consp->defaultp() ? fourStateMask(consp->defaultp(), kind)
                                    : static_cast<AstNodeExpr*>(newBitMaskConst(
                                          exprp->fileline(), sourcep->subDTypep()->width(),
                                          kind == FourStateMaskKind::UNKNOWN));
            AstConsAssoc* const newp = new AstConsAssoc{exprp->fileline(), defaultp};
            newp->dtypep(newAssocMaskDType(exprp));
            return newp;
        }
        if (const AstSetAssoc* const setp = VN_CAST(exprp, SetAssoc)) {
            AstNodeExpr* const lhsp = fourStateMask(setp->lhsp(), kind);
            AstSetAssoc* const newp
                = new AstSetAssoc{exprp->fileline(), lhsp,
                                  setp->keyp() ? setp->keyp()->cloneTreePure(false) : nullptr,
                                  fourStateMask(setp->valuep(), kind)};
            newp->dtypeFrom(lhsp);
            return newp;
        }
        if (const AstEq* const eqp = VN_CAST(exprp, Eq)) {
            if (kind == FourStateMaskKind::Z) return fourStateMaskConst(exprp, false);
            return new AstRedOr{exprp->fileline(),
                                new AstOr{exprp->fileline(),
                                          fourStateMask(eqp->lhsp(), FourStateMaskKind::UNKNOWN),
                                          fourStateMask(eqp->rhsp(), FourStateMaskKind::UNKNOWN)}};
        }
        if (const AstNeq* const neqp = VN_CAST(exprp, Neq)) {
            if (kind == FourStateMaskKind::Z) return fourStateMaskConst(exprp, false);
            return new AstRedOr{
                exprp->fileline(),
                new AstOr{exprp->fileline(),
                          fourStateMask(neqp->lhsp(), FourStateMaskKind::UNKNOWN),
                          fourStateMask(neqp->rhsp(), FourStateMaskKind::UNKNOWN)}};
        }
        if (VN_IS(exprp, EqWild) || VN_IS(exprp, NeqWild)) {
            if (kind == FourStateMaskKind::Z) return fourStateMaskConst(exprp, false);
            return fourStateWildEqUnknown(VN_AS(exprp, NodeBiop));
        }
        if (VN_IS(exprp, CountBits) || VN_IS(exprp, CountOnes) || VN_IS(exprp, IsUnknown)
            || VN_IS(exprp, OneHot) || VN_IS(exprp, OneHot0)) {
            return fourStateMaskConst(exprp, false);
        }
        if (const AstLogNot* const notp = VN_CAST(exprp, LogNot)) {
            if (kind == FourStateMaskKind::Z) return fourStateMaskConst(exprp, false);
            return fourStateTruthUnknown(notp->lhsp());
        }
        if (const AstLogAnd* const andp = VN_CAST(exprp, LogAnd)) {
            if (kind == FourStateMaskKind::Z) return fourStateMaskConst(exprp, false);
            return fourStateTruthUnknown(andp);
        }
        if (const AstLogOr* const orp = VN_CAST(exprp, LogOr)) {
            if (kind == FourStateMaskKind::Z) return fourStateMaskConst(exprp, false);
            return fourStateTruthUnknown(orp);
        }
        if (VN_IS(exprp, Add) || VN_IS(exprp, Div) || VN_IS(exprp, DivS) || VN_IS(exprp, ModDiv)
            || VN_IS(exprp, ModDivS) || VN_IS(exprp, Mul) || VN_IS(exprp, Pow)
            || VN_IS(exprp, PowSS) || VN_IS(exprp, PowSU) || VN_IS(exprp, PowUS)
            || VN_IS(exprp, Sub)) {
            if (kind == FourStateMaskKind::Z) return fourStateMaskConst(exprp, false);
            const AstNodeBiop* const arithmeticp = VN_AS(exprp, NodeBiop);
            // AstPow's exponent is self-determined, so its mask need not have the result width.
            // Reduce each operand before combining them to keep this post-width AST well-typed.
            AstNodeExpr* const anyUnknownp = new AstLogOr{
                exprp->fileline(),
                new AstRedOr{exprp->fileline(),
                             fourStateMask(arithmeticp->lhsp(), FourStateMaskKind::UNKNOWN)},
                new AstRedOr{exprp->fileline(),
                             fourStateMask(arithmeticp->rhsp(), FourStateMaskKind::UNKNOWN)}};
            return new AstReplicate{exprp->fileline(), anyUnknownp,
                                    static_cast<uint32_t>(exprp->width())};
        }
        if (const AstNegate* const negatep = VN_CAST(exprp, Negate)) {
            if (kind == FourStateMaskKind::Z) return fourStateMaskConst(exprp, false);
            return new AstReplicate{
                exprp->fileline(),
                new AstRedOr{exprp->fileline(),
                             fourStateMask(negatep->lhsp(), FourStateMaskKind::UNKNOWN)},
                static_cast<uint32_t>(exprp->width())};
        }
        if (VN_IS(exprp, Gt) || VN_IS(exprp, Gte) || VN_IS(exprp, GtS) || VN_IS(exprp, GteS)
            || VN_IS(exprp, Lt) || VN_IS(exprp, Lte) || VN_IS(exprp, LtS) || VN_IS(exprp, LteS)) {
            if (kind == FourStateMaskKind::Z) return fourStateMaskConst(exprp, false);
            const AstNodeBiop* const comparep = VN_AS(exprp, NodeBiop);
            return new AstRedOr{
                exprp->fileline(),
                new AstOr{exprp->fileline(),
                          fourStateMask(comparep->lhsp(), FourStateMaskKind::UNKNOWN),
                          fourStateMask(comparep->rhsp(), FourStateMaskKind::UNKNOWN)}};
        }
        if (const AstNodeBiop* const shiftp = VN_CAST(exprp, NodeBiop)) {
            if (VN_IS(shiftp, ShiftL) || VN_IS(shiftp, ShiftR) || VN_IS(shiftp, ShiftRS)) {
                return fourStateShiftMask(shiftp, kind);
            }
        }
        if (const AstCond* const condp = VN_CAST(exprp, Cond)) {
            AstNodeExpr* const condUnknownp = fourStateTruthUnknown(condp->condp());
            AstNodeExpr* const thenMaskp = fourStateMask(condp->thenp(), kind);
            AstNodeExpr* const elseMaskp = fourStateMask(condp->elsep(), kind);
            AstNodeExpr* const knownResultp
                = new AstCond{exprp->fileline(), condp->condp()->cloneTreePure(false),
                              thenMaskp->cloneTreePure(false), elseMaskp->cloneTreePure(false)};
            AstNodeExpr* unknownResultp = nullptr;
            if (kind == FourStateMaskKind::Z) {
                unknownResultp = new AstAnd{exprp->fileline(), thenMaskp, elseMaskp};
            } else {
                AstNodeExpr* const eitherUnknownp
                    = new AstOr{exprp->fileline(), thenMaskp->cloneTreePure(false),
                                elseMaskp->cloneTreePure(false)};
                AstNodeExpr* const knownDiffp = new AstAnd{
                    exprp->fileline(),
                    new AstXor{exprp->fileline(), condp->thenp()->cloneTreePure(false),
                               condp->elsep()->cloneTreePure(false)},
                    new AstNot{exprp->fileline(), eitherUnknownp->cloneTreePure(false)}};
                unknownResultp = new AstOr{exprp->fileline(), eitherUnknownp, knownDiffp};
                VL_DO_DANGLING(thenMaskp->deleteTree(), thenMaskp);
                VL_DO_DANGLING(elseMaskp->deleteTree(), elseMaskp);
            }
            return new AstCond{exprp->fileline(), condUnknownp, unknownResultp, knownResultp};
        }
        if (const AstVarXRef* const refp = VN_CAST(exprp, VarXRef)) {
            const auto it = m_fourStateShadows.find(refp->varp());
            if (it != m_fourStateShadows.end()) {
                AstVar* const maskp
                    = kind == FourStateMaskKind::UNKNOWN ? it->second.unknownp : it->second.zp;
                AstVarXRef* const newp
                    = new AstVarXRef{exprp->fileline(), maskp, refp->dotted(), VAccess::READ};
                newp->inlinedDots(refp->inlinedDots());
                newp->containsGenBlock(refp->containsGenBlock());
                return newp;
            }
        }
        if (const AstVarRef* const refp = VN_CAST(exprp, VarRef)) {
            const auto it = m_fourStateShadows.find(refp->varp());
            if (it != m_fourStateShadows.end()) {
                AstVar* const maskp
                    = kind == FourStateMaskKind::UNKNOWN ? it->second.unknownp : it->second.zp;
                return new AstVarRef{exprp->fileline(), refp->classOrPackagep(), maskp,
                                     VAccess::READ};
            }
        }
        // A class member may itself be an unpacked aggregate with four-state leaves.  Select
        // the parallel aggregate member before applying the scalar known-value shortcut.
        if (const AstMemberSel* const selp = VN_CAST(exprp, MemberSel)) {
            const auto it = m_fourStateShadows.find(selp->varp());
            if (it != m_fourStateShadows.end()) {
                AstVar* const maskp
                    = kind == FourStateMaskKind::UNKNOWN ? it->second.unknownp : it->second.zp;
                AstMemberSel* const newp = new AstMemberSel{
                    exprp->fileline(), selp->fromp()->cloneTreePure(false), maskp};
                newp->access(VAccess::READ);
                return newp;
            }
        }
        // As above, inspect a sampled aggregate's payload before applying the scalar
        // known-value fallback to its aggregate dtype.
        if (const AstSampled* const sampledp = VN_CAST(exprp, Sampled)) {
            AstNodeExpr* const maskp = fourStateMask(VN_AS(sampledp->exprp(), NodeExpr), kind);
            return new AstSampled{exprp->fileline(), maskp, maskp->dtypep(), sampledp->internal(),
                                  sampledp->assertLive()};
        }
        if (!exprp->dtypep()->isFourstate()) return fourStateMaskConst(exprp, false);
        if (const AstVarXRef* const refp = VN_CAST(exprp, VarXRef)) {
            const auto it = m_fourStateShadows.find(refp->varp());
            if (it == m_fourStateShadows.end()) {
                return fourStateMaskConst(exprp, !refp->varp()->isIO()
                                                     && kind == FourStateMaskKind::UNKNOWN);
            }
            AstVar* const maskp
                = kind == FourStateMaskKind::UNKNOWN ? it->second.unknownp : it->second.zp;
            AstVarXRef* const newp
                = new AstVarXRef{exprp->fileline(), maskp, refp->dotted(), VAccess::READ};
            newp->inlinedDots(refp->inlinedDots());
            newp->containsGenBlock(refp->containsGenBlock());
            return newp;
        }
        if (const AstVarRef* const refp = VN_CAST(exprp, VarRef)) {
            const auto it = m_fourStateShadows.find(refp->varp());
            if (it == m_fourStateShadows.end()) {
                // Primary inputs currently have a two-state public API, so no X/Z can enter
                // through them yet. Treat other unsupported storage conservatively below.
                return fourStateMaskConst(exprp, !refp->varp()->isIO()
                                                     && kind == FourStateMaskKind::UNKNOWN);
            }
            AstVar* const maskp
                = kind == FourStateMaskKind::UNKNOWN ? it->second.unknownp : it->second.zp;
            return new AstVarRef{exprp->fileline(), refp->classOrPackagep(), maskp, VAccess::READ};
        }
        if (const AstArraySel* const selp = VN_CAST(exprp, ArraySel)) {
            AstNodeExpr* const selectedMaskp
                = new AstArraySel{exprp->fileline(), fourStateMask(selp->fromp(), kind),
                                  selp->bitp()->cloneTreePure(false)};
            if (!VN_IS(exprp->dtypep()->skipRefp(), BasicDType)) return selectedMaskp;
            AstNodeExpr* const indexUnknownp = fourStateIndexUnknown(exprp);
            if (!indexUnknownp) return selectedMaskp;
            return new AstCond{exprp->fileline(), indexUnknownp,
                               fourStateMaskConst(exprp, kind == FourStateMaskKind::UNKNOWN),
                               selectedMaskp};
        }
        if (const AstAssocSel* const selp = VN_CAST(exprp, AssocSel)) {
            AstNodeExpr* const selectedMaskp
                = new AstAssocSel{exprp->fileline(), fourStateMask(selp->fromp(), kind),
                                  selp->bitp()->cloneTreePure(false)};
            AstNodeExpr* const indexUnknownp = fourStateIndexUnknown(exprp);
            if (!indexUnknownp) return selectedMaskp;
            return new AstCond{exprp->fileline(), indexUnknownp,
                               fourStateMaskConst(exprp, kind == FourStateMaskKind::UNKNOWN),
                               selectedMaskp};
        }
        if (const AstCMethodHard* const methodp = VN_CAST(exprp, CMethodHard)) {
            if ((methodp->method() == VCMethod::ARRAY_AT
                 || methodp->method() == VCMethod::ARRAY_AT_BACK
                 || methodp->method() == VCMethod::ARRAY_AT_WRITE)
                && methodp->pinsp() && !methodp->pinsp()->nextp()) {
                AstCMethodHard* const selectedMaskp = new AstCMethodHard{
                    exprp->fileline(), fourStateMask(methodp->fromp(), kind),
                    methodp->method() == VCMethod::ARRAY_AT_BACK ? VCMethod::ARRAY_AT_BACK
                                                                 : VCMethod::ARRAY_AT,
                    methodp->pinsp()->cloneTreePure(false)};
                selectedMaskp->dtypeSetBitSized(exprp->width(), VSigning::UNSIGNED);
                selectedMaskp->didWidth(true);
                selectedMaskp->protect(false);
                AstNodeExpr* const indexUnknownp = fourStateIndexUnknown(exprp);
                if (!indexUnknownp) return selectedMaskp;
                return new AstCond{exprp->fileline(), indexUnknownp,
                                   fourStateMaskConst(exprp, kind == FourStateMaskKind::UNKNOWN),
                                   selectedMaskp};
            }
            if (isQueuePopMethod(methodp->method()) && !methodp->pinsp()) {
                AstCMethodHard* const poppedMaskp = new AstCMethodHard{
                    exprp->fileline(), fourStateMask(methodp->fromp(), kind), methodp->method()};
                poppedMaskp->dtypeSetBitSized(exprp->width(), VSigning::UNSIGNED);
                poppedMaskp->didWidth(true);
                poppedMaskp->protect(false);
                return poppedMaskp;
            }
        }
        if (const AstSel* const selp = VN_CAST(exprp, Sel)) {
            AstNodeExpr* const selectedMaskp
                = new AstSel{exprp->fileline(), fourStateMask(selp->fromp(), kind),
                             selp->lsbp()->cloneTreePure(false), selp->widthConst()};
            AstNodeExpr* const indexUnknownp = new AstRedOr{
                exprp->fileline(), fourStateMask(selp->lsbp(), FourStateMaskKind::UNKNOWN)};
            return new AstCond{exprp->fileline(), indexUnknownp,
                               fourStateMaskConst(exprp, kind == FourStateMaskKind::UNKNOWN),
                               selectedMaskp};
        }
        if (const AstConcat* const concatp = VN_CAST(exprp, Concat)) {
            return new AstConcat{exprp->fileline(), fourStateMask(concatp->lhsp(), kind),
                                 fourStateMask(concatp->rhsp(), kind)};
        }
        if (const AstReplicate* const replicatep = VN_CAST(exprp, Replicate)) {
            return new AstReplicate{exprp->fileline(), fourStateMask(replicatep->srcp(), kind),
                                    replicatep->countp()->cloneTreePure(false)};
        }
        if (const AstStreamL* const streamp = VN_CAST(exprp, StreamL)) {
            return new AstStreamL{exprp->fileline(), fourStateMask(streamp->lhsp(), kind),
                                  streamp->rhsp() ? streamp->rhsp()->cloneTreePure(false)
                                                  : nullptr};
        }
        if (const AstStreamR* const streamp = VN_CAST(exprp, StreamR)) {
            return new AstStreamR{exprp->fileline(), fourStateMask(streamp->lhsp(), kind),
                                  streamp->rhsp() ? streamp->rhsp()->cloneTreePure(false)
                                                  : nullptr};
        }
        if (const AstCCast* const castp = VN_CAST(exprp, CCast)) {
            return resizeToTwoStateBits(fourStateMask(castp->lhsp(), kind), exprp->width());
        }
        if (const AstCastWrap* const castp = VN_CAST(exprp, CastWrap)) {
            return new AstCastWrap{exprp->fileline(), fourStateMask(castp->lhsp(), kind)};
        }
        if (const AstExtend* const extendp = VN_CAST(exprp, Extend)) {
            return new AstExtend{exprp->fileline(), fourStateMask(extendp->lhsp(), kind),
                                 exprp->width()};
        }
        if (const AstExtendS* const extendp = VN_CAST(exprp, ExtendS)) {
            return new AstExtendS{exprp->fileline(), fourStateMask(extendp->lhsp(), kind),
                                  exprp->width()};
        }
        if (const AstNot* const notp = VN_CAST(exprp, Not)) {
            if (kind == FourStateMaskKind::Z) return fourStateMaskConst(exprp, false);
            return fourStateMask(notp->lhsp(), kind);
        }
        if (const AstXor* const xorp = VN_CAST(exprp, Xor)) {
            if (kind == FourStateMaskKind::Z) return fourStateMaskConst(exprp, false);
            return new AstOr{exprp->fileline(), fourStateMask(xorp->lhsp(), kind),
                             fourStateMask(xorp->rhsp(), kind)};
        }
        if (const AstAnd* const andp = VN_CAST(exprp, And)) {
            if (kind == FourStateMaskKind::Z) return fourStateMaskConst(exprp, false);
            AstNodeExpr* const lUnknownp = fourStateMask(andp->lhsp(), kind);
            AstNodeExpr* const rUnknownp = fourStateMask(andp->rhsp(), kind);
            return new AstOr{
                exprp->fileline(),
                new AstAnd{exprp->fileline(), lUnknownp->cloneTreePure(false),
                           new AstOr{exprp->fileline(), rUnknownp->cloneTreePure(false),
                                     andp->rhsp()->cloneTreePure(false)}},
                new AstAnd{
                    exprp->fileline(), rUnknownp,
                    new AstOr{exprp->fileline(), lUnknownp, andp->lhsp()->cloneTreePure(false)}}};
        }
        if (const AstOr* const orp = VN_CAST(exprp, Or)) {
            if (kind == FourStateMaskKind::Z) return fourStateMaskConst(exprp, false);
            AstNodeExpr* const lUnknownp = fourStateMask(orp->lhsp(), kind);
            AstNodeExpr* const rUnknownp = fourStateMask(orp->rhsp(), kind);
            return new AstOr{
                exprp->fileline(),
                new AstAnd{
                    exprp->fileline(), lUnknownp->cloneTreePure(false),
                    new AstOr{exprp->fileline(), rUnknownp->cloneTreePure(false),
                              new AstNot{exprp->fileline(), orp->rhsp()->cloneTreePure(false)}}},
                new AstAnd{
                    exprp->fileline(), rUnknownp,
                    new AstOr{exprp->fileline(), lUnknownp,
                              new AstNot{exprp->fileline(), orp->lhsp()->cloneTreePure(false)}}}};
        }
        if (const AstRedAnd* const redp = VN_CAST(exprp, RedAnd)) {
            if (kind == FourStateMaskKind::Z) return fourStateMaskConst(exprp, false);
            return fourStateReductionAndUnknown(redp->lhsp());
        }
        if (const AstRedOr* const redp = VN_CAST(exprp, RedOr)) {
            if (kind == FourStateMaskKind::Z) return fourStateMaskConst(exprp, false);
            return fourStateTruthUnknown(redp->lhsp());
        }
        if (const AstRedXor* const redp = VN_CAST(exprp, RedXor)) {
            if (kind == FourStateMaskKind::Z) return fourStateMaskConst(exprp, false);
            return new AstRedOr{exprp->fileline(),
                                fourStateMask(redp->lhsp(), FourStateMaskKind::UNKNOWN)};
        }
        if (VN_IS(exprp, EqCase) || VN_IS(exprp, NeqCase) || VN_IS(exprp, IsUnknown)) {
            return fourStateMaskConst(exprp, false);
        }
        // This first executable layer covers packed variables, selection/concatenation, and
        // the common Boolean/bitwise operators. Until an operator has an exact transfer rule,
        // keep it unknown rather than silently allowing a false-known assertion pass.
        return fourStateMaskConst(exprp, kind == FourStateMaskKind::UNKNOWN);
    }

    AstNodeExpr* fourStateMask(const AstNodeExpr* exprp, FourStateMaskKind kind) const {
        AstNodeExpr* const resultp = fourStateMaskImpl(exprp, kind);
        if (exprp->dtypep() && exprp->dtypep()->skipRefp()->isIntegralOrPacked()) {
            resultp->dtypeSetBitSized(exprp->width(), VSigning::UNSIGNED);
        }
        return resultp;
    }

    AstNodeExpr* fourStateCaseEq(AstNodeExpr* lhsp, AstNodeExpr* rhsp) const {
        return buildFixedUnpackedElementwiseAnd(
            lhsp, rhsp,
            [this](const AstNodeExpr* const lhsLeafp, const AstNodeExpr* const rhsLeafp) {
                FileLine* const flp = lhsLeafp->fileline();
                AstNodeExpr* const lUnknownp = fourStateMask(lhsLeafp, FourStateMaskKind::UNKNOWN);
                AstNodeExpr* const rUnknownp = fourStateMask(rhsLeafp, FourStateMaskKind::UNKNOWN);
                AstNodeExpr* const lZp = fourStateMask(lhsLeafp, FourStateMaskKind::Z);
                AstNodeExpr* const rZp = fourStateMask(rhsLeafp, FourStateMaskKind::Z);
                AstNodeExpr* const eitherUnknownp = new AstOr{flp, lUnknownp->cloneTreePure(false),
                                                              rUnknownp->cloneTreePure(false)};
                AstNodeExpr* const knownDiffp = new AstAnd{
                    flp,
                    new AstXor{flp, const_cast<AstNodeExpr*>(lhsLeafp)->cloneTreePure(false),
                               const_cast<AstNodeExpr*>(rhsLeafp)->cloneTreePure(false)},
                    new AstNot{flp, eitherUnknownp}};
                return new AstLogAnd{
                    flp, new AstEq{flp, lUnknownp, rUnknownp},
                    new AstLogAnd{flp, new AstEq{flp, lZp, rZp},
                                  new AstLogNot{flp, new AstRedOr{flp, knownDiffp}}}};
            });
    }

    // VISITORS
    void visit(AstCMethodHard* const nodep) override {
        VL_RESTORER(m_methodp);
        VL_RESTORER(m_methodValidp);
        m_methodp = nodep;
        m_methodValidp = nullptr;
        iterateAndNextNull(nodep->fromp());
        AstNodeExpr* const validp = m_methodValidp;
        m_methodp = nullptr;
        m_methodValidp = nullptr;
        iterateAndNextNull(nodep->pinsp());
        iterateAndNextNull(nodep->withp());
        if (!validp) return;

        // Keep the valid receiver by reference. Only the invalid path constructs an
        // empty/default receiver and applies the same pure method to that value.
        AstCMethodHard* const defaultMethodp = nodep->cloneTree(false);
        pushDeletep(defaultMethodp->fromp()->unlinkFrBack());
        defaultMethodp->fromp(V3Unknown::newArrayDefault(nodep->fileline(),
                                                         nodep->fromp()->dtypep()));
        VNRelinker relinker;
        nodep->unlinkFrBack(&relinker);
        AstCond* const resultp = new AstCond{nodep->fileline(), validp, nodep, defaultMethodp};
        resultp->dtypeFrom(nodep);
        relinker.relink(resultp);
        iterate(resultp);
    }
    void visit(AstNodeModule* nodep) override {
        UINFO(4, " MOD   " << nodep);
        VL_RESTORER(m_modp);
        VL_RESTORER(m_constXCvt);
        VL_RESTORER(m_allowXUnique);
        auto xrandNames = std::make_unique<V3UniqueNames>(s_xrandPrefix);
        {
            m_modp = nodep;
            m_constXCvt = true;
            // Class X randomization causes Vxrand in strange places, so disable
            if (VN_IS(nodep, Class)) m_allowXUnique = false;
            m_lvboundNames.reset();
            xrandNames.swap(m_xrandNames);
            iterateChildren(nodep);
            xrandNames.swap(m_xrandNames);
        }
    }
    void visit(AstNodeFTask* nodep) override {
        VL_RESTORER(m_ftaskp);
        m_ftaskp = nodep;
        iterateChildren(nodep);
    }
    void visit(AstCaseItem* nodep) override {
        VL_RESTORER(m_constXCvt);
        m_constXCvt = false;  // Avoid losing the X's in casex
        iterateAndNextNull(nodep->condsp());
        m_constXCvt = true;
        iterateAndNextNull(nodep->stmtsp());
    }
    void visit(AstNodeDType* nodep) override {
        VL_RESTORER(m_constXCvt);
        m_constXCvt = false;  // Avoid losing the X's in casex
        iterateChildren(nodep);
    }
    void visit(AstVar* nodep) override {
        VL_RESTORER(m_allowXUnique);
        if (nodep->isParam()) {
            m_allowXUnique = false;
        } else if (m_modp && m_modp->isTop() && nodep->varType() == VVarType::PORT) {
            nodep->setIsTopLevelPort();
        }
        iterateChildren(nodep);
    }
    void visitEqNeqCase(AstNodeBiop* nodep) {
        UINFO(4, " N/EQCASE->EQ " << nodep);
        V3Const::constifyEdit(nodep->lhsp());  // lhsp may change
        V3Const::constifyEdit(nodep->rhsp());  // rhsp may change
        if (VN_IS(nodep->lhsp(), Const) && VN_IS(nodep->rhsp(), Const)) {
            // Both sides are constant, node can be constant
            VL_DO_DANGLING(V3Const::constifyEdit(nodep), nodep);
            return;
        } else if (v3Global.opt.fourstate()
                   && (nodep->lhsp()->dtypep()->isFourstate()
                       || nodep->rhsp()->dtypep()->isFourstate())) {
            AstNodeExpr* newp = fourStateCaseEq(nodep->lhsp(), nodep->rhsp());
            if (VN_IS(nodep, NeqCase)) newp = new AstLogNot{nodep->fileline(), newp};
            nodep->replaceWith(newp);
            VL_DO_DANGLING(nodep->deleteTree(), nodep);
            iterateChildren(newp);
            return;
        } else {
            AstNodeExpr* const lhsp = nodep->lhsp()->unlinkFrBack();
            AstNodeExpr* const rhsp = nodep->rhsp()->unlinkFrBack();
            AstNodeExpr* newp;
            // If we got ==1'bx it can never be true (but 1'bx==1'bx can be!)
            if (((VN_IS(lhsp, Const) && VN_AS(lhsp, Const)->num().isFourState())
                 || (VN_IS(rhsp, Const) && VN_AS(rhsp, Const)->num().isFourState()))) {
                newp = new AstConst(nodep->fileline(), AstConst::WidthedValue{}, 1,
                                    (VN_IS(nodep, EqCase) ? 0 : 1));
                VL_DO_DANGLING(lhsp->deleteTree(), lhsp);
                VL_DO_DANGLING(rhsp->deleteTree(), rhsp);
            } else {
                if (VN_IS(nodep, EqCase)) {
                    newp = new AstEq{nodep->fileline(), lhsp, rhsp};
                } else {
                    newp = new AstNeq{nodep->fileline(), lhsp, rhsp};
                }
            }
            nodep->replaceWith(newp);
            VL_DO_DANGLING(nodep->deleteTree(), nodep);
            // Iterate tree now that we may have gotten rid of Xs
            iterateChildren(newp);
        }
    }
    void visitEqNeqWild(AstNodeBiop* nodep) {
        UINFO(4, " N/EQWILD->EQ " << nodep);
        V3Const::constifyEdit(nodep->lhsp());  // lhsp may change
        V3Const::constifyEdit(nodep->rhsp());  // rhsp may change
        if (VN_IS(nodep->lhsp(), Const) && VN_IS(nodep->rhsp(), Const)) {
            // Both sides are constant, node can be constant
            VL_DO_DANGLING(V3Const::constifyEdit(nodep), nodep);
            return;
        } else if (v3Global.opt.fourstate()
                   && (nodep->lhsp()->dtypep()->isFourstate()
                       || nodep->rhsp()->dtypep()->isFourstate())) {
            AstNodeExpr* const newp = fourStateWildEq(nodep, VN_IS(nodep, NeqWild));
            nodep->replaceWith(newp);
            VL_DO_DANGLING(nodep->deleteTree(), nodep);
            iterateChildren(newp);
            return;
        } else {
            AstNodeExpr* const lhsp = nodep->lhsp()->unlinkFrBack();
            AstNodeExpr* const rhsp = nodep->rhsp()->unlinkFrBack();
            AstNodeExpr* newp;
            if (!VN_IS(rhsp, Const)) {
                if (rhsp->dtypep()->isFourstate()) {
                    nodep->v3warn(
                        E_UNSUPPORTED,
                        "Unsupported: RHS of ==? or !=? is fourstate but not a constant");
                }
                newp = new AstEq{nodep->fileline(), lhsp, rhsp};
            } else {
                // X or Z's become mask, ala case statements.
                V3Number nummask{rhsp, rhsp->width()};
                nummask.opBitsNonXZ(VN_AS(rhsp, Const)->num());
                V3Number numval{rhsp, rhsp->width()};
                numval.opBitsOne(VN_AS(rhsp, Const)->num());
                AstNodeExpr* const and1p = new AstAnd{nodep->fileline(), lhsp,
                                                      new AstConst{nodep->fileline(), nummask}};
                AstNodeExpr* const and2p = new AstConst{nodep->fileline(), numval};
                if (VN_IS(nodep, EqWild)) {
                    newp = new AstEq{nodep->fileline(), and1p, and2p};
                } else {
                    newp = new AstNeq{nodep->fileline(), and1p, and2p};
                }
                VL_DO_DANGLING(rhsp->deleteTree(), rhsp);
            }
            nodep->replaceWith(newp);
            VL_DO_DANGLING(nodep->deleteTree(), nodep);
            // Iterate tree now that we may have gotten rid of the compare
            iterateChildren(newp);
        }
    }

    void visit(AstEqCase* nodep) override { visitEqNeqCase(nodep); }
    void visit(AstNeqCase* nodep) override { visitEqNeqCase(nodep); }
    void visit(AstEqWild* nodep) override { visitEqNeqWild(nodep); }
    void visit(AstNeqWild* nodep) override { visitEqNeqWild(nodep); }
    void visit(AstIsUnknown* nodep) override {
        AstNodeExpr* const newp
            = v3Global.opt.fourstate()
                  ? static_cast<AstNodeExpr*>(
                        new AstRedOr{nodep->fileline(),
                                     fourStateMask(nodep->lhsp(), FourStateMaskKind::UNKNOWN)})
                  : static_cast<AstNodeExpr*>(
                        new AstConst{nodep->fileline(), AstConst::BitFalse{}});
        UINFO(4, " ISUNKNOWN->MASK " << nodep);
        nodep->replaceWith(newp);
        VL_DO_DANGLING(nodep->deleteTree(), nodep);
        iterateChildren(newp);
    }

    void visit(AstNodeAssign* nodep) override {
        if (!nodep->fourStateShadowsAdded() && !nodep->user3SetOnce() && v3Global.opt.fourstate()
            && !nodep->timingControlp()
            && (VN_IS(nodep, Assign) || VN_IS(nodep, AssignDly) || VN_IS(nodep, AssignCont)
                || VN_IS(nodep, AssignW))) {
            if (AstVar* const varp = fourStateLValueBaseVar(nodep->lhsp())) {
                const auto it = m_fourStateShadows.find(varp);
                if (it != m_fourStateShadows.end() && nodep->rhsp()->isPure()) {
                    AstNodeExpr* const unknownLhsp
                        = cloneFourStateShadowLValue(nodep->lhsp(), it->second.unknownp, false);
                    AstNodeExpr* const zLhsp
                        = cloneFourStateShadowLValue(nodep->lhsp(), it->second.zp, false);
                    if (!unknownLhsp || !zLhsp) {
                        if (unknownLhsp) VL_DO_DANGLING(unknownLhsp->deleteTree(), unknownLhsp);
                        if (zLhsp) VL_DO_DANGLING(zLhsp->deleteTree(), zLhsp);
                        iterateChildren(nodep);
                        return;
                    }
                    AstNodeExpr* unknownp
                        = fourStateMask(nodep->rhsp(), FourStateMaskKind::UNKNOWN);
                    AstNodeExpr* zp = fourStateMask(nodep->rhsp(), FourStateMaskKind::Z);
                    if (AstVar* const envarp = varp->tristateEnp()) {
                        AstNodeExpr* const undrivenp
                            = new AstNot{nodep->fileline(),
                                         new AstVarRef{nodep->fileline(), envarp, VAccess::READ}};
                        unknownp = new AstOr{nodep->fileline(), unknownp,
                                             undrivenp->cloneTreePure(false)};
                        VL_DO_DANGLING(zp->deleteTree(), zp);
                        zp = undrivenp;
                    }
                    AstNodeAssign* const unknownAssignp = nodep->cloneType(unknownLhsp, unknownp);
                    unknownAssignp->addNext(nodep->cloneType(zLhsp, zp));
                    // Evaluate the shadow RHS before a blocking self-assignment changes the
                    // ordinary value. NBA and continuous assignments retain the same region.
                    nodep->fourStateShadowsAdded(true);
                    nodep->addHereThisAsNext(unknownAssignp);
                }
            }
        }
        iterateChildren(nodep);
    }
    void visit(AstCountBits* nodep) override {
        // Ahh, we're two state, so this is easy
        std::array<bool, 3> dropop{};
        uint8_t keptCount = 0;
        for (uint8_t i = 0; i < nodep->controlCount(); ++i) {
            AstNodeExpr* const controlp = nodep->controlp(i);
            dropop[i] = VN_IS(controlp, Const) && VN_AS(controlp, Const)->num().isAnyX();
            if (!dropop[i]) ++keptCount;
        }
        UINFO(4, " COUNTBITS(" << dropop[0] << dropop[1] << dropop[2] << " " << nodep);

        if (!keptCount) {  // Was all X-s
            UINFO(4, " COUNTBITS('x)->0 " << nodep);
            AstConst* const newp = new AstConst{nodep->fileline(), AstConst::BitFalse{}};
            nodep->replaceWith(newp);
            VL_DO_DANGLING(pushDeletep(nodep), nodep);
            return;
        }
        if (keptCount != nodep->controlCount()) {
            const uint8_t oldCount = nodep->controlCount();
            std::array<AstNodeExpr*, 3> oldControlps{nodep->rhsp()->unlinkFrBack(),
                                                     nodep->thsp()->unlinkFrBack(),
                                                     nodep->fhsp()->unlinkFrBack()};
            std::array<AstNodeExpr*, 3> newControlps{};
            uint8_t writeIndex = 0;
            for (uint8_t i = 0; i < 3; ++i) {
                AstNodeExpr* const controlp = oldControlps[i];
                if (i < oldCount && !dropop[i]) {
                    newControlps[writeIndex++] = controlp;
                } else {
                    VL_DO_DANGLING(pushDeletep(controlp), controlp);
                }
            }
            for (uint8_t i = keptCount; i < 3; ++i) {
                newControlps[i] = new AstConst{nodep->fileline(), AstConst::BitFalse{}};
            }
            nodep->rhsp(newControlps[0]);
            nodep->thsp(newControlps[1]);
            nodep->fhsp(newControlps[2]);
            nodep->controlCount(keptCount);
        }
        iterateChildren(nodep);
    }
    void visit(AstConst* nodep) override {
        if (m_constXCvt && nodep->num().isFourState()) {
            UINFO(4, " CONST4 " << nodep);
            UINFOTREE(9, nodep, "", "Const_old");
            // CONST(num) -> VARREF(newvarp)
            //          -> VAR(newvarp)
            //          -> INITIAL(VARREF(newvarp, OR(num_No_Xs,AND(random,num_1s_Where_X))
            V3Number numb1{nodep, nodep->width()};
            numb1.opBitsOne(nodep->num());
            V3Number numbx{nodep, nodep->width()};
            numbx.opBitsXZ(nodep->num());
            if (v3Global.opt.fourstate() || !m_allowXUnique
                || v3Global.opt.xAssign() != "unique") {
                // All X bits just become 0; fastest simulation, but not nice
                V3Number numnew{nodep, numb1.width()};
                if (v3Global.opt.xAssign() == "1") {
                    numnew.opOr(numb1, numbx);
                } else {
                    numnew.opAssign(numb1);
                }
                AstConst* const newp = new AstConst{nodep->fileline(), numnew};
                nodep->replaceWith(newp);
                VL_DO_DANGLING(nodep->deleteTree(), nodep);
                UINFO(4, "   -> " << newp);
            } else {
                // Make a Vxrand variable
                // We use the special XTEMP type so it doesn't break pure functions
                UASSERT_OBJ(m_modp, nodep, "X number not under module");
                AstVar* const newvarp
                    = new AstVar{nodep->fileline(), VVarType::XTEMP, m_xrandNames->get(nullptr),
                                 VFlagLogicPacked{}, nodep->width()};
                newvarp->lifetime(VLifetime::STATIC_EXPLICIT);
                ++m_statUnkVars;
                VNRelinker replaceHandle;
                nodep->unlinkFrBack(&replaceHandle);
                AstNodeVarRef* const newref1p
                    = new AstVarRef{nodep->fileline(), newvarp, VAccess::READ};
                replaceHandle.relink(newref1p);  // Replace const with varref
                AstInitial* const newinitp = new AstInitial{
                    nodep->fileline(),
                    new AstAssign{
                        nodep->fileline(),
                        new AstVarRef{nodep->fileline(), newvarp, VAccess::WRITE},
                        new AstOr{nodep->fileline(), new AstConst{nodep->fileline(), numb1},
                                  new AstAnd{
                                      nodep->fileline(), new AstConst{nodep->fileline(), numbx},
                                      new AstVarRef{nodep->fileline(), newvarp, VAccess::READ}}}}};
                // Add inits in front of other statement.
                // In the future, we should stuff the initp into the module's constructor.
                AstNode* const afterp = m_modp->stmtsp()->unlinkFrBackWithNext();
                m_modp->addStmtsp(newvarp);
                m_modp->addStmtsp(newinitp);
                m_modp->addStmtsp(afterp);
                UINFOTREE(9, newref1p, "", "_newref");
                UINFOTREE(9, newvarp, "", "_newvar");
                UINFOTREE(9, newinitp, "", "_newini");
                VL_DO_DANGLING(nodep->deleteTree(), nodep);
            }
        }
    }

    void visit(AstSel* nodep) override {
        iterateChildren(nodep);
        // !v3Global.opt.fourstate() - in four-state mode V3Fourstate
        // handles AstSel boundary checks
        if (!v3Global.opt.fourstate() && !nodep->user1SetOnce()) {
            // Guard against reading/writing past end of bit vector array
            // Member access is independent of the expression producing its receiver.
            const bool lvalue = nodep->isLValue();
            // Find range of dtype we are selecting from
            // Similar code in V3Const::warnSelect
            const uint32_t maxmsb = nodep->fromp()->dtypep()->width() - 1;
            UINFOTREE(9, nodep, "", "sel_old");

            // If (maxmsb >= selected), we're in bound
            // See if the condition is constant true (e.g. always in bound due to constant select)
            // Note below has null backp(); the Edit function knows how to deal with that.
            AstConst* const maxmsbConstp = new AstConst{
                nodep->fileline(), AstConst::WidthedValue{}, nodep->lsbp()->width(), maxmsb};
            AstNodeExpr* lsbp = V3Const::constifyEdit(nodep->lsbp()->unlinkFrBack());
            if (V3Unknown::isStaticlyGte(maxmsbConstp->num(), lsbp)) {
                // We don't need to add a conditional; we know the existing expression is ok
                VL_DO_DANGLING(maxmsbConstp->deleteTree(), maxmsbConstp);
                nodep->lsbp(lsbp);
                return;
            }
            nodep->lsbp(newExprStmtOrClone(lsbp));
            AstNodeExpr* condp
                = V3Const::constifyEdit(new AstGte{nodep->fileline(), maxmsbConstp, lsbp});
            if (!lvalue) {
                // SEL(...) -> COND(LTE(bit<=maxmsb), ARRAYSEL(...), {width{1'bx}})
                VNRelinker replaceHandle;
                nodep->unlinkFrBack(&replaceHandle);
                V3Number xnum{nodep, nodep->width()};
                xnum.setAllBitsX();
                AstNodeExpr* const xexprp = new AstConst{nodep->fileline(), xnum};
                AstNodeExpr* const newp = [&]() -> AstNodeExpr* {
                    if (condp->isZero()) {
                        VL_DO_DANGLING(condp->deleteTree(), condp);
                        VL_DO_DANGLING(nodep->deleteTree(), nodep);
                        return xexprp;
                    }
                    return new AstCond{nodep->fileline(), condp, nodep, xexprp};
                }();
                UINFOTREE(9, newp, "", "_new");
                // Link in conditional
                replaceHandle.relink(newp);
                // Added X's, tristate them too
                iterate(newp);
            } else {  // lvalue
                replaceBoundLvalue(nodep, condp);
            }
        }
    }

    // visit(AstSliceSel) not needed as its bounds are constant and checked
    // in V3Width.

    void visit(AstArraySel* nodep) override {
        iterateChildren(nodep);
        if (!nodep->user1SetOnce()) {
            UINFOTREE(9, nodep, "", "in");
            // Guard against reading/writing past end of arrays
            const bool lvalue = nodep->isLValue();
            // Find range of dtype we are selecting from
            int declElements = -1;
            AstNodeDType* const dtypep = nodep->fromp()->dtypep()->skipRefp();
            UASSERT_OBJ(dtypep, nodep, "Select of non-selectable type");
            const AstNodeArrayDType* const adtypep = VN_CAST(dtypep, NodeArrayDType);
            UASSERT_OBJ(adtypep, nodep, "Select from non-array " << dtypep->prettyTypeName());
            declElements = adtypep->elementsConst();
            UINFOTREE(9, nodep, "", "arraysel_old");

            // If value MODDIV constant, where constant <= declElements, known ok
            // V3Random makes these to intentionally prevent exceeding enum array bounds.
            if (const AstModDiv* const moddivp = VN_CAST(nodep->bitp(), ModDiv)) {
                if (const AstConst* const modconstp = VN_CAST(moddivp->rhsp(), Const)) {
                    if (modconstp->width() <= 32
                        && modconstp->toUInt() <= static_cast<uint32_t>(declElements)) {
                        UINFO(9, "arraysel mod const " << declElements
                                                       << " >= " << modconstp->toUInt());
                        return;
                    }
                }
            }

            // See if the condition is constant true
            AstConst* const declElementsp
                = new AstConst{nodep->fileline(), AstConst::WidthedValue{}, nodep->bitp()->width(),
                               static_cast<uint32_t>(declElements - 1)};
            AstNodeExpr* bitp = V3Const::constifyEdit(nodep->bitp()->unlinkFrBack());
            if (V3Unknown::isStaticlyGte(declElementsp->num(), bitp)) {
                // We don't need to add a conditional; we know the existing expression is ok
                VL_DO_DANGLING(declElementsp->deleteTree(), declElementsp);
                nodep->bitp(bitp);
                return;
            }
            nodep->bitp(newExprStmtOrClone(bitp));
            AstNodeExpr* condp = new AstGte{nodep->fileline(), declElementsp, bitp};
            // Note below has null backp(); the Edit function knows how to deal with that.
            const AstNodeDType* const elementDTypep = nodep->dtypep()->skipRefp();
            if (!lvalue && m_methodp && m_methodp->isPure() && nodep == m_methodp->fromp()
                && elementDTypep->isAggregateType() && !elementDTypep->isIntegralOrPacked()) {
                UASSERT_OBJ(!m_methodValidp, nodep, "Duplicate direct receiver bounds");
                m_methodValidp = condp;
                VNRelinker relinker;
                AstNodeExpr* const indexp = nodep->bitp()->unlinkFrBack(&relinker);
                AstNodeExpr* const safeConditionp = new AstGte{
                    nodep->fileline(), declElementsp->cloneTree(false), indexp->cloneTree(false)};
                AstCond* const indexCondp = new AstCond{
                    nodep->fileline(), safeConditionp, indexp,
                    new AstConst{nodep->fileline(), AstConst::WidthedValue{}, indexp->width(), 0}};
                relinker.relink(indexCondp);
                iterate(indexCondp);
            } else if (!lvalue) {
                // IEEE 1800-2023 7.4.6, Table 7-1: an invalid read returns the
                // element's typed default, including complete aggregate values.
                VNRelinker replaceHandle;
                nodep->unlinkFrBack(&replaceHandle);
                AstNodeExpr* const defaultp
                    = V3Unknown::newArrayDefault(nodep->fileline(), nodep->dtypep());
                AstCond* const newp = new AstCond{nodep->fileline(), condp, nodep, defaultp};
                newp->dtypeFrom(nodep);
                UINFOTREE(9, newp, "", "_new");
                // Link in conditional, can blow away temp xor
                replaceHandle.relink(newp);
                // Added X's, tristate them too
                iterate(newp);
            } else {  // lvalue
                replaceBoundLvalue(nodep, condp);
            }
        }
    }
    //--------------------
    void visit(AstNode* nodep) override { iterateChildren(nodep); }

public:
    // CONSTRUCTORS
    UnknownVisitor(AstNetlist* nodep, const FourStateShadowMap& fourStateShadows)
        : m_lvboundNames{"__Vlvbound"}
        , m_xrandNames{std::make_unique<V3UniqueNames>(s_xrandPrefix)}
        , m_fourStateShadows{fourStateShadows} {
        iterate(nodep);
    }
    ~UnknownVisitor() override {  //
        V3Stats::addStat("Unknowns, captured bounds receivers", m_statBoundReceivers);
        V3Stats::addStat("Unknowns, variables created", m_statUnkVars);
        V3Stats::addStat("Unknowns, else branches created", m_statElses);
    }
};

const std::string UnknownVisitor::s_xrandPrefix = "__Vxrand";

//######################################################################
// Unknown class functions

void V3Unknown::fourStatePrepAll(AstNetlist* nodep) {
    UINFO(2, __FUNCTION__ << ":");
    FourStateShadowMap fourStateShadows;
    FourStateShadowPrepVisitor{nodep, fourStateShadows, true};
    FourStateFunctionReturnPrepVisitor{nodep, fourStateShadows};
    // Adding hidden output/ref ports can change a function's computed purity.  Parents may have
    // cached the pre-ABI result during earlier width/link passes.
    VIsCached::clearCacheTree();
    // X/Z mask expressions reuse select indices and $countbits controls.  Lift impure
    // subexpressions before cloning those masks so the ordinary value and its masks read one
    // shared snapshot instead of executing a function or method more than once.
    V3LiftExpr::liftFourStateExpressions(nodep);
    fourStateShadows.clear();
    FourStateShadowPrepVisitor{nodep, fourStateShadows, false};
    FourStatePreTristateVisitor{nodep, fourStateShadows};
    VIsCached::clearCacheTree();
    V3Global::dumpCheckGlobalTree("fourstate-pre", 0, dumpTreeEitherLevel() >= 3);
}

AstNodeExpr* V3Unknown::newFourStateUnknownMask(const AstNodeExpr* nodep) {
    return FourStatePreTristateVisitor::newMaskExpression(nodep, false);
}

AstNodeExpr* V3Unknown::newFourStateZMask(const AstNodeExpr* nodep) {
    return FourStatePreTristateVisitor::newMaskExpression(nodep, true);
}

AstNodeExpr* V3Unknown::newArrayDefault(FileLine* const flp, AstNodeDType* dtypep,
                                        const DefaultKind kind) {
    dtypep = dtypep->skipRefp();
    AstNodeExpr* resultp = nullptr;
    if (AstNodeUOrStructDType* const structp = VN_CAST(dtypep, NodeUOrStructDType);
        structp && !structp->packed()) {
        AstConsPackMember* membersp = nullptr;
        for (AstMemberDType* memp = structp->membersp(); memp;
             memp = VN_AS(memp->nextp(), MemberDType)) {
            AstNodeExpr* const valuep
                = memp->valuep()
                      ? VN_AS(memp->valuep()->cloneTree(false), NodeExpr)
                      : newArrayDefault(flp, memp->subDTypep(), kind);
            membersp = AstNode::addNextNull(
                membersp, new AstConsPackMember{flp, memp, valuep});
            if (VN_IS(structp, UnionDType)) break;
        }
        resultp = new AstConsPackUOrStruct{flp, structp, membersp};
    } else if (AstUnpackArrayDType* const arrayp = VN_CAST(dtypep, UnpackArrayDType)) {
        resultp = new AstInitArray{flp, dtypep,
                                  newArrayDefault(flp, arrayp->subDTypep(), kind)};
    } else if (VN_IS(dtypep, DynArrayDType)) {
        resultp = new AstConsDynArray{flp};
    } else if (VN_IS(dtypep, QueueDType)) {
        resultp = new AstConsQueue{flp};
    } else if (VN_IS(dtypep, AssocArrayDType)) {
        resultp = new AstConsAssoc{flp, nullptr};
    } else if (VN_IS(dtypep, WildcardArrayDType)) {
        resultp = new AstConsWildcard{flp, nullptr};
    } else if (dtypep->isDouble()) {
        UASSERT_OBJ(kind != DefaultKind::ONES, dtypep, "Real default has no X/Z plane");
        resultp = new AstConst{flp, AstConst::RealDouble{}, 0.0};
    } else if (dtypep->isString()) {
        UASSERT_OBJ(kind != DefaultKind::ONES, dtypep, "String default has no X/Z plane");
        resultp = new AstConst{flp, AstConst::String{}, ""};
    } else {
        const AstBasicDType* const basicp = VN_CAST(dtypep, BasicDType);
        if (VN_IS(dtypep, ClassRefDType) || VN_IS(dtypep, IfaceRefDType)
            || (basicp && (basicp->isEvent() || basicp->isCHandle()))) {
            UASSERT_OBJ(kind != DefaultKind::ONES, dtypep, "Handle default has no X/Z plane");
            resultp = new AstConst{flp, AstConst::Null{}};
        } else {
            V3Number number{flp, dtypep->width(), 0};
            if (kind == DefaultKind::ONES) number.setAllBits1();
            else if (kind == DefaultKind::STANDARD && dtypep->isFourstate()) number.setAllBitsX();
            resultp = new AstConst{flp, number};
            if (kind != DefaultKind::STANDARD) {
                resultp->dtypeSetBitUnsized(dtypep->width(), dtypep->widthMin(), dtypep->numeric());
                return resultp;
            }
        }
    }
    resultp->dtypep(dtypep);
    return resultp;
}

void V3Unknown::unknownAll(AstNetlist* nodep) {
    UINFO(2, __FUNCTION__ << ":");
    FourStateShadowMap fourStateShadows;
    if (v3Global.opt.fourstate()) {
        FourStateShadowPrepVisitor{nodep, fourStateShadows, false};
    }
    { UnknownVisitor{nodep, fourStateShadows}; }  // Destruct before checking
    if (v3Global.opt.fourstate()) FourStateTristateLinkClearVisitor{nodep};
    V3Global::dumpCheckGlobalTree("unknown", 0, dumpTreeEitherLevel() >= 3);
}

bool V3Unknown::isStaticlyGte(const V3Number& msb, const AstNodeExpr* const exprp) {
    FileLine* const flp = exprp->fileline();
    if (const AstConst* const constp = VN_CAST(exprp, Const)) {
        if (V3Number{flp, 1, 0}.opGte(msb, constp->num()).isEqOne()) return true;
    }
    const int exprpWidth = exprp->width();
    // msb >= ((1 << exprpWidth) - 1)
    return V3Number{flp, 1, 0}
        .opGte(msb, V3Number{flp, exprpWidth, 0}.opSub(
                        V3Number{flp, exprpWidth, 0}.opShiftL(
                            V3Number{flp, exprpWidth, 1},
                            V3Number{flp, exprpWidth, static_cast<uint32_t>(exprpWidth)}),
                        V3Number{flp, exprpWidth, 1}))
        .isEqOne();
}
