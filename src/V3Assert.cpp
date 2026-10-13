// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
// DESCRIPTION: Verilator: Collect and print statistics
//
// Code available from: https://verilator.org
//
//*************************************************************************
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3
// or the Perl Artistic License Version 2.0.
// SPDX-FileCopyrightText: 2005-2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0
//
//*************************************************************************

#include "V3PchAstNoMT.h"  // VL_MT_DISABLED_CODE_UNIT

#include "V3Assert.h"

#include "V3AstUserAllocator.h"
#include "V3Const.h"
#include "V3File.h"
#include "V3Stats.h"
#include "V3Task.h"
#include "V3UniqueNames.h"

VL_DEFINE_DEBUG_FUNCTIONS;

namespace {

static bool hasFourStateSource(const AstNodeExpr* exprp) {
    return exprp->exists([](const AstNodeExpr* itemp) {
        if (itemp->dtypep() && itemp->dtypep()->isFourstate()) return true;
        const AstConst* const constp = VN_CAST(itemp, Const);
        return constp && constp->num().isFourState();
    });
}

static AstNodeExpr* newFourStateAssertionTruth(AstNodeExpr* exprp) {
    FileLine* const flp = exprp->fileline();
    const bool syntheticReduction = exprp->width() != 1;
    AstNodeExpr* const truthp
        = syntheticReduction ? static_cast<AstNodeExpr*>(new AstRedOr{flp, exprp}) : exprp;
    // Reduction and logical operators traditionally have a two-state result dtype in the
    // compiler, even when an X/Z input can make their SystemVerilog result unknown.  Mark this
    // assertion-truth value as four-state so V3Unknown derives its exact mask before case
    // comparing it with one.  Operators with an intrinsically known result (for example === or
    // $isunknown) have explicit zero-mask transfer rules and remain known after lowering.
    const bool truthOperatorCanPropagateUnknown = syntheticReduction || VN_IS(truthp, RedAnd)
                                                  || VN_IS(truthp, RedOr) || VN_IS(truthp, RedXor)
                                                  || VN_IS(truthp, LogAnd) || VN_IS(truthp, LogOr)
                                                  || VN_IS(truthp, LogNot) || VN_IS(truthp, Cond);
    if (truthOperatorCanPropagateUnknown && hasFourStateSource(truthp)) {
        truthp->dtypeSetLogicSized(1, VSigning::UNSIGNED);
    }
    return new AstEqCase{flp, truthp, new AstConst{flp, AstConst::BitTrue{}}};
}

// Normalize four-state values only when they are complete Boolean items of a property or
// sequence. Do not descend into ordinary data expressions: X/Z used by case equality, wildcard
// equality, or another operator must remain data until that operator is evaluated. This runs
// after named property/sequence expansion so a template call is never mistaken for a Boolean
// leaf and wrapped in an expression that prevents the assertion passes from recognizing it.
class FourStateSvaTruthVisitor final : public VNVisitor {
    void normalize(AstNodeExpr* exprp) {
        // AstSExpr is temporal sequence structure and AstPExpr is an already lowered assertion
        // coroutine; neither is a Boolean leaf.  AstSExpr's Boolean operands are normalized by
        // visit(AstSExpr), while wrapping an AstPExpr hides it from assertBody(), which must
        // extract and launch the process.
        if (VN_IS(exprp, Implication) || VN_IS(exprp, SExpr) || VN_IS(exprp, PExpr)
            || exprp->isMultiCycleSva()) {
            return;
        }
        // A match item is sequence structure, not a Boolean leaf. Only its result expression
        // has assertion truth semantics; wrapping the AstExprStmt itself hides the ordered
        // side effects from the dynamic-attempt classifier.
        if (AstExprStmt* const exprStmtp = VN_CAST(exprp, ExprStmt)) {
            normalize(exprStmtp->resultp());
            return;
        }
        if (const AstNodeFTaskRef* const refp = VN_CAST(exprp, NodeFTaskRef)) {
            if (VN_IS(refp->taskp(), Property) || VN_IS(refp->taskp(), Sequence)) return;
        }
        if (const AstConst* const constp = VN_CAST(exprp, Const)) {
            if (!constp->num().isFourState()) return;
            AstConst* const falsep = new AstConst{exprp->fileline(), AstConst::BitFalse{}};
            exprp->replaceWith(falsep);
            VL_DO_DANGLING(pushDeletep(exprp), exprp);
            return;
        }
        VNRelinker relinker;
        exprp->unlinkFrBack(&relinker);
        relinker.relink(newFourStateAssertionTruth(exprp));
    }

    void visit(AstPropSpec* nodep) override {
        if (AstNodeExpr* const exprp = VN_CAST(nodep->propp(), NodeExpr)) normalize(exprp);
        if (nodep->disablep()) normalize(nodep->disablep());
        iterateChildren(nodep);
    }
    void visitImmediate(AstNodeCoverOrAssert* nodep) {
        if (nodep->immediate()) {
            if (AstNodeExpr* const exprp = VN_CAST(nodep->propp(), NodeExpr)) normalize(exprp);
        }
        iterateChildren(nodep);
    }
    void visit(AstAssert* nodep) override { visitImmediate(nodep); }
    void visit(AstAssertIntrinsic* nodep) override { visitImmediate(nodep); }
    void visit(AstCover* nodep) override { visitImmediate(nodep); }
    void visit(AstImplication* nodep) override {
        normalize(nodep->lhsp());
        normalize(nodep->rhsp());
        iterateChildren(nodep);
    }
    void visit(AstSExpr* nodep) override {
        if (nodep->preExprp()) normalize(nodep->preExprp());
        normalize(nodep->exprp());
        iterateChildren(nodep);
    }
    void visit(AstNode* nodep) override { iterateChildren(nodep); }

public:
    explicit FourStateSvaTruthVisitor(AstNode* nodep) { iterate(nodep); }
};

class DefaultDisableLocalVisitor final : public VNVisitor {
    // STATE
    AstNode* m_scopep = nullptr;

    // VISITORS
    void visit(AstNodeModule* nodep) override {
        VL_RESTORER(m_scopep);
        m_scopep = nodep;
        nodep->defaultDisablep(nullptr);
        iterateChildren(nodep);
    }
    void visit(AstGenBlock* nodep) override {
        VL_RESTORER(m_scopep);
        m_scopep = nodep;
        nodep->defaultDisablep(nullptr);
        iterateChildren(nodep);
    }
    void visit(AstDefaultDisable* nodep) override {
        UASSERT_OBJ(nodep, m_scopep,
                    "default disable iff must be inside a module or generate block");
        AstDefaultDisable* defaultp = nullptr;
        if (const AstNodeModule* const modp = VN_CAST(m_scopep, NodeModule)) {
            defaultp = modp->defaultDisablep();
        } else {
            defaultp = VN_AS(m_scopep, GenBlock)->defaultDisablep();
        }
        if (VL_UNLIKELY(defaultp)) {
            nodep->v3error("Only one 'default disable iff' allowed per "
                           << (VN_IS(m_scopep, NodeModule) ? "module" : "generate block")
                           << " (IEEE 1800-2023 16.15)");
        } else if (AstNodeModule* const modp = VN_CAST(m_scopep, NodeModule)) {
            modp->defaultDisablep(nodep);
        } else {
            VN_AS(m_scopep, GenBlock)->defaultDisablep(nodep);
        }
    }
    void visit(AstNode* nodep) override { iterateChildren(nodep); }

public:
    explicit DefaultDisableLocalVisitor(AstNetlist* nodep) { iterate(nodep); }
};

class DefaultDisablePropagateVisitor final : public VNVisitor {
    // STATE
    AstDefaultDisable* m_defaultDisablep = nullptr;

    // VISITORS
    void visit(AstNodeModule* nodep) override {
        VL_RESTORER(m_defaultDisablep);
        m_defaultDisablep = nodep->defaultDisablep();
        iterateChildren(nodep);
    }
    void visit(AstGenBlock* nodep) override {
        VL_RESTORER(m_defaultDisablep);
        if (!nodep->defaultDisablep()) nodep->defaultDisablep(m_defaultDisablep);
        m_defaultDisablep = nodep->defaultDisablep();
        iterateChildren(nodep);
    }
    void visit(AstNode* nodep) override { iterateChildren(nodep); }

public:
    explicit DefaultDisablePropagateVisitor(AstNetlist* nodep) { iterate(nodep); }
};

// Lower a sequence used as an event control ('@seq', IEEE 1800-2023 9.4.2.4) into a
// synthesized event fired by an internal 'cover sequence' on each end-of-match
class SeqEventLowerVisitor final : public VNVisitor {
    // STATE
    AstNodeModule* m_modp = nullptr;  // Current module
    AstClocking* m_defaultClockingp = nullptr;  // Current module's default clocking block
    AstSClocked* m_clockedp = nullptr;  // Enclosing clocked sequence expression
    AstPropSpec* m_propSpecp = nullptr;  // Enclosing property specification
    AstNodeFTask* m_ftaskp = nullptr;  // Enclosing function or task
    bool m_inSampledValueFunction = false;  // Under $sampled, $past, $rose, etc.
    V3UniqueNames m_names{"__VseqEvent"};  // Synthesized event names
    std::vector<AstVar*>* m_dynamicWaitEventsp = nullptr;  // Events in the current wait condition

    void lowerDynamicWait(AstWait* nodep, const std::vector<AstVar*>& eventps) {
        UASSERT_OBJ(!eventps.empty(), nodep, "Dynamic endpoint wait without an event");
        FileLine* const flp = nodep->fileline();
        AstNodeExpr* const oldCondp = nodep->condp()->unlinkFrBack();
        AstNode* const bodyp = nodep->stmtsp() ? nodep->stmtsp()->unlinkFrBackWithNext() : nullptr;
        AstSenTree* const sentreep = new AstSenTree{flp, nullptr};
        for (AstVar* const eventp : eventps) {
            sentreep->addSensesp(new AstSenItem{flp, VEdgeType::ET_EVENT,
                                                new AstVarRef{flp, eventp, VAccess::READ}});
        }
        AstLoop* const loopp = new AstLoop{flp};
        loopp->addStmtsp(new AstLoopTest{flp, loopp, new AstLogNot{flp, oldCondp}});
        loopp->addStmtsp(new AstEventControl{flp, sentreep, nullptr});
        AstBegin* const replacementp = new AstBegin{flp, "", loopp, true};
        replacementp->addStmtsp(bodyp);
        nodep->replaceWith(replacementp);
        VL_DO_DANGLING(pushDeletep(nodep), nodep);
    }

    AstVar* makeSequenceEvent(AstNode* ownerp, AstFuncRef* funcrefp, bool endpointMethod,
                              bool allowDynamicMonitor = false) {
        FileLine* const flp = ownerp->fileline();
        AstSequence* const seqp = VN_AS(funcrefp->taskp(), Sequence);
        v3Global.setHasEvents();
        const auto newStaticEvent = [&]() {
            AstVar* const eventp = new AstVar{flp, VVarType::MODULETEMP, m_names.get(ownerp),
                                              m_modp->findBasicDType(VBasicDTypeKwd::EVENT)};
            eventp->lifetime(VLifetime::STATIC_EXPLICIT);
            m_modp->addStmtsp(eventp);
            return eventp;
        };
        if (endpointMethod) {
            const AstVar* badLocalp = nullptr;
            for (const AstNode* stmtp = seqp->stmtsp(); stmtp; stmtp = stmtp->nextp()) {
                const AstVar* const varp = VN_CAST(stmtp, Var);
                if (varp && varp->svaLocalFormal()
                    && (varp->direction() == VDirection::INPUT
                        || varp->direction() == VDirection::INOUT)) {
                    badLocalp = varp;
                    break;
                }
            }
            if (badLocalp) {
                AstVar* const eventp = newStaticEvent();
                ownerp->v3error("Sequence endpoint method cannot be applied to an instance with"
                                " an input or inout local variable formal argument"
                                " (IEEE 1800-2023 16.8.2)");
                seqp->isReferenced(false);
                VL_DO_DANGLING(pushDeletep(funcrefp), funcrefp);
                return eventp;
            }
        }
        const bool automaticActual = funcrefp->exists([](const AstNodeVarRef* refp) {
            return refp->varp() && refp->varp()->lifetime().isAutomatic();
        });
        if (automaticActual && endpointMethod && allowDynamicMonitor && VN_IS(m_ftaskp, Task)) {
            // A sequence endpoint method in an automatic task is a per-execution monitor, not a
            // module-static monitor.  Keep its event and one-shot registration flag in the task
            // frame.  The procedural cover below is subsequently lowered into a detached
            // assertion process, so V3Fork captures both the actual arguments and this event for
            // as long as the sequence attempt remains alive after the task suspends or returns.
            AstVar* const eventp = new AstVar{flp, VVarType::BLOCKTEMP, m_names.get(ownerp),
                                              m_modp->findBasicDType(VBasicDTypeKwd::EVENT)};
            eventp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
            eventp->funcLocal(true);
            AstVar* const stopp = new AstVar{flp, VVarType::BLOCKTEMP, m_names.get(ownerp),
                                             m_modp->findBitDType()};
            stopp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
            stopp->funcLocal(true);
            AstInitialAutomaticStmt* const stopInitp = new AstInitialAutomaticStmt{
                flp, new AstAssign{flp, new AstVarRef{flp, stopp, VAccess::WRITE},
                                   new AstConst{flp, AstConst::BitFalse{}}}};
            eventp->addNextHere(stopp);
            stopp->addNextHere(stopInitp);
            UASSERT_OBJ(m_ftaskp->stmtsp(), ownerp, "Automatic sequence actual without task body");
            m_ftaskp->stmtsp()->addHereThisAsNext(eventp);

            AstFireEvent* const firep
                = new AstFireEvent{flp, new AstVarRef{flp, eventp, VAccess::WRITE}, false};
            AstPropSpec* const specp = new AstPropSpec{flp, nullptr, nullptr, funcrefp};
            specp->dtypeFrom(funcrefp);
            AstCover* const coverp = new AstCover{flp, specp, firep, VAssertType::CONCURRENT};
            coverp->isCoverSeq(true);
            coverp->isSeqEvent(true);

            AstSClocked* leadingClockp = nullptr;
            for (AstNode* stmtp = seqp->stmtsp(); stmtp; stmtp = stmtp->nextp()) {
                if (AstNodeExpr* const exprp = VN_CAST(stmtp, NodeExpr)) {
                    leadingClockp = VN_CAST(exprp, SClocked);
                    break;
                }
            }
            AstSenItem* const monitorClockp
                = leadingClockp ? leadingClockp->sensesp()
                                : (m_defaultClockingp ? m_defaultClockingp->sensesp() : nullptr);
            UASSERT_OBJ(monitorClockp, ownerp,
                        "Automatic sequence endpoint monitor without a leading clock");

            // A sequence endpoint method denotes a continuously evaluated sequence instance.
            // A single procedural cover would start only one assertion attempt, so keep a
            // detached per-call monitor that registers one new attempt per source-clock tick.
            // Register before waiting for the tick: the first attempt then starts at the first
            // source edge after execution reaches the endpoint-method statement.
            AstLoop* const monitorLoopp = new AstLoop{flp};
            monitorLoopp->addStmtsp(new AstLoopTest{
                flp, monitorLoopp, new AstLogNot{flp, new AstVarRef{flp, stopp, VAccess::READ}}});
            monitorLoopp->addStmtsp(coverp);
            monitorLoopp->addStmtsp(new AstEventControl{
                flp, new AstSenTree{flp, monitorClockp->cloneTree(false)}, nullptr});
            AstFork* const monitorForkp = new AstFork{flp, VJoinType::JOIN_NONE};
            monitorForkp->addForksp(new AstBegin{flp, "", monitorLoopp, false});

            // Register once when execution reaches the statement containing the method.  In
            // particular, keep the registration outside a wait condition: the condition may be
            // reevaluated many times, but it denotes one endpoint monitor for this task call.
            AstNodeStmt* statementp = nullptr;
            for (AstNode* parentp = ownerp->backp(); parentp && parentp != m_ftaskp;
                 parentp = parentp->backp()) {
                if ((statementp = VN_CAST(parentp, NodeStmt))) break;
            }
            UASSERT_OBJ(statementp, ownerp,
                        "Automatic sequence endpoint method outside a procedural statement");
            VNRelinker relinker;
            statementp->unlinkFrBack(&relinker);
            AstBegin* const wrapperp = new AstBegin{flp, "", monitorForkp, true};
            wrapperp->addStmtsp(statementp);
            wrapperp->addStmtsp(new AstAssign{flp, new AstVarRef{flp, stopp, VAccess::WRITE},
                                              new AstConst{flp, AstConst::BitTrue{}}});
            relinker.relink(wrapperp);
            return eventp;
        }

        AstVar* const eventp = newStaticEvent();
        if (automaticActual) {
            if (endpointMethod) {
                ownerp->v3warn(E_UNSUPPORTED,
                               "Unsupported: automatic arguments to a sequence endpoint monitor"
                               " (IEEE 1800-2023 16.13.6)");
            } else {
                ownerp->v3error("Arguments to a sequence used as an event control must be"
                                " static (IEEE 1800-2023 9.4.2.4)");
            }
            seqp->isReferenced(false);
            VL_DO_DANGLING(pushDeletep(funcrefp), funcrefp);
            return eventp;
        }
        AstFireEvent* const firep
            = new AstFireEvent{flp, new AstVarRef{flp, eventp, VAccess::WRITE}, false};
        AstPropSpec* const specp = new AstPropSpec{flp, nullptr, nullptr, funcrefp};
        specp->dtypeFrom(funcrefp);
        AstCover* const coverp = new AstCover{flp, specp, firep, VAssertType::CONCURRENT};
        coverp->isCoverSeq(true);
        coverp->isSeqEvent(true);
        m_modp->addStmtsp(coverp);
        return eventp;
    }

    AstNodeExpr* makeSequenceMatched(AstMethodCall* nodep, AstFuncRef* funcrefp,
                                     AstVar*& dynamicEventp) {
        FileLine* const flp = nodep->fileline();
        AstSenItem* const destinationSensesp
            = m_clockedp ? m_clockedp->sensesp()
                         : (m_propSpecp && m_propSpecp->sensesp()
                                ? m_propSpecp->sensesp()
                                : (m_defaultClockingp ? m_defaultClockingp->sensesp() : nullptr));
        if (!destinationSensesp) {
            nodep->v3error("Sequence method 'matched' is only legal in a clocked sequence"
                           " expression (IEEE 1800-2023 16.13.5)");
            VN_AS(funcrefp->taskp(), Sequence)->isReferenced(false);
            VL_DO_DANGLING(pushDeletep(funcrefp), funcrefp);
            return new AstConst{flp, AstConst::BitFalse{}};
        }

        // A source endpoint is published in Reactive, after every destination sequence has
        // sampled in Observed.  The first subsequent destination clock consumes it in Observed.
        // This ordering is important when the source endpoint and destination clock occur in
        // the same time slot: that clock is not "subsequent" and must not see the match.
        AstVar* const sourceEventp = makeSequenceEvent(nodep, funcrefp, true, true);
        if (sourceEventp->lifetime().isAutomatic()) {
            AstVar* const eventp = new AstVar{flp, VVarType::BLOCKTEMP, m_names.get(nodep),
                                              m_modp->findBasicDType(VBasicDTypeKwd::EVENT)};
            eventp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
            eventp->funcLocal(true);
            AstVar* const pendingp
                = new AstVar{flp, VVarType::BLOCKTEMP, m_names.get(nodep), m_modp->findBitDType()};
            pendingp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
            pendingp->funcLocal(true);
            AstVar* const stopp
                = new AstVar{flp, VVarType::BLOCKTEMP, m_names.get(nodep), m_modp->findBitDType()};
            stopp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
            stopp->funcLocal(true);
            AstInitialAutomaticStmt* const pendingInitp = new AstInitialAutomaticStmt{
                flp, new AstAssign{flp, new AstVarRef{flp, pendingp, VAccess::WRITE},
                                   new AstConst{flp, AstConst::BitFalse{}}}};
            AstInitialAutomaticStmt* const stopInitp = new AstInitialAutomaticStmt{
                flp, new AstAssign{flp, new AstVarRef{flp, stopp, VAccess::WRITE},
                                   new AstConst{flp, AstConst::BitFalse{}}}};
            eventp->addNextHere(pendingp);
            pendingp->addNextHere(stopp);
            stopp->addNextHere(pendingInitp);
            pendingInitp->addNextHere(stopInitp);
            UASSERT_OBJ(m_ftaskp && m_ftaskp->stmtsp(), nodep,
                        "Automatic matched monitor without task body");
            m_ftaskp->stmtsp()->addHereThisAsNext(eventp);

            AstLoop* const sourceLoopp = new AstLoop{flp};
            sourceLoopp->addStmtsp(new AstLoopTest{
                flp, sourceLoopp, new AstLogNot{flp, new AstVarRef{flp, stopp, VAccess::READ}}});
            sourceLoopp->addStmtsp(new AstEventControl{
                flp,
                new AstSenTree{flp,
                               new AstSenItem{flp, VEdgeType::ET_EVENT,
                                              new AstVarRef{flp, sourceEventp, VAccess::READ}}},
                nullptr});
            sourceLoopp->addStmtsp(
                new AstIf{flp, new AstLogNot{flp, new AstVarRef{flp, stopp, VAccess::READ}},
                          new AstAssign{flp, new AstVarRef{flp, pendingp, VAccess::WRITE},
                                        new AstConst{flp, AstConst::BitTrue{}}}});

            AstLoop* const destinationLoopp = new AstLoop{flp};
            destinationLoopp->addStmtsp(
                new AstLoopTest{flp, destinationLoopp,
                                new AstLogNot{flp, new AstVarRef{flp, stopp, VAccess::READ}}});
            destinationLoopp->addStmtsp(new AstEventControl{
                flp, new AstSenTree{flp, destinationSensesp->cloneTree(false)}, nullptr});
            AstBegin* const matchedp = new AstBegin{flp, "", nullptr, true};
            matchedp->addStmtsp(
                new AstFireEvent{flp, new AstVarRef{flp, eventp, VAccess::WRITE}, false});
            matchedp->addStmtsp(new AstAssign{flp, new AstVarRef{flp, pendingp, VAccess::WRITE},
                                              new AstConst{flp, AstConst::BitFalse{}}});
            destinationLoopp->addStmtsp(
                new AstIf{flp, new AstVarRef{flp, pendingp, VAccess::READ}, matchedp});

            AstFork* const monitorForkp = new AstFork{flp, VJoinType::JOIN_NONE};
            monitorForkp->addForksp(new AstBegin{flp, "", sourceLoopp, false});
            monitorForkp->addForksp(new AstBegin{flp, "", destinationLoopp, false});
            AstNodeStmt* statementp = nullptr;
            for (AstNode* parentp = nodep->backp(); parentp && parentp != m_ftaskp;
                 parentp = parentp->backp()) {
                if ((statementp = VN_CAST(parentp, NodeStmt))) break;
            }
            UASSERT_OBJ(statementp, nodep,
                        "Automatic sequence matched method outside a procedural statement");
            VNRelinker relinker;
            statementp->unlinkFrBack(&relinker);
            AstBegin* const wrapperp = new AstBegin{flp, "", monitorForkp, true};
            wrapperp->addStmtsp(statementp);
            wrapperp->addStmtsp(new AstAssign{flp, new AstVarRef{flp, stopp, VAccess::WRITE},
                                              new AstConst{flp, AstConst::BitTrue{}}});
            relinker.relink(wrapperp);

            dynamicEventp = eventp;
            AstCMethodHard* const triggeredp = new AstCMethodHard{
                flp, new AstVarRef{flp, eventp, VAccess::READ}, VCMethod::EVENT_IS_TRIGGERED};
            triggeredp->dtypeSetBit();
            return triggeredp;
        }
        AstVar* const pendingp
            = new AstVar{flp, VVarType::MODULETEMP, m_names.get(nodep), m_modp->findBitDType()};
        pendingp->lifetime(VLifetime::STATIC_EXPLICIT);
        m_modp->addStmtsp(pendingp);

        AstSenTree* const sourceSenp
            = new AstSenTree{flp, new AstSenItem{flp, VEdgeType::ET_CHANGED,
                                                 new AstVarRef{flp, sourceEventp, VAccess::READ}}};
        AstAssign* const publishp
            = new AstAssign{flp, new AstVarRef{flp, pendingp, VAccess::WRITE},
                            new AstConst{flp, AstConst::BitTrue{}}};
        m_modp->addStmtsp(new AstAlwaysReactive{flp, sourceSenp, publishp});

        AstSenTree* const destinationSenp
            = new AstSenTree{flp, destinationSensesp->cloneTree(false)};
        AstAssign* const consumep
            = new AstAssign{flp, new AstVarRef{flp, pendingp, VAccess::WRITE},
                            new AstConst{flp, AstConst::BitFalse{}}};
        m_modp->addStmtsp(new AstAlwaysObserved{flp, destinationSenp, consumep});
        return new AstVarRef{flp, pendingp, VAccess::READ};
    }

    // VISITORS
    void visit(AstNodeModule* nodep) override {
        VL_RESTORER(m_modp);
        VL_RESTORER(m_defaultClockingp);
        m_modp = nodep;
        m_defaultClockingp = nullptr;
        iterateChildren(nodep);
    }
    void visit(AstClocking* nodep) override {
        if (nodep->isDefault() && !m_defaultClockingp) m_defaultClockingp = nodep;
        iterateChildren(nodep);
    }
    void visit(AstNodeFTask* nodep) override {
        VL_RESTORER(m_ftaskp);
        m_ftaskp = nodep;
        iterateChildren(nodep);
    }
    void visit(AstSClocked* nodep) override {
        VL_RESTORER(m_clockedp);
        m_clockedp = nodep;
        iterateChildren(nodep);
    }
    void visit(AstPropSpec* nodep) override {
        VL_RESTORER(m_propSpecp);
        m_propSpecp = nodep;
        iterateChildren(nodep);
    }
    template <typename T_Node>
    void visitSampledValueFunction(T_Node* nodep) {
        VL_RESTORER(m_inSampledValueFunction);
        m_inSampledValueFunction = true;
        iterateChildren(nodep);
    }
    void visit(AstFell* nodep) override { visitSampledValueFunction(nodep); }
    void visit(AstFuture* nodep) override { visitSampledValueFunction(nodep); }
    void visit(AstPast* nodep) override { visitSampledValueFunction(nodep); }
    void visit(AstRose* nodep) override { visitSampledValueFunction(nodep); }
    void visit(AstSampled* nodep) override {
        if (nodep->assertLive()) {
            iterateChildren(nodep);
        } else {
            visitSampledValueFunction(nodep);
        }
    }
    void visit(AstStable* nodep) override { visitSampledValueFunction(nodep); }
    void visit(AstSenItem* nodep) override {
        AstFuncRef* const funcrefp = VN_CAST(nodep->sensp(), FuncRef);
        if (funcrefp && VN_IS(funcrefp->taskp(), Sequence)) {
            FileLine* const flp = nodep->fileline();
            funcrefp->unlinkFrBack();
            AstVar* const eventp = makeSequenceEvent(nodep, funcrefp, false);
            nodep->sensp(new AstVarRef{flp, eventp, VAccess::READ});
            return;
        }
        iterateChildren(nodep);
    }
    void visit(AstWait* nodep) override {
        std::vector<AstVar*> dynamicEvents;
        {
            VL_RESTORER(m_dynamicWaitEventsp);
            m_dynamicWaitEventsp = &dynamicEvents;
            iterate(nodep->condp());
        }
        iterateAndNextNull(nodep->stmtsp());
        if (!dynamicEvents.empty()) lowerDynamicWait(nodep, dynamicEvents);
    }
    void visit(AstMethodCall* nodep) override {
        AstFuncRef* const funcrefp = VN_CAST(nodep->fromp(), FuncRef);
        if (!funcrefp || !VN_IS(funcrefp->taskp(), Sequence)) {
            iterateChildren(nodep);
            return;
        }
        if (nodep->name() == "matched" && m_inSampledValueFunction) {
            nodep->v3error("Sequence method 'matched' may not be used in a sampled value function"
                           " (IEEE 1800-2023 16.13.6)");
            VN_AS(funcrefp->taskp(), Sequence)->isReferenced(false);
            nodep->replaceWith(new AstConst{nodep->fileline(), AstConst::BitFalse{}});
            VL_DO_DANGLING(pushDeletep(nodep), nodep);
            return;
        }
        AstWait* enclosingWaitp = nullptr;
        for (AstNode* parentp = nodep->backp(); parentp && parentp != m_ftaskp;
             parentp = parentp->backp()) {
            if ((enclosingWaitp = VN_CAST(parentp, Wait))) break;
            if (VN_IS(parentp, NodeStmt)) break;
        }
        funcrefp->unlinkFrBack();
        if (nodep->name() == "matched") {
            AstVar* dynamicEventp = nullptr;
            AstNodeExpr* const matchedp = makeSequenceMatched(nodep, funcrefp, dynamicEventp);
            nodep->replaceWith(matchedp);
            VL_DO_DANGLING(pushDeletep(nodep), nodep);
            if (enclosingWaitp && dynamicEventp && dynamicEventp->lifetime().isAutomatic()) {
                UASSERT_OBJ(m_dynamicWaitEventsp, matchedp,
                            "Dynamic matched method outside active wait traversal");
                m_dynamicWaitEventsp->push_back(dynamicEventp);
            }
            return;
        }
        UASSERT_OBJ(nodep->name() == "triggered", nodep, "Unexpected sequence method");
        AstVar* const eventp = makeSequenceEvent(nodep, funcrefp, true, true);
        AstCMethodHard* const triggeredp = new AstCMethodHard{
            nodep->fileline(), new AstVarRef{nodep->fileline(), eventp, VAccess::READ},
            VCMethod::EVENT_IS_TRIGGERED};
        triggeredp->dtypeSetBit();
        nodep->replaceWith(triggeredp);
        VL_DO_DANGLING(pushDeletep(nodep), nodep);
        if (enclosingWaitp && eventp->lifetime().isAutomatic()) {
            UASSERT_OBJ(m_dynamicWaitEventsp, triggeredp,
                        "Dynamic triggered method outside active wait traversal");
            m_dynamicWaitEventsp->push_back(eventp);
        }
    }
    void visit(AstNode* nodep) override { iterateChildren(nodep); }

public:
    explicit SeqEventLowerVisitor(AstNetlist* nodep) { iterate(nodep); }
};

static AstCDType* assertionStateDType(FileLine* flp) {
    for (AstNodeDType* dtypep = v3Global.rootp()->typeTablep()->typesp(); dtypep;
         dtypep = VN_CAST(dtypep->nextp(), NodeDType)) {
        AstCDType* const cDTypep = VN_CAST(dtypep, CDType);
        if (cDTypep && cDTypep->name() == "VlAssertionState") return cDTypep;
    }
    AstCDType* const dtypep = new AstCDType{flp, "VlAssertionState"};
    v3Global.rootp()->typeTablep()->addTypesp(dtypep);
    return dtypep;
}

static AstCDType* assertionAttemptDType(FileLine* flp) {
    for (AstNodeDType* dtypep = v3Global.rootp()->typeTablep()->typesp(); dtypep;
         dtypep = VN_CAST(dtypep->nextp(), NodeDType)) {
        AstCDType* const cDTypep = VN_CAST(dtypep, CDType);
        if (cDTypep && cDTypep->name() == "VlAssertionAttempt") return cDTypep;
    }
    AstCDType* const dtypep = new AstCDType{flp, "VlAssertionAttempt"};
    v3Global.rootp()->typeTablep()->addTypesp(dtypep);
    return dtypep;
}

class AssertControlStateVisitor final : public VNVisitor {
    // STATE
    AstNodeModule* m_modp = nullptr;
    AstCDType* m_stateDTypep = nullptr;
    AstVar* m_controlAnchorp = nullptr;
    unsigned m_stateNum = 0;

    static bool isControlled(const AstNodeCoverOrAssert* nodep) {
        const int directive = static_cast<int>(nodep->directive());
        const int controlled = static_cast<int>(VAssertDirectiveType::ASSERT)
                               | static_cast<int>(VAssertDirectiveType::COVER)
                               | static_cast<int>(VAssertDirectiveType::ASSUME);
        return (directive & controlled)
               || (v3Global.opt.vpi() && directive == VAssertDirectiveType::RESTRICT);
    }

    void visit(AstNodeModule* nodep) override {
        VL_RESTORER(m_modp);
        VL_RESTORER(m_stateNum);
        VL_RESTORER(m_controlAnchorp);
        m_modp = nodep;
        m_stateNum = 0;
        m_controlAnchorp = nullptr;
        iterateChildren(nodep);
    }
    void visit(AstAssertCtl* nodep) override {
        if ((nodep->hasLevel() || nodep->hasItems()) && nodep->specp()) {
            if (!m_controlAnchorp) {
                m_controlAnchorp = new AstVar{nodep->fileline(), VVarType::MODULETEMP,
                                              "__VassertCtlScope", nodep->findBitDType()};
                m_controlAnchorp->lifetime(VLifetime::STATIC_EXPLICIT);
                m_controlAnchorp->isInternal(true);
                m_controlAnchorp->noCReset(true);
                m_controlAnchorp->noReset(true);
                m_modp->addStmtsp(m_controlAnchorp);
            }
            nodep->specp()->originp(
                new AstVarRef{nodep->fileline(), m_controlAnchorp, VAccess::READ});
        }
        iterateChildren(nodep);
    }
    void visit(AstNodeCoverOrAssert* nodep) override {
        UASSERT_OBJ(m_modp, nodep, "Assertion must be underneath a module-like scope");
        if (isControlled(nodep) && !nodep->assertStateVarp()) {
            v3Global.setUsesAssertionState();
            if (!m_stateDTypep) m_stateDTypep = assertionStateDType(nodep->fileline());
            const VVarType varType
                = VN_IS(m_modp, Class) ? VVarType::MEMBER : VVarType::MODULETEMP;
            AstVar* const statep
                = new AstVar{nodep->fileline(), varType, "__VassertState" + cvtToStr(m_stateNum++),
                             m_stateDTypep};
            statep->lifetime(VLifetime::STATIC_EXPLICIT);
            statep->isInternal(true);
            statep->noCReset(true);
            statep->noReset(true);
            m_modp->addStmtsp(statep);
            nodep->assertStateVarp(statep);
            AstAssertCtlState* const metap = new AstAssertCtlState{
                nodep->fileline(), statep, nodep->name(), nodep->userType(), nodep->directive()};
            if (VN_IS(nodep, Restrict)) {
                metap->exactAttemptEvents(false);
                metap->exactStepEvents(false);
            }
            nodep->assertCtlStatep(metap);
            m_modp->addStmtsp(metap);
        }
        iterateChildren(nodep);
    }
    void visit(AstNode* nodep) override { iterateChildren(nodep); }

public:
    explicit AssertControlStateVisitor(AstNetlist* nodep) { iterate(nodep); }
};

class AssertControlTargetVisitor final : public VNVisitor {
    struct TargetInfo final {
        AstVar* stateVarp;
        VAssertType assertType;
        VAssertDirectiveType directive;
    };

    // STATE
    AstNodeModule* m_modp = nullptr;
    std::unordered_map<AstNodeModule*, std::unordered_map<std::string, TargetInfo>> m_exactTargets;
    std::set<std::pair<AstNodeModule*, std::string>> m_ambiguousTargets;

    void collect(AstNetlist* nodep) {
        nodep->foreach([&](AstNodeModule* const modp) {
            modp->foreach([&](AstNodeCoverOrAssert* const assertp) {
                if (assertp->name().empty() || !assertp->assertStateVarp()) return;
                auto& byName = m_exactTargets[modp];
                const auto pair = byName.emplace(
                    assertp->name(), TargetInfo{assertp->assertStateVarp(), assertp->userType(),
                                                assertp->directive()});
                if (!pair.second && pair.first->second.stateVarp != assertp->assertStateVarp()) {
                    m_ambiguousTargets.emplace(modp, assertp->name());
                }
            });
        });
    }

    void visit(AstNodeModule* nodep) override {
        VL_RESTORER(m_modp);
        m_modp = nodep;
        iterateChildren(nodep);
    }
    void visit(AstAssertCtlTarget* nodep) override {
        UASSERT_OBJ(m_modp, nodep, "Assertion-control target must be under a module-like scope");
        if (m_ambiguousTargets.count({m_modp, nodep->name()})) return;
        const auto moduleIt = m_exactTargets.find(m_modp);
        if (moduleIt == m_exactTargets.end()) return;
        const auto targetIt = moduleIt->second.find(nodep->name());
        if (targetIt != moduleIt->second.end()) {
            nodep->assertStateVarp(targetIt->second.stateVarp);
            nodep->assertType(targetIt->second.assertType);
            nodep->directive(targetIt->second.directive);
        }
    }
    void visit(AstNode* nodep) override { iterateChildren(nodep); }

public:
    explicit AssertControlTargetVisitor(AstNetlist* nodep) {
        collect(nodep);
        iterate(nodep);
    }
};

}  // namespace

void V3AssertCommon::normalizeFourStateTruth(AstNode* nodep) {
    if (v3Global.opt.fourstate()) FourStateSvaTruthVisitor{nodep};
}

void V3AssertCommon::collectDefaultDisable(AstNetlist* nodep) {
    { DefaultDisableLocalVisitor{nodep}; }
    { DefaultDisablePropagateVisitor{nodep}; }
}

void V3AssertCommon::lowerSequenceEvents(AstNetlist* nodep) {
    { SeqEventLowerVisitor{nodep}; }
    V3Global::dumpCheckGlobalTree("assertseqevent", 0, dumpTreeEitherLevel() >= 3);
}

void V3AssertCommon::prepareControlStates(AstNetlist* nodep) {
    { AssertControlStateVisitor{nodep}; }
    { AssertControlTargetVisitor{nodep}; }
    V3Global::dumpCheckGlobalTree("assertctlstate", 0, dumpTreeEitherLevel() >= 3);
}

namespace {

struct ScopedAssertion final {
    AstVarScope* vscp;
    AstAssertCtlState* metap;
};

struct ScopedControlMetadata final {
    AstAssertCtlState* metap;
    std::string moduleName;
};

class ScopedControlCollector final : public VNVisitor {
    AstNodeModule* m_modp = nullptr;

public:
    std::vector<ScopedControlMetadata> metadata;
    std::map<const AstVar*, std::vector<AstVarScope*>> varScopes;

private:
    void visit(AstNodeModule* nodep) override {
        VL_RESTORER(m_modp);
        m_modp = nodep;
        iterateChildren(nodep);
    }
    void visit(AstAssertCtlState* nodep) override {
        UASSERT_OBJ(m_modp, nodep, "Assertion-control metadata is not under a module");
        metadata.push_back(ScopedControlMetadata{nodep, m_modp->name()});
    }
    void visit(AstVarScope* nodep) override { varScopes[nodep->varp()].push_back(nodep); }
    void visit(AstNode* nodep) override { iterateChildren(nodep); }

public:
    explicit ScopedControlCollector(AstNetlist* nodep) { iterate(nodep); }
};

class ScopedControlVisitor final : public VNVisitor {
    struct SelectedState final {
        AstVarScope* vscp;
        VAssertType assertType;
        VAssertDirectiveType directive;
        std::vector<unsigned> depths;  // Empty means an exact assertion identifier.
    };

    // STATE
    ScopedControlCollector& m_collector;
    AstScope* m_scopep = nullptr;
    unsigned m_controlNum = 0;
    std::map<std::string, std::vector<ScopedAssertion>> m_assertions;
    std::set<std::string> m_scopes;

    static uint32_t assertionVpiType(const AstAssertCtlState* metap) {
        // Keep these values synchronized with include/vltstd/sv_vpi_user.h. The compiler itself
        // does not include runtime VPI headers.
        constexpr uint32_t vpiImmediateAssert = 665;
        constexpr uint32_t vpiAssert = 686;
        constexpr uint32_t vpiAssume = 687;
        constexpr uint32_t vpiCover = 688;
        constexpr uint32_t vpiImmediateAssume = 694;
        constexpr uint32_t vpiImmediateCover = 695;
        constexpr uint32_t vpiRestrict = 901;
        if (metap->directive() == VAssertDirectiveType::RESTRICT) return vpiRestrict;
        const bool immediate = metap->assertType() == VAssertType::SIMPLE_IMMEDIATE
                               || metap->assertType() == VAssertType::OBSERVED_DEFERRED_IMMEDIATE
                               || metap->assertType() == VAssertType::FINAL_DEFERRED_IMMEDIATE;
        if (metap->directive() == VAssertDirectiveType::COVER) {
            return immediate ? vpiImmediateCover : vpiCover;
        }
        if (metap->directive() == VAssertDirectiveType::ASSUME) {
            return immediate ? vpiImmediateAssume : vpiAssume;
        }
        return immediate ? vpiImmediateAssert : vpiAssert;
    }

    static void addVpiRegistration(const ScopedAssertion& assertion, const std::string& scope) {
        AstAssertCtlState* const metap = assertion.metap;
        FileLine* const flp = metap->fileline();
        const std::string name = metap->name();
        const std::string fullname = scope.empty() || name.empty() ? scope : scope + "." + name;
        v3Global.rootp()->addAssertionVpiData(
            assertion.vscp->varp(), assertion.vscp->scopep(), scope, name, fullname,
            flp->filename(), static_cast<int>(metap->assertType()),
            static_cast<int>(metap->directive()), assertionVpiType(metap),
            metap->exactAttemptEvents(), metap->exactStepEvents(), flp->lastLineno(),
            flp->firstColumn());
    }

    static std::string hierarchyPath(const AstVarScope* vscp, const std::string& marker,
                                     const std::string& rootFallback = "") {
        const std::string& varName = vscp->varp()->name();
        const size_t markerPos = varName.rfind("__DOT__" + marker);
        if (markerPos != std::string::npos) {
            return AstNode::prettyName(varName.substr(0, markerPos));
        }
        UASSERT(varName.compare(0, marker.size(), marker) == 0,
                "Assertion-control hierarchy anchor lacks inline path: " << varName);
        std::string path = vscp->scopep()->name();
        if (path == "TOP") path.clear();
        if (path.compare(0, 4, "TOP.") == 0) path.erase(0, 4);
        if (!path.empty()) return AstNode::prettyName(path);
        UASSERT(!rootFallback.empty(),
                "Assertion-control hierarchy anchor lacks an instance path: " << varName);
        return AstNode::prettyName(rootFallback);
    }
    std::string resolveScope(const std::string& from, std::string sourcePath) const {
        if (sourcePath.empty()) return from;
        if (sourcePath.compare(0, 6, "$root.") == 0) sourcePath.erase(0, 6);
        if (sourcePath.compare(0, 4, "TOP.") == 0) sourcePath.erase(0, 4);
        const std::string relative = from.empty() ? sourcePath : from + "." + sourcePath;
        if (m_scopes.count(relative)) return relative;
        if (m_scopes.count(sourcePath)) return sourcePath;
        return {};
    }
    static bool descendantDepth(const std::string& path, const std::string& ancestor,
                                unsigned& depth) {
        if (path == ancestor) {
            depth = 0;
            return true;
        }
        if (path.size() <= ancestor.size() || path.compare(0, ancestor.size(), ancestor)
            || path[ancestor.size()] != '.') {
            return false;
        }
        depth = 1;
        for (size_t pos = ancestor.size() + 1; pos < path.size(); ++pos) {
            if (path[pos] == '.') ++depth;
        }
        return true;
    }
    const ScopedAssertion* findAssertion(const std::string& scope, const std::string& name) const {
        const auto scopeIt = m_assertions.find(scope);
        if (scopeIt == m_assertions.end()) return nullptr;
        const ScopedAssertion* foundp = nullptr;
        for (const ScopedAssertion& assertion : scopeIt->second) {
            if (assertion.metap->name() != name) continue;
            if (foundp) return nullptr;  // Ambiguous labels are not a valid exact target.
            foundp = &assertion;
        }
        return foundp;
    }
    static void addSelected(std::map<AstVarScope*, SelectedState>& selected,
                            const ScopedAssertion& assertion, int depth) {
        auto pair = selected.emplace(assertion.vscp, SelectedState{assertion.vscp,
                                                                   assertion.metap->assertType(),
                                                                   assertion.metap->directive(),
                                                                   {}});
        if (depth >= 0) pair.first->second.depths.push_back(static_cast<unsigned>(depth));
    }
    void selectScope(std::map<AstVarScope*, SelectedState>& selected,
                     const std::string& selectedScope) {
        for (const auto& pair : m_assertions) {
            unsigned depth = 0;
            if (!descendantDepth(pair.first, selectedScope, depth)) continue;
            for (const ScopedAssertion& assertion : pair.second) {
                addSelected(selected, assertion, static_cast<int>(depth));
            }
        }
    }
    bool selectTarget(std::map<AstVarScope*, SelectedState>& selected, AstAssertCtlTarget* targetp,
                      const std::string& origin) {
        if (const std::string selectedScope = resolveScope(origin, targetp->name());
            !selectedScope.empty()) {
            selectScope(selected, selectedScope);
            return true;
        }
        const size_t dot = targetp->name().rfind('.');
        const std::string scopeName
            = dot == std::string::npos ? std::string{} : targetp->name().substr(0, dot);
        const std::string assertionName
            = dot == std::string::npos ? targetp->name() : targetp->name().substr(dot + 1);
        const std::string selectedScope = resolveScope(origin, scopeName);
        if (selectedScope.empty()) return false;
        const ScopedAssertion* const assertionp = findAssertion(selectedScope, assertionName);
        if (!assertionp) return false;
        addSelected(selected, *assertionp, -1);
        return true;
    }

    void collectMetadata() {
        for (const ScopedControlMetadata& metadata : m_collector.metadata) {
            AstAssertCtlState* const metap = metadata.metap;
            const auto scopeIt = m_collector.varScopes.find(metap->stateVarp());
            UASSERT_OBJ(scopeIt != m_collector.varScopes.end(), metap,
                        "Assertion-control metadata has no scoped state variable");
            for (AstVarScope* const vscp : scopeIt->second) {
                const std::string path
                    = hierarchyPath(vscp, "__VassertState", metadata.moduleName);
                const ScopedAssertion assertion{vscp, metap};
                m_assertions[path].push_back(assertion);
                if (v3Global.opt.vpi()) addVpiRegistration(assertion, path);
                std::string prefix = path;
                for (;;) {
                    m_scopes.insert(prefix);
                    const size_t dot = prefix.rfind('.');
                    if (dot == std::string::npos) break;
                    prefix.erase(dot);
                }
            }
        }
    }

    void visit(AstScope* nodep) override {
        VL_RESTORER(m_scopep);
        m_scopep = nodep;
        iterateChildren(nodep);
    }
    void visit(AstAssertCtlState* nodep) override {
        VL_DO_DANGLING(pushDeletep(nodep->unlinkFrBack()), nodep);
    }
    void visit(AstAssertCtl* nodep) override {
        UASSERT_OBJ(m_scopep, nodep, "Scoped assertion control is not under an AstScope");
        const AstVarRef* const originp
            = nodep->specp() ? VN_CAST(nodep->specp()->originp(), VarRef) : nullptr;
        UASSERT_OBJ(originp && originp->varScopep(), nodep,
                    "Scoped assertion control has no hierarchy-origin anchor");
        const std::string origin
            = hierarchyPath(originp->varScopep(), "__VassertCtlScope", m_scopep->modp()->name());
        // The origin scope exists even when it contains no assertion state. Selecting that empty
        // scope is a valid no-op, not an unresolved hierarchy reference.
        m_scopes.insert(origin);
        std::map<AstVarScope*, SelectedState> selected;
        if (nodep->hasItems()) {
            for (AstAssertCtlTarget* targetp = nodep->specp()->targetsp(); targetp;
                 targetp = VN_CAST(targetp->nextp(), AssertCtlTarget)) {
                if (!selectTarget(selected, targetp, origin)) {
                    targetp->v3error("Cannot find assertion-control scope or assertion '"
                                     << targetp->name() << "' (IEEE 1800-2023 20.12)");
                }
            }
        } else {
            for (const std::string& scope : m_scopes) {
                if (scope.find('.') == std::string::npos) selectScope(selected, scope);
            }
        }

        FileLine* const flp = nodep->fileline();
        const std::string suffix = cvtToStr(m_controlNum++);
        const std::string controlName = "__VassertCtl" + suffix;
        const std::string typesName = "__VassertTypes" + suffix;
        const std::string directivesName = "__VassertDirectives" + suffix;
        const std::string levelsName = "__VassertLevels" + suffix;
        AstCStmt* const newp = new AstCStmt{flp};
        newp->add("{\nconst uint32_t " + controlName + " = ");
        newp->add(nodep->controlTypep()->unlinkFrBack());
        newp->add(";\nconst uint32_t " + typesName + " = ");
        if (nodep->assertTypesp()) {
            newp->add(nodep->assertTypesp()->unlinkFrBack());
        } else {
            newp->add(std::to_string(
                std::numeric_limits<std::underlying_type<VAssertType::en>::type>::max()));
        }
        newp->add(";\nconst uint32_t " + directivesName + " = ");
        if (nodep->directiveTypesp()) {
            newp->add(nodep->directiveTypesp()->unlinkFrBack());
        } else {
            newp->add(std::to_string(nodep->ctlDirectiveTypes()));
        }
        newp->add(";\nconst int32_t " + levelsName + " = ");
        if (nodep->specp() && nodep->specp()->levelp()) {
            newp->add(nodep->specp()->levelp()->unlinkFrBack());
        } else {
            newp->add("0");
        }
        newp->add(";\n");
        for (const auto& pair : selected) {
            const SelectedState& state = pair.second;
            if (!state.depths.empty()) {
                newp->add("if (!" + levelsName + "");
                for (const unsigned depth : state.depths) {
                    newp->add(" || " + levelsName + " > " + std::to_string(depth));
                }
                newp->add(") {\n");
            }
            newp->add(new AstVarRef{flp, state.vscp, VAccess::READ});
            newp->add(".assertCtl(vlSymsp->_vm_contextp__, " + controlName + ", " + typesName
                      + ", " + directivesName + ", " + std::to_string(state.assertType) + ", "
                      + std::to_string(state.directive) + ");\n");
            if (!state.depths.empty()) newp->add("}\n");
        }
        newp->add("}\n");
        nodep->replaceWith(newp);
        VL_DO_DANGLING(pushDeletep(nodep), nodep);
    }
    void visit(AstNode* nodep) override { iterateChildren(nodep); }

public:
    ScopedControlVisitor(AstNetlist* nodep, ScopedControlCollector& collector)
        : m_collector{collector} {
        collectMetadata();
        iterate(nodep);
    }
};

}  // namespace

void V3AssertCommon::lowerScopedControls(AstNetlist* nodep) {
    ScopedControlCollector collector{nodep};
    { ScopedControlVisitor{nodep, collector}; }
    V3Global::dumpCheckGlobalTree("assertctlscope", 0, dumpTreeEitherLevel() >= 3);
}

//######################################################################
// AssertDeFutureVisitor
// If any AstFuture, then move all non-future varrefs to be one cycle behind,
// see IEEE 1800-2023 16.9.4.

class AssertDeFutureVisitor final : public VNVisitor {
    // STATE - across all visitors
    AstNodeModule* const m_modp;  // Module future is underneath
    const AstFuture* m_futurep;  // First AstFuture found
    const unsigned m_pastNum;  // Prefix unique number for this module
    std::map<AstVar*, AstVar*> m_delayedVars;  // Old to delayed variable mapping
    // STATE - for current visit position (use VL_RESTORER)
    bool m_inFuture = false;  // Inside a future
    bool m_unsupported = false;  // Printed unsupported

    // METHODS
    void unsupported(AstNode* nodep) {
        if (m_unsupported) return;
        m_unsupported = true;
        nodep->v3warn(E_UNSUPPORTED,
                      "Unsupported/illegal: Future value function used with expression with "
                          << nodep->prettyOperatorName());
    }
    // VISITORS
    void visit(AstFuture* nodep) override {
        VL_RESTORER(m_inFuture);
        m_inFuture = true;
        iterateChildren(nodep);
        // Done with the future, this subexpression is current-time
        nodep->replaceWith(nodep->exprp()->unlinkFrBack());
        VL_DO_DANGLING(pushDeletep(nodep), nodep);
    }
    void visit(AstNodeVarRef* nodep) override {
        if (nodep->user1SetOnce()) return;
        if (m_inFuture || m_unsupported)
            return;  // Need user1 set above, don't process when Future is removed
        if (nodep->access().isWriteOrRW()) {
            unsupported(nodep);
            return;
        }
        auto it = m_delayedVars.find(nodep->varp());
        AstVar* outvarp;
        if (it == m_delayedVars.end()) {
            AstSenTree* const sentreep = m_futurep->sentreep();
            AstAlways* const alwaysp = new AstAlways{nodep->fileline(), VAlwaysKwd::ALWAYS,
                                                     sentreep->cloneTree(false), nullptr};
            m_modp->addStmtsp(alwaysp);
            outvarp = new AstVar{nodep->fileline(), VVarType::MODULETEMP,
                                 "__Vnotfuture" + cvtToStr(m_pastNum) + "_" + nodep->name(),
                                 nodep->dtypep()};
            m_modp->addStmtsp(outvarp);
            AstVarRef* varRefAWritep = new AstVarRef{nodep->fileline(), outvarp, VAccess::WRITE};
            varRefAWritep->user1(true);
            AstNodeVarRef* varRefAReadp = nodep->cloneTree(false);
            varRefAReadp->user1(true);
            AstNode* const assp = new AstAssignDly{nodep->fileline(), varRefAWritep, varRefAReadp};
            alwaysp->addStmtsp(assp);
            m_delayedVars.emplace(nodep->varp(), outvarp);
        } else {
            outvarp = it->second;
        }
        AstVarRef* newp = new AstVarRef{nodep->fileline(), outvarp, VAccess::READ};
        newp->user1(true);
        UINFO(9, "DeFuture " << nodep << "  becomes " << newp);
        nodep->replaceWith(newp);
        VL_DO_DANGLING(pushDeletep(nodep), nodep);
    }
    void visit(AstNodeFTaskRef* nodep) override { unsupported(nodep); }
    void visit(AstMethodCall* nodep) override { unsupported(nodep); }
    void visit(AstNode* nodep) override {
        if (!nodep->isPure()) unsupported(nodep);
        iterateChildren(nodep);
    }

public:
    // CONSTRUCTORS
    explicit AssertDeFutureVisitor(AstNode* nodep, AstNodeModule* modp, unsigned pastNum)
        : m_modp{modp}
        , m_pastNum{pastNum} {
        // See if any Future before we process
        if (nodep->forall([&](const AstFuture* futurep) -> bool {
                m_futurep = futurep;
                return false;
            }))
            return;
        // UINFOTREE(9, nodep, "", "defuture-in");
        visit(nodep);  // Nodep may get deleted
        // UINFOTREE(9, nodep, "", "defuture-ou");
    }
    ~AssertDeFutureVisitor() = default;
};

//######################################################################
// AssertVisitor

// Replace variables in an expression with their IEEE 1800-2023 16.5.1 default sampled values.
// This is deliberately evaluated before V3Unknown removes X/Z constants.  Static declaration
// initializers take precedence over the type default; automatic variables retain their current
// value, as required by the sampling exception in 16.5.1.
class DefaultSampledValueVisitor final : public VNVisitor {
    std::set<const AstVar*> m_activeVars;
    bool m_supported = true;

    static AstNodeExpr* adjacentInitializer(AstVar* varp) {
        AstNode* stmtsp = nullptr;
        if (AstInitialStatic* const initialp = VN_CAST(varp->nextp(), InitialStatic)) {
            stmtsp = initialp->stmtsp();
        } else if (AstInitialStaticStmt* const initialp
                   = VN_CAST(varp->nextp(), InitialStaticStmt)) {
            stmtsp = initialp->stmtsp();
        }
        for (AstNode* stmtp = stmtsp; stmtp; stmtp = stmtp->nextp()) {
            AstAssign* const assignp = VN_CAST(stmtp, Assign);
            if (!assignp) continue;
            AstVarRef* const refp = VN_CAST(assignp->lhsp(), VarRef);
            if (refp && refp->varp() == varp) return assignp->rhsp();
        }
        return nullptr;
    }

    AstNodeExpr* newTypeDefault(AstNodeVarRef* nodep) {
        AstVar* const varp = nodep->varp();
        const AstNodeDType* const dtypep = nodep->dtypep()->skipRefp();
        if (!dtypep->isIntegralOrPacked()) {
            m_supported = false;
            return nullptr;
        }
        V3Number value{nodep, nodep->width()};
        value.isSigned(nodep->isSigned());
        if (varp->isNet()) {
            value.setAllBitsZ();
        } else if (dtypep->isFourstate()) {
            value.setAllBitsX();
        }
        AstConst* const resultp = new AstConst{nodep->fileline(), value};
        resultp->dtypeFrom(nodep);
        return resultp;
    }

    void replaceVar(AstNodeVarRef* nodep) {
        AstVar* const varp = nodep->varp();
        if (!varp || varp->lifetime().isAutomatic()) return;
        AstNodeExpr* replacementp = nullptr;
        AstNodeExpr* const initializerp = adjacentInitializer(varp);
        if (initializerp && !m_activeVars.count(varp)) {
            replacementp = initializerp->cloneTreePure(false);
            nodep->replaceWith(replacementp);
            VL_DO_DANGLING(pushDeletep(nodep), nodep);
            m_activeVars.emplace(varp);
            iterate(replacementp);
            m_activeVars.erase(varp);
            return;
        }
        replacementp = newTypeDefault(nodep);
        if (!replacementp) return;
        nodep->replaceWith(replacementp);
        VL_DO_DANGLING(pushDeletep(nodep), nodep);
    }

    void visit(AstVarRef* nodep) override { replaceVar(nodep); }
    void visit(AstVarXRef*) override { m_supported = false; }
    void visit(AstNode* nodep) override { iterateChildren(nodep); }

public:
    explicit DefaultSampledValueVisitor(AstNodeExpr* nodep) { iterate(nodep); }
    bool supported() const { return m_supported; }
};

class AssertVisitor final : public VNVisitor {
    // CONSTANTS
    static constexpr uint8_t ALL_ASSERT_TYPES
        = std::numeric_limits<std::underlying_type<VAssertType::en>::type>::max();

    // NODE STATE/TYPES
    // Cleared on netlist
    //  AstNode::user1()         -> bool.  True if processed
    //  AstAlways::user2p()      -> std::vector<AstVar*>. Delayed variables via 'm_delayed'
    //  AstNodeVarRef::user2()   -> bool.  True if shouldn't be sampled
    //  AstIf::user2()           -> bool.  True for assertOn() checks inserted in this pass
    const VNUser1InUse m_user1InUse;
    const VNUser2InUse m_user2InUse;
    AstUser2Allocator<AstAlways, std::vector<AstVar*>> m_delayed;

    // STATE
    AstNodeModule* m_modp = nullptr;  // Last module
    unsigned m_monitorNum = 0;  // Global $monitor numbering (not per module)
    AstVar* m_monitorNumVarp = nullptr;  // $monitor number variable
    AstVar* m_monitorOffVarp = nullptr;  // $monitoroff variable
    unsigned m_modPastNum = 0;  // Module past numbering
    unsigned m_modStrobeNum = 0;  // Module $strobe numbering
    unsigned m_modDeferredNum = 0;  // Deferred immediate assertion temporary numbering
    unsigned m_modDeferredArgNum = 0;  // Deferred action argument temporary numbering
    unsigned m_modAssertProcessNum = 0;  // Process-backed assertion control numbering
    unsigned m_modAssertAttemptNum = 0;  // Exact Assertion VPI attempt numbering
    unsigned m_modProceduralCaptureNum = 0;  // Procedural concurrent assertion snapshots
    unsigned m_modAssertCtlNum = 0;  // Selective assertion control temporary numbering
    unsigned m_modImplicitAssertNum = 0;  // Implicit unique/priority assertion numbering
    AstNodeProcedure* m_procedurep = nullptr;  // Current procedure
    AstNodeFTask* m_ftaskp = nullptr;  // Current function or task
    VDouble0 m_statCover;  // Statistic tracking
    VDouble0 m_statAsNotImm;  // Statistic tracking
    VDouble0 m_statAsImm;  // Statistic tracking
    VDouble0 m_statAsFull;  // Statistic tracking
    VDouble0 m_statPastVars;  // Statistic tracking
    VDouble0 m_statAssertOnCombined;  // Statistic tracking
    VDouble0 m_statAssertOnHoisted;  // Statistic tracking
    bool m_inSampled = false;  // True inside a sampled expression
    bool m_sampleTemps = false;  // Sample temporary history state before an NBA advances it
    bool m_inPExpr = false;  // True inside a process-backed property expression
    bool m_inPExprFinal = false;  // True while lowering a process-backed EOS finalizer
    bool m_inRestrict = false;  // True inside restrict assertion
    AstNode* m_passsp = nullptr;  // Current pass statement
    AstNode* m_failsp = nullptr;  // Current fail statement
    AstNodeCoverOrAssert* m_assertp = nullptr;  // Current assertion
    AstVar* m_attemptVarp = nullptr;  // Exact current Assertion VPI attempt token
    AstFinal* m_finalp = nullptr;  // Current final block
    VDouble0 m_statLiftedCaseExprs;  // Count of purified case expressions
    V3UniqueNames m_caseTempNames{"__VCase"};
    // Map from (expression, senTree) to AstAlways that computes delayed values of the expression
    std::unordered_map<VNRef<AstNodeExpr>, std::unordered_map<VNRef<AstSenTree>, AstAlways*>>
        m_modExpr2Sen2DelayedAlwaysp;
    // Static declaration initializer used to compute the default sampled value in 16.5.1.

    // METHODS
    static AstCExpr* assertCtlGetExpr(FileLine* fl, const char* query, VAssertType type,
                                      VAssertDirectiveType directiveType, AstVar* statep,
                                      int width) {
        AstCExpr* const exprp = new AstCExpr{fl, AstCExpr::Pure{}};
        if (statep) {
            AstVarRef* const refp = new AstVarRef{fl, statep, VAccess::READ};
            refp->user2(true);  // Runtime state is not an HDL sampled-value operand.
            exprp->add(refp);
            exprp->add(".assertCtlGet(vlSymsp->_vm_contextp__, VerilatedAssertCtlQuery::"s + query
                       + ", "s + std::to_string(type) + ", "s + std::to_string(directiveType)
                       + ")"s);
        } else {
            exprp->add("vlSymsp->_vm_contextp__->assertCtlGet(VerilatedAssertCtlQuery::"s + query
                       + ", "s + std::to_string(type) + ", "s + std::to_string(directiveType)
                       + ")"s);
        }
        exprp->dtypeSetBitSized(width, VSigning::UNSIGNED);
        return exprp;
    }
    static const char* assertPassOnQuery(bool vacuous) {
        static constexpr const char* queries[2]
            = {"ASSERT_CTL_PASS_ON_NONVACUOUS", "ASSERT_CTL_PASS_ON_VACUOUS"};
        return queries[vacuous];
    }
    static AstNodeExpr* assertOnCond(FileLine* fl, VAssertType type,
                                     VAssertDirectiveType directiveType, AstVar* statep) {
        // cppcheck-suppress missingReturn
        switch (directiveType) {
        case VAssertDirectiveType::INTRINSIC: return new AstConst{fl, AstConst::BitTrue{}};
        case VAssertDirectiveType::VIOLATION_CASE: {
            if (v3Global.opt.assertCase()) {
                if (type != VAssertType::INTERNAL) {
                    return assertCtlGetExpr(fl, "ASSERT_CTL_ON", type,
                                            VAssertDirectiveType::ASSERT, statep, 1);
                }
                return new AstCExpr{fl, AstCExpr::Pure{}, "vlSymsp->_vm_contextp__->assertOn()",
                                    1};
            }
            // If assertions are off, have constant propagation rip them out later
            // This allows syntax errors and such to be detected normally.
            return new AstConst{fl, AstConst::BitFalse{}};
        }
        case VAssertDirectiveType::ASSERT:
        case VAssertDirectiveType::COVER:
        case VAssertDirectiveType::ASSUME: {
            if (v3Global.opt.assertOn()) {
                return assertCtlGetExpr(fl, "ASSERT_CTL_ON", type, directiveType, statep, 1);
            }
            return new AstConst{fl, AstConst::BitFalse{}};
        }
        case VAssertDirectiveType::VIOLATION_IF: {
            if (v3Global.opt.assertOn() && type != VAssertType::INTERNAL) {
                return assertCtlGetExpr(fl, "ASSERT_CTL_ON", type, VAssertDirectiveType::ASSERT,
                                        statep, 1);
            }
            return new AstConst{fl, AstConst::BitFalse{}};
        }
        case VAssertDirectiveType::INTERNAL:
        case VAssertDirectiveType::RESTRICT: {
            if (v3Global.opt.assertOn()) {
                return new AstCExpr{fl, AstCExpr::Pure{}, "vlSymsp->_vm_contextp__->assertOn()",
                                    1};
            }
            return new AstConst{fl, AstConst::BitFalse{}};
        }
        }
        VL_UNREACHABLE;
    }

    static bool isControlled(VAssertDirectiveType directiveType) {
        return (static_cast<int>(directiveType)
                & (static_cast<int>(VAssertDirectiveType::ASSERT)
                   | static_cast<int>(VAssertDirectiveType::COVER)
                   | static_cast<int>(VAssertDirectiveType::ASSUME)));
    }
    static AstNodeExpr* assertPassOnCond(FileLine* fl, VAssertType type,
                                         VAssertDirectiveType directiveType, bool vacuous,
                                         AstVar* statep) {
        if (!isControlled(directiveType)) return new AstConst{fl, AstConst::BitTrue{}};
        if (!v3Global.opt.assertOn()) return new AstConst{fl, AstConst::BitFalse{}};
        return assertCtlGetExpr(fl, assertPassOnQuery(vacuous), type, directiveType, statep, 1);
    }
    static AstNodeExpr* assertFailOnCond(FileLine* fl, VAssertType type,
                                         VAssertDirectiveType directiveType, AstVar* statep) {
        if (!isControlled(directiveType)) return new AstConst{fl, AstConst::BitTrue{}};
        if (!v3Global.opt.assertOn()) return new AstConst{fl, AstConst::BitFalse{}};
        return assertCtlGetExpr(fl, "ASSERT_CTL_FAIL_ON", type, directiveType, statep, 1);
    }
    string assertDisplayMessage(const AstNode* nodep, const string& prefix, const string& message,
                                VDisplayType severity) {
        if (severity == VDisplayType::DT_ERROR || severity == VDisplayType::DT_FATAL) {
            return ("[%0t] "s + prefix + ": " + nodep->fileline()->filebasename() + ":"
                    + cvtToStr(nodep->fileline()->lineno()) + ": Assertion failed in %m"
                    + ((message != "") ? ": " : "") + message + "\n");
        }
        return ("[%0t] "s + prefix + ": " + nodep->fileline()->filebasename() + ":"
                + cvtToStr(nodep->fileline()->lineno()) + ": %m" + ((message != "") ? ": " : "")
                + message + "\n");
    }
    void replaceDisplay(AstDisplay* nodep, const string& prefix) {
        nodep->fmtp()->text(
            assertDisplayMessage(nodep, prefix, nodep->fmtp()->text(), nodep->displayType()));
        nodep->displayType(VDisplayType::DT_WRITE);
        // cppcheck-suppress nullPointer
        AstNodeExpr* const timenewp = new AstTime{nodep->fileline(), m_modp->timeunit()};
        if (AstNodeExpr* const timesp = nodep->fmtp()->exprsp()) {
            timesp->unlinkFrBackWithNext();
            timenewp->addNext(timesp);
        }
        nodep->fmtp()->addExprsp(timenewp);
        if (!nodep->fmtp()->scopeNamep() && nodep->fmtp()->formatScopeTracking()) {
            nodep->fmtp()->scopeNamep(new AstScopeName{nodep->fileline(), true});
        }
    }
    AstSampled* newSampledExpr(AstNodeExpr* nodep, bool sampleTemps = false) {
        AstSampled* const newp = new AstSampled{nodep->fileline(), nodep, nodep->dtypep(), true};
        newp->user2(sampleTemps);
        return newp;
    }
    static bool isAssertionRuntimeState(const AstNodeVarRef* nodep) {
        const AstCDType* const dtypep = VN_CAST(nodep->dtypep()->skipRefp(), CDType);
        return dtypep && dtypep->name() == "VlAssertionState";
    }
    AstVarRef* newMonitorNumVarRefp(const AstNode* nodep, VAccess access) {
        if (!m_monitorNumVarp) {
            m_monitorNumVarp = new AstVar{nodep->fileline(), VVarType::MODULETEMP, "__VmonitorNum",
                                          nodep->findUInt64DType()};
            v3Global.rootp()->dollarUnitPkgAddp()->addStmtsp(m_monitorNumVarp);
        }
        AstVarRef* const varrefp = new AstVarRef{nodep->fileline(), m_monitorNumVarp, access};
        varrefp->classOrPackagep(v3Global.rootp()->dollarUnitPkgAddp());
        return varrefp;
    }
    AstVarRef* newMonitorOffVarRefp(const AstNode* nodep, VAccess access) {
        if (!m_monitorOffVarp) {
            m_monitorOffVarp = new AstVar{nodep->fileline(), VVarType::MODULETEMP, "__VmonitorOff",
                                          nodep->findBitDType()};
            v3Global.rootp()->dollarUnitPkgAddp()->addStmtsp(m_monitorOffVarp);
        }
        AstVarRef* const varrefp = new AstVarRef{nodep->fileline(), m_monitorOffVarp, access};
        varrefp->classOrPackagep(v3Global.rootp()->dollarUnitPkgAddp());
        return varrefp;
    }
    static AstIf* newIfAssertOn(AstNode* bodyp, VAssertDirectiveType directiveType,
                                VAssertType type = VAssertType::INTERNAL,
                                AstVar* statep = nullptr) {
        // Add an internal if to check assertions are on.
        // Don't make this an AND term, as it's unlikely to need to test this.
        FileLine* const fl = bodyp->fileline();

        AstNodeExpr* const condp = assertOnCond(fl, type, directiveType, statep);
        AstIf* const newp = new AstIf{fl, condp, bodyp};
        newp->isBoundsCheck(true);  // To avoid LATCH warning
        newp->user2(true);  // Mark as an assertOn() check
        return newp;
    }
    static AstNodeStmt* newIfAssertPassOn(AstNode* bodyp, VAssertDirectiveType directiveType,
                                          VAssertType type, bool vacuous, AstVar* statep) {
        // Add an internal if to check assertion passOn is enabled.
        // Don't make this an AND term, as it's unlikely to need to test this.
        FileLine* const fl = bodyp->fileline();
        AstNodeExpr* const condp = assertPassOnCond(fl, type, directiveType, vacuous, statep);
        AstNodeIf* const newp = new AstIf{fl, condp, bodyp};
        newp->isBoundsCheck(true);  // To avoid LATCH warning
        newp->user1(true);  // Don't assert/cover this if
        newp->user2(true);  // Mark as an assertOn() check
        return newp;
    }
    static AstNodeStmt* newIfAssertFailOn(AstNode* bodyp, VAssertDirectiveType directiveType,
                                          VAssertType type, AstVar* statep) {
        // Add an internal if to check assertion failOn is enabled.
        // Don't make this an AND term, as it's unlikely to need to test this.
        FileLine* const fl = bodyp->fileline();
        AstNodeExpr* const condp = assertFailOnCond(fl, type, directiveType, statep);
        AstNodeIf* const newp = new AstIf{fl, condp, bodyp};
        newp->isBoundsCheck(true);  // To avoid LATCH warning
        newp->user1(true);  // Don't assert/cover this if
        newp->user2(true);  // Mark as an assertOn() check
        return newp;
    }

    static AstIf* assertCond(const AstNodeCoverOrAssert* nodep, AstNodeExpr* propp,
                             AstNode* passsp, AstNode* failsp) {
        AstIf* const ifp = new AstIf{nodep->fileline(), propp, passsp, failsp};
        // It's more LIKELY that we'll take the nullptr if clause
        // than the sim-killing else clause:
        ifp->branchPred(VBranchPred::BP_LIKELY);
        ifp->isBoundsCheck(true);  // To avoid LATCH warning
        return ifp;
    }

    static AstNodeExpr* normalizeFourStatePredicate(AstNodeExpr* exprp) {
        // IEEE 1800-2023 16.3: An assertion Boolean expression succeeds only when its
        // result is known one. V3Unknown normally resolves X/Z according to --x-assign, which
        // would make e.g. --x-assign 1 incorrectly pass the assertion. Keep the knownness test
        // beside the value while both are still present in the assertion AST; V3Unknown's
        // four-state shadow lowering later supplies the dynamic unknown mask.
        if (!v3Global.opt.fourstate() || VN_IS(exprp, PExpr)) return exprp;
        AstConst* const constp = VN_CAST(exprp, Const);
        if (constp) {
            if (!constp->num().isFourState()) return exprp;
            FileLine* const flp = exprp->fileline();
            VL_DO_DANGLING(exprp->deleteTree(), exprp);
            return new AstConst{flp, AstConst::BitFalse{}};
        }
        return newFourStateAssertionTruth(exprp);
    }

    static AstNodeStmt* newAssertEvent(FileLine* flp, AstVar* statep, const char* eventName,
                                       AstVar* attemptp = nullptr) {
        if (!v3Global.opt.vpi() || !statep) return nullptr;
        AstCStmt* const stmtp = new AstCStmt{flp};
        stmtp->add(new AstVarRef{flp, statep, VAccess::READ});
        if (std::string{eventName} == "DISABLE") {
            stmtp->add(".assertDisabled();\n");
        } else if (attemptp) {
            stmtp->add(".assertOutcome(VlAssertionEvent::"s + eventName + ", ");
            stmtp->add(new AstVarRef{flp, attemptp, VAccess::READ});
            stmtp->add(");\n");
        } else {
            stmtp->add(".assertEvent(VlAssertionEvent::"s + eventName + ");\n");
        }
        return stmtp;
    }

    static AstNode* prependAssertEvent(FileLine* flp, AstVar* statep, const char* eventName,
                                       AstNode* bodyp, AstVar* attemptp = nullptr) {
        AstNodeStmt* const eventp = newAssertEvent(flp, statep, eventName, attemptp);
        if (!eventp) return bodyp;
        if (bodyp) AstNode::addNext<AstNode, AstNode>(eventp, bodyp);
        return eventp;
    }

    static AstNodeStmt* newAssertAttempt(FileLine* flp, AstVar* statep, AstVar* attemptp) {
        UASSERT_OBJ(statep && attemptp, attemptp, "Exact assertion attempt is incomplete");
        AstCExpr* const callp = new AstCExpr{flp};
        callp->add(new AstVarRef{flp, statep, VAccess::READ});
        callp->add(".assertAttempt()");
        callp->dtypep(attemptp->dtypep());
        return new AstAssign{flp, new AstVarRef{flp, attemptp, VAccess::WRITE}, callp};
    }

    static AstNodeStmt* newAssertStep(FileLine* flp, AstVar* statep, AstVar* attemptp,
                                      bool success, int32_t stateFrom, int32_t stateTo) {
        if (!v3Global.opt.vpi() || !statep || !attemptp) return nullptr;
        AstCStmt* const stmtp = new AstCStmt{flp};
        stmtp->add(new AstVarRef{flp, statep, VAccess::READ});
        stmtp->add(".assertStep("s + (success ? "true" : "false") + ", ");
        stmtp->add(new AstVarRef{flp, attemptp, VAccess::READ});
        stmtp->add(", " + cvtToStr(stateFrom) + ", " + cvtToStr(stateTo) + ");\n");
        return stmtp;
    }

    static AstNode* prependAssertStep(FileLine* flp, AstVar* statep, AstVar* attemptp,
                                      bool success, int32_t stateFrom, int32_t stateTo,
                                      AstNode* bodyp) {
        AstNodeStmt* const stepp
            = newAssertStep(flp, statep, attemptp, success, stateFrom, stateTo);
        if (!stepp) return bodyp;
        if (bodyp) AstNode::addNext<AstNode, AstNode>(stepp, bodyp);
        return stepp;
    }

    void preserveDeferredFormatScope(const AstNodeCoverOrAssert* nodep, AstNode* actionsp) {
        std::vector<std::string> names;
        for (const AstNode* abovep = nodep->firstAbovep(); abovep;
             abovep = abovep->firstAbovep()) {
            if (const AstBegin* const beginp = VN_CAST(abovep, Begin)) {
                if (!beginp->name().empty()) names.emplace_back(beginp->name());
            } else if (const AstNodeFTask* const taskp = VN_CAST(abovep, NodeFTask)) {
                if (!taskp->name().empty()) names.emplace_back(taskp->name());
            } else if (VN_IS(abovep, NodeModule)) {
                break;
            }
        }
        if (m_ftaskp && !m_ftaskp->name().empty()) names.emplace_back(m_ftaskp->name());
        std::string scope;
        for (auto it = names.rbegin(); it != names.rend(); ++it) {
            scope = VString::dot(scope, "__DOT__", *it);
        }
        for (AstNode* actionp = actionsp; actionp; actionp = actionp->nextp()) {
            actionp->foreach([&](AstScopeName* const scopep) {
                if (!scopep->forFormat()) return;
                if (!scope.empty()) scopep->scopeAttr("__DOT__" + scope + scopep->scopeAttr());
                scopep->deferredFormat(true);
            });
        }
    }

    class DeferredActionSnapshotVisitor final : public VNVisitor {
        // Deferred immediate assertion action arguments are evaluated when the assertion
        // executes, not when its report is processed in the Observed region (IEEE 1800-2023
        // 16.4).  Replace each by-value actual with an automatic temporary and return the
        // declarations and assignments needed to initialize those temporaries.
        unsigned& m_counter;
        AstNode* m_declsp = nullptr;
        AstNode* m_samplesp = nullptr;

        void capture(AstNodeExpr* exprp) {
            if (!exprp) return;
            FileLine* const flp = exprp->fileline();
            AstNode* const parentp = exprp->backp();
            AstVar* const varp
                = new AstVar{flp, VVarType::BLOCKTEMP, "__VdeferredArg" + cvtToStr(m_counter++),
                             exprp->dtypep()};
            varp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
            exprp->unlinkFrBack();
            AstNodeExpr* const refp = new AstVarRef{flp, varp, VAccess::READ};
            if (AstArg* const argp = VN_CAST(parentp, Arg)) {
                argp->exprp(refp);
            } else if (AstSFormatArg* const formatp = VN_CAST(parentp, SFormatArg)) {
                formatp->exprp(refp);
            } else {
                exprp->v3fatalSrc("Deferred action snapshot expression has unexpected parent");
            }
            m_declsp = AstNode::addNext<AstNode, AstNode>(m_declsp, varp);
            m_samplesp = AstNode::addNext<AstNode, AstNode>(
                m_samplesp, new AstAssign{flp, new AstVarRef{flp, varp, VAccess::WRITE}, exprp});
        }

        void visit(AstNodeFTaskRef* nodep) override {
            if (!nodep->taskp()) {
                iterateChildren(nodep);
                return;
            }
            const V3TaskConnects connects
                = V3Task::taskConnects(nodep, nodep->taskp()->stmtsp(), nullptr, false);
            for (const V3TaskConnect& connect : connects) {
                AstVar* const portp = connect.first;
                AstArg* const argp = connect.second;
                if (!argp->exprp()) continue;
                if (portp->direction() == VDirection::INPUT) { capture(argp->exprp()); }
            }
        }
        void visit(AstIf* nodep) override {
            if (!(nodep->user1() && nodep->user2())) {
                iterateChildren(nodep);
                return;
            }

            // V3Assert inserted this pass/fail-action control gate.  Its value belongs to the
            // queued report, just like the action arguments; a later $assertpassoff or
            // $assertfailoff must not retroactively change an already processed assertion.
            FileLine* const flp = nodep->fileline();
            AstNodeExpr* const condp = nodep->condp()->unlinkFrBack();
            AstVar* const enabledp
                = new AstVar{flp, VVarType::BLOCKTEMP, "__VdeferredAction" + cvtToStr(m_counter++),
                             nodep->findBitDType()};
            enabledp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
            nodep->condp(new AstVarRef{flp, enabledp, VAccess::READ});
            m_declsp = AstNode::addNext<AstNode, AstNode>(m_declsp, enabledp);
            m_samplesp = AstNode::addNext<AstNode, AstNode>(
                m_samplesp,
                new AstAssign{flp, new AstVarRef{flp, enabledp, VAccess::WRITE}, condp});

            DeferredActionSnapshotVisitor thenSnapshot{nodep->thensp(), m_counter};
            DeferredActionSnapshotVisitor elseSnapshot{nodep->elsesp(), m_counter};
            if (AstNode* const declsp = thenSnapshot.unlinkDeclsp()) {
                m_declsp = AstNode::addNext<AstNode, AstNode>(m_declsp, declsp);
            }
            if (AstNode* const declsp = elseSnapshot.unlinkDeclsp()) {
                m_declsp = AstNode::addNext<AstNode, AstNode>(m_declsp, declsp);
            }
            AstNode* const thenSamplesp = thenSnapshot.unlinkSamplesp();
            AstNode* const elseSamplesp = elseSnapshot.unlinkSamplesp();
            if (thenSamplesp || elseSamplesp) {
                m_samplesp = AstNode::addNext<AstNode, AstNode>(
                    m_samplesp, new AstIf{flp, new AstVarRef{flp, enabledp, VAccess::READ},
                                          thenSamplesp, elseSamplesp});
            }
        }
        void visit(AstSFormatArg* nodep) override { capture(nodep->exprp()); }
        void visit(AstNode* nodep) override { iterateChildren(nodep); }

    public:
        DeferredActionSnapshotVisitor(AstNode* nodep, unsigned& counter)
            : m_counter{counter} {
            iterateAndNextNull(nodep);
        }
        AstNode* unlinkDeclsp() {
            AstNode* const nodep = m_declsp;
            m_declsp = nullptr;
            return nodep;
        }
        AstNode* unlinkSamplesp() {
            AstNode* const nodep = m_samplesp;
            m_samplesp = nullptr;
            return nodep;
        }
    };

    AstCStmt* newAssertionProcessGuard(FileLine* flp, const AstNodeCoverOrAssert* nodep) {
        AstCStmt* const guardp = new AstCStmt{flp};
        guardp->add("VlAssertionProcessGuard __VassertProcessGuard{");
        guardp->add("vlSymsp->_vm_contextp__, " + std::to_string(nodep->userType()) + ", "
                    + std::to_string(nodep->directive()) + ", &");
        guardp->add(new AstVarRef{flp, nodep->assertStateVarp(), VAccess::READ});
        guardp->add(", ");
        if (m_attemptVarp) {
            guardp->add("&");
            guardp->add(new AstVarRef{flp, m_attemptVarp, VAccess::READ});
        } else {
            guardp->add("nullptr");
        }
        guardp->add(", vlProcess};\n");
        return guardp;
    }

    void registerAssertionChildProcess(AstBegin* beginp, const AstNodeCoverOrAssert* nodep) {
        AstNode* guardedp = beginp->stmtsp();
        while (guardedp
               && (VN_IS(guardedp, Var) || VN_IS(guardedp, InitialStaticStmt)
                   || VN_IS(guardedp, InitialAutomaticStmt))) {
            guardedp = guardedp->nextp();
        }
        if (!guardedp) return;
        if (const AstAwaitObserved* const awaitp = VN_CAST(guardedp, AwaitObserved)) {
            // A detached Reactive action begins only after the evaluator has committed its
            // outcome. It is no longer a live assertion attempt and must neither keep the
            // attempt visible to Assertion VPI nor become a target of a later $assertkill.
            if (awaitp->reactive() && awaitp->committed()) return;
        }
        guardedp->unlinkFrBackWithNext();
        AstCStmt* const guardp = newAssertionProcessGuard(beginp->fileline(), nodep);
        AstNode::addNext<AstNode, AstNode>(guardp, guardedp);
        beginp->addStmtsp(guardp);
        beginp->setNeedProcess();
    }

    AstNodeStmt* assertBody(const AstNodeCoverOrAssert* nodep, AstNode* propp, AstNode* passsp,
                            AstNode* failsp) {
        if (AstPExpr* const pexprp = VN_CAST(propp, PExpr)) {
            if (nodep->userType() == VAssertType::EXPECT) {
                UASSERT_OBJ(!pexprp->finalp(), pexprp,
                            "Expect process cannot have a module finalizer");
                AstBegin* const bodyp = pexprp->bodyp()->unlinkFrBack();
                VL_DO_DANGLING2(pushDeletep(pexprp), pexprp, propp);
                return bodyp;
            }
            AstBegin* const bodyp = pexprp->bodyp()->unlinkFrBack();
            AstBegin* launchp = nullptr;
            if (isControlled(nodep->directive())) {
                FileLine* const flp = nodep->fileline();
                AstVar* const killp
                    = new AstVar{flp, VVarType::BLOCKTEMP,
                                 "__VassertProcessKill" + cvtToStr(m_modAssertProcessNum++),
                                 nodep->findUInt32DType()};
                killp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
                AstCExpr* const currentKillp
                    = assertCtlGetExpr(flp, "ASSERT_CTL_KILL", nodep->userType(),
                                       nodep->directive(), nodep->assertStateVarp(), 32);
                launchp = new AstBegin{flp, "", nullptr, true};
                launchp->addDeclsp(killp);
                launchp->addStmtsp(new AstAssign{flp, new AstVarRef{flp, killp, VAccess::WRITE},
                                                 currentKillp->cloneTree(false)});

                // A process-backed sequence producer may finish after publishing detached
                // endpoint consequences. Register every dynamic child branch with the same
                // assertion state so $assertkill remains effective after the parent unregisters.
                std::vector<AstBegin*> childBranches;
                bodyp->foreach([&](AstFork* forkp) {
                    for (AstBegin* branchp = forkp->forksp(); branchp;
                         branchp = VN_AS(branchp->nextp(), Begin)) {
                        childBranches.push_back(branchp);
                    }
                });
                for (AstBegin* const branchp : childBranches) {
                    registerAssertionChildProcess(branchp, nodep);
                }

                bodyp->setNeedProcess();
                AstCStmt* const guardp = newAssertionProcessGuard(flp, nodep);
                AstNode* guardedp = bodyp->stmtsp();
                while (guardedp
                       && (VN_IS(guardedp, Var) || VN_IS(guardedp, InitialStaticStmt)
                           || VN_IS(guardedp, InitialAutomaticStmt))) {
                    guardedp = guardedp->nextp();
                }
                if (guardedp) {
                    guardedp->unlinkFrBackWithNext();
                    AstNode::addNext<AstNode, AstNode>(guardp, guardedp);
                    guardedp = guardp;
                } else {
                    guardedp = guardp;
                }
                bodyp->addStmtsp(new AstIf{
                    flp, new AstEq{flp, new AstVarRef{flp, killp, VAccess::READ}, currentKillp},
                    guardedp});
            }
            AstFork* const forkp = new AstFork{nodep->fileline(), VJoinType::JOIN_NONE};
            forkp->addForksp(bodyp);
            if (launchp) launchp->addStmtsp(forkp);
            if (AstNodeStmt* const finalp = pexprp->finalp()) {
                if (!m_finalp) {
                    m_finalp = new AstFinal{m_modp->fileline(), finalp->unlinkFrBack()};
                    m_modp->addStmtsp(m_finalp);
                } else {
                    m_finalp->addStmtsp(finalp->unlinkFrBack());
                }
            }
            VL_DO_DANGLING2(pushDeletep(pexprp), pexprp, propp);
            return launchp ? launchp : static_cast<AstNodeStmt*>(forkp);
        }

        if (nodep->userType() == VAssertType::OBSERVED_DEFERRED_IMMEDIATE
            && v3Global.opt.timing().isSetTrue()) {
            FileLine* const flp = nodep->fileline();
            preserveDeferredFormatScope(nodep, passsp);
            preserveDeferredFormatScope(nodep, failsp);
            AstVar* const resultp
                = new AstVar{flp, VVarType::BLOCKTEMP,
                             "__Vdeferred" + cvtToStr(m_modDeferredNum++), nodep->findBitDType()};
            resultp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
            AstAssign* const samplep = new AstAssign{
                flp, new AstVarRef{flp, resultp, VAccess::WRITE}, VN_AS(propp, NodeExpr)};
            AstVar* killp = nullptr;
            AstAssign* sampleKillp = nullptr;
            if (isControlled(nodep->directive())) {
                killp = new AstVar{flp, VVarType::BLOCKTEMP,
                                   "__VdeferredKill" + cvtToStr(m_modDeferredArgNum++),
                                   nodep->findUInt32DType()};
                killp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
                AstCExpr* const currentp
                    = assertCtlGetExpr(flp, "ASSERT_CTL_KILL", nodep->userType(),
                                       nodep->directive(), nodep->assertStateVarp(), 32);
                sampleKillp
                    = new AstAssign{flp, new AstVarRef{flp, killp, VAccess::WRITE}, currentp};
            }
            DeferredActionSnapshotVisitor passSnapshot{passsp, m_modDeferredArgNum};
            DeferredActionSnapshotVisitor failSnapshot{failsp, m_modDeferredArgNum};
            AstNode* const passSamplesp = passSnapshot.unlinkSamplesp();
            AstNode* const failSamplesp = failSnapshot.unlinkSamplesp();
            AstNode* const actionSamplesp
                = (passSamplesp || failSamplesp)
                      ? static_cast<AstNode*>(
                            assertCond(nodep, new AstVarRef{flp, resultp, VAccess::READ},
                                       passSamplesp, failSamplesp))
                      : nullptr;
            AstNodeStmt* reportp
                = assertCond(nodep, new AstVarRef{flp, resultp, VAccess::READ},
                             prependAssertEvent(flp, nodep->assertStateVarp(), "SUCCESS", passsp,
                                                m_attemptVarp),
                             prependAssertEvent(flp, nodep->assertStateVarp(), "FAILURE", failsp,
                                                m_attemptVarp));
            if (killp) {
                AstCExpr* const currentp
                    = assertCtlGetExpr(flp, "ASSERT_CTL_KILL", nodep->userType(),
                                       nodep->directive(), nodep->assertStateVarp(), 32);
                reportp = new AstIf{
                    flp, new AstEq{flp, new AstVarRef{flp, killp, VAccess::READ}, currentp},
                    reportp};
            }
            AstBegin* const branchp = new AstBegin{flp, "", new AstAwaitObserved{flp, true}, true};
            branchp->addStmtsp(reportp);
            AstFork* const forkp = new AstFork{flp, VJoinType::JOIN_NONE};
            forkp->immediateStart(true);
            forkp->deferredReport(true);
            // A module assertion item has a synthetic AstAlways wrapper but no dynamically
            // executing parent process.  A source procedural always is a real process and its
            // pending reports must still participate in process flush semantics.
            const AstAlways* const alwaysp = VN_CAST(m_procedurep, Always);
            forkp->deferredParent(m_ftaskp
                                  || (m_procedurep && !(alwaysp && alwaysp->assertionItem())));
            forkp->addForksp(branchp);
            AstBegin* const beginp = new AstBegin{flp, "", resultp, true};
            beginp->addDeclsp(killp);
            beginp->addDeclsp(passSnapshot.unlinkDeclsp());
            beginp->addDeclsp(failSnapshot.unlinkDeclsp());
            beginp->addStmtsp(samplep);
            beginp->addStmtsp(sampleKillp);
            beginp->addStmtsp(actionSamplesp);
            beginp->addStmtsp(forkp);
            return beginp;
        }

        FileLine* const flp = nodep->fileline();
        AstNode* passBodyp
            = prependAssertEvent(flp, nodep->assertStateVarp(), "SUCCESS", passsp, m_attemptVarp);
        AstNode* failBodyp
            = prependAssertEvent(flp, nodep->assertStateVarp(), "FAILURE", failsp, m_attemptVarp);
        passBodyp = prependAssertStep(flp, nodep->assertStateVarp(), m_attemptVarp, true, 0, 1,
                                      passBodyp);
        failBodyp = prependAssertStep(flp, nodep->assertStateVarp(), m_attemptVarp, false, 0, 1,
                                      failBodyp);
        return assertCond(nodep, VN_AS(propp, NodeExpr), passBodyp, failBodyp);
    }

    AstNodeStmt* newFireAssertUnchecked(const AstNodeStmt* nodep, const string& message,
                                        AstNodeExpr* exprsp = nullptr) {
        // Like newFireAssert() but omits the asserts-on check
        AstDisplay* const dispp
            = new AstDisplay{nodep->fileline(), VDisplayType::DT_ERROR, message, nullptr, nullptr};
        dispp->fmtp()->timeunit(m_modp->timeunit());
        AstNodeStmt* const bodysp = dispp;
        replaceDisplay(dispp, "%%Error");  // Convert to standard DISPLAY format
        if (exprsp) dispp->fmtp()->exprsp()->addNext(exprsp);
        if (v3Global.opt.stopFail()) bodysp->addNext(new AstStop{nodep->fileline(), false});
        return bodysp;
    }

    AstNodeStmt* newFireAssert(const AstNodeStmt* nodep, VAssertDirectiveType directiveType,
                               VAssertType assertType, const string& message,
                               AstNodeExpr* exprsp = nullptr, AstVar* statep = nullptr) {
        AstNodeStmt* bodysp = newFireAssertUnchecked(nodep, message, exprsp);
        bodysp = newIfAssertOn(bodysp, directiveType, assertType, statep);
        return bodysp;
    }

    AstVar* newImplicitAssertState(const AstNodeStmt* nodep, VAssertType assertType) {
        UASSERT_OBJ(m_modp, nodep, "Implicit assertion must be underneath a module-like scope");
        v3Global.setUsesAssertionState();
        const unsigned number = m_modImplicitAssertNum++;
        const VVarType varType = VN_IS(m_modp, Class) ? VVarType::MEMBER : VVarType::MODULETEMP;
        AstVar* const statep
            = new AstVar{nodep->fileline(), varType, "__VassertStateImplicit" + cvtToStr(number),
                         assertionStateDType(nodep->fileline())};
        statep->lifetime(VLifetime::STATIC_EXPLICIT);
        statep->isInternal(true);
        statep->noCReset(true);
        statep->noReset(true);
        m_modp->addStmtsp(statep);
        AstAssertCtlState* const metap = new AstAssertCtlState{
            nodep->fileline(), statep, "__VimplicitAssertion" + cvtToStr(number), assertType,
            VAssertDirectiveType::ASSERT};
        metap->exactAttemptEvents(false);
        metap->exactStepEvents(false);
        m_modp->addStmtsp(metap);
        return statep;
    }

    AstVar* createDelayedVar(const std::string& name, AstAlways* alwaysp, AstNodeExpr* exprp) {
        FileLine* const flp = exprp->fileline();
        AstVar* const varp = new AstVar{flp, VVarType::MODULETEMP, name, exprp->dtypep()};
        // This is persistent sampled-value state updated by a module-level NBA.
        // In particular, a timed fork must read its current value after resuming,
        // rather than capture the value present when the fork was spawned.
        varp->lifetime(VLifetime::STATIC_EXPLICIT);
        m_modp->addStmtsp(varp);
        ++m_statPastVars;
        // Actually set the delayed value
        AstNodeExpr* const lhsp = new AstVarRef{flp, varp, VAccess::WRITE};
        AstAssignDly* const assignp = new AstAssignDly{flp, lhsp, exprp};
        if (!alwaysp->stmtsp()) {
            alwaysp->addStmtsp(assignp);
        } else {
            alwaysp->stmtsp()->addHereThisAsNext(assignp);
        }
        return varp;
    }

    AstAlways* getDelayedAlways(AstNodeExpr* exprp, AstSenTree* senTreep) {
        AstAlways*& alwayspr = m_modExpr2Sen2DelayedAlwaysp[*exprp][*senTreep];
        if (!alwayspr) {
            FileLine* const flp = exprp->fileline();
            // Create the always block that computes the delayed values
            alwayspr = new AstAlways{flp, VAlwaysKwd::ALWAYS, senTreep, nullptr};
            m_modp->addStmtsp(alwayspr);
            // Create the once-delayed variable
            const std::string name = "_Vpast_" + cvtToStr(m_modPastNum++) + "_1";
            AstVar* const varp = createDelayedVar(name, alwayspr, exprp);
            // Add it to delayed variable vector
            m_delayed(alwayspr).emplace_back(varp);
        } else {
            // Reusing exiting, not needed
            VL_DO_DANGLING(pushDeletep(exprp), exprp);
            VL_DO_DANGLING(pushDeletep(senTreep), senTreep);
        }
        return alwayspr;
    }

    AstNodeExpr* getPastValue(AstNodeExpr* exprp, AstSenTree* senTreep, uint32_t ticks,
                              AstNodeExpr* gatep, bool validityPipeline = false) {
        UASSERT_OBJ(ticks > 0, exprp, "Delay must be > 0");
        const bool resettable = v3Global.opt.vpi() && m_assertp && m_assertp->assertStateVarp()
                                && isControlled(m_assertp->directive());
        AstNodeExpr* const resetExprp
            = resettable && !validityPipeline ? exprp->cloneTree(false) : nullptr;
        AstNodeExpr* const resetGatep
            = resettable && !validityPipeline && gatep ? gatep->cloneTree(false) : nullptr;
        AstAlways* const alwaysp
            = (gatep || resettable || validityPipeline)
                  ? new AstAlways{exprp->fileline(), VAlwaysKwd::ALWAYS, senTreep, nullptr}
                  : getDelayedAlways(exprp, senTreep);
        if (gatep || resettable || validityPipeline) {
            m_modp->addStmtsp(alwaysp);
            const std::string name = "_Vpast_" + cvtToStr(m_modPastNum++) + "_1";
            AstVar* const varp = createDelayedVar(name, alwaysp, exprp);
            m_delayed(alwaysp).emplace_back(varp);
        }
        std::vector<AstVar*>& delayedr = m_delayed(alwaysp);
        // Ensure the required delay exists
        while (delayedr.size() < ticks) {
            AstVar* const firstp = delayedr.front();
            FileLine* const flp = firstp->fileline();
            // Create once more delayed value
            std::string name = firstp->name();
            name.resize(name.size() - 1);
            name += std::to_string(delayedr.size() + 1);
            AstNodeExpr* const prevp = new AstVarRef{flp, delayedr.back(), VAccess::READ};
            AstVar* const varp = createDelayedVar(name, alwaysp, prevp);
            // Add it to delayed variable vector
            delayedr.emplace_back(varp);
        }
        if (resettable) {
            FileLine* const flp = alwaysp->fileline();
            AstNode* updatesp = alwaysp->stmtsp()->unlinkFrBackWithNext();
            if (gatep) updatesp = new AstIf{gatep->fileline(), gatep, updatesp};

            AstVar* const resetAckp = new AstVar{flp, VVarType::MODULETEMP,
                                                 "__VassertResetPast" + cvtToStr(m_modPastNum++),
                                                 m_assertp->findUInt32DType()};
            resetAckp->lifetime(VLifetime::STATIC_EXPLICIT);
            m_modp->addStmtsp(resetAckp);
            AstCExpr* const currentResetp
                = assertCtlGetExpr(flp, "ASSERT_CTL_RESET", m_assertp->userType(),
                                   m_assertp->directive(), m_assertp->assertStateVarp(), 32);
            AstNode* resetsp = new AstAssignDly{flp, new AstVarRef{flp, resetAckp, VAccess::WRITE},
                                                currentResetp->cloneTree(false)};
            for (size_t i = 0; i < delayedr.size(); ++i) {
                AstVar* const varp = delayedr[i];
                AstNodeExpr* valuep = new AstConst{flp, AstConst::DTyped{}, varp->dtypep()};
                if (i == 0 && !validityPipeline) {
                    if (resetGatep) {
                        valuep
                            = new AstCond{flp, resetGatep, resetExprp,
                                          new AstConst{flp, AstConst::DTyped{}, varp->dtypep()}};
                    } else {
                        valuep = resetExprp;
                    }
                }
                resetsp = AstNode::addNext<AstNode, AstNode>(
                    resetsp,
                    new AstAssignDly{flp, new AstVarRef{flp, varp, VAccess::WRITE}, valuep});
            }
            alwaysp->addStmtsp(new AstIf{
                flp, new AstNeq{flp, new AstVarRef{flp, resetAckp, VAccess::READ}, currentResetp},
                resetsp, updatesp});
            AstNodeExpr* const resultp = new AstCond{
                flp,
                new AstEq{flp, new AstVarRef{flp, resetAckp, VAccess::READ},
                          assertCtlGetExpr(flp, "ASSERT_CTL_RESET", m_assertp->userType(),
                                           m_assertp->directive(), m_assertp->assertStateVarp(),
                                           32)},
                new AstVarRef{exprp->fileline(), delayedr.at(ticks - 1), VAccess::READ},
                new AstConst{flp, AstConst::DTyped{}, delayedr.at(ticks - 1)->dtypep()}};
            return resultp;
        }
        if (gatep) {
            AstNode* const updatesp = alwaysp->stmtsp()->unlinkFrBackWithNext();
            alwaysp->addStmtsp(new AstIf{gatep->fileline(), gatep, updatesp});
        }
        // Return a reference to the appropriately delayed variable
        return new AstVarRef{exprp->fileline(), delayedr.at(ticks - 1), VAccess::READ};
    }

    void visitAssertionIterate(AstNodeCoverOrAssert* nodep, AstNode* failsp) {
        { AssertDeFutureVisitor{nodep->propp(), m_modp, m_modPastNum++}; }

        iterateAndNextNull(nodep->sentreep());
        if (AstAssert* const assertp = VN_CAST(nodep, Assert)) {
            iterateAndNextNull(assertp->failsp());
        } else if (AstAssertIntrinsic* const assertp = VN_CAST(nodep, AssertIntrinsic)) {
            iterateAndNextNull(assertp->failsp());
        } else if (AstCover* const coverp = VN_CAST(nodep, Cover)) {
            iterateAndNextNull(coverp->coverincsp());
        } else if (!VN_IS(nodep, Restrict)) {
            nodep->v3fatalSrc("Unhandled assert type");
        }
        iterateAndNextNull(nodep->passsp());
        AstSenTree* sentreep = nodep->sentreep();
        const bool isExpect = nodep->userType() == VAssertType::EXPECT;
        if (nodep->immediate()) {
            UASSERT_OBJ(!sentreep, nodep, "Immediate assertions don't have sensitivity");
        } else {
            UASSERT_OBJ(sentreep, nodep, "Concurrent assertions must have sensitivity");
            sentreep->unlinkFrBack();
            // An inferred clock is the enclosing procedure's current sampling event, so the
            // assertion body executes in place.  A procedural assertion with an explicit clock
            // instead registers a new attempt which must retain this sensitivity below.
            if (m_procedurep && nodep->senFromAlways() && !isExpect) {
                VL_DO_DANGLING(pushDeletep(sentreep), sentreep);
            }
        }
        //
        const string& message = nodep->name();
        AstNode* passsp = nodep->passsp();
        if (passsp) passsp->unlinkFrBackWithNext();
        if (AstAssert* const assertp = VN_CAST(nodep, Assert)) {
            failsp = assertp->failsp();
        } else if (AstAssertIntrinsic* const assertp = VN_CAST(nodep, AssertIntrinsic)) {
            failsp = assertp->failsp();
        }
        if (failsp) failsp->unlinkFrBackWithNext();

        bool selfDestruct = false;
        bool passspGated = false;
        const AstCover* const coverp = VN_CAST(nodep, Cover);
        // A sequence event control is not an assertion directive; no assertion control
        const bool seqEvent = coverp && coverp->isSeqEvent();
        if (coverp) {
            ++m_statCover;
            if (seqEvent) {
                // Keep the event-fire action, with no coverage bucket
            } else if (!v3Global.opt.coverageUser()) {
                selfDestruct = true;
            } else {
                // V3Coverage assigned us a bucket to increment.
                AstCoverInc* const covincp = VN_AS(coverp->coverincsp(), CoverInc);
                UASSERT_OBJ(covincp, coverp, "Missing AstCoverInc under assertion");
                covincp->unlinkFrBackWithNext();  // next() might have  AstAssign for trace
                if (message != "") covincp->declp()->comment(message);
                if (passsp) {
                    passsp = newIfAssertPassOn(passsp, nodep->directive(), nodep->userType(),
                                               /*vacuous=*/false, nodep->assertStateVarp());
                    passspGated = true;
                    passsp = AstNode::addNext<AstNode, AstNode>(covincp, passsp);
                } else {
                    passsp = covincp;
                }
            }
        } else if (VN_IS(nodep, Assert) || VN_IS(nodep, AssertIntrinsic)) {
            if (nodep->immediate()) {
                ++m_statAsImm;
            } else {
                ++m_statAsNotImm;
            }
            if (!passsp && !failsp)
                failsp = newFireAssertUnchecked(
                    nodep, VN_IS(nodep, AssertIntrinsic) ? "'$cast' failed." : "'assert' failed.");
        } else {
            nodep->v3fatalSrc("Unknown node type");
        }

        VL_RESTORER(m_passsp);
        VL_RESTORER(m_failsp);
        VL_RESTORER(m_assertp);
        VL_RESTORER(m_attemptVarp);
        m_passsp = passsp;
        m_failsp = failsp;
        m_assertp = nodep;
        AstVar* attemptp = nullptr;
        if (v3Global.opt.vpi() && nodep->assertCtlStatep()
            && nodep->assertCtlStatep()->exactAttemptEvents()) {
            attemptp = new AstVar{nodep->fileline(), VVarType::BLOCKTEMP,
                                  "__VassertAttempt" + cvtToStr(m_modAssertAttemptNum++),
                                  assertionAttemptDType(nodep->fileline())};
            attemptp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
        }
        m_attemptVarp = attemptp;
        iterate(nodep->propp());

        AstNode* propExprp;
        AstNodeExpr* disablep = nullptr;
        if (AstPropSpec* const specp = VN_CAST(nodep->propp(), PropSpec)) {
            propExprp = specp->propp()->unlinkFrBack();
            if (specp->disablep()) disablep = specp->disablep()->unlinkFrBack();
        } else {
            propExprp = nodep->propp()->unlinkFrBack();
        }
        if (AstNodeExpr* const exprp = VN_CAST(propExprp, NodeExpr)) {
            propExprp = normalizeFourStatePredicate(exprp);
        }
        if (disablep) disablep = normalizeFourStatePredicate(disablep);
        FileLine* const flp = nodep->fileline();
        bool passspAlreadyGated = false;
        if (passsp && VN_IS(passsp, If)) passspAlreadyGated = VN_AS(passsp, If)->user1();
        if (passsp && !passspGated && !passspAlreadyGated && !VN_IS(propExprp, PExpr)
            && !seqEvent) {
            passsp = newIfAssertPassOn(passsp, nodep->directive(), nodep->userType(),
                                       /*vacuous=*/false, nodep->assertStateVarp());
        }
        if (failsp && !VN_IS(propExprp, PExpr)) {
            failsp = newIfAssertFailOn(failsp, nodep->directive(), nodep->userType(),
                                       nodep->assertStateVarp());
        }
        AstNode* bodysp = assertBody(nodep, propExprp, passsp, failsp);
        if (attemptp) {
            bodysp = AstNode::addNext<AstNode, AstNode>(
                newAssertAttempt(flp, nodep->assertStateVarp(), attemptp), bodysp);
        } else {
            bodysp = prependAssertEvent(flp, nodep->assertStateVarp(), "ATTEMPT", bodysp);
        }
        if (disablep) {
            bodysp = new AstIf{flp, new AstLogNot{flp, disablep}, bodysp,
                               newAssertEvent(flp, nodep->assertStateVarp(), "DISABLE")};
        }
        if (attemptp) {
            AstBegin* const beginp = new AstBegin{flp, "", nullptr, true};
            beginp->addDeclsp(attemptp);
            beginp->addStmtsp(bodysp);
            bodysp = beginp;
        }
        // Add assertOn check last, for better combining
        if (!seqEvent) {
            bodysp = newIfAssertOn(bodysp, nodep->directive(), nodep->userType(),
                                   nodep->assertStateVarp());
        }
        if (sentreep) {
            if (isExpect) {
                // IEEE 1800-2023 16.17: expect starts one attempt at the next property clock and
                // blocks its caller until that attempt succeeds or fails.
                bodysp = new AstEventControl{flp, sentreep, bodysp};
            } else if (m_ftaskp || (m_procedurep && !nodep->senFromAlways())) {
                // A procedural concurrent assertion with an explicit clock is activated once
                // each time execution reaches the statement (IEEE 1800-2023 16.14.6.1). Keep
                // it in a detached process so V3Fork captures automatic arguments and locals
                // for this activation. A permanent AstAlways would start without execution of
                // the containing task/procedure and would merge independent activations.
                //
                // Snapshot each automatic value before spawning the process. A fork_join_none
                // child does not begin until its parent yields or terminates, so relying on the
                // later V3Fork by-value capture is too late: a statement following this
                // assertion may already have changed the source local. Module/class storage is
                // deliberately not copied and remains sampled at the assertion clock.
                std::set<const AstVar*> assertionLocalVars;
                bodysp->foreach(
                    [&](const AstVar* const varp) { assertionLocalVars.emplace(varp); });
                std::unordered_map<const AstVar*, AstVar*> captureMap;
                std::vector<std::pair<AstVar*, AstVar*>> captures;
                const auto captureRefs = [&](AstNode* const rootp) {
                    if (!rootp) return;
                    rootp->foreach([&](AstNodeVarRef* const refp) {
                        AstVar* const sourcep = refp->varp();
                        if (!sourcep || !sourcep->lifetime().isAutomatic()
                            || sourcep->isClassMember() || assertionLocalVars.count(sourcep)) {
                            return;
                        }
                        auto inserted = captureMap.emplace(sourcep, nullptr);
                        AstVar*& capturedpr = inserted.first->second;
                        if (inserted.second) {
                            capturedpr = new AstVar{refp->fileline(), VVarType::BLOCKTEMP,
                                                    "__VassertCapture"
                                                        + cvtToStr(m_modProceduralCaptureNum++),
                                                    sourcep};
                            capturedpr->origName(sourcep->origName().empty()
                                                     ? sourcep->name()
                                                     : sourcep->origName());
                            capturedpr->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
                            captures.emplace_back(sourcep, capturedpr);
                        }
                        refp->varp(capturedpr);
                    });
                };
                captureRefs(bodysp);
                captureRefs(sentreep);
                AstEventControl* const controlp = new AstEventControl{flp, sentreep, bodysp};
                AstFork* const forkp = new AstFork{flp, VJoinType::JOIN_NONE};
                forkp->addForksp(new AstBegin{flp, "", controlp, false});
                if (captures.empty()) {
                    bodysp = forkp;
                } else {
                    AstBegin* const activationp = new AstBegin{flp, "", nullptr, true};
                    for (const auto& capture : captures) {
                        activationp->addDeclsp(capture.second);
                        activationp->addStmtsp(
                            new AstAssign{flp, new AstVarRef{flp, capture.second, VAccess::WRITE},
                                          new AstVarRef{flp, capture.first, VAccess::READ}});
                    }
                    activationp->addStmtsp(forkp);
                    bodysp = activationp;
                }
            } else {
                bodysp = new AstAlways{flp, VAlwaysKwd::ALWAYS, sentreep, bodysp};
            }
        }

        if (passsp && !passsp->backp()) VL_DO_DANGLING(pushDeletep(passsp), passsp);
        if (failsp && !failsp->backp()) VL_DO_DANGLING(pushDeletep(failsp), failsp);

        // Install it
        if (selfDestruct) {
            // Delete it after making the tree.  This way we can tell the user
            // if it wasn't constructed nicely or has other errors without needing --coverage.
            VL_DO_DANGLING(bodysp->deleteTree(), bodysp);
            nodep->unlinkFrBack();
        } else {
            nodep->replaceWith(bodysp);
        }
        // Bye
        VL_DO_DANGLING(pushDeletep(nodep), nodep);
    }

    bool isEmptyStmt(AstNode* nodep) {
        if (!nodep) return true;
        if (AstBegin* const beginp = VN_CAST(nodep, Begin)) {
            if (beginp->declsp()) return false;
            for (AstNode* stmtp = beginp->stmtsp(); stmtp; stmtp = stmtp->nextp()) {
                if (!isEmptyStmt(stmtp)) return false;
            }
            return true;
        }
        return false;
    }

    // VISITORS
    void visit(AstIf* nodep) override {
        if (!nodep->user1SetOnce()) {
            if (nodep->uniquePragma() || nodep->unique0Pragma()) {
                const AstNodeIf* ifp = nodep;
                AstNodeExpr* propp = nullptr;
                bool hasDefaultElse = false;
                do {
                    // If this statement ends with 'else if', then nextIf will point to the
                    // nextIf statement.  Otherwise it will be null.
                    const AstNodeIf* const nextifp = dynamic_cast<AstNodeIf*>(ifp->elsesp());
                    iterateAndNextNull(ifp->condp());

                    // Recurse into the true case.
                    iterateAndNextNull(ifp->thensp());

                    // If the last else is not an else if, recurse into that too.
                    if (ifp->elsesp() && !nextifp) {  //
                        iterateAndNextNull(ifp->elsesp());
                    }

                    // Build a bitmask of the true predicates
                    AstNodeExpr* const predp = ifp->condp()->cloneTreePure(false);
                    if (propp) {
                        propp = new AstConcat{nodep->fileline(), predp, propp};
                    } else {
                        propp = predp;
                    }

                    // Record if this ends with an 'else' that does not have an if
                    if (ifp->elsesp() && !nextifp) hasDefaultElse = true;

                    ifp = nextifp;
                } while (ifp);

                AstIf* const newifp = nodep->cloneTree(false);
                const bool allow_none = nodep->unique0Pragma();

                // Empty case means no property
                if (!propp) propp = new AstConst{nodep->fileline(), AstConst::BitFalse{}};

                // Note: if this ends with an 'else', then we don't need to validate that one of
                // the predicates evaluates to true.
                AstNodeExpr* const ohot
                    = ((allow_none || hasDefaultElse)
                           ? static_cast<AstNodeExpr*>(new AstOneHot0{nodep->fileline(), propp})
                           : static_cast<AstNodeExpr*>(new AstOneHot{nodep->fileline(), propp}));
                const VAssertType assertType
                    = nodep->uniquePragma() ? VAssertType::UNIQUE : VAssertType::UNIQUE0;
                AstVar* const statep = newImplicitAssertState(nodep, assertType);
                AstIf* const checkifp = new AstIf{
                    nodep->fileline(), new AstLogNot{nodep->fileline(), ohot},
                    newFireAssert(nodep, VAssertDirectiveType::VIOLATION_IF, assertType,
                                  "'unique if' statement violated", nullptr, statep),
                    newifp};
                checkifp->isBoundsCheck(true);  // To avoid LATCH warning
                checkifp->branchPred(VBranchPred::BP_UNLIKELY);
                nodep->replaceWith(checkifp);
                VL_DO_DANGLING(pushDeletep(nodep), nodep);
                return;
            }
            if (nodep->priorityPragma()) {
                iterateChildren(nodep);
                AstIf* tailp = nodep;
                while (AstIf* const nextp = VN_CAST(tailp->elsesp(), If)) tailp = nextp;
                if (!tailp->elsesp()) {
                    AstVar* const statep = newImplicitAssertState(nodep, VAssertType::PRIORITY);
                    tailp->addElsesp(newFireAssert(
                        nodep, VAssertDirectiveType::VIOLATION_IF, VAssertType::PRIORITY,
                        "'priority if' statement violated", nullptr, statep));
                }
                return;
            }
        }

        iterateChildren(nodep);

        if (nodep->user2()) {
            // Combine consecutive assertOn checks if possible
            if (AstIf* const backp = VN_CAST(nodep->backp(), If)) {
                if (backp->nextp() == nodep  //
                    && backp->user2()  //
                    && backp->condp()->sameTree(nodep->condp())) {
                    ++m_statAssertOnCombined;
                    backp->addThensp(nodep->thensp()->unlinkFrBackWithNext());
                    nodep->unlinkFrBack();
                    VL_DO_DANGLING(pushDeletep(nodep), nodep);
                    return;
                }
            }
            // Combine nested assertOn checks if possible
            if (nodep->thensp() && !nodep->thensp()->nextp() && isEmptyStmt(nodep->elsesp())) {
                AstIf* const checkp = VN_CAST(nodep->thensp(), If);
                if (checkp  //
                    && checkp->user2()  //
                    && checkp->condp()->sameTree(nodep->condp())) {
                    ++m_statAssertOnCombined;
                    nodep->addThensp(checkp->thensp()->unlinkFrBackWithNext());
                    VL_DO_DANGLING(pushDeletep(checkp->unlinkFrBack()), checkp);
                    return;
                }
            }
            return;
        }

        // Swap assertOn check with single statement 'if' statement to bubble up for combining
        // Note we can't just swap the conditions as they two Ifs have different flags,
        // so swapping the Ifs themeselves then swapping back the bodies.
        if (nodep->condp()->isPure()) {
            if (nodep->thensp() && !nodep->thensp()->nextp() && isEmptyStmt(nodep->elsesp())) {
                AstIf* const checkp = VN_CAST(nodep->thensp(), If);
                if (checkp && checkp->user2()) {
                    ++m_statAssertOnHoisted;
                    nodep->replaceWith(checkp->unlinkFrBack());
                    nodep->addThensp(checkp->thensp()->unlinkFrBackWithNext());
                    checkp->addThensp(nodep);
                    return;
                }
            }
            if (nodep->elsesp() && !nodep->elsesp()->nextp() && isEmptyStmt(nodep->thensp())) {
                AstIf* const checkp = VN_CAST(nodep->elsesp(), If);
                if (checkp && checkp->user2()) {
                    ++m_statAssertOnHoisted;
                    nodep->replaceWith(checkp->unlinkFrBack());
                    nodep->addElsesp(checkp->thensp()->unlinkFrBackWithNext());
                    checkp->addThensp(nodep);
                    return;
                }
            }
        }
    }

    //========== Case assertions
    static AstConst* newCaseWildcardBit(FileLine* const flp, const bool z) {
        V3Number value{flp, 1, 0};
        if (z) {
            value.setAllBitsZ();
        } else {
            value.setAllBitsX();
        }
        return new AstConst{flp, value};
    }

    static AstNodeExpr* newWildcardCaseMatch(const AstCase* const casep,
                                             const AstNodeExpr* const lhsp,
                                             const AstNodeExpr* const rhsp) {
        UASSERT_OBJ(casep->casex() || casep->casez(), casep, "Expected a wildcard case statement");
        FileLine* const flp = rhsp->fileline();
        AstNodeExpr* resultp = nullptr;
        for (int bit = 0; bit < lhsp->width(); ++bit) {
            const auto selectBit = [flp, bit](const AstNodeExpr* const exprp) {
                return new AstSel{flp, const_cast<AstNodeExpr*>(exprp)->cloneTreePure(false), bit,
                                  1};
            };
            const auto isWildcard = [&](const AstNodeExpr* const exprp) {
                AstNodeExpr* const zp
                    = new AstEqCase{flp, selectBit(exprp), newCaseWildcardBit(flp, true)};
                if (casep->casez()) return zp;
                return static_cast<AstNodeExpr*>(new AstLogOr{
                    flp, zp,
                    new AstEqCase{flp, selectBit(exprp), newCaseWildcardBit(flp, false)}});
            };
            AstNodeExpr* const bitMatchp
                = new AstLogOr{flp, new AstEqCase{flp, selectBit(lhsp), selectBit(rhsp)},
                               new AstLogOr{flp, isWildcard(lhsp), isWildcard(rhsp)}};
            resultp = resultp ? static_cast<AstNodeExpr*>(new AstLogAnd{flp, resultp, bitMatchp})
                              : bitMatchp;
        }
        UASSERT_OBJ(resultp, casep, "Wildcard case expression must have nonzero width");
        return resultp;
    }

    void visit(AstCase* nodep) override {
        // Introduce temporary variable for AstCase if needed - it is done here and not in V3Case
        // because this phase is before V3Scope and V3Case is not. Doing it before V3Scope ensures
        // that V3Scope will take care of a scope creation
        // We also need to do it before V3Begin, co that pragmas like `unique0` also work correctly
        if (!nodep->exprp()->isPure()) {
            ++m_statLiftedCaseExprs;
            FileLine* const fl = nodep->exprp()->fileline();
            const string name = v3Global.opt.outputGroupsLibrary() > 0
                                    ? m_caseTempNames.getStable(nodep)
                                    : m_caseTempNames.get(nodep);
            AstVar* const varp
                = new AstVar{fl, VVarType::BLOCKTEMP, name, nodep->exprp()->dtypep()};
            AstNodeExpr* const origp = nodep->exprp()->unlinkFrBack();
            nodep->addHereThisAsNext(
                new AstAssign{fl, new AstVarRef{fl, varp, VAccess::WRITE}, origp});
            nodep->exprp(new AstVarRef{fl, varp, VAccess::READ});
            if (m_ftaskp) {
                varp->funcLocal(true);
                varp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
                m_ftaskp->stmtsp()->addHereThisAsNext(varp);
            } else {
                m_modp->stmtsp()->addHereThisAsNext(varp);
            }
            VIsCached::clearCacheTree();
        }
        iterateChildren(nodep);
        if (!nodep->user1SetOnce()) {
            bool has_default = false;
            for (AstCaseItem* itemp = nodep->itemsp(); itemp;
                 itemp = VN_AS(itemp->nextp(), CaseItem)) {
                if (itemp->isDefault()) has_default = true;
            }
            const AstNodeDType* exprDtypep = nodep->exprp()->dtypep()->skipRefp();

            VAssertType assertType = VAssertType::INTERNAL;
            if (nodep->priorityPragma()) {
                assertType = VAssertType::PRIORITY;
            } else if (nodep->uniquePragma()) {
                assertType = VAssertType::UNIQUE;
            } else if (nodep->unique0Pragma()) {
                assertType = VAssertType::UNIQUE0;
            }
            AstVar* const statep = assertType == VAssertType::INTERNAL
                                       ? nullptr
                                       : newImplicitAssertState(nodep, assertType);

            string valFmt;
            if (exprDtypep->isIntegralOrPacked())
                valFmt = " for '" + cvtToStr(exprDtypep->widthMin()) + "'h%X'";
            if (nodep->fullPragma() || nodep->priorityPragma()) {
                // Need to add a default if there isn't one already
                ++m_statAsFull;
                if (!has_default) {
                    nodep->addItemsp(new AstCaseItem{
                        nodep->fileline(), nullptr /*DEFAULT*/,
                        newFireAssert(nodep, VAssertDirectiveType::VIOLATION_CASE, assertType,
                                      nodep->pragmaString() + ", but non-match found" + valFmt,
                                      valFmt.empty() ? nullptr
                                                     : nodep->exprp()->cloneTreePure(false),
                                      statep)});
                }
            }
            if (nodep->parallelPragma() || nodep->uniquePragma() || nodep->unique0Pragma()) {
                // Need to check that one, and only one of the case items match at any moment
                // If there's a default, we allow none to match, else exactly one must match
                ++m_statAsFull;
                if (!has_default && !nodep->itemsp()) {
                    // Not parallel, but harmlessly so.
                } else {
                    AstNodeExpr* propp = nullptr;
                    for (AstCaseItem* itemp = nodep->itemsp(); itemp;
                         itemp = VN_AS(itemp->nextp(), CaseItem)) {
                        AstNodeExpr* itembitp = nullptr;
                        for (AstNodeExpr* icondp = itemp->condsp(); icondp;
                             icondp = VN_AS(icondp->nextp(), NodeExpr)) {
                            AstNodeExpr* onep;
                            if (AstInsideRange* const rcondp = VN_CAST(icondp, InsideRange)) {
                                onep = rcondp->newAndFromInside(
                                    nodep->exprp()->cloneTreePure(true),
                                    rcondp->lhsp()->cloneTreePure(true),
                                    rcondp->rhsp()->cloneTreePure(true));
                            } else if (nodep->caseInside()
                                       || (!v3Global.opt.fourstate()
                                           && (nodep->casex() || nodep->casez()))) {
                                onep = AstEqWild::newTyped(itemp->fileline(),
                                                           nodep->exprp()->cloneTreePure(false),
                                                           icondp->cloneTreePure(false));
                            } else if (nodep->casex() || nodep->casez()) {
                                // Wildcards in casez/casex are symmetric: they apply in both the
                                // case expression and item expression.  ==? is asymmetric, so
                                // construct an exact per-bit predicate for the generated
                                // unique/parallel-case checker.
                                onep = newWildcardCaseMatch(nodep, nodep->exprp(), icondp);
                            } else if (v3Global.opt.fourstate()) {
                                // Plain case uses exact four-state equality.  Ordinary logical
                                // equality would produce X when either operand contains X/Z,
                                // which would make the generated unique/parallel-case checker
                                // disagree with the case statement itself under --fourstate.
                                onep = new AstEqCase{icondp->fileline(),
                                                     nodep->exprp()->cloneTreePure(false),
                                                     icondp->cloneTreePure(false)};
                            } else {
                                onep = AstEq::newTyped(icondp->fileline(),
                                                       nodep->exprp()->cloneTreePure(false),
                                                       icondp->cloneTreePure(false));
                            }
                            // OR together all conditions within the same case item
                            if (onep) {
                                if (itembitp) {
                                    itembitp = new AstOr{icondp->fileline(), onep, itembitp};
                                } else {
                                    itembitp = onep;
                                }
                            }
                        }
                        if (itembitp) {
                            if (propp) {
                                propp = new AstConcat{itemp->fileline(), itembitp, propp};
                            } else {
                                propp = itembitp;
                            }
                        }
                    }
                    // Empty case means no property
                    if (!propp) propp = new AstConst{nodep->fileline(), AstConst::BitFalse{}};
                    const bool allow_none = has_default || nodep->unique0Pragma();
                    // The following assertion looks as below.
                    // if (!$onehot(propp)) begin
                    //     if (propp == '0) begin if (!allow_none) $error("none match"); end
                    //     else $error("multiple match");
                    // end
                    AstNodeExpr* const ohot = new AstOneHot{nodep->fileline(), propp};
                    AstConst* const zero = new AstConst{
                        nodep->fileline(), AstConst::WidthedValue{}, propp->width(), 0};
                    AstIf* const ohotIfp
                        = new AstIf{nodep->fileline(), new AstLogNot{nodep->fileline(), ohot}};
                    AstIf* const zeroIfp = new AstIf{
                        nodep->fileline(),
                        new AstEq{nodep->fileline(), propp->cloneTreePure(false), zero}};
                    AstNodeExpr* const exprp = nodep->exprp();
                    const string pragmaStr = nodep->pragmaString();
                    if (!allow_none)
                        zeroIfp->addThensp(newFireAssert(
                            nodep, VAssertDirectiveType::VIOLATION_CASE, assertType,
                            pragmaStr + ", but none matched" + valFmt,
                            valFmt.empty() ? nullptr : exprp->cloneTreePure(false), statep));
                    zeroIfp->addElsesp(newFireAssert(
                        nodep, VAssertDirectiveType::VIOLATION_CASE, assertType,
                        pragmaStr + ", but multiple matches found" + valFmt,
                        valFmt.empty() ? nullptr : exprp->cloneTreePure(false), statep));
                    ohotIfp->addThensp(zeroIfp);
                    ohotIfp->isBoundsCheck(true);  // To avoid LATCH warning
                    ohotIfp->branchPred(VBranchPred::BP_UNLIKELY);
                    nodep->addNotParallelp(ohotIfp);
                }
            }
        }
    }

    void visit(AstFuture* nodep) override {
        nodep->v3error("Future sampled value function called outside property or sequence "
                       "expression (IEEE 16.9.4)");
        nodep->replaceWith(new AstConst{nodep->fileline(), 0});
        VL_DO_DANGLING(pushDeletep(nodep), nodep);
    }

    //========== Past
    void visit(AstIsUnknown* nodep) override {
        AstPast* const pastp = VN_CAST(nodep->lhsp(), Past);
        if (!v3Global.opt.fourstate() || !pastp) {
            iterateChildren(nodep);
            return;
        }

        // Preserve the distinction between an insufficient history and a sampled known value.
        // The ordinary history storage is initialized as a two-state C++ value, so it cannot by
        // itself represent the 16.5.1 default sampled X/Z.  A parallel bit pipeline says whether
        // the requested gated sample exists; only the invalid arm evaluates the default sampled
        // expression.  Once valid, V3Unknown still owns any X/Z in the sampled data itself.
        AstIsUnknown* const defaultUnknownp
            = new AstIsUnknown{nodep->fileline(), pastp->exprp()->cloneTreePure(false)};
        DefaultSampledValueVisitor defaultVisitor{defaultUnknownp->lhsp()};
        if (!defaultVisitor.supported()) {
            VL_DO_DANGLING(pushDeletep(defaultUnknownp), defaultUnknownp);
            iterateChildren(nodep);
            return;
        }
        AstNodeExpr* defaultResultp = V3Const::constifyEdit(defaultUnknownp);

        uint32_t ticks = 1;
        if (pastp->ticksp()) {
            UASSERT_OBJ(VN_IS(pastp->ticksp(), Const), pastp,
                        "Expected constant ticks, checked in V3Width");
            ticks = VN_AS(pastp->ticksp(), Const)->toUInt();
        }
        UASSERT_OBJ(ticks >= 1, pastp, "0 tick should have been checked in V3Width");
        AstNodeExpr* const exprp = newSampledExpr(pastp->exprp()->unlinkFrBack());
        AstNodeExpr* gatep
            = pastp->gatep() ? newSampledExpr(pastp->gatep()->unlinkFrBack()) : nullptr;
        AstSenTree* const sentreep = pastp->sentreep()->unlinkFrBack();
        AstNodeExpr* valuep = getPastValue(exprp, sentreep->cloneTree(false), ticks,
                                           gatep ? gatep->cloneTree(false) : nullptr);
        AstNodeExpr* validp = getPastValue(new AstConst{nodep->fileline(), AstConst::BitTrue{}},
                                           sentreep, ticks, gatep, true);
        if (m_inPExpr) {
            valuep = newSampledExpr(valuep, true);
            validp = newSampledExpr(validp, true);
        }
        AstNodeExpr* const valueUnknownp = new AstIsUnknown{nodep->fileline(), valuep};
        AstCond* const resultp
            = new AstCond{nodep->fileline(), validp, valueUnknownp, defaultResultp};
        resultp->dtypeSetBit();
        nodep->replaceWith(resultp);
        VL_DO_DANGLING(pushDeletep(nodep), nodep);
    }

    void visit(AstPast* nodep) override {
        iterateChildren(nodep);
        uint32_t ticks = 1;
        if (nodep->ticksp()) {
            UASSERT_OBJ(VN_IS(nodep->ticksp(), Const), nodep,
                        "Expected constant ticks, checked in V3Width");
            ticks = VN_AS(nodep->ticksp(), Const)->toUInt();
        }
        UASSERT_OBJ(ticks >= 1, nodep, "0 tick should have been checked in V3Width");
        AstNodeExpr* const exprp = newSampledExpr(nodep->exprp()->unlinkFrBack());
        AstNodeExpr* gatep
            = nodep->gatep() ? newSampledExpr(nodep->gatep()->unlinkFrBack()) : nullptr;
        AstNodeExpr* inp = getPastValue(exprp, nodep->sentreep()->unlinkFrBack(), ticks, gatep);
        if (m_inPExpr) {
            // A process-backed property may resume after the NBA that advances the history
            // variables. Preserve the value sampled at this assertion clock, rather than
            // letting the detached attempt observe the newly written history value.
            inp = newSampledExpr(inp, true);
        }
        nodep->replaceWith(inp);
        VL_DO_DANGLING(pushDeletep(nodep), nodep);
    }

    //========== Move $sampled down to read-only variables
    void visit(AstSampled* nodep) override {
        if (nodep->user1()) return;
        VL_RESTORER(m_inSampled);
        VL_RESTORER(m_sampleTemps);
        if (nodep->assertLive()) {
            // Removing this nested marker may expose its child to the enclosing AstSampled's
            // traversal again.  Preserve the live decision for the remainder of this pass.
            nodep->exprp()->foreachAndNext([](AstNodeVarRef* const refp) { refp->user2(true); });
        }
        {
            m_inSampled = !nodep->assertLive();
            m_sampleTemps = !nodep->assertLive() && nodep->user2();
            iterateChildren(nodep);
        }
        if (nodep->exprp()) {
            nodep->replaceWith(nodep->exprp()->unlinkFrBack());
        } else {
            nodep->unlinkFrBack();
        }
        VL_DO_DANGLING(pushDeletep(nodep), nodep);
    }
    void visit(AstNodeVarRef* nodep) override {
        // Automatic variables already hold the per-activation snapshot required by 16.5.1.
        if (m_inSampled && !nodep->user2() && !isAssertionRuntimeState(nodep)
            && !nodep->varp()->lifetime().isAutomatic()
            && (m_sampleTemps || !nodep->varp()->isTemp())) {
            if (!nodep->access().isReadOnly()) {
                nodep->v3warn(E_UNSUPPORTED,
                              "Unsupported: Write to variable in sampled expression");
            } else {
                VNRelinker relinkHandle;
                nodep->unlinkFrBack(&relinkHandle);
                AstSampled* const newp = newSampledExpr(nodep);
                relinkHandle.relink(newp);
                newp->user1(1);
                v3Global.setHasSampled();
            }
        }
    }
    // Don't sample sensitivities
    void visit(AstSenItem* nodep) override {
        VL_RESTORER(m_inSampled);
        m_inSampled = false;
        iterateChildren(nodep);
    }
    void visit(AstPExprClause* nodep) override {
        if (nodep->step()) {
            AstNodeStmt* const stepp
                = newAssertStep(nodep->fileline(), m_assertp->assertStateVarp(), m_attemptVarp,
                                nodep->pass(), nodep->stateFrom(), nodep->stateTo());
            if (stepp) {
                nodep->replaceWith(stepp);
            } else {
                nodep->unlinkFrBack();
            }
            VL_DO_DANGLING(pushDeletep(nodep), nodep);
            return;
        }
        AstNode* stmtsp = nullptr;
        const char* eventName = nullptr;
        if (nodep->pass() && m_passsp) {
            // Cover adds COVERINC by AstNode::addNext, thus need to clone next too.
            stmtsp = m_passsp->cloneTree(true);
            stmtsp = newIfAssertPassOn(stmtsp, m_assertp->directive(), m_assertp->userType(),
                                       nodep->vacuous(), m_assertp->assertStateVarp());
        } else if (!nodep->pass() && m_failsp) {
            stmtsp = m_failsp->cloneTree(true);
            stmtsp = newIfAssertFailOn(stmtsp, m_assertp->directive(), m_assertp->userType(),
                                       m_assertp->assertStateVarp());
        }
        if (nodep->pass()) {
            eventName = nodep->vacuous() ? "VACUOUS_SUCCESS" : "SUCCESS";
        } else {
            eventName = "FAILURE";
        }
        AstNodeStmt* const eventp
            = nodep->outcomeRecorded()
                  ? nullptr
                  : newAssertEvent(nodep->fileline(), m_assertp->assertStateVarp(), eventName,
                                   m_attemptVarp);
        if (stmtsp) {
            stmtsp->foreachAndNext([](AstNodeVarRef* const refp) {
                // References inside action blocks shouldn't be implicitly sampled
                // m_passsp/m_failsp have been already visited once and refs explicitly sampled
                // are handled already
                refp->user2(1);
            });
        }
        if (m_assertp->userType() == VAssertType::EXPECT) {
            // IEEE 1800-2023 16.17: the action block and the statement following expect are
            // scheduled in Reactive after the Observed region in which the single property
            // attempt completes. Keep the await even when the selected action block is empty,
            // since it also defines when the blocked caller resumes.
            AstBegin* const observedp = new AstBegin{
                nodep->fileline(), "",
                new AstAwaitObserved{nodep->fileline(), AstAwaitObserved::ReactiveCommitted{}},
                true};
            observedp->addStmtsp(stmtsp);
            nodep->replaceWith(eventp
                                   ? AstNode::addNext<AstNodeStmt, AstNodeStmt>(eventp, observedp)
                                   : observedp);
        } else if (stmtsp && !m_inPExprFinal) {
            // Concurrent assertion outcomes are evaluated in Observed, while their action
            // blocks execute in Reactive (IEEE 1800-2023 16.14).  Do not suspend the evaluator
            // itself until Reactive: that extends the lifetime of its automatic attempt state
            // and can let a later root attempt overwrite it before a surrounding join completes.
            // The detached child represents the already committed action and therefore survives
            // cancellation of an evaluator sibling after the outcome has been selected.
            AstBegin* const reactivep = new AstBegin{
                nodep->fileline(), "",
                new AstAwaitObserved{nodep->fileline(), AstAwaitObserved::ReactiveCommitted{}},
                true};
            reactivep->addStmtsp(stmtsp);
            AstFork* const actionp = new AstFork{nodep->fileline(), VJoinType::JOIN_NONE};
            actionp->immediateStart(true);
            actionp->addForksp(reactivep);
            nodep->replaceWith(eventp ? AstNode::addNext<AstNodeStmt, AstNodeStmt>(eventp, actionp)
                                      : actionp);
        } else if (stmtsp) {
            nodep->replaceWith(eventp ? AstNode::addNext<AstNode, AstNode>(eventp, stmtsp)
                                      : stmtsp);
        } else if (eventp) {
            nodep->replaceWith(eventp);
        } else {
            nodep->unlinkFrBack();
        }
        VL_DO_DANGLING(pushDeletep(nodep), nodep);
    }
    void visit(AstPExpr* nodep) override {
        if (m_inRestrict) {
            VL_DO_DANGLING(pushDeletep(nodep->unlinkFrBack()), nodep);
        } else {
            VL_RESTORER(m_inPExpr);
            m_inPExpr = true;
            iterate(nodep->bodyp());
            if (nodep->finalp()) {
                VL_RESTORER(m_inPExprFinal);
                m_inPExprFinal = true;
                iterate(nodep->finalp());
            }
        }
    }

    //========== Statements
    void visit(AstDisplay* nodep) override {
        iterateChildren(nodep);
        // Replace the special types with standard text
        if (nodep->displayType() == VDisplayType::DT_INFO) {
            replaceDisplay(nodep, "-Info");
        } else if (nodep->displayType() == VDisplayType::DT_WARNING) {
            replaceDisplay(nodep, "%%Warning");
        } else if (nodep->displayType() == VDisplayType::DT_ERROR) {
            replaceDisplay(nodep, "%%Error");
        } else if (nodep->displayType() == VDisplayType::DT_FATAL) {
            replaceDisplay(nodep, "%%Fatal");
        } else if (nodep->displayType() == VDisplayType::DT_MONITOR) {
            nodep->displayType(VDisplayType::DT_DISPLAY);
            FileLine* const fl = nodep->fileline();

            AstSenItem* monSenItemsp = nullptr;
            if (AstNode* const monExprsp = nodep->fmtp()->exprsp()) {
                monExprsp->foreachAndNext([&](AstVarRef* varrefp) {
                    AstSenItem* const senItemp
                        = new AstSenItem{fl, VEdgeType::ET_CHANGED,
                                         // Clone so get VarRef or VarXRef as needed
                                         varrefp->cloneTree(false)};
                    monSenItemsp = AstNode::addNextNull(monSenItemsp, senItemp);
                });
            }

            AstSenTree* const monSenTree = new AstSenTree{fl, monSenItemsp};
            const auto monNum = ++m_monitorNum;
            // Where $monitor was we do "__VmonitorNum = N;"
            AstAssign* const newsetp = new AstAssign{
                fl, newMonitorNumVarRefp(nodep, VAccess::WRITE), new AstConst{fl, monNum}};
            nodep->replaceWith(newsetp);
            // Add "always_comb if (__VmonitorOn && __VmonitorNum==N) $display(...);"
            AstNode* const stmtsp = nodep;
            AstIf* const ifp = new AstIf{
                fl,
                new AstLogAnd{fl, new AstLogNot{fl, newMonitorOffVarRefp(nodep, VAccess::READ)},
                              new AstEq{fl, new AstConst{fl, monNum},
                                        newMonitorNumVarRefp(nodep, VAccess::READ)}},
                stmtsp};
            ifp->isBoundsCheck(true);  // To avoid LATCH warning
            ifp->branchPred(VBranchPred::BP_UNLIKELY);
            AstNode* const newp = new AstAlways{fl, VAlwaysKwd::ALWAYS, monSenTree, ifp};
            m_modp->addStmtsp(newp);
        } else if (nodep->displayType() == VDisplayType::DT_STROBE) {
            nodep->displayType(VDisplayType::DT_DISPLAY);
            // Need one-shot
            FileLine* const fl = nodep->fileline();
            AstVar* const varp
                = new AstVar{fl, VVarType::MODULETEMP, "__Vstrobe" + cvtToStr(m_modStrobeNum++),
                             nodep->findBitDType()};
            m_modp->addStmtsp(varp);
            // Where $strobe was we do "__Vstrobe = '1;"
            AstAssign* const newsetp = new AstAssign{fl, new AstVarRef{fl, varp, VAccess::WRITE},
                                                     new AstConst{fl, AstConst::BitTrue{}}};
            nodep->replaceWith(newsetp);
            // Add "always_comb if (__Vstrobe) begin $display(...); __Vstrobe = '0; end"
            AstNode* const stmtsp = nodep;
            AstIf* const ifp = new AstIf{fl, new AstVarRef{fl, varp, VAccess::READ}, stmtsp};
            ifp->isBoundsCheck(true);  // To avoid LATCH warning
            ifp->branchPred(VBranchPred::BP_UNLIKELY);
            AstNode* const newp = new AstAlwaysPostponed{fl, ifp};
            stmtsp->addNext(new AstAssign{fl, new AstVarRef{fl, varp, VAccess::WRITE},
                                          new AstConst{fl, AstConst::BitFalse{}}});
            m_modp->addStmtsp(newp);
        }
    }
    void visit(AstMonitorOff* nodep) override {
        AstAssign* const newp
            = new AstAssign{nodep->fileline(), newMonitorOffVarRefp(nodep, VAccess::WRITE),
                            new AstConst{nodep->fileline(), AstConst::BitTrue{}, nodep->off()}};
        nodep->replaceWith(newp);
        VL_DO_DANGLING(pushDeletep(nodep), nodep);
    }
    void visit(AstAssert* nodep) override {  //
        if (nodep->immediate()) V3AssertCommon::normalizeFourStateTruth(nodep);
        visitAssertionIterate(nodep, nodep->failsp());
    }
    void visit(AstAssertCtl* nodep) override {
        iterateChildren(nodep);

        const bool selective = nodep->hasLevel() || nodep->hasItems();
        bool supportedSelection = false;
        if (selective && nodep->hasLevel() && nodep->hasItems() && nodep->specp()) {
            const AstConst* const levelp = VN_CAST(nodep->specp()->levelp(), Const);
            supportedSelection = levelp && levelp->toSInt() == 0;
            for (const AstAssertCtlTarget* targetp = nodep->specp()->targetsp(); targetp;
                 targetp = VN_CAST(targetp->nextp(), AssertCtlTarget)) {
                if (!targetp->assertStateVarp()) supportedSelection = false;
            }
        }
        if (!nodep->assertTypesp()) {
            nodep->ctlAssertTypes(VAssertType{ALL_ASSERT_TYPES});
        } else if (const AstConst* const assertTypesp = VN_CAST(nodep->assertTypesp(), Const)) {
            nodep->ctlAssertTypes(VAssertType{assertTypesp->toSInt()});
        }

        bool controlTypeConst = false;
        if (const AstConst* const constp = VN_CAST(nodep->controlTypep(), Const)) {
            nodep->ctlType(constp->toSInt());
            controlTypeConst = true;
        }
        if (controlTypeConst
            && (nodep->ctlType() < VAssertCtlType::LOCK
                || nodep->ctlType() > VAssertCtlType::VACUOUS_OFF)) {
            nodep->unlinkFrBack();
            nodep->v3error("Bad $assertcontrol control_type '"
                           << cvtToStr(static_cast<int>(nodep->ctlType()))
                           << "' (IEEE 1800-2023 Table 20-5)");
            VL_DO_DANGLING(pushDeletep(nodep), nodep);
            return;
        }
        if (!nodep->directiveTypesp()) {
            nodep->ctlDirectiveTypes(VAssertDirectiveType::ASSERT | VAssertDirectiveType::ASSUME
                                     | VAssertDirectiveType::COVER);
        } else if (const AstConst* const directiveTypesp
                   = VN_CAST(nodep->directiveTypesp(), Const)) {
            nodep->ctlDirectiveTypes(VAssertDirectiveType{directiveTypesp->toSInt()});
        }

        // Exact same-module assertion identifiers can be lowered before scope elaboration. Other
        // level/scope selections stay in the AST until every hierarchy instance has an AstScope.
        if (selective && !supportedSelection) return;

        FileLine* const fl = nodep->fileline();
        UINFO(9, "Generating assertctl for a module: " << m_modp);
        AstCStmt* const newp = new AstCStmt{fl};
        if (supportedSelection) {
            const std::string suffix = cvtToStr(m_modAssertCtlNum++);
            const std::string controlName = "__VassertCtl" + suffix;
            const std::string typesName = "__VassertTypes" + suffix;
            const std::string directivesName = "__VassertDirectives" + suffix;
            newp->add("{\nconst uint32_t " + controlName + " = ");
            newp->add(nodep->controlTypep()->unlinkFrBack());
            newp->add(";\nconst uint32_t " + typesName + " = ");
            if (nodep->assertTypesp()) {
                newp->add(nodep->assertTypesp()->unlinkFrBack());
            } else {
                newp->add(std::to_string(ALL_ASSERT_TYPES));
            }
            newp->add(";\nconst uint32_t " + directivesName + " = ");
            if (nodep->directiveTypesp()) {
                newp->add(nodep->directiveTypesp()->unlinkFrBack());
            } else {
                newp->add(std::to_string(nodep->ctlDirectiveTypes()));
            }
            newp->add(";\n");
            for (const AstAssertCtlTarget* targetp = nodep->specp()->targetsp(); targetp;
                 targetp = VN_CAST(targetp->nextp(), AssertCtlTarget)) {
                newp->add(new AstVarRef{fl, targetp->assertStateVarp(), VAccess::READ});
                newp->add(".assertCtl(vlSymsp->_vm_contextp__, " + controlName + ", " + typesName
                          + ", " + directivesName + ", " + std::to_string(targetp->assertType())
                          + ", " + std::to_string(targetp->directive()) + ");\n");
            }
            newp->add("}\n");
        } else {
            newp->add("vlSymsp->_vm_contextp__->assertCtl(");
            newp->add(nodep->controlTypep()->unlinkFrBack());
            newp->add(", ");
            if (nodep->assertTypesp()) {
                newp->add(nodep->assertTypesp()->unlinkFrBack());
            } else {
                newp->add(std::to_string(ALL_ASSERT_TYPES));
            }
            newp->add(", ");
            if (nodep->directiveTypesp()) {
                newp->add(nodep->directiveTypesp()->unlinkFrBack());
            } else {
                newp->add(std::to_string(nodep->ctlDirectiveTypes()));
            }
            newp->add(");\n");
        }
        nodep->replaceWith(newp);
        VL_DO_DANGLING(pushDeletep(nodep), nodep);
    }
    void visit(AstAssertIntrinsic* nodep) override {  //
        if (nodep->immediate()) V3AssertCommon::normalizeFourStateTruth(nodep);
        visitAssertionIterate(nodep, nodep->failsp());
    }
    void visit(AstCover* nodep) override {  //
        if (nodep->immediate()) V3AssertCommon::normalizeFourStateTruth(nodep);
        visitAssertionIterate(nodep, nullptr);
    }
    void visit(AstRestrict* nodep) override {
        VL_RESTORER(m_inRestrict);
        m_inRestrict = true;
        iterateChildren(nodep);
        // IEEE says simulator ignores these
        VL_DO_DANGLING(pushDeletep(nodep->unlinkFrBack()), nodep);
    }

    void visit(AstNodeModule* nodep) override {
        VL_RESTORER(m_modp);
        VL_RESTORER(m_modPastNum);
        VL_RESTORER(m_modStrobeNum);
        VL_RESTORER(m_modDeferredNum);
        VL_RESTORER(m_modAssertProcessNum);
        VL_RESTORER(m_modAssertAttemptNum);
        VL_RESTORER(m_modProceduralCaptureNum);
        VL_RESTORER(m_modAssertCtlNum);
        VL_RESTORER(m_modImplicitAssertNum);
        VL_RESTORER_COPY(m_caseTempNames);
        VL_RESTORER(m_finalp);
        VL_RESTORER_CLEAR(m_modExpr2Sen2DelayedAlwaysp);
        m_modp = nodep;
        m_modPastNum = 0;
        m_modStrobeNum = 0;
        m_modDeferredNum = 0;
        m_modAssertProcessNum = 0;
        m_modAssertAttemptNum = 0;
        m_modProceduralCaptureNum = 0;
        m_modAssertCtlNum = 0;
        m_modImplicitAssertNum = 0;
        m_caseTempNames.reset();
        m_finalp = nullptr;
        iterateChildren(nodep);
    }
    void visit(AstNodeProcedure* nodep) override {
        VL_RESTORER(m_procedurep);
        m_procedurep = nodep;
        iterateChildren(nodep);
    }
    void visit(AstNodeFTask* nodep) override {
        VL_RESTORER(m_ftaskp);
        m_ftaskp = nodep;
        iterateChildren(nodep);
    }
    void visit(AstBegin* nodep) override {
        iterateChildren(nodep);
        // If the body is a single assertOn check, bubble it up for combining
        // AstFork::forksp() must contain AstBegin branches.  Do not hoist a branch's
        // assertion-on guard into that list, even when the branch has no declarations.
        if (!VN_IS(nodep->backp(), Fork) && !nodep->declsp()) {
            if (AstIf* const ifp = VN_CAST(nodep->stmtsp(), If)) {
                if (ifp->user2() && !ifp->nextp()) {
                    ++m_statAssertOnHoisted;
                    nodep->replaceWith(ifp->unlinkFrBack());
                    nodep->addStmtsp(ifp->thensp()->unlinkFrBackWithNext());
                    ifp->addThensp(nodep);
                }
            }
        }
    }

    void visit(AstNode* nodep) override { iterateChildren(nodep); }

public:
    // CONSTRUCTORS
    explicit AssertVisitor(AstNetlist* nodep) { iterate(nodep); }
    ~AssertVisitor() override {
        V3Stats::addStat("Assertions, assert non-immediate statements", m_statAsNotImm);
        V3Stats::addStat("Assertions, assert immediate statements", m_statAsImm);
        V3Stats::addStat("Assertions, cover statements", m_statCover);
        V3Stats::addStat("Assertions, full/parallel case", m_statAsFull);
        V3Stats::addStat("Assertions, $past variables", m_statPastVars);
        V3Stats::addStat("Assertions, assertOn checks combined", m_statAssertOnCombined);
        V3Stats::addStat("Assertions, assertOn checks hoisted", m_statAssertOnHoisted);
        V3Stats::addStat("Assertions, lifted impure case expressions", m_statLiftedCaseExprs);
        // Rewrites can change purity, e.g. by compiling out assertion statements with --no-assert
        VIsCached::clearCacheTree();
    }
};

//######################################################################
// Top Assert class

void V3Assert::assertAll(AstNetlist* nodep) {
    UINFO(2, __FUNCTION__ << ":");
    { AssertVisitor{nodep}; }  // Destruct before checking
    V3Global::dumpCheckGlobalTree("assert", 0, dumpTreeEitherLevel() >= 3);
}
