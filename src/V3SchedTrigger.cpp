// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
// DESCRIPTION: Verilator: Create triggers for code scheduling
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
//
//
//
//*************************************************************************

#include "V3PchAstNoMT.h"  // VL_MT_DISABLED_CODE_UNIT

#include "V3Const.h"
#include "V3EmitCBase.h"
#include "V3EmitV.h"
#include "V3Order.h"
#include "V3Sched.h"
#include "V3SenExprBuilder.h"
#include "V3Stats.h"

VL_DEFINE_DEBUG_FUNCTIONS;

namespace V3Sched {

namespace {

AstVarScope* newArgument(AstCFunc* funcp, AstNodeDType* dtypep, const std::string& name,
                         VDirection direction) {
    FileLine* const flp = funcp->fileline();
    AstScope* const scopep = funcp->scopep();
    AstVar* const varp = new AstVar{flp, VVarType::BLOCKTEMP, name, dtypep};
    varp->funcLocal(true);
    varp->direction(direction);
    funcp->addArgsp(varp);
    AstVarScope* const vscp = new AstVarScope{flp, scopep, varp};
    scopep->addVarsp(vscp);
    return vscp;
}

AstVarScope* newLocal(AstCFunc* funcp, AstNodeDType* dtypep, const std::string& name) {
    FileLine* const flp = funcp->fileline();
    AstScope* const scopep = funcp->scopep();
    AstVar* const varp = new AstVar{flp, VVarType::BLOCKTEMP, name, dtypep};
    varp->funcLocal(true);
    varp->noReset(true);
    funcp->addVarsp(varp);
    AstVarScope* const vscp = new AstVarScope{flp, scopep, varp};
    scopep->addVarsp(vscp);
    return vscp;
}

AstNodeExpr* packTriggerWord(std::vector<AstNodeExpr*>& trigps, size_t offset) {
    for (uint32_t level = 0; level < TriggerKit::WORD_SIZE_LOG2; ++level) {
        const uint32_t stride = 1U << level;
        for (uint32_t j = 0; j < TriggerKit::WORD_SIZE; j += 2U * stride) {
            AstNodeExpr*& lowp = trigps.at(offset + j);
            AstNodeExpr*& highp = trigps.at(offset + j + stride);
            lowp = new AstConcat{lowp->fileline(), highp, lowp};
            highp = nullptr;
        }
    }
    return trigps.at(offset);
}

class SchedulerEmptyCacheVisitor final : public VNVisitor {
    // Even a single static empty() call is repeated on every Active iteration. Register one
    // producer-maintained flag per referenced scheduler so large timing models do not poll
    // thousands of coroutine-vector headers while evaluating their triggers.
    struct SchedulerCalls final {
        AstVarScope* const m_schedulerp;
        std::vector<AstCMethodHard*> m_callps;
    };

    AstCFunc* const m_funcp;
    AstCFunc* const m_initFuncp;
    const std::string& m_name;
    std::vector<SchedulerCalls> m_callsByScheduler;
    std::unordered_map<const AstVarScope*, size_t> m_schedulerToIndex;

    void visit(AstCMethodHard* const methodp) override {
        if (methodp->method() != VCMethod::SCHED_EMPTY) return;
        AstVarRef* const refp = VN_CAST(methodp->fromp(), VarRef);
        if (!refp || !refp->varScopep()) return;
        AstVarScope* const schedulerp = refp->varScopep();
        const auto pair = m_schedulerToIndex.emplace(schedulerp, m_callsByScheduler.size());
        if (pair.second) m_callsByScheduler.push_back({schedulerp, {}});
        m_callsByScheduler[pair.first->second].m_callps.push_back(methodp);
    }
    void visit(AstNode* const nodep) override { iterateChildren(nodep); }

    void createCaches() {
        uint64_t caches = 0;
        uint64_t checksAvoided = 0;
        AstScope* const scopep = m_funcp->scopep();
        for (SchedulerCalls& entry : m_callsByScheduler) {
            FileLine* const flp = entry.m_schedulerp->fileline();
            AstVarScope* const cachep
                = scopep->createTemp("__V" + m_name + "SchedulerEmptyCache" + cvtToStr(caches), 1);
            cachep->varp()->isInternal(true);
            cachep->varp()->noReset(true);
            AstCMethodHard* const trackp = new AstCMethodHard{
                flp, new AstVarRef{flp, entry.m_schedulerp, VAccess::READWRITE},
                VCMethod::SCHED_TRACK_EMPTY};
            trackp->dtypeSetVoid();
            trackp->addPinsp(new AstVarRef{flp, cachep, VAccess::WRITE});
            m_initFuncp->addStmtsp(trackp->makeStmt());
            for (AstCMethodHard* const callp : entry.m_callps) {
                callp->replaceWith(new AstVarRef{callp->fileline(), cachep, VAccess::READ});
                pushDeletep(callp);
            }
            ++caches;
            checksAvoided += entry.m_callps.size() - 1;
        }
        V3Stats::addStat("Scheduling, '" + m_name + "' scheduler-empty caches", caches);
        V3Stats::addStat("Scheduling, '" + m_name + "' scheduler-empty checks avoided",
                         checksAvoided);
    }

    SchedulerEmptyCacheVisitor(AstCFunc* const funcp, AstCFunc* const initFuncp,
                               const std::string& name)
        : m_funcp{funcp}
        , m_initFuncp{initFuncp}
        , m_name{name} {
        iterate(funcp);
        createCaches();
    }

public:
    static void apply(AstCFunc* const funcp, AstCFunc* const initFuncp, const std::string& name) {
        SchedulerEmptyCacheVisitor{funcp, initFuncp, name};
    }
};

}  // namespace

AstCFunc* TriggerKit::createDumpExtFunc() const {
    UASSERT(m_nPreWords, "Just call the regular dumping function if there are no pre triggers");

    AstNetlist* const netlistp = v3Global.rootp();
    FileLine* const flp = netlistp->topScopep()->fileline();
    AstNodeDType* const u32DTypep = netlistp->findUInt32DType();
    AstNodeDType* const strDtypep = netlistp->findStringDType();

    // Dumping function always slow
    const std::string name = "_dump_triggers__" + m_name + "_ext";
    AstCFunc* const funcp = util::makeSubFunction(netlistp, name, true);
    funcp->isStatic(true);
    funcp->ifdef("VL_DEBUG");

    // Add argument
    AstVarScope* const eVscp = newArgument(funcp, m_trigExtDTypep, "ext", VDirection::CONSTREF);
    AstVarScope* const tVscp = newArgument(funcp, strDtypep, "tag", VDirection::CONSTREF);

    // Creates read/write reference
    const auto rd = [flp](AstVarScope* vp) { return new AstVarRef{flp, vp, VAccess::READ}; };
    const auto wr = [flp](AstVarScope* vp) { return new AstVarRef{flp, vp, VAccess::WRITE}; };

    // This is a slow function, only for dumping, so we can just copy to locals

    // Copy the vec part, dump it
    {
        AstVarScope* const vVscp = newLocal(funcp, m_trigVecDTypep, "vec");
        AstVarScope* const iVscp = newLocal(funcp, u32DTypep, "i");
        funcp->addStmtsp(util::setVar(iVscp, 0));
        // Add loop
        AstLoop* const loopp = new AstLoop{flp};
        funcp->addStmtsp(loopp);
        // Loop body
        AstNodeExpr* const lhsp = new AstArraySel{flp, wr(vVscp), rd(iVscp)};
        AstNodeExpr* const rhsp = new AstArraySel{flp, rd(eVscp), rd(iVscp)};
        AstNodeExpr* const limp = new AstConst{flp, AstConst::WidthedValue{}, 32, m_nVecWords};
        loopp->addStmtsp(new AstAssign{flp, lhsp, rhsp});
        loopp->addStmtsp(util::incrementVar(iVscp));
        loopp->addStmtsp(new AstLoopTest{flp, loopp, new AstLt{flp, rd(iVscp), limp}});
        // Use the vec dumping function
        AstCCall* const callp = new AstCCall{flp, m_dumpp};
        callp->dtypeSetVoid();
        callp->addArgsp(rd(vVscp));
        callp->addArgsp(rd(tVscp));
        funcp->addStmtsp(callp->makeStmt());
    }

    // Copy the pre part, zero top bits, dump it
    {
        AstVarScope* const pVscp = newLocal(funcp, m_trigVecDTypep, "pre");
        AstVarScope* const jVscp = newLocal(funcp, u32DTypep, "j");
        funcp->addStmtsp(util::setVar(jVscp, 0));
        // Copy pre words
        {
            // Add loop
            AstLoop* const loopp = new AstLoop{flp};
            funcp->addStmtsp(loopp);
            // Loop body
            AstNodeExpr* const lhsp = new AstArraySel{flp, wr(pVscp), rd(jVscp)};
            AstNodeExpr* const rhsp = new AstArraySel{flp, rd(eVscp), rd(jVscp)};
            AstNodeExpr* const limp = new AstConst{flp, AstConst::WidthedValue{}, 32, m_nPreWords};
            loopp->addStmtsp(new AstAssign{flp, lhsp, rhsp});
            loopp->addStmtsp(util::incrementVar(jVscp));
            loopp->addStmtsp(new AstLoopTest{flp, loopp, new AstLt{flp, rd(jVscp), limp}});
        }
        // Zero the rest
        {
            // Add loop - copy
            AstLoop* const loopp = new AstLoop{flp};
            funcp->addStmtsp(loopp);
            // Loop body
            AstNodeExpr* const lhsp = new AstArraySel{flp, wr(pVscp), rd(jVscp)};
            AstNodeExpr* const rhsp = new AstConst{flp, AstConst::DTyped{}, m_wordDTypep};
            AstNodeExpr* const limp = new AstConst{flp, AstConst::WidthedValue{}, 32, m_nVecWords};
            loopp->addStmtsp(new AstAssign{flp, lhsp, rhsp});
            loopp->addStmtsp(util::incrementVar(jVscp));
            loopp->addStmtsp(new AstLoopTest{flp, loopp, new AstLt{flp, rd(jVscp), limp}});
        }
        // Use the vec dumping function
        AstCCall* const callp = new AstCCall{flp, m_dumpp};
        callp->dtypeSetVoid();
        callp->addArgsp(rd(pVscp));
        callp->addArgsp(
            new AstConcatN{flp, rd(tVscp), new AstConst{flp, AstConst::String{}, " pre"}});
        funcp->addStmtsp(callp->makeStmt());
    }

    return funcp;
}

AstCFunc* TriggerKit::createAnySetFunc(AstUnpackArrayDType* const dtypep) const {
    AstNetlist* const netlistp = v3Global.rootp();
    FileLine* const flp = netlistp->topScopep()->fileline();
    AstNodeDType* const u32DTypep = netlistp->findUInt32DType();

    // Create function
    std::string name = "_trigger_anySet__" + m_name;
    name += dtypep == m_trigVecDTypep ? "" : "_ext";
    AstCFunc* const funcp = util::makeSubFunction(netlistp, name, m_slow);
    funcp->isStatic(true);
    funcp->rtnType("bool");

    // Add argument
    AstVarScope* const iVscp = newArgument(funcp, dtypep, "in", VDirection::CONSTREF);

    // Add loop counter variable
    AstVarScope* const nVscp = newLocal(funcp, u32DTypep, "n");

    // Creates read reference
    const auto rd = [flp](AstVarScope* vp) { return new AstVarRef{flp, vp, VAccess::READ}; };

    // Function body
    AstLoop* const loopp = new AstLoop{flp};
    funcp->addStmtsp(util::setVar(nVscp, 0));
    funcp->addStmtsp(loopp);
    funcp->addStmtsp(new AstCReturn{flp, new AstConst{flp, AstConst::BitFalse{}}});

    // Loop body
    const uint32_t nWords = dtypep->elementsConst();
    AstNodeExpr* const condp = new AstArraySel{flp, rd(iVscp), rd(nVscp)};
    AstNodeStmt* const thenp = new AstCReturn{flp, new AstConst{flp, AstConst::BitTrue{}}};
    AstNodeExpr* const limp = new AstConst{flp, AstConst::WidthedValue{}, 32, nWords};
    loopp->addStmtsp(new AstIf{flp, condp, thenp});
    loopp->addStmtsp(util::incrementVar(nVscp));
    loopp->addStmtsp(new AstLoopTest{flp, loopp, new AstLt{flp, rd(nVscp), limp}});

    // Done
    return funcp;
}
AstCFunc* TriggerKit::createClearFunc(AstUnpackArrayDType* const dtypep) const {
    AstNetlist* const netlistp = v3Global.rootp();
    FileLine* const flp = netlistp->topScopep()->fileline();
    AstNodeDType* const u32DTypep = netlistp->findUInt32DType();

    // Create function
    std::string name = "_trigger_clear__" + m_name;
    if (dtypep != m_trigVecDTypep) name += "_ext";
    AstCFunc* const funcp = util::makeSubFunction(netlistp, name, m_slow);
    funcp->isStatic(true);

    // Add arguments
    AstVarScope* const oVscp = newArgument(funcp, dtypep, "out", VDirection::OUTPUT);

    // Add loop counter variable
    AstVarScope* const nVscp = newLocal(funcp, u32DTypep, "n");

    // Creates read/write reference
    const auto rd = [flp](AstVarScope* vp) { return new AstVarRef{flp, vp, VAccess::READ}; };
    const auto wr = [flp](AstVarScope* vp) { return new AstVarRef{flp, vp, VAccess::WRITE}; };

    // Function body
    AstLoop* const loopp = new AstLoop{flp};
    funcp->addStmtsp(util::setVar(nVscp, 0));
    funcp->addStmtsp(loopp);

    // Loop body
    AstNodeExpr* const lhsp = new AstArraySel{flp, wr(oVscp), rd(nVscp)};
    AstNodeExpr* const rhsp = new AstConst{flp, AstConst::DTyped{}, m_wordDTypep};
    AstNodeExpr* const limp = new AstConst{flp, AstConst::WidthedValue{}, 32,
                                           static_cast<uint32_t>(dtypep->elementsConst())};
    loopp->addStmtsp(new AstAssign{flp, lhsp, rhsp});
    loopp->addStmtsp(util::incrementVar(nVscp));
    loopp->addStmtsp(new AstLoopTest{flp, loopp, new AstLt{flp, rd(nVscp), limp}});

    // Done
    return funcp;
}
AstCFunc* TriggerKit::createOrIntoFunc(AstUnpackArrayDType* const oDtypep,
                                       AstUnpackArrayDType* const iDtypep) const {
    AstNetlist* const netlistp = v3Global.rootp();
    FileLine* const flp = netlistp->topScopep()->fileline();
    AstNodeDType* const u32DTypep = netlistp->findUInt32DType();

    // Create function
    std::string name = "_trigger_orInto__" + m_name;
    name += iDtypep == m_trigVecDTypep ? "_vec" : "_ext";
    name += oDtypep == m_trigVecDTypep ? "_vec" : "_ext";
    AstCFunc* const funcp = util::makeSubFunction(netlistp, name, m_slow);
    funcp->isStatic(true);

    // Add arguments
    AstVarScope* const oVscp = newArgument(funcp, oDtypep, "out", VDirection::INOUT);
    AstVarScope* const iVscp = newArgument(funcp, iDtypep, "in", VDirection::CONSTREF);

    // Add loop counter variable
    AstVarScope* const nVscp = newLocal(funcp, u32DTypep, "n");

    // Creates read/write reference
    const auto rd = [flp](AstVarScope* vp) { return new AstVarRef{flp, vp, VAccess::READ}; };
    const auto wr = [flp](AstVarScope* vp) { return new AstVarRef{flp, vp, VAccess::WRITE}; };

    // Function body
    AstLoop* const loopp = new AstLoop{flp};
    funcp->addStmtsp(util::setVar(nVscp, 0));
    funcp->addStmtsp(loopp);

    // Loop body
    AstNodeExpr* const lhsp = new AstArraySel{flp, wr(oVscp), rd(nVscp)};
    AstNodeExpr* const oWordp = new AstArraySel{flp, rd(oVscp), rd(nVscp)};
    AstNodeExpr* const iWordp = new AstArraySel{flp, rd(iVscp), rd(nVscp)};
    AstNodeExpr* const rhsp = new AstOr{flp, oWordp, iWordp};
    AstConst* const outputRangeLeftp = VN_AS(oDtypep->rangep()->leftp(), Const);
    AstConst* const inputRangeLeftp = VN_AS(iDtypep->rangep()->leftp(), Const);
    AstNodeExpr* const limp = outputRangeLeftp->num().toSInt() < inputRangeLeftp->num().toSInt()
                                  ? outputRangeLeftp->cloneTreePure(false)
                                  : inputRangeLeftp->cloneTreePure(false);
    loopp->addStmtsp(new AstAssign{flp, lhsp, rhsp});
    loopp->addStmtsp(util::incrementVar(nVscp));
    loopp->addStmtsp(new AstLoopTest{flp, loopp, new AstLte{flp, rd(nVscp), limp}});

    // Done
    return funcp;
}

AstNodeExpr* TriggerKit::newAnySetCall(AstVarScope* const vscp) const {
    FileLine* const flp = v3Global.rootp()->topScopep()->fileline();
    if (!m_nVecWords) return new AstConst{flp, AstConst::BitFalse{}};

    AstCFunc* funcp = nullptr;
    if (vscp->dtypep() == m_trigVecDTypep) {
        if (!m_anySetVecp) m_anySetVecp = createAnySetFunc(m_trigVecDTypep);
        funcp = m_anySetVecp;
    } else if (vscp->dtypep() == m_trigExtDTypep) {
        if (!m_anySetExtp) m_anySetExtp = createAnySetFunc(m_trigExtDTypep);
        funcp = m_anySetExtp;
    } else {
        vscp->v3fatalSrc("Bad trigger vector type");
    }
    AstCCall* const callp = new AstCCall{flp, funcp};
    callp->addArgsp(new AstVarRef{flp, vscp, VAccess::WRITE});
    callp->dtypeSetBit();
    return callp;
}
AstNodeStmt* TriggerKit::newClearCall(AstVarScope* const vscp) const {
    if (!m_nVecWords) return nullptr;
    AstCFunc* funcp = nullptr;
    if (vscp->dtypep() == m_trigVecDTypep) {
        if (!m_clearVecp) m_clearVecp = createClearFunc(m_trigVecDTypep);
        funcp = m_clearVecp;
    } else if (vscp->dtypep() == m_trigExtDTypep) {
        if (!m_clearExtp) m_clearExtp = createClearFunc(m_trigExtDTypep);
        funcp = m_clearExtp;
    } else {
        vscp->v3fatalSrc("Bad trigger vector type");
    }
    FileLine* const flp = v3Global.rootp()->topScopep()->fileline();
    AstCCall* const callp = new AstCCall{flp, funcp};
    callp->addArgsp(new AstVarRef{flp, vscp, VAccess::WRITE});
    callp->dtypeSetVoid();
    return callp->makeStmt();
}
AstNodeStmt* TriggerKit::newOrIntoCall(AstVarScope* const oVscp, AstVarScope* const iVscp) const {
    if (!m_nVecWords) return nullptr;
    UASSERT_OBJ(iVscp->dtypep() == m_trigVecDTypep || iVscp->dtypep() == m_trigExtDTypep, iVscp,
                "Bad input trigger vector type");
    UASSERT_OBJ(oVscp->dtypep() == m_trigVecDTypep || oVscp->dtypep() == m_trigExtDTypep, oVscp,
                "Bad output trigger vector type");
    const size_t mask
        = ((oVscp->dtypep() == m_trigExtDTypep) << 1) | (iVscp->dtypep() == m_trigExtDTypep);
    AstCFunc*& funcp = m_orIntoVecps[mask];
    if (!funcp) {
        funcp = createOrIntoFunc(VN_AS(oVscp->dtypep(), UnpackArrayDType),
                                 VN_AS(iVscp->dtypep(), UnpackArrayDType));
    }
    FileLine* const flp = v3Global.rootp()->topScopep()->fileline();
    AstCCall* const callp = new AstCCall{flp, funcp};
    callp->addArgsp(new AstVarRef{flp, oVscp, VAccess::WRITE});
    callp->addArgsp(new AstVarRef{flp, iVscp, VAccess::READ});
    callp->dtypeSetVoid();
    return callp->makeStmt();
}

AstNodeStmt* TriggerKit::newCompBaseCall() const {
    if (!m_nVecWords) return nullptr;
    FileLine* const flp = v3Global.rootp()->topScopep()->fileline();
    AstCCall* const callp = new AstCCall{flp, m_compVecp};
    callp->dtypeSetVoid();
    return callp->makeStmt();
}

AstNodeStmt* TriggerKit::newCompExtCall(AstVarScope* vscp) const {
    if (!m_nPreWords) return nullptr;
    FileLine* const flp = v3Global.rootp()->topScopep()->fileline();
    AstCCall* const callp = new AstCCall{flp, m_compExtp};
    callp->addArgsp(new AstVarRef{flp, vscp, VAccess::READ});
    callp->dtypeSetVoid();
    return callp->makeStmt();
}

AstNodeStmt* TriggerKit::newDumpCall(AstVarScope* const vscp, const std::string& tag,
                                     bool debugOnly) const {
    if (!m_nVecWords) return nullptr;
    AstCFunc* funcp = nullptr;
    if (vscp->dtypep() == m_trigVecDTypep) {
        funcp = m_dumpp;
    } else if (vscp->dtypep() == m_trigExtDTypep) {
        if (!m_dumpExtp) m_dumpExtp = createDumpExtFunc();
        funcp = m_dumpExtp;
    } else {
        vscp->v3fatalSrc("Bad trigger vector type");
    }
    FileLine* const flp = v3Global.rootp()->topScopep()->fileline();
    AstCCall* const callp = new AstCCall{flp, funcp};
    callp->addArgsp(new AstVarRef{flp, vscp, VAccess::READ});
    callp->addArgsp(new AstConst{flp, AstConst::String{}, tag});
    callp->dtypeSetVoid();
    AstCStmt* const cstmtp = new AstCStmt{flp};
    cstmtp->add("#ifdef VL_DEBUG\n");
    if (debugOnly) {
        cstmtp->add("if (VL_UNLIKELY(vlSymsp->_vm_contextp__->debug())) {\n");
        cstmtp->add(callp->makeStmt());
        cstmtp->add("}\n");
    } else {
        cstmtp->add(callp->makeStmt());
    }
    cstmtp->add("#endif");
    return cstmtp;
}

AstVarScope* TriggerKit::newTrigVec(const std::string& name) const {
    if (!m_nVecWords) return nullptr;
    AstScope* const scopep = v3Global.rootp()->topScopep()->scopep();
    return scopep->createTemp("__V" + name + "Triggered", m_trigVecDTypep);
}

AstSenTree* TriggerKit::newTriggerSenTree(AstVarScope* const vscp,
                                          const std::vector<uint32_t>& indices) const {
    AstNetlist* const netlistp = v3Global.rootp();
    AstTopScope* const topScopep = netlistp->topScopep();
    FileLine* const flp = topScopep->fileline();

    AstSenTree* const senTreep = new AstSenTree{flp, nullptr};
    topScopep->addSenTreesp(senTreep);
    for (const uint32_t index : indices) {
        UASSERT(index <= (m_nVecWords + m_nPreWords) * WORD_SIZE, "Invalid trigger index");
        const uint32_t wordIndex = index / WORD_SIZE;
        const uint32_t bitIndex = index % WORD_SIZE;
        AstVarRef* const refp = new AstVarRef{flp, vscp, VAccess::READ};
        AstNodeExpr* const aselp = new AstArraySel{flp, refp, static_cast<int>(wordIndex)};
        // Use a mask & _ to extract the bit, V3Const can optimize this to combine terms
        AstConst* const maskp
            = new AstConst{flp, AstConst::WidthedValue{}, static_cast<int>(WORD_SIZE), 0};
        maskp->num().setBit(bitIndex, '1');
        AstNodeExpr* const termp = new AstAnd{flp, maskp, aselp};
        senTreep->addSensesp(new AstSenItem{flp, VEdgeType::ET_TRUE, termp});
    }
    return senTreep;
}

AstSenTree* TriggerKit::newExtraTriggerSenTree(AstVarScope* vscp, uint32_t index) const {
    UASSERT(index <= m_nExtraWords * WORD_SIZE, "Invalid external trigger index");
    return newTriggerSenTree(vscp, {index + m_nSenseWords * WORD_SIZE});
}

void TriggerKit::addExtraTriggerAssignment(AstVarScope* vscp, uint32_t index, bool clear) const {
    index += m_nSenseWords * WORD_SIZE;
    const uint32_t wordIndex = index / WORD_SIZE;
    const uint32_t bitIndex = index % WORD_SIZE;
    FileLine* const flp = vscp->fileline();
    // Set the trigger bit
    AstVarRef* const refp = new AstVarRef{flp, m_vscp, VAccess::WRITE};
    AstNodeExpr* const wordp = new AstArraySel{flp, refp, static_cast<int>(wordIndex)};
    AstNodeExpr* const trigLhsp = new AstSel{flp, wordp, static_cast<int>(bitIndex), 1};
    AstNodeExpr* const trigRhsp = new AstVarRef{flp, vscp, VAccess::READ};
    AstNode* const setp = new AstAssign{flp, trigLhsp, trigRhsp};
    if (clear) {
        // Clear the input variable
        setp->addNext(new AstAssign{flp, new AstVarRef{flp, vscp, VAccess::WRITE},
                                    new AstConst{flp, AstConst::BitFalse{}}});
    }
    if (AstNode* const nodep = m_compVecp->stmtsp()) {
        setp->addNext(setp, nodep->unlinkFrBackWithNext());
    }
    m_compVecp->addStmtsp(setp);
}

// Value-change detection for a single interface member VarScope written through a VIF.
// Creates: trigger[bit] = (vscp != prev); prev = vscp;
void TriggerKit::addValueChangeTriggerAssignment(AstNetlist* netlistp, AstCFunc* initFuncp,
                                                 AstVarScope* instVscp, uint32_t index) const {
    index += m_nSenseWords * WORD_SIZE;
    const uint32_t wordIndex = index / WORD_SIZE;
    const uint32_t bitIndex = index % WORD_SIZE;

    AstScope* const scopeTopp = netlistp->topScopep()->scopep();
    FileLine* const flp = netlistp->fileline();
    AstNodeDType* const dtypep = instVscp->dtypep()->skipRefp();

    // Events change when fired rather than when their handle changes.  Use their fired state as
    // the virtual-interface trigger directly.  The regular Active trigger evaluation clears the
    // fired state after sampling it.
    if (const AstBasicDType* const bdtypep = VN_CAST(dtypep, BasicDType)) {
        if (bdtypep->isEvent()) {
            AstCMethodHard* const firedp = new AstCMethodHard{
                flp, new AstVarRef{flp, instVscp, VAccess::READ}, VCMethod::EVENT_IS_FIRED};
            firedp->dtypeSetBit();
            AstVarRef* const refp = new AstVarRef{flp, m_vscp, VAccess::WRITE};
            AstNodeExpr* const wordp = new AstArraySel{flp, refp, static_cast<int>(wordIndex)};
            AstNodeExpr* const trigLhsp = new AstSel{flp, wordp, static_cast<int>(bitIndex), 1};
            AstNode* const setp = new AstAssign{flp, trigLhsp, firedp};
            if (AstNode* const nodep = m_compVecp->stmtsp()) {
                setp->addNext(setp, nodep->unlinkFrBackWithNext());
            }
            m_compVecp->addStmtsp(setp);
            return;
        }
        // Strings have normal value semantics and can use the comparison below.
        if (bdtypep->keyword() == VBasicDTypeKwd::CHANDLE) {
            instVscp->v3warn(E_UNSUPPORTED, "Unsupported: virtual interface trigger on "
                                                << dtypep->prettyDTypeNameQ() << " type");
            return;
        }
    } else if (!VN_IS(dtypep, PackArrayDType) && !VN_IS(dtypep, UnpackArrayDType)
               && !VN_IS(dtypep, NodeUOrStructDType) && !VN_IS(dtypep, ClassRefDType)
               && !VN_IS(dtypep, QueueDType) && !VN_IS(dtypep, DynArrayDType)) {
        instVscp->v3warn(E_UNSUPPORTED, "Unsupported: virtual interface trigger on "
                                            << dtypep->prettyDTypeNameQ() << " type");
        return;
    }

    const auto rdInst = [flp](AstVarScope* vp) { return new AstVarRef{flp, vp, VAccess::READ}; };
    const auto wrPrev = [flp](AstVarScope* vp) { return new AstVarRef{flp, vp, VAccess::WRITE}; };
    const auto rdPrev = [flp](AstVarScope* vp) { return new AstVarRef{flp, vp, VAccess::READ}; };

    // Create prev variable
    const std::string prevName = "__Vtrigprevvif_" + m_name + "_"
                                 + instVscp->scopep()->nameDotless() + "__"
                                 + instVscp->varp()->name();
    AstVarScope* const prevVscp = scopeTopp->createTemp(prevName, instVscp->dtypep());

    // Initialize prev = inst
    if (VN_IS(dtypep, UnpackArrayDType)) {
        AstCMethodHard* const cmhp = new AstCMethodHard{
            flp, wrPrev(prevVscp), VCMethod::UNPACKED_ASSIGN, rdInst(instVscp)};
        cmhp->dtypeSetVoid();
        initFuncp->addStmtsp(cmhp->makeStmt());
    } else {
        initFuncp->addStmtsp(new AstAssign{flp, wrPrev(prevVscp), rdInst(instVscp)});
    }

    // Build comparison: inst != prev
    AstNodeExpr* neqp;
    if (VN_IS(dtypep, UnpackArrayDType)) {
        AstCMethodHard* const cmhp
            = new AstCMethodHard{flp, rdPrev(prevVscp), VCMethod::UNPACKED_NEQ, rdInst(instVscp)};
        cmhp->dtypeSetBit();
        neqp = cmhp;
    } else {
        neqp = new AstNeq{flp, rdInst(instVscp), rdPrev(prevVscp)};
    }

    // Build post-update: prev = inst
    AstNode* updp;
    if (VN_IS(dtypep, UnpackArrayDType)) {
        AstCMethodHard* const cmhp = new AstCMethodHard{
            flp, wrPrev(prevVscp), VCMethod::UNPACKED_ASSIGN, rdInst(instVscp)};
        cmhp->dtypeSetVoid();
        updp = cmhp->makeStmt();
    } else {
        updp = new AstAssign{flp, wrPrev(prevVscp), rdInst(instVscp)};
    }

    // Set trigger bit
    AstVarRef* const refp = new AstVarRef{flp, m_vscp, VAccess::WRITE};
    AstNodeExpr* const wordp = new AstArraySel{flp, refp, static_cast<int>(wordIndex)};
    AstNodeExpr* const trigLhsp = new AstSel{flp, wordp, static_cast<int>(bitIndex), 1};
    AstNode* const setp = new AstAssign{flp, trigLhsp, neqp};

    // Chain: set trigger bit -> update prev
    setp->addNext(updp);

    // Prepend before existing statements
    if (AstNode* const nodep = m_compVecp->stmtsp()) {
        setp->addNext(setp, nodep->unlinkFrBackWithNext());
    }
    m_compVecp->addStmtsp(setp);
}

TriggerKit::TriggerKit(const std::string& name, bool slow, uint32_t nSenseWords,
                       uint32_t nExtraWords, uint32_t nPreWords,
                       std::unordered_map<VNRef<const AstSenItem>, size_t> senItem2TrigIdx,
                       bool useAcc)
    : m_name{name}
    , m_slow{slow}
    , m_nSenseWords{nSenseWords}
    , m_nExtraWords{nExtraWords}
    , m_nPreWords{nPreWords}
    , m_senItem2TrigIdx{std::move(senItem2TrigIdx)} {
    // If no triggers, we don't need to generate anything
    if (!m_nVecWords) return;
    // Othewise construc the parts of the kit
    AstNetlist* const netlistp = v3Global.rootp();
    AstScope* const scopep = netlistp->topScopep()->scopep();
    FileLine* const flp = scopep->fileline();
    // Data type of a single trigger word
    m_wordDTypep = netlistp->findBitDType(WORD_SIZE, WORD_SIZE, VSigning::UNSIGNED);
    // Data type of trigger vector
    AstRange* const rp = new AstRange{flp, static_cast<int>(m_nVecWords - 1), 0};
    m_trigVecDTypep = new AstUnpackArrayDType{flp, m_wordDTypep, rp};
    netlistp->typeTablep()->addTypesp(m_trigVecDTypep);
    // Data type of extended trigger vector, which only differs if there are pre triggers
    if (m_nPreWords) {
        AstRange* const ep = new AstRange{flp, static_cast<int>(m_nVecWords + m_nPreWords - 1), 0};
        m_trigExtDTypep = new AstUnpackArrayDType{flp, m_wordDTypep, ep};
        netlistp->typeTablep()->addTypesp(m_trigExtDTypep);
        m_compExtp = util::makeSubFunction(netlistp, "_eval_triggers_ext__" + m_name, m_slow);
    } else {
        m_trigExtDTypep = m_trigVecDTypep;
    }
    // The AstVarScope representing the extended trigger vector
    m_vscp = scopep->createTemp("__V" + m_name + "Triggered", m_trigExtDTypep);
    m_vscp->varp()->isInternal(true);
    // The trigger computation function
    m_compVecp = util::makeSubFunction(netlistp, "_eval_triggers_vec__" + m_name, m_slow);
    // The debug dump function, always 'slow'
    m_dumpp = util::makeSubFunction(netlistp, "_dump_triggers__" + m_name, true);
    m_dumpp->isStatic(true);
    m_dumpp->ifdef("VL_DEBUG");
    if (useAcc) {
        m_vscAccp = scopep->createTemp("__V" + m_name + "TriggeredAcc", m_trigVecDTypep);
        m_vscAccp->varp()->isInternal(true);
    }
}

AstAssign* TriggerKit::createSenTrigVecAssignment(AstVarScope* const target,
                                                  std::vector<AstNodeExpr*>& trigps) {
    FileLine* const flp = target->fileline();
    AstAssign* trigStmtsp = nullptr;
    // Assign sense triggers vector one word at a time
    for (size_t i = 0; i < trigps.size(); i += WORD_SIZE) {
        // Set the whole word in the trigger vector
        const int wordIndex = static_cast<int>(i / WORD_SIZE);
        AstArraySel* const aselp
            = new AstArraySel{flp, new AstVarRef{flp, target, VAccess::WRITE}, wordIndex};
        trigStmtsp
            = AstNode::addNext(trigStmtsp, new AstAssign{flp, aselp, packTriggerWord(trigps, i)});
    }
    return trigStmtsp;
}

// Collect the variables a sense expression samples. Returns false unless the expression is a
// function of plain module, interface or package variables, whose writes are statements
// visible to write tracking. Statement expressions may assign temporaries (as four-state
// lowering does) if the expression reads each only after assigning it: these are local to
// the evaluation, so not samples.
class SenseSourceCollector final {
    std::vector<AstVarScope*>& m_sources;
    std::unordered_set<const AstVarScope*> m_locals;  // Assigned by a statement expression
    using Written = std::unordered_set<const AstVarScope*>;

    static bool unsupportedNode(const AstNode* const nodep) {
        return VN_IS(nodep, MemberSel) || VN_IS(nodep, NodeFTaskRef) || VN_IS(nodep, NodeCCall)
               || VN_IS(nodep, CMethodHard) || VN_IS(nodep, CExpr);
    }
    bool addRead(const AstVarRef* const refp, const Written& written) {
        if (refp->access().isWriteOrRW()) return false;
        AstVarScope* const vscp = refp->varScopep();
        if (!vscp) return false;
        if (m_locals.count(vscp)) return written.count(vscp);
        const AstNodeModule* const modp = vscp->scopep()->modp();
        if (!VN_IS(modp, Module) && !VN_IS(modp, Iface) && !VN_IS(modp, Package)) return false;
        m_sources.push_back(vscp);
        return true;
    }
    bool check(AstNodeExpr* const nodep, Written written) {
        if (AstExprStmt* const stmtp = VN_CAST(nodep, ExprStmt)) {
            for (AstNode* itemp = stmtp->stmtsp(); itemp; itemp = itemp->nextp()) {
                AstAssign* const assignp = VN_CAST(itemp, Assign);
                if (!assignp) return false;
                if (!check(assignp->rhsp(), written)) return false;
                written.emplace(VN_AS(assignp->lhsp(), VarRef)->varScopep());
            }
            return check(stmtp->resultp(), written);
        }
        if (unsupportedNode(nodep)) return false;
        if (const AstVarRef* const refp = VN_CAST(nodep, VarRef)) return addRead(refp, written);
        const bool hasStmt = nodep->exists([](const AstExprStmt*) { return true; });
        if (!hasStmt) {
            // No temporaries assigned below: the usual purity rules apply
            if (!nodep->isPure()) return false;
            bool ok = true;
            nodep->foreach([&](const AstNode* const subp) {
                if (!ok) return;
                if (unsupportedNode(subp)) {
                    ok = false;
                } else if (const AstVarRef* const refp = VN_CAST(subp, VarRef)) {
                    ok = addRead(refp, written);
                }
            });
            return ok;
        }
        // Only operators whose evaluation is that of their operands may contain statements
        if (!VN_IS(nodep, NodeUniop) && !VN_IS(nodep, NodeBiop) && !VN_IS(nodep, NodeTriop)
            && !VN_IS(nodep, FourstateExpr)) {
            return false;
        }
        for (AstNode* const opp : {nodep->op1p(), nodep->op2p(), nodep->op3p(), nodep->op4p()}) {
            if (!opp) continue;
            if (opp->nextp()) return false;
            AstNodeExpr* const exprp = VN_CAST(opp, NodeExpr);
            if (!exprp || !check(exprp, written)) return false;
        }
        return true;
    }

public:
    explicit SenseSourceCollector(std::vector<AstVarScope*>& sources)
        : m_sources{sources} {}
    bool collect(AstNodeExpr* const exprp) {
        bool ok = true;
        exprp->foreach([&](const AstExprStmt* const stmtp) {
            for (const AstNode* itemp = stmtp->stmtsp(); itemp; itemp = itemp->nextp()) {
                const AstAssign* const assignp = VN_CAST(itemp, Assign);
                const AstVarRef* const lhsp = assignp ? VN_CAST(assignp->lhsp(), VarRef) : nullptr;
                if (!lhsp || !lhsp->varScopep()) {
                    ok = false;
                    return;
                }
                m_locals.emplace(lhsp->varScopep());
            }
        });
        return ok && check(exprp, {});
    }
};

static bool collectSenseSources(const AstNodeExpr* const exprp,
                                std::vector<AstVarScope*>& sources) {
    std::vector<AstVarScope*> found;
    if (!SenseSourceCollector{found}.collect(const_cast<AstNodeExpr*>(exprp))) return false;
    sources.insert(sources.end(), found.begin(), found.end());
    return true;
}

TriggerKit TriggerKit::create(AstNetlist* netlistp,  //
                              AstCFunc* const initFuncp,  //
                              SenExprBuilder& senExprBuilder,  //
                              const std::vector<const AstSenTree*>& preTreeps,  //
                              const std::vector<const AstSenTree*>& senTreeps,  //
                              const SenItemSchedulerMap& timingOnlySchedulers,  //
                              const string& name,  //
                              const ExtraTriggers& extraTriggers,  //
                              bool slow,  //
                              bool useAcc) {
    // Need to gather all the unique SenItems under the given SenTrees

    // List of unique SenItems used by all 'senTreeps'
    std::vector<const AstSenItem*> senItemps;
    // Map from SenItem to trigger bit standing for that SenItem. There might
    // be duplicate SenItems, we map all of them to the same index.
    std::unordered_map<VNRef<const AstSenItem>, size_t> senItem2TrigIdx;

    // Process the 'pre' trees first, so they are at the begining of the vector
    for (const AstSenTree* const senTreep : preTreeps) {
        for (const AstSenItem *itemp = senTreep->sensesp(), *nextp; itemp; itemp = nextp) {
            nextp = VN_AS(itemp->nextp(), SenItem);
            UASSERT_OBJ(itemp->isClocked() || itemp->isHybrid(), itemp,
                        "Cannot create trigger expression for non-clocked sensitivity");
            const auto pair = senItem2TrigIdx.emplace(*itemp, senItemps.size());
            if (pair.second) senItemps.push_back(itemp);
        }
    }
    const uint32_t nPreSenItems = senItemps.size();
    V3Stats::addStat("Scheduling, '" + name + "' pre triggers", nPreSenItems);
    // Number of pre triggers, rounded up to a full word.
    const uint32_t nPreTriggers = vlstd::roundUpToMultipleOf<WORD_SIZE>(senItemps.size());
    // Pad 'senItemps' to nSenseTriggers with nullptr
    senItemps.resize(nPreTriggers);
    // Number of words for pre triggers
    const uint32_t nPreWords = nPreTriggers / WORD_SIZE;

    // Process the rest of the trees
    for (const AstSenTree* const senTreep : senTreeps) {
        for (const AstSenItem *itemp = senTreep->sensesp(), *nextp; itemp; itemp = nextp) {
            nextp = VN_AS(itemp->nextp(), SenItem);
            UASSERT_OBJ(itemp->isClocked() || itemp->isHybrid(), itemp,
                        "Cannot create trigger expression for non-clocked sensitivity");
            const auto pair = senItem2TrigIdx.emplace(*itemp, senItemps.size());
            if (pair.second) senItemps.push_back(itemp);
        }
    }
    // A sense word can only be skipped while unwritten if all its triggers are edges or
    // changes of plain variables.  Place the others last, so they share as few words as
    // possible with trackable triggers.  Trigger bits are only reached through
    // 'senItem2TrigIdx', so the order of the non-pre triggers is otherwise arbitrary.
    if (v3Global.opt.fTriggerDirty()) {
        const auto trackable = [](const AstSenItem* const itemp) {
            switch (itemp->edgeType()) {
            case VEdgeType::ET_EVENT: return true;
            case VEdgeType::ET_POSEDGE:
            case VEdgeType::ET_NEGEDGE:
            case VEdgeType::ET_BOTHEDGE:
            case VEdgeType::ET_CHANGED: {
                std::vector<AstVarScope*> sources;
                return collectSenseSources(itemp->sensp(), sources);
            }
            default: return false;
            }
        };
        std::stable_partition(senItemps.begin() + nPreTriggers, senItemps.end(), trackable);
        for (size_t index = nPreTriggers; index < senItemps.size(); ++index) {
            senItem2TrigIdx[*senItemps[index]] = index;
        }
    }
    const uint32_t nSenItems = senItemps.size() - nPreTriggers;
    V3Stats::addStat("Scheduling, '" + name + "' sense triggers", nSenItems + nPreSenItems);
    // Number of sense triggers, rounded up to a full word
    const uint32_t nSenseTriggers = vlstd::roundUpToMultipleOf<WORD_SIZE>(senItemps.size());
    // Pad 'senItemps' to nSenseTriggers with nullptr
    senItemps.resize(nSenseTriggers);
    // Number of words sense triggers (inclued pre)
    const uint32_t nSenseWords = nSenseTriggers / WORD_SIZE;

    // Allocate space for the extra triggers
    V3Stats::addStat("Scheduling, '" + name + "' extra triggers", extraTriggers.size());
    // Number of extra triggers, rounded up to a full word.
    const uint32_t nExtraTriggers = vlstd::roundUpToMultipleOf<WORD_SIZE>(extraTriggers.size());
    const uint32_t nExtraWords = nExtraTriggers / WORD_SIZE;

    struct UpdateGate final {
        bool m_unconditional = false;
        std::vector<AstVarScope*> m_schedulers;
    };

    // We can now construct the trigger kit - this constructs all items that will be kept
    TriggerKit kit{name, slow, nSenseWords, nExtraWords, nPreWords, senItem2TrigIdx, useAcc};

    // If there are no triggers we are done
    if (!kit.m_nVecWords) return kit;
    kit.m_senseWords.resize(nSenseWords);

    FileLine* const flp = netlistp->topScopep()->fileline();

    // Creates read/write reference
    const auto rd = [flp](AstVarScope* vp) { return new AstVarRef{flp, vp, VAccess::READ}; };
    const auto wr = [flp](AstVarScope* vp) { return new AstVarRef{flp, vp, VAccess::WRITE}; };

    // Construct the comp and dump functions

    // Add arguments to the dump function. The trigger vector is passed into
    // the dumping function via reference so one dump function can dump all
    // different copies of the trigger vector. To do so, it also needs the tag
    // string at runtime, which is the second argument.
    AstVarScope* const dumpTrgp
        = newArgument(kit.m_dumpp, kit.m_trigVecDTypep, "triggers", VDirection::CONSTREF);
    AstVarScope* const dumpTagp
        = newArgument(kit.m_dumpp, netlistp->findStringDType(), "tag", VDirection::CONSTREF);

    // Add a print to the dumping function if there are no triggers pending
    {
        AstIf* const ifp = new AstIf{flp, new AstLogNot{flp, kit.newAnySetCall(dumpTrgp)}};
        kit.m_dumpp->addStmtsp(ifp);
        AstCStmt* const cstmtp = new AstCStmt{flp};
        ifp->addThensp(cstmtp);
        cstmtp->add("VL_DBG_MSGS(\"         No '\" + ");
        cstmtp->add(rd(dumpTagp));
        cstmtp->add(" + \"\' region triggers active\\n\");");
    }

    // Adds a debug dumping statement for this trigger
    const auto addDebug = [&](uint32_t index, const string& text) {
        const int wrdIndex = static_cast<int>(index / WORD_SIZE);
        const int bitIndex = static_cast<int>(index % WORD_SIZE);
        AstNodeExpr* const aselp = new AstArraySel{flp, rd(dumpTrgp), wrdIndex};
        AstNodeExpr* const condp = new AstSel{flp, aselp, bitIndex, 1};
        AstIf* const ifp = new AstIf{flp, condp};
        kit.m_dumpp->addStmtsp(ifp);
        AstCStmt* const cstmtp = new AstCStmt{flp};
        ifp->addThensp(cstmtp);
        cstmtp->add("VL_DBG_MSGS(\"         '\" + ");
        cstmtp->add(rd(dumpTagp));
        cstmtp->add(" + \"' region trigger index " + std::to_string(index) + " is active: " + text
                    + "\\n\");");
    };

    // Add sense trigger computation
    // List of trigger computation expressions
    std::vector<AstNodeExpr*> trigps;
    trigps.reserve(nSenseTriggers);
    // Named events are usually sparse, but large VIPs can contain tens of thousands of them.
    // Keep their expressions separate so the whole event domain can be skipped when no event
    // fired since the previous Active evaluation.
    struct EventTrigger final {
        uint32_t m_bit;
        AstNodeExpr* m_exprp;
        AstVarScope* m_capturep;
    };
    std::vector<std::vector<EventTrigger>> eventTrigps(nSenseWords);
    uint32_t nEventTriggers = 0;
    // User-visible X transitions delivered to pre-armed timing processes at time zero
    std::vector<AstNodeExpr*> timingInitialTrigps;
    if (v3Global.opt.xInitialEdge()) timingInitialTrigps.reserve(nSenseTriggers);
    // Statements to exectue at initialization time to fire initial triggers
    AstNodeStmt* initialTrigsp = nullptr;
    for (size_t i = 0; i < senItemps.size(); ++i) {
        const AstSenItem* const senItemp = senItemps[i];

        // If this is just paddign, use constant zero
        if (!senItemp) {
            trigps.emplace_back(new AstConst{flp, AstConst::BitFalse{}});
            if (v3Global.opt.xInitialEdge()) {
                timingInitialTrigps.emplace_back(new AstConst{flp, AstConst::BitFalse{}});
            }
            continue;
        }

        // Create the trigger computation expression
        const auto& pair = senExprBuilder.build(senItemp);
        AstNodeExpr* trigp = pair.first;
        const auto schedulerIt = timingOnlySchedulers.find(*senItemp);
        if (schedulerIt != timingOnlySchedulers.end()) {
            AstNodeExpr* activep = nullptr;
            for (AstVarScope* const schedulerp : schedulerIt->second) {
                AstCMethodHard* const emptyp = new AstCMethodHard{
                    flp, new AstVarRef{flp, schedulerp, VAccess::READ}, VCMethod::SCHED_EMPTY};
                emptyp->dtypeSetBit();
                AstNodeExpr* const waitingp = new AstLogNot{flp, emptyp};
                activep = activep ? static_cast<AstNodeExpr*>(new AstLogOr{flp, activep, waitingp})
                                  : waitingp;
            }
            UASSERT_OBJ(activep, senItemp, "Timing-only trigger has no scheduler");
            AstCond* const condp
                = new AstCond{flp, activep, trigp, new AstConst{flp, AstConst::BitFalse{}}};
            condp->dtypeSetBit();
            trigp = condp;
        }
        {
            SenseWord& word = kit.m_senseWords.at(i / WORD_SIZE);
            switch (senItemp->edgeType()) {
            case VEdgeType::ET_EVENT: break;  // Assigned separately, constant in the word
            case VEdgeType::ET_POSEDGE:
            case VEdgeType::ET_NEGEDGE:
            case VEdgeType::ET_BOTHEDGE:
            case VEdgeType::ET_CHANGED:
                if (!collectSenseSources(senItemp->sensp(), word.m_sources)) {
                    word.m_eligible = false;
                }
                break;
            default: word.m_eligible = false; break;
            }
        }
        if (senItemp->edgeType() == VEdgeType::ET_EVENT) {
            eventTrigps.at(i / WORD_SIZE)
                .push_back({static_cast<uint32_t>(i % WORD_SIZE), trigp,
                            senExprBuilder.staticEventCapture(senItemp)});
            trigps.emplace_back(new AstConst{flp, AstConst::BitFalse{}});
            ++nEventTriggers;
        } else {
            trigps.emplace_back(trigp);
        }

        // Add initialization time trigger
        if (pair.second || v3Global.opt.xInitialEdge()) {
            const int wrdIndex = static_cast<int>(i / WORD_SIZE);
            const int bitIndex = static_cast<int>(i % WORD_SIZE);
            AstNodeExpr* const wordp = new AstArraySel{flp, wr(kit.m_vscp), wrdIndex};
            AstNodeExpr* const lhsp = new AstSel{flp, wordp, bitIndex, 1};
            AstNodeExpr* const rhsp = new AstConst{flp, AstConst::BitTrue{}};
            if (useAcc) {
                initFuncp->addStmtsp(new AstAssign{flp, lhsp, rhsp});
            } else {
                initialTrigsp = AstNode::addNext(initialTrigsp, new AstAssign{flp, lhsp, rhsp});
            }
        }
        if (v3Global.opt.xInitialEdge()) {
            AstNodeExpr* const initialp = senExprBuilder.buildInitial(senItemp, true);
            timingInitialTrigps.emplace_back(initialp ? initialp
                                                      : new AstConst{flp, AstConst::BitFalse{}});
        }

        // Add a debug statement for this trigger
        std::stringstream ss;
        ss << "@(";
        V3EmitV::verilogForTree(senItemp, ss);
        ss << ")";
        std::string desc = VString::quoteBackslash(ss.str());
        desc = VString::replaceSubstr(desc, "\n", "\\n");
        addDebug(i, desc);
    }
    UASSERT(trigps.size() == nSenseTriggers, "Inconsistent number of trigger expressions");
    V3Stats::addStat("Scheduling, '" + name + "' timing-only triggers gated",
                     timingOnlySchedulers.size());
    V3Stats::addStat("Scheduling, '" + name + "' event triggers gated", nEventTriggers);

    AstAssign* const trigStmtsp = createSenTrigVecAssignment(kit.m_vscp, trigps);
    {
        uint32_t word = 0;
        for (AstAssign* assignp = trigStmtsp; assignp; assignp = VN_AS(assignp->nextp(), Assign)) {
            kit.m_senseWords.at(word++).m_assignp = assignp;
        }
        UASSERT(word == nSenseWords, "Inconsistent number of sense trigger words");
    }
    AstScope* const scopep = netlistp->topScopep()->scopep();
    AstNodeStmt* registeredEventEvalStmtsp = nullptr;
    AstNodeStmt* registeredEventClearStmtsp = nullptr;
    AstNodeStmt* eventTrigStmtsp = nullptr;
    std::vector<std::pair<AstVarScope*, AstVarScope*>> eventRegistrations;
    uint32_t nRegisteredEventTriggers = 0;
    uint32_t nRegisteredEventWords = 0;
    for (size_t word = 0; word < eventTrigps.size(); ++word) {
        if (eventTrigps[word].empty()) continue;
        std::vector<EventTrigger*> registered;
        std::vector<EventTrigger*> fallback;
        for (EventTrigger& trigger : eventTrigps[word]) {
            (trigger.m_capturep ? registered : fallback).push_back(&trigger);
        }
        const auto makeAssignment = [&](const std::vector<EventTrigger*>& triggers) {
            std::vector<AstNodeExpr*> wordTrigps;
            wordTrigps.reserve(WORD_SIZE);
            for (uint32_t bit = 0; bit < WORD_SIZE; ++bit) {
                wordTrigps.emplace_back(new AstConst{flp, AstConst::BitFalse{}});
            }
            for (EventTrigger* const triggerp : triggers) {
                wordTrigps[triggerp->m_bit]->deleteTree();
                wordTrigps[triggerp->m_bit] = triggerp->m_exprp;
            }
            AstNodeExpr* const eventWordp = packTriggerWord(wordTrigps, 0);
            AstNodeExpr* const readWordp = new AstArraySel{
                flp, new AstVarRef{flp, kit.m_vscp, VAccess::READ}, static_cast<int>(word)};
            AstNodeExpr* const writeWordp = new AstArraySel{
                flp, new AstVarRef{flp, kit.m_vscp, VAccess::WRITE}, static_cast<int>(word)};
            return new AstAssign{flp, writeWordp, new AstOr{flp, readWordp, eventWordp}};
        };
        if (!registered.empty()) {
            AstVarScope* const dirtyp = scopep->createTemp(
                "__V" + name + "EventWordDirty" + cvtToStr(word), netlistp->findBitDType());
            dirtyp->varp()->isInternal(true);
            AstIf* const evalp = new AstIf{flp, rd(dirtyp), makeAssignment(registered)};
            evalp->branchPred(VBranchPred::BP_UNLIKELY);
            registeredEventEvalStmtsp = AstNode::addNext(registeredEventEvalStmtsp, evalp);

            AstIf* const clearp = new AstIf{flp, rd(dirtyp)};
            clearp->branchPred(VBranchPred::BP_UNLIKELY);
            std::unordered_set<AstVarScope*> captures;
            for (EventTrigger* const triggerp : registered) {
                AstVarScope* const capturep = triggerp->m_capturep;
                if (!captures.emplace(capturep).second) continue;
                AstCMethodHard* const clearCallp
                    = new AstCMethodHard{flp, new AstVarRef{flp, capturep, VAccess::WRITE},
                                         VCMethod::EVENT_CLEAR_FIRED};
                clearCallp->dtypeSetVoid();
                clearp->addThensp(clearCallp->makeStmt());
                eventRegistrations.emplace_back(capturep, dirtyp);
            }
            clearp->addThensp(util::setVar(dirtyp, 0));
            registeredEventClearStmtsp = AstNode::addNext(registeredEventClearStmtsp, clearp);
            nRegisteredEventTriggers += registered.size();
            ++nRegisteredEventWords;
        }
        if (!fallback.empty()) {
            eventTrigStmtsp = AstNode::addNext(eventTrigStmtsp, makeAssignment(fallback));
        }
    }
    V3Stats::addStat("Scheduling, '" + name + "' event triggers registered",
                     nRegisteredEventTriggers);
    V3Stats::addStat("Scheduling, '" + name + "' event trigger words registered",
                     nRegisteredEventWords);
    if (v3Global.opt.xInitialEdge()) {
        UASSERT(timingInitialTrigps.size() == nSenseTriggers,
                "Inconsistent number of initialization trigger expressions");
        kit.m_timingInitialsp = kit.newClearCall(kit.m_vscp);
        kit.m_timingInitialsp = AstNode::addNext(
            kit.m_timingInitialsp, createSenTrigVecAssignment(kit.m_vscp, timingInitialTrigps));
    }

    // Add a print for each of the extra triggers
    for (unsigned i = 0; i < extraTriggers.size(); ++i) {
        addDebug(nSenseTriggers + i,
                 "Internal '" + name + "' trigger - " + extraTriggers.m_descriptions.at(i));
    }

    // Construct the maps from old SenTrees to new SenTrees
    {
        std::vector<uint32_t> indices;
        indices.reserve(32);
        // Map regular SenTrees to the Sense triggers
        for (const AstSenTree* const senTreep : senTreeps) {
            indices.clear();
            for (const AstSenItem *itemp = senTreep->sensesp(), *nextp; itemp; itemp = nextp) {
                nextp = VN_AS(itemp->nextp(), SenItem);
                indices.push_back(senItem2TrigIdx.at(*itemp));
            }
            kit.m_mapVec[senTreep] = kit.newTriggerSenTree(kit.m_vscp, indices);
        }
        // Map Pre SenTrees to the Pre triggers
        for (const AstSenTree* const senTreep : preTreeps) {
            indices.clear();
            for (const AstSenItem *itemp = senTreep->sensesp(), *nextp; itemp; itemp = nextp) {
                nextp = VN_AS(itemp->nextp(), SenItem);
                indices.push_back(senItem2TrigIdx.at(*itemp) + kit.m_nVecWords * WORD_SIZE);
            }
            kit.m_mapPre[senTreep] = kit.newTriggerSenTree(kit.m_vscp, indices);
        }
    }

    // Get the SenExprBuilder results
    const SenExprBuilder::Results senResults = senExprBuilder.getResultsAndClearUpdates();

    // SenExprBuilder already performs structural deduplication while constructing snapshot
    // temporaries.  Reuse those canonical VarScope pointers as identity keys here.  This handles
    // complex expressions without a second VNRef table, whose uncached recursive hashing is both
    // expensive and unsafe for deeply nested VIP expressions.
    std::unordered_map<const AstVarScope*, UpdateGate> updateGates;
    const auto mergeUpdateGate = [&](const AstNodeExpr* const sourcep,
                                     const AstSenItem* const senItemp, const auto& keyBySource) {
        const auto keyIt = keyBySource.find(sourcep);
        if (keyIt == keyBySource.end() || !keyIt->second) return;
        UpdateGate& gate = updateGates[keyIt->second];
        const auto schedulerIt = timingOnlySchedulers.find(*senItemp);
        if (schedulerIt == timingOnlySchedulers.end()
            || senItemp->edgeType() == VEdgeType::ET_EVENT) {
            gate.m_unconditional = true;
            return;
        }
        for (AstVarScope* const schedulerp : schedulerIt->second) {
            if (std::find(gate.m_schedulers.begin(), gate.m_schedulers.end(), schedulerp)
                == gate.m_schedulers.end()) {
                gate.m_schedulers.push_back(schedulerp);
            }
        }
    };
    for (const AstSenItem* const senItemp : senItemps) {
        if (!senItemp) continue;
        std::vector<const AstNodeExpr*> sources;
        if (const AstFourstateExpr* const fourstatep = VN_CAST(senItemp->sensp(), FourstateExpr)) {
            sources.push_back(fourstatep->valuep());
            sources.push_back(fourstatep->xzp());
        } else {
            sources.push_back(senItemp->sensp());
        }
        for (const AstNodeExpr* const sourcep : sources) {
            mergeUpdateGate(sourcep, senItemp, senResults.m_preUpdateKeyBySource);
            mergeUpdateGate(sourcep, senItemp, senResults.m_postUpdateKeyBySource);
        }
    }

    // Add the SenExprBuilder init statements to the static initialization functino
    for (AstNodeStmt* const nodep : senResults.m_inits) initFuncp->addStmtsp(nodep);
    for (const auto& registration : eventRegistrations) {
        AstCMethodHard* const callp
            = new AstCMethodHard{flp, new AstVarRef{flp, registration.first, VAccess::WRITE},
                                 VCMethod::EVENT_ADD_FIRED_FLAG};
        callp->dtypeSetVoid();
        callp->addPinsp(new AstVarRef{flp, registration.second, VAccess::WRITE});
        initFuncp->addStmtsp(callp->makeStmt());
    }

    // Assemble the base trigger computation function
    AstVarScope* eventGenerationp = nullptr;
    AstIf* eventIfp = nullptr;
    const auto newEventGenerationExpr = [flp]() {
        return new AstCExpr{flp, AstCExpr::Pure{}, "vlSymsp->eventGeneration()", 64};
    };
    if (nEventTriggers) {
        eventGenerationp
            = scopep->createTemp("__V" + name + "EventGeneration", netlistp->findUInt64DType());
        eventGenerationp->varp()->isInternal(true);
        AstNodeExpr* const changedp = new AstNeq{
            flp, newEventGenerationExpr(), new AstVarRef{flp, eventGenerationp, VAccess::READ}};
        eventIfp = new AstIf{flp, changedp, eventTrigStmtsp};
        eventIfp->branchPred(VBranchPred::BP_UNLIKELY);
    }
    uint64_t gatedUpdates = 0;
    {
        AstCFunc* const fp = kit.m_compVecp;
        const auto addUpdates = [&](const std::vector<AstNodeStmt*>& updates,
                                    const std::vector<const AstNodeExpr*>& sources,
                                    const std::vector<AstVarScope*>& keys, bool post) {
            UASSERT(updates.size() == sources.size(), "Trigger update/source count mismatch");
            UASSERT(updates.size() == keys.size(), "Trigger update/key count mismatch");
            for (size_t i = 0; i < updates.size(); ++i) {
                AstNodeStmt* const updatep = updates[i];
                const AstNodeExpr* const sourcep = sources[i];
                const AstVarScope* const keyp = keys[i];
                SenseUpdate* recordp = nullptr;
                {
                    SenseUpdate update{updatep, {}, updatep, post};
                    if (collectSenseSources(sourcep, update.m_sources)) {
                        kit.m_senseUpdates.push_back(std::move(update));
                        recordp = &kit.m_senseUpdates.back();
                    }
                }
                const auto gateIt = keyp ? updateGates.find(keyp) : updateGates.end();
                if (gateIt == updateGates.end() || gateIt->second.m_unconditional
                    || gateIt->second.m_schedulers.empty()) {
                    fp->addStmtsp(updatep);
                    continue;
                }
                AstNodeExpr* activep = nullptr;
                for (AstVarScope* const schedulerp : gateIt->second.m_schedulers) {
                    AstCMethodHard* const emptyp = new AstCMethodHard{
                        sourcep->fileline(),
                        new AstVarRef{sourcep->fileline(), schedulerp, VAccess::READ},
                        VCMethod::SCHED_EMPTY};
                    emptyp->dtypeSetBit();
                    AstNodeExpr* const waitingp = new AstLogNot{sourcep->fileline(), emptyp};
                    activep = activep ? static_cast<AstNodeExpr*>(
                                            new AstLogOr{sourcep->fileline(), activep, waitingp})
                                      : waitingp;
                }
                UASSERT_OBJ(activep, sourcep, "Gated trigger update has no scheduler");
                AstIf* const gatep = new AstIf{sourcep->fileline(), activep, updatep};
                if (recordp) recordp->m_stmtp = gatep;
                fp->addStmtsp(gatep);
                ++gatedUpdates;
            }
        };
        // Profiling push
        if (v3Global.opt.profExec()) {
            fp->addStmtsp(AstCStmt::profExecSectionPush(flp, "trigBase " + name));
        }
        // Trigger computation
        addUpdates(senResults.m_preUpdates, senResults.m_preUpdateSources,
                   senResults.m_preUpdateKeys, false);
        fp->addStmtsp(trigStmtsp);
        if (registeredEventEvalStmtsp) fp->addStmtsp(registeredEventEvalStmtsp);
        const std::unordered_set<const AstNodeStmt*> destructiveUpdates{
            senResults.m_destructivePostUpdates.begin(),
            senResults.m_destructivePostUpdates.end()};
        for (size_t i = 0; i < senResults.m_postUpdates.size(); ++i) {
            AstNodeStmt* const updatep = senResults.m_postUpdates[i];
            if (senResults.m_staticEventClearUpdates.count(updatep)) {
                updatep->deleteTree();
                continue;
            }
            if (eventIfp && destructiveUpdates.count(updatep)) {
                eventIfp->addThensp(updatep);
            } else {
                std::vector<AstNodeStmt*> updates{updatep};
                std::vector<const AstNodeExpr*> sources{senResults.m_postUpdateSources[i]};
                std::vector<AstVarScope*> keys{senResults.m_postUpdateKeys[i]};
                addUpdates(updates, sources, keys, true);
            }
        }
        if (eventIfp) {
            eventIfp->addThensp(new AstAssign{flp,
                                              new AstVarRef{flp, eventGenerationp, VAccess::WRITE},
                                              newEventGenerationExpr()});
            fp->addStmtsp(eventIfp);
        }
        if (registeredEventClearStmtsp) fp->addStmtsp(registeredEventClearStmtsp);
        // Add the initialization time triggers
        if (initialTrigsp) {
            AstVarScope* const initVscp = scopep->createTemp("__V" + name + "DidInit", 1);
            AstIf* const ifp = new AstIf{flp, new AstNot{flp, rd(initVscp)}};
            fp->addStmtsp(ifp);
            ifp->branchPred(VBranchPred::BP_UNLIKELY);
            ifp->addThensp(util::setVar(initVscp, 1));
            ifp->addThensp(initialTrigsp);
        }
        // Profiling pop
        if (v3Global.opt.profExec()) {
            fp->addStmtsp(AstCStmt::profExecSectionPop(flp, "trigBase " + name));
        }
        // The caller splits this function after adding timing, DPI and virtual-interface triggers.
    };
    V3Stats::addStat("Scheduling, '" + name + "' timing-only updates gated", gatedUpdates);
    // If there are 'pre' triggers, compute them
    if (kit.m_nPreWords) {
        AstCFunc* const fp = kit.m_compExtp;
        // Add an argument to the function that takes the latched values
        AstVarScope* const latchedp
            = newArgument(fp, kit.m_trigVecDTypep, "latched", VDirection::CONSTREF);
        // Add loop counter variable - this can't be local because we call util::splitCheck
        AstVarScope* const nVscp = scopep->createTemp("__V" + name + "TrigPreLoopCounter", 32);
        nVscp->varp()->noReset(true);
        // Add a loop to compute the pre words
        AstLoop* const loopp = new AstLoop{flp};
        fp->addStmtsp(util::setVar(nVscp, 0));
        fp->addStmtsp(loopp);
        // Loop body
        AstNodeExpr* const offsetp = new AstConst{flp, kit.m_nVecWords};
        AstNodeExpr* const lIdxp = new AstAdd{flp, rd(nVscp), offsetp};
        AstNodeExpr* const lhsp = new AstArraySel{flp, wr(kit.m_vscp), lIdxp};
        AstNodeExpr* const aWordp = new AstArraySel{flp, rd(kit.m_vscp), rd(nVscp)};
        AstNodeExpr* const bWordp = new AstArraySel{flp, rd(latchedp), rd(nVscp)};
        AstNodeExpr* const rhsp = new AstAnd{flp, aWordp, new AstNot{flp, bWordp}};
        AstNodeExpr* const limp = new AstConst{flp, AstConst::WidthedValue{}, 32, nPreWords};
        loopp->addStmtsp(new AstAssign{flp, lhsp, rhsp});
        loopp->addStmtsp(util::incrementVar(nVscp));
        loopp->addStmtsp(new AstLoopTest{flp, loopp, new AstLt{flp, rd(nVscp), limp}});
        util::splitCheck(fp);
    }
    // Done with the trigger computation function, split as might be large

    SchedulerEmptyCacheVisitor::apply(kit.m_compVecp, initFuncp, name);

    // The debug code might leak signal names, so simply delete it when using --protect-ids
    if (v3Global.opt.protectIds()) kit.m_dumpp->stmtsp()->unlinkFrBackWithNext()->deleteTree();
    // Done with the trigger dump function, split as might be large
    util::splitCheck(kit.m_dumpp);

    return kit;
}

//  Find all CAwaits, clear SenTrees inside them, generate before-trigger functions (functions that
//  shall be called before awaiting for a VCMethod::SCHED_TRIGGER) and add thier calls before
//  proper CAwaits
class AwaitBeforeTrigVisitor final : public VNVisitor {
    using TriggersToSchedulers = std::map<size_t, std::map<size_t, std::vector<AstNodeExpr*>>>;
    static constexpr size_t SHARED_READY_THRESHOLD = 8;

    const VNUser1InUse m_user1InUse;

    /**
     * AstCAwait::user1()       ->  bool.           True if node has been visited
     * AstSenTree::user1p()     ->  AstCFunc*.      Function that has to be called before awaiting
     *                                              for CAwait pointing to this SenTree
     */

    // Netlist - needed for using util::makeSubFunction()
    AstNetlist* const m_netlistp;
    // Trigger kit - for accessing trigger vectors and mapping senItems to thier indexes
    const TriggerKit& m_trigKit;
    // Expression builder - for building expressions from SenItems
    SenExprBuilder& m_senExprBuilder;
    // Generator of unique names for before-trigger function
    V3UniqueNames m_beforeTriggerFuncUniqueName;

    // Vector containing every generated CFuncs and related SenTree
    std::vector<std::pair<AstCFunc*, AstSenTree*>> m_generatedFuncs;
    // Vector containing SenTrees and coresponding scheduler
    std::vector<std::pair<AstSenTree*, AstNodeExpr*>> m_senTreeToSched;
    // Every recorded ready call is paired with its matching accumulator bit update.
    std::vector<AstCMethodHard*> m_readyCalls;
    // Map containing vectors of SenItems that share the same prevValue variable
    std::unordered_map<VNRef<AstNode>, std::vector<AstSenItem*>> m_senExprToSenItem;

    // Returns node which is used for grouping SenItems in `m_senExprToSenItem`
    static AstNode* getSenHashNode(const AstSenItem* const nodep) {
        if (AstVarRef* const varRefp = VN_CAST(nodep->sensp(), VarRef)) return varRefp;
        return nodep->sensp();
    }

    // Populates `m_senExprToSenItem` with every group of SenItems that share the same prevValue
    // variable. Groups that contain only one type of an edge are omitted.
    void fillSenExprToSenItem() {
        for (auto senTreeSched : m_senTreeToSched) {
            AstSenTree* const senTreep = senTreeSched.first;

            for (AstSenItem* senItemp = senTreep->sensesp(); senItemp;
                 senItemp = VN_AS(senItemp->nextp(), SenItem)) {
                const VEdgeType edge = senItemp->edgeType();
                if (edge.anEdge() || edge == VEdgeType::ET_CHANGED
                    || edge == VEdgeType::ET_HYBRID) {
                    m_senExprToSenItem[*getSenHashNode(senItemp)].push_back(senItemp);
                }
            }
        }

        std::vector<VNRef<AstNode>> toRemove;
        for (const auto& senExprToSenTree : m_senExprToSenItem) {
            std::vector<AstSenItem*> senItemps = senExprToSenTree.second;
            toRemove.push_back(senExprToSenTree.first);
            for (size_t i = 1; i < senItemps.size(); ++i) {
                if (senItemps[i]->edgeType() != senItemps[i - 1]->edgeType()) {
                    toRemove.pop_back();
                    break;
                }
            }
        }
        for (const VNRef<AstNode> it : toRemove) m_senExprToSenItem.erase(it);
    }

    // Return all trigger indexes and the schedulers sensitive to them. Indices are split into
    // word index and the bit masking the trigger within that word.
    TriggersToSchedulers getTriggersToSchedulers() {
        TriggersToSchedulers triggersToSchedulers;
        // Scheduler expressions are cloned at different await sites, so pointer identity does
        // not identify the scheduler.  Compare their trees instead; otherwise a shared trigger
        // can emit many consecutive ready() calls for the same VlTriggerScheduler.
        std::map<size_t, std::map<size_t, std::unordered_set<VNRef<const AstNodeExpr>>>> seen;
        uint64_t duplicateSchedulers = 0;
        for (auto senTreeSched : m_senTreeToSched) {
            const AstSenTree* const senTreep = senTreeSched.first;
            AstNodeExpr* const shedp = senTreeSched.second;

            for (AstSenItem* senItemp = senTreep->sensesp(); senItemp;
                 senItemp = VN_AS(senItemp->nextp(), SenItem)) {
                const size_t idx = m_trigKit.senItem2TrigIdx(senItemp);
                const size_t word = idx / TriggerKit::WORD_SIZE;
                const size_t bit = size_t{1} << (idx % TriggerKit::WORD_SIZE);
                if (seen[word][bit].insert(*shedp).second) {
                    triggersToSchedulers[word][bit].push_back(shedp);
                } else {
                    ++duplicateSchedulers;
                }
            }
        }
        V3Stats::addStat("Scheduling, duplicate before-trigger schedulers removed",
                         duplicateSchedulers);
        return triggersToSchedulers;
    }

    // Returns a CCall to a before-trigger function for a given SenTree,
    // Constructs such a function if it doesn't exist yet
    AstCCall* getBeforeTriggerStmt(AstSenTree* const senTreep) {
        FileLine* const flp = senTreep->fileline();
        if (!senTreep->user1p()) {
            AstCFunc* const funcp = util::makeSubFunction(
                m_netlistp, m_beforeTriggerFuncUniqueName.get(senTreep), false);
            funcp->beforeTrigger(true);
            // Library waits must not expose the consuming design's root type in their
            // function declarations or calls. Keep trigger evaluation in the root, reached
            // through the shared symbol-table ABI.
            funcp->isSymsBridge(v3Global.opt.outputGroupsLibrary() > 0);
            senTreep->user1p(funcp);

            // This function can be called multiple times, and accesses model state, which
            // violates the assumption made in V3Life that there is no such function.
            funcp->noLife(true);

            AstVar* const argp = new AstVar{flp, VVarType::BLOCKTEMP, "__VeventDescription",
                                            senTreep->findBasicDType(VBasicDTypeKwd::CHARPTR)};
            argp->funcLocal(true);
            argp->direction(VDirection::INPUT);
            funcp->addArgsp(argp);
            // Scope is created in the constructor after iterate finishes

            m_generatedFuncs.emplace_back(funcp, senTreep);
        }
        AstCCall* const callp = new AstCCall{flp, VN_AS(senTreep->user1p(), CFunc)};
        callp->dtypeSetVoid();
        return callp;
    }

    void visit(AstCAwait* const nodep) override {
        if (nodep->user1SetOnce()) return;

        // Check whether it is a CAwait for a VCMethod::SCHED_TRIGGER
        if (const AstCMethodHard* const cMethodHardp = VN_CAST(nodep->exprp(), CMethodHard)) {
            if (cMethodHardp->method() == VCMethod::SCHED_TRIGGER) {
                AstCCall* const beforeTrigp = getBeforeTriggerStmt(nodep->sentreep());

                // Add eventDescription argument value to a CCall - it is used for --runtime-debug
                AstNode* const pinp = cMethodHardp->pinsp()->nextp()->nextp();
                UASSERT_OBJ(pinp, cMethodHardp, "No event description");
                beforeTrigp->addArgsp(VN_AS(pinp, NodeExpr)->cloneTree(false));

                // Call the before-trigger function before the CAwait
                nodep->addHereThisAsNext(beforeTrigp->makeStmt());
                m_senTreeToSched.emplace_back(nodep->sentreep(), cMethodHardp->fromp());
            }
        }
        nodep->clearSentreep();  // Clear as these sentrees will get deleted later
        iterate(nodep);
    }

    void visit(AstNode* const nodep) override { iterateChildren(nodep); }

public:
    AwaitBeforeTrigVisitor(AstNetlist* netlistp, SenExprBuilder& senExprBuilder,
                           const TriggerKit& trigKit)
        : m_netlistp{netlistp}
        , m_trigKit{trigKit}
        , m_senExprBuilder{senExprBuilder}
        , m_beforeTriggerFuncUniqueName{"__VbeforeTrig"} {
        iterate(netlistp);

        fillSenExprToSenItem();

        const TriggersToSchedulers triggersToSchedulers = getTriggersToSchedulers();
        std::map<size_t, std::map<size_t, AstCFunc*>> sharedReadyFuncs;
        uint64_t sharedReadyCalls = 0;
        uint64_t sharedReadyFunctions = 0;
        for (const auto& triggersToTrees : triggersToSchedulers) {
            const size_t word = triggersToTrees.first;
            for (const auto& bitsToTrees : triggersToTrees.second) {
                const size_t bit = bitsToTrees.first;
                const auto& schedulers = bitsToTrees.second;
                if (schedulers.size() <= SHARED_READY_THRESHOLD) continue;

                FileLine* const flp = schedulers.front()->fileline();
                AstCFunc* const funcp = util::makeSubFunction(
                    m_netlistp, "__VbeforeTrigReady__" + cvtToStr(word) + "__" + cvtToStr(bit),
                    false);
                funcp->isSymsBridge(v3Global.opt.outputGroupsLibrary() > 0);
                AstVarScope* const argVscp
                    = newArgument(funcp, m_netlistp->findBasicDType(VBasicDTypeKwd::CHARPTR),
                                  "__VeventDescription", VDirection::INPUT);
                for (AstNodeExpr* const schedp : schedulers) {
                    AstCMethodHard* const callp
                        = new AstCMethodHard{flp, schedp->cloneTree(false), VCMethod::SCHED_READY};
                    callp->dtypeSetVoid();
                    m_readyCalls.push_back(callp);
                    callp->addPinsp(new AstVarRef{flp, argVscp, VAccess::READ});
                    funcp->addStmtsp(callp->makeStmt());
                }
                util::splitCheck(funcp);
                sharedReadyFuncs[word][bit] = funcp;
                sharedReadyCalls += schedulers.size();
                ++sharedReadyFunctions;
            }
        }

        std::set<size_t> usedTriggers;
        uint64_t duplicatedReadyCalls = 0;
        // In each of before-trigger functions check if anything was triggered and mark as ready
        // triggered schedulers
        for (const auto& funcToUsedTriggers : m_generatedFuncs) {
            AstCFunc* const funcp = funcToUsedTriggers.first;
            FileLine* const flp = funcp->fileline();
            std::map<size_t, AstVarScope*> triggerVscps;

            // Generate trigger evaluation
            {
                AstSenTree* const senTreep = funcToUsedTriggers.second;
                std::map<size_t, AstNodeExpr*> triggerExprs;
                const auto emplaceAt
                    = [&triggerExprs, &usedTriggers](AstNodeExpr* const exprp, const size_t pos) {
                          const auto it = triggerExprs.find(pos);
                          if (it != triggerExprs.end()) {
                              it->second->deleteTree();
                              it->second = exprp;
                          } else {
                              triggerExprs.emplace(pos, exprp);
                              usedTriggers.insert(pos);
                          }
                      };

                // Find all trigger indexes of SenItems inside `senTreep`
                // and add them to `trigps` and `usedTriggers`
                for (const AstSenItem* itemp = senTreep->sensesp(); itemp;
                     itemp = VN_AS(itemp->nextp(), SenItem)) {
                    const size_t idx = m_trigKit.senItem2TrigIdx(itemp);
                    emplaceAt(m_senExprBuilder.build(itemp).first, idx);
                    auto iter = m_senExprToSenItem.find(*getSenHashNode(itemp));
                    if (iter != m_senExprToSenItem.end()) {
                        for (AstSenItem* const additionalItemp : iter->second) {
                            const size_t idx = m_trigKit.senItem2TrigIdx(additionalItemp);
                            emplaceAt(m_senExprBuilder.build(additionalItemp).first, idx);
                        }
                    }
                }

                // Fill the function with neccessary statements
                const SenExprBuilder::Results results
                    = m_senExprBuilder.getResultsAndClearUpdates();
                for (AstNodeStmt* const stmtsp : results.m_inits) funcp->addStmtsp(stmtsp);
                for (AstNodeStmt* const stmtsp : results.m_preUpdates) funcp->addStmtsp(stmtsp);
                for (const auto& idxExpr : triggerExprs) {
                    AstVarScope* const triggerVscp = newLocal(
                        funcp, m_netlistp->findBitDType(), "__Vtrigger" + cvtToStr(idxExpr.first));
                    triggerVscps.emplace(idxExpr.first, triggerVscp);
                    funcp->addStmtsp(new AstAssign{
                        flp, new AstVarRef{flp, triggerVscp, VAccess::WRITE}, idxExpr.second});
                }
                for (AstNodeStmt* const stmtsp : results.m_postUpdates) funcp->addStmtsp(stmtsp);
            }

            // Helper returning expression getting array index `idx` from `scocep` with access
            // `access`
            const auto getIdx = [flp](AstVarScope* const scocep, VAccess access, size_t idx) {
                return new AstArraySel{flp, new AstVarRef{flp, scocep, access},
                                       new AstConst{flp, AstConst::Unsized64{}, idx}};
            };

            // Get eventDescription argument
            AstVarScope* const argpVscp = new AstVarScope{flp, funcp->scopep(), funcp->argsp()};
            funcp->scopep()->addVarsp(argpVscp);

            // Mark as ready triggered schedulers
            for (const size_t idx : usedTriggers) {
                const size_t word = idx / TriggerKit::WORD_SIZE;
                const size_t bit = size_t{1} << (idx % TriggerKit::WORD_SIZE);
                const auto& schedulers = triggersToSchedulers.at(word).at(bit);

                AstIf* const ifp
                    = new AstIf{flp, new AstVarRef{flp, triggerVscps.at(idx), VAccess::READ}};

                AstCFunc* sharedFuncp = nullptr;
                const auto sharedWordIt = sharedReadyFuncs.find(word);
                if (sharedWordIt != sharedReadyFuncs.end()) {
                    const auto sharedBitIt = sharedWordIt->second.find(bit);
                    if (sharedBitIt != sharedWordIt->second.end()) {
                        sharedFuncp = sharedBitIt->second;
                    }
                }
                if (sharedFuncp) {
                    AstCCall* const callp = new AstCCall{flp, sharedFuncp};
                    callp->dtypeSetVoid();
                    callp->addArgsp(new AstVarRef{flp, argpVscp, VAccess::READ});
                    ifp->addThensp(callp->makeStmt());
                    duplicatedReadyCalls += schedulers.size();
                } else {
                    for (AstNodeExpr* const schedp : schedulers) {
                        AstCMethodHard* const callp = new AstCMethodHard{
                            flp, schedp->cloneTree(false), VCMethod::SCHED_READY};
                        callp->dtypeSetVoid();
                        m_readyCalls.push_back(callp);
                        callp->addPinsp(new AstVarRef{flp, argpVscp, VAccess::READ});
                        ifp->addThensp(callp->makeStmt());
                    }
                }
                AstVarScope* const vscAccp = m_trigKit.vscAccp();
                ifp->addThensp(
                    new AstAssign{flp, getIdx(vscAccp, VAccess::WRITE, word),
                                  new AstOr{flp, getIdx(vscAccp, VAccess::READ, word),
                                            new AstConst{flp, AstConst::Unsized64{}, bit}}});
                funcp->addStmtsp(ifp);
            }
            usedTriggers.clear();
        }
        V3Stats::addStat("Scheduling, before-trigger shared ready functions",
                         sharedReadyFunctions);
        V3Stats::addStat("Scheduling, before-trigger shared ready calls", sharedReadyCalls);
        V3Stats::addStat(
            "Scheduling, before-trigger duplicate ready calls avoided",
            duplicatedReadyCalls > sharedReadyCalls ? duplicatedReadyCalls - sharedReadyCalls : 0);
    }
    ~AwaitBeforeTrigVisitor() override = default;
    std::vector<AstCMethodHard*> takeReadyCalls() { return std::move(m_readyCalls); }
};

std::vector<AstCMethodHard*> beforeTrigVisitor(AstNetlist* netlistp,
                                               SenExprBuilder& senExprBuilder,
                                               const TriggerKit& trigKit) {
    AwaitBeforeTrigVisitor visitor{netlistp, senExprBuilder, trigKit};
    return visitor.takeReadyCalls();
}

}  // namespace V3Sched
