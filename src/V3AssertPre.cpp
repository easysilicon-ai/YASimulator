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
//  Pre steps:
//      Attach clocks to each assertion
//      Substitute property references by property body (IEEE 1800-2023 16.12.1).
//      Transform clocking blocks into imperative logic
//*************************************************************************

#include "V3PchAstNoMT.h"  // VL_MT_DISABLED_CODE_UNIT

#include "V3AssertPre.h"

#include "V3Assert.h"
#include "V3Const.h"
#include "V3Task.h"
#include "V3UniqueNames.h"
#include "V3Width.h"

#include <map>
#include <unordered_map>

VL_DEFINE_DEBUG_FUNCTIONS;

namespace {

// Attach a nested sequence's clock domain to sampled-value functions before AstSClocked is
// removed by process lowering. Explicit function clock arguments take precedence. A deeper
// AstSClocked starts another domain and is handled when its own handoff is lowered.
class SampleClockVisitor final : public VNVisitor {
    AstSenItem* const m_clockp;

    template <typename T_Node>
    void attach(T_Node* nodep) {
        if (!nodep->sentreep()) {
            nodep->sentreep(new AstSenTree{nodep->fileline(), m_clockp->cloneTree(true)});
        }
    }

    void visit(AstSClocked*) override {}
    void visit(AstFell* nodep) override {
        attach(nodep);
        iterateChildren(nodep);
    }
    void visit(AstFuture* nodep) override {
        attach(nodep);
        iterateChildren(nodep);
    }
    void visit(AstPast* nodep) override {
        attach(nodep);
        iterateChildren(nodep);
    }
    void visit(AstRose* nodep) override {
        attach(nodep);
        iterateChildren(nodep);
    }
    void visit(AstStable* nodep) override {
        attach(nodep);
        iterateChildren(nodep);
    }
    void visit(AstNode* nodep) override { iterateChildren(nodep); }

public:
    SampleClockVisitor(AstNode* nodep, AstSenItem* clockp)
        : m_clockp{clockp} {
        iterate(nodep);
    }
};

// Sequence match-item assignments execute when their endpoint matches.  The surrounding
// assertion expression is implicitly sampled, but an assignment target is live state rather
// than a sampled read.  Preserve that distinction across process lowering by placing a durable
// internal marker around each write reference; V3Assert removes the marker before later passes
// see the lvalue and continues to sample the assignment's right-hand-side expressions.
class MatchItemWriteMarkerVisitor final : public VNVisitor {
    bool m_inMatchItem = false;

    void visit(AstExprStmt* nodep) override {
        if (!nodep->svaMatchItem()) {
            iterateChildren(nodep);
            return;
        }
        {
            VL_RESTORER(m_inMatchItem);
            m_inMatchItem = true;
            iterateAndNextNull(nodep->stmtsp());
        }
        iterate(nodep->resultp());
    }
    void visit(AstSampled* nodep) override {
        if (!nodep->assertLive()) iterateChildren(nodep);
    }
    void visit(AstNodeVarRef* nodep) override {
        if (!m_inMatchItem || nodep->access().isReadOnly()) return;
        VNRelinker relinkHandle;
        nodep->unlinkFrBack(&relinkHandle);
        relinkHandle.relink(new AstSampled{nodep->fileline(), nodep, nodep->dtypep(), true, true});
    }
    void visit(AstNode* nodep) override { iterateChildren(nodep); }

public:
    explicit MatchItemWriteMarkerVisitor(AstNode* nodep) { iterate(nodep); }
};

}  // namespace

//######################################################################
// Assert class functions

class AssertPreVisitor final : public VNVisitor {
    // Removes clocks and other pre-optimizations
    // Eventually inlines calls to sequences, properties, etc.
    // We're not parsing the tree, or anything more complicated.
private:
    enum class EndpointOffsetsStatus : uint8_t { VALID, EXCEEDS_LIMIT, UNSUPPORTED };

    // NODE STATE
    // AstClockingItem::user1p()         // AstVar*.      varp() of ClockingItem after unlink
    // AstNodeAssign::user2()            // bool.         Synchronous drive to instrument
    // AstPExpr::user1()                 // bool.         Created from AstUntil
    // AstPExpr::user2()                 // bool.         Has explicit disable-epoch handling
    // AstPExpr::user3()                 // bool.         Has raw event-wait loops to cancel
    // AstPExpr::user4()                 // bool.         Top-level fork owns disable-epoch locals
    // AstPExprClause::user1()           // bool.         Wrapped by per-attempt cancellation
    // AstPropSpec::user4()              // bool.         Property spec already lowered
    const VNUser1InUse m_inuser1;
    const VNUser2InUse m_inuser2;
    const VNUser3InUse m_inuser3;
    const VNUser4InUse m_inuser4;
    // STATE
    // Current context:
    AstNetlist* const m_netlistp = nullptr;  // Current netlist
    AstNodeModule* m_modp = nullptr;  // Current module
    AstNodeFTask* m_ftaskp = nullptr;  // Current function or task
    bool m_underProcedure = false;  // Under an initial/always procedure
    AstClocking* m_clockingp = nullptr;  // Current clocking block
    // Reset each module:
    AstClocking* m_defaultClockingp = nullptr;  // Default clocking for current module
    AstVar* m_defaultClkEvtVarp = nullptr;  // Event var for default clocking (for ##0)
    AstDefaultDisable* m_defaultDisablep = nullptr;  // Default disable for current module
    // Reset each assertion:
    AstSenItem* m_senip = nullptr;  // Last sensitivity
    // Reset each always:
    AstSenItem* m_seniAlwaysp = nullptr;  // Last sensitivity in always
    // Reset each assertion:
    AstNodeExpr* m_disablep = nullptr;  // Last disable
    AstIf* m_disableSeqIfp = nullptr;  // Used for handling disable iff in sequences
    AstVar* m_disableCancelp = nullptr;  // Per-attempt cancel flag for raw event-wait loops
    AstPExpr* m_pexprp = nullptr;  // Last AstPExpr
    bool m_underCover = false;  // True if the enclosing assertion is a cover
    int32_t m_assertStepState = 0;  // Next Assertion VPI step-state identifier
    // Other:
    V3UniqueNames m_cycleDlyNames{"__VcycleDly"};  // Cycle delay counter name generator
    V3UniqueNames m_clockingDriveNames{"__VclockingDrive"};  // Captured synchronous drive values
    V3UniqueNames m_consRepNames{"__VconsRep"};  // Consecutive repetition counter name generator
    V3UniqueNames m_gotoRepNames{"__VgotoRep"};  // Goto repetition counter name generator
    V3UniqueNames m_nonConsRepNames{"__VnonConsRep"};  // Nonconsecutive rep name generator
    V3UniqueNames m_disableCntNames{"__VdisableCnt"};  // Disable condition counter name generator
    V3UniqueNames m_multiclockEventNames{"__VmulticlockEvent"};  // Clock handoff events
    V3UniqueNames m_propVarNames{"__Vpropvar"};  // Property-local variable name generator
    V3UniqueNames m_binaryNames{"__VpropertyBinary"};  // Property outcome records
    V3UniqueNames m_activeNames{"__VassertsActive"};  // Active asserts map name generator
    std::vector<AstVar*> m_dynamicPropLocals;  // Automatic locals for current PExpr attempt
    std::vector<AstNode*> m_dynamicPropInits;  // Initializers for current PExpr attempt
    bool m_inAssign = false;  // True if in an AssignNode
    bool m_inAssignDlyLhs = false;  // True if in AssignDly's LHS
    bool m_inSynchDrive = false;  // True if in synchronous drive
    bool m_hasCycleDelay = false;  // True if node has cycle delay beneath
    std::vector<AstVarXRef*> m_xrefsp;  // list of xrefs that need name fixup
    std::map<const AstVar*, AstVar*> m_clockingPendingVarps;  // Output clockvar to pending flag
    std::vector<AstSequence*> m_seqsToCleanup;  // Sequences to clean up after traversal

    // METHODS

    AstNodeExpr* newClockingPendingRef(AstNodeExpr* const nodep, AstBegin* const beginp) {
        AstNodeVarRef* const refp = VN_CAST(nodep, NodeVarRef);
        AstMemberSel* const memberp = VN_CAST(nodep, MemberSel);
        AstVar* const varp = refp ? refp->varp() : memberp ? memberp->varp() : nullptr;
        if (!varp || !(refp ? refp->access() : memberp->access()).isWriteOrRW()) return nullptr;
        const auto it = m_clockingPendingVarps.find(varp);
        if (it == m_clockingPendingVarps.end()) return nullptr;
        if (refp) {
            AstNodeVarRef* const pendingp = refp->cloneTree(false);
            pendingp->varp(it->second);
            pendingp->name(it->second->name());
            pendingp->dtypeFrom(it->second);
            return pendingp;
        }
        // The value and pending flag must address the same interface instance, even if the
        // receiver is an impure function or its handle changes before a cycle delay matures.
        FileLine* const flp = memberp->fileline();
        AstNodeExpr* const receiverp = memberp->fromp()->unlinkFrBack();
        AstVar* const receiverVarp = new AstVar{
            flp, VVarType::BLOCKTEMP, m_clockingDriveNames.get(nodep), receiverp->dtypep()};
        receiverVarp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
        beginp->addStmtsp(receiverVarp);
        beginp->addStmtsp(
            new AstAssign{flp, new AstVarRef{flp, receiverVarp, VAccess::WRITE}, receiverp});
        memberp->fromp(new AstVarRef{flp, receiverVarp, VAccess::READ});
        AstMemberSel* const pendingp
            = new AstMemberSel{flp, new AstVarRef{flp, receiverVarp, VAccess::READ}, it->second};
        pendingp->access(VAccess::WRITE);
        return pendingp;
    }

    void instrumentClockingDrive(AstNodeAssign* const nodep) {
        nodep->user2(false);
        FileLine* const flp = nodep->fileline();
        AstBegin* const beginp = new AstBegin{flp, "", nullptr, true};
        nodep->replaceWith(beginp);
        // Capture the RHS before evaluating lvalue receivers, as for the original assignment.
        AstNodeExpr* const rhsp = nodep->rhsp()->unlinkFrBack();
        AstNodeDType* const valueDTypep
            = rhsp->isNull() ? nodep->lhsp()->dtypep() : rhsp->dtypep();
        AstVar* const valueVarp
            = new AstVar{flp, VVarType::BLOCKTEMP, m_clockingDriveNames.get(nodep), valueDTypep};
        valueVarp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
        beginp->addStmtsp(valueVarp);
        beginp->addStmtsp(new AstAssign{flp, new AstVarRef{flp, valueVarp, VAccess::WRITE}, rhsp});
        nodep->rhsp(new AstVarRef{flp, valueVarp, VAccess::READ});
        AstNode* pendingWritesp = nullptr;
        nodep->lhsp()->foreach([&](AstNodeExpr* const exprp) {
            if (AstNodeExpr* const pendingp = newClockingPendingRef(exprp, beginp)) {
                pendingWritesp = AstNode::addNextNull(
                    pendingWritesp,
                    new AstAssign{flp, pendingp, new AstConst{flp, AstConst::BitTrue{}}});
            }
        });
        AstNode* const controlp
            = nodep->timingControlp() ? nodep->timingControlp()->unlinkFrBack() : nullptr;
        AstAssign* const valueWritep
            = new AstAssign{flp, nodep->lhsp()->unlinkFrBack(), nodep->rhsp()->unlinkFrBack()};
        valueWritep->addNextHere(pendingWritesp);
        if (AstBegin* const cyclep = VN_CAST(controlp, Begin)) {
            // Synchronous drives are not NBAs. Mature the value and pending bit together after
            // one cycle wait, keeping their captured RHS and receiver alive in the child.
            cyclep->addStmtsp(valueWritep);
            AstFork* const forkp = new AstFork{flp, VJoinType::JOIN_NONE};
            forkp->addForksp(cyclep);
            beginp->addStmtsp(forkp);
        } else {
            valueWritep->timingControlp(controlp);
            beginp->addStmtsp(valueWritep);
        }
        VL_DO_DANGLING(pushDeletep(nodep), nodep);
    }

    class ClockingDriveVisitor final : public VNVisitor {
        AssertPreVisitor& m_owner;
        void visit(AstNodeModule* const nodep) override {
            V3UniqueNames& names = m_owner.m_clockingDriveNames;
            VL_RESTORER_CLEAR(names);
            names = V3UniqueNames{"__VclockingDrive"};
            iterateChildren(nodep);
        }
        void visit(AstNodeAssign* const nodep) override {
            iterateChildren(nodep);
            if (nodep->user2()) m_owner.instrumentClockingDrive(nodep);
        }
        void visit(AstNode* const nodep) override { iterateChildren(nodep); }

    public:
        ClockingDriveVisitor(AssertPreVisitor& owner, AstNetlist* const nodep)
            : m_owner{owner} {
            iterate(nodep);
        }
    };

    static void checkSamplingFuncDType(AstNodeExpr* nodep, const AstNode* exprp,
                                       bool allowAggregate = false) {
        const AstNodeDType* const dtypep = exprp->dtypep()->skipRefp();
        if (!dtypep->isIntegralOrPacked() && !(allowAggregate && dtypep->isAggregateType())) {
            nodep->v3error("Expected numeric type, but got a " << dtypep->prettyDTypeNameQ()
                                                               << " data type");
        }
    }

    AstSenTree* newSenTree(AstNode* nodep, AstSenTree* useTreep = nullptr,
                           AstNodeCoverOrAssert* cassertp = nullptr) {
        // Create sentree based on clocked or default clock
        // Return nullptr for always
        if (useTreep) return useTreep;
        AstSenTree* newp = nullptr;
        AstSenItem* senip = m_senip;
        bool fromAlways = false;
        if (!senip && m_defaultClockingp) senip = m_defaultClockingp->sensesp();
        if (!senip) {
            senip = m_seniAlwaysp;
            fromAlways = true;
        }
        if (!senip) {
            nodep->v3error("Concurrent assertion has no clock (IEEE 1800-2023 16.16)\n"
                           << nodep->warnMore()
                           << "... Suggest provide a clocking event, a default"
                              " clocking, or a clocked procedural context");
            newp = new AstSenTree{nodep->fileline(), nullptr};
        } else {
            if (cassertp && fromAlways) cassertp->senFromAlways(true);
            newp = new AstSenTree{nodep->fileline(), senip->cloneTree(true)};
        }
        return newp;
    }
    static AstNodeExpr* getSequenceBodyExprp(const AstSequence* const seqp) {
        if (seqp->untypedBodyp()) return VN_AS(seqp->untypedBodyp(), NodeExpr);
        // The statements in AstSequence are optional AstVar declarations and their initializer
        // wrappers followed by the body expression.
        AstNode* bodyp = seqp->stmtsp();
        while (bodyp
               && (VN_IS(bodyp, Var) || VN_IS(bodyp, InitialStaticStmt)
                   || VN_IS(bodyp, InitialAutomaticStmt))) {
            bodyp = bodyp->nextp();
        }
        return VN_CAST(bodyp, NodeExpr);
    }

    void addDynamicAttemptLocals(AstBegin* bodyp) {
        for (AstVar* const localp : m_dynamicPropLocals) bodyp->addDeclsp(localp);
        for (AstNode* const initp : m_dynamicPropInits) bodyp->addStmtsp(initp);
        m_dynamicPropLocals.clear();
        m_dynamicPropInits.clear();
    }

    void deleteDynamicAttemptLocals() {
        for (AstVar* const localp : m_dynamicPropLocals) pushDeletep(localp);
        for (AstNode* const initp : m_dynamicPropInits) pushDeletep(initp);
        m_dynamicPropLocals.clear();
        m_dynamicPropInits.clear();
    }
    static AstPropSpec* getPropertyExprp(const AstProperty* const propp) {
        if (propp->untypedBodyp()) return VN_AS(propp->untypedBodyp(), PropSpec);
        // Statements in AstProperty: AstVar (ports/local vars),
        // AstInitialStaticStmt/AstInitialAutomaticStmt (var init), AstPropSpec (body).
        AstNode* propExprp = propp->stmtsp();
        while (propExprp
               && (VN_IS(propExprp, Var) || VN_IS(propExprp, InitialStaticStmt)
                   || VN_IS(propExprp, InitialAutomaticStmt))) {
            propExprp = propExprp->nextp();
        }
        return VN_CAST(propExprp, PropSpec);
    }

    static void clearDiscardedSequenceReferences(AstNode* const rootp,
                                                 std::set<AstNodeFTask*>& visiting) {
        rootp->foreach([&](AstFuncRef* const refp) {
            AstNodeFTask* const taskp = refp->taskp();
            if (!VN_IS(taskp, Property) && !VN_IS(taskp, Sequence)) return;
            if (!visiting.emplace(taskp).second) return;
            if (AstSequence* const seqp = VN_CAST(taskp, Sequence)) seqp->isReferenced(false);
            clearDiscardedSequenceReferences(taskp->stmtsp(), visiting);
            visiting.erase(taskp);
        });
    }

    static void clearDiscardedSequenceReferences(AstNode* const rootp) {
        std::set<AstNodeFTask*> visiting;
        clearDiscardedSequenceReferences(rootp, visiting);
    }

    static bool canLowerNestedDisabledProperty(const AstProperty* const propp) {
        if (!propp || propp->recursive()) return false;
        AstPropSpec* const specp = getPropertyExprp(propp);
        if (!specp || !specp->disablep() || specp->sensesp()) { return false; }
        // Property-local variables and local input formals are instantiated in the nested
        // activation frame by cloneNestedPropertySpec. Each overlapping outer attempt therefore
        // receives independent storage rather than sharing a module temporary.
        bool nestedSupported = true;
        specp->propp()->foreach([&](const AstFuncRef* const refp) {
            if (!nestedSupported) return;
            if (const AstSequence* const seqp = VN_CAST(refp->taskp(), Sequence)) {
                nestedSupported = canInstantiateNestedSequenceExpr(seqp);
            } else if (const AstProperty* const nestedp = VN_CAST(refp->taskp(), Property)) {
                nestedSupported = canInstantiateNestedPropertyExpr(nestedp);
            }
        });
        if (!nestedSupported) return false;
        return isNestedPropertyImplicationTree(VN_AS(specp->propp(), NodeExpr));
    }

    static const AstProperty* nestedDisabledPropertyConsequent(const AstPropSpec* const specp) {
        const AstImplication* const implp = specp ? VN_CAST(specp->propp(), Implication) : nullptr;
        if (!implp || implp->isFollowedBy() || !isFixedLinearSequence(implp->lhsp())) {
            return nullptr;
        }
        const AstFuncRef* const refp = VN_CAST(implp->rhsp(), FuncRef);
        const AstProperty* const propp = refp ? VN_CAST(refp->taskp(), Property) : nullptr;
        return canLowerNestedDisabledProperty(propp) ? propp : nullptr;
    }

    static const AstProperty* nestedDisabledPropertyOperand(const AstPropSpec* const specp) {
        const AstNodeExpr* propertyp = specp ? VN_CAST(specp->propp(), NodeExpr) : nullptr;
        if (!propertyp) return nullptr;
        bool negated = false;
        propertyp = stripPropertyNots(propertyp, negated);
        const AstFuncRef* const refp = VN_CAST(propertyp, FuncRef);
        const AstProperty* const propp = refp ? VN_CAST(refp->taskp(), Property) : nullptr;
        return canLowerNestedDisabledProperty(propp) ? propp : nullptr;
    }

    static bool isFixedLinearSequence(const AstNodeExpr* nodep) {
        // This predicate classifies sequence syntax only.  In particular, a property
        // implication must be decomposed by isLinearImplicationTree; treating the complete
        // implication as a one-cycle Boolean leaf can leave nested temporal nodes inside an
        // AstIf condition and break later assertion lowering.
        if (VN_IS(nodep, Implication) || VN_IS(nodep, SEventually)) return false;
        if (const AstSClocked* const clockedp = VN_CAST(nodep, SClocked)) {
            return isFixedLinearSequence(clockedp->exprp());
        }
        if (const AstSGotoRep* const gotop = VN_CAST(nodep, SGotoRep)) {
            return !gotop->maxCountp() && VN_IS(gotop->countp(), Const)
                   && !gotop->exprp()->isMultiCycleSva()
                   && !gotop->exprp()->exists([](const AstExprStmt*) { return true; });
        }
        if (const AstExprStmt* const exprStmtp = VN_CAST(nodep, ExprStmt)) {
            return isFixedLinearSequence(exprStmtp->resultp());
        }
        if (const AstSExpr* const sexprp = VN_CAST(nodep, SExpr)) {
            const AstDelay* const delayp = VN_CAST(sexprp->delayp(), Delay);
            if (!delayp || !delayp->isCycleDelay() || delayp->isRangeDelay()
                || delayp->isUnbounded() || !VN_IS(delayp->lhsp(), Const)) {
                return false;
            }
            return (!sexprp->preExprp() || isFixedLinearSequence(sexprp->preExprp()))
                   && isFixedLinearSequence(sexprp->exprp());
        }
        if (nodep->exists([](const AstExprStmt*) { return true; })) return false;
        return !nodep->isMultiCycleSva();
    }

    static bool isUnboundedLinearRange(const AstNodeExpr* const nodep) {
        if (!isMultiEndpointLinearAntecedent(nodep)) return false;
        return VN_AS(VN_AS(nodep, SExpr)->delayp(), Delay)->isUnbounded();
    }

    // A sequence-or antecedent publishes every branch endpoint. Finite ranges and bounded
    // repetitions first expand into fixed-linear paths, while a direct unbounded range remains
    // an open endpoint producer. Both forms preserve branch-private attempt payload.
    static bool isSupportedSequenceOrTree(const AstNodeExpr* const nodep) {
        if (const AstSOr* const orp = VN_CAST(nodep, SOr)) {
            return isSupportedSequenceOrTree(orp->lhsp())
                   && isSupportedSequenceOrTree(orp->rhsp());
        }
        size_t count = 0;
        return finiteRangeExpansionCount(
                   nodep, static_cast<size_t>(v3Global.opt.assertUnrollLimit()), count)
               || isUnboundedLinearRange(nodep);
    }

    static bool isNestedPropertyImplicationTree(const AstNodeExpr* const nodep) {
        if (const AstImplication* const implp = VN_CAST(nodep, Implication)) {
            const bool supportedAntecedent = isSupportedSequenceOrTree(implp->lhsp())
                                             || isMultiEndpointLinearAntecedent(implp->lhsp());
            return !implp->isFollowedBy() && supportedAntecedent
                   && isNestedPropertyImplicationTree(implp->rhsp());
        }
        // A ranged sequence used as a property has one Boolean outcome: the first matching
        // candidate succeeds, or exhausting the finite range fails. Match-item-bearing ranges
        // use the same per-attempt search; they are not the multi-outcome antecedent case.
        if (isFixedLinearSequence(nodep) || isFiniteRangedLinearSequence(nodep)) return true;
        if (!isMultiEndpointLinearAntecedent(nodep)) return false;
        const AstSExpr* const sexprp = VN_AS(nodep, SExpr);
        return !VN_AS(sexprp->delayp(), Delay)->isUnbounded();
    }

    static bool hasUnboundedRangedAntecedent(const AstNodeExpr* const nodep) {
        bool found = false;
        nodep->foreach([&](const AstImplication* const implp) {
            if (found) return;
            if (isUnboundedLinearRange(implp->lhsp())) {
                found = true;
                return;
            }
            implp->lhsp()->foreach([&](const AstNodeExpr* const antecedentp) {
                if (!found) found = isUnboundedLinearRange(antecedentp);
            });
        });
        return found;
    }

    static bool nestedDisabledPropertyHasSingleOutcome(const AstProperty* const propp) {
        if (!canLowerNestedDisabledProperty(propp)) return false;
        const AstPropSpec* const specp = getPropertyExprp(propp);
        const AstNodeExpr* nodep = VN_AS(specp->propp(), NodeExpr);
        while (const AstImplication* const implp = VN_CAST(nodep, Implication)) {
            if (implp->isFollowedBy() || !isFixedLinearSequence(implp->lhsp())) return false;
            nodep = implp->rhsp();
        }
        return isFixedLinearSequence(nodep) || isFiniteRangedLinearSequence(nodep)
               || (isMultiEndpointLinearAntecedent(nodep)
                   && !VN_AS(VN_AS(nodep, SExpr)->delayp(), Delay)->isUnbounded());
    }

    // Return true only when lowerFixedLinearSequence can emit one exact Assertion VPI step
    // transition for every semantic clock reached by this expression.  Keep this deliberately
    // narrower than isFixedLinearSequence: goto searches and endpoint-producing composites
    // need per-thread state transitions that the current instrumentation does not yet expose.
    static bool hasExactClockSteps(const AstNodeExpr* nodep) {
        if (const AstSClocked* const clockedp = VN_CAST(nodep, SClocked)) {
            return hasExactClockSteps(clockedp->exprp());
        }
        if (const AstExprStmt* const exprStmtp = VN_CAST(nodep, ExprStmt)) {
            return hasExactClockSteps(exprStmtp->resultp());
        }
        if (VN_IS(nodep, SGotoRep)) return false;
        if (const AstSExpr* const sexprp = VN_CAST(nodep, SExpr)) {
            const AstDelay* const delayp = VN_CAST(sexprp->delayp(), Delay);
            return delayp && delayp->isCycleDelay() && !delayp->isRangeDelay()
                   && !delayp->isUnbounded() && VN_IS(delayp->lhsp(), Const)
                   && (!sexprp->preExprp() || hasExactClockSteps(sexprp->preExprp()))
                   && hasExactClockSteps(sexprp->exprp());
        }
        if (const AstImplication* const implp = VN_CAST(nodep, Implication)) {
            return !implp->isFollowedBy() && hasExactClockSteps(implp->lhsp())
                   && hasExactClockSteps(implp->rhsp());
        }
        if (nodep->isMultiCycleSva() || nodep->exists([](const AstExprStmt*) { return true; })) {
            return false;
        }
        return true;
    }

    // Return the semantic clock at the endpoint of one fixed-linear sequence path.  An
    // unclocked suffix inherits the clock reached by its prefix; an explicit AstSClocked
    // handoff replaces it.  Sequence-or callers use this before lowering each branch so an
    // unclocked implication consequent inherits that branch's endpoint domain, rather than the
    // assertion's common leading clock.
    static AstSenItem* fixedLinearEndpointClock(AstNodeExpr* nodep, AstSenItem* currentClockp) {
        if (AstExprStmt* const exprStmtp = VN_CAST(nodep, ExprStmt)) {
            return fixedLinearEndpointClock(exprStmtp->resultp(), currentClockp);
        }
        if (AstSClocked* const clockedp = VN_CAST(nodep, SClocked)) {
            return fixedLinearEndpointClock(clockedp->exprp(), clockedp->sensesp());
        }
        if (AstSExpr* const sexprp = VN_CAST(nodep, SExpr)) {
            AstSenItem* endpointClockp = currentClockp;
            if (sexprp->preExprp()) {
                endpointClockp = fixedLinearEndpointClock(sexprp->preExprp(), endpointClockp);
            }
            return fixedLinearEndpointClock(sexprp->exprp(), endpointClockp);
        }
        if (AstSGotoRep* const gotop = VN_CAST(nodep, SGotoRep)) {
            return fixedLinearEndpointClock(gotop->exprp(), currentClockp);
        }
        return currentClockp;
    }
    static bool hasSequenceMatchItems(const AstNodeExpr* nodep) {
        return VN_IS(nodep, ExprStmt) || nodep->exists([](const AstExprStmt*) { return true; });
    }

    // AstExprStmt carries sequence match items around its result expression, but intentionally
    // does not itself claim multi-cycle semantics.  Classifiers that are about the complete
    // sequence must therefore inspect every nested expression, including a named sequence that
    // was inlined underneath the match-item wrapper.  Otherwise a multi-cycle endpoint can be
    // mistaken for a Boolean leaf and later placed in an AstAssign condition.
    static bool hasMultiCycleSva(const AstNodeExpr* nodep) {
        return nodep->isMultiCycleSva()
               || nodep->exists([](const AstNodeExpr* exprp) { return exprp->isMultiCycleSva(); });
    }

    static uint64_t checkedFixedOffsetAdd(uint64_t base, uint64_t increment, bool& exceeds) {
        constexpr uint64_t kMaxOffset = std::numeric_limits<int>::max();
        if (base > kMaxOffset || increment > kMaxOffset - base) {
            exceeds = true;
            return kMaxOffset;
        }
        return base + increment;
    }

    // Return the latest endpoint for fixed/ranged shapes whose process schedules use signed
    // integer offsets below. Unknown temporal shapes retain the incoming offset and are handled
    // by their own lowerers. This preflight prevents cumulative delays from wrapping even though
    // each individual SVA delay is within its 31-bit implementation limit.
    static uint64_t fixedScheduleEndOffset(const AstNodeExpr* nodep, uint64_t base,
                                           bool& exceeds) {
        if (const AstExprStmt* const holderp = VN_CAST(nodep, ExprStmt)) {
            return fixedScheduleEndOffset(holderp->resultp(), base, exceeds);
        }
        if (const AstSClocked* const clockedp = VN_CAST(nodep, SClocked)) {
            return fixedScheduleEndOffset(clockedp->exprp(), 0, exceeds);
        }
        if (const AstSExpr* const sexprp = VN_CAST(nodep, SExpr)) {
            const AstDelay* const delayp = VN_CAST(sexprp->delayp(), Delay);
            if (!delayp || !delayp->isCycleDelay() || delayp->isUnbounded()
                || !VN_IS(delayp->lhsp(), Const)
                || (delayp->isRangeDelay() && !VN_IS(delayp->rhsp(), Const))) {
                return base;
            }
            uint64_t prefixEnd = base;
            if (sexprp->preExprp()) {
                prefixEnd = fixedScheduleEndOffset(sexprp->preExprp(), base, exceeds);
            }
            const uint64_t delay = delayp->isRangeDelay()
                                       ? VN_AS(delayp->rhsp(), Const)->toUQuad()
                                       : VN_AS(delayp->lhsp(), Const)->toUQuad();
            const uint64_t endpointStart = checkedFixedOffsetAdd(prefixEnd, delay, exceeds);
            return fixedScheduleEndOffset(sexprp->exprp(), endpointStart, exceeds);
        }
        if (const AstSConsRep* const repp = VN_CAST(nodep, SConsRep)) {
            if (repp->unbounded() || !VN_IS(repp->countp(), Const)
                || (repp->maxCountp() && !VN_IS(repp->maxCountp(), Const))) {
                return base;
            }
            const uint64_t count = repp->maxCountp() ? VN_AS(repp->maxCountp(), Const)->toUQuad()
                                                     : VN_AS(repp->countp(), Const)->toUQuad();
            if (!count) return base;
            const uint64_t operandEnd = fixedScheduleEndOffset(repp->exprp(), 0, exceeds);
            constexpr uint64_t kMaxOffset = std::numeric_limits<int>::max();
            if (operandEnd && count > kMaxOffset / operandEnd) {
                exceeds = true;
                return kMaxOffset;
            }
            const uint64_t operandSpan = operandEnd * count;
            const uint64_t betweenSamples = count - 1;
            const uint64_t repeatedSpan
                = checkedFixedOffsetAdd(operandSpan, betweenSamples, exceeds);
            return checkedFixedOffsetAdd(base, repeatedSpan, exceeds);
        }
        if (const AstSOr* const orp = VN_CAST(nodep, SOr)) {
            const uint64_t left = fixedScheduleEndOffset(orp->lhsp(), base, exceeds);
            const uint64_t right = fixedScheduleEndOffset(orp->rhsp(), base, exceeds);
            return std::max(left, right);
        }
        if (const AstSAnd* const andp = VN_CAST(nodep, SAnd)) {
            const uint64_t left = fixedScheduleEndOffset(andp->lhsp(), base, exceeds);
            const uint64_t right = fixedScheduleEndOffset(andp->rhsp(), base, exceeds);
            return std::max(left, right);
        }
        if (const AstImplication* const implp = VN_CAST(nodep, Implication)) {
            const uint64_t antecedentEnd = fixedScheduleEndOffset(implp->lhsp(), base, exceeds);
            const uint64_t consequentStart
                = implp->isOverlapped() ? antecedentEnd
                                        : checkedFixedOffsetAdd(antecedentEnd, 1, exceeds);
            return fixedScheduleEndOffset(implp->rhsp(), consequentStart, exceeds);
        }
        if (const AstSFirstMatch* const firstp = VN_CAST(nodep, SFirstMatch)) {
            return fixedScheduleEndOffset(firstp->lhsp(), base, exceeds);
        }
        return base;
    }

    static bool fixedScheduleOffsetExceedsLimit(const AstPropSpec* specp) {
        const AstNodeExpr* const exprp = specp ? VN_CAST(specp->propp(), NodeExpr) : nullptr;
        bool exceeds = false;
        if (exprp) fixedScheduleEndOffset(exprp, 0, exceeds);
        return exceeds;
    }

    static bool isFlattenableFixedChecks(const AstNodeExpr* nodep) {
        if (VN_IS(nodep, Implication)) return false;
        if (const AstSExpr* const sexprp = VN_CAST(nodep, SExpr)) {
            const AstDelay* const delayp = VN_CAST(sexprp->delayp(), Delay);
            return delayp && delayp->isCycleDelay() && !delayp->isRangeDelay()
                   && !delayp->isUnbounded() && VN_IS(delayp->lhsp(), Const)
                   && (!sexprp->preExprp() || isFlattenableFixedChecks(sexprp->preExprp()))
                   && isFlattenableFixedChecks(sexprp->exprp());
        }
        return !nodep->isMultiCycleSva() && !hasSequenceMatchItems(nodep)
               && !nodep->exists([](const AstSClocked*) { return true; });
    }

    // Collect fixed-linear Boolean checks by their assertion-clock offset.  The return value is
    // the absolute end offset, or -1 when the sequence needs branching, endpoint multiplicity,
    // match-item side effects, repetition, or a clock handoff.
    static int flattenFixedChecks(AstNodeExpr* nodep, int baseOffset,
                                  std::map<int, std::vector<AstNodeExpr*>>& offsetChecksp) {
        // Property operators are not Boolean sequence leaves.  In particular, flattening an
        // implication here would put its delayed consequent into an AstIf condition, where the
        // timing lowering below expects an ordinary expression rather than a property outcome.
        if (VN_IS(nodep, Implication)) return -1;
        if (AstSExpr* const sexprp = VN_CAST(nodep, SExpr)) {
            AstDelay* const delayp = VN_CAST(sexprp->delayp(), Delay);
            if (!delayp || !delayp->isCycleDelay() || delayp->isRangeDelay()
                || delayp->isUnbounded() || !VN_IS(delayp->lhsp(), Const)) {
                return -1;
            }
            int preEnd = baseOffset;
            if (AstNodeExpr* const prep = sexprp->preExprp()) {
                preEnd = flattenFixedChecks(prep, baseOffset, offsetChecksp);
                if (preEnd < 0) return -1;
            }
            return flattenFixedChecks(
                sexprp->exprp(), preEnd + static_cast<int>(VN_AS(delayp->lhsp(), Const)->toUInt()),
                offsetChecksp);
        }
        if (nodep->isMultiCycleSva() || hasSequenceMatchItems(nodep)
            || nodep->exists([](const AstSClocked*) { return true; })) {
            return -1;
        }
        offsetChecksp[baseOffset].push_back(nodep);
        return baseOffset;
    }

    struct FixedPathCheck final {
        AstNodeExpr* condp;
        AstNode* itemsp;
    };

    // Match-item-aware counterpart used by the process-backed property-OR scheduler.  A
    // separate true check at the sequence endpoint preserves source ordering: all Boolean
    // checks at that tick must succeed before the match items execute.
    static int flattenFixedPathChecks(AstNodeExpr* nodep, int baseOffset,
                                      std::map<int, std::vector<FixedPathCheck>>& offsetChecksp) {
        if (VN_IS(nodep, Implication) || VN_IS(nodep, SClocked)) return -1;
        if (AstSThroughout* const throughoutp = VN_CAST(nodep, SThroughout)) {
            if (throughoutp->lhsp()->isMultiCycleSva()
                || throughoutp->lhsp()->exists([](const AstSClocked*) { return true; })) {
                return -1;
            }
            const int endpoint
                = flattenFixedPathChecks(throughoutp->rhsp(), baseOffset, offsetChecksp);
            if (endpoint < 0) return -1;
            // The throughout expression must hold at every sampling point of the operand,
            // including otherwise empty delay ticks. Insert it before the operand's Boolean
            // checks and match items so a failed guard suppresses endpoint side effects.
            for (int offset = baseOffset; offset <= endpoint; ++offset) {
                offsetChecksp[offset].insert(offsetChecksp[offset].begin(),
                                             FixedPathCheck{throughoutp->lhsp(), nullptr});
            }
            return endpoint;
        }
        if (AstExprStmt* const exprStmtp = VN_CAST(nodep, ExprStmt)) {
            const int endpoint
                = flattenFixedPathChecks(exprStmtp->resultp(), baseOffset, offsetChecksp);
            if (endpoint < 0) return -1;
            offsetChecksp[endpoint].push_back(FixedPathCheck{nullptr, exprStmtp->stmtsp()});
            return endpoint;
        }
        if (AstSExpr* const sexprp = VN_CAST(nodep, SExpr)) {
            AstDelay* const delayp = VN_CAST(sexprp->delayp(), Delay);
            if (!delayp || !delayp->isCycleDelay() || delayp->isRangeDelay()
                || delayp->isUnbounded() || !VN_IS(delayp->lhsp(), Const)) {
                return -1;
            }
            int preEnd = baseOffset;
            if (sexprp->preExprp()) {
                preEnd = flattenFixedPathChecks(sexprp->preExprp(), baseOffset, offsetChecksp);
                if (preEnd < 0) return -1;
            }
            return flattenFixedPathChecks(
                sexprp->exprp(), preEnd + static_cast<int>(VN_AS(delayp->lhsp(), Const)->toUInt()),
                offsetChecksp);
        }
        if (nodep->isMultiCycleSva()) return -1;
        offsetChecksp[baseOffset].push_back(FixedPathCheck{nodep, nullptr});
        return baseOffset;
    }

    static bool canConjoinFixedSequences(AstNodeExpr* lhsp, AstNodeExpr* rhsp) {
        std::map<int, std::vector<AstNodeExpr*>> offsetChecks;
        return flattenFixedChecks(lhsp, 0, offsetChecks) >= 0
               && flattenFixedChecks(rhsp, 0, offsetChecks) >= 0;
    }

    // Combine two fixed-linear sequence operands into one schedule.  Sequence `and` permits
    // different endpoint lengths: a shorter successful operand remains satisfied while the
    // longer operand continues, whereas any false check rejects immediately.
    static AstNodeExpr* conjoinFixedSequences(AstNodeExpr* lhsp, AstNodeExpr* rhsp,
                                              FileLine* flp) {
        std::map<int, std::vector<AstNodeExpr*>> offsetChecks;
        UASSERT_OBJ(flattenFixedChecks(lhsp, 0, offsetChecks) >= 0, lhsp,
                    "Unflattenable sequence-and left operand");
        UASSERT_OBJ(flattenFixedChecks(rhsp, 0, offsetChecks) >= 0, rhsp,
                    "Unflattenable sequence-and right operand");
        AstNodeExpr* resultp = nullptr;
        int previousOffset = 0;
        for (const auto& offsetChecksIt : offsetChecks) {
            AstNodeExpr* condp = nullptr;
            for (AstNodeExpr* const checkp : offsetChecksIt.second) {
                AstNodeExpr* const clonep = checkp->cloneTreePure(false);
                condp = condp ? static_cast<AstNodeExpr*>(new AstLogAnd{flp, condp, clonep})
                              : clonep;
            }
            const int offset = offsetChecksIt.first;
            if (!resultp && offset == 0) {
                resultp = condp;
            } else {
                AstDelay* const delayp = new AstDelay{
                    flp, new AstConst{flp, static_cast<uint32_t>(offset - previousOffset)},
                    /*isCycle=*/true};
                resultp = new AstSExpr{
                    flp,
                    resultp ? resultp
                            : static_cast<AstNodeExpr*>(new AstConst{flp, AstConst::BitTrue{}}),
                    delayp, condp};
                resultp->dtypeSetBit();
            }
            previousOffset = offset;
        }
        UASSERT_OBJ(resultp, lhsp, "Empty fixed sequence conjunction");
        return resultp;
    }

    // Convert one already-expanded fixed path into ordinary fixed concatenation.  This is
    // needed when a path contains `throughout`: the guard is a condition at every operand tick,
    // not a temporal leaf that lowerFixedLinearSequence may place directly in an AstIf.  Gather
    // all Boolean checks before executing that tick's ordered match items.
    static AstNodeExpr* materializeFixedPath(AstNodeExpr* pathp) {
        FileLine* const flp = pathp->fileline();
        std::map<int, std::vector<FixedPathCheck>> offsetChecks;
        const int endpoint = flattenFixedPathChecks(pathp, 0, offsetChecks);
        UASSERT_OBJ(endpoint >= 0 && !offsetChecks.empty(), pathp,
                    "Unmaterializable fixed sequence path");
        AstNodeExpr* resultp = nullptr;
        int previousOffset = 0;
        for (const auto& offsetChecksIt : offsetChecks) {
            AstNodeExpr* condp = nullptr;
            AstBegin* itemsp = nullptr;
            for (const FixedPathCheck& check : offsetChecksIt.second) {
                if (check.condp) {
                    AstNodeExpr* const clonep = check.condp->cloneTreePure(false);
                    condp = condp ? static_cast<AstNodeExpr*>(new AstLogAnd{flp, condp, clonep})
                                  : clonep;
                } else if (check.itemsp) {
                    if (!itemsp) itemsp = new AstBegin{flp, "", nullptr, true};
                    itemsp->addStmtsp(check.itemsp->cloneTree(true));
                }
            }
            if (!condp) condp = new AstConst{flp, AstConst::BitTrue{}};
            AstNodeExpr* const tickp
                = itemsp ? static_cast<AstNodeExpr*>(new AstExprStmt{flp, itemsp, condp}) : condp;
            const int offset = offsetChecksIt.first;
            if (!resultp && offset == 0) {
                resultp = tickp;
            } else {
                resultp = new AstSExpr{
                    flp,
                    resultp ? resultp
                            : static_cast<AstNodeExpr*>(new AstConst{flp, AstConst::BitTrue{}}),
                    new AstDelay{flp,
                                 new AstConst{flp, static_cast<uint32_t>(offset - previousOffset)},
                                 /*isCycle=*/true},
                    tickp};
                resultp->dtypeSetBit();
            }
            previousOffset = offset;
        }
        UASSERT_OBJ(resultp, pathp, "Empty materialized fixed sequence path");
        return resultp;
    }

    static bool isRangedLinearSequence(const AstNodeExpr* nodep) {
        if (const AstSClocked* const clockedp = VN_CAST(nodep, SClocked)) {
            return isRangedLinearSequence(clockedp->exprp());
        }
        const AstSExpr* const sexprp = VN_CAST(nodep, SExpr);
        const AstDelay* const delayp = sexprp ? VN_CAST(sexprp->delayp(), Delay) : nullptr;
        return delayp && delayp->isCycleDelay() && delayp->isRangeDelay()
               && VN_IS(delayp->lhsp(), Const)
               && (delayp->isUnbounded() || VN_IS(delayp->rhsp(), Const))
               && !nodep->exists([](const AstExprStmt*) { return true; })
               && !sexprp->exists([](const AstSClocked*) { return true; })
               && (!sexprp->preExprp() || !sexprp->preExprp()->isMultiCycleSva())
               && !sexprp->exprp()->isMultiCycleSva();
    }
    static bool isFiniteRangedLinearSequence(const AstNodeExpr* nodep) {
        if (const AstSClocked* const clockedp = VN_CAST(nodep, SClocked)) {
            return isFiniteRangedLinearSequence(clockedp->exprp());
        }
        const AstSExpr* const sexprp = VN_CAST(nodep, SExpr);
        const AstDelay* const delayp = sexprp ? VN_CAST(sexprp->delayp(), Delay) : nullptr;
        if (!isRangedLinearSequence(nodep) || !delayp || delayp->isUnbounded()) return false;
        const unsigned lo = VN_AS(delayp->lhsp(), Const)->toUInt();
        const unsigned hi = VN_AS(delayp->rhsp(), Const)->toUInt();
        return hi >= lo && hi <= static_cast<unsigned>(std::numeric_limits<int>::max());
    }

    // Contiguous match-length range for a linear sequence with at most one finite ranged
    // delay. This is the process-lowering counterpart of the NFA length analysis. Keeping it
    // local avoids routing a variable-endpoint within through the set-valued NFA.
    static std::pair<int, int> finiteWithinLengthRange(const AstNodeExpr* nodep) {
        if (const AstExprStmt* const exprStmtp = VN_CAST(nodep, ExprStmt)) {
            return finiteWithinLengthRange(exprStmtp->resultp());
        }
        if (const AstSThroughout* const throughoutp = VN_CAST(nodep, SThroughout)) {
            if (throughoutp->lhsp()->isMultiCycleSva()
                || throughoutp->lhsp()->exists([](const AstSClocked*) { return true; })) {
                return {-1, -1};
            }
            return finiteWithinLengthRange(throughoutp->rhsp());
        }
        if (const AstSExpr* const sexprp = VN_CAST(nodep, SExpr)) {
            const AstDelay* const delayp = VN_CAST(sexprp->delayp(), Delay);
            if (!delayp || !delayp->isCycleDelay() || !VN_IS(delayp->lhsp(), Const)
                || (delayp->isRangeDelay() && !delayp->isUnbounded()
                    && !VN_IS(delayp->rhsp(), Const))) {
                return {-1, -1};
            }
            const bool unbounded = delayp->isUnbounded();
            const uint64_t delayLoValue = VN_AS(delayp->lhsp(), Const)->toUQuad();
            const uint64_t delayHiValue
                = unbounded ? static_cast<uint64_t>(std::numeric_limits<int>::max())
                            : (delayp->isRangeDelay() ? VN_AS(delayp->rhsp(), Const)->toUQuad()
                                                      : delayLoValue);
            if (delayLoValue > static_cast<uint64_t>(std::numeric_limits<int>::max())
                || delayHiValue > static_cast<uint64_t>(std::numeric_limits<int>::max())) {
                return {-1, -1};
            }
            const int delayLo = static_cast<int>(delayLoValue);
            const int delayHi = static_cast<int>(delayHiValue);
            if (delayHi < delayLo) return {-1, -1};
            std::pair<int, int> preRange{0, 0};
            if (sexprp->preExprp()) {
                preRange = finiteWithinLengthRange(sexprp->preExprp());
                if (preRange.first < 0) return {-1, -1};
            }
            const std::pair<int, int> bodyRange = finiteWithinLengthRange(sexprp->exprp());
            if (bodyRange.first < 0) return {-1, -1};
            const int variableParts = (preRange.first != preRange.second) + (delayLo != delayHi)
                                      + (bodyRange.first != bodyRange.second);
            if (variableParts > 1) return {-1, -1};
            if (unbounded) {
                if (preRange.first > std::numeric_limits<int>::max() - delayLo
                    || bodyRange.first
                           > std::numeric_limits<int>::max() - preRange.first - delayLo) {
                    return {-1, -1};
                }
                return {preRange.first + delayLo + bodyRange.first,
                        std::numeric_limits<int>::max()};
            }
            if (preRange.second > std::numeric_limits<int>::max() - delayHi
                || bodyRange.second
                       > std::numeric_limits<int>::max() - preRange.second - delayHi) {
                return {-1, -1};
            }
            return {preRange.first + delayLo + bodyRange.first,
                    preRange.second + delayHi + bodyRange.second};
        }
        if (nodep->isMultiCycleSva() || nodep->exists([](const AstSClocked*) { return true; })) {
            return {-1, -1};
        }
        return {0, 0};
    }

    static uint64_t finiteWithinExpansionCount(const AstSWithin* withinp,
                                               uint64_t cap
                                               = std::numeric_limits<uint64_t>::max()) {
        std::vector<int> innerOffsets;
        std::vector<int> outerOffsets;
        const size_t pathCap = cap < static_cast<uint64_t>(std::numeric_limits<size_t>::max())
                                   ? static_cast<size_t>(cap)
                                   : std::numeric_limits<size_t>::max();
        const EndpointOffsetsStatus innerStatus
            = finiteRangeEndOffsetsStatus(withinp->lhsp(), pathCap, innerOffsets);
        const EndpointOffsetsStatus outerStatus
            = finiteRangeEndOffsetsStatus(withinp->rhsp(), pathCap, outerOffsets);
        if (innerStatus == EndpointOffsetsStatus::EXCEEDS_LIMIT
            || outerStatus == EndpointOffsetsStatus::EXCEEDS_LIMIT) {
            return cap == std::numeric_limits<uint64_t>::max() ? cap : cap + 1;
        }
        if (innerStatus == EndpointOffsetsStatus::VALID
            && outerStatus == EndpointOffsetsStatus::VALID) {
            uint64_t count = 0;
            for (const int outerOffset : outerOffsets) {
                for (const int innerOffset : innerOffsets) {
                    if (innerOffset > outerOffset) continue;
                    const uint64_t placements
                        = static_cast<uint64_t>(outerOffset - innerOffset + 1);
                    if (placements > cap || count > cap - placements) {
                        return cap == std::numeric_limits<uint64_t>::max() ? cap : cap + 1;
                    }
                    count += placements;
                }
            }
            return count;
        }
        const std::pair<int, int> innerRange = finiteWithinLengthRange(withinp->lhsp());
        const std::pair<int, int> outerRange = finiteWithinLengthRange(withinp->rhsp());
        if (innerRange.first < 0 || outerRange.first < 0) return 0;
        uint64_t count = 0;
        const int firstOuterLen = std::max(outerRange.first, innerRange.first);
        if (firstOuterLen > outerRange.second) return 0;
        for (int outerLen = firstOuterLen;; ++outerLen) {
            const int lastInnerLen = std::min(innerRange.second, outerLen);
            for (int innerLen = innerRange.first;; ++innerLen) {
                const uint64_t addend = static_cast<uint64_t>(outerLen - innerLen + 1);
                if (count > cap - std::min(cap, addend)) {
                    return cap == std::numeric_limits<uint64_t>::max() ? cap : cap + 1;
                }
                count += addend;
                if (count > cap) return cap + 1;
                if (innerLen == lastInnerLen) break;
            }
            if (outerLen == outerRange.second) break;
        }
        return count;
    }

    static bool isFiniteWithinSequence(const AstSWithin* withinp) {
        if (!withinp || withinp->exists([](const AstSClocked*) { return true; })) return false;
        std::vector<int> innerOffsets;
        std::vector<int> outerOffsets;
        if (finiteRangeEndOffsets(withinp->lhsp(), std::numeric_limits<size_t>::max(),
                                  innerOffsets)
            && finiteRangeEndOffsets(withinp->rhsp(), std::numeric_limits<size_t>::max(),
                                     outerOffsets)) {
            return true;
        }
        const std::pair<int, int> innerRange = finiteWithinLengthRange(withinp->lhsp());
        const std::pair<int, int> outerRange = finiteWithinLengthRange(withinp->rhsp());
        return innerRange.first >= 0 && outerRange.first >= 0
               && outerRange.second != std::numeric_limits<int>::max();
    }

    static bool isFiniteWithinSequenceWithinLimit(const AstSWithin* withinp) {
        if (!isFiniteWithinSequence(withinp)) return false;
        const int limit = v3Global.opt.assertUnrollLimit();
        return limit < 0
               || finiteWithinExpansionCount(withinp, static_cast<uint64_t>(limit))
                      <= static_cast<uint64_t>(limit);
    }

    static const AstSWithin* finiteBoundedAlwaysWithinOperand(const AstNodeExpr* nodep) {
        const AstNodeExpr* operandp = nodep;
        if (const AstImplication* const implp = VN_CAST(operandp, Implication)) {
            if (implp->isFollowedBy() || implp->lhsp()->isMultiCycleSva()
                || hasSequenceMatchItems(implp->lhsp())) {
                return nullptr;
            }
            operandp = implp->rhsp();
        }
        const AstSWithin* const withinp = VN_CAST(operandp, SWithin);
        return isFiniteWithinSequence(withinp) ? withinp : nullptr;
    }

    static const AstSWithin* finiteWithinOperand(const AstPropSpec* specp) {
        const AstNodeExpr* exprp = specp ? VN_CAST(specp->propp(), NodeExpr) : nullptr;
        if (const AstImplication* const implp = VN_CAST(exprp, Implication)) {
            if (implp->isFollowedBy() || implp->lhsp()->isMultiCycleSva()
                || hasSequenceMatchItems(implp->lhsp())) {
                return nullptr;
            }
            exprp = implp->rhsp();
        }
        const AstSWithin* const withinp = VN_CAST(exprp, SWithin);
        if (!isFiniteWithinSequence(withinp)) return nullptr;
        std::vector<int> innerOffsets;
        std::vector<int> outerOffsets;
        if (finiteRangeEndOffsets(withinp->lhsp(), std::numeric_limits<size_t>::max(),
                                  innerOffsets)
            && finiteRangeEndOffsets(withinp->rhsp(), std::numeric_limits<size_t>::max(),
                                     outerOffsets)) {
            return innerOffsets.size() > 1 || outerOffsets.size() > 1
                           || hasSequenceMatchItems(withinp)
                       ? withinp
                       : nullptr;
        }
        const std::pair<int, int> innerRange = finiteWithinLengthRange(withinp->lhsp());
        const std::pair<int, int> outerRange = finiteWithinLengthRange(withinp->rhsp());
        const bool variable
            = innerRange.first != innerRange.second || outerRange.first != outerRange.second;
        return variable || hasSequenceMatchItems(withinp) ? withinp : nullptr;
    }

    static const AstSWithin* finiteWithinAntecedentOperand(const AstImplication* implp) {
        if (!implp || !isFixedLinearSequence(implp->rhsp())) return nullptr;
        const AstSWithin* const withinp = VN_CAST(implp->lhsp(), SWithin);
        if (!isFiniteWithinSequence(withinp)) return nullptr;
        std::vector<int> innerOffsets;
        std::vector<int> outerOffsets;
        if (finiteRangeEndOffsets(withinp->lhsp(), std::numeric_limits<size_t>::max(),
                                  innerOffsets)
            && finiteRangeEndOffsets(withinp->rhsp(), std::numeric_limits<size_t>::max(),
                                     outerOffsets)) {
            return innerOffsets.size() > 1 || outerOffsets.size() > 1
                           || hasSequenceMatchItems(withinp)
                       ? withinp
                       : nullptr;
        }
        const std::pair<int, int> innerRange = finiteWithinLengthRange(withinp->lhsp());
        const std::pair<int, int> outerRange = finiteWithinLengthRange(withinp->rhsp());
        const bool variable
            = innerRange.first != innerRange.second || outerRange.first != outerRange.second;
        return variable || hasSequenceMatchItems(withinp) ? withinp : nullptr;
    }

    static const AstSWithin* finiteWithinAntecedentOperand(const AstNodeExpr* nodep) {
        const AstImplication* const implp = VN_CAST(nodep, Implication);
        if (!implp) return nullptr;
        if (const AstSWithin* const withinp = finiteWithinAntecedentOperand(implp)) return withinp;
        if (implp->isFollowedBy() || !isFixedLinearSequence(implp->lhsp())) return nullptr;
        return finiteWithinAntecedentOperand(implp->rhsp());
    }

    static bool isProcessFiniteWithinSpec(const AstPropSpec* specp) {
        const AstSWithin* const withinp = finiteWithinOperand(specp);
        if (!withinp) return false;
        const int limit = v3Global.opt.assertUnrollLimit();
        return limit < 0
               || finiteWithinExpansionCount(withinp, static_cast<uint64_t>(limit))
                      <= static_cast<uint64_t>(limit);
    }

    static bool isProcessFiniteWithinAntecedentSpec(const AstPropSpec* specp) {
        const AstSWithin* const withinp
            = specp ? finiteWithinAntecedentOperand(VN_AS(specp->propp(), NodeExpr)) : nullptr;
        if (!withinp) return false;
        const int limit = v3Global.opt.assertUnrollLimit();
        return limit < 0
               || finiteWithinExpansionCount(withinp, static_cast<uint64_t>(limit))
                      <= static_cast<uint64_t>(limit);
    }

    static bool finiteWithinExceedsLimit(const AstPropSpec* specp) {
        const AstSWithin* withinp = finiteWithinOperand(specp);
        if (!withinp && specp) {
            withinp = finiteWithinAntecedentOperand(VN_AS(specp->propp(), NodeExpr));
        }
        const int limit = v3Global.opt.assertUnrollLimit();
        return withinp && limit >= 0
               && finiteWithinExpansionCount(withinp, static_cast<uint64_t>(limit))
                      > static_cast<uint64_t>(limit);
    }

    static bool isFiniteAndSequence(const AstSAnd* andp) {
        if (!andp || andp->propertyControl()
            || andp->exists([](const AstSClocked*) { return true; })
            || andp->exists([](const AstImplication*) { return true; })) {
            return false;
        }
        size_t count = 0;
        return finiteParallelExpansionCount(andp, std::numeric_limits<size_t>::max(), count);
    }

    static bool isFiniteAndMatchSequence(const AstSAnd* andp) {
        return isFiniteAndSequence(andp) && hasSequenceMatchItems(andp);
    }

    static bool isFiniteAndProcessSequence(const AstSAnd* andp) {
        if (!isFiniteAndSequence(andp)) return false;
        if (hasSequenceMatchItems(andp)) return true;
        size_t count = 0;
        UASSERT_OBJ(finiteParallelExpansionCount(andp, std::numeric_limits<size_t>::max(), count),
                    andp, "Unexpandable finite sequence conjunction");
        return count > 1;
    }

    static const AstSAnd* finiteAndOperand(const AstPropSpec* specp) {
        const AstNodeExpr* exprp = specp ? VN_CAST(specp->propp(), NodeExpr) : nullptr;
        if (const AstImplication* const implp = VN_CAST(exprp, Implication)) {
            if (implp->isFollowedBy() || implp->lhsp()->isMultiCycleSva()
                || hasSequenceMatchItems(implp->lhsp())) {
                return nullptr;
            }
            exprp = implp->rhsp();
        }
        const AstSThroughout* const throughoutp = VN_CAST(exprp, SThroughout);
        const AstSAnd* const andp = VN_CAST(throughoutp ? throughoutp->rhsp() : exprp, SAnd);
        return (throughoutp ? isFiniteAndSequence(andp) : isFiniteAndProcessSequence(andp))
                   ? andp
                   : nullptr;
    }

    static const AstSAnd* finiteAndAntecedentOperand(const AstImplication* implp) {
        if (!implp || !isFixedLinearSequence(implp->rhsp())) return nullptr;
        const AstSAnd* const andp = VN_CAST(implp->lhsp(), SAnd);
        return isFiniteAndProcessSequence(andp) ? andp : nullptr;
    }

    static const AstSAnd* finiteAndAntecedentOperand(const AstNodeExpr* nodep) {
        const AstImplication* const implp = VN_CAST(nodep, Implication);
        if (!implp) return nullptr;
        if (const AstSAnd* const andp = finiteAndAntecedentOperand(implp)) return andp;
        if (implp->isFollowedBy() || !isFixedLinearSequence(implp->lhsp())) return nullptr;
        return finiteAndAntecedentOperand(implp->rhsp());
    }

    static uint64_t finiteAndExpansionCount(const AstSAnd* andp) {
        size_t count = 0;
        return finiteParallelExpansionCount(andp, std::numeric_limits<size_t>::max(), count)
                   ? static_cast<uint64_t>(count)
                   : std::numeric_limits<uint64_t>::max();
    }

    static bool isFiniteAndSequenceWithinLimit(const AstSAnd* andp) {
        if (!isFiniteAndSequence(andp)) return false;
        const int limit = v3Global.opt.assertUnrollLimit();
        if (limit < 0) return true;
        const size_t unsignedLimit = static_cast<size_t>(limit);
        size_t count = 0;
        return finiteParallelExpansionCount(andp, unsignedLimit, count);
    }

    // A bounded always child consumes one Boolean outcome from a finite sequence conjunction.
    // This includes the common single-cycle implication form even when the conjunction has only
    // one endpoint pair: the two operands can finish on different ticks and therefore cannot be
    // reduced to one sampled Boolean expression.
    static const AstSAnd* finiteBoundedAlwaysAndOperand(const AstNodeExpr* nodep) {
        const AstNodeExpr* operandp = nodep;
        if (const AstImplication* const implp = VN_CAST(operandp, Implication)) {
            if (implp->isFollowedBy() || implp->lhsp()->isMultiCycleSva()
                || hasSequenceMatchItems(implp->lhsp())) {
                return nullptr;
            }
            operandp = implp->rhsp();
        }
        const AstSThroughout* const throughoutp = VN_CAST(operandp, SThroughout);
        const AstSAnd* const andp = VN_CAST(throughoutp ? throughoutp->rhsp() : operandp, SAnd);
        return isFiniteAndSequence(andp) ? andp : nullptr;
    }

    static bool isProcessFiniteAndSpec(const AstPropSpec* specp) {
        const AstSAnd* const andp = finiteAndOperand(specp);
        if (!andp) return false;
        const int limit = v3Global.opt.assertUnrollLimit();
        return limit < 0 || finiteAndExpansionCount(andp) <= static_cast<uint64_t>(limit);
    }

    static bool isProcessFiniteAndAntecedentSpec(const AstPropSpec* specp) {
        const AstSAnd* const andp
            = specp ? finiteAndAntecedentOperand(VN_AS(specp->propp(), NodeExpr)) : nullptr;
        if (!andp) return false;
        const int limit = v3Global.opt.assertUnrollLimit();
        return limit < 0 || finiteAndExpansionCount(andp) <= static_cast<uint64_t>(limit);
    }

    static bool finiteAndExceedsLimit(const AstPropSpec* specp) {
        const AstSAnd* andp = finiteAndOperand(specp);
        if (!andp && specp) andp = finiteAndAntecedentOperand(VN_AS(specp->propp(), NodeExpr));
        const int limit = v3Global.opt.assertUnrollLimit();
        return andp && limit >= 0 && finiteAndExpansionCount(andp) > static_cast<uint64_t>(limit);
    }

    static bool isFiniteIntersectSequence(const AstSIntersect* intersectp) {
        if (!intersectp || intersectp->exists([](const AstSClocked*) { return true; })) {
            return false;
        }
        size_t count = 0;
        return finiteParallelExpansionCount(intersectp, std::numeric_limits<size_t>::max(), count);
    }

    static bool isFiniteIntersectProcessSequence(const AstSIntersect* intersectp) {
        if (!isFiniteIntersectSequence(intersectp)) return false;
        if (hasSequenceMatchItems(intersectp)) return true;
        size_t count = 0;
        UASSERT_OBJ(
            finiteParallelExpansionCount(intersectp, std::numeric_limits<size_t>::max(), count),
            intersectp, "Unexpandable finite sequence intersection");
        return count > 1;
    }

    static const AstSIntersect* finiteIntersectOperand(const AstPropSpec* specp) {
        const AstNodeExpr* exprp = specp ? VN_CAST(specp->propp(), NodeExpr) : nullptr;
        if (const AstImplication* const implp = VN_CAST(exprp, Implication)) {
            if (implp->isFollowedBy() || implp->lhsp()->isMultiCycleSva()
                || hasSequenceMatchItems(implp->lhsp())) {
                return nullptr;
            }
            exprp = implp->rhsp();
        }
        const AstSIntersect* const intersectp = VN_CAST(exprp, SIntersect);
        return isFiniteIntersectProcessSequence(intersectp) ? intersectp : nullptr;
    }

    static const AstSIntersect* finiteIntersectAntecedentOperand(const AstImplication* implp) {
        if (!implp || !isFixedLinearSequence(implp->rhsp())) return nullptr;
        const AstSIntersect* const intersectp = VN_CAST(implp->lhsp(), SIntersect);
        return isFiniteIntersectProcessSequence(intersectp) ? intersectp : nullptr;
    }

    static const AstSIntersect* finiteIntersectAntecedentOperand(const AstNodeExpr* nodep) {
        const AstImplication* const implp = VN_CAST(nodep, Implication);
        if (!implp) return nullptr;
        if (const AstSIntersect* const intersectp = finiteIntersectAntecedentOperand(implp)) {
            return intersectp;
        }
        if (implp->isFollowedBy() || !isFixedLinearSequence(implp->lhsp())) return nullptr;
        return finiteIntersectAntecedentOperand(implp->rhsp());
    }

    static uint64_t finiteIntersectExpansionCount(const AstSIntersect* intersectp) {
        size_t count = 0;
        return finiteParallelExpansionCount(intersectp, std::numeric_limits<size_t>::max(), count)
                   ? static_cast<uint64_t>(count)
                   : std::numeric_limits<uint64_t>::max();
    }

    static bool isFiniteIntersectSequenceWithinLimit(const AstSIntersect* intersectp) {
        if (!isFiniteIntersectSequence(intersectp)) return false;
        const int limit = v3Global.opt.assertUnrollLimit();
        if (limit < 0) return true;
        const size_t unsignedLimit = static_cast<size_t>(limit);
        size_t count = 0;
        return finiteParallelExpansionCount(intersectp, unsignedLimit, count);
    }

    static const AstSIntersect* finiteBoundedAlwaysIntersectOperand(const AstNodeExpr* nodep) {
        const AstNodeExpr* operandp = nodep;
        if (const AstImplication* const implp = VN_CAST(operandp, Implication)) {
            if (implp->isFollowedBy() || implp->lhsp()->isMultiCycleSva()
                || hasSequenceMatchItems(implp->lhsp())) {
                return nullptr;
            }
            operandp = implp->rhsp();
        }
        const AstSIntersect* const intersectp = VN_CAST(operandp, SIntersect);
        return isFiniteIntersectSequence(intersectp) ? intersectp : nullptr;
    }

    static bool isProcessFiniteIntersectSpec(const AstPropSpec* specp) {
        const AstSIntersect* const intersectp = finiteIntersectOperand(specp);
        if (!intersectp) return false;
        const int limit = v3Global.opt.assertUnrollLimit();
        return limit < 0
               || finiteIntersectExpansionCount(intersectp) <= static_cast<uint64_t>(limit);
    }

    static bool isProcessFiniteIntersectAntecedentSpec(const AstPropSpec* specp) {
        const AstSIntersect* const intersectp
            = specp ? finiteIntersectAntecedentOperand(VN_AS(specp->propp(), NodeExpr)) : nullptr;
        if (!intersectp) return false;
        const int limit = v3Global.opt.assertUnrollLimit();
        return limit < 0
               || finiteIntersectExpansionCount(intersectp) <= static_cast<uint64_t>(limit);
    }

    static bool finiteIntersectExceedsLimit(const AstPropSpec* specp) {
        const AstSIntersect* intersectp = finiteIntersectOperand(specp);
        if (!intersectp && specp) {
            intersectp = finiteIntersectAntecedentOperand(VN_AS(specp->propp(), NodeExpr));
        }
        const int limit = v3Global.opt.assertUnrollLimit();
        return intersectp && limit >= 0
               && finiteIntersectExpansionCount(intersectp) > static_cast<uint64_t>(limit);
    }

    // A direct ranged implication antecedent may carry ordered match items in its Boolean
    // prefix or endpoint.  It remains linear when both are single-cycle expressions; unlike
    // isRangedLinearSequence, this classifier deliberately accepts that payload because every
    // candidate endpoint will receive its own automatic frame during process lowering.
    static bool isMultiEndpointLinearAntecedent(const AstNodeExpr* nodep) {
        const AstSExpr* const sexprp = VN_CAST(nodep, SExpr);
        const AstDelay* const delayp = sexprp ? VN_CAST(sexprp->delayp(), Delay) : nullptr;
        return delayp && delayp->isCycleDelay() && delayp->isRangeDelay()
               && VN_IS(delayp->lhsp(), Const)
               && (delayp->isUnbounded() || VN_IS(delayp->rhsp(), Const))
               && !sexprp->exists([](const AstSClocked*) { return true; })
               && (!sexprp->preExprp() || !sexprp->preExprp()->isMultiCycleSva())
               && !sexprp->exprp()->isMultiCycleSva();
    }

    static bool isProcessRangedFollowedBy(const AstImplication* implp) {
        if (!implp || !implp->isFollowedBy() || !isFixedLinearSequence(implp->rhsp())) {
            return false;
        }
        return isMultiEndpointLinearAntecedent(implp->lhsp());
    }

    static bool hasProcessRangedFollowedBy(const AstNodeExpr* nodep) {
        const AstImplication* const implp = VN_CAST(nodep, Implication);
        if (!implp) return false;
        if (implp->isFollowedBy()) return isProcessRangedFollowedBy(implp);
        return isFixedLinearSequence(implp->lhsp()) && hasProcessRangedFollowedBy(implp->rhsp());
    }

    static bool isProcessRangedFollowedBySpec(const AstPropSpec* specp) {
        return specp && hasProcessRangedFollowedBy(VN_AS(specp->propp(), NodeExpr));
    }

    static bool hasUnboundedRangedFollowedBy(const AstNodeExpr* nodep) {
        const AstImplication* const implp = VN_CAST(nodep, Implication);
        if (!implp) return false;
        if (implp->isFollowedBy()) {
            const AstSExpr* const sexprp = VN_CAST(implp->lhsp(), SExpr);
            const AstDelay* const delayp = sexprp ? VN_CAST(sexprp->delayp(), Delay) : nullptr;
            return isProcessRangedFollowedBy(implp) && delayp && delayp->isUnbounded();
        }
        return isFixedLinearSequence(implp->lhsp()) && hasUnboundedRangedFollowedBy(implp->rhsp());
    }

    // Count the fixed endpoint paths obtained by expanding finite ranged delays.  This is a
    // deliberately narrow bridge to the per-attempt property-OR scheduler. Clock handoffs,
    // goto/nonconsecutive repetition, and unbounded ranges need a more general endpoint producer.
    static bool finiteRangeExpansionCount(const AstNodeExpr* nodep, size_t limit, size_t& count) {
        if (const AstExprStmt* const exprStmtp = VN_CAST(nodep, ExprStmt)) {
            return finiteRangeExpansionCount(exprStmtp->resultp(), limit, count);
        }
        if (const AstSThroughout* const throughoutp = VN_CAST(nodep, SThroughout)) {
            return !throughoutp->lhsp()->isMultiCycleSva()
                   && !throughoutp->lhsp()->exists([](const AstSClocked*) { return true; })
                   && finiteRangeExpansionCount(throughoutp->rhsp(), limit, count);
        }
        if (VN_IS(nodep, SClocked) || VN_IS(nodep, SGotoRep)) { return false; }
        if (const AstSConsRep* const repp = VN_CAST(nodep, SConsRep)) {
            if (repp->unbounded() || !VN_IS(repp->countp(), Const)
                || (repp->maxCountp() && !VN_IS(repp->maxCountp(), Const))) {
                return false;
            }
            const uint64_t minCount = VN_AS(repp->countp(), Const)->toUQuad();
            const uint64_t maxCount
                = repp->maxCountp() ? VN_AS(repp->maxCountp(), Const)->toUQuad() : minCount;
            if (!minCount || maxCount < minCount || maxCount > limit) return false;
            size_t operandCount = 0;
            if (!finiteRangeExpansionCount(repp->exprp(), limit, operandCount)) return false;
            size_t pathsAtCount = 1;
            size_t total = 0;
            size_t expandedSites = 0;
            for (uint64_t repetition = 1; repetition <= maxCount; ++repetition) {
                if (pathsAtCount > limit / operandCount) return false;
                pathsAtCount *= operandCount;
                if (repetition >= minCount) {
                    if (total > limit - pathsAtCount) return false;
                    total += pathsAtCount;
                    if (pathsAtCount > limit / repetition
                        || expandedSites
                               > limit - pathsAtCount * static_cast<size_t>(repetition)) {
                        return false;
                    }
                    expandedSites += pathsAtCount * static_cast<size_t>(repetition);
                }
            }
            count = total;
            return true;
        }
        if (const AstSExpr* const sexprp = VN_CAST(nodep, SExpr)) {
            const AstDelay* const delayp = VN_CAST(sexprp->delayp(), Delay);
            if (!delayp || !delayp->isCycleDelay() || delayp->isUnbounded()
                || !VN_IS(delayp->lhsp(), Const)
                || (delayp->isRangeDelay() && !VN_IS(delayp->rhsp(), Const))) {
                return false;
            }
            size_t preCount = 1;
            size_t endpointCount = 1;
            if (sexprp->preExprp()
                && !finiteRangeExpansionCount(sexprp->preExprp(), limit, preCount)) {
                return false;
            }
            if (!finiteRangeExpansionCount(sexprp->exprp(), limit, endpointCount)) return false;
            const uint64_t lo = VN_AS(delayp->lhsp(), Const)->toUQuad();
            const uint64_t hi
                = delayp->isRangeDelay() ? VN_AS(delayp->rhsp(), Const)->toUQuad() : lo;
            if (hi < lo || hi > static_cast<uint64_t>(std::numeric_limits<int>::max())) {
                return false;
            }
            const uint64_t width = hi - lo + 1;
            if (preCount > limit || endpointCount > limit || width > limit
                || preCount > limit / endpointCount || preCount * endpointCount > limit / width) {
                return false;
            }
            count = preCount * endpointCount * static_cast<size_t>(width);
            return true;
        }
        if (nodep->isMultiCycleSva() || nodep->exists([](const AstSClocked*) { return true; })) {
            return false;
        }
        count = 1;
        return true;
    }

    // Count endpoint tokens produced by a finite and/intersect tree. Linear leaves contribute
    // their ranged/repetition realizations; each parallel node contributes the Cartesian product
    // of its child tokens. Intersect may later discard unequal endpoints, but the conservative
    // product is the amount of compile-time work required to build the endpoint plan.
    static bool finiteParallelExpansionCount(const AstNodeExpr* nodep, size_t limit,
                                             size_t& count) {
        const AstNodeExpr* leftp = nullptr;
        const AstNodeExpr* rightp = nullptr;
        if (const AstSAnd* const andp = VN_CAST(nodep, SAnd)) {
            if (andp->propertyControl()) return false;
            leftp = andp->lhsp();
            rightp = andp->rhsp();
        } else if (const AstSIntersect* const intersectp = VN_CAST(nodep, SIntersect)) {
            leftp = intersectp->lhsp();
            rightp = intersectp->rhsp();
        } else {
            return finiteRangeExpansionCount(nodep, limit, count);
        }
        size_t leftCount = 0;
        size_t rightCount = 0;
        if (!finiteParallelExpansionCount(leftp, limit, leftCount)
            || !finiteParallelExpansionCount(rightp, limit, rightCount) || !rightCount
            || leftCount > limit / rightCount) {
            return false;
        }
        count = leftCount * rightCount;
        return true;
    }

    // Return one endpoint offset for every finite linear realization. Duplicate offsets are
    // intentional: distinct range/repetition paths remain distinct assertion threads even
    // when they complete on the same tick.
    static EndpointOffsetsStatus finiteRangeEndOffsetsStatus(const AstNodeExpr* nodep,
                                                             size_t limit,
                                                             std::vector<int>& offsets) {
        if (const AstExprStmt* const exprStmtp = VN_CAST(nodep, ExprStmt)) {
            return finiteRangeEndOffsetsStatus(exprStmtp->resultp(), limit, offsets);
        }
        if (const AstSThroughout* const throughoutp = VN_CAST(nodep, SThroughout)) {
            if (throughoutp->lhsp()->isMultiCycleSva()
                || throughoutp->lhsp()->exists([](const AstSClocked*) { return true; })) {
                return EndpointOffsetsStatus::UNSUPPORTED;
            }
            return finiteRangeEndOffsetsStatus(throughoutp->rhsp(), limit, offsets);
        }
        if (VN_IS(nodep, SClocked) || VN_IS(nodep, SGotoRep)) {
            return EndpointOffsetsStatus::UNSUPPORTED;
        }
        if (const AstSConsRep* const repp = VN_CAST(nodep, SConsRep)) {
            if (repp->unbounded() || !VN_IS(repp->countp(), Const)
                || (repp->maxCountp() && !VN_IS(repp->maxCountp(), Const))) {
                return EndpointOffsetsStatus::UNSUPPORTED;
            }
            const uint64_t minCount = VN_AS(repp->countp(), Const)->toUQuad();
            const uint64_t maxCount
                = repp->maxCountp() ? VN_AS(repp->maxCountp(), Const)->toUQuad() : minCount;
            if (!minCount || maxCount < minCount) return EndpointOffsetsStatus::UNSUPPORTED;
            if (maxCount > limit) return EndpointOffsetsStatus::EXCEEDS_LIMIT;
            std::vector<int> operandOffsets;
            const EndpointOffsetsStatus operandStatus
                = finiteRangeEndOffsetsStatus(repp->exprp(), limit, operandOffsets);
            if (operandStatus != EndpointOffsetsStatus::VALID) return operandStatus;
            std::vector<int> atCount{0};
            for (uint64_t repetition = 1; repetition <= maxCount; ++repetition) {
                std::vector<int> next;
                for (const int prefixOffset : atCount) {
                    for (const int operandOffset : operandOffsets) {
                        const int64_t offset = static_cast<int64_t>(prefixOffset)
                                               + (repetition == 1 ? 0 : 1) + operandOffset;
                        if (offset > std::numeric_limits<int>::max()) {
                            return EndpointOffsetsStatus::UNSUPPORTED;
                        }
                        if (next.size() >= limit) return EndpointOffsetsStatus::EXCEEDS_LIMIT;
                        next.push_back(static_cast<int>(offset));
                    }
                }
                atCount = std::move(next);
                if (repetition >= minCount) {
                    if (atCount.size() > limit || offsets.size() > limit - atCount.size()) {
                        return EndpointOffsetsStatus::EXCEEDS_LIMIT;
                    }
                    offsets.insert(offsets.end(), atCount.begin(), atCount.end());
                }
            }
            return EndpointOffsetsStatus::VALID;
        }
        if (const AstSExpr* const sexprp = VN_CAST(nodep, SExpr)) {
            const AstDelay* const delayp = VN_CAST(sexprp->delayp(), Delay);
            if (!delayp || !delayp->isCycleDelay() || delayp->isUnbounded()
                || !VN_IS(delayp->lhsp(), Const)
                || (delayp->isRangeDelay() && !VN_IS(delayp->rhsp(), Const))) {
                return EndpointOffsetsStatus::UNSUPPORTED;
            }
            std::vector<int> prefixOffsets{0};
            std::vector<int> endpointOffsets;
            if (sexprp->preExprp()) {
                prefixOffsets.clear();
                const EndpointOffsetsStatus prefixStatus
                    = finiteRangeEndOffsetsStatus(sexprp->preExprp(), limit, prefixOffsets);
                if (prefixStatus != EndpointOffsetsStatus::VALID) return prefixStatus;
            }
            const EndpointOffsetsStatus endpointStatus
                = finiteRangeEndOffsetsStatus(sexprp->exprp(), limit, endpointOffsets);
            if (endpointStatus != EndpointOffsetsStatus::VALID) return endpointStatus;
            const uint64_t lo = VN_AS(delayp->lhsp(), Const)->toUQuad();
            const uint64_t hi
                = delayp->isRangeDelay() ? VN_AS(delayp->rhsp(), Const)->toUQuad() : lo;
            if (hi < lo || hi > static_cast<uint64_t>(std::numeric_limits<int>::max())) {
                return EndpointOffsetsStatus::UNSUPPORTED;
            }
            for (const int prefixOffset : prefixOffsets) {
                for (const int endpointOffset : endpointOffsets) {
                    for (uint64_t delay = lo; delay <= hi; ++delay) {
                        const int64_t offset = static_cast<int64_t>(prefixOffset) + endpointOffset
                                               + static_cast<int64_t>(delay);
                        if (offset > std::numeric_limits<int>::max()) {
                            return EndpointOffsetsStatus::UNSUPPORTED;
                        }
                        if (offsets.size() >= limit) {
                            return EndpointOffsetsStatus::EXCEEDS_LIMIT;
                        }
                        offsets.push_back(static_cast<int>(offset));
                    }
                }
            }
            return EndpointOffsetsStatus::VALID;
        }
        if (nodep->isMultiCycleSva() || nodep->exists([](const AstSClocked*) { return true; })) {
            return EndpointOffsetsStatus::UNSUPPORTED;
        }
        if (offsets.size() >= limit) return EndpointOffsetsStatus::EXCEEDS_LIMIT;
        offsets.push_back(0);
        return EndpointOffsetsStatus::VALID;
    }

    static bool finiteRangeEndOffsets(const AstNodeExpr* nodep, size_t limit,
                                      std::vector<int>& offsets) {
        return finiteRangeEndOffsetsStatus(nodep, limit, offsets) == EndpointOffsetsStatus::VALID;
    }

    static bool isProcessExpandedRangePropertySpec(const AstPropSpec* specp) {
        const AstImplication* const implp = specp ? VN_CAST(specp->propp(), Implication) : nullptr;
        if (!implp || implp->isFollowedBy() || isProcessFirstMatchAntecedentSpec(specp)) {
            return false;
        }
        const AstNodeExpr* const consequentp = implp->rhsp();
        if (!consequentp->exists([](const AstDelay* delayp) {
                return delayp->isCycleDelay() && delayp->isRangeDelay();
            })) {
            return false;
        }
        // The direct one-level form already has a runtime search loop.  This expansion is for
        // a range nested in the prefix or endpoint of another concatenation.
        if (isRangedLinearSequence(consequentp)) return false;
        size_t count = 0;
        return finiteRangeExpansionCount(
                   consequentp, static_cast<size_t>(v3Global.opt.assertUnrollLimit()), count)
               && count > 1;
    }

    static bool expandedRangePropertyExceedsLimit(const AstPropSpec* specp) {
        const AstImplication* const implp = specp ? VN_CAST(specp->propp(), Implication) : nullptr;
        if (!implp || implp->isFollowedBy() || isProcessFirstMatchAntecedentSpec(specp)) {
            return false;
        }
        const AstNodeExpr* const consequentp = implp->rhsp();
        if (!consequentp->exists([](const AstDelay* delayp) {
                return delayp->isCycleDelay() && delayp->isRangeDelay();
            })
            || isRangedLinearSequence(consequentp)) {
            return false;
        }
        size_t count = 0;
        return finiteRangeExpansionCount(consequentp, std::numeric_limits<size_t>::max(), count)
               && !finiteRangeExpansionCount(
                   consequentp, static_cast<size_t>(v3Global.opt.assertUnrollLimit()), count);
    }

    // An unbounded consecutive repetition used directly as a property or as an implication
    // consequent is consumed by the property's first successful endpoint. Once the
    // minimum-count endpoint exists, all later repetition endpoints are irrelevant to that
    // outcome. Therefore these existential consumers can use the exact-minimum endpoint
    // expansion without changing semantics. Antecedents and cover sequences require every
    // endpoint and do not use this path.
    static bool isProcessUnboundedRepeatedRangePropertySpec(const AstPropSpec* specp) {
        const AstNodeExpr* const propertyp = specp ? VN_CAST(specp->propp(), NodeExpr) : nullptr;
        const AstImplication* const implp = VN_CAST(propertyp, Implication);
        const AstSConsRep* const repp = VN_CAST(implp ? implp->rhsp() : propertyp, SConsRep);
        const AstConst* const countp = repp ? VN_CAST(repp->countp(), Const) : nullptr;
        if (!repp || !repp->unbounded() || repp->maxCountp() || !countp || countp->isZero()
            || (implp && implp->isFollowedBy()) || (implp && !isFixedLinearSequence(implp->lhsp()))
            || !repp->exprp()->exists([](const AstDelay* delayp) {
                   return delayp->isCycleDelay() && delayp->isRangeDelay()
                          && !delayp->isUnbounded();
               })) {
            return false;
        }
        const size_t limit = static_cast<size_t>(v3Global.opt.assertUnrollLimit());
        size_t operandCount = 0;
        if (!finiteRangeExpansionCount(repp->exprp(), limit, operandCount)) return false;
        const uint64_t repetitions = countp->toUQuad();
        if (repetitions > limit) return false;
        size_t paths = 1;
        for (uint64_t repetition = 0; repetition < repetitions; ++repetition) {
            if (paths > limit / operandCount) return false;
            paths *= operandCount;
        }
        return paths <= limit / static_cast<size_t>(repetitions);
    }

    AstNode* lowerUnboundedRepeatedRangeProperty(AstNodeExpr* propertyp,
                                                 const std::vector<AstVar*>& attemptLocals,
                                                 AstSenItem* semanticClockp) {
        AstImplication* const implicationp = VN_CAST(propertyp, Implication);
        AstSConsRep* const repp = implicationp
                                      ? VN_AS(implicationp->rhsp()->unlinkFrBack(), SConsRep)
                                      : VN_AS(propertyp, SConsRep);
        AstSConsRep* const exactp = new AstSConsRep{
            repp->fileline(), repp->exprp()->unlinkFrBack(), repp->countp()->unlinkFrBack()};
        if (implicationp) implicationp->rhsp(exactp);
        VL_DO_DANGLING(pushDeletep(repp), repp);
        return lowerFiniteMultiCycleRepetitionProperty(
            implicationp ? static_cast<AstNodeExpr*>(implicationp)
                         : static_cast<AstNodeExpr*>(exactp),
            attemptLocals, semanticClockp);
    }

    // True when the implication can run in one process attempt while retaining match-item
    // payload and side effects. Fixed linear sequences use a continuation-style process; the
    // older one-level range form remains supported by the specialized search loop below.
    static bool isProcessMatchSpec(const AstPropSpec* specp) {
        const AstImplication* const implp = specp ? VN_CAST(specp->propp(), Implication) : nullptr;
        if (!implp) return false;
        if ((hasSequenceMatchItems(implp->lhsp()) || hasSequenceMatchItems(implp->rhsp()))
            && isFixedLinearSequence(implp->lhsp()) && isFixedLinearSequence(implp->rhsp())) {
            return true;
        }
        if (!VN_IS(implp->lhsp(), ExprStmt)) return false;
        if (!implp->rhsp()->isMultiCycleSva()) return true;
        const AstSExpr* const sexprp = VN_CAST(implp->rhsp(), SExpr);
        const AstDelay* const delayp = sexprp ? VN_CAST(sexprp->delayp(), Delay) : nullptr;
        if (!delayp || !delayp->isCycleDelay() || delayp->isUnbounded()
            || !VN_IS(delayp->lhsp(), Const)
            || (delayp->isRangeDelay() && !VN_IS(delayp->rhsp(), Const))) {
            return false;
        }
        if (sexprp->preExprp() && sexprp->preExprp()->isMultiCycleSva()) return false;
        return !sexprp->exprp()->isMultiCycleSva();
    }

    // A throughout consequent with attempt-owned payload cannot use the static NFA.  Flatten
    // each finite realization into an ordinary fixed-linear path so the guard is checked at
    // every operand tick and match items execute only after that tick's Boolean checks pass.
    // Payload-free throughout properties remain eligible for the static fast path.
    static bool isProcessMaterializedThroughoutSpec(const AstPropSpec* specp) {
        const AstImplication* const implp = specp ? VN_CAST(specp->propp(), Implication) : nullptr;
        if (!implp || implp->isFollowedBy() || !isFixedLinearSequence(implp->lhsp())
            || !implp->rhsp()->exists([](const AstSThroughout*) { return true; })) {
            return false;
        }
        size_t count = 0;
        return finiteRangeExpansionCount(
                   implp->rhsp(), static_cast<size_t>(v3Global.opt.assertUnrollLimit()), count)
               && count >= 1;
    }

    // A goto endpoint under throughout is variable length even when the occurrence count is
    // exact. Every implication start therefore needs an independent counter and guard lifetime;
    // the static NFA cannot merge two waiting attempts without losing action multiplicity.
    static bool isProcessThroughoutGotoSpec(const AstPropSpec* specp) {
        const AstNodeExpr* propertyp = specp ? VN_CAST(specp->propp(), NodeExpr) : nullptr;
        const AstImplication* const implp = VN_CAST(propertyp, Implication);
        if (implp) {
            if (implp->isFollowedBy() || !isFixedLinearSequence(implp->lhsp())) return false;
            propertyp = implp->rhsp();
        }
        const AstSThroughout* const throughoutp = VN_CAST(propertyp, SThroughout);
        const AstSGotoRep* const gotop
            = throughoutp ? VN_CAST(throughoutp->rhsp(), SGotoRep) : nullptr;
        const AstConst* const countp = gotop ? VN_CAST(gotop->countp(), Const) : nullptr;
        return gotop && !gotop->maxCountp() && countp && !countp->isZero()
               && !throughoutp->lhsp()->isMultiCycleSva()
               && !throughoutp->lhsp()->exists([](const AstSClocked*) { return true; })
               && !gotop->exprp()->isMultiCycleSva()
               && !gotop->exprp()->exists([](const AstSClocked*) { return true; });
    }

    static bool isProcessFirstMatchSpec(const AstPropSpec* specp) {
        const AstExprStmt* const exprStmtp = specp ? VN_CAST(specp->propp(), ExprStmt) : nullptr;
        return exprStmtp && VN_IS(exprStmtp->resultp(), SFirstMatch);
    }

    static bool isProcessFirstMatchConsequentSpec(const AstPropSpec* specp) {
        const AstImplication* const implp = specp ? VN_CAST(specp->propp(), Implication) : nullptr;
        const AstExprStmt* const consequentp = implp ? VN_CAST(implp->rhsp(), ExprStmt) : nullptr;
        return consequentp && VN_IS(consequentp->resultp(), SFirstMatch)
               && isFixedLinearSequence(implp->lhsp());
    }

    static bool isFiniteRangedConsequenceSequence(const AstNodeExpr* nodep) {
        const AstSExpr* const sexprp = VN_CAST(nodep, SExpr);
        const AstDelay* const delayp = sexprp ? VN_CAST(sexprp->delayp(), Delay) : nullptr;
        const AstExprStmt* const prefixStmtp
            = sexprp ? VN_CAST(sexprp->preExprp(), ExprStmt) : nullptr;
        const AstNodeExpr* const prefixp
            = prefixStmtp ? prefixStmtp->resultp() : (sexprp ? sexprp->preExprp() : nullptr);
        const AstExprStmt* const endpointStmtp
            = sexprp ? VN_CAST(sexprp->exprp(), ExprStmt) : nullptr;
        const AstNodeExpr* const endpointp
            = endpointStmtp ? endpointStmtp->resultp() : (sexprp ? sexprp->exprp() : nullptr);
        if (!delayp || !delayp->isCycleDelay() || !delayp->isRangeDelay() || delayp->isUnbounded()
            || !VN_IS(delayp->lhsp(), Const) || !VN_IS(delayp->rhsp(), Const)
            || (prefixp && prefixp->isMultiCycleSva()) || !endpointp
            || endpointp->isMultiCycleSva()
            || sexprp->exists([](const AstSClocked*) { return true; })) {
            return false;
        }
        return VN_AS(delayp->rhsp(), Const)->toUQuad() >= VN_AS(delayp->lhsp(), Const)->toUQuad();
    }

    static bool isProcessFirstMatchAntecedentSpec(const AstPropSpec* specp) {
        const AstImplication* const implp = specp ? VN_CAST(specp->propp(), Implication) : nullptr;
        const AstExprStmt* const antecedentp = implp ? VN_CAST(implp->lhsp(), ExprStmt) : nullptr;
        const AstNodeExpr* const resultp
            = antecedentp ? antecedentp->resultp() : (implp ? implp->lhsp() : nullptr);
        return implp && !implp->isFollowedBy() && VN_IS(resultp, SFirstMatch)
               && (antecedentp || isFiniteRangedConsequenceSequence(implp->rhsp()))
               && (isFixedLinearSequence(implp->rhsp())
                   || isFiniteRangedConsequenceSequence(implp->rhsp()));
    }

    static bool isProcessFiniteParallelFirstMatchSpec(const AstPropSpec* specp) {
        const AstNodeExpr* firstMatchp = nullptr;
        if (isProcessFirstMatchSpec(specp)) {
            firstMatchp = VN_AS(specp->propp(), ExprStmt)->resultp();
        } else if (isProcessFirstMatchConsequentSpec(specp)) {
            firstMatchp = VN_AS(VN_AS(specp->propp(), Implication)->rhsp(), ExprStmt)->resultp();
        } else if (isProcessFirstMatchAntecedentSpec(specp)) {
            const AstNodeExpr* const antecedentp = VN_AS(specp->propp(), Implication)->lhsp();
            const AstExprStmt* const holderp = VN_CAST(antecedentp, ExprStmt);
            firstMatchp = holderp ? holderp->resultp() : antecedentp;
        }
        const AstSFirstMatch* const firstp = VN_CAST(firstMatchp, SFirstMatch);
        if (!firstp) return false;
        const AstNodeExpr* const sequencep = firstp->lhsp();
        return isFiniteAndSequenceWithinLimit(VN_CAST(sequencep, SAnd))
               || isFiniteIntersectSequenceWithinLimit(VN_CAST(sequencep, SIntersect))
               || isFiniteWithinSequenceWithinLimit(VN_CAST(sequencep, SWithin));
    }

    static bool isProcessBareSequenceSpec(const AstPropSpec* specp) {
        const AstNodeExpr* const exprp = specp ? VN_CAST(specp->propp(), NodeExpr) : nullptr;
        return exprp && (VN_IS(exprp, ExprStmt) || VN_IS(exprp, SExpr))
               && hasSequenceMatchItems(exprp) && isFixedLinearSequence(exprp)
               && !isProcessFirstMatchSpec(specp);
    }

    static bool isProcessGotoCoverSpec(const AstPropSpec* specp) {
        const AstSGotoRep* const gotop = specp ? VN_CAST(specp->propp(), SGotoRep) : nullptr;
        const AstConst* const countp = gotop ? VN_CAST(gotop->countp(), Const) : nullptr;
        return gotop && countp && !countp->isZero()
               && (!gotop->maxCountp() || VN_IS(gotop->maxCountp(), Const)
                   || VN_IS(gotop->maxCountp(), Unbounded))
               && !gotop->exprp()->isMultiCycleSva()
               && !gotop->exprp()->exists([](const AstExprStmt*) { return true; });
    }

    static bool isProcessGotoAntecedent(const AstImplication* implp) {
        const AstSGotoRep* const gotop = implp ? VN_CAST(implp->lhsp(), SGotoRep) : nullptr;
        const AstConst* const countp = gotop ? VN_CAST(gotop->countp(), Const) : nullptr;
        const AstConst* const maxCountp
            = gotop && gotop->maxCountp() ? VN_CAST(gotop->maxCountp(), Const) : nullptr;
        const bool unbounded = gotop && VN_IS(gotop->maxCountp(), Unbounded);
        return implp && isFixedLinearSequence(implp->rhsp()) && gotop && countp
               && !countp->isZero()
               && (unbounded || !gotop->maxCountp()
                   || (maxCountp && maxCountp->toUInt() >= countp->toUInt()))
               && !gotop->exprp()->isMultiCycleSva();
    }

    static bool isProcessGotoAntecedentSpec(const AstPropSpec* specp) {
        return isProcessGotoAntecedent(specp ? VN_CAST(specp->propp(), Implication) : nullptr);
    }

    static bool isProcessConsAntecedent(const AstImplication* implp) {
        const AstSConsRep* const repp = implp ? VN_CAST(implp->lhsp(), SConsRep) : nullptr;
        const AstConst* const countp = repp ? VN_CAST(repp->countp(), Const) : nullptr;
        const AstConst* const maxCountp
            = repp && repp->maxCountp() ? VN_CAST(repp->maxCountp(), Const) : nullptr;
        const bool unbounded = repp && repp->unbounded() && !repp->maxCountp();
        return implp && isFixedLinearSequence(implp->rhsp()) && repp && countp && !countp->isZero()
               && (unbounded || !repp->maxCountp()
                   || (maxCountp && maxCountp->toUInt() >= countp->toUInt()))
               && !repp->exprp()->isMultiCycleSva();
    }

    static bool isProcessConsAntecedentSpec(const AstPropSpec* specp) {
        return isProcessConsAntecedent(specp ? VN_CAST(specp->propp(), Implication) : nullptr);
    }

    static bool isProcessNonConsAntecedent(const AstImplication* implp) {
        const AstSNonConsRep* const repp = implp ? VN_CAST(implp->lhsp(), SNonConsRep) : nullptr;
        const AstConst* const countp = repp ? VN_CAST(repp->countp(), Const) : nullptr;
        const AstConst* const maxCountp
            = repp && repp->maxCountp() ? VN_CAST(repp->maxCountp(), Const) : nullptr;
        const bool unbounded = repp && VN_IS(repp->maxCountp(), Unbounded);
        return implp && isFixedLinearSequence(implp->rhsp()) && repp && countp && !countp->isZero()
               && (unbounded || !repp->maxCountp()
                   || (maxCountp && maxCountp->toUInt() >= countp->toUInt()))
               && !repp->exprp()->isMultiCycleSva();
    }

    static bool isProcessNonConsAntecedentSpec(const AstPropSpec* specp) {
        return isProcessNonConsAntecedent(specp ? VN_CAST(specp->propp(), Implication) : nullptr);
    }

    static bool hasProcessOccurrenceFollowedBy(const AstNodeExpr* nodep) {
        const AstImplication* const implp = VN_CAST(nodep, Implication);
        if (!implp) return false;
        if (implp->isFollowedBy()) {
            return isProcessConsAntecedent(implp) || isProcessGotoAntecedent(implp)
                   || isProcessNonConsAntecedent(implp);
        }
        return isFixedLinearSequence(implp->lhsp())
               && hasProcessOccurrenceFollowedBy(implp->rhsp());
    }

    static bool isProcessOccurrenceFollowedBySpec(const AstPropSpec* specp) {
        return specp && hasProcessOccurrenceFollowedBy(VN_AS(specp->propp(), NodeExpr));
    }

    static bool isDirectNonConsRange(const AstNodeExpr* exprp) {
        const AstSNonConsRep* const repp = VN_CAST(exprp, SNonConsRep);
        const AstConst* const countp = repp ? VN_CAST(repp->countp(), Const) : nullptr;
        const AstConst* const maxCountp
            = repp && repp->maxCountp() ? VN_CAST(repp->maxCountp(), Const) : nullptr;
        const bool unbounded = repp && VN_IS(repp->maxCountp(), Unbounded);
        return repp && countp && !countp->isZero() && repp->maxCountp()
               && (unbounded || (maxCountp && maxCountp->toUInt() >= countp->toUInt()))
               && !repp->exprp()->isMultiCycleSva();
    }

    static bool isProcessDirectNonConsRangeSpec(const AstPropSpec* specp) {
        if (!specp) return false;
        if (isDirectNonConsRange(VN_CAST(specp->propp(), NodeExpr))) return true;
        const AstImplication* const implp = VN_CAST(specp->propp(), Implication);
        return implp && !implp->isFollowedBy() && !implp->lhsp()->isMultiCycleSva()
               && isDirectNonConsRange(implp->rhsp());
    }

    static bool isFiniteNonConsSuffix(const AstNodeExpr* exprp) {
        if (const AstSOr* const orp = VN_CAST(exprp, SOr)) {
            return isFiniteNonConsSuffix(orp->lhsp()) && isFiniteNonConsSuffix(orp->rhsp());
        }
        return isFixedLinearSequence(exprp)
               && !exprp->exists([](const AstSGotoRep*) { return true; })
               && !exprp->exists([](const AstSClocked*) { return true; });
    }

    static uint64_t finiteNonConsSuffixBranchCount(const AstNodeExpr* exprp) {
        if (const AstSOr* const orp = VN_CAST(exprp, SOr)) {
            const uint64_t left = finiteNonConsSuffixBranchCount(orp->lhsp());
            const uint64_t right = finiteNonConsSuffixBranchCount(orp->rhsp());
            return left > std::numeric_limits<uint64_t>::max() - right
                       ? std::numeric_limits<uint64_t>::max()
                       : left + right;
        }
        return 1;
    }

    static bool isDirectOccurrenceRangeSuffix(const AstNodeExpr* exprp) {
        const AstSExpr* const sexprp = VN_CAST(exprp, SExpr);
        const AstDelay* const delayp = sexprp ? VN_CAST(sexprp->delayp(), Delay) : nullptr;
        const AstNodeExpr* const repp = sexprp ? sexprp->preExprp() : nullptr;
        const AstSNonConsRep* const nonConsp = VN_CAST(repp, SNonConsRep);
        const AstSGotoRep* const gotop = VN_CAST(repp, SGotoRep);
        const AstNodeExpr* const countp
            = nonConsp ? nonConsp->countp() : (gotop ? gotop->countp() : nullptr);
        const AstNodeExpr* const maxCountp
            = nonConsp ? nonConsp->maxCountp() : (gotop ? gotop->maxCountp() : nullptr);
        const AstNodeExpr* const operandp
            = nonConsp ? nonConsp->exprp() : (gotop ? gotop->exprp() : nullptr);
        const AstConst* const countConstp = VN_CAST(countp, Const);
        const AstConst* const maxConstp = VN_CAST(maxCountp, Const);
        const bool validRange
            = countConstp && !countConstp->isZero()
              && (!maxCountp || VN_IS(maxCountp, Unbounded)
                  || (maxConstp && maxConstp->toUInt() >= countConstp->toUInt()));
        return repp && validRange && operandp && !operandp->isMultiCycleSva() && delayp
               && delayp->isCycleDelay() && !delayp->isUnbounded() && VN_IS(delayp->lhsp(), Const)
               && (!delayp->isRangeDelay() || VN_IS(delayp->rhsp(), Const))
               && isFiniteNonConsSuffix(sexprp->exprp());
    }

    static bool isProcessOccurrenceSuffixFollowedBy(const AstImplication* implp) {
        if (!implp) return false;
        if (implp->isFollowedBy()) {
            return isDirectOccurrenceRangeSuffix(implp->lhsp())
                   && isFixedLinearSequence(implp->rhsp());
        }
        return isFixedLinearSequence(implp->lhsp())
               && isProcessOccurrenceSuffixFollowedBy(VN_CAST(implp->rhsp(), Implication));
    }

    static bool isProcessOccurrenceSuffixFollowedBySpec(const AstPropSpec* specp) {
        return isProcessOccurrenceSuffixFollowedBy(specp ? VN_CAST(specp->propp(), Implication)
                                                         : nullptr);
    }

    static bool isProcessDirectOccurrenceRangeSuffixSpec(const AstPropSpec* specp) {
        if (!specp) return false;
        if (isDirectOccurrenceRangeSuffix(VN_CAST(specp->propp(), NodeExpr))) return true;
        const AstImplication* const implp = VN_CAST(specp->propp(), Implication);
        return implp && !implp->isFollowedBy() && !implp->lhsp()->isMultiCycleSva()
               && isDirectOccurrenceRangeSuffix(implp->rhsp());
    }

    static const AstDelay* directOccurrenceRangeSuffixExceedsLimit(const AstPropSpec* specp) {
        if (!specp || v3Global.opt.assertUnrollLimit() < 0) return nullptr;
        const AstImplication* const implp = VN_CAST(specp->propp(), Implication);
        const AstSExpr* const sexprp = VN_CAST(
            implp ? (implp->isFollowedBy() ? implp->lhsp() : implp->rhsp()) : specp->propp(),
            SExpr);
        const AstDelay* const delayp = sexprp ? VN_CAST(sexprp->delayp(), Delay) : nullptr;
        if (!isDirectOccurrenceRangeSuffix(sexprp)) return nullptr;
        const uint64_t lo = VN_AS(delayp->lhsp(), Const)->toUQuad();
        const uint64_t hi = delayp->isRangeDelay() ? VN_AS(delayp->rhsp(), Const)->toUQuad() : lo;
        if (hi < lo) return nullptr;
        const uint64_t width = hi - lo + 1;
        const uint64_t branches = finiteNonConsSuffixBranchCount(sexprp->exprp());
        const uint64_t limit = static_cast<uint64_t>(v3Global.opt.assertUnrollLimit());
        return branches > limit || width > limit / branches ? delayp : nullptr;
    }

    enum class LinearRejectKind : uint8_t { NONE, VACUOUS, FAIL };
    enum class ParallelEndpointMode : uint8_t { FIRST, FIRST_ALL_TIES, ALL };

    static void copyOriginalName(AstVar* dstp, const AstVar* srcp) {
        dstp->origName(srcp->origName().empty() ? srcp->name() : srcp->origName());
    }

    AstBegin* newRepeatedEndpointFrame(
        FileLine* flp, AstNode* continuationp, const std::vector<AstVar*>& attemptLocals,
        const std::unordered_map<const AstVar*, AstVar*>* sourceLocalsp = nullptr) {
        AstBegin* const framep = new AstBegin{flp, "", nullptr, true};
        std::unordered_map<const AstVar*, AstVar*> localMap;
        for (AstVar* const localp : attemptLocals) {
            AstVar* const newVarp = new AstVar{localp->fileline(), VVarType::BLOCKTEMP,
                                               m_propVarNames.get(localp), localp->dtypep()};
            copyOriginalName(newVarp, localp);
            newVarp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
            localMap.emplace(localp, newVarp);
            framep->addDeclsp(newVarp);
        }
        for (AstVar* const localp : attemptLocals) {
            AstVar* const sourcep = sourceLocalsp ? sourceLocalsp->at(localp) : localp;
            framep->addStmtsp(
                new AstAssign{flp, new AstVarRef{flp, localMap.at(localp), VAccess::WRITE},
                              new AstVarRef{flp, sourcep, VAccess::READ}});
        }
        rebindAttemptLocals(continuationp, localMap);
        AstFork* const forkp = new AstFork{flp, VJoinType::JOIN_NONE};
        forkp->addForksp(new AstBegin{flp, "", continuationp, true});
        framep->addStmtsp(forkp);
        return framep;
    }

    AstBegin* lowerOccurrenceRepAntecedent(AstImplication* implp, bool isNonCons,
                                           const std::vector<AstVar*>& attemptLocals,
                                           AstNode* onMatchp, AstSenItem* currentClockp) {
        FileLine* const flp = implp->fileline();
        AstNodeExpr* const repp = implp->lhsp();
        AstNodeExpr* condp = nullptr;
        unsigned minCount = 0;
        unsigned maxCount = 0;
        bool unbounded = false;
        if (isNonCons) {
            AstSNonConsRep* const nonConsp = VN_AS(repp, SNonConsRep);
            condp = nonConsp->exprp()->unlinkFrBack();
            minCount = VN_AS(nonConsp->countp(), Const)->toUInt();
            unbounded = VN_IS(nonConsp->maxCountp(), Unbounded);
            maxCount = unbounded || !nonConsp->maxCountp()
                           ? minCount
                           : VN_AS(nonConsp->maxCountp(), Const)->toUInt();
        } else {
            AstSGotoRep* const gotop = VN_AS(repp, SGotoRep);
            condp = gotop->exprp()->unlinkFrBack();
            minCount = VN_AS(gotop->countp(), Const)->toUInt();
            unbounded = VN_IS(gotop->maxCountp(), Unbounded);
            maxCount = unbounded || !gotop->maxCountp()
                           ? minCount
                           : VN_AS(gotop->maxCountp(), Const)->toUInt();
        }
        AstNode* matchItemsp = nullptr;
        if (AstExprStmt* const itemp = VN_CAST(condp, ExprStmt)) {
            condp = itemp->resultp()->unlinkFrBack();
            if (itemp->stmtsp()) matchItemsp = itemp->stmtsp()->unlinkFrBackWithNext();
            VL_DO_DANGLING(pushDeletep(itemp), itemp);
        }
        AstNodeExpr* const consequentp = implp->rhsp()->unlinkFrBack();
        AstBegin* const bodyp = new AstBegin{flp, "", nullptr, true};
        AstVar* const countp
            = new AstVar{flp, VVarType::BLOCKTEMP,
                         isNonCons ? "__VantecedentNonConsCount" : "__VantecedentGotoCount",
                         repp->findBasicDType(VBasicDTypeKwd::UINT32)};
        countp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
        bodyp->addDeclsp(countp);
        AstVar* const matchedp
            = new AstVar{flp, VVarType::BLOCKTEMP,
                         isNonCons ? "__VantecedentNonConsMatched" : "__VantecedentGotoMatched",
                         repp->findBitDType()};
        matchedp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
        bodyp->addDeclsp(matchedp);
        AstVar* const activep
            = new AstVar{flp, VVarType::BLOCKTEMP,
                         isNonCons ? "__VantecedentNonConsActive" : "__VantecedentGotoActive",
                         repp->findBitDType()};
        activep->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
        bodyp->addDeclsp(activep);
        bodyp->addStmtsp(
            new AstAssign{flp, new AstVarRef{flp, countp, VAccess::WRITE}, new AstConst{flp, 0U}});
        bodyp->addStmtsp(new AstAssign{flp, new AstVarRef{flp, activep, VAccess::WRITE},
                                       new AstConst{flp, AstConst::BitTrue{}}});

        // IEEE 1800-2023 16.9.2.1 makes the empty-prefix expansion
        // (!b[*0] ##1 b) equivalent to (##0 b), so the first occurrence may match on the
        // attempt's start tick. The loop delays only after an unsuccessful/incomplete tick.
        AstLoop* const loopp = new AstLoop{flp};
        loopp->addStmtsp(new AstLoopTest{flp, loopp, new AstVarRef{flp, activep, VAccess::READ}});
        loopp->addStmtsp(new AstAssign{flp, new AstVarRef{flp, matchedp, VAccess::WRITE}, condp});
        if (isNonCons && !unbounded) {
            // Once the upper count has already been accepted, the next occurrence terminates
            // the trailing !expr window. It is not another repetition operand endpoint, so its
            // match items must not execute.
            loopp->addStmtsp(
                new AstIf{flp,
                          new AstLogAnd{flp, new AstVarRef{flp, matchedp, VAccess::READ},
                                        new AstGte{flp, new AstVarRef{flp, countp, VAccess::READ},
                                                   new AstConst{flp, maxCount}}},
                          new AstAssign{flp, new AstVarRef{flp, activep, VAccess::WRITE},
                                        new AstConst{flp, AstConst::BitFalse{}}}});
        }
        AstBegin* const occurrencep = new AstBegin{flp, "", nullptr, true};
        occurrencep->addStmtsp(matchItemsp);
        occurrencep->addStmtsp(new AstAssign{
            flp, new AstVarRef{flp, countp, VAccess::WRITE},
            new AstAdd{flp, new AstVarRef{flp, countp, VAccess::READ}, new AstConst{flp, 1U}}});
        loopp->addStmtsp(new AstIf{flp,
                                   new AstLogAnd{flp, new AstVarRef{flp, activep, VAccess::READ},
                                                 new AstVarRef{flp, matchedp, VAccess::READ}},
                                   occurrencep});
        AstNode* outcomeCheckp = lowerFixedLinearSequence(
            consequentp, onMatchp, m_underCover ? LinearRejectKind::NONE : LinearRejectKind::FAIL,
            currentClockp);
        if (!implp->isOverlapped()) {
            if (currentClockp) {
                outcomeCheckp = makeMulticlockWait(flp, currentClockp, /*allowCurrentTick=*/false,
                                                   outcomeCheckp);
            } else {
                AstBegin* const delayedp = new AstBegin{flp, "", nullptr, true};
                delayedp->addStmtsp(new AstDelay{flp, new AstConst{flp, 1U}, /*isCycle=*/true});
                delayedp->addStmtsp(outcomeCheckp);
                outcomeCheckp = delayedp;
            }
        }
        AstNodeExpr* endpointp = new AstGte{flp, new AstVarRef{flp, countp, VAccess::READ},
                                            new AstConst{flp, minCount}};
        if (!unbounded) {
            endpointp = new AstLogAnd{flp, endpointp,
                                      new AstLte{flp, new AstVarRef{flp, countp, VAccess::READ},
                                                 new AstConst{flp, maxCount}}};
        }
        if (!isNonCons) {
            endpointp = new AstLogAnd{flp, new AstVarRef{flp, matchedp, VAccess::READ}, endpointp};
        }
        loopp->addStmtsp(new AstIf{
            flp, new AstLogAnd{flp, new AstVarRef{flp, activep, VAccess::READ}, endpointp},
            newRepeatedEndpointFrame(flp, outcomeCheckp, attemptLocals)});
        if (!unbounded) {
            AstNodeExpr* const stopCountp
                = isNonCons ? static_cast<AstNodeExpr*>(
                                  new AstGt{flp, new AstVarRef{flp, countp, VAccess::READ},
                                            new AstConst{flp, maxCount}})
                            : static_cast<AstNodeExpr*>(
                                  new AstGte{flp, new AstVarRef{flp, countp, VAccess::READ},
                                             new AstConst{flp, maxCount}});
            loopp->addStmtsp(new AstIf{
                flp, new AstLogAnd{flp, new AstVarRef{flp, matchedp, VAccess::READ}, stopCountp},
                new AstAssign{flp, new AstVarRef{flp, activep, VAccess::WRITE},
                              new AstConst{flp, AstConst::BitFalse{}}}});
        }
        loopp->addStmtsp(new AstIf{flp, new AstVarRef{flp, activep, VAccess::READ},
                                   new AstDelay{flp, new AstConst{flp, 1U}, /*isCycle=*/true}});
        bodyp->addStmtsp(loopp);
        VL_DO_DANGLING(pushDeletep(implp), implp);
        return bodyp;
    }

    AstBegin* lowerConsAntecedent(AstImplication* implp, const std::vector<AstVar*>& attemptLocals,
                                  AstNode* onMatchp, AstSenItem* currentClockp) {
        FileLine* const flp = implp->fileline();
        AstSConsRep* const repp = VN_AS(implp->lhsp(), SConsRep);
        AstNodeExpr* condp = repp->exprp()->unlinkFrBack();
        AstNode* matchItemsp = nullptr;
        if (AstExprStmt* const itemp = VN_CAST(condp, ExprStmt)) {
            condp = itemp->resultp()->unlinkFrBack();
            if (itemp->stmtsp()) matchItemsp = itemp->stmtsp()->unlinkFrBackWithNext();
            VL_DO_DANGLING(pushDeletep(itemp), itemp);
        }
        AstNodeExpr* const consequentp = implp->rhsp()->unlinkFrBack();
        const unsigned minCount = VN_AS(repp->countp(), Const)->toUInt();
        const bool unbounded = repp->unbounded() && !repp->maxCountp();
        const unsigned maxCount = unbounded || !repp->maxCountp()
                                      ? minCount
                                      : VN_AS(repp->maxCountp(), Const)->toUInt();
        AstBegin* const bodyp = new AstBegin{flp, "", nullptr, true};
        AstVar* const countp = new AstVar{flp, VVarType::BLOCKTEMP, "__VantecedentConsCount",
                                          repp->findBasicDType(VBasicDTypeKwd::UINT32)};
        countp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
        bodyp->addDeclsp(countp);
        AstVar* const activep = new AstVar{flp, VVarType::BLOCKTEMP, "__VantecedentConsActive",
                                           repp->findBitDType()};
        activep->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
        bodyp->addDeclsp(activep);
        bodyp->addStmtsp(
            new AstAssign{flp, new AstVarRef{flp, countp, VAccess::WRITE}, new AstConst{flp, 0U}});
        bodyp->addStmtsp(new AstAssign{flp, new AstVarRef{flp, activep, VAccess::WRITE},
                                       new AstConst{flp, AstConst::BitTrue{}}});

        AstLoop* const loopp = new AstLoop{flp};
        loopp->addStmtsp(new AstLoopTest{flp, loopp, new AstVarRef{flp, activep, VAccess::READ}});
        AstBegin* const matchedp = new AstBegin{flp, "", nullptr, true};
        matchedp->addStmtsp(matchItemsp);
        matchedp->addStmtsp(new AstAssign{
            flp, new AstVarRef{flp, countp, VAccess::WRITE},
            new AstAdd{flp, new AstVarRef{flp, countp, VAccess::READ}, new AstConst{flp, 1U}}});
        AstNode* outcomeCheckp = lowerFixedLinearSequence(
            consequentp, onMatchp, m_underCover ? LinearRejectKind::NONE : LinearRejectKind::FAIL,
            currentClockp);
        if (!implp->isOverlapped()) {
            if (currentClockp) {
                outcomeCheckp = makeMulticlockWait(flp, currentClockp, /*allowCurrentTick=*/false,
                                                   outcomeCheckp);
            } else {
                AstBegin* const delayedp = new AstBegin{flp, "", nullptr, true};
                delayedp->addStmtsp(new AstDelay{flp, new AstConst{flp, 1U}, /*isCycle=*/true});
                delayedp->addStmtsp(outcomeCheckp);
                outcomeCheckp = delayedp;
            }
        }
        matchedp->addStmtsp(
            new AstIf{flp,
                      new AstGte{flp, new AstVarRef{flp, countp, VAccess::READ},
                                 new AstConst{flp, minCount}},
                      newRepeatedEndpointFrame(flp, outcomeCheckp, attemptLocals)});
        if (!unbounded) {
            matchedp->addStmtsp(
                new AstIf{flp,
                          new AstGte{flp, new AstVarRef{flp, countp, VAccess::READ},
                                     new AstConst{flp, maxCount}},
                          new AstAssign{flp, new AstVarRef{flp, activep, VAccess::WRITE},
                                        new AstConst{flp, AstConst::BitFalse{}}}});
        }
        loopp->addStmtsp(new AstIf{flp, condp, matchedp,
                                   new AstAssign{flp, new AstVarRef{flp, activep, VAccess::WRITE},
                                                 new AstConst{flp, AstConst::BitFalse{}}}});
        loopp->addStmtsp(new AstIf{flp, new AstVarRef{flp, activep, VAccess::READ},
                                   new AstDelay{flp, new AstConst{flp, 1U}, /*isCycle=*/true}});
        bodyp->addStmtsp(loopp);
        if (!m_underCover) {
            const LinearRejectKind rejectKind
                = implp->isFollowedBy() ? LinearRejectKind::FAIL : LinearRejectKind::VACUOUS;
            bodyp->addStmtsp(new AstIf{flp,
                                       new AstLt{flp, new AstVarRef{flp, countp, VAccess::READ},
                                                 new AstConst{flp, minCount}},
                                       newLinearReject(flp, rejectKind)});
        }
        VL_DO_DANGLING(pushDeletep(implp), implp);
        return bodyp;
    }

    AstNode* lowerGotoCover(AstSGotoRep* gotop) {
        FileLine* const flp = gotop->fileline();
        AstNodeExpr* const condp = gotop->exprp()->unlinkFrBack();
        const unsigned minCount = VN_AS(gotop->countp(), Const)->toUInt();
        const bool unbounded = VN_IS(gotop->maxCountp(), Unbounded);
        const unsigned maxCount = gotop->maxCountp() && !unbounded
                                      ? VN_AS(gotop->maxCountp(), Const)->toUInt()
                                      : minCount;
        AstBegin* const bodyp = new AstBegin{flp, "", nullptr, true};
        AstVar* const countp = new AstVar{flp, VVarType::BLOCKTEMP, "__VcoverGotoCount",
                                          gotop->findBasicDType(VBasicDTypeKwd::UINT32)};
        countp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
        bodyp->addDeclsp(countp);
        bodyp->addStmtsp(
            new AstAssign{flp, new AstVarRef{flp, countp, VAccess::WRITE}, new AstConst{flp, 0U}});

        AstLoop* const loopp = new AstLoop{flp};
        loopp->addStmtsp(new AstLoopTest{
            flp, loopp,
            unbounded ? static_cast<AstNodeExpr*>(new AstConst{flp, AstConst::BitTrue{}})
                      : static_cast<AstNodeExpr*>(
                            new AstLt{flp, new AstVarRef{flp, countp, VAccess::READ},
                                      new AstConst{flp, maxCount}})});
        AstBegin* const matchedp = new AstBegin{flp, "", nullptr, true};
        matchedp->addStmtsp(new AstAssign{
            flp, new AstVarRef{flp, countp, VAccess::WRITE},
            new AstAdd{flp, new AstVarRef{flp, countp, VAccess::READ}, new AstConst{flp, 1U}}});
        matchedp->addStmtsp(new AstIf{flp,
                                      new AstGte{flp, new AstVarRef{flp, countp, VAccess::READ},
                                                 new AstConst{flp, minCount}},
                                      new AstPExprClause{flp}});
        loopp->addStmtsp(new AstIf{flp, condp, matchedp});
        AstDelay* const waitp = new AstDelay{flp, new AstConst{flp, 1U}, /*isCycle=*/true};
        loopp->addStmtsp(unbounded ? static_cast<AstNode*>(waitp)
                                   : static_cast<AstNode*>(new AstIf{
                                         flp,
                                         new AstLt{flp, new AstVarRef{flp, countp, VAccess::READ},
                                                   new AstConst{flp, maxCount}},
                                         waitp}));
        bodyp->addStmtsp(loopp);
        VL_DO_DANGLING(pushDeletep(gotop), gotop);
        return bodyp;
    }

    static bool isProcessNonConsCoverSpec(const AstPropSpec* specp) {
        const AstSNonConsRep* const repp = specp ? VN_CAST(specp->propp(), SNonConsRep) : nullptr;
        const AstConst* const countp = repp ? VN_CAST(repp->countp(), Const) : nullptr;
        return repp && countp && !countp->isZero()
               && (!repp->maxCountp() || VN_IS(repp->maxCountp(), Const)
                   || VN_IS(repp->maxCountp(), Unbounded))
               && !repp->exprp()->isMultiCycleSva()
               && !repp->exprp()->exists([](const AstExprStmt*) { return true; });
    }

    AstNode* lowerNonConsCover(AstSNonConsRep* repp) {
        FileLine* const flp = repp->fileline();
        AstNodeExpr* const condp = repp->exprp()->unlinkFrBack();
        const unsigned minCount = VN_AS(repp->countp(), Const)->toUInt();
        const bool unbounded = VN_IS(repp->maxCountp(), Unbounded);
        const unsigned maxCount = repp->maxCountp() && !unbounded
                                      ? VN_AS(repp->maxCountp(), Const)->toUInt()
                                      : minCount;
        AstBegin* const bodyp = new AstBegin{flp, "", nullptr, true};
        AstVar* const countp = new AstVar{flp, VVarType::BLOCKTEMP, "__VcoverNonConsCount",
                                          repp->findBasicDType(VBasicDTypeKwd::UINT32)};
        countp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
        bodyp->addDeclsp(countp);
        bodyp->addStmtsp(
            new AstAssign{flp, new AstVarRef{flp, countp, VAccess::WRITE}, new AstConst{flp, 0U}});

        AstLoop* const loopp = new AstLoop{flp};
        loopp->addStmtsp(new AstLoopTest{
            flp, loopp,
            unbounded ? static_cast<AstNodeExpr*>(new AstConst{flp, AstConst::BitTrue{}})
                      : static_cast<AstNodeExpr*>(
                            new AstLte{flp, new AstVarRef{flp, countp, VAccess::READ},
                                       new AstConst{flp, maxCount}})});
        loopp->addStmtsp(
            new AstIf{flp, condp,
                      new AstAssign{flp, new AstVarRef{flp, countp, VAccess::WRITE},
                                    new AstAdd{flp, new AstVarRef{flp, countp, VAccess::READ},
                                               new AstConst{flp, 1U}}}});
        AstNodeExpr* endpointp = new AstGte{flp, new AstVarRef{flp, countp, VAccess::READ},
                                            new AstConst{flp, minCount}};
        if (!unbounded) {
            endpointp = new AstLogAnd{flp, endpointp,
                                      new AstLte{flp, new AstVarRef{flp, countp, VAccess::READ},
                                                 new AstConst{flp, maxCount}}};
        }
        loopp->addStmtsp(new AstIf{flp, endpointp, new AstPExprClause{flp}});
        AstNodeExpr* const continuep
            = unbounded ? static_cast<AstNodeExpr*>(new AstConst{flp, AstConst::BitTrue{}})
                        : static_cast<AstNodeExpr*>(
                              new AstLte{flp, new AstVarRef{flp, countp, VAccess::READ},
                                         new AstConst{flp, maxCount}});
        loopp->addStmtsp(
            new AstIf{flp, continuep, new AstDelay{flp, new AstConst{flp, 1U}, /*isCycle=*/true}});
        bodyp->addStmtsp(loopp);
        VL_DO_DANGLING(pushDeletep(repp), repp);
        return bodyp;
    }

    AstPExpr* lowerDirectNonConsRangeProperty(AstNodeExpr* propertyp) {
        FileLine* const flp = propertyp->fileline();
        AstImplication* const implp = VN_CAST(propertyp, Implication);
        AstNodeExpr* antecedentp = nullptr;
        AstSNonConsRep* repp = nullptr;
        bool overlapped = true;
        if (implp) {
            antecedentp = implp->lhsp()->unlinkFrBack();
            repp = VN_AS(implp->rhsp()->unlinkFrBack(), SNonConsRep);
            overlapped = implp->isOverlapped();
        } else {
            repp = VN_AS(propertyp, SNonConsRep);
        }

        AstNodeExpr* const exprp = repp->exprp()->unlinkFrBack();
        AstNodeExpr* const countp = repp->countp()->unlinkFrBack();
        AstPExpr* const repetitionp = createRepPExpr(flp, exprp, countp, nullptr, true, true);
        AstBegin* const repetitionBodyp = repetitionp->bodyp()->unlinkFrBack();
        VL_DO_DANGLING(pushDeletep(repetitionp), repetitionp);

        AstBegin* const bodyp = new AstBegin{flp, "", nullptr, true};
        addDynamicAttemptLocals(bodyp);
        if (antecedentp) {
            AstNode* matchItemsp = nullptr;
            if (AstExprStmt* const itemp = VN_CAST(antecedentp, ExprStmt)) {
                antecedentp = itemp->resultp()->unlinkFrBack();
                if (itemp->stmtsp()) matchItemsp = itemp->stmtsp()->unlinkFrBackWithNext();
                VL_DO_DANGLING(pushDeletep(itemp), itemp);
            }
            AstBegin* const triggeredp = new AstBegin{flp, "", matchItemsp, true};
            if (!overlapped) {
                triggeredp->addStmtsp(new AstDelay{flp, new AstConst{flp, 1U}, /*isCycle=*/true});
            }
            triggeredp->addStmtsp(repetitionBodyp);
            AstNode* const vacuousp = m_underCover ? nullptr : new AstPExprClause{flp, true, true};
            bodyp->addStmtsp(new AstIf{flp, antecedentp, triggeredp, vacuousp});
            VL_DO_DANGLING(pushDeletep(repp), repp);
            VL_DO_DANGLING(pushDeletep(implp), implp);
        } else {
            bodyp->addStmtsp(repetitionBodyp);
            VL_DO_DANGLING(pushDeletep(repp), repp);
        }
        return new AstPExpr{flp, bodyp, propertyp->dtypep()};
    }

    AstPExpr* lowerThroughoutGotoProperty(AstNodeExpr* propertyp) {
        FileLine* const flp = propertyp->fileline();
        AstNodeDType* const dtypep = propertyp->dtypep();
        AstImplication* const implp = VN_CAST(propertyp, Implication);
        AstNodeExpr* antecedentp = nullptr;
        AstSThroughout* throughoutp = nullptr;
        bool overlapped = true;
        if (implp) {
            antecedentp = implp->lhsp()->unlinkFrBack();
            throughoutp = VN_AS(implp->rhsp()->unlinkFrBack(), SThroughout);
            overlapped = implp->isOverlapped();
        } else {
            throughoutp = VN_AS(propertyp, SThroughout);
        }

        AstNodeExpr* const guardp = throughoutp->lhsp()->unlinkFrBack();
        AstSGotoRep* const gotop = VN_AS(throughoutp->rhsp()->unlinkFrBack(), SGotoRep);
        AstNodeExpr* const exprp = gotop->exprp()->unlinkFrBack();
        AstNodeExpr* const countp = gotop->countp()->unlinkFrBack();
        AstPExpr* const repetitionp
            = createRepPExpr(flp, exprp, countp, nullptr, true, false, guardp);
        AstBegin* const repetitionBodyp = repetitionp->bodyp()->unlinkFrBack();
        VL_DO_DANGLING(pushDeletep(repetitionp), repetitionp);

        AstBegin* const bodyp = new AstBegin{flp, "", nullptr, true};
        addDynamicAttemptLocals(bodyp);
        if (antecedentp) {
            AstBegin* const triggeredp = new AstBegin{flp, "", nullptr, true};
            if (!overlapped) {
                triggeredp->addStmtsp(new AstDelay{flp, new AstConst{flp, 1U}, /*isCycle=*/true});
            }
            triggeredp->addStmtsp(repetitionBodyp);
            bodyp->addStmtsp(lowerFixedLinearSequence(antecedentp, triggeredp,
                                                      m_underCover ? LinearRejectKind::NONE
                                                                   : LinearRejectKind::VACUOUS));
        } else {
            bodyp->addStmtsp(repetitionBodyp);
        }
        VL_DO_DANGLING(pushDeletep(gotop), gotop);
        VL_DO_DANGLING(pushDeletep(throughoutp), throughoutp);
        if (implp) VL_DO_DANGLING(pushDeletep(implp), implp);
        return new AstPExpr{flp, bodyp, dtypep};
    }

    static bool isProcessCoverRangeSpec(const AstPropSpec* specp) {
        const AstSExpr* const sexprp = specp ? VN_CAST(specp->propp(), SExpr) : nullptr;
        const AstDelay* const delayp = sexprp ? VN_CAST(sexprp->delayp(), Delay) : nullptr;
        return delayp && delayp->isCycleDelay() && delayp->isRangeDelay() && !delayp->isUnbounded()
               && VN_IS(delayp->lhsp(), Const) && VN_IS(delayp->rhsp(), Const)
               && (!sexprp->preExprp() || !sexprp->preExprp()->isMultiCycleSva())
               && !sexprp->exprp()->isMultiCycleSva() && !hasSequenceMatchItems(sexprp);
    }

    AstNode* lowerCoverRange(AstSExpr* sexprp) {
        FileLine* const flp = sexprp->fileline();
        AstDelay* const delayp = VN_AS(sexprp->delayp(), Delay);
        const unsigned lo = VN_AS(delayp->lhsp(), Const)->toUInt();
        const unsigned hi = VN_AS(delayp->rhsp(), Const)->toUInt();
        AstNodeExpr* const prep
            = sexprp->preExprp()
                  ? sexprp->preExprp()->unlinkFrBack()
                  : static_cast<AstNodeExpr*>(new AstConst{flp, AstConst::BitTrue{}});
        AstNodeExpr* const endpointp = sexprp->exprp()->unlinkFrBack();

        AstBegin* const searchp = new AstBegin{flp, "", nullptr, true};
        AstVar* const remainingp = new AstVar{flp, VVarType::BLOCKTEMP, "__VcoverRangeRemaining",
                                              sexprp->findBasicDType(VBasicDTypeKwd::UINT32)};
        remainingp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
        searchp->addDeclsp(remainingp);
        searchp->addStmtsp(new AstAssign{flp, new AstVarRef{flp, remainingp, VAccess::WRITE},
                                         new AstConst{flp, hi - lo + 1U}});
        if (lo) { searchp->addStmtsp(new AstDelay{flp, new AstConst{flp, lo}, /*isCycle=*/true}); }
        AstLoop* const loopp = new AstLoop{flp};
        // This loop is part of an automatic assertion attempt.  Unrolling it would move the
        // iteration state into separate generated tasks, where overlapping attempts could share
        // it.
        loopp->unroll(VOptionBool::OPT_FALSE);
        loopp->addStmtsp(
            new AstLoopTest{flp, loopp,
                            new AstNeq{flp, new AstVarRef{flp, remainingp, VAccess::READ},
                                       new AstConst{flp, 0U}}});
        loopp->addStmtsp(new AstIf{flp, endpointp, new AstPExprClause{flp}});
        loopp->addStmtsp(
            new AstAssign{flp, new AstVarRef{flp, remainingp, VAccess::WRITE},
                          new AstSub{flp, new AstVarRef{flp, remainingp, VAccess::READ},
                                     new AstConst{flp, 1U}}});
        loopp->addStmtsp(new AstIf{
            flp,
            new AstNeq{flp, new AstVarRef{flp, remainingp, VAccess::READ}, new AstConst{flp, 0U}},
            new AstDelay{flp, new AstConst{flp, 1U}, /*isCycle=*/true}});
        searchp->addStmtsp(loopp);
        AstIf* const resultp = new AstIf{flp, prep, searchp};
        VL_DO_DANGLING(pushDeletep(sexprp), sexprp);
        return resultp;
    }

    static bool isProcessExpandedCoverRangeSpec(const AstPropSpec* specp) {
        const AstNodeExpr* const sequencep = specp ? VN_CAST(specp->propp(), NodeExpr) : nullptr;
        if (!sequencep || hasSequenceMatchItems(sequencep)
            || !sequencep->exists([](const AstDelay* delayp) {
                   return delayp->isCycleDelay() && delayp->isRangeDelay();
               })) {
            return false;
        }
        size_t count = 0;
        return finiteRangeExpansionCount(
                   sequencep, static_cast<size_t>(v3Global.opt.assertUnrollLimit()), count)
               && count > 1;
    }

    static bool expandedCoverRangeExceedsLimit(const AstPropSpec* specp) {
        const AstNodeExpr* const sequencep = specp ? VN_CAST(specp->propp(), NodeExpr) : nullptr;
        if (!sequencep || hasSequenceMatchItems(sequencep)
            || !sequencep->exists([](const AstDelay* delayp) {
                   return delayp->isCycleDelay() && delayp->isRangeDelay();
               })) {
            return false;
        }
        size_t count = 0;
        return finiteRangeExpansionCount(sequencep, std::numeric_limits<size_t>::max(), count)
               && !finiteRangeExpansionCount(
                   sequencep, static_cast<size_t>(v3Global.opt.assertUnrollLimit()), count);
    }

    // A top-level finite sequence with several legal endpoint paths is one property attempt,
    // not one independent assertion result per NFA branch.  Route it through the process-backed
    // property-OR scheduler so the first successful endpoint resolves the attempt once, and
    // exhaustion reports exactly one failure.  Cover sequences deliberately use the separate
    // all-endpoint producer below.
    static bool isFiniteExpandedSequenceOutcomeOperand(const AstNodeExpr* const sequencep) {
        if (!sequencep || VN_IS(sequencep, Implication) || VN_IS(sequencep, SOr)) return false;
        size_t count = 0;
        return finiteRangeExpansionCount(
                   sequencep, static_cast<size_t>(v3Global.opt.assertUnrollLimit()), count)
               && count > 1;
    }

    // A finite sequence can require process materialization even when it produces only one
    // endpoint path. Exact repetition and fixed match-item sequences are the common cases.
    static bool isFiniteMaterializedSequenceOutcomeOperand(const AstNodeExpr* const sequencep) {
        if (!sequencep || VN_IS(sequencep, Implication) || VN_IS(sequencep, SOr)
            || isFixedPropertySequenceOperand(sequencep)) {
            return false;
        }
        size_t count = 0;
        return finiteRangeExpansionCount(
                   sequencep, static_cast<size_t>(v3Global.opt.assertUnrollLimit()), count)
               && count >= 1;
    }

    // A sequence disjunction used as a property has one existential outcome. Count every
    // finite realization across all branches so the process scheduler can preserve branch
    // payload and range endpoints without admitting unbounded or multiclocked operands.
    static bool finiteSequenceDisjunctionExpansionCount(const AstNodeExpr* const sequencep,
                                                        size_t limit, size_t& count) {
        if (const AstSOr* const orp = VN_CAST(sequencep, SOr)) {
            size_t leftCount = 0;
            size_t rightCount = 0;
            if (!finiteSequenceDisjunctionExpansionCount(orp->lhsp(), limit, leftCount)
                || !finiteSequenceDisjunctionExpansionCount(orp->rhsp(), limit, rightCount)
                || leftCount > limit || rightCount > limit - leftCount) {
                return false;
            }
            count = leftCount + rightCount;
            return true;
        }
        return finiteRangeExpansionCount(sequencep, limit, count);
    }

    static bool isFiniteSequenceDisjunctionOutcomeOperand(const AstNodeExpr* const sequencep) {
        const AstNodeExpr* disjunctionp = sequencep;
        if (const AstImplication* const implp = VN_CAST(sequencep, Implication)) {
            const AstExprStmt* const holderp = VN_CAST(implp->lhsp(), ExprStmt);
            const AstNodeExpr* const antecedentp = holderp ? holderp->resultp() : implp->lhsp();
            if (implp->isFollowedBy() || antecedentp->isMultiCycleSva()
                || antecedentp->exists([](const AstExprStmt*) { return true; })
                || antecedentp->exists([](const AstSClocked*) { return true; })) {
                return false;
            }
            disjunctionp = implp->rhsp();
        }
        if (!VN_IS(disjunctionp, SOr)) return false;
        size_t count = 0;
        return finiteSequenceDisjunctionExpansionCount(disjunctionp,
                                                       std::numeric_limits<size_t>::max(), count)
               && count >= 2;
    }

    static bool isProcessExpandedSequencePropertySpec(const AstPropSpec* specp) {
        const AstNodeExpr* const sequencep = specp ? VN_CAST(specp->propp(), NodeExpr) : nullptr;
        return isFiniteExpandedSequenceOutcomeOperand(sequencep);
    }

    static bool expandedSequencePropertyExceedsLimit(const AstPropSpec* specp) {
        const AstNodeExpr* const sequencep = specp ? VN_CAST(specp->propp(), NodeExpr) : nullptr;
        if (!sequencep || VN_IS(sequencep, Implication) || VN_IS(sequencep, SOr)) return false;
        size_t count = 0;
        return finiteRangeExpansionCount(sequencep, std::numeric_limits<size_t>::max(), count)
               && !finiteRangeExpansionCount(
                   sequencep, static_cast<size_t>(v3Global.opt.assertUnrollLimit()), count);
    }

    static bool isFiniteMultiCycleRepetition(const AstSConsRep* repp, size_t limit) {
        if (!repp || repp->unbounded() || !VN_IS(repp->countp(), Const)
            || (repp->maxCountp() && !VN_IS(repp->maxCountp(), Const))
            || !repp->exprp()->isMultiCycleSva()) {
            return false;
        }
        size_t count = 0;
        return finiteRangeExpansionCount(repp, limit, count) && count >= 1;
    }

    // An unbounded repetition of a fixed-linear, multi-cycle operand cannot be expanded into
    // endpoint paths.  It needs one runtime producer per assertion attempt.  Keep this
    // classifier deliberately about the operand topology, not about match-item payload: the
    // process producer below owns an automatic frame and therefore supports ordered match
    // items and property locals as well as payload-free operands.
    static bool isUnboundedMultiCycleRepetition(const AstSConsRep* repp) {
        const AstConst* const countp = repp ? VN_CAST(repp->countp(), Const) : nullptr;
        return repp && repp->unbounded() && !repp->maxCountp() && countp && !countp->isZero()
               && repp->exprp()->isMultiCycleSva() && isFixedLinearSequence(repp->exprp())
               && !repp->exprp()->exists([](const AstSClocked*) { return true; });
    }

    // A finite variable-endpoint operand under [*M:$] creates an unbounded branching tree.
    // The static NFA cannot retain duplicate tokens at one state, while exact-minimum expansion
    // is only valid for existential property/consequent consumers.  Antecedents and cover
    // sequences route to the dynamic queue-backed producer below.
    static bool isUnboundedBranchingMultiCycleRepetition(const AstSConsRep* repp) {
        const AstConst* const countp = repp ? VN_CAST(repp->countp(), Const) : nullptr;
        if (!repp || !repp->unbounded() || repp->maxCountp() || !countp || countp->isZero()
            || !repp->exprp()->isMultiCycleSva()
            || repp->exprp()->exists([](const AstSClocked*) { return true; })) {
            return false;
        }
        size_t count = 0;
        return finiteRangeExpansionCount(
                   repp->exprp(), static_cast<size_t>(v3Global.opt.assertUnrollLimit()), count)
               && count > 1;
    }

    static bool isBranchingRepetitionConsequence(const AstNodeExpr* consequencep) {
        size_t count = 0;
        return (finiteRangeExpansionCount(
                    consequencep, static_cast<size_t>(v3Global.opt.assertUnrollLimit()), count)
                && count >= 1)
               || isFiniteAndSequenceWithinLimit(VN_CAST(consequencep, SAnd))
               || isFiniteIntersectSequenceWithinLimit(VN_CAST(consequencep, SIntersect))
               || isFiniteWithinSequenceWithinLimit(VN_CAST(consequencep, SWithin));
    }

    static const AstSConsRep* unboundedBranchingMultiCycleRepetition(const AstPropSpec* specp) {
        const AstNodeExpr* const propertyp = specp ? VN_CAST(specp->propp(), NodeExpr) : nullptr;
        if (!propertyp) return nullptr;
        if (const AstSConsRep* const repp = VN_CAST(propertyp, SConsRep)) {
            return isUnboundedBranchingMultiCycleRepetition(repp) ? repp : nullptr;
        }
        const AstImplication* const implp = VN_CAST(propertyp, Implication);
        if (!implp) return nullptr;
        const AstSConsRep* const repp = VN_CAST(implp->lhsp(), SConsRep);
        return repp && isBranchingRepetitionConsequence(implp->rhsp())
                       && isUnboundedBranchingMultiCycleRepetition(repp)
                   ? repp
                   : nullptr;
    }

    static const AstSConsRep* unboundedMultiCycleRepetition(const AstPropSpec* specp) {
        const AstNodeExpr* const propertyp = specp ? VN_CAST(specp->propp(), NodeExpr) : nullptr;
        if (!propertyp) return nullptr;
        if (const AstSConsRep* const repp = VN_CAST(propertyp, SConsRep)) {
            return isUnboundedMultiCycleRepetition(repp) ? repp : nullptr;
        }
        const AstImplication* const implp = VN_CAST(propertyp, Implication);
        if (!implp) return nullptr;
        if (const AstSConsRep* const repp = VN_CAST(implp->lhsp(), SConsRep)) {
            if (isFixedLinearSequence(implp->rhsp()) && isUnboundedMultiCycleRepetition(repp)) {
                return repp;
            }
        }
        if (const AstSConsRep* const repp = VN_CAST(implp->rhsp(), SConsRep)) {
            if (isFixedLinearSequence(implp->lhsp()) && isUnboundedMultiCycleRepetition(repp)) {
                return repp;
            }
        }
        return nullptr;
    }

    static const AstSConsRep* finiteMultiCycleRepetitionExpr(const AstNodeExpr* propertyp) {
        if (!propertyp) return nullptr;
        const size_t limit = static_cast<size_t>(v3Global.opt.assertUnrollLimit());
        if (const AstSConsRep* const repp = VN_CAST(propertyp, SConsRep)) {
            return isFiniteMultiCycleRepetition(repp, limit) ? repp : nullptr;
        }
        const AstImplication* const implp = VN_CAST(propertyp, Implication);
        if (!implp) return nullptr;
        if (const AstSConsRep* const repp = VN_CAST(implp->lhsp(), SConsRep)) {
            if (isFixedLinearSequence(implp->rhsp())
                && isFiniteMultiCycleRepetition(repp, limit)) {
                return repp;
            }
        }
        if (const AstSConsRep* const repp = VN_CAST(implp->rhsp(), SConsRep)) {
            if (!implp->isFollowedBy() && isFixedLinearSequence(implp->lhsp())
                && isFiniteMultiCycleRepetition(repp, limit)) {
                return repp;
            }
        }
        // Keep following a fixed-linear implication continuation.  This admits a repeated
        // multi-cycle antecedent of #-#/#=# below a common outer gate while preserving the
        // complete tree for lowerLinearImplicationTree's endpoint continuation.
        if (!implp->isFollowedBy() && isFixedLinearSequence(implp->lhsp())) {
            return finiteMultiCycleRepetitionExpr(implp->rhsp());
        }
        return nullptr;
    }

    static const AstSConsRep* finiteMultiCycleRepetition(const AstPropSpec* specp) {
        return specp ? finiteMultiCycleRepetitionExpr(VN_CAST(specp->propp(), NodeExpr)) : nullptr;
    }

    // Locate a followed-by whose finite antecedent expands into independently evaluated
    // fixed-linear paths.  Consecutive repetition plus a suffix and variable-length throughout
    // are both endpoint producers: every expanded path starts its own followed-by consequence.
    // A fixed-linear outer implication is only a gate and does not change ownership of the
    // nested endpoint producer.
    static const AstImplication* finiteExpandedFollowedByExpr(const AstNodeExpr* propertyp,
                                                              size_t limit) {
        const AstImplication* const implp = VN_CAST(propertyp, Implication);
        if (!implp) return nullptr;
        if (implp->isFollowedBy()) {
            if (!isFixedLinearSequence(implp->rhsp()) || VN_IS(implp->lhsp(), SConsRep)) {
                return nullptr;
            }
            size_t count = 0;
            if (!finiteRangeExpansionCount(implp->lhsp(), limit, count)) return nullptr;
            const bool hasConsecutiveSuffix
                = implp->lhsp()->exists([](const AstSConsRep*) { return true; });
            const bool hasVariableThroughout
                = implp->lhsp()->exists([](const AstSThroughout*) { return true; }) && count > 1;
            return hasConsecutiveSuffix || hasVariableThroughout ? implp : nullptr;
        }
        return isFixedLinearSequence(implp->lhsp())
                   ? finiteExpandedFollowedByExpr(implp->rhsp(), limit)
                   : nullptr;
    }

    static bool isProcessFiniteExpandedFollowedBySpec(const AstPropSpec* specp) {
        return specp
               && finiteExpandedFollowedByExpr(
                   VN_AS(specp->propp(), NodeExpr),
                   static_cast<size_t>(v3Global.opt.assertUnrollLimit()));
    }

    static const AstImplication* finiteExpandedFollowedByExceedsLimit(const AstPropSpec* specp) {
        if (!specp || v3Global.opt.assertUnrollLimit() < 0) return nullptr;
        const AstNodeExpr* const propertyp = VN_AS(specp->propp(), NodeExpr);
        const AstImplication* const unlimitedp
            = finiteExpandedFollowedByExpr(propertyp, std::numeric_limits<size_t>::max());
        return unlimitedp
                       && !finiteExpandedFollowedByExpr(
                           propertyp, static_cast<size_t>(v3Global.opt.assertUnrollLimit()))
                   ? unlimitedp
                   : nullptr;
    }

    static bool isProcessAbortBody(const AstNodeExpr* bodyp) {
        if (!bodyp) return false;
        if (finiteMultiCycleRepetitionExpr(bodyp) || isFixedLinearSequence(bodyp)) return true;
        const AstImplication* const implp = VN_CAST(bodyp, Implication);
        return implp && !implp->isFollowedBy() && isFixedLinearSequence(implp->lhsp())
               && isFixedLinearSequence(implp->rhsp());
    }

    static const AstAbortOn* processAttemptAbort(const AstPropSpec* specp) {
        const AstNodeExpr* propertyp = specp ? VN_CAST(specp->propp(), NodeExpr) : nullptr;
        while (const AstLogNot* const notp = VN_CAST(propertyp, LogNot)) propertyp = notp->lhsp();
        if (const AstAbortOn* const abortp = VN_CAST(propertyp, AbortOn)) {
            return isProcessAbortBody(abortp->propp()) ? abortp : nullptr;
        }
        const AstImplication* const implicationp = VN_CAST(propertyp, Implication);
        const AstAbortOn* const abortp
            = implicationp ? VN_CAST(implicationp->rhsp(), AbortOn) : nullptr;
        return abortp && isFixedLinearSequence(implicationp->lhsp())
                       && isProcessAbortBody(abortp->propp())
                   ? abortp
                   : nullptr;
    }

    static bool finiteMultiCycleRepetitionExceedsLimit(const AstPropSpec* specp) {
        const AstNodeExpr* const propertyp = specp ? VN_CAST(specp->propp(), NodeExpr) : nullptr;
        const AstImplication* const implp = VN_CAST(propertyp, Implication);
        const AstSConsRep* repp = VN_CAST(propertyp, SConsRep);
        if (!repp && implp) {
            if (const AstSConsRep* const lhsRepp = VN_CAST(implp->lhsp(), SConsRep)) {
                if (isFixedLinearSequence(implp->rhsp())) repp = lhsRepp;
            }
            if (!repp) {
                if (const AstSConsRep* const rhsRepp = VN_CAST(implp->rhsp(), SConsRep)) {
                    if (!implp->isFollowedBy() && isFixedLinearSequence(implp->lhsp())) {
                        repp = rhsRepp;
                    }
                }
            }
        }
        if (!repp || !repp->exprp()->isMultiCycleSva() || repp->unbounded()
            || !VN_IS(repp->countp(), Const)
            || (repp->maxCountp() && !VN_IS(repp->maxCountp(), Const))) {
            return false;
        }
        size_t count = 0;
        return finiteRangeExpansionCount(repp, std::numeric_limits<size_t>::max(), count)
               && !finiteRangeExpansionCount(
                   repp, static_cast<size_t>(v3Global.opt.assertUnrollLimit()), count);
    }

    AstNode* lowerMaterializedSequenceProperty(AstNodeExpr* sequencep,
                                               const std::vector<AstVar*>& attemptLocals) {
        std::vector<AstNodeExpr*> paths;
        expandFiniteRangePaths(sequencep, paths);
        UASSERT_OBJ(!paths.empty(), sequencep, "Materialized sequence property has no paths");
        VL_DO_DANGLING(pushDeletep(sequencep), sequencep);
        if (paths.size() == 1) {
            FileLine* const flp = paths.front()->fileline();
            AstBegin* const bodyp = new AstBegin{flp, "", nullptr, true};
            std::unordered_map<const AstVar*, AstVar*> localMap;
            for (AstVar* const localp : attemptLocals) {
                AstVar* const newVarp = new AstVar{localp->fileline(), VVarType::BLOCKTEMP,
                                                   m_propVarNames.get(localp), localp->dtypep()};
                copyOriginalName(newVarp, localp);
                newVarp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
                localMap.emplace(localp, newVarp);
                bodyp->addDeclsp(newVarp);
            }
            for (AstVar* const localp : attemptLocals) {
                bodyp->addStmtsp(
                    new AstAssign{flp, new AstVarRef{flp, localMap.at(localp), VAccess::WRITE},
                                  new AstVarRef{flp, localp, VAccess::READ}});
            }
            rebindAttemptLocals(paths.front(), localMap);
            bodyp->addStmtsp(lowerFixedLinearSequence(paths.front(), new AstPExprClause{flp},
                                                      LinearRejectKind::FAIL));
            return bodyp;
        }
        AstNodeExpr* disjunctionp = paths.front();
        for (size_t index = 1; index < paths.size(); ++index) {
            disjunctionp = new AstSOr{disjunctionp->fileline(), disjunctionp, paths[index]};
        }
        return lowerLinearPropertyDisjunction(disjunctionp, attemptLocals);
    }

    AstNode* lowerMaterializedSequenceDisjunction(AstNodeExpr* sequencep,
                                                  const std::vector<AstVar*>& attemptLocals,
                                                  AstSenItem* currentClockp) {
        AstImplication* const implicationp = VN_CAST(sequencep, Implication);
        AstNodeExpr* const branchesp
            = implicationp ? implicationp->rhsp()->unlinkFrBack() : sequencep;
        std::vector<AstNodeExpr*> paths;
        const auto expandBranches = [&](const auto& self, AstNodeExpr* branchp) -> void {
            if (AstSOr* const orp = VN_CAST(branchp, SOr)) {
                AstNodeExpr* const leftp = orp->lhsp()->unlinkFrBack();
                AstNodeExpr* const rightp = orp->rhsp()->unlinkFrBack();
                VL_DO_DANGLING(pushDeletep(orp), orp);
                self(self, leftp);
                self(self, rightp);
                return;
            }
            expandFiniteRangePaths(branchp, paths);
            VL_DO_DANGLING(pushDeletep(branchp), branchp);
        };
        expandBranches(expandBranches, branchesp);
        UASSERT_OBJ(paths.size() >= 2, paths.front(),
                    "Materialized sequence disjunction has fewer than two paths");
        AstNodeExpr* disjunctionp = paths.front();
        for (size_t index = 1; index < paths.size(); ++index) {
            disjunctionp = new AstSOr{disjunctionp->fileline(), disjunctionp, paths[index]};
        }
        if (implicationp) implicationp->rhsp(disjunctionp);
        return lowerLinearPropertyDisjunction(
            implicationp ? static_cast<AstNodeExpr*>(implicationp) : disjunctionp, attemptLocals,
            nullptr, currentClockp);
    }

    AstNode* lowerFiniteMultiCycleRepetitionProperty(AstNodeExpr* propertyp,
                                                     const std::vector<AstVar*>& attemptLocals,
                                                     AstSenItem* semanticClockp,
                                                     AstNode* onMatchp = nullptr,
                                                     AstSenItem* scheduleClockp = nullptr) {
        FileLine* const flp = propertyp->fileline();
        if (!onMatchp) onMatchp = new AstPExprClause{flp};
        AstImplication* const implp = VN_CAST(propertyp, Implication);
        const bool antecedent = implp && VN_IS(implp->lhsp(), SConsRep);

        AstNodeExpr* const detachedp
            = implp ? (antecedent ? implp->lhsp() : implp->rhsp())->unlinkFrBack() : propertyp;
        std::vector<AstNodeExpr*> paths;
        expandFiniteRangePaths(detachedp, paths);
        VL_DO_DANGLING(pushDeletep(detachedp), detachedp);
        UASSERT_OBJ(!paths.empty(), propertyp, "Finite repetition has no endpoint paths");
        AstNodeExpr* expandedp = paths.front();
        for (size_t index = 1; index < paths.size(); ++index) {
            expandedp = new AstSOr{flp, expandedp, paths[index]};
        }

        if (!implp) {
            if (paths.size() == 1) {
                return lowerFixedLinearSequence(expandedp, onMatchp,
                                                m_underCover ? LinearRejectKind::NONE
                                                             : LinearRejectKind::FAIL,
                                                semanticClockp);
            }
            return lowerLinearPropertyDisjunction(expandedp, attemptLocals, onMatchp,
                                                  scheduleClockp);
        }

        if (antecedent) {
            implp->lhsp(expandedp);
            return lowerLinearImplicationTree(implp, onMatchp, semanticClockp, &attemptLocals);
        }
        implp->rhsp(expandedp);
        if (paths.size() == 1) {
            return lowerLinearImplicationTree(implp, onMatchp, semanticClockp, &attemptLocals);
        }
        return lowerLinearPropertyDisjunction(implp, attemptLocals, onMatchp, scheduleClockp);
    }

    AstNode* lowerFiniteExpandedFollowedByProperty(AstNodeExpr* propertyp,
                                                   const std::vector<AstVar*>& attemptLocals,
                                                   AstSenItem* semanticClockp,
                                                   AstNode* onMatchp = nullptr) {
        if (!onMatchp) onMatchp = new AstPExprClause{propertyp->fileline()};
        AstImplication* const implp = VN_AS(propertyp, Implication);
        if (!implp->isFollowedBy()) {
            return lowerLinearImplicationTree(propertyp, onMatchp, semanticClockp, &attemptLocals);
        }

        AstNodeExpr* const antecedentp = implp->lhsp()->unlinkFrBack();
        std::vector<AstNodeExpr*> paths;
        expandFiniteRangePaths(antecedentp, paths);
        VL_DO_DANGLING(pushDeletep(antecedentp), antecedentp);
        UASSERT_OBJ(!paths.empty(), implp, "Finite followed-by antecedent has no endpoint paths");
        for (AstNodeExpr*& pathp : paths) {
            if (!pathp->exists([](const AstSThroughout*) { return true; })) continue;
            AstNodeExpr* const oldp = pathp;
            pathp = materializeFixedPath(oldp);
            VL_DO_DANGLING(pushDeletep(oldp), oldp);
        }
        AstNodeExpr* expandedp = paths.front();
        for (size_t index = 1; index < paths.size(); ++index) {
            expandedp = new AstSOr{implp->fileline(), expandedp, paths[index]};
        }
        implp->lhsp(expandedp);
        return lowerLinearImplicationTree(propertyp, onMatchp, semanticClockp, &attemptLocals);
    }

    static AstNodeExpr* cloneAbortCondition(AstNodeExpr* condp, bool synchronous) {
        AstNodeExpr* const clonep = condp->cloneTreePure(false);
        if (synchronous) return clonep;
        // The durable internal marker survives the pass boundary into V3Assert, where it
        // cancels the enclosing property's implicit sampled-value context for this subtree.
        // Async abort conditions must observe live changes between assertion clocks.
        return new AstSampled{clonep->fileline(), clonep, clonep->dtypep(), true, true};
    }

    AstNode* lowerProcessAbort(FileLine* flp, AstNodeExpr* condp, VAbortKind kind,
                               AstNode* loweredBodyp, AstSenItem* semanticClockp) {
        UASSERT_OBJ(semanticClockp, condp, "Process-backed abort has no semantic clock");
        AstBegin* const resultp = new AstBegin{flp, "", nullptr, true};
        AstVar* const resolvedp
            = new AstVar{flp, VVarType::BLOCKTEMP, "__VabortResolved", condp->findBitDType()};
        resolvedp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);

        // Whichever branch runs first owns the outcome.  A body endpoint that coincides with an
        // abort still checks the abort condition before publishing its original verdict, so the
        // result does not depend on coroutine scheduling order.
        std::vector<AstPExprClause*> clauses;
        loweredBodyp->foreach([&](AstPExprClause* const clausep) { clauses.push_back(clausep); });
        for (AstPExprClause* const clausep : clauses) {
            VNRelinker relinkHandle;
            clausep->unlinkFrBack(&relinkHandle);
            AstBegin* const oncep = new AstBegin{flp, "", nullptr, true};
            oncep->addStmtsp(new AstAssign{flp, new AstVarRef{flp, resolvedp, VAccess::WRITE},
                                           new AstConst{flp, AstConst::BitTrue{}}});
            // IEEE 1800-2023 16.14.8: an abort-controlled evaluation is nonvacuous only
            // when the underlying evaluation is nonvacuous and the abort condition never
            // holds.  Therefore a fired abort always publishes a vacuous outcome, whether
            // it forces success or failure.
            oncep->addStmtsp(new AstIf{flp, cloneAbortCondition(condp, kind.isSync()),
                                       new AstPExprClause{flp, kind.isAccept(), true}, clausep});
            relinkHandle.relink(new AstIf{
                flp, new AstLogNot{flp, new AstVarRef{flp, resolvedp, VAccess::READ}}, oncep});
        }

        AstBegin* const bodyBranchp = new AstBegin{flp, "", loweredBodyp, true};
        AstBegin* const abortBranchp = new AstBegin{flp, "", nullptr, true};
        AstNodeExpr* const initialCondp = cloneAbortCondition(condp, kind.isSync());
        if (kind.isSync()) {
            AstLoop* const loopp = new AstLoop{flp};
            loopp->unroll(VOptionBool::OPT_FALSE);
            loopp->addStmtsp(new AstLoopTest{flp, loopp, new AstLogNot{flp, initialCondp}});
            loopp->addStmtsp(
                makeMulticlockWait(flp, semanticClockp, /*allowCurrentTick=*/false, nullptr));
            abortBranchp->addStmtsp(loopp);
        } else {
            abortBranchp->addStmtsp(new AstWait{flp, initialCondp, nullptr});
        }
        AstBegin* const publishp = new AstBegin{flp, "", nullptr, true};
        publishp->addStmtsp(new AstAssign{flp, new AstVarRef{flp, resolvedp, VAccess::WRITE},
                                          new AstConst{flp, AstConst::BitTrue{}}});
        // Let the underlying property consume any endpoint in this time step before the abort
        // watcher publishes.  The wrapped clauses still give the abort condition precedence
        // over an ordinary success/failure, while an immediately vacuous implication keeps its
        // vacuous classification instead of losing a scheduling race to the watcher.
        publishp->addStmtsp(new AstAwaitObserved{flp});
        publishp->addStmtsp(new AstPExprClause{flp, kind.isAccept(), true});
        abortBranchp->addStmtsp(new AstIf{
            flp, new AstLogNot{flp, new AstVarRef{flp, resolvedp, VAccess::READ}}, publishp});

        AstFork* const racep = new AstFork{flp, VJoinType::JOIN_ANY};
        racep->immediateStart(true);
        // Keep the arbitration flag in the fork's own dynamic frame.  Both branches mutate it,
        // and a join_any branch may otherwise appear to outlive an enclosing automatic block to
        // V3Fork's lifetime analysis even though the following disable fork kills the loser.
        racep->addDeclsp(resolvedp);
        racep->addStmtsp(new AstAssign{flp, new AstVarRef{flp, resolvedp, VAccess::WRITE},
                                       new AstConst{flp, AstConst::BitFalse{}}});
        racep->addForksp(bodyBranchp);
        racep->addForksp(abortBranchp);
        resultp->addStmtsp(racep);
        resultp->addStmtsp(new AstDisableFork{flp});
        VL_DO_DANGLING(pushDeletep(condp), condp);
        return resultp;
    }

    AstNode* lowerNestedDisabledProperty(AstFuncRef* const funcrefp, AstNode* const onMatchp,
                                         AstSenItem* const semanticClockp,
                                         AstNode* const onCancelp = nullptr) {
        FileLine* const flp = funcrefp->fileline();
        const AstProperty* const propp = VN_AS(funcrefp->taskp(), Property);
        UASSERT_OBJ(canLowerNestedDisabledProperty(propp), funcrefp,
                    "Unsupported nested property reached process lowering");
        AstBegin* const resultp = new AstBegin{flp, "", nullptr, true};
        AstNode* initsp = nullptr;
        std::vector<AstVar*> attemptLocals;
        AstPropSpec* const specp
            = cloneNestedPropertySpec(funcrefp, propp, resultp, &initsp, &attemptLocals);
        UASSERT_OBJ(!specp->sensesp() && specp->disablep(), specp,
                    "Nested property lost its inherited clock or disable condition");
        AstNodeExpr* const disablep = specp->disablep()->unlinkFrBack();
        AstNodeExpr* const bodyExprp = VN_AS(specp->propp()->unlinkFrBack(), NodeExpr);
        VL_DO_DANGLING(pushDeletep(specp), specp);
        VL_DO_DANGLING(pushDeletep(funcrefp), funcrefp);

        const bool needsDetachedBarrier = bodyExprp->exists([](const AstImplication* const implp) {
            return isMultiEndpointLinearAntecedent(implp->lhsp());
        });
        AstVar* const outstandingp
            = needsDetachedBarrier ? new AstVar{flp, VVarType::BLOCKTEMP, "__VnestedOutstanding",
                                                m_modp->findUInt64DType()}
                                   : nullptr;
        if (outstandingp) outstandingp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
        AstNode* const loweredBodyp = lowerLinearImplicationTree(
            bodyExprp, onMatchp, semanticClockp, &attemptLocals, outstandingp);

        // The disable condition belongs to this nested property activation, not to the whole
        // outer property.  Suppress an endpoint that coincides with disable becoming true, and
        // race the remaining evaluation against a live asynchronous watcher.  Completing the
        // watcher publishes no outcome, which cancels the enclosing implication attempt without
        // turning it into success, failure, or vacuity.
        std::vector<AstPExprClause*> clauses;
        loweredBodyp->foreach([&](AstPExprClause* const clausep) { clauses.push_back(clausep); });
        for (AstPExprClause* const clausep : clauses) {
            VNRelinker relinker;
            clausep->unlinkFrBack(&relinker);
            relinker.relink(new AstIf{
                flp, new AstLogNot{flp, cloneAbortCondition(disablep, /*synchronous=*/false)},
                clausep});
        }

        AstBegin* const bodyBranchp = new AstBegin{flp, "", loweredBodyp, true};
        if (outstandingp) {
            // A ranged antecedent detaches every consequence so the endpoint search can
            // continue. Wait once at the activation root rather than inside each producer:
            // nested ranged implications share this counter, and an inner producer must not
            // wait for the outer consequence process that is currently executing it.
            bodyBranchp->addStmtsp(
                new AstWait{flp,
                            new AstEq{flp, new AstVarRef{flp, outstandingp, VAccess::READ},
                                      new AstConst{flp, 0U}},
                            nullptr});
        }
        AstBegin* const disableBranchp = new AstBegin{flp, "", nullptr, true};
        disableBranchp->addStmtsp(
            new AstWait{flp, cloneAbortCondition(disablep, /*synchronous=*/false), nullptr});
        if (onCancelp) disableBranchp->addStmtsp(onCancelp->cloneTree(false));

        AstFork* const racep = new AstFork{flp, VJoinType::JOIN_ANY};
        racep->immediateStart(true);
        if (outstandingp) {
            racep->addDeclsp(outstandingp);
            racep->addStmtsp(new AstAssign{flp, new AstVarRef{flp, outstandingp, VAccess::WRITE},
                                           new AstConst{flp, 0U}});
        }
        racep->addForksp(bodyBranchp);
        racep->addForksp(disableBranchp);
        AstBegin* const activep = new AstBegin{flp, "", initsp, true};
        activep->addStmtsp(racep);
        activep->addStmtsp(new AstDisableFork{flp});
        // A disable condition already true at activation suppresses the body, including local
        // initializers and match-item side effects. Once active, the watcher above provides the
        // required asynchronous cancellation.
        resultp->addStmtsp(new AstIf{
            flp, new AstLogNot{flp, cloneAbortCondition(disablep, /*synchronous=*/false)}, activep,
            onCancelp});
        VL_DO_DANGLING(pushDeletep(disablep), disablep);
        return resultp;
    }

    // Lower one [*M:$] producer whose operand has exactly one fixed-linear endpoint.  Direct
    // properties and implication consequents consume the first endpoint at or above M.  An
    // implication antecedent and a cover sequence consume every such endpoint, so the producer
    // continues until one operand instance rejects.  The one-cycle wait between successful
    // operand instances implements the implicit ##1 between consecutive repetitions.
    AstNode* lowerUnboundedMultiCycleProducer(AstSConsRep* repp, AstNode* onEndpointp,
                                              LinearRejectKind rejectKind, bool allEndpoints,
                                              const std::vector<AstVar*>& attemptLocals,
                                              AstSenItem* semanticClockp) {
        FileLine* const flp = repp->fileline();
        AstNodeExpr* const operandp = repp->exprp()->unlinkFrBack();
        const unsigned minCount = VN_AS(repp->countp(), Const)->toUInt();

        AstBegin* const bodyp = new AstBegin{flp, "", nullptr, true};
        AstVar* const countp = new AstVar{flp, VVarType::BLOCKTEMP, "__VunboundedMultiRepCount",
                                          repp->findBasicDType(VBasicDTypeKwd::UINT32)};
        countp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
        AstVar* const activep = new AstVar{flp, VVarType::BLOCKTEMP, "__VunboundedMultiRepActive",
                                           repp->findBitDType()};
        activep->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
        AstVar* const matchedp = new AstVar{flp, VVarType::BLOCKTEMP,
                                            "__VunboundedMultiRepMatched", repp->findBitDType()};
        matchedp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
        AstVar* const endpointSeenp = new AstVar{
            flp, VVarType::BLOCKTEMP, "__VunboundedMultiRepEndpointSeen", repp->findBitDType()};
        endpointSeenp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
        bodyp->addDeclsp(countp);
        bodyp->addDeclsp(activep);
        bodyp->addDeclsp(matchedp);
        bodyp->addDeclsp(endpointSeenp);
        bodyp->addStmtsp(
            new AstAssign{flp, new AstVarRef{flp, countp, VAccess::WRITE}, new AstConst{flp, 0U}});
        bodyp->addStmtsp(new AstAssign{flp, new AstVarRef{flp, activep, VAccess::WRITE},
                                       new AstConst{flp, AstConst::BitTrue{}}});
        bodyp->addStmtsp(new AstAssign{flp, new AstVarRef{flp, endpointSeenp, VAccess::WRITE},
                                       new AstConst{flp, AstConst::BitFalse{}}});

        AstLoop* const loopp = new AstLoop{flp};
        // The timing controls and payload in this loop belong to one automatic assertion
        // attempt.  Do not let generic loop unrolling turn them into module-shared state.
        loopp->unroll(VOptionBool::OPT_FALSE);
        loopp->addStmtsp(new AstLoopTest{flp, loopp, new AstVarRef{flp, activep, VAccess::READ}});
        loopp->addStmtsp(new AstAssign{flp, new AstVarRef{flp, matchedp, VAccess::WRITE},
                                       new AstConst{flp, AstConst::BitFalse{}}});
        loopp->addStmtsp(lowerFixedLinearSequence(
            operandp,
            new AstAssign{flp, new AstVarRef{flp, matchedp, VAccess::WRITE},
                          new AstConst{flp, AstConst::BitTrue{}}},
            LinearRejectKind::NONE, semanticClockp));

        AstBegin* const matchedBodyp = new AstBegin{flp, "", nullptr, true};
        // Only the threshold matters after M successes.  Saturating avoids a very long-running
        // unbounded producer wrapping uint32_t and spuriously stopping endpoint publication.
        matchedBodyp->addStmtsp(new AstIf{
            flp,
            new AstLt{flp, new AstVarRef{flp, countp, VAccess::READ}, new AstConst{flp, minCount}},
            new AstAssign{flp, new AstVarRef{flp, countp, VAccess::WRITE},
                          new AstAdd{flp, new AstVarRef{flp, countp, VAccess::READ},
                                     new AstConst{flp, 1U}}}});
        AstBegin* const endpointp = new AstBegin{flp, "", nullptr, true};
        endpointp->addStmtsp(new AstAssign{flp, new AstVarRef{flp, endpointSeenp, VAccess::WRITE},
                                           new AstConst{flp, AstConst::BitTrue{}}});
        endpointp->addStmtsp(allEndpoints ? static_cast<AstNode*>(newRepeatedEndpointFrame(
                                                flp, onEndpointp, attemptLocals))
                                          : onEndpointp);
        if (!allEndpoints) {
            endpointp->addStmtsp(new AstAssign{flp, new AstVarRef{flp, activep, VAccess::WRITE},
                                               new AstConst{flp, AstConst::BitFalse{}}});
        }
        matchedBodyp->addStmtsp(
            new AstIf{flp,
                      new AstGte{flp, new AstVarRef{flp, countp, VAccess::READ},
                                 new AstConst{flp, minCount}},
                      endpointp});

        AstBegin* const rejectedBodyp = new AstBegin{flp, "", nullptr, true};
        rejectedBodyp->addStmtsp(new AstAssign{flp, new AstVarRef{flp, activep, VAccess::WRITE},
                                               new AstConst{flp, AstConst::BitFalse{}}});
        if (AstNode* const rejectp = newLinearReject(flp, rejectKind)) {
            rejectedBodyp->addStmtsp(new AstIf{
                flp, new AstLogNot{flp, new AstVarRef{flp, endpointSeenp, VAccess::READ}},
                rejectp});
        }
        loopp->addStmtsp(new AstIf{flp, new AstVarRef{flp, matchedp, VAccess::READ}, matchedBodyp,
                                   rejectedBodyp});

        AstNode* waitp = nullptr;
        if (semanticClockp) {
            waitp = makeMulticlockWait(flp, semanticClockp, /*allowCurrentTick=*/false, nullptr);
        } else {
            waitp = new AstDelay{flp, new AstConst{flp, 1U}, /*isCycle=*/true};
        }
        loopp->addStmtsp(new AstIf{flp, new AstVarRef{flp, activep, VAccess::READ}, waitp});
        bodyp->addStmtsp(loopp);
        VL_DO_DANGLING(pushDeletep(repp), repp);
        return bodyp;
    }

    struct BranchingRepTokenQueues final {
        AstVar* duep;
        AstVar* statep;
        AstVar* countp;
        std::vector<AstVar*> localsp;
    };

    AstVar* newAutomaticQueue(FileLine* flp, const std::string& name,
                              AstNodeDType* elementDTypep) {
        AstQueueDType* const queueDTypep = new AstQueueDType{flp, elementDTypep, nullptr};
        m_netlistp->typeTablep()->addTypesp(queueDTypep);
        AstVar* const queuep = new AstVar{flp, VVarType::BLOCKTEMP, name, queueDTypep};
        queuep->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
        return queuep;
    }

    static AstStmtExpr* newQueuePushBack(FileLine* flp, AstVar* queuep, AstNodeExpr* valuep) {
        AstCMethodHard* const pushp
            = new AstCMethodHard{flp, new AstVarRef{flp, queuep, VAccess::WRITE},
                                 VCMethod::arrayMethod("push_back"), valuep};
        pushp->dtypeSetVoid();
        return new AstStmtExpr{flp, pushp};
    }

    static AstAssign* newQueuePopFront(FileLine* flp, AstVar* queuep, AstVar* valuep) {
        AstCMethodHard* const popp
            = new AstCMethodHard{flp, new AstVarRef{flp, queuep, VAccess::READWRITE},
                                 VCMethod::arrayMethod("pop_front")};
        popp->dtypeFrom(valuep);
        return new AstAssign{flp, new AstVarRef{flp, valuep, VAccess::WRITE}, popp};
    }

    static AstNodeExpr* newQueueSize(FileLine* flp, AstVar* queuep) {
        AstCMethodHard* const sizep = new AstCMethodHard{
            flp, new AstVarRef{flp, queuep, VAccess::READ}, VCMethod::DYN_SIZE};
        sizep->dtypep(queuep->findBasicDType(VBasicDTypeKwd::UINT32));
        return sizep;
    }

    static void addBranchingRepToken(AstBegin* bodyp, FileLine* flp,
                                     const BranchingRepTokenQueues& queues, AstNodeExpr* duep,
                                     AstNodeExpr* statep, AstNodeExpr* countp,
                                     const std::vector<AstVar*>& attemptLocals) {
        bodyp->addStmtsp(newQueuePushBack(flp, queues.duep, duep));
        bodyp->addStmtsp(newQueuePushBack(flp, queues.statep, statep));
        bodyp->addStmtsp(newQueuePushBack(flp, queues.countp, countp));
        UASSERT_OBJ(queues.localsp.size() == attemptLocals.size(), bodyp,
                    "Branching repetition payload queues are misaligned");
        for (size_t index = 0; index < attemptLocals.size(); ++index) {
            bodyp->addStmtsp(
                newQueuePushBack(flp, queues.localsp[index],
                                 new AstVarRef{flp, attemptLocals[index], VAccess::READ}));
        }
    }

    struct TemporalStateTokenQueues final {
        AstVar* duep;
        AstVar* statep;
        std::vector<AstVar*> localsp;
    };

    static void addTemporalStateToken(AstBegin* bodyp, FileLine* flp,
                                      const TemporalStateTokenQueues& queues, AstNodeExpr* duep,
                                      AstNodeExpr* statep,
                                      const std::vector<AstVar*>& valueLocals) {
        bodyp->addStmtsp(newQueuePushBack(flp, queues.duep, duep));
        bodyp->addStmtsp(newQueuePushBack(flp, queues.statep, statep));
        UASSERT_OBJ(queues.localsp.size() == valueLocals.size(), bodyp,
                    "Temporal state-token payload queues are misaligned");
        for (size_t index = 0; index < valueLocals.size(); ++index) {
            bodyp->addStmtsp(
                newQueuePushBack(flp, queues.localsp[index],
                                 new AstVarRef{flp, valueLocals[index], VAccess::READ}));
        }
    }

    // A finite- or unbounded-upper [=M:N]/[->M:N] followed by a finite-ranged fixed-linear suffix
    // is a dynamic endpoint producer, not a Boolean repetition leaf. Every occurrence/trailing
    // endpoint captures its own property locals and starts one token for every suffix-delay
    // realization. A failed token cannot reject the property while a later endpoint remains
    // possible. An ordinary property consumes the first successful token; a followed-by
    // antecedent publishes every successful token to an independent consequent and rejects once
    // only if the finite producer closes without an endpoint.
    AstPExpr* lowerDirectOccurrenceRangeSuffixProperty(AstNodeExpr* propertyp) {
        FileLine* const flp = propertyp->fileline();
        AstNodeDType* const dtypep = propertyp->dtypep();
        AstImplication* const implp = VN_CAST(propertyp, Implication);
        AstImplication* const followedImplp
            = implp && implp->isFollowedBy()
                  ? implp
                  : (implp ? VN_CAST(implp->rhsp(), Implication) : nullptr);
        const bool followedBy = followedImplp && followedImplp->isFollowedBy();
        AstImplication* const gateImplp = followedBy && followedImplp != implp ? implp : nullptr;
        AstNodeExpr* antecedentp = implp && !followedBy
                                       ? implp->lhsp()->unlinkFrBack()
                                       : (gateImplp ? gateImplp->lhsp()->unlinkFrBack() : nullptr);
        AstSExpr* const sexprp = VN_AS(implp ? (followedBy ? followedImplp->lhsp()->unlinkFrBack()
                                                           : implp->rhsp()->unlinkFrBack())
                                             : propertyp,
                                       SExpr);
        AstNodeExpr* const repp = sexprp->preExprp()->unlinkFrBack();
        AstSNonConsRep* const nonConsp = VN_CAST(repp, SNonConsRep);
        AstSGotoRep* const gotop = VN_CAST(repp, SGotoRep);
        UASSERT_OBJ(nonConsp || gotop, repp, "Occurrence suffix has no repetition prefix");
        const bool isNonCons = nonConsp;
        AstNodeExpr* condp
            = isNonCons ? nonConsp->exprp()->unlinkFrBack() : gotop->exprp()->unlinkFrBack();
        AstNode* occurrenceItemsp = nullptr;
        if (AstExprStmt* const itemp = VN_CAST(condp, ExprStmt)) {
            condp = itemp->resultp()->unlinkFrBack();
            if (itemp->stmtsp()) occurrenceItemsp = itemp->stmtsp()->unlinkFrBackWithNext();
            VL_DO_DANGLING(pushDeletep(itemp), itemp);
        }
        AstNodeExpr* const countExprp = isNonCons ? nonConsp->countp() : gotop->countp();
        AstNodeExpr* const maxCountExprp = isNonCons ? nonConsp->maxCountp() : gotop->maxCountp();
        const unsigned minCount = VN_AS(countExprp, Const)->toUInt();
        const bool unbounded = VN_IS(maxCountExprp, Unbounded);
        const unsigned maxCount
            = unbounded || !maxCountExprp ? minCount : VN_AS(maxCountExprp, Const)->toUInt();
        const AstDelay* const suffixDelayp = VN_AS(sexprp->delayp(), Delay);
        const unsigned suffixMinDelay = VN_AS(suffixDelayp->lhsp(), Const)->toUInt();
        const unsigned suffixMaxDelay = suffixDelayp->isRangeDelay()
                                            ? VN_AS(suffixDelayp->rhsp(), Const)->toUInt()
                                            : suffixMinDelay;
        AstNodeExpr* const suffixp = sexprp->exprp()->unlinkFrBack();
        AstNodeExpr* followedConsequentp
            = followedBy ? followedImplp->rhsp()->unlinkFrBack() : nullptr;

        const std::vector<AstVar*> attemptLocals = m_dynamicPropLocals;
        AstBegin* const bodyp = new AstBegin{flp, "", nullptr, true};
        addDynamicAttemptLocals(bodyp);

        std::unordered_map<const AstVar*, AstVar*> suffixLocalMap;
        std::vector<AstVar*> suffixLocals;
        for (AstVar* const localp : attemptLocals) {
            AstVar* const scratchp
                = new AstVar{localp->fileline(), VVarType::BLOCKTEMP,
                             m_propVarNames.get(localp) + "__suffixToken", localp->dtypep()};
            copyOriginalName(scratchp, localp);
            scratchp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
            suffixLocalMap.emplace(localp, scratchp);
            suffixLocals.push_back(scratchp);
            bodyp->addDeclsp(scratchp);
        }
        rebindAttemptLocals(suffixp, suffixLocalMap);

        AstNode* endpointContinuationp = nullptr;
        if (followedBy) {
            endpointContinuationp = lowerFixedLinearSequence(
                followedConsequentp, new AstPExprClause{flp},
                m_underCover ? LinearRejectKind::NONE : LinearRejectKind::FAIL);
            followedConsequentp = nullptr;
            if (!followedImplp->isOverlapped()) {
                AstBegin* const delayedp = new AstBegin{flp, "", nullptr, true};
                delayedp->addStmtsp(new AstDelay{flp, new AstConst{flp, 1U}, /*isCycle=*/true});
                delayedp->addStmtsp(endpointContinuationp);
                endpointContinuationp = delayedp;
            }
        }

        std::vector<AstNodeExpr*> suffixBranches;
        const auto collectSuffixBranches = [&](const auto& self, AstNodeExpr* nodep) -> void {
            if (AstSOr* const orp = VN_CAST(nodep, SOr)) {
                AstNodeExpr* const leftp = orp->lhsp()->unlinkFrBack();
                AstNodeExpr* const rightp = orp->rhsp()->unlinkFrBack();
                VL_DO_DANGLING(pushDeletep(orp), orp);
                self(self, leftp);
                self(self, rightp);
            } else {
                suffixBranches.push_back(nodep);
            }
        };
        collectSuffixBranches(collectSuffixBranches, suffixp);

        struct State final {
            unsigned id;
            int offset;
            unsigned nextId;
            int nextOffset;
            bool final;
            std::vector<FixedPathCheck> checks;
        };
        std::vector<State> states;
        std::vector<std::pair<unsigned, int>> initialStates;
        for (AstNodeExpr* const suffixBranchp : suffixBranches) {
            for (unsigned suffixDelay = suffixMinDelay;; ++suffixDelay) {
                std::map<int, std::vector<FixedPathCheck>> offsetChecks;
                const int suffixEnd = flattenFixedPathChecks(
                    suffixBranchp, static_cast<int>(suffixDelay), offsetChecks);
                UASSERT_OBJ(suffixEnd >= 0 && !offsetChecks.empty(), suffixBranchp,
                            "Unflattenable nonconsecutive repetition suffix");
                const size_t firstState = states.size();
                for (const auto& pair : offsetChecks) {
                    states.push_back(State{static_cast<unsigned>(states.size()), pair.first, 0U, 0,
                                           false, pair.second});
                }
                initialStates.emplace_back(states[firstState].id, states[firstState].offset);
                for (size_t index = firstState; index < states.size(); ++index) {
                    if (index + 1 < states.size()) {
                        states[index].nextId = states[index + 1].id;
                        states[index].nextOffset = states[index + 1].offset;
                    } else {
                        states[index].final = true;
                    }
                }
                if (suffixDelay == suffixMaxDelay) break;
            }
        }

        AstNodeDType* const uint32DTypep = repp->findBasicDType(VBasicDTypeKwd::UINT32);
        AstNodeDType* const uint64DTypep = repp->findUInt64DType();
        TemporalStateTokenQueues queues{
            newAutomaticQueue(flp, "__VnonConsSuffixDueQueue", uint64DTypep),
            newAutomaticQueue(flp, "__VnonConsSuffixStateQueue", uint32DTypep),
            {}};
        bodyp->addDeclsp(queues.duep);
        bodyp->addDeclsp(queues.statep);
        for (AstVar* const localp : attemptLocals) {
            AstVar* const queuep = newAutomaticQueue(
                flp, m_propVarNames.get(localp) + "__suffixQueue", localp->dtypep());
            queues.localsp.push_back(queuep);
            bodyp->addDeclsp(queuep);
        }

        AstVar* const cyclep
            = new AstVar{flp, VVarType::BLOCKTEMP, "__VnonConsSuffixCycle", uint64DTypep};
        AstVar* const duep
            = new AstVar{flp, VVarType::BLOCKTEMP, "__VnonConsSuffixDue", uint64DTypep};
        AstVar* const statep
            = new AstVar{flp, VVarType::BLOCKTEMP, "__VnonConsSuffixState", uint32DTypep};
        AstVar* const countp
            = new AstVar{flp, VVarType::BLOCKTEMP, "__VnonConsSuffixCount", uint32DTypep};
        AstVar* const pendingp
            = new AstVar{flp, VVarType::BLOCKTEMP, "__VnonConsSuffixPending", uint32DTypep};
        AstVar* const indexp
            = new AstVar{flp, VVarType::BLOCKTEMP, "__VnonConsSuffixIndex", uint32DTypep};
        AstVar* const producerActivep = new AstVar{
            flp, VVarType::BLOCKTEMP, "__VnonConsSuffixProducerActive", repp->findBitDType()};
        AstVar* const matchedp = new AstVar{flp, VVarType::BLOCKTEMP, "__VnonConsSuffixMatched",
                                            repp->findBitDType()};
        AstVar* const tokenActivep = new AstVar{
            flp, VVarType::BLOCKTEMP, "__VnonConsSuffixTokenActive", repp->findBitDType()};
        AstVar* const donep
            = new AstVar{flp, VVarType::BLOCKTEMP, "__VnonConsSuffixDone", repp->findBitDType()};
        AstVar* const endpointSeenp = new AstVar{
            flp, VVarType::BLOCKTEMP, "__VnonConsSuffixEndpointSeen", repp->findBitDType()};
        for (AstVar* const varp : {cyclep, duep, statep, countp, pendingp, indexp, producerActivep,
                                   matchedp, tokenActivep, donep, endpointSeenp}) {
            varp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
            bodyp->addDeclsp(varp);
        }

        AstBegin* const searchp = new AstBegin{flp, "", nullptr, true};
        searchp->addStmtsp(new AstAssign{flp, new AstVarRef{flp, cyclep, VAccess::WRITE},
                                         new AstConst{flp, AstConst::Unsized64{}, 0ULL}});
        searchp->addStmtsp(
            new AstAssign{flp, new AstVarRef{flp, countp, VAccess::WRITE}, new AstConst{flp, 0U}});
        searchp->addStmtsp(new AstAssign{flp, new AstVarRef{flp, producerActivep, VAccess::WRITE},
                                         new AstConst{flp, AstConst::BitTrue{}}});
        searchp->addStmtsp(new AstAssign{flp, new AstVarRef{flp, donep, VAccess::WRITE},
                                         new AstConst{flp, AstConst::BitFalse{}}});
        searchp->addStmtsp(new AstAssign{flp, new AstVarRef{flp, endpointSeenp, VAccess::WRITE},
                                         new AstConst{flp, AstConst::BitFalse{}}});

        // The repetition's first occurrence is at least one assertion clock after its start;
        // a nonoverlapped implication moves the consequent start one additional clock.
        searchp->addStmtsp(new AstDelay{
            flp,
            new AstConst{
                flp, static_cast<uint32_t>(1U + (implp && !followedBy && !implp->isOverlapped())
                                           + (gateImplp && !gateImplp->isOverlapped()))},
            /*isCycle=*/true});

        AstCaseItem* caseItemsp = nullptr;
        for (const State& state : states) {
            AstBegin* const stateBodyp = new AstBegin{flp, "", nullptr, true};
            stateBodyp->addStmtsp(new AstAssign{flp,
                                                new AstVarRef{flp, tokenActivep, VAccess::WRITE},
                                                new AstConst{flp, AstConst::BitTrue{}}});
            for (const FixedPathCheck& check : state.checks) {
                if (check.condp) {
                    stateBodyp->addStmtsp(new AstIf{
                        flp, new AstVarRef{flp, tokenActivep, VAccess::READ},
                        new AstAssign{flp, new AstVarRef{flp, tokenActivep, VAccess::WRITE},
                                      check.condp->cloneTreePure(false)}});
                } else if (check.itemsp) {
                    stateBodyp->addStmtsp(
                        new AstIf{flp, new AstVarRef{flp, tokenActivep, VAccess::READ},
                                  check.itemsp->cloneTree(true)});
                }
            }
            AstBegin* const acceptedp = new AstBegin{flp, "", nullptr, true};
            if (state.final) {
                acceptedp->addStmtsp(
                    new AstAssign{flp, new AstVarRef{flp, endpointSeenp, VAccess::WRITE},
                                  new AstConst{flp, AstConst::BitTrue{}}});
                // An ordinary assertion property consumes its first successful sequence
                // endpoint. Cover and followed-by publish every successful endpoint of the
                // same attempt; followed-by gives each endpoint its own consequent frame.
                if (!m_underCover && !followedBy) {
                    acceptedp->addStmtsp(new AstAssign{flp,
                                                       new AstVarRef{flp, donep, VAccess::WRITE},
                                                       new AstConst{flp, AstConst::BitTrue{}}});
                }
                if (followedBy) {
                    acceptedp->addStmtsp(
                        newRepeatedEndpointFrame(flp, endpointContinuationp->cloneTree(true),
                                                 attemptLocals, &suffixLocalMap));
                } else {
                    acceptedp->addStmtsp(new AstPExprClause{flp});
                }
            } else {
                addTemporalStateToken(
                    acceptedp, flp, queues,
                    new AstAdd{
                        flp, new AstVarRef{flp, cyclep, VAccess::READ},
                        new AstConst{flp, AstConst::Unsized64{},
                                     static_cast<uint64_t>(state.nextOffset - state.offset)}},
                    new AstConst{flp, state.nextId}, suffixLocals);
            }
            stateBodyp->addStmtsp(
                new AstIf{flp, new AstVarRef{flp, tokenActivep, VAccess::READ}, acceptedp});
            AstCaseItem* const itemp
                = new AstCaseItem{flp, new AstConst{flp, state.id}, stateBodyp};
            caseItemsp = AstNode::addNextNull(caseItemsp, itemp);
        }
        AstCase* const stateCasep = new AstCase{
            flp, VCaseType::CT_CASE, new AstVarRef{flp, statep, VAccess::READ}, caseItemsp};

        AstLoop* const loopp = new AstLoop{flp};
        loopp->unroll(VOptionBool::OPT_FALSE);
        loopp->addStmtsp(new AstLoopTest{
            flp, loopp,
            new AstLogAnd{flp, new AstLogNot{flp, new AstVarRef{flp, donep, VAccess::READ}},
                          new AstLogOr{flp, new AstVarRef{flp, producerActivep, VAccess::READ},
                                       new AstNeq{flp, newQueueSize(flp, queues.duep),
                                                  new AstConst{flp, 0U}}}}});

        AstBegin* const producerp = new AstBegin{flp, "", nullptr, true};
        producerp->addStmtsp(
            new AstAssign{flp, new AstVarRef{flp, matchedp, VAccess::WRITE}, condp});
        if (isNonCons && !unbounded) {
            producerp->addStmtsp(
                new AstIf{flp,
                          new AstLogAnd{flp, new AstVarRef{flp, matchedp, VAccess::READ},
                                        new AstGte{flp, new AstVarRef{flp, countp, VAccess::READ},
                                                   new AstConst{flp, maxCount}}},
                          new AstAssign{flp, new AstVarRef{flp, producerActivep, VAccess::WRITE},
                                        new AstConst{flp, AstConst::BitFalse{}}}});
        }
        AstBegin* const occurrencep = new AstBegin{flp, "", occurrenceItemsp, true};
        if (unbounded) {
            occurrencep->addStmtsp(
                new AstIf{flp,
                          new AstLt{flp, new AstVarRef{flp, countp, VAccess::READ},
                                    new AstConst{flp, minCount}},
                          new AstAssign{flp, new AstVarRef{flp, countp, VAccess::WRITE},
                                        new AstAdd{flp, new AstVarRef{flp, countp, VAccess::READ},
                                                   new AstConst{flp, 1U}}}});
        } else {
            occurrencep->addStmtsp(
                new AstAssign{flp, new AstVarRef{flp, countp, VAccess::WRITE},
                              new AstAdd{flp, new AstVarRef{flp, countp, VAccess::READ},
                                         new AstConst{flp, 1U}}});
        }
        producerp->addStmtsp(
            new AstIf{flp,
                      new AstLogAnd{flp, new AstVarRef{flp, producerActivep, VAccess::READ},
                                    new AstVarRef{flp, matchedp, VAccess::READ}},
                      occurrencep});

        AstNodeExpr* endpointCondp = new AstGte{flp, new AstVarRef{flp, countp, VAccess::READ},
                                                new AstConst{flp, minCount}};
        if (!unbounded) {
            endpointCondp
                = new AstLogAnd{flp, endpointCondp,
                                new AstLte{flp, new AstVarRef{flp, countp, VAccess::READ},
                                           new AstConst{flp, maxCount}}};
        }
        if (!isNonCons) {
            endpointCondp
                = new AstLogAnd{flp, new AstVarRef{flp, matchedp, VAccess::READ}, endpointCondp};
        }
        AstBegin* const publishp = new AstBegin{flp, "", nullptr, true};
        for (const auto& initial : initialStates) {
            addTemporalStateToken(publishp, flp, queues,
                                  new AstAdd{flp, new AstVarRef{flp, cyclep, VAccess::READ},
                                             new AstConst{flp, AstConst::Unsized64{},
                                                          static_cast<uint64_t>(initial.second)}},
                                  new AstConst{flp, initial.first}, attemptLocals);
        }
        producerp->addStmtsp(new AstIf{
            flp,
            new AstLogAnd{flp, new AstVarRef{flp, producerActivep, VAccess::READ}, endpointCondp},
            publishp});
        if (!isNonCons && !unbounded) {
            producerp->addStmtsp(
                new AstIf{flp,
                          new AstLogAnd{flp, new AstVarRef{flp, matchedp, VAccess::READ},
                                        new AstGte{flp, new AstVarRef{flp, countp, VAccess::READ},
                                                   new AstConst{flp, maxCount}}},
                          new AstAssign{flp, new AstVarRef{flp, producerActivep, VAccess::WRITE},
                                        new AstConst{flp, AstConst::BitFalse{}}}});
        }
        loopp->addStmtsp(
            new AstIf{flp, new AstVarRef{flp, producerActivep, VAccess::READ}, producerp});

        loopp->addStmtsp(new AstAssign{flp, new AstVarRef{flp, pendingp, VAccess::WRITE},
                                       newQueueSize(flp, queues.duep)});
        loopp->addStmtsp(
            new AstAssign{flp, new AstVarRef{flp, indexp, VAccess::WRITE}, new AstConst{flp, 0U}});
        AstLoop* const tokenLoopp = new AstLoop{flp};
        tokenLoopp->unroll(VOptionBool::OPT_FALSE);
        tokenLoopp->addStmtsp(
            new AstLoopTest{flp, tokenLoopp,
                            new AstLt{flp, new AstVarRef{flp, indexp, VAccess::READ},
                                      new AstVarRef{flp, pendingp, VAccess::READ}}});
        tokenLoopp->addStmtsp(newQueuePopFront(flp, queues.duep, duep));
        tokenLoopp->addStmtsp(newQueuePopFront(flp, queues.statep, statep));
        for (size_t index = 0; index < suffixLocals.size(); ++index) {
            tokenLoopp->addStmtsp(
                newQueuePopFront(flp, queues.localsp[index], suffixLocals[index]));
        }
        AstBegin* const futurep = new AstBegin{flp, "", nullptr, true};
        addTemporalStateToken(futurep, flp, queues, new AstVarRef{flp, duep, VAccess::READ},
                              new AstVarRef{flp, statep, VAccess::READ}, suffixLocals);
        AstIf* const dueCheckp = new AstIf{flp,
                                           new AstLte{flp, new AstVarRef{flp, duep, VAccess::READ},
                                                      new AstVarRef{flp, cyclep, VAccess::READ}},
                                           stateCasep, futurep};
        tokenLoopp->addStmtsp(new AstIf{
            flp, new AstLogNot{flp, new AstVarRef{flp, donep, VAccess::READ}}, dueCheckp});
        tokenLoopp->addStmtsp(new AstAssign{
            flp, new AstVarRef{flp, indexp, VAccess::WRITE},
            new AstAdd{flp, new AstVarRef{flp, indexp, VAccess::READ}, new AstConst{flp, 1U}}});
        loopp->addStmtsp(tokenLoopp);

        AstBegin* const exhaustedp = new AstBegin{flp, "", nullptr, true};
        exhaustedp->addStmtsp(new AstAssign{flp, new AstVarRef{flp, donep, VAccess::WRITE},
                                            new AstConst{flp, AstConst::BitTrue{}}});
        if (!m_underCover) {
            AstNode* const rejectp = new AstPExprClause{flp, false};
            exhaustedp->addStmtsp(
                followedBy
                    ? static_cast<AstNode*>(new AstIf{
                          flp,
                          new AstLogNot{flp, new AstVarRef{flp, endpointSeenp, VAccess::READ}},
                          rejectp})
                    : rejectp);
        }
        loopp->addStmtsp(new AstIf{
            flp,
            new AstLogAnd{
                flp, new AstLogNot{flp, new AstVarRef{flp, donep, VAccess::READ}},
                new AstLogAnd{
                    flp, new AstLogNot{flp, new AstVarRef{flp, producerActivep, VAccess::READ}},
                    new AstEq{flp, newQueueSize(flp, queues.duep), new AstConst{flp, 0U}}}},
            exhaustedp});
        AstBegin* const advancep = new AstBegin{flp, "", nullptr, true};
        advancep->addStmtsp(new AstDelay{flp, new AstConst{flp, 1U}, /*isCycle=*/true});
        advancep->addStmtsp(
            new AstAssign{flp, new AstVarRef{flp, cyclep, VAccess::WRITE},
                          new AstAdd{flp, new AstVarRef{flp, cyclep, VAccess::READ},
                                     new AstConst{flp, AstConst::Unsized64{}, 1ULL}}});
        loopp->addStmtsp(new AstIf{
            flp, new AstLogNot{flp, new AstVarRef{flp, donep, VAccess::READ}}, advancep});
        searchp->addStmtsp(loopp);

        if (antecedentp) {
            bodyp->addStmtsp(lowerFixedLinearSequence(antecedentp, searchp,
                                                      m_underCover ? LinearRejectKind::NONE
                                                                   : LinearRejectKind::VACUOUS));
        } else {
            bodyp->addStmtsp(searchp);
        }

        for (AstNodeExpr* const suffixBranchp : suffixBranches) {
            VL_DO_DANGLING(pushDeletep(suffixBranchp), suffixBranchp);
        }
        if (endpointContinuationp) {
            VL_DO_DANGLING(endpointContinuationp->deleteTree(), endpointContinuationp);
        }
        if (followedConsequentp) {
            VL_DO_DANGLING(pushDeletep(followedConsequentp), followedConsequentp);
        }
        VL_DO_DANGLING(pushDeletep(repp), repp);
        VL_DO_DANGLING(pushDeletep(sexprp), sexprp);
        if (implp) VL_DO_DANGLING(pushDeletep(implp), implp);
        return new AstPExpr{flp, bodyp, dtypep};
    }

    // Lower an all-endpoint [*M:$] whose finite operand has more than one legal endpoint path.
    // One automatic queue record represents one path token.  The coroutine processes every
    // token due on the current assertion clock, clones its payload on a branch, and immediately
    // schedules the next repetition from that endpoint.  This preserves unbounded branch
    // growth without recursive timing tasks and without collapsing duplicate NFA states.
    AstNode* lowerUnboundedBranchingMultiCycleProducer(AstSConsRep* repp, AstNode* onEndpointp,
                                                       LinearRejectKind rejectKind,
                                                       const std::vector<AstVar*>& attemptLocals,
                                                       AstSenItem* semanticClockp) {
        FileLine* const flp = repp->fileline();
        const unsigned minCount = VN_AS(repp->countp(), Const)->toUInt();
        AstNodeExpr* const operandp = repp->exprp()->unlinkFrBack();
        std::vector<AstNodeExpr*> paths;
        expandFiniteRangePaths(operandp, paths);
        VL_DO_DANGLING(pushDeletep(operandp), operandp);
        UASSERT_OBJ(paths.size() > 1, repp,
                    "Branching repetition operand has fewer than two endpoint paths");

        struct State final {
            unsigned id;
            int offset;
            unsigned nextId;
            int nextOffset;
            bool final;
            std::vector<FixedPathCheck> checks;
        };
        struct Path final {
            unsigned firstState;
            int firstOffset;
        };
        std::vector<State> states;
        std::vector<Path> pathStarts;
        for (AstNodeExpr* const pathp : paths) {
            std::map<int, std::vector<FixedPathCheck>> offsetChecks;
            const int endpoint = flattenFixedPathChecks(pathp, 0, offsetChecks);
            UASSERT_OBJ(endpoint >= 0 && !offsetChecks.empty(), pathp,
                        "Unflattenable branching repetition endpoint path");
            const size_t firstIndex = states.size();
            for (const auto& pair : offsetChecks) {
                states.push_back(State{static_cast<unsigned>(states.size()), pair.first, 0U, 0,
                                       false, pair.second});
            }
            pathStarts.push_back(
                Path{static_cast<unsigned>(firstIndex), states[firstIndex].offset});
            for (size_t index = firstIndex; index < states.size(); ++index) {
                if (index + 1 < states.size()) {
                    states[index].nextId = states[index + 1].id;
                    states[index].nextOffset = states[index + 1].offset;
                } else {
                    states[index].final = true;
                }
            }
        }

        AstBegin* const bodyp = new AstBegin{flp, "", nullptr, true};
        AstNodeDType* const uint32DTypep = repp->findBasicDType(VBasicDTypeKwd::UINT32);
        AstNodeDType* const uint64DTypep = repp->findUInt64DType();
        BranchingRepTokenQueues queues{
            newAutomaticQueue(flp, "__VbranchRepDueQueue", uint64DTypep),
            newAutomaticQueue(flp, "__VbranchRepStateQueue", uint32DTypep),
            newAutomaticQueue(flp, "__VbranchRepCountQueue", uint32DTypep),
            {}};
        bodyp->addDeclsp(queues.duep);
        bodyp->addDeclsp(queues.statep);
        bodyp->addDeclsp(queues.countp);
        for (AstVar* const localp : attemptLocals) {
            AstVar* const queuep
                = newAutomaticQueue(flp, m_propVarNames.get(localp) + "__queue", localp->dtypep());
            queues.localsp.push_back(queuep);
            bodyp->addDeclsp(queuep);
        }

        AstVar* const cyclep
            = new AstVar{flp, VVarType::BLOCKTEMP, "__VbranchRepCycle", uint64DTypep};
        AstVar* const duep = new AstVar{flp, VVarType::BLOCKTEMP, "__VbranchRepDue", uint64DTypep};
        AstVar* const statep
            = new AstVar{flp, VVarType::BLOCKTEMP, "__VbranchRepState", uint32DTypep};
        AstVar* const countp
            = new AstVar{flp, VVarType::BLOCKTEMP, "__VbranchRepCount", uint32DTypep};
        AstVar* const pendingp
            = new AstVar{flp, VVarType::BLOCKTEMP, "__VbranchRepPending", uint32DTypep};
        AstVar* const indexp
            = new AstVar{flp, VVarType::BLOCKTEMP, "__VbranchRepIndex", uint32DTypep};
        AstVar* const activep
            = new AstVar{flp, VVarType::BLOCKTEMP, "__VbranchRepActive", repp->findBitDType()};
        AstVar* const endpointSeenp = new AstVar{flp, VVarType::BLOCKTEMP,
                                                 "__VbranchRepEndpointSeen", repp->findBitDType()};
        for (AstVar* const varp :
             {cyclep, duep, statep, countp, pendingp, indexp, activep, endpointSeenp}) {
            varp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
            bodyp->addDeclsp(varp);
        }
        bodyp->addStmtsp(new AstAssign{flp, new AstVarRef{flp, cyclep, VAccess::WRITE},
                                       new AstConst{flp, AstConst::Unsized64{}, 0ULL}});
        bodyp->addStmtsp(new AstAssign{flp, new AstVarRef{flp, endpointSeenp, VAccess::WRITE},
                                       new AstConst{flp, AstConst::BitFalse{}}});
        for (const Path& path : pathStarts) {
            addBranchingRepToken(
                bodyp, flp, queues,
                new AstConst{flp, AstConst::Unsized64{}, static_cast<uint64_t>(path.firstOffset)},
                new AstConst{flp, path.firstState}, new AstConst{flp, 0U}, attemptLocals);
        }

        AstCaseItem* caseItemsp = nullptr;
        for (const State& state : states) {
            AstBegin* const stateBodyp = new AstBegin{flp, "", nullptr, true};
            stateBodyp->addStmtsp(new AstAssign{flp, new AstVarRef{flp, activep, VAccess::WRITE},
                                                new AstConst{flp, AstConst::BitTrue{}}});
            for (const FixedPathCheck& check : state.checks) {
                AstBegin* const enabledp = new AstBegin{flp, "", nullptr, true};
                if (check.condp) {
                    enabledp->addStmtsp(
                        new AstIf{flp, new AstLogNot{flp, check.condp->cloneTreePure(false)},
                                  new AstAssign{flp, new AstVarRef{flp, activep, VAccess::WRITE},
                                                new AstConst{flp, AstConst::BitFalse{}}}});
                } else if (check.itemsp) {
                    enabledp->addStmtsp(check.itemsp->cloneTree(true));
                }
                stateBodyp->addStmtsp(
                    new AstIf{flp, new AstVarRef{flp, activep, VAccess::READ}, enabledp});
            }

            AstBegin* const matchedp = new AstBegin{flp, "", nullptr, true};
            if (!state.final) {
                addBranchingRepToken(
                    matchedp, flp, queues,
                    new AstAdd{
                        flp, new AstVarRef{flp, cyclep, VAccess::READ},
                        new AstConst{flp, AstConst::Unsized64{},
                                     static_cast<uint64_t>(state.nextOffset - state.offset)}},
                    new AstConst{flp, state.nextId}, new AstVarRef{flp, countp, VAccess::READ},
                    attemptLocals);
            } else {
                matchedp->addStmtsp(new AstIf{
                    flp,
                    new AstLt{flp, new AstVarRef{flp, countp, VAccess::READ},
                              new AstConst{flp, minCount}},
                    new AstAssign{flp, new AstVarRef{flp, countp, VAccess::WRITE},
                                  new AstAdd{flp, new AstVarRef{flp, countp, VAccess::READ},
                                             new AstConst{flp, 1U}}}});
                AstBegin* const endpointp = new AstBegin{flp, "", nullptr, true};
                endpointp->addStmtsp(
                    new AstAssign{flp, new AstVarRef{flp, endpointSeenp, VAccess::WRITE},
                                  new AstConst{flp, AstConst::BitTrue{}}});
                endpointp->addStmtsp(
                    newRepeatedEndpointFrame(flp, onEndpointp->cloneTree(true), attemptLocals));
                matchedp->addStmtsp(
                    new AstIf{flp,
                              new AstGte{flp, new AstVarRef{flp, countp, VAccess::READ},
                                         new AstConst{flp, minCount}},
                              endpointp});
                for (const Path& path : pathStarts) {
                    addBranchingRepToken(
                        matchedp, flp, queues,
                        new AstAdd{flp, new AstVarRef{flp, cyclep, VAccess::READ},
                                   new AstConst{flp, AstConst::Unsized64{},
                                                static_cast<uint64_t>(path.firstOffset) + 1ULL}},
                        new AstConst{flp, path.firstState},
                        new AstVarRef{flp, countp, VAccess::READ}, attemptLocals);
                }
            }
            stateBodyp->addStmtsp(
                new AstIf{flp, new AstVarRef{flp, activep, VAccess::READ}, matchedp});
            AstCaseItem* const itemp
                = new AstCaseItem{flp, new AstConst{flp, state.id}, stateBodyp};
            caseItemsp = AstNode::addNextNull(caseItemsp, itemp);
        }
        AstCase* const stateCasep = new AstCase{
            flp, VCaseType::CT_CASE, new AstVarRef{flp, statep, VAccess::READ}, caseItemsp};

        AstLoop* const tokenLoopp = new AstLoop{flp};
        tokenLoopp->unroll(VOptionBool::OPT_FALSE);
        tokenLoopp->addStmtsp(
            new AstLoopTest{flp, tokenLoopp,
                            new AstLt{flp, new AstVarRef{flp, indexp, VAccess::READ},
                                      new AstVarRef{flp, pendingp, VAccess::READ}}});
        tokenLoopp->addStmtsp(newQueuePopFront(flp, queues.duep, duep));
        tokenLoopp->addStmtsp(newQueuePopFront(flp, queues.statep, statep));
        tokenLoopp->addStmtsp(newQueuePopFront(flp, queues.countp, countp));
        for (size_t index = 0; index < attemptLocals.size(); ++index) {
            tokenLoopp->addStmtsp(
                newQueuePopFront(flp, queues.localsp[index], attemptLocals[index]));
        }
        AstBegin* const futurep = new AstBegin{flp, "", nullptr, true};
        addBranchingRepToken(futurep, flp, queues, new AstVarRef{flp, duep, VAccess::READ},
                             new AstVarRef{flp, statep, VAccess::READ},
                             new AstVarRef{flp, countp, VAccess::READ}, attemptLocals);
        tokenLoopp->addStmtsp(new AstIf{flp,
                                        new AstLte{flp, new AstVarRef{flp, duep, VAccess::READ},
                                                   new AstVarRef{flp, cyclep, VAccess::READ}},
                                        stateCasep, futurep});
        tokenLoopp->addStmtsp(new AstAssign{
            flp, new AstVarRef{flp, indexp, VAccess::WRITE},
            new AstAdd{flp, new AstVarRef{flp, indexp, VAccess::READ}, new AstConst{flp, 1U}}});

        AstLoop* const workLoopp = new AstLoop{flp};
        workLoopp->unroll(VOptionBool::OPT_FALSE);
        workLoopp->addStmtsp(new AstLoopTest{
            flp, workLoopp,
            new AstNeq{flp, newQueueSize(flp, queues.duep), new AstConst{flp, 0U}}});
        workLoopp->addStmtsp(new AstAssign{flp, new AstVarRef{flp, pendingp, VAccess::WRITE},
                                           newQueueSize(flp, queues.duep)});
        workLoopp->addStmtsp(
            new AstAssign{flp, new AstVarRef{flp, indexp, VAccess::WRITE}, new AstConst{flp, 0U}});
        workLoopp->addStmtsp(tokenLoopp);
        AstBegin* const advancep = new AstBegin{flp, "", nullptr, true};
        if (semanticClockp) {
            advancep->addStmtsp(
                makeMulticlockWait(flp, semanticClockp, /*allowCurrentTick=*/false, nullptr));
        } else {
            advancep->addStmtsp(new AstDelay{flp, new AstConst{flp, 1U}, /*isCycle=*/true});
        }
        advancep->addStmtsp(
            new AstAssign{flp, new AstVarRef{flp, cyclep, VAccess::WRITE},
                          new AstAdd{flp, new AstVarRef{flp, cyclep, VAccess::READ},
                                     new AstConst{flp, AstConst::Unsized64{}, 1ULL}}});
        workLoopp->addStmtsp(
            new AstIf{flp, new AstNeq{flp, newQueueSize(flp, queues.duep), new AstConst{flp, 0U}},
                      advancep});
        bodyp->addStmtsp(workLoopp);
        if (AstNode* const rejectp = newLinearReject(flp, rejectKind)) {
            bodyp->addStmtsp(new AstIf{
                flp, new AstLogNot{flp, new AstVarRef{flp, endpointSeenp, VAccess::READ}},
                rejectp});
        }

        for (AstNodeExpr* const pathp : paths) { VL_DO_DANGLING(pushDeletep(pathp), pathp); }
        VL_DO_DANGLING(onEndpointp->deleteTree(), onEndpointp);
        VL_DO_DANGLING(pushDeletep(repp), repp);
        return bodyp;
    }

    AstNode* lowerUnboundedMultiCycleRepetitionProperty(AstNodeExpr* propertyp, bool coverSequence,
                                                        const std::vector<AstVar*>& attemptLocals,
                                                        AstSenItem* semanticClockp) {
        FileLine* const flp = propertyp->fileline();
        AstImplication* const implp = VN_CAST(propertyp, Implication);
        if (!implp) {
            AstSConsRep* const repp = VN_AS(propertyp, SConsRep);
            return lowerUnboundedMultiCycleProducer(repp, new AstPExprClause{flp},
                                                    m_underCover ? LinearRejectKind::NONE
                                                                 : LinearRejectKind::FAIL,
                                                    coverSequence, attemptLocals, semanticClockp);
        }

        const bool repeatedAntecedent = VN_IS(implp->lhsp(), SConsRep);
        if (repeatedAntecedent) {
            AstSConsRep* const repp = VN_AS(implp->lhsp()->unlinkFrBack(), SConsRep);
            AstNodeExpr* const consequentp = implp->rhsp()->unlinkFrBack();
            AstNode* continuationp = lowerFixedLinearSequence(
                consequentp, new AstPExprClause{flp},
                m_underCover ? LinearRejectKind::NONE : LinearRejectKind::FAIL, semanticClockp);
            if (!implp->isOverlapped()) {
                if (semanticClockp) {
                    continuationp = makeMulticlockWait(flp, semanticClockp,
                                                       /*allowCurrentTick=*/false, continuationp);
                } else {
                    AstBegin* const delayedp = new AstBegin{flp, "", nullptr, true};
                    delayedp->addStmtsp(
                        new AstDelay{flp, new AstConst{flp, 1U}, /*isCycle=*/true});
                    delayedp->addStmtsp(continuationp);
                    continuationp = delayedp;
                }
            }
            AstNode* const producerp = lowerUnboundedMultiCycleProducer(
                repp, continuationp,
                m_underCover
                    ? LinearRejectKind::NONE
                    : (implp->isFollowedBy() ? LinearRejectKind::FAIL : LinearRejectKind::VACUOUS),
                /*allEndpoints=*/true, attemptLocals, semanticClockp);
            VL_DO_DANGLING(pushDeletep(implp), implp);
            return producerp;
        }

        AstNodeExpr* const antecedentp = implp->lhsp()->unlinkFrBack();
        AstSConsRep* const repp = VN_AS(implp->rhsp()->unlinkFrBack(), SConsRep);
        AstNode* producerp = lowerUnboundedMultiCycleProducer(
            repp, new AstPExprClause{flp},
            m_underCover ? LinearRejectKind::NONE : LinearRejectKind::FAIL,
            /*allEndpoints=*/false, attemptLocals, semanticClockp);
        if (!implp->isOverlapped()) {
            if (semanticClockp) {
                producerp = makeMulticlockWait(flp, semanticClockp,
                                               /*allowCurrentTick=*/false, producerp);
            } else {
                AstBegin* const delayedp = new AstBegin{flp, "", nullptr, true};
                delayedp->addStmtsp(new AstDelay{flp, new AstConst{flp, 1U}, /*isCycle=*/true});
                delayedp->addStmtsp(producerp);
                producerp = delayedp;
            }
        }
        const LinearRejectKind antecedentReject
            = m_underCover
                  ? LinearRejectKind::NONE
                  : (implp->isFollowedBy() ? LinearRejectKind::FAIL : LinearRejectKind::VACUOUS);
        AstNode* const resultp
            = lowerFixedLinearSequence(antecedentp, producerp, antecedentReject, semanticClockp);
        VL_DO_DANGLING(pushDeletep(implp), implp);
        return resultp;
    }

    AstNode*
    lowerUnboundedBranchingMultiCycleRepetitionProperty(AstNodeExpr* propertyp,
                                                        const std::vector<AstVar*>& attemptLocals,
                                                        AstSenItem* semanticClockp) {
        FileLine* const flp = propertyp->fileline();
        AstImplication* const implp = VN_CAST(propertyp, Implication);
        if (!implp) {
            return lowerUnboundedBranchingMultiCycleProducer(
                VN_AS(propertyp, SConsRep), new AstPExprClause{flp}, LinearRejectKind::NONE,
                attemptLocals, semanticClockp);
        }

        AstSConsRep* const repp = VN_AS(implp->lhsp()->unlinkFrBack(), SConsRep);
        AstNodeExpr* const consequentp = implp->rhsp()->unlinkFrBack();
        const LinearRejectKind consequenceReject
            = m_underCover ? LinearRejectKind::NONE : LinearRejectKind::FAIL;
        AstNode* continuationp = nullptr;
        if (AstSAnd* const andp = VN_CAST(consequentp, SAnd)) {
            UASSERT_OBJ(isFiniteAndSequenceWithinLimit(andp), andp,
                        "Unsupported branching-repetition conjunction consequence");
            continuationp = lowerFiniteAndSequence(
                andp, /*startOffset=*/0, ParallelEndpointMode::FIRST, new AstPExprClause{flp},
                newLinearReject(flp, consequenceReject), attemptLocals);
        } else if (AstSIntersect* const intersectp = VN_CAST(consequentp, SIntersect)) {
            UASSERT_OBJ(isFiniteIntersectSequenceWithinLimit(intersectp), intersectp,
                        "Unsupported branching-repetition intersect consequence");
            continuationp = lowerFiniteIntersectSequence(
                intersectp, /*startOffset=*/0, ParallelEndpointMode::FIRST,
                new AstPExprClause{flp}, newLinearReject(flp, consequenceReject), attemptLocals);
        } else if (AstSWithin* const withinp = VN_CAST(consequentp, SWithin)) {
            UASSERT_OBJ(isFiniteWithinSequenceWithinLimit(withinp), withinp,
                        "Unsupported branching-repetition within consequence");
            continuationp = lowerFiniteWithinSequence(
                withinp, /*startOffset=*/0, ParallelEndpointMode::FIRST, new AstPExprClause{flp},
                newLinearReject(flp, consequenceReject), attemptLocals);
        } else {
            size_t consequenceCount = 0;
            UASSERT_OBJ(finiteRangeExpansionCount(
                            consequentp, static_cast<size_t>(v3Global.opt.assertUnrollLimit()),
                            consequenceCount),
                        consequentp, "Unexpandable branching-repetition consequence");
            if (consequenceCount == 1) {
                continuationp = lowerFixedLinearSequence(consequentp, new AstPExprClause{flp},
                                                         consequenceReject, semanticClockp);
            } else {
                std::vector<AstNodeExpr*> paths;
                expandFiniteRangePaths(consequentp, paths);
                VL_DO_DANGLING(pushDeletep(consequentp), consequentp);
                UASSERT_OBJ(paths.size() > 1, implp,
                            "Expanded branching-repetition consequence has fewer than two paths");
                AstNodeExpr* disjunctionp = paths.front();
                for (size_t index = 1; index < paths.size(); ++index) {
                    disjunctionp = new AstSOr{flp, disjunctionp, paths[index]};
                }
                continuationp = lowerLinearPropertyDisjunction(disjunctionp, attemptLocals);
            }
        }
        if (!implp->isOverlapped()) {
            if (semanticClockp) {
                continuationp = makeMulticlockWait(flp, semanticClockp, /*allowCurrentTick=*/false,
                                                   continuationp);
            } else {
                AstBegin* const delayedp = new AstBegin{flp, "", nullptr, true};
                delayedp->addStmtsp(new AstDelay{flp, new AstConst{flp, 1U}, /*isCycle=*/true});
                delayedp->addStmtsp(continuationp);
                continuationp = delayedp;
            }
        }
        AstNode* const producerp = lowerUnboundedBranchingMultiCycleProducer(
            repp, continuationp,
            m_underCover
                ? LinearRejectKind::NONE
                : (implp->isFollowedBy() ? LinearRejectKind::FAIL : LinearRejectKind::VACUOUS),
            attemptLocals, semanticClockp);
        VL_DO_DANGLING(pushDeletep(implp), implp);
        return producerp;
    }

    AstNode* lowerExpandedCoverRange(AstNodeExpr* sequencep) {
        std::vector<AstNodeExpr*> paths;
        expandFiniteRangePaths(sequencep, paths);
        VL_DO_DANGLING(pushDeletep(sequencep), sequencep);
        AstFork* const forkp = new AstFork{paths.front()->fileline(), VJoinType::JOIN};
        // This compiler-generated fork starts one coroutine per legal endpoint path.  Mark it
        // for pre-scope taskification so branch-local cycle-delay state remains automatic when
        // V3Timing later extracts the suspendable branches.
        forkp->immediateStart(true);
        for (AstNodeExpr* const pathp : paths) {
            AstBegin* const branchp = new AstBegin{pathp->fileline(), "", nullptr, true};
            branchp->addStmtsp(lowerFixedLinearSequence(
                pathp, new AstPExprClause{pathp->fileline()}, LinearRejectKind::NONE));
            forkp->addForksp(branchp);
        }
        return forkp;
    }

    static bool hasAutomaticVarRef(const AstNode* rootp) {
        return rootp && rootp->exists([](const AstNodeVarRef* refp) {
            return refp->varp() && refp->varp()->lifetime().isAutomatic();
        });
    }

    static bool isProcessMultiEndpointSpec(const AstPropSpec* specp) {
        const AstImplication* const implp = specp ? VN_CAST(specp->propp(), Implication) : nullptr;
        if (!implp || implp->isFollowedBy() || !isFixedLinearSequence(implp->rhsp())) {
            return false;
        }
        return isMultiEndpointLinearAntecedent(implp->lhsp());
    }

    static bool isProcessLinearOrImplication(const AstImplication* implp) {
        const AstSOr* const orp = implp ? VN_CAST(implp->lhsp(), SOr) : nullptr;
        return orp && isFixedLinearSequence(orp->lhsp()) && isFixedLinearSequence(orp->rhsp())
               && isFixedLinearSequence(implp->rhsp());
    }

    static bool hasProcessLinearOrImplication(const AstNodeExpr* nodep) {
        const AstImplication* const implp = VN_CAST(nodep, Implication);
        if (!implp) return false;
        if (isProcessLinearOrImplication(implp)) return true;
        return !implp->isFollowedBy() && isFixedLinearSequence(implp->lhsp())
               && hasProcessLinearOrImplication(implp->rhsp());
    }

    static bool isProcessLinearOrSpec(const AstPropSpec* specp) {
        return specp && hasProcessLinearOrImplication(VN_AS(specp->propp(), NodeExpr));
    }

    static bool isProcessMulticlockOrSequence(const AstPropSpec* specp) {
        const AstSOr* const orp = specp ? VN_CAST(specp->propp(), SOr) : nullptr;
        return orp && orp->exists([](const AstSClocked*) { return true; })
               && isFixedLinearSequence(orp->lhsp()) && isFixedLinearSequence(orp->rhsp());
    }

    static bool isProcessMulticlockSpec(const AstPropSpec* specp) {
        return specp && specp->propp()->exists([](const AstSClocked*) { return true; });
    }

    bool hoistLeadingClock(AstPropSpec* specp) {
        while (AstSClocked* const clockedp = VN_CAST(specp->propp(), SClocked)) {
            if (specp->sensesp()) {
                AstSenItem* const oldSensesp = specp->sensesp()->unlinkFrBackWithNext();
                pushDeletep(oldSensesp);
            }
            specp->sensesp(clockedp->sensesp()->unlinkFrBackWithNext());
            AstNodeExpr* const bodyp = clockedp->exprp()->unlinkFrBack();
            clockedp->replaceWith(bodyp);
            VL_DO_DANGLING(pushDeletep(clockedp), clockedp);
        }
        return true;
    }

    static AstNode* newLinearReject(FileLine* flp, LinearRejectKind kind) {
        switch (kind) {
        case LinearRejectKind::NONE: return nullptr;
        case LinearRejectKind::VACUOUS: return new AstPExprClause{flp, true, true};
        case LinearRejectKind::FAIL: return new AstPExprClause{flp, false};
        }
        VL_UNREACHABLE;
    }

    AstPExprClause* newPExprStep(FileLine* flp, bool success) {
        if (!v3Global.opt.vpi()) return nullptr;
        const int32_t stateFrom = m_assertStepState++;
        return new AstPExprClause{flp, AstPExprClause::Step{}, success, stateFrom,
                                  m_assertStepState};
    }

    AstNode* prependPExprStep(FileLine* flp, bool success, AstNode* bodyp) {
        AstPExprClause* const stepp = newPExprStep(flp, success);
        if (!stepp) return bodyp;
        if (bodyp) AstNode::addNext<AstNode, AstNode>(stepp, bodyp);
        return stepp;
    }

    AstIf* newLinearResult(FileLine* flp, AstNodeExpr* condp, AstNode* onMatchp,
                           AstNode* onRejectp) {
        return new AstIf{flp, condp, prependPExprStep(flp, true, onMatchp),
                         prependPExprStep(flp, false, onRejectp)};
    }

    AstVar* makeMulticlockEvent(FileLine* flp, AstSenItem* sensesp) {
        AstVar* const eventp
            = new AstVar{flp, VVarType::MODULETEMP, m_multiclockEventNames.get(""),
                         m_modp->findBasicDType(VBasicDTypeKwd::EVENT)};
        eventp->lifetime(VLifetime::STATIC_EXPLICIT);
        m_modp->addStmtsp(eventp);
        v3Global.setHasEvents();
        AstFireEvent* const firep
            = new AstFireEvent{flp, new AstVarRef{flp, eventp, VAccess::WRITE}, false};
        m_modp->addStmtsp(new AstAlways{flp, VAlwaysKwd::ALWAYS,
                                        new AstSenTree{flp, sensesp->cloneTree(false)}, firep});
        return eventp;
    }

    AstNode* makeMulticlockWait(FileLine* flp, AstSenItem* sensesp, bool allowCurrentTick,
                                AstNode* continuationp) {
        AstVar* const eventp = makeMulticlockEvent(flp, sensesp);
        const auto newEventWait = [&]() {
            return new AstEventControl{
                flp,
                new AstSenTree{flp, new AstSenItem{flp, VEdgeType::ET_EVENT,
                                                   new AstVarRef{flp, eventp, VAccess::READ}}},
                nullptr};
        };

        AstBegin* const bodyp = new AstBegin{flp, "", nullptr, true};
        if (allowCurrentTick) {
            AstCMethodHard* const triggeredp = new AstCMethodHard{
                flp, new AstVarRef{flp, eventp, VAccess::READ}, VCMethod::EVENT_IS_TRIGGERED};
            triggeredp->dtypeSetBit();
            bodyp->addStmtsp(new AstIf{flp, new AstNot{flp, triggeredp}, newEventWait()});
        } else {
            // A strict handoff must ignore a destination edge in the source time step even if
            // the generated clock event is fired after this process starts.  Wait until an
            // event whose simulation time is strictly greater than the source time.
            AstVar* const startTimep = new AstVar{
                flp, VVarType::BLOCKTEMP, "__VmulticlockStartTime", m_modp->findUInt64DType()};
            startTimep->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
            AstVar* const donep = new AstVar{flp, VVarType::BLOCKTEMP, "__VmulticlockDone",
                                             m_modp->findBitDType()};
            donep->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
            bodyp->addDeclsp(startTimep);
            bodyp->addDeclsp(donep);
            bodyp->addStmtsp(new AstAssign{flp, new AstVarRef{flp, startTimep, VAccess::WRITE},
                                           new AstTime{flp, m_netlistp->timeprecision()}});
            bodyp->addStmtsp(new AstAssign{flp, new AstVarRef{flp, donep, VAccess::WRITE},
                                           new AstConst{flp, AstConst::BitFalse{}}});
            AstLoop* const loopp = new AstLoop{flp};
            loopp->addStmtsp(new AstLoopTest{
                flp, loopp, new AstLogNot{flp, new AstVarRef{flp, donep, VAccess::READ}}});
            loopp->addStmtsp(newEventWait());
            loopp->addStmtsp(
                new AstIf{flp,
                          new AstGt{flp, new AstTime{flp, m_netlistp->timeprecision()},
                                    new AstVarRef{flp, startTimep, VAccess::READ}},
                          new AstAssign{flp, new AstVarRef{flp, donep, VAccess::WRITE},
                                        new AstConst{flp, AstConst::BitTrue{}}}});
            bodyp->addStmtsp(loopp);
        }
        bodyp->addStmtsp(new AstAwaitObserved{flp});
        bodyp->addStmtsp(continuationp);
        return bodyp;
    }

    AstTaskRef* findSuspendingMatchItem(AstNode* stmtsp) const {
        AstTaskRef* badRefp = nullptr;
        std::set<const AstNodeFTask*> visiting;
        std::set<const AstNodeFTask*> complete;
        const std::function<bool(AstNodeFTask*)> taskSuspends = [&](AstNodeFTask* taskp) -> bool {
            if (complete.count(taskp)) return false;
            if (!visiting.emplace(taskp).second) return false;
            if (taskp->exists(
                    [](const AstNode* const itemp) { return itemp->isTimingControl(); })) {
                visiting.erase(taskp);
                return true;
            }
            bool suspends = false;
            taskp->foreach([&](AstTaskRef* refp) {
                if (!suspends && refp->taskp()) suspends = taskSuspends(refp->taskp());
            });
            visiting.erase(taskp);
            if (!suspends) complete.emplace(taskp);
            return suspends;
        };
        if (stmtsp) {
            stmtsp->foreach([&](AstTaskRef* refp) {
                if (!badRefp && refp->taskp() && taskSuspends(refp->taskp())) badRefp = refp;
            });
        }
        return badRefp;
    }

    bool rejectSuspendingMatchItems(AstExprStmt* exprStmtp) {
        AstTaskRef* const timingTaskRefp = findSuspendingMatchItem(exprStmtp->stmtsp());
        if (!timingTaskRefp) return false;
        timingTaskRefp->v3error("A subroutine called from a sequence match item may not suspend"
                                " (IEEE 1800-2023 16.11)");
        exprStmtp->replaceWith(new AstConst{exprStmtp->fileline(), AstConst::BitFalse{}});
        VL_DO_DANGLING(pushDeletep(exprStmtp), exprStmtp);
        return true;
    }

    // Compile a fixed-delay linear sequence into one coroutine continuation. `onMatchp` is
    // consumed exactly once; each possible early rejection receives its own assertion outcome.
    AstNode* lowerFixedLinearSequence(AstNodeExpr* nodep, AstNode* onMatchp,
                                      LinearRejectKind rejectKind,
                                      AstSenItem* currentClockp = nullptr) {
        FileLine* const flp = nodep->fileline();
        if (AstSGotoRep* const gotop = VN_CAST(nodep, SGotoRep)) {
            const unsigned count = VN_AS(gotop->countp(), Const)->toUInt();
            AstNodeExpr* const condp = gotop->exprp()->unlinkFrBack();
            AstBegin* const searchp = new AstBegin{flp, "", nullptr, true};
            AstVar* const remainingp
                = new AstVar{flp, VVarType::BLOCKTEMP, "__VlinearGotoRemaining",
                             nodep->findBasicDType(VBasicDTypeKwd::UINT32)};
            remainingp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
            searchp->addDeclsp(remainingp);
            searchp->addStmtsp(new AstAssign{flp, new AstVarRef{flp, remainingp, VAccess::WRITE},
                                             new AstConst{flp, count}});
            AstLoop* const loopp = new AstLoop{flp};
            loopp->addStmtsp(
                new AstLoopTest{flp, loopp,
                                new AstNeq{flp, new AstVarRef{flp, remainingp, VAccess::READ},
                                           new AstConst{flp, 0U}}});
            loopp->addStmtsp(new AstIf{
                flp, condp,
                new AstAssign{flp, new AstVarRef{flp, remainingp, VAccess::WRITE},
                              new AstSub{flp, new AstVarRef{flp, remainingp, VAccess::READ},
                                         new AstConst{flp, 1U}}}});
            loopp->addStmtsp(
                new AstIf{flp,
                          new AstNeq{flp, new AstVarRef{flp, remainingp, VAccess::READ},
                                     new AstConst{flp, 0U}},
                          currentClockp ? makeMulticlockWait(flp, currentClockp,
                                                             /*allowCurrentTick=*/false, nullptr)
                                        : static_cast<AstNode*>(new AstDelay{
                                              flp, new AstConst{flp, 1U}, /*isCycle=*/true})});
            searchp->addStmtsp(loopp);
            searchp->addStmtsp(onMatchp);
            VL_DO_DANGLING(pushDeletep(gotop), gotop);
            return searchp;
        }
        if (AstExprStmt* const exprStmtp = VN_CAST(nodep, ExprStmt)) {
            AstNodeExpr* const resultp = exprStmtp->resultp()->unlinkFrBack();
            AstNode* const itemsp
                = exprStmtp->stmtsp() ? exprStmtp->stmtsp()->unlinkFrBackWithNext() : nullptr;
            AstBegin* const matchedp = new AstBegin{flp, "", itemsp, true};
            matchedp->addStmtsp(onMatchp);
            VL_DO_DANGLING(pushDeletep(exprStmtp), exprStmtp);
            // Match items belong to the endpoint of their complete sequence expression, not
            // its start. Recurse through a fixed-delay result so the payload executes only when
            // that delayed endpoint matches.
            return lowerFixedLinearSequence(resultp, matchedp, rejectKind, currentClockp);
        }
        if (AstSExpr* const sexprp = VN_CAST(nodep, SExpr)) {
            AstDelay* const delayp = VN_AS(sexprp->delayp(), Delay);
            if (delayp->isRangeDelay()) {
                UASSERT_OBJ(VN_IS(delayp->lhsp(), Const)
                                && (delayp->isUnbounded() || VN_IS(delayp->rhsp(), Const)),
                            delayp, "Linear range must have a constant lower bound");
                const unsigned lo = VN_AS(delayp->lhsp(), Const)->toUInt();
                const bool unbounded = delayp->isUnbounded();
                const unsigned hi = unbounded ? 0 : VN_AS(delayp->rhsp(), Const)->toUInt();
                AstNodeExpr* const prep
                    = sexprp->preExprp() ? sexprp->preExprp()->unlinkFrBack() : nullptr;
                AstNodeExpr* endpointp = sexprp->exprp()->unlinkFrBack();
                AstNode* endpointItemsp = nullptr;
                if (AstExprStmt* const endpointStmtp = VN_CAST(endpointp, ExprStmt)) {
                    endpointp = endpointStmtp->resultp()->unlinkFrBack();
                    endpointItemsp = endpointStmtp->stmtsp()
                                         ? endpointStmtp->stmtsp()->unlinkFrBackWithNext()
                                         : nullptr;
                    VL_DO_DANGLING(pushDeletep(endpointStmtp), endpointStmtp);
                }

                AstBegin* const searchp = new AstBegin{flp, "", nullptr, true};
                AstVar* const candidatep = new AstVar{
                    flp, VVarType::BLOCKTEMP, "__VlinearRangeCandidate", nodep->findBitDType()};
                candidatep->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
                AstVar* const remainingp
                    = new AstVar{flp, VVarType::BLOCKTEMP, "__VlinearRangeRemaining",
                                 nodep->findBasicDType(VBasicDTypeKwd::UINT32)};
                remainingp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
                searchp->addDeclsp(candidatep);
                searchp->addDeclsp(remainingp);
                searchp->addStmtsp(new AstAssign{flp,
                                                 new AstVarRef{flp, candidatep, VAccess::WRITE},
                                                 new AstConst{flp, AstConst::BitFalse{}}});

                const auto waitTick = [&](AstNode* continuationp) -> AstNode* {
                    if (currentClockp) {
                        return makeMulticlockWait(flp, currentClockp,
                                                  /*allowCurrentTick=*/false, continuationp);
                    }
                    AstBegin* const delayedp = new AstBegin{flp, "", nullptr, true};
                    delayedp->addStmtsp(
                        new AstDelay{flp, new AstConst{flp, 1U}, /*isCycle=*/true});
                    delayedp->addStmtsp(continuationp);
                    return delayedp;
                };
                AstNode* firstCandidatep
                    = new AstAssign{flp, new AstVarRef{flp, candidatep, VAccess::WRITE},
                                    endpointp->cloneTreePure(false)};
                for (unsigned i = 0; i < lo; ++i) firstCandidatep = waitTick(firstCandidatep);
                searchp->addStmtsp(firstCandidatep);
                if (unbounded || hi > lo) {
                    if (!unbounded) {
                        searchp->addStmtsp(
                            new AstAssign{flp, new AstVarRef{flp, remainingp, VAccess::WRITE},
                                          new AstConst{flp, hi - lo}});
                    }
                    AstLoop* const loopp = new AstLoop{flp};
                    AstNodeExpr* loopCondp
                        = new AstLogNot{flp, new AstVarRef{flp, candidatep, VAccess::READ}};
                    if (!unbounded) {
                        loopCondp = new AstLogAnd{
                            flp, loopCondp,
                            new AstNeq{flp, new AstVarRef{flp, remainingp, VAccess::READ},
                                       new AstConst{flp, 0U}}};
                    }
                    loopp->addStmtsp(new AstLoopTest{flp, loopp, loopCondp});
                    AstBegin* const nextCandidatep = new AstBegin{flp, "", nullptr, true};
                    if (!unbounded) {
                        nextCandidatep->addStmtsp(new AstAssign{
                            flp, new AstVarRef{flp, remainingp, VAccess::WRITE},
                            new AstSub{flp, new AstVarRef{flp, remainingp, VAccess::READ},
                                       new AstConst{flp, 1U}}});
                    }
                    nextCandidatep->addStmtsp(
                        new AstAssign{flp, new AstVarRef{flp, candidatep, VAccess::WRITE},
                                      endpointp->cloneTreePure(false)});
                    loopp->addStmtsp(waitTick(nextCandidatep));
                    searchp->addStmtsp(loopp);
                }
                AstBegin* const matchedp = new AstBegin{flp, "", endpointItemsp, true};
                matchedp->addStmtsp(onMatchp);
                searchp->addStmtsp(
                    new AstIf{flp, new AstVarRef{flp, candidatep, VAccess::READ}, matchedp,
                              unbounded ? nullptr : newLinearReject(flp, rejectKind)});
                // A missing prefix represents concatenation glue, not a sequence element.  In
                // particular, the consequent of `a |-> ##N b` must not report a second
                // Assertion VPI clock step at the antecedent clock merely because the parser
                // represents the leading delay with an empty prefix.
                AstNode* const resultp
                    = prep ? lowerFixedLinearSequence(prep, searchp, rejectKind, currentClockp)
                           : static_cast<AstNode*>(searchp);
                VL_DO_DANGLING(pushDeletep(endpointp), endpointp);
                VL_DO_DANGLING(pushDeletep(sexprp), sexprp);
                return resultp;
            }
            const unsigned delay = VN_AS(delayp->lhsp(), Const)->toUInt();
            AstNodeExpr* const prep
                = sexprp->preExprp() ? sexprp->preExprp()->unlinkFrBack() : nullptr;
            AstNodeExpr* endpointp = sexprp->exprp()->unlinkFrBack();
            AstBegin* const continuationp = new AstBegin{flp, "", nullptr, true};
            if (AstSClocked* const clockedp = VN_CAST(endpointp, SClocked)) {
                AstSenItem* const destinationClockp = clockedp->sensesp()->unlinkFrBackWithNext();
                AstNodeExpr* const destinationExprp = clockedp->exprp()->unlinkFrBack();
                SampleClockVisitor{destinationExprp, destinationClockp};
                if (delay > 1 && (!currentClockp || !currentClockp->sameTree(destinationClockp))) {
                    clockedp->v3error(
                        "Differently clocked sequences may only be concatenated with ##0 or"
                        " ##1 (IEEE 1800-2023 16.13.1)");
                    continuationp->addStmtsp(newLinearReject(flp, rejectKind));
                    VL_DO_DANGLING(pushDeletep(destinationExprp), destinationExprp);
                    VL_DO_DANGLING(pushDeletep(destinationClockp), destinationClockp);
                } else if (currentClockp && currentClockp->sameTree(destinationClockp)) {
                    AstNode* delayedp = lowerFixedLinearSequence(destinationExprp, onMatchp,
                                                                 rejectKind, destinationClockp);
                    for (unsigned i = 0; i < delay; ++i) {
                        delayedp = makeMulticlockWait(flp, destinationClockp,
                                                      /*allowCurrentTick=*/false, delayedp);
                    }
                    continuationp->addStmtsp(delayedp);
                    VL_DO_DANGLING(pushDeletep(destinationClockp), destinationClockp);
                } else {
                    continuationp->addStmtsp(makeMulticlockWait(
                        flp, destinationClockp, delay == 0,
                        lowerFixedLinearSequence(destinationExprp, onMatchp, rejectKind,
                                                 destinationClockp)));
                    VL_DO_DANGLING(pushDeletep(destinationClockp), destinationClockp);
                }
                VL_DO_DANGLING(pushDeletep(clockedp), clockedp);
            } else {
                if (delay != 0) {
                    if (currentClockp) {
                        AstNode* delayedp = lowerFixedLinearSequence(endpointp, onMatchp,
                                                                     rejectKind, currentClockp);
                        for (unsigned i = 0; i < delay; ++i) {
                            delayedp = makeMulticlockWait(flp, currentClockp,
                                                          /*allowCurrentTick=*/false, delayedp);
                        }
                        continuationp->addStmtsp(delayedp);
                        endpointp = nullptr;
                    } else {
                        continuationp->addStmtsp(
                            new AstDelay{flp, new AstConst{flp, delay}, /*isCycle=*/true});
                    }
                }
                if (endpointp) {
                    continuationp->addStmtsp(
                        lowerFixedLinearSequence(endpointp, onMatchp, rejectKind, currentClockp));
                }
            }
            VL_DO_DANGLING(pushDeletep(sexprp), sexprp);
            // Do not turn an absent concatenation prefix into an observable successful clock
            // step.  An explicit `1'b1 ##N ...` still has a real prefix and is reported.
            return prep ? lowerFixedLinearSequence(prep, continuationp, rejectKind, currentClockp)
                        : static_cast<AstNode*>(continuationp);
        }
        if (AstSClocked* const clockedp = VN_CAST(nodep, SClocked)) {
            clockedp->v3warn(E_UNSUPPORTED,
                             "Unsupported: clock handoff without ##0, ##1, or implication"
                             " (IEEE 1800-2023 16.13)");
            VL_DO_DANGLING(pushDeletep(clockedp), clockedp);
            return newLinearReject(flp, rejectKind);
        }
        return newLinearResult(flp, nodep, onMatchp, newLinearReject(flp, rejectKind));
    }

    static bool isLinearImplicationTree(const AstNodeExpr* nodep) {
        if (const AstSAnd* const andp = VN_CAST(nodep, SAnd)) {
            if (andp->propertyControl()) {
                return isLinearImplicationTree(andp->lhsp())
                       && isLinearImplicationTree(andp->rhsp());
            }
            // A sequence conjunction with match-item writes needs branch-local payload merge
            // rules.  Read-only fixed-linear operands can share the enclosing attempt frame and
            // are lowered below with independent completion state.
            return canConjoinFixedSequences(andp->lhsp(), andp->rhsp())
                   || isFiniteAndMatchSequence(andp);
        }
        if (const AstImplication* const implp = VN_CAST(nodep, Implication)) {
            if (implp->isFollowedBy()) {
                return isProcessConsAntecedent(implp) || isProcessGotoAntecedent(implp)
                       || isProcessNonConsAntecedent(implp)
                       || finiteExpandedFollowedByExpr(
                           implp, static_cast<size_t>(v3Global.opt.assertUnrollLimit()));
            }
            return ((VN_IS(implp->lhsp(), SAnd)
                     && canConjoinFixedSequences(VN_AS(implp->lhsp(), SAnd)->lhsp(),
                                                 VN_AS(implp->lhsp(), SAnd)->rhsp()))
                    || isFixedLinearSequence(implp->lhsp())
                    || isFiniteRangedLinearSequence(implp->lhsp())
                    || isMultiEndpointLinearAntecedent(implp->lhsp()))
                   && isLinearImplicationTree(implp->rhsp());
        }
        return isFixedLinearSequence(nodep) || isRangedLinearSequence(nodep);
    }

    static const AstNodeExpr* stripPropertyNots(const AstNodeExpr* nodep, bool& negated) {
        negated = false;
        while (const AstLogNot* const notp = VN_CAST(nodep, LogNot)) {
            negated = !negated;
            nodep = notp->lhsp();
        }
        return nodep;
    }

    enum class PropertyBinaryKind : uint8_t { IMPLIES, IFF, AND, OR };

    struct PropertyBinaryParts final {
        PropertyBinaryKind kind;
        AstNodeExpr* lhsp;
        AstNodeExpr* rhsp;
    };

    static bool isFixedPropertySequenceOperand(const AstNodeExpr* nodep) {
        if (!isFixedLinearSequence(nodep) || nodep->exists([](const AstExprStmt*) { return true; })
            || nodep->exists([](const AstSClocked*) { return true; })
            || nodep->exists([](const AstImplication*) { return true; })
            || nodep->exists([](const AstSEventually*) { return true; })
            || nodep->exists([](const AstUntil*) { return true; })
            || nodep->exists([](const AstPropAlways*) { return true; })
            || nodep->exists([](const AstPropNexttime*) { return true; })
            || nodep->exists([](const AstAbortOn*) { return true; })) {
            return false;
        }
        return true;
    }

    static bool propertyBinaryParts(AstNodeExpr* nodep, PropertyBinaryParts& parts) {
        if (AstLogOr* const orp = VN_CAST(nodep, LogOr)) {
            AstLogNot* const notp = VN_CAST(orp->lhsp(), LogNot);
            if (!orp->fromPropertyImplies() || !notp || !notp->fromProperty()) return false;
            parts = PropertyBinaryParts{PropertyBinaryKind::IMPLIES, notp->lhsp(), orp->rhsp()};
            return true;
        }
        if (AstLogEq* const eqp = VN_CAST(nodep, LogEq)) {
            if (!eqp->fromPropertyIff()) return false;
            parts = PropertyBinaryParts{PropertyBinaryKind::IFF, eqp->lhsp(), eqp->rhsp()};
            return true;
        }
        if (AstSAnd* const andp = VN_CAST(nodep, SAnd)) {
            if (andp->propertyControl()) return false;
            parts = PropertyBinaryParts{PropertyBinaryKind::AND, andp->lhsp(), andp->rhsp()};
            return true;
        }
        if (AstSOr* const orp = VN_CAST(nodep, SOr)) {
            parts = PropertyBinaryParts{PropertyBinaryKind::OR, orp->lhsp(), orp->rhsp()};
            return true;
        }
        return false;
    }

    static bool isSingleOutcomeLinearImplication(const AstNodeExpr* nodep) {
        while (const AstLogNot* const notp = VN_CAST(nodep, LogNot)) {
            if (!notp->fromProperty()) break;
            nodep = notp->lhsp();
        }
        const AstImplication* const implp = VN_CAST(nodep, Implication);
        if (!implp) return isFixedPropertySequenceOperand(nodep);
        // A fixed antecedent has one endpoint, hence one consequent evaluation.  Ranged,
        // disjunctive, and occurrence antecedents are endpoint producers and cannot be consumed
        // as one Boolean property outcome without a thread-outcome reduction policy.
        return isFixedPropertySequenceOperand(implp->lhsp())
               && isSingleOutcomeLinearImplication(implp->rhsp());
    }

    static bool isSingleOutcomeFirstMatchOperand(const AstNodeExpr* nodep) {
        const AstExprStmt* const itemp = VN_CAST(nodep, ExprStmt);
        const AstSFirstMatch* const firstp
            = itemp ? VN_CAST(itemp->resultp(), SFirstMatch) : nullptr;
        if (!firstp) return false;
        // A fixed or simply ranged sequence has one selected earliest endpoint under
        // first_match.  Nested match items and nonlinear endpoint graphs require the more
        // general endpoint producer and are intentionally left to its capability checks.
        return !firstp->lhsp()->exists([](const AstExprStmt*) {
            return true;
        }) && (isFixedLinearSequence(firstp->lhsp()) || isRangedLinearSequence(firstp->lhsp()));
    }

    static bool isSingleOutcomePropertyOperand(const AstNodeExpr* nodep) {
        while (const AstLogNot* const notp = VN_CAST(nodep, LogNot)) {
            if (!notp->fromProperty()) break;
            nodep = notp->lhsp();
        }
        if (const AstFuncRef* const refp = VN_CAST(nodep, FuncRef)) {
            const AstProperty* const propp = VN_CAST(refp->taskp(), Property);
            return nestedDisabledPropertyHasSingleOutcome(propp);
        }
        if (isSingleOutcomeFirstMatchOperand(nodep)) return true;
        PropertyBinaryParts parts{PropertyBinaryKind::IMPLIES, nullptr, nullptr};
        if (propertyBinaryParts(const_cast<AstNodeExpr*>(nodep), parts)) {
            return isSingleOutcomePropertyOperand(parts.lhsp)
                   && isSingleOutcomePropertyOperand(parts.rhsp);
        }
        return isSingleOutcomeLinearImplication(nodep);
    }

    static bool isImmediatePropertyOutcomeOperand(const AstNodeExpr* nodep) {
        while (const AstLogNot* const notp = VN_CAST(nodep, LogNot)) {
            if (!notp->fromProperty()) break;
            nodep = notp->lhsp();
        }
        return isFixedPropertySequenceOperand(nodep) && !nodep->isMultiCycleSva()
               && !nodep->exists([](const AstSExpr*) { return true; });
    }

    static bool isLivenessPropertyOperand(const AstNodeExpr* nodep) {
        while (const AstLogNot* const notp = VN_CAST(nodep, LogNot)) {
            if (!notp->fromProperty()) break;
            nodep = notp->lhsp();
        }
        if (const AstSEventually* const eventuallyp = VN_CAST(nodep, SEventually)) {
            return eventuallyp->exprp()->isPure()
                   && !eventuallyp->exprp()->exists([](const AstExprStmt*) { return true; })
                   && !eventuallyp->exprp()->exists([](const AstSEventually*) { return true; })
                   && !eventuallyp->exprp()->exists([](const AstUntil*) { return true; });
        }
        if (const AstUntil* const untilp = VN_CAST(nodep, Until)) {
            return !untilp->lhsp()->isMultiCycleSva() && !untilp->rhsp()->isMultiCycleSva()
                   && untilp->lhsp()->isPure() && untilp->rhsp()->isPure()
                   && !untilp->exists([](const AstExprStmt*) { return true; })
                   && !untilp->exists([](const AstSEventually*) { return true; });
        }
        if (const AstPropNexttime* const nextp = VN_CAST(nodep, PropNexttime)) {
            return VN_IS(nextp->ticksp(), Const)
                   && isImmediatePropertyOutcomeOperand(nextp->propp());
        }
        return false;
    }

    static bool livenessPropertyOperandEosPass(const AstNodeExpr* nodep) {
        bool negated = false;
        nodep = stripPropertyNots(nodep, negated);
        bool pass = false;
        if (const AstSEventually* const eventuallyp = VN_CAST(nodep, SEventually)) {
            pass = !eventuallyp->isStrong();
        } else if (const AstUntil* const untilp = VN_CAST(nodep, Until)) {
            pass = !untilp->isStrong();
        } else {
            const AstPropNexttime* const nextp = VN_AS(nodep, PropNexttime);
            pass = !nextp->isStrong();
        }
        return negated ? !pass : pass;
    }

    static bool isSupportedBoundedAlwaysTemporalOperand(const AstPropAlways* alwaysp) {
        const AstNodeExpr* const operandp = alwaysp->propp();
        const bool temporal = operandp->isMultiCycleSva()
                              || operandp->exists([](const AstImplication*) { return true; })
                              || isLivenessPropertyOperand(operandp);
        if (!temporal) return false;
        if (isFiniteSequenceDisjunctionOutcomeOperand(operandp)
            || isLinearPropertyDisjunction(operandp)) {
            return true;
        }
        if (finiteBoundedAlwaysAndOperand(operandp)
            || finiteBoundedAlwaysIntersectOperand(operandp)
            || finiteBoundedAlwaysWithinOperand(operandp)) {
            return true;
        }
        if (isSingleOutcomeLinearImplication(operandp)) return true;
        if (isFiniteMaterializedSequenceOutcomeOperand(operandp)) return true;
        // A weak outer always can publish one EOS result only when every still-pending operand
        // also succeeds weakly.  A strong outer always rejects an incomplete window regardless
        // of the operand's strength, so either liveness polarity is safe there.
        return isLivenessPropertyOperand(operandp)
               && (alwaysp->isStrong() || livenessPropertyOperandEosPass(operandp));
    }

    static bool isLivenessPropertyTreeOperand(const AstNodeExpr* nodep, bool& hasLiveness) {
        bool negated = false;
        nodep = stripPropertyNots(nodep, negated);
        if (isLivenessPropertyOperand(nodep)) {
            hasLiveness = true;
            return true;
        }
        if (isImmediatePropertyOutcomeOperand(nodep)) return true;
        PropertyBinaryParts parts{PropertyBinaryKind::IMPLIES, nullptr, nullptr};
        if (!propertyBinaryParts(const_cast<AstNodeExpr*>(nodep), parts)) return false;
        return isLivenessPropertyTreeOperand(parts.lhsp, hasLiveness)
               && isLivenessPropertyTreeOperand(parts.rhsp, hasLiveness);
    }

    static bool isProcessLivenessPropertyBinary(const AstNodeExpr* nodep) {
        PropertyBinaryParts parts{PropertyBinaryKind::IMPLIES, nullptr, nullptr};
        if (!propertyBinaryParts(const_cast<AstNodeExpr*>(nodep), parts)) return false;
        bool hasLiveness = false;
        return isLivenessPropertyTreeOperand(nodep, hasLiveness) && hasLiveness;
    }

    static bool isProcessLivenessPropertyBinarySpec(const AstPropSpec* specp) {
        const AstNodeExpr* propertyp = specp ? VN_CAST(specp->propp(), NodeExpr) : nullptr;
        if (!propertyp) return false;
        bool negated = false;
        propertyp = stripPropertyNots(propertyp, negated);
        return isProcessLivenessPropertyBinary(propertyp);
    }

    // A single-cycle implication antecedent may feed a general property-outcome tree containing
    // eventually, until, or nexttime.  This needs the same dynamic binary-attempt record as a
    // top-level tree, especially when the antecedent captures match-item/property-local payload.
    static const AstImplication*
    processLivenessPropertyBinaryConsequent(const AstPropSpec* specp) {
        const AstImplication* const implp = specp ? VN_CAST(specp->propp(), Implication) : nullptr;
        if (!implp || implp->isFollowedBy() || implp->lhsp()->isMultiCycleSva()
            || implp->lhsp()->exists([](const AstSExpr*) { return true; })
            || implp->lhsp()->exists([](const AstSClocked*) { return true; })) {
            return nullptr;
        }
        bool negated = false;
        const AstNodeExpr* const consequentp = stripPropertyNots(implp->rhsp(), negated);
        return isProcessLivenessPropertyBinary(consequentp) ? implp : nullptr;
    }

    static bool isProcessLivenessPropertyBinaryConsequentSpec(const AstPropSpec* specp) {
        return processLivenessPropertyBinaryConsequent(specp);
    }

    static bool isProcessBoundedAlwaysSpec(const AstPropSpec* specp) {
        const AstPropAlways* const alwaysp = specp ? VN_CAST(specp->propp(), PropAlways) : nullptr;
        if (!alwaysp || !VN_IS(alwaysp->loBoundp(), Const) || !VN_IS(alwaysp->hiBoundp(), Const)) {
            return false;
        }
        return isSupportedBoundedAlwaysTemporalOperand(alwaysp);
    }

    // A single-cycle implication antecedent may start a bounded always property.  Keep this
    // subset on one process-owned root attempt when the antecedent carries match-item/property
    // payload: every window offset then reads that attempt's captured value, while strong/weak
    // end-of-simulation handling remains attached only after the antecedent has matched.
    static const AstPropAlways* processBoundedAlwaysConsequent(const AstPropSpec* specp) {
        const AstImplication* const implp = specp ? VN_CAST(specp->propp(), Implication) : nullptr;
        if (!implp || implp->isFollowedBy() || implp->lhsp()->isMultiCycleSva()
            || implp->lhsp()->exists([](const AstSExpr*) { return true; })
            || implp->lhsp()->exists([](const AstSClocked*) { return true; })) {
            return nullptr;
        }
        const AstPropAlways* const alwaysp = VN_CAST(implp->rhsp(), PropAlways);
        if (!alwaysp || !VN_IS(alwaysp->loBoundp(), Const) || !VN_IS(alwaysp->hiBoundp(), Const)) {
            return nullptr;
        }
        return (isImmediatePropertyOutcomeOperand(alwaysp->propp())
                || isSupportedBoundedAlwaysTemporalOperand(alwaysp))
                   ? alwaysp
                   : nullptr;
    }

    static bool isProcessBoundedAlwaysConsequentSpec(const AstPropSpec* specp) {
        return processBoundedAlwaysConsequent(specp);
    }

    // A single-cycle implication antecedent may likewise carry one attempt-owned capture into
    // nexttime[n]/s_nexttime[n].  The static NFA can align a payload-free property, but replacing
    // the capture with a fixed $past depth is not valid once the root attempt is dynamic.
    static const AstPropNexttime* processNexttimeConsequent(const AstPropSpec* specp) {
        const AstImplication* const implp = specp ? VN_CAST(specp->propp(), Implication) : nullptr;
        if (!implp || implp->isFollowedBy() || implp->lhsp()->isMultiCycleSva()
            || implp->lhsp()->exists([](const AstSExpr*) { return true; })
            || implp->lhsp()->exists([](const AstSClocked*) { return true; })) {
            return nullptr;
        }
        const AstPropNexttime* const nextp = VN_CAST(implp->rhsp(), PropNexttime);
        if (!nextp || !VN_IS(nextp->ticksp(), Const)) return nullptr;
        return isImmediatePropertyOutcomeOperand(nextp->propp()) ? nextp : nullptr;
    }

    static bool isProcessNexttimeConsequentSpec(const AstPropSpec* specp) {
        return processNexttimeConsequent(specp);
    }

    static bool isProcessFixedPropertyBinary(const AstNodeExpr* nodep) {
        PropertyBinaryParts parts{PropertyBinaryKind::IMPLIES, nullptr, nullptr};
        if (!propertyBinaryParts(const_cast<AstNodeExpr*>(nodep), parts)) return false;
        const bool hasNestedProperty = nodep->exists([](const AstFuncRef* const refp) {
            const AstProperty* const propp = VN_CAST(refp->taskp(), Property);
            return nestedDisabledPropertyHasSingleOutcome(propp);
        });
        if ((parts.kind == PropertyBinaryKind::AND || parts.kind == PropertyBinaryKind::OR)
            && !nodep->exists([](const AstImplication*) { return true; }) && !hasNestedProperty) {
            // A plain sequence `and`/`or` has endpoint semantics and is owned by the sequence
            // lowering paths.  An implication below the operator makes this unambiguously a
            // property-outcome composition, for which each operand publishes one Boolean result.
            return false;
        }
        const bool temporal = parts.lhsp->isMultiCycleSva() || parts.rhsp->isMultiCycleSva()
                              || parts.lhsp->exists([](const AstSExpr*) { return true; })
                              || parts.rhsp->exists([](const AstSExpr*) { return true; })
                              || parts.lhsp->exists([](const AstSGotoRep*) { return true; })
                              || parts.rhsp->exists([](const AstSGotoRep*) { return true; })
                              || parts.lhsp->exists([](const AstImplication*) { return true; })
                              || parts.rhsp->exists([](const AstImplication*) { return true; })
                              || hasNestedProperty;
        return temporal && isSingleOutcomePropertyOperand(parts.lhsp)
               && isSingleOutcomePropertyOperand(parts.rhsp);
    }

    static AstCDType* assertionRuntimeDType(FileLine* flp, const string& name) {
        for (AstNodeDType* dtypep = v3Global.rootp()->typeTablep()->typesp(); dtypep;
             dtypep = VN_CAST(dtypep->nextp(), NodeDType)) {
            AstCDType* const cDTypep = VN_CAST(dtypep, CDType);
            if (cDTypep && cDTypep->name() == name) return cDTypep;
        }
        AstCDType* const dtypep = new AstCDType{flp, name};
        v3Global.rootp()->typeTablep()->addTypesp(dtypep);
        return dtypep;
    }

    void invertPExprClauses(AstNode* nodep) {
        nodep->foreach([this](AstPExprClause* const clausep) {
            if (clausep->step()) return;
            // Negation changes truth but not whether the underlying evaluation attempt is
            // nonvacuous (IEEE 1800-2023 16.14.8(d)).  Keeping vacuity on failures matters
            // when a later outer `not` turns one into a successful outcome.
            AstPExprClause* const invertedp
                = new AstPExprClause{clausep->fileline(), !clausep->pass(), clausep->vacuous()};
            clausep->replaceWith(invertedp);
            pushDeletep(clausep);
        });
    }

    AstNode* lowerFixedPropertyBinary(AstNodeExpr* nodep, AstSenItem* semanticClockp,
                                      AstNode* const onCancelp = nullptr) {
        FileLine* const flp = nodep->fileline();
        PropertyBinaryParts parts{PropertyBinaryKind::IMPLIES, nullptr, nullptr};
        UASSERT_OBJ(propertyBinaryParts(nodep, parts), nodep,
                    "Property binary lowering reached an unmarked connective");

        AstNodeExpr* lhsp = parts.lhsp->unlinkFrBack();
        AstNodeExpr* rhsp = parts.rhsp->unlinkFrBack();
        if (AstLogOr* const orp = VN_CAST(nodep, LogOr)) {
            AstNodeExpr* const oldLhsp = orp->lhsp()->unlinkFrBack();
            VL_DO_DANGLING(pushDeletep(oldLhsp), oldLhsp);
        }
        VL_DO_DANGLING(pushDeletep(nodep), nodep);

        AstBegin* const resultp = new AstBegin{flp, "", nullptr, true};
        AstFork* const racep = new AstFork{flp, VJoinType::JOIN_ANY};
        racep->immediateStart(true);

        AstVar* const resolvedp = new AstVar{flp, VVarType::BLOCKTEMP, "__VpropertyBinaryResolved",
                                             m_modp->findBitDType()};
        AstVar* const cancelledp = new AstVar{
            flp, VVarType::BLOCKTEMP, "__VpropertyBinaryCancelled", m_modp->findBitDType()};
        AstVar* const leftDonep = new AstVar{flp, VVarType::BLOCKTEMP, "__VpropertyBinaryLeftDone",
                                             m_modp->findBitDType()};
        AstVar* const leftPassp = new AstVar{flp, VVarType::BLOCKTEMP, "__VpropertyBinaryLeftPass",
                                             m_modp->findBitDType()};
        AstVar* const rightDonep = new AstVar{
            flp, VVarType::BLOCKTEMP, "__VpropertyBinaryRightDone", m_modp->findBitDType()};
        AstVar* const rightPassp = new AstVar{
            flp, VVarType::BLOCKTEMP, "__VpropertyBinaryRightPass", m_modp->findBitDType()};
        for (AstVar* const varp :
             {resolvedp, cancelledp, leftDonep, leftPassp, rightDonep, rightPassp}) {
            varp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
            racep->addDeclsp(varp);
            racep->addStmtsp(new AstAssign{flp, new AstVarRef{flp, varp, VAccess::WRITE},
                                           new AstConst{flp, AstConst::BitFalse{}}});
        }

        const auto newCancelp = [&]() -> AstNode* {
            AstBegin* const beginp = new AstBegin{flp, "", nullptr, true};
            beginp->addStmtsp(new AstAssign{flp, new AstVarRef{flp, cancelledp, VAccess::WRITE},
                                            new AstConst{flp, AstConst::BitTrue{}}});
            beginp->addStmtsp(new AstAssign{flp, new AstVarRef{flp, resolvedp, VAccess::WRITE},
                                            new AstConst{flp, AstConst::BitTrue{}}});
            return beginp;
        };

        const auto publishp = [&](AstNodeExpr* passp) -> AstNode* {
            AstBegin* const beginp = new AstBegin{flp, "", nullptr, true};
            beginp->addStmtsp(new AstAssign{flp, new AstVarRef{flp, resolvedp, VAccess::WRITE},
                                            new AstConst{flp, AstConst::BitTrue{}}});
            beginp->addStmtsp(
                new AstIf{flp, passp, new AstPExprClause{flp}, new AstPExprClause{flp, false}});
            return beginp;
        };

        const auto rewriteBranch = [&](AstNode* loweredp, bool left) {
            std::vector<AstPExprClause*> clauses;
            loweredp->foreach([&](AstPExprClause* const clausep) {
                if (!clausep->step()) clauses.push_back(clausep);
            });
            for (AstPExprClause* const clausep : clauses) {
                VNRelinker relinker;
                clausep->unlinkFrBack(&relinker);
                AstBegin* const handlerp = new AstBegin{flp, "", nullptr, true};
                AstVar* const donep = left ? leftDonep : rightDonep;
                AstVar* const passp = left ? leftPassp : rightPassp;
                AstVar* const otherDonep = left ? rightDonep : leftDonep;
                AstVar* const otherPassp = left ? rightPassp : leftPassp;
                handlerp->addStmtsp(new AstAssign{flp, new AstVarRef{flp, donep, VAccess::WRITE},
                                                  new AstConst{flp, AstConst::BitTrue{}}});
                handlerp->addStmtsp(
                    new AstAssign{flp, new AstVarRef{flp, passp, VAccess::WRITE},
                                  new AstConst{flp, static_cast<uint32_t>(clausep->pass())}});

                AstNodeExpr* resolveCondp = nullptr;
                AstNodeExpr* resultPassp = nullptr;
                if (parts.kind == PropertyBinaryKind::IFF) {
                    resolveCondp = new AstVarRef{flp, otherDonep, VAccess::READ};
                    resultPassp = new AstEq{flp, new AstVarRef{flp, passp, VAccess::READ},
                                            new AstVarRef{flp, otherPassp, VAccess::READ}};
                } else {
                    const bool shortCircuit
                        = (parts.kind == PropertyBinaryKind::IMPLIES
                           && ((left && !clausep->pass()) || (!left && clausep->pass())))
                          || (parts.kind == PropertyBinaryKind::OR && clausep->pass())
                          || (parts.kind == PropertyBinaryKind::AND && !clausep->pass());
                    if (shortCircuit) {
                        resolveCondp = new AstConst{flp, AstConst::BitTrue{}};
                        resultPassp = new AstConst{
                            flp, static_cast<uint32_t>(parts.kind != PropertyBinaryKind::AND)};
                    } else {
                        resolveCondp = new AstVarRef{flp, otherDonep, VAccess::READ};
                        if (parts.kind == PropertyBinaryKind::IMPLIES) {
                            resultPassp = new AstLogOr{
                                flp,
                                new AstLogNot{flp, new AstVarRef{flp, leftPassp, VAccess::READ}},
                                new AstVarRef{flp, rightPassp, VAccess::READ}};
                        } else if (parts.kind == PropertyBinaryKind::OR) {
                            resultPassp
                                = new AstLogOr{flp, new AstVarRef{flp, leftPassp, VAccess::READ},
                                               new AstVarRef{flp, rightPassp, VAccess::READ}};
                        } else {
                            UASSERT_OBJ(parts.kind == PropertyBinaryKind::AND, nodep,
                                        "Unexpected property binary kind");
                            resultPassp
                                = new AstLogAnd{flp, new AstVarRef{flp, leftPassp, VAccess::READ},
                                                new AstVarRef{flp, rightPassp, VAccess::READ}};
                        }
                    }
                }
                handlerp->addStmtsp(new AstIf{
                    flp,
                    new AstLogAnd{flp,
                                  new AstLogNot{flp, new AstVarRef{flp, resolvedp, VAccess::READ}},
                                  resolveCondp},
                    publishp(resultPassp)});
                relinker.relink(handlerp);
                VL_DO_DANGLING(pushDeletep(clausep), clausep);
            }
        };

        const auto addBranch = [&](AstNodeExpr* operandp, bool left) {
            AstNode* loweredp = nullptr;
            {
                VL_RESTORER(m_underCover);
                m_underCover = false;
                bool negated = false;
                while (AstLogNot* const notp = VN_CAST(operandp, LogNot)) {
                    if (!notp->fromProperty()) break;
                    negated = !negated;
                    operandp = notp->lhsp()->unlinkFrBack();
                    VL_DO_DANGLING(pushDeletep(notp), notp);
                }
                PropertyBinaryParts nested{PropertyBinaryKind::IMPLIES, nullptr, nullptr};
                if (AstFuncRef* const refp = VN_CAST(operandp, FuncRef)) {
                    const AstProperty* const propp = VN_CAST(refp->taskp(), Property);
                    UASSERT_OBJ(nestedDisabledPropertyHasSingleOutcome(propp), refp,
                                "Unsupported property operand reached binary lowering");
                    loweredp = lowerNestedDisabledProperty(refp, new AstPExprClause{flp},
                                                           semanticClockp, newCancelp());
                } else if (propertyBinaryParts(operandp, nested)) {
                    loweredp = lowerFixedPropertyBinary(operandp, semanticClockp, newCancelp());
                } else if (AstExprStmt* const itemp = VN_CAST(operandp, ExprStmt)) {
                    UASSERT_OBJ(isSingleOutcomeFirstMatchOperand(itemp), itemp,
                                "Unsupported first_match reached property outcome lowering");
                    loweredp = lowerFirstMatchItems(itemp, new AstPExprClause{flp},
                                                    LinearRejectKind::FAIL);
                    UASSERT_OBJ(loweredp, itemp,
                                "Supported first_match property operand failed to lower");
                    VL_DO_DANGLING(pushDeletep(itemp), itemp);
                } else if (VN_IS(operandp, Implication)) {
                    loweredp = lowerLinearImplicationTree(operandp, new AstPExprClause{flp},
                                                          semanticClockp);
                } else {
                    loweredp = lowerFixedLinearSequence(operandp, new AstPExprClause{flp},
                                                        LinearRejectKind::FAIL, semanticClockp);
                }
                if (negated) invertPExprClauses(loweredp);
            }
            rewriteBranch(loweredp, left);
            AstBegin* const branchp = new AstBegin{flp, "", loweredp, true};
            branchp->addStmtsp(
                new AstWait{flp, new AstVarRef{flp, resolvedp, VAccess::READ}, nullptr});
            racep->addForksp(branchp);
        };
        addBranch(lhsp, true);
        addBranch(rhsp, false);
        resultp->addStmtsp(racep);
        resultp->addStmtsp(new AstDisableFork{flp});
        if (onCancelp) {
            resultp->addStmtsp(
                new AstIf{flp, new AstVarRef{flp, cancelledp, VAccess::READ}, onCancelp});
        }
        return resultp;
    }

    AstNode* lowerBoundedAlways(AstPropAlways* alwaysp, AstSenItem* semanticClockp,
                                const std::vector<AstVar*>& attemptLocals) {
        FileLine* const flp = alwaysp->fileline();
        const uint64_t lo = VN_AS(alwaysp->loBoundp(), Const)->toUQuad();
        const uint64_t hi = VN_AS(alwaysp->hiBoundp(), Const)->toUQuad();
        const uint64_t count = hi - lo + 1;
        AstNodeExpr* const operandTemplatep = alwaysp->propp()->unlinkFrBack();
        VL_DO_DANGLING(pushDeletep(alwaysp), alwaysp);

        if (isFiniteSequenceDisjunctionOutcomeOperand(operandTemplatep)) {
            const AstImplication* const implicationp = VN_CAST(operandTemplatep, Implication);
            const AstNodeExpr* const disjunctionp
                = implicationp ? implicationp->rhsp() : operandTemplatep;
            size_t pathCount = 0;
            if (!finiteSequenceDisjunctionExpansionCount(
                    disjunctionp, static_cast<size_t>(v3Global.opt.assertUnrollLimit()),
                    pathCount)) {
                operandTemplatep->v3warn(
                    E_UNSUPPORTED,
                    "Unsupported: bounded always sequence 'or' endpoint expansion exceeds "
                    "--assert-unroll-limit");
                VL_DO_DANGLING(pushDeletep(operandTemplatep), operandTemplatep);
                return new AstPExprClause{flp, false};
            }
        }
        if (const AstSAnd* const andp = finiteBoundedAlwaysAndOperand(operandTemplatep)) {
            const int limit = v3Global.opt.assertUnrollLimit();
            if (limit >= 0 && finiteAndExpansionCount(andp) > static_cast<uint64_t>(limit)) {
                andp->v3warn(
                    E_UNSUPPORTED,
                    "Unsupported: bounded always sequence 'and' endpoint expansion exceeds "
                    "--assert-unroll-limit");
                VL_DO_DANGLING(pushDeletep(operandTemplatep), operandTemplatep);
                return new AstPExprClause{flp, false};
            }
        }
        if (const AstSIntersect* const intersectp
            = finiteBoundedAlwaysIntersectOperand(operandTemplatep)) {
            const int limit = v3Global.opt.assertUnrollLimit();
            if (limit >= 0
                && finiteIntersectExpansionCount(intersectp) > static_cast<uint64_t>(limit)) {
                intersectp->v3warn(
                    E_UNSUPPORTED,
                    "Unsupported: bounded always intersect endpoint expansion exceeds "
                    "--assert-unroll-limit");
                VL_DO_DANGLING(pushDeletep(operandTemplatep), operandTemplatep);
                return new AstPExprClause{flp, false};
            }
        }
        if (const AstSWithin* const withinp = finiteBoundedAlwaysWithinOperand(operandTemplatep)) {
            const int limit = v3Global.opt.assertUnrollLimit();
            if (limit >= 0
                && finiteWithinExpansionCount(withinp, static_cast<uint64_t>(limit))
                       > static_cast<uint64_t>(limit)) {
                withinp->v3warn(E_UNSUPPORTED,
                                "Unsupported: bounded always within endpoint expansion exceeds "
                                "--assert-unroll-limit");
                VL_DO_DANGLING(pushDeletep(operandTemplatep), operandTemplatep);
                return new AstPExprClause{flp, false};
            }
        }

        AstBegin* const resultp = new AstBegin{flp, "", nullptr, true};
        AstFork* const racep = new AstFork{flp, VJoinType::JOIN_ANY};
        racep->immediateStart(true);
        AstVar* const resolvedp
            = new AstVar{flp, VVarType::BLOCKTEMP, "__ValwaysResolved", m_modp->findBitDType()};
        AstVar* const remainingp = new AstVar{flp, VVarType::BLOCKTEMP, "__ValwaysRemaining",
                                              m_modp->findUInt32DType()};
        AstVar* const nonvacuousp
            = new AstVar{flp, VVarType::BLOCKTEMP, "__ValwaysNonvacuous", m_modp->findBitDType()};
        for (AstVar* const varp : {resolvedp, remainingp, nonvacuousp}) {
            varp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
            racep->addDeclsp(varp);
        }
        racep->addStmtsp(new AstAssign{flp, new AstVarRef{flp, resolvedp, VAccess::WRITE},
                                       new AstConst{flp, AstConst::BitFalse{}}});
        racep->addStmtsp(new AstAssign{flp, new AstVarRef{flp, remainingp, VAccess::WRITE},
                                       new AstConst{flp, static_cast<uint32_t>(count)}});
        racep->addStmtsp(new AstAssign{flp, new AstVarRef{flp, nonvacuousp, VAccess::WRITE},
                                       new AstConst{flp, AstConst::BitFalse{}}});
        for (uint64_t offset = lo; offset <= hi; ++offset) {
            AstBegin* const branchp = new AstBegin{flp, "", nullptr, true};
            for (uint64_t tick = 0; tick < offset; ++tick) {
                branchp->addStmtsp(
                    makeMulticlockWait(flp, semanticClockp, /*allowCurrentTick=*/false, nullptr));
            }

            AstNodeExpr* operandp = operandTemplatep->cloneTreePure(false);
            bool negated = false;
            while (AstLogNot* const notp = VN_CAST(operandp, LogNot)) {
                if (!notp->fromProperty()) break;
                negated = !negated;
                operandp = notp->lhsp()->unlinkFrBack();
                VL_DO_DANGLING(pushDeletep(notp), notp);
            }
            AstNode* loweredp = nullptr;
            {
                VL_RESTORER(m_underCover);
                m_underCover = false;
                if (isLivenessPropertyOperand(operandp)) {
                    bool ignoredEosPass = false;
                    loweredp
                        = lowerLivenessPropertyOperand(operandp, ignoredEosPass, semanticClockp);
                } else if (isFiniteSequenceDisjunctionOutcomeOperand(operandp)) {
                    loweredp = lowerMaterializedSequenceDisjunction(operandp, attemptLocals,
                                                                    semanticClockp);
                } else if (finiteBoundedAlwaysAndOperand(operandp)) {
                    loweredp
                        = lowerFiniteAndProperty(operandp, /*allEndpoints=*/false, attemptLocals);
                } else if (finiteBoundedAlwaysIntersectOperand(operandp)) {
                    loweredp = lowerFiniteIntersectProperty(operandp, /*allEndpoints=*/false,
                                                            attemptLocals);
                } else if (finiteBoundedAlwaysWithinOperand(operandp)) {
                    loweredp = lowerFiniteWithinProperty(operandp, /*allEndpoints=*/false,
                                                         attemptLocals);
                } else if (isLinearPropertyDisjunction(operandp)) {
                    loweredp = lowerLinearPropertyDisjunction(operandp, attemptLocals, nullptr,
                                                              semanticClockp);
                } else if (isFiniteMaterializedSequenceOutcomeOperand(operandp)) {
                    loweredp = lowerMaterializedSequenceProperty(operandp, attemptLocals);
                } else if (VN_IS(operandp, Implication)) {
                    loweredp = lowerLinearImplicationTree(operandp, new AstPExprClause{flp},
                                                          semanticClockp);
                } else {
                    loweredp = lowerFixedLinearSequence(operandp, new AstPExprClause{flp},
                                                        LinearRejectKind::FAIL, semanticClockp);
                }
            }
            if (negated) invertPExprClauses(loweredp);

            std::vector<AstPExprClause*> clauses;
            loweredp->foreach([&](AstPExprClause* const clausep) {
                if (!clausep->step()) clauses.push_back(clausep);
            });
            for (AstPExprClause* const clausep : clauses) {
                VNRelinker relinker;
                clausep->unlinkFrBack(&relinker);
                AstBegin* const handlerp = new AstBegin{flp, "", nullptr, true};
                AstBegin* const unresolvedp = new AstBegin{flp, "", nullptr, true};
                if (!clausep->pass()) {
                    unresolvedp->addStmtsp(
                        new AstAssign{flp, new AstVarRef{flp, resolvedp, VAccess::WRITE},
                                      new AstConst{flp, AstConst::BitTrue{}}});
                    unresolvedp->addStmtsp(new AstPExprClause{flp, false});
                } else {
                    if (!clausep->vacuous()) {
                        unresolvedp->addStmtsp(
                            new AstAssign{flp, new AstVarRef{flp, nonvacuousp, VAccess::WRITE},
                                          new AstConst{flp, AstConst::BitTrue{}}});
                    }
                    unresolvedp->addStmtsp(new AstAssign{
                        flp, new AstVarRef{flp, remainingp, VAccess::WRITE},
                        new AstSub{flp, new AstVarRef{flp, remainingp, VAccess::READ},
                                   new AstConst{flp, 1U}}});
                    AstBegin* const completep = new AstBegin{flp, "", nullptr, true};
                    completep->addStmtsp(
                        new AstAssign{flp, new AstVarRef{flp, resolvedp, VAccess::WRITE},
                                      new AstConst{flp, AstConst::BitTrue{}}});
                    completep->addStmtsp(
                        new AstIf{flp, new AstVarRef{flp, nonvacuousp, VAccess::READ},
                                  new AstPExprClause{flp}, new AstPExprClause{flp, true, true}});
                    unresolvedp->addStmtsp(
                        new AstIf{flp,
                                  new AstEq{flp, new AstVarRef{flp, remainingp, VAccess::READ},
                                            new AstConst{flp, 0U}},
                                  completep});
                }
                handlerp->addStmtsp(new AstIf{
                    flp, new AstLogNot{flp, new AstVarRef{flp, resolvedp, VAccess::READ}},
                    unresolvedp});
                relinker.relink(handlerp);
                VL_DO_DANGLING(pushDeletep(clausep), clausep);
            }
            branchp->addStmtsp(loweredp);
            branchp->addStmtsp(
                new AstWait{flp, new AstVarRef{flp, resolvedp, VAccess::READ}, nullptr});
            racep->addForksp(branchp);
            if (offset == hi) break;
        }
        VL_DO_DANGLING(pushDeletep(operandTemplatep), operandTemplatep);
        resultp->addStmtsp(racep);
        resultp->addStmtsp(new AstDisableFork{flp});
        return resultp;
    }

    AstNode* lowerBooleanBoundedAlways(AstPropAlways* alwaysp, AstSenItem* semanticClockp) {
        FileLine* const flp = alwaysp->fileline();
        const uint64_t lo = VN_AS(alwaysp->loBoundp(), Const)->toUQuad();
        const uint64_t hi = VN_AS(alwaysp->hiBoundp(), Const)->toUQuad();
        AstNodeExpr* const operandTemplatep = alwaysp->propp()->unlinkFrBack();
        VL_DO_DANGLING(pushDeletep(alwaysp), alwaysp);

        AstBegin* const bodyp = new AstBegin{flp, "", nullptr, true};
        AstVar* const donep
            = new AstVar{flp, VVarType::BLOCKTEMP, "__ValwaysDone", m_modp->findBitDType()};
        donep->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
        bodyp->addDeclsp(donep);
        bodyp->addStmtsp(new AstAssign{flp, new AstVarRef{flp, donep, VAccess::WRITE},
                                       new AstConst{flp, AstConst::BitFalse{}}});

        for (uint64_t tick = 0; tick < lo; ++tick) {
            bodyp->addStmtsp(
                makeMulticlockWait(flp, semanticClockp, /*allowCurrentTick=*/false, nullptr));
        }
        for (uint64_t offset = lo; offset <= hi; ++offset) {
            AstBegin* const rejectp = new AstBegin{flp, "", nullptr, true};
            rejectp->addStmtsp(new AstAssign{flp, new AstVarRef{flp, donep, VAccess::WRITE},
                                             new AstConst{flp, AstConst::BitTrue{}}});
            if (AstNode* const actionp = newLinearReject(
                    flp, m_underCover ? LinearRejectKind::NONE : LinearRejectKind::FAIL)) {
                rejectp->addStmtsp(actionp);
            }
            AstNodeExpr* const sampledOperandp = new AstSampled{
                flp, operandTemplatep->cloneTreePure(false), operandTemplatep->dtypep(), true};
            bodyp->addStmtsp(
                new AstIf{flp, new AstLogNot{flp, new AstVarRef{flp, donep, VAccess::READ}},
                          new AstIf{flp, new AstLogNot{flp, sampledOperandp}, rejectp}});
            if (offset != hi) {
                bodyp->addStmtsp(new AstIf{
                    flp, new AstLogNot{flp, new AstVarRef{flp, donep, VAccess::READ}},
                    makeMulticlockWait(flp, semanticClockp, /*allowCurrentTick=*/false, nullptr)});
            }
            if (offset == hi) break;
        }
        bodyp->addStmtsp(new AstIf{flp,
                                   new AstLogNot{flp, new AstVarRef{flp, donep, VAccess::READ}},
                                   new AstPExprClause{flp}});
        VL_DO_DANGLING(pushDeletep(operandTemplatep), operandTemplatep);
        return bodyp;
    }

    AstNode* lowerBoundedAlwaysConsequent(AstImplication* implp, AstSenItem* semanticClockp,
                                          const std::vector<AstVar*>& attemptLocals) {
        FileLine* const flp = implp->fileline();
        AstNodeExpr* const antecedentp = implp->lhsp()->unlinkFrBack();
        AstPropAlways* const alwaysp = VN_AS(implp->rhsp()->unlinkFrBack(), PropAlways);
        AstNode* continuationp = isImmediatePropertyOutcomeOperand(alwaysp->propp())
                                     ? lowerBooleanBoundedAlways(alwaysp, semanticClockp)
                                     : lowerBoundedAlways(alwaysp, semanticClockp, attemptLocals);
        if (!implp->isOverlapped()) {
            UASSERT_OBJ(semanticClockp, implp, "Bounded always implication has no semantic clock");
            continuationp = makeMulticlockWait(flp, semanticClockp,
                                               /*allowCurrentTick=*/false, continuationp);
        }
        const LinearRejectKind rejectKind
            = m_underCover ? LinearRejectKind::NONE : LinearRejectKind::VACUOUS;
        AstNode* const resultp
            = lowerFixedLinearSequence(antecedentp, continuationp, rejectKind, semanticClockp);
        VL_DO_DANGLING(pushDeletep(implp), implp);
        return resultp;
    }

    AstNode* lowerNexttimeOperand(AstPropNexttime* nextp, AstSenItem* semanticClockp) {
        FileLine* const flp = nextp->fileline();
        const uint64_t ticks = VN_AS(nextp->ticksp(), Const)->toUQuad();
        AstNodeExpr* const operandp = nextp->propp()->unlinkFrBack();

        AstNode* const outcomep = newLinearResult(
            flp, new AstSampled{flp, operandp, operandp->dtypep(), true}, new AstPExprClause{flp},
            newLinearReject(flp, m_underCover ? LinearRejectKind::NONE : LinearRejectKind::FAIL));
        UASSERT_OBJ(!ticks || semanticClockp, nextp, "nexttime property has no semantic clock");
        AstNode* continuationp = outcomep;
        if (ticks) {
            // Keep the generated AST constant-size even for a large legal nexttime count.  The
            // counter belongs to the automatic root-attempt frame, so overlapping antecedents
            // retain independent progress as well as independent match-item payload.
            AstBegin* const waitp = new AstBegin{flp, "", nullptr, true};
            AstVar* const remainingp = new AstVar{flp, VVarType::BLOCKTEMP, "__VnexttimeRemaining",
                                                  m_modp->findUInt64DType()};
            remainingp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
            waitp->addDeclsp(remainingp);
            waitp->addStmtsp(new AstAssign{flp, new AstVarRef{flp, remainingp, VAccess::WRITE},
                                           new AstConst{flp, AstConst::Unsized64{}, ticks}});
            AstLoop* const loopp = new AstLoop{flp};
            // Unrolling a loop containing an event control can move the counter out of the
            // automatic attempt frame, and would reintroduce both code-size and overlap bugs.
            loopp->unroll(VOptionBool::OPT_FALSE);
            loopp->addStmtsp(
                new AstLoopTest{flp, loopp,
                                new AstNeq{flp, new AstVarRef{flp, remainingp, VAccess::READ},
                                           new AstConst{flp, AstConst::Unsized64{}, 0ULL}}});
            loopp->addStmtsp(
                makeMulticlockWait(flp, semanticClockp, /*allowCurrentTick=*/false, nullptr));
            loopp->addStmtsp(
                new AstAssign{flp, new AstVarRef{flp, remainingp, VAccess::WRITE},
                              new AstSub{flp, new AstVarRef{flp, remainingp, VAccess::READ},
                                         new AstConst{flp, AstConst::Unsized64{}, 1ULL}}});
            waitp->addStmtsp(loopp);
            waitp->addStmtsp(outcomep);
            continuationp = waitp;
        }
        VL_DO_DANGLING(pushDeletep(nextp), nextp);
        return continuationp;
    }

    AstNode* lowerNexttimeConsequent(AstImplication* implp, AstSenItem* semanticClockp) {
        FileLine* const flp = implp->fileline();
        AstNodeExpr* const antecedentp = implp->lhsp()->unlinkFrBack();
        AstPropNexttime* const nextp = VN_AS(implp->rhsp()->unlinkFrBack(), PropNexttime);
        AstNode* continuationp = lowerNexttimeOperand(nextp, semanticClockp);
        if (!implp->isOverlapped()) {
            UASSERT_OBJ(semanticClockp, implp, "nexttime implication has no semantic clock");
            continuationp = makeMulticlockWait(flp, semanticClockp,
                                               /*allowCurrentTick=*/false, continuationp);
        }
        const LinearRejectKind rejectKind
            = m_underCover ? LinearRejectKind::NONE : LinearRejectKind::VACUOUS;
        AstNode* const resultp
            = lowerFixedLinearSequence(antecedentp, continuationp, rejectKind, semanticClockp);
        VL_DO_DANGLING(pushDeletep(implp), implp);
        return resultp;
    }

    AstNode* lowerLivenessPropertyOperand(AstNodeExpr* operandp, bool& eosPass,
                                          AstSenItem* semanticClockp) {
        FileLine* const flp = operandp->fileline();
        bool negated = false;
        while (AstLogNot* const notp = VN_CAST(operandp, LogNot)) {
            if (!notp->fromProperty()) break;
            negated = !negated;
            operandp = notp->lhsp()->unlinkFrBack();
            VL_DO_DANGLING(pushDeletep(notp), notp);
        }

        AstNode* loweredp = nullptr;
        if (isImmediatePropertyOutcomeOperand(operandp)) {
            eosPass = false;
            loweredp = new AstIf{flp, operandp, new AstPExprClause{flp},
                                 new AstPExprClause{flp, false}};
        } else if (AstPropNexttime* const nextp = VN_CAST(operandp, PropNexttime)) {
            eosPass = !nextp->isStrong();
            loweredp = lowerNexttimeOperand(nextp, semanticClockp);
        } else {
            if (const AstSEventually* const eventuallyp = VN_CAST(operandp, SEventually)) {
                eosPass = !eventuallyp->isStrong();
            } else {
                const AstUntil* const untilp = VN_AS(operandp, Until);
                eosPass = !untilp->isStrong();
            }

            // Existing top-level liveness lowering already implements the sampled search,
            // cancellation, and ordinary endpoint outcomes. Give the detached operand a
            // temporary expression parent, lower it there, then move only its process body into
            // the enclosing binary attempt. Its standalone finalizer is replaced by the parent
            // record finalizer below so EOS consumes the two operand roles together.
            AstLogNot* const holderp = new AstLogNot{flp, operandp};
            {
                VL_RESTORER(m_pexprp);
                m_pexprp = nullptr;
                iterate(holderp->lhsp());
            }
            AstPExpr* const pexprp = VN_CAST(holderp->lhsp(), PExpr);
            UASSERT_OBJ(pexprp, holderp, "Liveness property operand did not lower to PExpr");
            pexprp->unlinkFrBack();
            loweredp = pexprp->bodyp()->unlinkFrBack();
            if (AstNodeStmt* const finalp = pexprp->finalp()) {
                VL_DO_DANGLING(pushDeletep(finalp->unlinkFrBack()), finalp);
            }
            VL_DO_DANGLING(pushDeletep(pexprp), pexprp);
            VL_DO_DANGLING(pushDeletep(holderp), holderp);
        }
        if (negated) {
            invertPExprClauses(loweredp);
            eosPass = !eosPass;
        }
        return loweredp;
    }

    static AstNodeStmt* newLivenessPropertyBinaryFinal(FileLine* flp, AstVar* statep) {
        AstCDType* const countsDTypep = assertionRuntimeDType(flp, "VlAssertionBinaryCounts");
        AstVar* const countsp
            = new AstVar{flp, VVarType::BLOCKTEMP, "__VpropertyBinaryCounts", countsDTypep};
        countsp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
        AstVar* const remainingp = new AstVar{
            flp, VVarType::BLOCKTEMP, "__VpropertyBinaryRemaining", statep->findUInt64DType()};
        remainingp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);

        AstCExpr* const finalizep = new AstCExpr{flp};
        finalizep->add("vlSymsp->_vm_contextp__->assertionBinaryFinalize(&");
        finalizep->add(new AstVarRef{flp, statep, VAccess::READ});
        finalizep->add(")");
        finalizep->dtypep(countsDTypep);

        AstBegin* const finalp = new AstBegin{flp, "", nullptr, true};
        finalp->addDeclsp(countsp);
        finalp->addDeclsp(remainingp);
        finalp->addStmtsp(
            new AstAssign{flp, new AstVarRef{flp, countsp, VAccess::WRITE}, finalizep});
        const auto addOutcomes = [&](const char* memberp, bool pass) {
            AstCExpr* const countp = new AstCExpr{flp, AstCExpr::Pure{}};
            countp->add(new AstVarRef{flp, countsp, VAccess::READ});
            countp->add(memberp);
            countp->dtypep(statep->findUInt64DType());
            finalp->addStmtsp(
                new AstAssign{flp, new AstVarRef{flp, remainingp, VAccess::WRITE}, countp});
            AstLoop* const loopp = new AstLoop{flp};
            loopp->addStmtsp(
                new AstLoopTest{flp, loopp,
                                new AstNeq{flp, new AstVarRef{flp, remainingp, VAccess::READ},
                                           new AstConst{flp, 0U}}});
            loopp->addStmtsp(new AstPExprClause{flp, AstPExprClause::RecordedOutcome{}, pass});
            loopp->addStmtsp(
                new AstAssign{flp, new AstVarRef{flp, remainingp, VAccess::WRITE},
                              new AstSub{flp, new AstVarRef{flp, remainingp, VAccess::READ},
                                         new AstConst{flp, 1U}}});
            finalp->addStmtsp(loopp);
        };
        addOutcomes(".m_pass", true);
        addOutcomes(".m_fail", false);
        return finalp;
    }

    AstPExpr* lowerLivenessPropertyBinary(AstNodeExpr* nodep, AstNodeCoverOrAssert* assertionp,
                                          AstSenItem* semanticClockp) {
        FileLine* const flp = nodep->fileline();
        AstNodeDType* const dtypep = nodep->dtypep();
        UASSERT_OBJ(assertionp->assertStateVarp(), assertionp,
                    "Liveness binary assertion has no runtime state");
        AstCDType* const attemptDTypep = assertionRuntimeDType(flp, "VlAssertionBinaryAttemptRef");
        AstVar* const resolvedp = new AstVar{flp, VVarType::BLOCKTEMP, "__VpropertyBinaryResolved",
                                             m_modp->findBitDType()};
        resolvedp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);

        AstBegin* const bodyp = new AstBegin{flp, "", nullptr, true};
        AstFork* const racep = new AstFork{flp, VJoinType::JOIN_ANY};
        racep->immediateStart(true);
        racep->addDeclsp(resolvedp);
        racep->addStmtsp(new AstAssign{flp, new AstVarRef{flp, resolvedp, VAccess::WRITE},
                                       new AstConst{flp, AstConst::BitFalse{}}});

        struct Leaf final {
            AstNode* loweredp;
            AstVar* nodeIdp;
            bool left;
        };
        std::vector<Leaf> leaves;
        AstVar* rootAttemptp = nullptr;
        const auto kindName = [](PropertyBinaryKind kind) {
            switch (kind) {
            case PropertyBinaryKind::IMPLIES: return "IMPLIES";
            case PropertyBinaryKind::IFF: return "IFF";
            case PropertyBinaryKind::AND: return "AND";
            case PropertyBinaryKind::OR: return "OR";
            }
            return "";  // LCOV_EXCL_LINE
        };
        const auto eosPass = [&](const auto& self, const AstNodeExpr* operandp) -> bool {
            bool negated = false;
            operandp = stripPropertyNots(operandp, negated);
            bool result = false;
            if (const AstSEventually* const eventuallyp = VN_CAST(operandp, SEventually)) {
                result = !eventuallyp->isStrong();
            } else if (const AstUntil* const untilp = VN_CAST(operandp, Until)) {
                result = !untilp->isStrong();
            } else if (const AstPropNexttime* const nextp = VN_CAST(operandp, PropNexttime)) {
                result = !nextp->isStrong();
            } else {
                PropertyBinaryParts parts{PropertyBinaryKind::IMPLIES, nullptr, nullptr};
                if (propertyBinaryParts(const_cast<AstNodeExpr*>(operandp), parts)) {
                    const bool left = self(self, parts.lhsp);
                    const bool right = self(self, parts.rhsp);
                    switch (parts.kind) {
                    case PropertyBinaryKind::IMPLIES: result = !left || right; break;
                    case PropertyBinaryKind::IFF: result = left == right; break;
                    case PropertyBinaryKind::AND: result = left && right; break;
                    case PropertyBinaryKind::OR: result = left || right; break;
                    }
                }
            }
            return negated ? !result : result;
        };
        const auto addTree = [&](const auto& self, AstNodeExpr* treep, AstVar* parentIdp,
                                 bool parentLeft, bool root) -> AstVar* {
            bool inverted = false;
            while (AstLogNot* const notp = VN_CAST(treep, LogNot)) {
                if (!notp->fromProperty()) break;
                inverted = !inverted;
                treep = notp->lhsp()->unlinkFrBack();
                VL_DO_DANGLING(pushDeletep(notp), notp);
            }
            PropertyBinaryParts parts{PropertyBinaryKind::IMPLIES, nullptr, nullptr};
            UASSERT_OBJ(propertyBinaryParts(treep, parts), treep,
                        "Liveness tree lowering reached a non-binary node");
            const bool leftEosPass = eosPass(eosPass, parts.lhsp);
            const bool rightEosPass = eosPass(eosPass, parts.rhsp);
            AstNodeExpr* const lhsp = parts.lhsp->unlinkFrBack();
            AstNodeExpr* const rhsp = parts.rhsp->unlinkFrBack();
            if (AstLogOr* const orp = VN_CAST(treep, LogOr)) {
                AstNodeExpr* const oldLhsp = orp->lhsp()->unlinkFrBack();
                VL_DO_DANGLING(pushDeletep(oldLhsp), oldLhsp);
            }
            VL_DO_DANGLING(pushDeletep(treep), treep);

            AstVar* const nodeIdp
                = root ? nullptr
                       : new AstVar{flp, VVarType::BLOCKTEMP, m_binaryNames.get("__node"),
                                    m_modp->findUInt32DType()};
            AstVar* const valuep = root ? new AstVar{flp, VVarType::BLOCKTEMP,
                                                     m_binaryNames.get("__attempt"), attemptDTypep}
                                        : nodeIdp;
            valuep->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
            racep->addDeclsp(valuep);
            AstCExpr* const startp = new AstCExpr{flp};
            if (root) {
                UASSERT_OBJ(!inverted, assertionp,
                            "Top-level liveness property negation was not normalized");
                startp->add("vlSymsp->_vm_contextp__->assertionBinaryStart(&");
                startp->add(new AstVarRef{flp, assertionp->assertStateVarp(), VAccess::READ});
                startp->add(", vlProcess, VlAssertionBinaryKind::");
            } else {
                startp->add("vlSymsp->_vm_contextp__->assertionBinaryChild(");
                startp->add(new AstVarRef{flp, rootAttemptp, VAccess::READ});
                if (parentIdp) {
                    startp->add(", ");
                    startp->add(new AstVarRef{flp, parentIdp, VAccess::READ});
                } else {
                    startp->add(", 0");
                }
                startp->add(parentLeft ? ", true, VlAssertionBinaryKind::"
                                       : ", false, VlAssertionBinaryKind::");
            }
            startp->add(kindName(parts.kind));
            startp->add(leftEosPass ? ", true" : ", false");
            startp->add(rightEosPass ? ", true" : ", false");
            if (!root) startp->add(inverted ? ", true" : ", false");
            startp->add(")");
            startp->dtypep(root ? attemptDTypep : m_modp->findUInt32DType());
            racep->addStmtsp(
                new AstAssign{flp, new AstVarRef{flp, valuep, VAccess::WRITE}, startp});
            if (root) rootAttemptp = valuep;

            const auto addOperand = [&](AstNodeExpr* operandp, bool left) {
                bool ignoredNegated = false;
                const AstNodeExpr* const barep = stripPropertyNots(operandp, ignoredNegated);
                PropertyBinaryParts nested{PropertyBinaryKind::IMPLIES, nullptr, nullptr};
                if (propertyBinaryParts(const_cast<AstNodeExpr*>(barep), nested)) {
                    self(self, operandp, nodeIdp, left, false);
                } else {
                    bool ignoredEosPass = false;
                    leaves.push_back(Leaf{
                        lowerLivenessPropertyOperand(operandp, ignoredEosPass, semanticClockp),
                        nodeIdp, left});
                }
            };
            addOperand(lhsp, true);
            addOperand(rhsp, false);
            return nodeIdp;
        };
        addTree(addTree, nodep, nullptr, false, true);

        const auto addBranch = [&](const Leaf& leaf) {
            AstNode* const loweredp = leaf.loweredp;
            std::vector<AstPExprClause*> clauses;
            loweredp->foreach([&](AstPExprClause* const clausep) {
                if (!clausep->step()) clauses.push_back(clausep);
            });
            for (AstPExprClause* const clausep : clauses) {
                VNRelinker relinker;
                clausep->unlinkFrBack(&relinker);
                AstVar* const statusp
                    = new AstVar{flp, VVarType::BLOCKTEMP, "__VpropertyBinaryStatus",
                                 m_modp->findUInt32DType()};
                statusp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
                AstCExpr* const outcomep = new AstCExpr{flp};
                outcomep->add("vlSymsp->_vm_contextp__->assertionBinaryOutcome(");
                outcomep->add(new AstVarRef{flp, rootAttemptp, VAccess::READ});
                if (leaf.nodeIdp) {
                    outcomep->add(", ");
                    outcomep->add(new AstVarRef{flp, leaf.nodeIdp, VAccess::READ});
                } else {
                    outcomep->add(", 0");
                }
                outcomep->add(leaf.left ? ", true" : ", false");
                outcomep->add(clausep->pass() ? ", true)" : ", false)");
                outcomep->dtypeSetUInt32();

                AstBegin* const handlerp = new AstBegin{flp, "", nullptr, true};
                handlerp->addDeclsp(statusp);
                handlerp->addStmtsp(
                    new AstAssign{flp, new AstVarRef{flp, statusp, VAccess::WRITE}, outcomep});
                AstBegin* const publishp = new AstBegin{flp, "", nullptr, true};
                publishp->addStmtsp(new AstAssign{flp,
                                                  new AstVarRef{flp, resolvedp, VAccess::WRITE},
                                                  new AstConst{flp, AstConst::BitTrue{}}});
                publishp->addStmtsp(
                    new AstIf{flp,
                              new AstEq{flp, new AstVarRef{flp, statusp, VAccess::READ},
                                        new AstConst{flp, 1U}},
                              new AstPExprClause{flp}, new AstPExprClause{flp, false}});
                handlerp->addStmtsp(
                    new AstIf{flp,
                              new AstNeq{flp, new AstVarRef{flp, statusp, VAccess::READ},
                                         new AstConst{flp, 0U}},
                              publishp});
                relinker.relink(handlerp);
                VL_DO_DANGLING(pushDeletep(clausep), clausep);
            }
            AstBegin* const branchp = new AstBegin{flp, "", loweredp, true};
            branchp->addStmtsp(
                new AstWait{flp, new AstVarRef{flp, resolvedp, VAccess::READ}, nullptr});
            racep->addForksp(branchp);
        };
        for (const Leaf& leaf : leaves) addBranch(leaf);
        bodyp->addStmtsp(racep);
        bodyp->addStmtsp(new AstDisableFork{flp});

        AstPExpr* const pexprp = new AstPExpr{
            flp, bodyp, newLivenessPropertyBinaryFinal(flp, assertionp->assertStateVarp()),
            dtypep};
        // Eventually and until use explicit event waits. The outer attempt must terminate those
        // loops on disable iff before the process registry can publish an EOS outcome.
        pexprp->user3(true);
        pexprp->user4(true);
        return pexprp;
    }

    AstPExpr* lowerLivenessPropertyBinaryConsequent(AstImplication* implp,
                                                    AstNodeCoverOrAssert* assertionp,
                                                    AstSenItem* semanticClockp) {
        FileLine* const flp = implp->fileline();
        AstNodeExpr* const antecedentp = implp->lhsp()->unlinkFrBack();
        AstNodeExpr* propertyp = implp->rhsp()->unlinkFrBack();
        bool negated = false;
        while (AstLogNot* const notp = VN_CAST(propertyp, LogNot)) {
            if (!notp->fromProperty()) break;
            negated = !negated;
            propertyp = notp->lhsp()->unlinkFrBack();
            VL_DO_DANGLING(pushDeletep(notp), notp);
        }
        AstPExpr* const pexprp
            = lowerLivenessPropertyBinary(propertyp, assertionp, semanticClockp);
        if (negated) invertPExprClauses(pexprp);

        AstNode* continuationp = pexprp->bodyp()->unlinkFrBack();
        if (!implp->isOverlapped()) {
            UASSERT_OBJ(semanticClockp, implp,
                        "Property binary implication has no semantic clock");
            continuationp = makeMulticlockWait(flp, semanticClockp,
                                               /*allowCurrentTick=*/false, continuationp);
        }
        const LinearRejectKind rejectKind
            = m_underCover ? LinearRejectKind::NONE : LinearRejectKind::VACUOUS;
        AstBegin* const bodyp = new AstBegin{flp, "", nullptr, true};
        bodyp->addStmtsp(
            lowerFixedLinearSequence(antecedentp, continuationp, rejectKind, semanticClockp));
        pexprp->bodyp(bodyp);
        VL_DO_DANGLING(pushDeletep(implp), implp);
        return pexprp;
    }

    static bool isFiniteEarliestSequence(const AstNodeExpr* nodep) {
        if (const AstExprStmt* const exprStmtp = VN_CAST(nodep, ExprStmt)) {
            nodep = exprStmtp->resultp();
        }
        if (const AstSFirstMatch* const firstp = VN_CAST(nodep, SFirstMatch)) {
            nodep = firstp->lhsp();
        }
        const AstSExpr* const sexprp = VN_CAST(nodep, SExpr);
        const AstDelay* const delayp = sexprp ? VN_CAST(sexprp->delayp(), Delay) : nullptr;
        return delayp && delayp->isCycleDelay() && !delayp->isUnbounded()
               && VN_IS(delayp->lhsp(), Const)
               && (!delayp->isRangeDelay() || VN_IS(delayp->rhsp(), Const))
               && (!sexprp->preExprp() || !sexprp->preExprp()->isMultiCycleSva())
               && !sexprp->exprp()->isMultiCycleSva();
    }

    static bool hasNestedLinearImplication(const AstNodeExpr* nodep) {
        const AstImplication* const implp = VN_CAST(nodep, Implication);
        return implp && VN_IS(implp->rhsp(), Implication) && isLinearImplicationTree(implp);
    }

    static bool isProcessDynamicLinearImplicationSpec(const AstPropSpec* specp) {
        const AstNodeExpr* const exprp = specp ? VN_CAST(specp->propp(), NodeExpr) : nullptr;
        return VN_IS(exprp, Implication)
               && (isLinearImplicationTree(exprp) || isNestedPropertyImplicationTree(exprp));
    }

    static bool isProcessFixedConjunctionSpec(const AstPropSpec* specp) {
        const AstNodeExpr* const exprp = specp ? VN_CAST(specp->propp(), NodeExpr) : nullptr;
        return exprp && isLinearImplicationTree(exprp) && exprp->exists([](const AstSAnd* andp) {
            return !andp->propertyControl()
                   && canConjoinFixedSequences(andp->lhsp(), andp->rhsp());
        });
    }

    static bool isLinearPropertyConjunction(const AstNodeExpr* nodep) {
        // AstSAnd also represents sequence conjunction.  Direct implication operands make this
        // unambiguously a property conjunction.  Accept an arbitrarily nested conjunction tree
        // of those operands.  Start with single-cycle antecedents and fixed linear consequents;
        // ranged/multi-endpoint and payload variants require the general endpoint producer.
        const auto isOperand = [](const auto& self, const AstNodeExpr* operandp) -> bool {
            if (const AstSAnd* const andp = VN_CAST(operandp, SAnd)) {
                return !andp->propertyControl() && self(self, andp->lhsp())
                       && self(self, andp->rhsp());
            }
            const AstImplication* const implp = VN_CAST(operandp, Implication);
            return implp && !implp->isFollowedBy() && !implp->lhsp()->isMultiCycleSva()
                   && !implp->lhsp()->exists([](const AstExprStmt*) { return true; })
                   && !implp->lhsp()->exists([](const AstSClocked*) { return true; })
                   && isFixedLinearSequence(implp->rhsp());
        };
        const AstSAnd* const andp = VN_CAST(nodep, SAnd);
        return andp && !andp->propertyControl() && isOperand(isOperand, andp->lhsp())
               && isOperand(isOperand, andp->rhsp());
    }

    static bool isProcessLinearPropertyConjunctionSpec(const AstPropSpec* specp) {
        const AstNodeExpr* const exprp = specp ? VN_CAST(specp->propp(), NodeExpr) : nullptr;
        return exprp && isLinearPropertyConjunction(exprp);
    }

    // A finite first_match used as one operand of sequence-or still has exactly one earliest
    // endpoint.  Keep its wrapper visible to the property-or scheduler so match items attached
    // to first_match execute at that selected endpoint instead of making the operand look like
    // an opaque Boolean leaf.  Nested match items need the general endpoint producer; the direct
    // wrapper items handled here are sufficient for a first_match sequence instance embedded in
    // a larger finite sequence-or.
    static const AstSFirstMatch* finiteFirstMatchBranch(const AstNodeExpr* branchp) {
        if (const AstExprStmt* const holderp = VN_CAST(branchp, ExprStmt)) {
            branchp = holderp->resultp();
        }
        const AstSFirstMatch* const firstp = VN_CAST(branchp, SFirstMatch);
        if (!firstp || hasSequenceMatchItems(firstp->lhsp())
            || firstp->lhsp()->exists([](const AstSClocked*) { return true; })) {
            return nullptr;
        }
        return isFixedLinearSequence(firstp->lhsp())
                       || isFiniteRangedLinearSequence(firstp->lhsp())
                   ? firstp
                   : nullptr;
    }

    // A first_match sequence-or may contain a simple ranged branch with an unbounded upper
    // limit.  Unlike an ordinary property-or, this composition has a well-defined runtime
    // termination rule: stop at the earliest endpoint and retain every branch tied there.  Keep
    // the accepted branch shape deliberately linear on either side of the range so one dynamic
    // attempt frame can carry its match-item payload without losing endpoint identity.
    static const AstSExpr* firstMatchRangedBranch(const AstNodeExpr* branchp) {
        if (VN_IS(branchp, ExprStmt) || VN_IS(branchp, SClocked)) return nullptr;
        const AstSExpr* const sexprp = VN_CAST(branchp, SExpr);
        const AstDelay* const delayp = sexprp ? VN_CAST(sexprp->delayp(), Delay) : nullptr;
        if (!delayp || !delayp->isCycleDelay() || !delayp->isRangeDelay()
            || !VN_IS(delayp->lhsp(), Const)
            || (!delayp->isUnbounded() && !VN_IS(delayp->rhsp(), Const))) {
            return nullptr;
        }
        if (sexprp->preExprp()
            && (!isFixedLinearSequence(sexprp->preExprp())
                || sexprp->preExprp()->exists([](const AstSClocked*) { return true; }))) {
            return nullptr;
        }
        const AstNodeExpr* endpointp = sexprp->exprp();
        if (const AstExprStmt* const itemp = VN_CAST(endpointp, ExprStmt)) {
            endpointp = itemp->resultp();
        }
        if (hasMultiCycleSva(endpointp)
            || endpointp->exists([](const AstExprStmt*) { return true; })
            || endpointp->exists([](const AstSClocked*) { return true; })) {
            return nullptr;
        }
        bool prefixOverflow = false;
        const uint64_t prefixEnd
            = sexprp->preExprp() ? fixedScheduleEndOffset(sexprp->preExprp(), 0, prefixOverflow)
                                 : 0;
        constexpr uint64_t kMaxOffset = std::numeric_limits<int>::max();
        const uint64_t lo = VN_AS(delayp->lhsp(), Const)->toUQuad();
        if (prefixOverflow || prefixEnd > kMaxOffset || lo > kMaxOffset - prefixEnd)
            return nullptr;
        if (!delayp->isUnbounded()
            && (VN_AS(delayp->rhsp(), Const)->toUQuad() < lo
                || VN_AS(delayp->rhsp(), Const)->toUQuad() > kMaxOffset - prefixEnd)) {
            return nullptr;
        }
        return sexprp;
    }

    static bool isUnboundedFirstMatchDisjunction(const AstNodeExpr* nodep) {
        const AstSOr* const rootp = VN_CAST(nodep, SOr);
        if (!rootp) return false;
        bool sawUnbounded = false;
        const auto isBranch = [&](const auto& self, const AstNodeExpr* branchp) -> bool {
            if (const AstSOr* const orp = VN_CAST(branchp, SOr)) {
                return self(self, orp->lhsp()) && self(self, orp->rhsp());
            }
            if (isFixedLinearSequence(branchp)
                && !branchp->exists([](const AstSClocked*) { return true; })) {
                return true;
            }
            const AstSExpr* const rangedp = firstMatchRangedBranch(branchp);
            if (!rangedp) return false;
            if (VN_AS(rangedp->delayp(), Delay)->isUnbounded()) sawUnbounded = true;
            return true;
        };
        return isBranch(isBranch, rootp->lhsp()) && isBranch(isBranch, rootp->rhsp())
               && sawUnbounded;
    }

    // A finite ranged concatenation whose suffix is itself multi-cycle needs several concurrent
    // suffix candidates.  Keep the common prefix outside those candidates: match items on the
    // prefix execute once, then each candidate receives a private copy of the resulting payload.
    static bool isFiniteRangedFirstMatchMultiCycleSuffix(const AstNodeExpr* nodep) {
        const AstSExpr* const sexprp = VN_CAST(nodep, SExpr);
        const AstDelay* const delayp = sexprp ? VN_CAST(sexprp->delayp(), Delay) : nullptr;
        if (!delayp || !delayp->isCycleDelay() || !delayp->isRangeDelay() || delayp->isUnbounded()
            || !VN_IS(delayp->lhsp(), Const) || !VN_IS(delayp->rhsp(), Const)
            || !isFixedLinearSequence(sexprp->exprp()) || !hasMultiCycleSva(sexprp->exprp())
            || sexprp->exprp()->exists([](const AstSClocked*) { return true; })) {
            return false;
        }
        if (sexprp->preExprp()
            && (!isFixedLinearSequence(sexprp->preExprp())
                || sexprp->preExprp()->exists([](const AstSClocked*) { return true; }))) {
            return false;
        }
        const uint64_t lo = VN_AS(delayp->lhsp(), Const)->toUQuad();
        const uint64_t hi = VN_AS(delayp->rhsp(), Const)->toUQuad();
        return hi >= lo && hi - lo + 1 <= static_cast<uint64_t>(v3Global.opt.assertUnrollLimit())
               && hi <= static_cast<uint64_t>(std::numeric_limits<int>::max());
    }

    // An open delay followed by a fixed multi-cycle suffix starts one new suffix evaluation on
    // every assertion clock. The suffix is finite, so a runtime token queue can retain each
    // candidate's progress and payload until first_match selects the earliest completed token.
    static const AstSExpr* unboundedFirstMatchMultiCycleSuffix(const AstNodeExpr* nodep) {
        const AstSExpr* const sexprp = VN_CAST(nodep, SExpr);
        const AstDelay* const delayp = sexprp ? VN_CAST(sexprp->delayp(), Delay) : nullptr;
        if (!delayp || !delayp->isCycleDelay() || !delayp->isRangeDelay() || !delayp->isUnbounded()
            || !VN_IS(delayp->lhsp(), Const) || !isFixedLinearSequence(sexprp->exprp())
            || !hasMultiCycleSva(sexprp->exprp())
            || sexprp->exprp()->exists([](const AstSGotoRep*) { return true; })
            || sexprp->exprp()->exists([](const AstSClocked*) { return true; })) {
            return nullptr;
        }
        if (sexprp->preExprp()
            && (!isFixedLinearSequence(sexprp->preExprp())
                || sexprp->preExprp()->exists([](const AstSClocked*) { return true; }))) {
            return nullptr;
        }
        bool exceeds = false;
        fixedScheduleEndOffset(sexprp->exprp(), 0, exceeds);
        return exceeds ? nullptr : sexprp;
    }

    static bool isLinearPropertyDisjunction(const AstNodeExpr* nodep) {
        const AstImplication* const implp = VN_CAST(nodep, Implication);
        if (implp) {
            const AstExprStmt* const antecedentItemp = VN_CAST(implp->lhsp(), ExprStmt);
            const AstNodeExpr* const antecedentCondp
                = antecedentItemp ? antecedentItemp->resultp() : implp->lhsp();
            if (implp->isFollowedBy() || antecedentCondp->isMultiCycleSva()
                || antecedentCondp->exists([](const AstExprStmt*) { return true; })
                || antecedentCondp->exists([](const AstSClocked*) { return true; })) {
                return false;
            }
        }
        const auto isBranch = [](const auto& self, const AstNodeExpr* branchp) -> bool {
            if (const AstSOr* const orp = VN_CAST(branchp, SOr)) {
                return self(self, orp->lhsp()) && self(self, orp->rhsp());
            }
            if (finiteFirstMatchBranch(branchp)) return true;
            if (VN_IS(branchp, SExpr) && isFiniteRangedLinearSequence(branchp)) return true;
            return isFixedLinearSequence(branchp)
                   && !branchp->exists([](const AstSClocked*) { return true; });
        };
        const AstSOr* const orp = VN_CAST(implp ? implp->rhsp() : nodep, SOr);
        return orp && isBranch(isBranch, orp->lhsp()) && isBranch(isBranch, orp->rhsp());
    }

    static bool isProcessLinearPropertyDisjunctionSpec(const AstPropSpec* specp) {
        const AstNodeExpr* const exprp = specp ? VN_CAST(specp->propp(), NodeExpr) : nullptr;
        return exprp && isLinearPropertyDisjunction(exprp);
    }

    static bool isFinitePropertyControlTree(const AstNodeExpr* nodep) {
        if (const AstSExpr* const sexprp = VN_CAST(nodep, SExpr)) {
            const AstDelay* const delayp = VN_CAST(sexprp->delayp(), Delay);
            if (!delayp || !delayp->isCycleDelay() || delayp->isRangeDelay()
                || delayp->isUnbounded() || !VN_IS(delayp->lhsp(), Const)) {
                return false;
            }
            const bool prefixControl
                = sexprp->preExprp() && isFinitePropertyControlTree(sexprp->preExprp());
            const bool endpointControl = isFinitePropertyControlTree(sexprp->exprp());
            return (prefixControl && (endpointControl || isFixedLinearSequence(sexprp->exprp())))
                   || (endpointControl
                       && (!sexprp->preExprp() || isFixedLinearSequence(sexprp->preExprp())));
        }
        if (const AstImplication* const implp = VN_CAST(nodep, Implication)) {
            const AstNodeExpr* consequentp = implp->rhsp();
            // An implication may hand its consequent to another semantic clock.  Classification
            // is independent of that handoff: lowerLinearImplicationTree preserves the clock
            // boundary before dispatching the destination expression to this property-control
            // lowerer.
            while (const AstSClocked* const clockedp = VN_CAST(consequentp, SClocked)) {
                consequentp = clockedp->exprp();
            }
            return !implp->isFollowedBy() && isFixedLinearSequence(implp->lhsp())
                   && isFinitePropertyControlTree(consequentp);
        }
        const AstSAnd* const andp = VN_CAST(nodep, SAnd);
        if (!andp || !andp->propertyControl()) return false;
        const auto isBody = [](const AstNodeExpr* bodyp) -> bool {
            if (const AstSAnd* const nestedp = VN_CAST(bodyp, SAnd)) {
                if (nestedp->propertyControl()) { return isFinitePropertyControlTree(nestedp); }
                return isFiniteAndSequenceWithinLimit(nestedp);
            }
            if (isLinearImplicationTree(bodyp) || isLinearPropertyDisjunction(bodyp)) return true;
            if (const AstSWithin* const withinp = VN_CAST(bodyp, SWithin)) {
                return isFiniteWithinSequenceWithinLimit(withinp);
            }
            if (const AstSIntersect* const intersectp = VN_CAST(bodyp, SIntersect)) {
                return isFiniteIntersectSequenceWithinLimit(intersectp);
            }
            if (const AstSConsRep* const repp = VN_CAST(bodyp, SConsRep)) {
                return isFiniteMultiCycleRepetition(
                    repp, static_cast<size_t>(v3Global.opt.assertUnrollLimit()));
            }
            return false;
        };
        const auto isTree = [&](const auto& self, const AstNodeExpr* branchp) -> bool {
            if (const AstSAnd* const nestedp = VN_CAST(branchp, SAnd)) {
                if (nestedp->propertyControl()) {
                    return self(self, nestedp->lhsp()) && self(self, nestedp->rhsp());
                }
            }
            const AstImplication* const implp = VN_CAST(branchp, Implication);
            return implp && implp->isOverlapped() && !implp->isFollowedBy()
                   && !implp->lhsp()->isMultiCycleSva()
                   && !implp->lhsp()->exists([](const AstExprStmt*) { return true; })
                   && !implp->lhsp()->exists([](const AstSClocked*) { return true; })
                   && isBody(implp->rhsp());
        };
        return isTree(isTree, andp->lhsp()) && isTree(isTree, andp->rhsp());
    }

    static const AstDelay* propertyOrRangeExceedsLimit(const AstNodeExpr* nodep) {
        if (const AstImplication* const implp = VN_CAST(nodep, Implication)) nodep = implp->rhsp();
        if (const AstSOr* const orp = VN_CAST(nodep, SOr)) {
            if (const AstDelay* const delayp = propertyOrRangeExceedsLimit(orp->lhsp())) {
                return delayp;
            }
            return propertyOrRangeExceedsLimit(orp->rhsp());
        }
        if (!VN_IS(nodep, SExpr) || !isFiniteRangedLinearSequence(nodep)) return nullptr;
        const AstDelay* const delayp = VN_AS(VN_AS(nodep, SExpr)->delayp(), Delay);
        const unsigned lo = VN_AS(delayp->lhsp(), Const)->toUInt();
        const unsigned hi = VN_AS(delayp->rhsp(), Const)->toUInt();
        return hi - lo + 1 > static_cast<unsigned>(v3Global.opt.assertUnrollLimit()) ? delayp
                                                                                     : nullptr;
    }

    void expandFiniteRangePaths(AstNodeExpr* nodep, std::vector<AstNodeExpr*>& paths) {
        if (AstExprStmt* const exprStmtp = VN_CAST(nodep, ExprStmt)) {
            std::vector<AstNodeExpr*> results;
            expandFiniteRangePaths(exprStmtp->resultp(), results);
            for (AstNodeExpr* const resultp : results) {
                paths.push_back(new AstExprStmt{
                    nodep->fileline(),
                    exprStmtp->stmtsp() ? exprStmtp->stmtsp()->cloneTree(true) : nullptr,
                    resultp});
            }
            return;
        }
        if (AstSThroughout* const throughoutp = VN_CAST(nodep, SThroughout)) {
            std::vector<AstNodeExpr*> operands;
            expandFiniteRangePaths(throughoutp->rhsp(), operands);
            for (AstNodeExpr* const operandp : operands) {
                paths.push_back(new AstSThroughout{
                    nodep->fileline(), throughoutp->lhsp()->cloneTreePure(false), operandp});
            }
            return;
        }
        if (AstSConsRep* const repp = VN_CAST(nodep, SConsRep)) {
            std::vector<AstNodeExpr*> operands;
            expandFiniteRangePaths(repp->exprp(), operands);
            const unsigned minCount = VN_AS(repp->countp(), Const)->toUInt();
            const unsigned maxCount
                = repp->maxCountp() ? VN_AS(repp->maxCountp(), Const)->toUInt() : minCount;
            for (unsigned repetitions = minCount;; ++repetitions) {
                std::vector<AstNodeExpr*> combinations;
                for (AstNodeExpr* const operandp : operands) {
                    combinations.push_back(operandp->cloneTree(false));
                }
                for (unsigned repetition = 1; repetition < repetitions; ++repetition) {
                    std::vector<AstNodeExpr*> next;
                    for (AstNodeExpr* const prefixp : combinations) {
                        for (AstNodeExpr* const operandp : operands) {
                            next.push_back(
                                new AstSExpr{nodep->fileline(), prefixp->cloneTree(false),
                                             new AstDelay{nodep->fileline(),
                                                          new AstConst{nodep->fileline(), 1U},
                                                          /*isCycle=*/true},
                                             operandp->cloneTree(false)});
                        }
                    }
                    for (AstNodeExpr* const prefixp : combinations) {
                        VL_DO_DANGLING(pushDeletep(prefixp), prefixp);
                    }
                    combinations = std::move(next);
                }
                paths.insert(paths.end(), combinations.begin(), combinations.end());
                if (repetitions == maxCount) break;
            }
            for (AstNodeExpr* const operandp : operands) {
                VL_DO_DANGLING(pushDeletep(operandp), operandp);
            }
            return;
        }
        if (AstSExpr* const sexprp = VN_CAST(nodep, SExpr)) {
            AstDelay* const delayp = VN_AS(sexprp->delayp(), Delay);
            std::vector<AstNodeExpr*> prefixes;
            std::vector<AstNodeExpr*> endpoints;
            if (sexprp->preExprp()) {
                expandFiniteRangePaths(sexprp->preExprp(), prefixes);
            } else {
                prefixes.push_back(nullptr);
            }
            expandFiniteRangePaths(sexprp->exprp(), endpoints);
            const unsigned lo = VN_AS(delayp->lhsp(), Const)->toUInt();
            const unsigned hi
                = delayp->isRangeDelay() ? VN_AS(delayp->rhsp(), Const)->toUInt() : lo;
            for (AstNodeExpr* const prefixp : prefixes) {
                for (AstNodeExpr* const endpointp : endpoints) {
                    for (unsigned offset = lo;; ++offset) {
                        paths.push_back(new AstSExpr{
                            nodep->fileline(), prefixp ? prefixp->cloneTree(false) : nullptr,
                            new AstDelay{delayp->fileline(),
                                         new AstConst{delayp->fileline(), offset},
                                         /*isCycle=*/true},
                            endpointp->cloneTree(false)});
                        if (offset == hi) break;
                    }
                }
            }
            for (AstNodeExpr* const prefixp : prefixes) {
                if (prefixp) VL_DO_DANGLING(pushDeletep(prefixp), prefixp);
            }
            for (AstNodeExpr* const endpointp : endpoints) {
                VL_DO_DANGLING(pushDeletep(endpointp), endpointp);
            }
            return;
        }
        paths.push_back(nodep->cloneTree(false));
    }

    static AstNodeExpr* realizeWithinLength(AstNodeExpr* operandp, int length, int minimum) {
        // Match items are intentionally preserved in each realized evaluation thread.  The
        // process schedule below executes them only after their preceding Boolean item matches,
        // so this is not a speculative expression clone and must not request purity.
        AstNodeExpr* const clonep = operandp->cloneTree(false);
        AstDelay* rangeDelayp = nullptr;
        clonep->foreach([&](AstDelay* delayp) {
            if (!rangeDelayp && delayp->isRangeDelay() && VN_IS(delayp->lhsp(), Const)
                && (delayp->isUnbounded()
                    || (VN_IS(delayp->rhsp(), Const)
                        && VN_AS(delayp->lhsp(), Const)->toUInt()
                               != VN_AS(delayp->rhsp(), Const)->toUInt()))) {
                rangeDelayp = delayp;
            }
        });
        if (rangeDelayp) {
            FileLine* const flp = rangeDelayp->fileline();
            const unsigned pinned = VN_AS(rangeDelayp->lhsp(), Const)->toUInt()
                                    + static_cast<unsigned>(length - minimum);
            AstNodeExpr* const oldMinp = rangeDelayp->lhsp();
            oldMinp->replaceWith(new AstConst{flp, pinned});
            VL_DO_DANGLING(oldMinp->deleteTree(), oldMinp);
            AstNode* const oldMaxp = rangeDelayp->rhsp()->unlinkFrBack();
            VL_DO_DANGLING(oldMaxp->deleteTree(), oldMaxp);
        }
        return clonep;
    }

    static AstNodeExpr* newWithinPaddedSequence(FileLine* flp, AstNodeExpr* innerp, int prePad,
                                                int postPad) {
        if (prePad > 0) {
            innerp = new AstSExpr{
                flp, new AstConst{flp, AstConst::BitTrue{}},
                new AstDelay{flp, new AstConst{flp, static_cast<uint32_t>(prePad)}, true}, innerp};
            innerp->dtypeSetBit();
        }
        if (postPad > 0) {
            innerp = new AstSExpr{
                flp, innerp,
                new AstDelay{flp, new AstConst{flp, static_cast<uint32_t>(postPad)}, true},
                new AstConst{flp, AstConst::BitTrue{}}};
            innerp->dtypeSetBit();
        }
        return innerp;
    }

    struct ParallelLocalAccess final {
        std::unordered_map<const AstVar*, const AstVarRef*> reads;
        std::unordered_map<const AstVar*, const AstVarRef*> writes;
    };

    static ParallelLocalAccess parallelLocalAccess(const AstNode* nodep,
                                                   const std::set<const AstVar*>& attemptLocals) {
        ParallelLocalAccess access;
        nodep->foreach([&](const AstVarRef* refp) {
            if (!attemptLocals.count(refp->varp())) return;
            if (refp->access().isReadOrRW()) access.reads.emplace(refp->varp(), refp);
            if (refp->access().isWriteOrRW()) access.writes.emplace(refp->varp(), refp);
        });
        return access;
    }

    static void validateParallelSiblingLocals(const AstNodeExpr* leftp, const AstNodeExpr* rightp,
                                              const string& op,
                                              const std::vector<AstVar*>& attemptLocals) {
        const std::set<const AstVar*> localSet{attemptLocals.begin(), attemptLocals.end()};
        const ParallelLocalAccess left = parallelLocalAccess(leftp, localSet);
        const ParallelLocalAccess right = parallelLocalAccess(rightp, localSet);
        for (AstVar* const localp : attemptLocals) {
            if (left.writes.count(localp) && right.reads.count(localp)) {
                right.reads.at(localp)->v3error("Assertion local variable "
                                                << AstNode::prettyNameQ(localp->origName())
                                                << " is assigned in one '" << op
                                                << "' operand and "
                                                   "referenced in the sibling operand "
                                                   "(IEEE 1800-2023 16.10)");
            }
            if (right.writes.count(localp) && left.reads.count(localp)) {
                left.reads.at(localp)->v3error("Assertion local variable "
                                               << AstNode::prettyNameQ(localp->origName())
                                               << " is assigned in one '" << op
                                               << "' operand and "
                                                  "referenced in the sibling operand "
                                                  "(IEEE 1800-2023 16.10)");
            }
        }
    }

    static void validateParallelFlowOut(const AstNodeExpr* leftp, const AstNodeExpr* rightp,
                                        const AstNode* continuationp, const string& op,
                                        const std::vector<AstVar*>& attemptLocals) {
        const std::set<const AstVar*> localSet{attemptLocals.begin(), attemptLocals.end()};
        const ParallelLocalAccess left = parallelLocalAccess(leftp, localSet);
        const ParallelLocalAccess right = parallelLocalAccess(rightp, localSet);
        const ParallelLocalAccess continuation = parallelLocalAccess(continuationp, localSet);
        for (AstVar* const localp : attemptLocals) {
            if (left.writes.count(localp) && right.writes.count(localp)
                && continuation.reads.count(localp)) {
                continuation.reads.at(localp)->v3error(
                    "Assertion local variable " << AstNode::prettyNameQ(localp->origName())
                                                << " is assigned in both '" << op
                                                << "' operands and "
                                                   "does not flow out of the composite sequence "
                                                   "(IEEE 1800-2023 16.10)");
            }
        }
    }

    static void validateParallelTreeFlowOut(const AstNodeExpr* nodep, const AstNode* continuationp,
                                            const std::vector<AstVar*>& attemptLocals) {
        if (const AstSAnd* const andp = VN_CAST(nodep, SAnd)) {
            if (andp->propertyControl()) return;
            validateParallelFlowOut(andp->lhsp(), andp->rhsp(), continuationp, "and",
                                    attemptLocals);
            validateParallelTreeFlowOut(andp->lhsp(), continuationp, attemptLocals);
            validateParallelTreeFlowOut(andp->rhsp(), continuationp, attemptLocals);
        } else if (const AstSIntersect* const intersectp = VN_CAST(nodep, SIntersect)) {
            validateParallelFlowOut(intersectp->lhsp(), intersectp->rhsp(), continuationp,
                                    "intersect", attemptLocals);
            validateParallelTreeFlowOut(intersectp->lhsp(), continuationp, attemptLocals);
            validateParallelTreeFlowOut(intersectp->rhsp(), continuationp, attemptLocals);
        }
    }

    enum class ParallelSequenceMode : uint8_t { AND, INTERSECT, WITHIN };

    // Produce endpoints from one finite parallel-sequence evaluation. WITHIN permits left
    // placements inside the right operand. INTERSECT pairs operands with the same complete
    // start/end window. AND pairs independently evaluated operands and completes at the later
    // endpoint. Ordinary properties consume one earliest endpoint; first_match consumes every
    // endpoint tied at the earliest time; cover sequences and implication antecedents consume
    // every endpoint.
    AstNode* lowerFiniteParallelSequence(AstNodeExpr* leftp, AstNodeExpr* rightp, FileLine* flp,
                                         int startOffset, ParallelSequenceMode mode,
                                         ParallelEndpointMode endpointMode, AstNode* onMatchp,
                                         AstNode* onExhaustedp,
                                         const std::vector<AstVar*>& attemptLocals,
                                         AstSenItem* currentClockp = nullptr,
                                         AstNodeExpr* commonThroughoutp = nullptr) {
        const bool allEndpoints = endpointMode == ParallelEndpointMode::ALL;
        const bool firstAllTies = endpointMode == ParallelEndpointMode::FIRST_ALL_TIES;
        const std::pair<int, int> leftRange = finiteWithinLengthRange(leftp);
        const std::pair<int, int> rightRange = finiteWithinLengthRange(rightp);

        struct Thread final {
            AstNodeExpr* exprp;
            AstVar* activep;
            AstVar* candidatep;
            int endOffset;
            size_t guardThread;
            std::map<int, std::vector<FixedPathCheck>> checks;
            std::unordered_map<const AstVar*, AstVar*> locals;
            std::set<const AstVar*> writes;
        };
        struct EndpointToken final {
            int endOffset;
            std::vector<size_t> threads;
            std::unordered_map<const AstVar*, AstVar*> locals;
        };
        struct EndpointPlan final {
            std::vector<EndpointToken> endpoints;
            std::set<const AstVar*> writes;
        };
        std::vector<Thread> threads;
        std::vector<EndpointToken> endpoints;
        AstBegin* const schedulep = new AstBegin{flp, "", nullptr, true};
        const std::set<const AstVar*> attemptLocalSet{attemptLocals.begin(), attemptLocals.end()};
        size_t threadIndex = 0;
        const auto newThread
            = [&](AstNodeExpr* exprp, const string& stem,
                  size_t guardThread = std::numeric_limits<size_t>::max()) -> size_t {
            AstVar* const activep = new AstVar{
                flp, VVarType::BLOCKTEMP, stem + cvtToStr(threadIndex++), m_modp->findBitDType()};
            activep->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
            AstVar* const candidatep = new AstVar{flp, VVarType::BLOCKTEMP,
                                                  "__VparallelCandidate" + cvtToStr(threadIndex),
                                                  m_modp->findBitDType()};
            candidatep->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
            schedulep->addDeclsp(activep);
            schedulep->addDeclsp(candidatep);
            schedulep->addStmtsp(new AstAssign{flp, new AstVarRef{flp, activep, VAccess::WRITE},
                                               new AstConst{flp, AstConst::BitTrue{}}});
            std::unordered_map<const AstVar*, AstVar*> localMap;
            std::set<const AstVar*> writes;
            exprp->foreach([&](const AstVarRef* refp) {
                if (refp->access().isWriteOrRW() && attemptLocalSet.count(refp->varp())) {
                    writes.emplace(refp->varp());
                }
            });
            for (AstVar* const localp : attemptLocals) {
                AstVar* const threadLocalp
                    = new AstVar{localp->fileline(), VVarType::BLOCKTEMP,
                                 m_propVarNames.get(localp), localp->dtypep()};
                copyOriginalName(threadLocalp, localp);
                threadLocalp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
                localMap.emplace(localp, threadLocalp);
                schedulep->addDeclsp(threadLocalp);
                schedulep->addStmtsp(
                    new AstAssign{flp, new AstVarRef{flp, threadLocalp, VAccess::WRITE},
                                  new AstVarRef{flp, localp, VAccess::READ}});
            }
            rebindAttemptLocals(exprp, localMap);
            std::map<int, std::vector<FixedPathCheck>> checks;
            const int endOffset = flattenFixedPathChecks(exprp, startOffset, checks);
            UASSERT_OBJ(endOffset >= 0, exprp,
                        "Unflattenable finite parallel-sequence realization");
            threads.emplace_back(Thread{exprp, activep, candidatep, endOffset, guardThread,
                                        std::move(checks), std::move(localMap),
                                        std::move(writes)});
            return threads.size() - 1;
        };
        const auto addEndpoint = [&](int endOffset, size_t leftThread, size_t rightThread) {
            const Thread& left = threads.at(leftThread);
            const Thread& right = threads.at(rightThread);
            std::unordered_map<const AstVar*, AstVar*> locals;
            for (AstVar* const localp : attemptLocals) {
                const bool rightWrites = right.writes.count(localp);
                const bool leftWrites = left.writes.count(localp);
                AstVar* const sourcep = rightWrites && !leftWrites ? right.locals.at(localp)
                                                                   : left.locals.at(localp);
                locals.emplace(localp, sourcep);
            }
            endpoints.push_back(
                EndpointToken{endOffset, {leftThread, rightThread}, std::move(locals)});
        };

        const auto combinePlans = [&](EndpointPlan left, EndpointPlan right,
                                      ParallelSequenceMode combineMode) -> EndpointPlan {
            EndpointPlan result;
            result.writes = left.writes;
            result.writes.insert(right.writes.begin(), right.writes.end());
            for (const EndpointToken& rightEndpoint : right.endpoints) {
                for (const EndpointToken& leftEndpoint : left.endpoints) {
                    if (combineMode == ParallelSequenceMode::INTERSECT
                        && leftEndpoint.endOffset != rightEndpoint.endOffset) {
                        continue;
                    }
                    EndpointToken endpoint;
                    endpoint.endOffset
                        = combineMode == ParallelSequenceMode::INTERSECT
                              ? leftEndpoint.endOffset
                              : std::max(leftEndpoint.endOffset, rightEndpoint.endOffset);
                    endpoint.threads = leftEndpoint.threads;
                    endpoint.threads.insert(endpoint.threads.end(), rightEndpoint.threads.begin(),
                                            rightEndpoint.threads.end());
                    for (AstVar* const localp : attemptLocals) {
                        const bool leftWrites = left.writes.count(localp);
                        const bool rightWrites = right.writes.count(localp);
                        AstVar* const sourcep = rightWrites && !leftWrites
                                                    ? rightEndpoint.locals.at(localp)
                                                    : leftEndpoint.locals.at(localp);
                        endpoint.locals.emplace(localp, sourcep);
                    }
                    result.endpoints.push_back(std::move(endpoint));
                }
            }
            return result;
        };

        const auto buildPlan
            = [&](const auto& self, AstNodeExpr* nodep, const string& stem) -> EndpointPlan {
            if (AstSAnd* const andp = VN_CAST(nodep, SAnd)) {
                UASSERT_OBJ(!andp->propertyControl(), andp,
                            "Property conjunction reached sequence endpoint producer");
                validateParallelSiblingLocals(andp->lhsp(), andp->rhsp(), "and", attemptLocals);
                EndpointPlan left = self(self, andp->lhsp(), stem + "Left");
                EndpointPlan right = self(self, andp->rhsp(), stem + "Right");
                return combinePlans(std::move(left), std::move(right), ParallelSequenceMode::AND);
            }
            if (AstSIntersect* const intersectp = VN_CAST(nodep, SIntersect)) {
                validateParallelSiblingLocals(intersectp->lhsp(), intersectp->rhsp(), "intersect",
                                              attemptLocals);
                EndpointPlan left = self(self, intersectp->lhsp(), stem + "Left");
                EndpointPlan right = self(self, intersectp->rhsp(), stem + "Right");
                return combinePlans(std::move(left), std::move(right),
                                    ParallelSequenceMode::INTERSECT);
            }
            EndpointPlan plan;
            std::vector<AstNodeExpr*> paths;
            expandFiniteRangePaths(nodep, paths);
            for (AstNodeExpr* const pathp : paths) {
                const size_t index = newThread(pathp, stem);
                const Thread& thread = threads.at(index);
                plan.endpoints.push_back(EndpointToken{thread.endOffset, {index}, thread.locals});
                plan.writes.insert(thread.writes.begin(), thread.writes.end());
            }
            return plan;
        };

        if (mode == ParallelSequenceMode::AND) {
            validateParallelSiblingLocals(leftp, rightp, "and", attemptLocals);
            EndpointPlan left = buildPlan(buildPlan, leftp, "__VparallelLeft");
            EndpointPlan right = buildPlan(buildPlan, rightp, "__VparallelRight");
            EndpointPlan plan
                = combinePlans(std::move(left), std::move(right), ParallelSequenceMode::AND);
            endpoints = std::move(plan.endpoints);
        } else if (mode == ParallelSequenceMode::WITHIN) {
            size_t leftCount = 0;
            size_t rightCount = 0;
            if (finiteRangeExpansionCount(leftp, std::numeric_limits<size_t>::max(), leftCount)
                && finiteRangeExpansionCount(rightp, std::numeric_limits<size_t>::max(),
                                             rightCount)) {
                std::vector<AstNodeExpr*> leftPaths;
                std::vector<AstNodeExpr*> rightPaths;
                expandFiniteRangePaths(leftp, leftPaths);
                expandFiniteRangePaths(rightp, rightPaths);
                for (AstNodeExpr* const rightPathp : rightPaths) {
                    std::map<int, std::vector<FixedPathCheck>> rightChecks;
                    const int rightLength = flattenFixedPathChecks(rightPathp, 0, rightChecks);
                    UASSERT_OBJ(rightLength >= 0, rightPathp,
                                "Unflattenable finite within outer realization");
                    const size_t rightThread = newThread(rightPathp, "__VparallelRight");
                    for (AstNodeExpr* const leftPathp : leftPaths) {
                        std::map<int, std::vector<FixedPathCheck>> leftChecks;
                        const int leftLength = flattenFixedPathChecks(leftPathp, 0, leftChecks);
                        UASSERT_OBJ(leftLength >= 0, leftPathp,
                                    "Unflattenable finite within inner realization");
                        if (leftLength > rightLength) continue;
                        const int slack = rightLength - leftLength;
                        for (int prePad = 0;; ++prePad) {
                            AstNodeExpr* const paddedp = newWithinPaddedSequence(
                                flp, leftPathp->cloneTree(false), prePad, slack - prePad);
                            const size_t leftThread
                                = newThread(paddedp, "__VparallelLeft", rightThread);
                            addEndpoint(startOffset + rightLength, leftThread, rightThread);
                            if (prePad == slack) break;
                        }
                    }
                }
                for (AstNodeExpr* const leftPathp : leftPaths) {
                    VL_DO_DANGLING(pushDeletep(leftPathp), leftPathp);
                }
            } else {
                const int firstRightLen = std::max(rightRange.first, leftRange.first);
                if (firstRightLen <= rightRange.second) {
                    for (int rightLen = firstRightLen;; ++rightLen) {
                        AstNodeExpr* const rightRealizationp
                            = realizeWithinLength(rightp, rightLen, rightRange.first);
                        const size_t rightThread
                            = newThread(rightRealizationp, "__VparallelRight");
                        const int lastLeftLen = std::min(leftRange.second, rightLen);
                        for (int leftLen = leftRange.first;; ++leftLen) {
                            const int slack = rightLen - leftLen;
                            for (int prePad = 0;; ++prePad) {
                                AstNodeExpr* leftRealizationp
                                    = realizeWithinLength(leftp, leftLen, leftRange.first);
                                leftRealizationp = newWithinPaddedSequence(flp, leftRealizationp,
                                                                           prePad, slack - prePad);
                                const size_t leftThread
                                    = newThread(leftRealizationp, "__VparallelLeft", rightThread);
                                addEndpoint(startOffset + rightLen, leftThread, rightThread);
                                if (prePad == slack) break;
                            }
                            if (leftLen == lastLeftLen) break;
                        }
                        if (rightLen == rightRange.second) break;
                    }
                }
            }
        } else if (mode == ParallelSequenceMode::INTERSECT) {
            validateParallelSiblingLocals(leftp, rightp, "intersect", attemptLocals);
            EndpointPlan left = buildPlan(buildPlan, leftp, "__VparallelLeft");
            EndpointPlan right = buildPlan(buildPlan, rightp, "__VparallelRight");
            EndpointPlan plan
                = combinePlans(std::move(left), std::move(right), ParallelSequenceMode::INTERSECT);
            endpoints = std::move(plan.endpoints);
        }
        VL_DO_DANGLING(pushDeletep(leftp), leftp);
        VL_DO_DANGLING(pushDeletep(rightp), rightp);

        AstVar* anyMatchedp = nullptr;
        if (allEndpoints && onExhaustedp) {
            anyMatchedp = new AstVar{flp, VVarType::BLOCKTEMP, "__VparallelAnyMatched",
                                     m_modp->findBitDType()};
            anyMatchedp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
            schedulep->addDeclsp(anyMatchedp);
            schedulep->addStmtsp(new AstAssign{flp,
                                               new AstVarRef{flp, anyMatchedp, VAccess::WRITE},
                                               new AstConst{flp, AstConst::BitFalse{}}});
        }

        std::set<int> offsets{0};
        for (const EndpointToken& endpoint : endpoints) { offsets.insert(endpoint.endOffset); }
        for (const Thread& thread : threads) {
            for (const auto& pair : thread.checks) offsets.insert(pair.first);
        }
        AstVar* commonCandidatep = nullptr;
        if (commonThroughoutp) {
            commonCandidatep
                = new AstVar{flp, VVarType::BLOCKTEMP, "__VparallelThroughoutCandidate",
                             m_modp->findBitDType()};
            commonCandidatep->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
            schedulep->addDeclsp(commonCandidatep);
            // A throughout guard is sampled on every tick from the composite sequence start
            // through its latest possible endpoint, including otherwise empty ## delay ticks.
            const int lastOffset = *offsets.rbegin();
            for (int offset = startOffset; offset <= lastOffset; ++offset) offsets.insert(offset);
        }
        const auto threadActive = [&](const Thread& thread) -> AstNodeExpr* {
            AstNodeExpr* activep = new AstVarRef{flp, thread.activep, VAccess::READ};
            if (thread.guardThread != std::numeric_limits<size_t>::max()) {
                activep = new AstLogAnd{
                    flp, activep,
                    new AstVarRef{flp, threads.at(thread.guardThread).activep, VAccess::READ}};
            }
            return activep;
        };
        const auto addThreadChecks = [&](AstBegin* tickp, const Thread& thread, int offset) {
            const auto it = thread.checks.find(offset);
            if (it == thread.checks.end()) return;
            for (const FixedPathCheck& check : it->second) {
                if (check.condp) {
                    tickp->addStmtsp(new AstIf{
                        flp, threadActive(thread),
                        new AstAssign{flp, new AstVarRef{flp, thread.candidatep, VAccess::WRITE},
                                      check.condp->cloneTreePure(false)},
                        new AstAssign{flp, new AstVarRef{flp, thread.candidatep, VAccess::WRITE},
                                      new AstConst{flp, AstConst::BitFalse{}}}});
                    tickp->addStmtsp(new AstIf{
                        flp,
                        new AstLogAnd{flp, new AstVarRef{flp, thread.activep, VAccess::READ},
                                      new AstLogNot{flp, new AstVarRef{flp, thread.candidatep,
                                                                       VAccess::READ}}},
                        new AstAssign{flp, new AstVarRef{flp, thread.activep, VAccess::WRITE},
                                      new AstConst{flp, AstConst::BitFalse{}}}});
                }
                if (check.itemsp) {
                    tickp->addStmtsp(
                        new AstIf{flp, threadActive(thread), check.itemsp->cloneTree(true)});
                }
            }
        };
        const auto endpointActive = [&](const EndpointToken& endpoint) -> AstNodeExpr* {
            AstNodeExpr* activep = nullptr;
            for (const size_t threadIndex : endpoint.threads) {
                AstNodeExpr* const threadp
                    = new AstVarRef{flp, threads.at(threadIndex).activep, VAccess::READ};
                activep = activep ? static_cast<AstNodeExpr*>(new AstLogAnd{flp, activep, threadp})
                                  : threadp;
            }
            UASSERT_OBJ(activep, schedulep, "Endpoint token has no participant threads");
            return activep;
        };
        const auto endpointContinuation = [&](const EndpointToken& endpoint) -> AstNode* {
            AstNode* const endpointp = onMatchp->cloneTree(true);
            rebindAttemptLocals(endpointp, endpoint.locals);
            return endpointp;
        };

        const std::vector<int> orderedOffsets{offsets.begin(), offsets.end()};
        AstNode* continuationp
            = anyMatchedp
                  ? static_cast<AstNode*>(new AstIf{
                        flp, new AstLogNot{flp, new AstVarRef{flp, anyMatchedp, VAccess::READ}},
                        onExhaustedp->cloneTree(true)})
                  : nullptr;
        for (size_t offsetIndex = orderedOffsets.size(); offsetIndex-- > 0;) {
            const int offset = orderedOffsets[offsetIndex];
            AstBegin* const tickp = new AstBegin{flp, "", nullptr, true};
            if (commonThroughoutp && offset >= startOffset) {
                AstNodeExpr* anyActivep = nullptr;
                for (const Thread& thread : threads) {
                    AstNodeExpr* const activep = new AstVarRef{flp, thread.activep, VAccess::READ};
                    anyActivep
                        = anyActivep
                              ? static_cast<AstNodeExpr*>(new AstLogOr{flp, anyActivep, activep})
                              : activep;
                }
                UASSERT_OBJ(anyActivep, schedulep,
                            "Throughout parallel sequence has no evaluation threads");
                AstBegin* const evaluatep = new AstBegin{flp, "", nullptr, true};
                evaluatep->addStmtsp(
                    new AstAssign{flp, new AstVarRef{flp, commonCandidatep, VAccess::WRITE},
                                  commonThroughoutp->cloneTreePure(false)});
                AstBegin* const rejectp = new AstBegin{flp, "", nullptr, true};
                for (const Thread& thread : threads) {
                    rejectp->addStmtsp(
                        new AstAssign{flp, new AstVarRef{flp, thread.activep, VAccess::WRITE},
                                      new AstConst{flp, AstConst::BitFalse{}}});
                }
                evaluatep->addStmtsp(new AstIf{
                    flp, new AstLogNot{flp, new AstVarRef{flp, commonCandidatep, VAccess::READ}},
                    rejectp});
                tickp->addStmtsp(new AstIf{flp, anyActivep, evaluatep});
            }
            for (const Thread& thread : threads) addThreadChecks(tickp, thread, offset);

            AstNodeExpr* matchedp = nullptr;
            AstNodeExpr* futurep = nullptr;
            for (const EndpointToken& endpoint : endpoints) {
                if (endpoint.endOffset == offset) {
                    if (allEndpoints) {
                        AstBegin* const endpointp = new AstBegin{flp, "", nullptr, true};
                        if (anyMatchedp) {
                            endpointp->addStmtsp(
                                new AstAssign{flp, new AstVarRef{flp, anyMatchedp, VAccess::WRITE},
                                              new AstConst{flp, AstConst::BitTrue{}}});
                        }
                        endpointp->addStmtsp(endpointContinuation(endpoint));
                        tickp->addStmtsp(new AstIf{flp, endpointActive(endpoint), endpointp});
                    } else {
                        AstNodeExpr* const activep = endpointActive(endpoint);
                        matchedp
                            = matchedp
                                  ? static_cast<AstNodeExpr*>(new AstLogOr{flp, matchedp, activep})
                                  : activep;
                    }
                } else if (endpoint.endOffset > offset) {
                    AstNodeExpr* const activep = endpointActive(endpoint);
                    futurep = futurep
                                  ? static_cast<AstNodeExpr*>(new AstLogOr{flp, futurep, activep})
                                  : activep;
                }
            }
            if (allEndpoints) {
                tickp->addStmtsp(continuationp);
            } else {
                AstNode* const rejectedp = onExhaustedp ? onExhaustedp->cloneTree(true) : nullptr;
                AstNode* const unmatchedp
                    = endpoints.empty() && continuationp
                          ? continuationp
                          : (futurep ? static_cast<AstNode*>(
                                           new AstIf{flp, futurep, continuationp, rejectedp})
                                     : rejectedp);
                if (firstAllTies && matchedp) {
                    AstBegin* const tiedp = new AstBegin{flp, "", nullptr, true};
                    for (const EndpointToken& endpoint : endpoints) {
                        if (endpoint.endOffset != offset) continue;
                        AstBegin* const endpointp = newRepeatedEndpointFrame(
                            flp, onMatchp->cloneTree(true), attemptLocals, &endpoint.locals);
                        tiedp->addStmtsp(new AstIf{flp, endpointActive(endpoint), endpointp});
                    }
                    tickp->addStmtsp(new AstIf{flp, matchedp, tiedp, unmatchedp});
                } else {
                    tickp->addStmtsp(
                        matchedp ? static_cast<AstNode*>(new AstIf{
                                       flp, matchedp, onMatchp->cloneTree(true), unmatchedp})
                                 : unmatchedp);
                }
            }
            continuationp = tickp;
            if (offsetIndex != 0) {
                const unsigned delay
                    = static_cast<unsigned>(offset - orderedOffsets[offsetIndex - 1]);
                if (currentClockp) {
                    for (unsigned i = 0; i < delay; ++i) {
                        continuationp = makeMulticlockWait(
                            flp, currentClockp, /*allowCurrentTick=*/false, continuationp);
                    }
                } else {
                    AstBegin* const delayedp = new AstBegin{flp, "", nullptr, true};
                    delayedp->addStmtsp(
                        new AstDelay{flp, new AstConst{flp, delay}, /*isCycle=*/true});
                    delayedp->addStmtsp(continuationp);
                    continuationp = delayedp;
                }
            }
        }
        schedulep->addStmtsp(continuationp);
        for (Thread& thread : threads) { VL_DO_DANGLING(pushDeletep(thread.exprp), thread.exprp); }
        VL_DO_DANGLING(pushDeletep(onMatchp), onMatchp);
        if (onExhaustedp) VL_DO_DANGLING(pushDeletep(onExhaustedp), onExhaustedp);
        if (commonThroughoutp) pushDeletep(commonThroughoutp);
        return schedulep;
    }

    AstNode* lowerFiniteWithinSequence(AstSWithin* withinp, int startOffset,
                                       ParallelEndpointMode endpointMode, AstNode* onMatchp,
                                       AstNode* onExhaustedp,
                                       const std::vector<AstVar*>& attemptLocals,
                                       AstSenItem* currentClockp = nullptr) {
        validateParallelSiblingLocals(withinp->lhsp(), withinp->rhsp(), "within", attemptLocals);
        FileLine* const flp = withinp->fileline();
        AstNodeExpr* const innerp = withinp->lhsp()->unlinkFrBack();
        AstNodeExpr* const outerp = withinp->rhsp()->unlinkFrBack();
        VL_DO_DANGLING(pushDeletep(withinp), withinp);
        return lowerFiniteParallelSequence(innerp, outerp, flp, startOffset,
                                           ParallelSequenceMode::WITHIN, endpointMode, onMatchp,
                                           onExhaustedp, attemptLocals, currentClockp);
    }

    AstNode* lowerFiniteIntersectSequence(AstSIntersect* intersectp, int startOffset,
                                          ParallelEndpointMode endpointMode, AstNode* onMatchp,
                                          AstNode* onExhaustedp,
                                          const std::vector<AstVar*>& attemptLocals,
                                          AstSenItem* currentClockp = nullptr) {
        FileLine* const flp = intersectp->fileline();
        AstNodeExpr* const leftp = intersectp->lhsp()->unlinkFrBack();
        AstNodeExpr* const rightp = intersectp->rhsp()->unlinkFrBack();
        VL_DO_DANGLING(pushDeletep(intersectp), intersectp);
        return lowerFiniteParallelSequence(leftp, rightp, flp, startOffset,
                                           ParallelSequenceMode::INTERSECT, endpointMode, onMatchp,
                                           onExhaustedp, attemptLocals, currentClockp);
    }

    AstNode* lowerFiniteAndSequence(AstSAnd* andp, int startOffset,
                                    ParallelEndpointMode endpointMode, AstNode* onMatchp,
                                    AstNode* onExhaustedp,
                                    const std::vector<AstVar*>& attemptLocals,
                                    AstSenItem* currentClockp = nullptr,
                                    AstNodeExpr* commonThroughoutp = nullptr) {
        FileLine* const flp = andp->fileline();
        AstNodeExpr* const leftp = andp->lhsp()->unlinkFrBack();
        AstNodeExpr* const rightp = andp->rhsp()->unlinkFrBack();
        VL_DO_DANGLING(pushDeletep(andp), andp);
        return lowerFiniteParallelSequence(
            leftp, rightp, flp, startOffset, ParallelSequenceMode::AND, endpointMode, onMatchp,
            onExhaustedp, attemptLocals, currentClockp, commonThroughoutp);
    }

    AstNode* lowerFiniteWithinProperty(AstNodeExpr* propertyp, bool allEndpoints,
                                       const std::vector<AstVar*>& attemptLocals) {
        FileLine* const flp = propertyp->fileline();
        AstImplication* const implicationp = VN_CAST(propertyp, Implication);
        AstNodeExpr* antecedentp = nullptr;
        AstSWithin* withinp = nullptr;
        int startOffset = 0;
        if (implicationp) {
            antecedentp = implicationp->lhsp()->unlinkFrBack();
            withinp = VN_AS(implicationp->rhsp()->unlinkFrBack(), SWithin);
            startOffset = implicationp->isOverlapped() ? 0 : 1;
        } else {
            withinp = VN_AS(propertyp, SWithin);
        }
        const LinearRejectKind rejectKind
            = m_underCover ? LinearRejectKind::NONE : LinearRejectKind::FAIL;
        AstNode* const schedulep = lowerFiniteWithinSequence(
            withinp, startOffset,
            allEndpoints ? ParallelEndpointMode::ALL : ParallelEndpointMode::FIRST,
            new AstPExprClause{flp}, newLinearReject(flp, rejectKind), attemptLocals);
        if (!implicationp) return schedulep;
        AstNode* const rejectedp = m_underCover ? nullptr : new AstPExprClause{flp, true, true};
        AstNode* const resultp = new AstIf{flp, antecedentp, schedulep, rejectedp};
        VL_DO_DANGLING(pushDeletep(implicationp), implicationp);
        return resultp;
    }

    AstNode* lowerFiniteIntersectProperty(AstNodeExpr* propertyp, bool allEndpoints,
                                          const std::vector<AstVar*>& attemptLocals) {
        FileLine* const flp = propertyp->fileline();
        AstImplication* const implicationp = VN_CAST(propertyp, Implication);
        AstNodeExpr* antecedentp = nullptr;
        AstSIntersect* intersectp = nullptr;
        int startOffset = 0;
        if (implicationp) {
            antecedentp = implicationp->lhsp()->unlinkFrBack();
            intersectp = VN_AS(implicationp->rhsp()->unlinkFrBack(), SIntersect);
            startOffset = implicationp->isOverlapped() ? 0 : 1;
        } else {
            intersectp = VN_AS(propertyp, SIntersect);
        }
        const LinearRejectKind rejectKind
            = m_underCover ? LinearRejectKind::NONE : LinearRejectKind::FAIL;
        AstNode* const schedulep = lowerFiniteIntersectSequence(
            intersectp, startOffset,
            allEndpoints ? ParallelEndpointMode::ALL : ParallelEndpointMode::FIRST,
            new AstPExprClause{flp}, newLinearReject(flp, rejectKind), attemptLocals);
        if (!implicationp) return schedulep;
        AstNode* const rejectedp = m_underCover ? nullptr : new AstPExprClause{flp, true, true};
        AstNode* const resultp = new AstIf{flp, antecedentp, schedulep, rejectedp};
        VL_DO_DANGLING(pushDeletep(implicationp), implicationp);
        return resultp;
    }

    AstNode* lowerFiniteAndProperty(AstNodeExpr* propertyp, bool allEndpoints,
                                    const std::vector<AstVar*>& attemptLocals) {
        FileLine* const flp = propertyp->fileline();
        AstImplication* const implicationp = VN_CAST(propertyp, Implication);
        AstNodeExpr* antecedentp = nullptr;
        AstSAnd* andp = nullptr;
        AstNodeExpr* commonThroughoutp = nullptr;
        int startOffset = 0;
        AstNodeExpr* operandp = propertyp;
        if (implicationp) {
            antecedentp = implicationp->lhsp()->unlinkFrBack();
            operandp = implicationp->rhsp()->unlinkFrBack();
            startOffset = implicationp->isOverlapped() ? 0 : 1;
        }
        if (AstSThroughout* const throughoutp = VN_CAST(operandp, SThroughout)) {
            commonThroughoutp = throughoutp->lhsp()->unlinkFrBack();
            andp = VN_AS(throughoutp->rhsp()->unlinkFrBack(), SAnd);
            VL_DO_DANGLING(pushDeletep(throughoutp), throughoutp);
        } else {
            andp = VN_AS(operandp, SAnd);
        }
        const LinearRejectKind rejectKind
            = m_underCover ? LinearRejectKind::NONE : LinearRejectKind::FAIL;
        AstNode* const schedulep = lowerFiniteAndSequence(
            andp, startOffset,
            allEndpoints ? ParallelEndpointMode::ALL : ParallelEndpointMode::FIRST,
            new AstPExprClause{flp}, newLinearReject(flp, rejectKind), attemptLocals,
            /*currentClockp=*/nullptr, commonThroughoutp);
        if (!implicationp) return schedulep;
        AstNode* const rejectedp = m_underCover ? nullptr : new AstPExprClause{flp, true, true};
        AstNode* const resultp = new AstIf{flp, antecedentp, schedulep, rejectedp};
        VL_DO_DANGLING(pushDeletep(implicationp), implicationp);
        return resultp;
    }

    AstNode* lowerExpandedRangeProperty(AstImplication* implicationp,
                                        const std::vector<AstVar*>& attemptLocals) {
        FileLine* const flp = implicationp->fileline();
        AstNodeExpr* const antecedentp = implicationp->lhsp()->unlinkFrBack();
        AstNodeExpr* const consequentp = implicationp->rhsp()->unlinkFrBack();
        std::vector<AstNodeExpr*> paths;
        expandFiniteRangePaths(consequentp, paths);
        UASSERT_OBJ(paths.size() > 1, consequentp,
                    "Expanded finite range property has fewer than two paths");
        AstNodeExpr* disjunctionp = paths.front();
        for (size_t index = 1; index < paths.size(); ++index) {
            disjunctionp = new AstSOr{flp, disjunctionp, paths[index]};
        }
        AstImplication* const expandedp
            = new AstImplication{flp, antecedentp, disjunctionp, implicationp->isOverlapped()};
        if (implicationp->sentreep()) {
            expandedp->sentreep(implicationp->sentreep()->unlinkFrBack());
        }
        VL_DO_DANGLING(pushDeletep(consequentp), consequentp);
        VL_DO_DANGLING(pushDeletep(implicationp), implicationp);
        return lowerLinearPropertyDisjunction(expandedp, attemptLocals);
    }

    AstNode* lowerMaterializedThroughoutProperty(AstImplication* implicationp,
                                                 const std::vector<AstVar*>& attemptLocals) {
        FileLine* const flp = implicationp->fileline();
        AstNodeExpr* const consequentp = implicationp->rhsp()->unlinkFrBack();
        std::vector<AstNodeExpr*> paths;
        expandFiniteRangePaths(consequentp, paths);
        VL_DO_DANGLING(pushDeletep(consequentp), consequentp);
        UASSERT_OBJ(!paths.empty(), implicationp,
                    "Materialized throughout property has no endpoint paths");
        for (AstNodeExpr*& pathp : paths) {
            AstNodeExpr* const oldp = pathp;
            pathp = materializeFixedPath(oldp);
            VL_DO_DANGLING(pushDeletep(oldp), oldp);
        }
        AstNodeExpr* expandedp = paths.front();
        for (size_t index = 1; index < paths.size(); ++index) {
            expandedp = new AstSOr{flp, expandedp, paths[index]};
        }
        implicationp->rhsp(expandedp);
        if (paths.size() == 1) {
            return lowerLinearImplicationTree(implicationp, new AstPExprClause{flp}, nullptr,
                                              &attemptLocals);
        }
        return lowerLinearPropertyDisjunction(implicationp, attemptLocals);
    }

    // Run a first_match sequence-or containing at least one simple ##[N:$] branch.  A static
    // NFA bit records only whether a state is active; it cannot retain which branch-local
    // payload reached an endpoint, nor can it publish every endpoint tied on the earliest tick.
    // This scheduler therefore advances all branches in one per-attempt coroutine and performs
    // endpoint arbitration only after every branch has sampled the current assertion clock.
    AstNode* lowerUnboundedFirstMatchDisjunction(AstSOr* rootp,
                                                 const std::vector<AstVar*>& attemptLocals,
                                                 AstNode* onMatchp, LinearRejectKind rejectKind) {
        FileLine* const flp = rootp->fileline();
        AstNodeDType* const bitDTypep = rootp->findBitDType();
        AstNodeDType* const uint32DTypep = rootp->findBasicDType(VBasicDTypeKwd::UINT32);
        AstNodeDType* const uint64DTypep = rootp->findUInt64DType();
        std::vector<AstNodeExpr*> branchExprs;
        const auto collect = [&](const auto& self, AstNodeExpr* nodep) -> void {
            if (AstSOr* const orp = VN_CAST(nodep, SOr)) {
                AstNodeExpr* const leftp = orp->lhsp()->unlinkFrBack();
                AstNodeExpr* const rightp = orp->rhsp()->unlinkFrBack();
                VL_DO_DANGLING(pushDeletep(orp), orp);
                self(self, leftp);
                self(self, rightp);
            } else {
                branchExprs.push_back(nodep);
            }
        };
        collect(collect, rootp);
        UASSERT_OBJ(branchExprs.size() >= 2, branchExprs.front(),
                    "Unbounded first_match sequence-or has fewer than two operands");

        struct Branch final {
            AstNodeExpr* exprp;
            AstVar* activep;
            AstVar* candidatep;
            AstVar* successp;
            bool ranged;
            bool unbounded;
            int endpointLo;
            int endpointHi;
            AstNodeExpr* endpointCondp;
            AstNode* endpointItemsp;
            std::map<int, std::vector<FixedPathCheck>> checks;
            std::unordered_map<const AstVar*, AstVar*> locals;
        };

        AstBegin* const schedulep = new AstBegin{flp, "", nullptr, true};
        AstVar* const elapsedp
            = new AstVar{flp, VVarType::BLOCKTEMP, "__VfirstMatchOrElapsed", uint64DTypep};
        elapsedp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
        AstVar* const donep
            = new AstVar{flp, VVarType::BLOCKTEMP, "__VfirstMatchOrDone", bitDTypep};
        donep->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
        schedulep->addDeclsp(elapsedp);
        schedulep->addDeclsp(donep);
        schedulep->addStmtsp(new AstAssign{flp, new AstVarRef{flp, elapsedp, VAccess::WRITE},
                                           new AstConst{flp, 0U}});
        schedulep->addStmtsp(new AstAssign{flp, new AstVarRef{flp, donep, VAccess::WRITE},
                                           new AstConst{flp, AstConst::BitFalse{}}});

        std::vector<Branch> branches;
        for (size_t index = 0; index < branchExprs.size(); ++index) {
            AstVar* const activep = new AstVar{
                flp, VVarType::BLOCKTEMP, "__VfirstMatchOrActive" + cvtToStr(index), bitDTypep};
            activep->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
            AstVar* const candidatep = new AstVar{
                flp, VVarType::BLOCKTEMP, "__VfirstMatchOrCandidate" + cvtToStr(index), bitDTypep};
            candidatep->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
            AstVar* const successp = new AstVar{
                flp, VVarType::BLOCKTEMP, "__VfirstMatchOrSuccess" + cvtToStr(index), bitDTypep};
            successp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
            schedulep->addDeclsp(activep);
            schedulep->addDeclsp(candidatep);
            schedulep->addDeclsp(successp);
            schedulep->addStmtsp(new AstAssign{flp, new AstVarRef{flp, activep, VAccess::WRITE},
                                               new AstConst{flp, AstConst::BitTrue{}}});
            branches.emplace_back(Branch{branchExprs[index],
                                         activep,
                                         candidatep,
                                         successp,
                                         false,
                                         false,
                                         -1,
                                         -1,
                                         nullptr,
                                         nullptr,
                                         {},
                                         {}});
            Branch& branch = branches.back();
            for (AstVar* const localp : attemptLocals) {
                AstVar* const branchLocalp
                    = new AstVar{localp->fileline(), VVarType::BLOCKTEMP,
                                 m_propVarNames.get(localp), localp->dtypep()};
                copyOriginalName(branchLocalp, localp);
                branchLocalp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
                branch.locals.emplace(localp, branchLocalp);
                schedulep->addDeclsp(branchLocalp);
                schedulep->addStmtsp(
                    new AstAssign{flp, new AstVarRef{flp, branchLocalp, VAccess::WRITE},
                                  new AstVarRef{flp, localp, VAccess::READ}});
            }
            rebindAttemptLocals(branch.exprp, branch.locals);

            if (const AstSExpr* const rangedp = firstMatchRangedBranch(branch.exprp)) {
                const AstDelay* const delayp = VN_AS(rangedp->delayp(), Delay);
                int prefixEnd = 0;
                if (rangedp->preExprp()) {
                    prefixEnd = flattenFixedPathChecks(rangedp->preExprp(), 0, branch.checks);
                    UASSERT_OBJ(prefixEnd >= 0, rangedp->preExprp(),
                                "Unflattenable first_match ranged prefix");
                }
                const uint64_t lo = VN_AS(delayp->lhsp(), Const)->toUQuad();
                UASSERT_OBJ(lo <= static_cast<uint64_t>(std::numeric_limits<int>::max())
                                      - static_cast<uint64_t>(prefixEnd),
                            delayp, "first_match ranged endpoint offset overflow");
                branch.ranged = true;
                branch.unbounded = delayp->isUnbounded();
                branch.endpointLo = prefixEnd + static_cast<int>(lo);
                branch.endpointHi
                    = branch.unbounded
                          ? std::numeric_limits<int>::max()
                          : prefixEnd + static_cast<int>(VN_AS(delayp->rhsp(), Const)->toUInt());
                if (AstExprStmt* const holderp = VN_CAST(rangedp->exprp(), ExprStmt)) {
                    branch.endpointCondp = holderp->resultp();
                    branch.endpointItemsp = holderp->stmtsp();
                } else {
                    branch.endpointCondp = rangedp->exprp();
                }
            } else {
                branch.endpointHi = flattenFixedPathChecks(branch.exprp, 0, branch.checks);
                UASSERT_OBJ(branch.endpointHi >= 0, branch.exprp,
                            "Unflattenable first_match sequence-or operand");
                branch.endpointLo = branch.endpointHi;
            }
        }

        AstVar* disableCntp = nullptr;
        AstVar* initialCntp = nullptr;
        if (m_disablep) {
            disableCntp
                = new AstVar{flp, VVarType::MODULETEMP, m_disableCntNames.get(""), uint32DTypep};
            disableCntp->lifetime(VLifetime::STATIC_EXPLICIT);
            AstAssign* const incrp
                = new AstAssign{flp, new AstVarRef{flp, disableCntp, VAccess::WRITE},
                                new AstAdd{flp, new AstVarRef{flp, disableCntp, VAccess::READ},
                                           new AstConst{flp, 1U}}};
            disableCntp->addNextHere(
                new AstAlways{flp, VAlwaysKwd::ALWAYS,
                              new AstSenTree{flp, new AstSenItem{flp, VEdgeType::ET_POSEDGE,
                                                                 m_disablep->cloneTree(false)}},
                              incrp});
            m_modp->addStmtsp(disableCntp);
            initialCntp = new AstVar{flp, VVarType::BLOCKTEMP, "__VfirstMatchOrDisableEpoch",
                                     uint32DTypep};
            initialCntp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
            schedulep->addDeclsp(initialCntp);
            schedulep->addStmtsp(new AstAssign{flp,
                                               new AstVarRef{flp, initialCntp, VAccess::WRITE},
                                               new AstVarRef{flp, disableCntp, VAccess::READ}});
        }
        const auto enabledp = [&]() -> AstNodeExpr* {
            if (!disableCntp) return new AstConst{flp, AstConst::BitTrue{}};
            return new AstEq{flp, new AstVarRef{flp, initialCntp, VAccess::READ},
                             new AstVarRef{flp, disableCntp, VAccess::READ}};
        };
        const auto elapsedEqp = [&](int offset) -> AstNodeExpr* {
            return new AstEq{flp, new AstVarRef{flp, elapsedp, VAccess::READ},
                             new AstConst{flp, static_cast<uint32_t>(offset)}};
        };

        AstLoop* const loopp = new AstLoop{flp};
        loopp->addStmtsp(new AstLoopTest{
            flp, loopp,
            new AstLogAnd{flp, new AstLogNot{flp, new AstVarRef{flp, donep, VAccess::READ}},
                          enabledp()}});
        AstBegin* const tickp = new AstBegin{flp, "", nullptr, true};
        for (const Branch& branch : branches) {
            tickp->addStmtsp(new AstAssign{flp,
                                           new AstVarRef{flp, branch.candidatep, VAccess::WRITE},
                                           new AstConst{flp, AstConst::BitFalse{}}});
            tickp->addStmtsp(new AstAssign{flp,
                                           new AstVarRef{flp, branch.successp, VAccess::WRITE},
                                           new AstConst{flp, AstConst::BitFalse{}}});
            for (const auto& offsetChecks : branch.checks) {
                AstBegin* const checksp = new AstBegin{flp, "", nullptr, true};
                for (const FixedPathCheck& check : offsetChecks.second) {
                    if (check.condp) {
                        checksp->addStmtsp(new AstIf{
                            flp, new AstVarRef{flp, branch.activep, VAccess::READ},
                            new AstAssign{flp,
                                          new AstVarRef{flp, branch.candidatep, VAccess::WRITE},
                                          check.condp->cloneTreePure(false)}});
                        checksp->addStmtsp(new AstIf{
                            flp,
                            new AstLogAnd{flp, new AstVarRef{flp, branch.activep, VAccess::READ},
                                          new AstLogNot{flp, new AstVarRef{flp, branch.candidatep,
                                                                           VAccess::READ}}},
                            new AstAssign{flp, new AstVarRef{flp, branch.activep, VAccess::WRITE},
                                          new AstConst{flp, AstConst::BitFalse{}}}});
                    }
                    if (check.itemsp) {
                        checksp->addStmtsp(
                            new AstIf{flp, new AstVarRef{flp, branch.activep, VAccess::READ},
                                      new AstBegin{flp, "", check.itemsp->cloneTree(true), true}});
                    }
                }
                tickp->addStmtsp(new AstIf{flp, elapsedEqp(offsetChecks.first), checksp});
            }

            if (branch.ranged) {
                AstNodeExpr* inRangep
                    = new AstGte{flp, new AstVarRef{flp, elapsedp, VAccess::READ},
                                 new AstConst{flp, static_cast<uint32_t>(branch.endpointLo)}};
                if (!branch.unbounded) {
                    inRangep = new AstLogAnd{
                        flp, inRangep,
                        new AstLte{flp, new AstVarRef{flp, elapsedp, VAccess::READ},
                                   new AstConst{flp, static_cast<uint32_t>(branch.endpointHi)}}};
                }
                AstBegin* const endpointp = new AstBegin{flp, "", nullptr, true};
                endpointp->addStmtsp(
                    new AstAssign{flp, new AstVarRef{flp, branch.candidatep, VAccess::WRITE},
                                  branch.endpointCondp->cloneTreePure(false)});
                if (branch.endpointItemsp) {
                    endpointp->addStmtsp(new AstIf{
                        flp, new AstVarRef{flp, branch.candidatep, VAccess::READ},
                        new AstBegin{flp, "", branch.endpointItemsp->cloneTree(true), true}});
                }
                endpointp->addStmtsp(
                    new AstAssign{flp, new AstVarRef{flp, branch.successp, VAccess::WRITE},
                                  new AstVarRef{flp, branch.candidatep, VAccess::READ}});
                tickp->addStmtsp(
                    new AstIf{flp,
                              new AstLogAnd{flp, new AstVarRef{flp, branch.activep, VAccess::READ},
                                            inRangep},
                              endpointp});
                if (!branch.unbounded) {
                    tickp->addStmtsp(new AstIf{
                        flp, elapsedEqp(branch.endpointHi),
                        new AstAssign{flp, new AstVarRef{flp, branch.activep, VAccess::WRITE},
                                      new AstConst{flp, AstConst::BitFalse{}}}});
                }
            } else {
                tickp->addStmtsp(new AstIf{
                    flp,
                    new AstLogAnd{
                        flp, elapsedEqp(branch.endpointHi),
                        new AstLogAnd{flp, new AstVarRef{flp, branch.activep, VAccess::READ},
                                      new AstVarRef{flp, branch.candidatep, VAccess::READ}}},
                    new AstAssign{flp, new AstVarRef{flp, branch.successp, VAccess::WRITE},
                                  new AstConst{flp, AstConst::BitTrue{}}}});
                tickp->addStmtsp(new AstIf{
                    flp, elapsedEqp(branch.endpointHi),
                    new AstAssign{flp, new AstVarRef{flp, branch.activep, VAccess::WRITE},
                                  new AstConst{flp, AstConst::BitFalse{}}}});
            }
        }

        AstNodeExpr* anySuccessp = nullptr;
        AstNodeExpr* anyActivep = nullptr;
        for (const Branch& branch : branches) {
            AstNodeExpr* const successp = new AstVarRef{flp, branch.successp, VAccess::READ};
            anySuccessp = anySuccessp
                              ? static_cast<AstNodeExpr*>(new AstLogOr{flp, anySuccessp, successp})
                              : successp;
            AstNodeExpr* const activep = new AstVarRef{flp, branch.activep, VAccess::READ};
            anyActivep = anyActivep
                             ? static_cast<AstNodeExpr*>(new AstLogOr{flp, anyActivep, activep})
                             : activep;
        }

        AstBegin* const successfulp = new AstBegin{flp, "", nullptr, true};
        for (const Branch& branch : branches) {
            AstNode* const branchMatchp = onMatchp->cloneTree(true);
            AstBegin* const branchBodyp = new AstBegin{flp, "", nullptr, true};
            if (branchMatchp->exists(
                    [](const AstNode* const itemp) { return itemp->isTimingControl(); })) {
                // Snapshot the winning branch's payload before detaching its delayed
                // continuation.  Letting the child reference the scheduler's branch local
                // directly would promote that local into module storage, so a later assertion
                // attempt could overwrite it while the continuation is still pending.
                branchBodyp->addStmtsp(
                    newRepeatedEndpointFrame(flp, branchMatchp, attemptLocals, &branch.locals));
            } else {
                rebindAttemptLocals(branchMatchp, branch.locals);
                branchBodyp->addStmtsp(branchMatchp);
            }
            successfulp->addStmtsp(
                new AstIf{flp, new AstVarRef{flp, branch.successp, VAccess::READ}, branchBodyp});
        }
        successfulp->addStmtsp(new AstAssign{flp, new AstVarRef{flp, donep, VAccess::WRITE},
                                             new AstConst{flp, AstConst::BitTrue{}}});

        AstBegin* const unmatchedp = new AstBegin{flp, "", nullptr, true};
        AstNode* const rejectedp = newLinearReject(flp, rejectKind);
        AstBegin* const exhaustedp = new AstBegin{flp, "", rejectedp, true};
        exhaustedp->addStmtsp(new AstAssign{flp, new AstVarRef{flp, donep, VAccess::WRITE},
                                            new AstConst{flp, AstConst::BitTrue{}}});
        AstBegin* const advancep = new AstBegin{flp, "", nullptr, true};
        advancep->addStmtsp(new AstDelay{flp, new AstConst{flp, 1U}, /*isCycle=*/true});
        advancep->addStmtsp(new AstAssign{
            flp, new AstVarRef{flp, elapsedp, VAccess::WRITE},
            new AstAdd{flp, new AstVarRef{flp, elapsedp, VAccess::READ}, new AstConst{flp, 1U}}});
        unmatchedp->addStmtsp(
            new AstIf{flp, new AstLogNot{flp, anyActivep}, exhaustedp, advancep});
        tickp->addStmtsp(new AstIf{flp, anySuccessp, successfulp, unmatchedp});
        loopp->addStmtsp(tickp);
        schedulep->addStmtsp(loopp);

        for (Branch& branch : branches) VL_DO_DANGLING(pushDeletep(branch.exprp), branch.exprp);
        VL_DO_DANGLING(pushDeletep(onMatchp), onMatchp);
        return schedulep;
    }

    AstNode* lowerLinearPropertyDisjunction(AstNodeExpr* propertyp,
                                            const std::vector<AstVar*>& attemptLocals = {},
                                            AstNode* onMatchp = nullptr,
                                            AstSenItem* currentClockp = nullptr,
                                            LinearRejectKind rejectKind = LinearRejectKind::FAIL,
                                            bool preserveTiedMatches = false) {
        FileLine* const flp = propertyp->fileline();
        if (!onMatchp) onMatchp = new AstPExprClause{flp};
        AstImplication* const implicationp = VN_CAST(propertyp, Implication);
        AstNodeExpr* antecedentp
            = implicationp ? implicationp->lhsp()->unlinkFrBack()
                           : static_cast<AstNodeExpr*>(new AstConst{flp, AstConst::BitTrue{}});
        AstNode* antecedentItemsp = nullptr;
        if (AstExprStmt* const antecedentHolderp = VN_CAST(antecedentp, ExprStmt)) {
            antecedentp = antecedentHolderp->resultp()->unlinkFrBack();
            if (antecedentHolderp->stmtsp()) {
                antecedentItemsp = antecedentHolderp->stmtsp()->unlinkFrBackWithNext();
            }
            VL_DO_DANGLING(pushDeletep(antecedentHolderp), antecedentHolderp);
        }
        AstSOr* const rootOrp = implicationp ? VN_AS(implicationp->rhsp()->unlinkFrBack(), SOr)
                                             : VN_AS(propertyp, SOr);
        const int startOffset = implicationp && !implicationp->isOverlapped() ? 1 : 0;

        std::vector<AstNodeExpr*> branchExprs;
        const auto collect = [&](const auto& self, AstNodeExpr* nodep) -> void {
            if (AstSOr* const orp = VN_CAST(nodep, SOr)) {
                AstNodeExpr* const leftp = orp->lhsp()->unlinkFrBack();
                AstNodeExpr* const rightp = orp->rhsp()->unlinkFrBack();
                VL_DO_DANGLING(pushDeletep(orp), orp);
                self(self, leftp);
                self(self, rightp);
            } else {
                branchExprs.push_back(nodep);
            }
        };
        collect(collect, rootOrp);
        UASSERT_OBJ(branchExprs.size() >= 2, propertyp, "Property-or has fewer than two operands");

        struct Branch final {
            AstNodeExpr* exprp;
            AstVar* activep;
            AstVar* candidatep;
            int endOffset;
            bool ranged;
            AstNode* firstMatchItemsp;
            std::map<int, std::vector<FixedPathCheck>> checks;
            std::map<int, std::vector<AstNodeExpr*>> endpoints;
            std::unordered_map<const AstVar*, AstVar*> locals;
        };
        std::vector<Branch> branches;
        AstBegin* const schedulep = new AstBegin{flp, "", nullptr, true};
        for (size_t index = 0; index < branchExprs.size(); ++index) {
            AstVar* const activep
                = new AstVar{flp, VVarType::BLOCKTEMP, "__VpropertyOrActive" + cvtToStr(index),
                             m_modp->findBitDType()};
            activep->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
            AstVar* const candidatep
                = new AstVar{flp, VVarType::BLOCKTEMP, "__VpropertyOrCandidate" + cvtToStr(index),
                             m_modp->findBitDType()};
            candidatep->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
            schedulep->addDeclsp(activep);
            schedulep->addDeclsp(candidatep);
            schedulep->addStmtsp(new AstAssign{flp, new AstVarRef{flp, activep, VAccess::WRITE},
                                               new AstConst{flp, AstConst::BitTrue{}}});
            branches.emplace_back(
                Branch{branchExprs[index], activep, candidatep, -1, false, nullptr, {}, {}, {}});
            Branch& branch = branches.back();
            for (AstVar* const localp : attemptLocals) {
                AstVar* const branchLocalp
                    = new AstVar{localp->fileline(), VVarType::BLOCKTEMP,
                                 m_propVarNames.get(localp), localp->dtypep()};
                copyOriginalName(branchLocalp, localp);
                branchLocalp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
                branch.locals.emplace(localp, branchLocalp);
                schedulep->addDeclsp(branchLocalp);
                schedulep->addStmtsp(
                    new AstAssign{flp, new AstVarRef{flp, branchLocalp, VAccess::WRITE},
                                  new AstVarRef{flp, localp, VAccess::READ}});
            }
            rebindAttemptLocals(branch.exprp, branch.locals);
            AstNodeExpr* scheduleExprp = branch.exprp;
            if (const AstSFirstMatch* const firstp = finiteFirstMatchBranch(branch.exprp)) {
                if (AstExprStmt* const holderp = VN_CAST(branch.exprp, ExprStmt)) {
                    branch.firstMatchItemsp = holderp->stmtsp();
                }
                scheduleExprp = firstp->lhsp();
            }
            if (VN_IS(scheduleExprp, SExpr) && isFiniteRangedLinearSequence(scheduleExprp)) {
                const AstSExpr* const sexprp = VN_AS(scheduleExprp, SExpr);
                const AstDelay* const delayp = VN_AS(sexprp->delayp(), Delay);
                const unsigned lo = VN_AS(delayp->lhsp(), Const)->toUInt();
                const unsigned hi = VN_AS(delayp->rhsp(), Const)->toUInt();
                branch.ranged = true;
                if (sexprp->preExprp()) {
                    branch.checks[startOffset].push_back(
                        FixedPathCheck{sexprp->preExprp(), nullptr});
                }
                for (unsigned offset = lo;; ++offset) {
                    branch.endpoints[startOffset + static_cast<int>(offset)].push_back(
                        sexprp->exprp());
                    if (offset == hi) break;
                }
                branch.endOffset = startOffset + static_cast<int>(hi);
            } else {
                branch.endOffset
                    = flattenFixedPathChecks(scheduleExprp, startOffset, branch.checks);
                UASSERT_OBJ(branch.endOffset >= 0, scheduleExprp,
                            "Unflattenable property-or operand");
            }
        }

        // Every branch starts active. Keep a count so each endpoint can test whether any
        // branch remains without expanding an OR of all branch flags at every offset.
        AstVar* const activeCountp = new AstVar{
            flp, VVarType::BLOCKTEMP, "__VpropertyOrActiveCount", m_modp->findUInt32DType()};
        activeCountp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
        schedulep->addDeclsp(activeCountp);
        schedulep->addStmtsp(
            new AstAssign{flp, new AstVarRef{flp, activeCountp, VAccess::WRITE},
                          new AstConst{flp, static_cast<uint32_t>(branches.size())}});
        const auto deactivatep = [&](AstVar* const activep) -> AstNodeStmt* {
            AstBegin* const bodyp = new AstBegin{flp, "", nullptr, true};
            bodyp->addStmtsp(new AstAssign{flp, new AstVarRef{flp, activep, VAccess::WRITE},
                                           new AstConst{flp, AstConst::BitFalse{}}});
            bodyp->addStmtsp(
                new AstAssign{flp, new AstVarRef{flp, activeCountp, VAccess::WRITE},
                              new AstSub{flp, new AstVarRef{flp, activeCountp, VAccess::READ},
                                         new AstConst{flp, 1U}}});
            return new AstIf{flp, new AstVarRef{flp, activep, VAccess::READ}, bodyp};
        };

        std::set<int> offsets{0};
        for (const Branch& branch : branches) {
            for (const auto& pair : branch.checks) offsets.insert(pair.first);
            for (const auto& pair : branch.endpoints) offsets.insert(pair.first);
        }
        const std::vector<int> orderedOffsets{offsets.begin(), offsets.end()};
        AstNode* continuationp = nullptr;
        for (size_t index = orderedOffsets.size(); index-- > 0;) {
            const int offset = orderedOffsets[index];
            AstBegin* const tickp = new AstBegin{flp, "", nullptr, true};
            AstNodeExpr* successp = nullptr;
            std::vector<AstNodeExpr*> branchSuccesses(branches.size(), nullptr);
            for (size_t branchIndex = 0; branchIndex < branches.size(); ++branchIndex) {
                const Branch& branch = branches[branchIndex];
                const auto it = branch.checks.find(offset);
                if (it != branch.checks.end()) {
                    for (const FixedPathCheck& check : it->second) {
                        if (check.condp) {
                            tickp->addStmtsp(new AstIf{
                                flp, new AstVarRef{flp, branch.activep, VAccess::READ},
                                new AstAssign{
                                    flp, new AstVarRef{flp, branch.candidatep, VAccess::WRITE},
                                    check.condp->cloneTreePure(false)},
                                new AstAssign{
                                    flp, new AstVarRef{flp, branch.candidatep, VAccess::WRITE},
                                    new AstConst{flp, AstConst::BitFalse{}}}});
                            tickp->addStmtsp(
                                new AstIf{flp,
                                          new AstLogNot{flp, new AstVarRef{flp, branch.candidatep,
                                                                           VAccess::READ}},
                                          deactivatep(branch.activep)});
                        }
                        if (check.itemsp) {
                            tickp->addStmtsp(
                                new AstIf{flp, new AstVarRef{flp, branch.activep, VAccess::READ},
                                          check.itemsp->cloneTree(true)});
                        }
                    }
                }
                const auto endpointIt = branch.endpoints.find(offset);
                if (endpointIt != branch.endpoints.end()) {
                    AstNodeExpr* endpointp = nullptr;
                    for (AstNodeExpr* const exprp : endpointIt->second) {
                        AstNodeExpr* const clonep = exprp->cloneTreePure(false);
                        endpointp = endpointp ? static_cast<AstNodeExpr*>(
                                                    new AstLogAnd{flp, endpointp, clonep})
                                              : clonep;
                    }
                    tickp->addStmtsp(new AstIf{
                        flp, new AstVarRef{flp, branch.activep, VAccess::READ},
                        new AstAssign{flp, new AstVarRef{flp, branch.candidatep, VAccess::WRITE},
                                      endpointp},
                        new AstAssign{flp, new AstVarRef{flp, branch.candidatep, VAccess::WRITE},
                                      new AstConst{flp, AstConst::BitFalse{}}}});
                    AstNodeExpr* const branchSuccessp
                        = new AstLogAnd{flp, new AstVarRef{flp, branch.activep, VAccess::READ},
                                        new AstVarRef{flp, branch.candidatep, VAccess::READ}};
                    branchSuccesses[branchIndex] = branchSuccessp;
                    successp = successp ? static_cast<AstNodeExpr*>(
                                              new AstLogOr{flp, successp, branchSuccessp})
                                        : branchSuccessp;
                } else if (!branch.ranged && branch.endOffset == offset) {
                    AstNodeExpr* const branchSuccessp
                        = new AstLogAnd{flp, new AstVarRef{flp, branch.activep, VAccess::READ},
                                        new AstVarRef{flp, branch.candidatep, VAccess::READ}};
                    branchSuccesses[branchIndex] = branchSuccessp;
                    successp = successp ? static_cast<AstNodeExpr*>(
                                              new AstLogOr{flp, successp, branchSuccessp})
                                        : branchSuccessp;
                }
                if (branchSuccesses[branchIndex] && branch.firstMatchItemsp) {
                    tickp->addStmtsp(new AstIf{
                        flp, branchSuccesses[branchIndex]->cloneTreePure(false),
                        new AstBegin{flp, "", branch.firstMatchItemsp->cloneTree(true), true}});
                }
            }

            AstBegin* const unmatchedp = new AstBegin{flp, "", nullptr, true};
            for (const Branch& branch : branches) {
                if (branch.endOffset != offset) continue;
                unmatchedp->addStmtsp(deactivatep(branch.activep));
            }
            AstNode* const rejectedp = newLinearReject(flp, rejectKind);
            unmatchedp->addStmtsp(
                rejectedp ? static_cast<AstNode*>(new AstIf{
                                flp,
                                new AstEq{flp, new AstVarRef{flp, activeCountp, VAccess::READ},
                                          new AstConst{flp, 0U}},
                                rejectedp, continuationp})
                          : continuationp);
            if (successp) {
                AstBegin* const successfulp = new AstBegin{flp, "", nullptr, true};
                if (preserveTiedMatches) {
                    // IEEE 1800-2023 16.9.8 retains every match at the earliest endpoint. Each
                    // tied sequence-or branch therefore continues with its own automatic local
                    // valuation. A delayed embedding continuation also needs a separate process;
                    // otherwise the first tied match would block publication of the next one.
                    for (size_t branchIndex = 0; branchIndex < branches.size(); ++branchIndex) {
                        if (!branchSuccesses[branchIndex]) continue;
                        AstNode* const branchMatchp = onMatchp->cloneTree(true);
                        AstBegin* const branchBodyp = new AstBegin{flp, "", nullptr, true};
                        if (branchMatchp->exists([](const AstNode* const itemp) {
                                return itemp->isTimingControl();
                            })) {
                            // Snapshot the winning endpoint payload before its delayed
                            // continuation is detached.  The scheduler's branch locals are reused
                            // by later root attempts and therefore cannot be referenced directly
                            // by that child.
                            branchBodyp->addStmtsp(newRepeatedEndpointFrame(
                                flp, branchMatchp, attemptLocals, &branches[branchIndex].locals));
                        } else {
                            rebindAttemptLocals(branchMatchp, branches[branchIndex].locals);
                            branchBodyp->addStmtsp(branchMatchp);
                        }
                        successfulp->addStmtsp(new AstIf{
                            flp, branchSuccesses[branchIndex]->cloneTreePure(false), branchBodyp});
                    }
                } else {
                    // An ordinary property-or has one Boolean success outcome. Flow the first
                    // successful branch back into the enclosing attempt before its continuation.
                    for (AstVar* const localp : attemptLocals) {
                        AstNode* selectionp = nullptr;
                        for (size_t branchIndex = branches.size(); branchIndex-- > 0;) {
                            if (!branchSuccesses[branchIndex]) continue;
                            const auto localIt = branches[branchIndex].locals.find(localp);
                            UASSERT_OBJ(localIt != branches[branchIndex].locals.end(), localp,
                                        "Sequence-or branch lost an attempt local");
                            selectionp = new AstIf{
                                flp, branchSuccesses[branchIndex]->cloneTreePure(false),
                                new AstAssign{flp, new AstVarRef{flp, localp, VAccess::WRITE},
                                              new AstVarRef{flp, localIt->second, VAccess::READ}},
                                selectionp};
                        }
                        successfulp->addStmtsp(selectionp);
                    }
                    successfulp->addStmtsp(onMatchp->cloneTree(true));
                }
                tickp->addStmtsp(new AstIf{flp, successp, successfulp, unmatchedp});
            } else {
                tickp->addStmtsp(unmatchedp);
            }
            continuationp = tickp;
            if (index != 0) {
                const unsigned delay = static_cast<unsigned>(offset - orderedOffsets[index - 1]);
                if (currentClockp) {
                    for (unsigned i = 0; i < delay; ++i) {
                        continuationp = makeMulticlockWait(
                            flp, currentClockp, /*allowCurrentTick=*/false, continuationp);
                    }
                } else {
                    AstBegin* const delayedp = new AstBegin{flp, "", nullptr, true};
                    delayedp->addStmtsp(
                        new AstDelay{flp, new AstConst{flp, delay}, /*isCycle=*/true});
                    delayedp->addStmtsp(continuationp);
                    continuationp = delayedp;
                }
            }
        }
        schedulep->addStmtsp(continuationp);

        AstNode* resultp;
        AstBegin* const matchedp = new AstBegin{flp, "", antecedentItemsp, true};
        matchedp->addStmtsp(schedulep);
        if (m_underCover || !implicationp) {
            resultp = new AstIf{flp, antecedentp, matchedp};
        } else {
            resultp = new AstIf{flp, antecedentp, matchedp, new AstPExprClause{flp, true, true}};
        }
        for (Branch& branch : branches) VL_DO_DANGLING(pushDeletep(branch.exprp), branch.exprp);
        if (implicationp) VL_DO_DANGLING(pushDeletep(implicationp), implicationp);
        VL_DO_DANGLING(pushDeletep(onMatchp), onMatchp);
        return resultp;
    }

    AstNode* lowerLinearPropertyConjunction(AstSAnd* andp) {
        FileLine* const flp = andp->fileline();
        std::vector<AstImplication*> implications;
        const auto collect = [&](const auto& self, AstNodeExpr* nodep) -> void {
            if (AstSAnd* const nestedp = VN_CAST(nodep, SAnd)) {
                AstNodeExpr* const leftp = nestedp->lhsp()->unlinkFrBack();
                AstNodeExpr* const rightp = nestedp->rhsp()->unlinkFrBack();
                VL_DO_DANGLING(pushDeletep(nestedp), nestedp);
                self(self, leftp);
                self(self, rightp);
            } else {
                implications.push_back(VN_AS(nodep, Implication));
            }
        };
        collect(collect, andp);
        UASSERT_OBJ(implications.size() >= 2, andp, "Property-and has fewer than two operands");

        struct Operand final {
            AstImplication* implicationp;
            AstNodeExpr* consequentp;
            AstVar* activep;
            std::map<int, std::vector<AstNodeExpr*>> checks;
        };
        std::vector<Operand> operands;

        AstBegin* const bodyp = new AstBegin{flp, "", nullptr, true};
        for (size_t index = 0; index < implications.size(); ++index) {
            AstImplication* const implicationp = implications[index];
            AstNodeExpr* const antecedentp = implicationp->lhsp()->unlinkFrBack();
            AstNodeExpr* const consequentp = implicationp->rhsp()->unlinkFrBack();
            AstVar* const activep
                = new AstVar{flp, VVarType::BLOCKTEMP, "__VpropertyAndActive" + cvtToStr(index),
                             m_modp->findBitDType()};
            activep->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
            bodyp->addDeclsp(activep);
            bodyp->addStmtsp(
                new AstAssign{flp, new AstVarRef{flp, activep, VAccess::WRITE}, antecedentp});
            operands.emplace_back(Operand{implicationp, consequentp, activep,
                                          std::map<int, std::vector<AstNodeExpr*>>{}});
            UASSERT_OBJ(flattenFixedChecks(consequentp, implicationp->isOverlapped() ? 0 : 1,
                                           operands.back().checks)
                            >= 0,
                        consequentp, "Unflattenable property-and consequent");
        }

        AstNodeExpr* anyActivep = nullptr;
        for (const Operand& operand : operands) {
            AstNodeExpr* const activep = new AstVarRef{flp, operand.activep, VAccess::READ};
            anyActivep = anyActivep
                             ? static_cast<AstNodeExpr*>(new AstLogOr{flp, anyActivep, activep})
                             : activep;
        }

        AstNode* finalSuccessp;
        if (m_underCover) {
            finalSuccessp = new AstIf{flp, anyActivep, new AstPExprClause{flp}};
        } else {
            finalSuccessp
                = new AstIf{flp, new AstLogNot{flp, anyActivep},
                            new AstPExprClause{flp, true, true}, new AstPExprClause{flp}};
        }

        std::set<int> offsets{0};
        for (const Operand& operand : operands) {
            for (const auto& pair : operand.checks) offsets.insert(pair.first);
        }
        const std::vector<int> orderedOffsets{offsets.begin(), offsets.end()};
        AstNode* continuationp = finalSuccessp;
        for (size_t index = orderedOffsets.size(); index-- > 0;) {
            const int offset = orderedOffsets[index];
            AstNodeExpr* failp = nullptr;
            for (const Operand& operand : operands) {
                const auto it = operand.checks.find(offset);
                if (it == operand.checks.end()) continue;
                AstNodeExpr* checkp = nullptr;
                for (AstNodeExpr* const exprp : it->second) {
                    AstNodeExpr* const clonep = exprp->cloneTreePure(false);
                    checkp = checkp ? static_cast<AstNodeExpr*>(new AstLogAnd{flp, checkp, clonep})
                                    : clonep;
                }
                AstNodeExpr* const branchFailp
                    = new AstLogAnd{flp, new AstVarRef{flp, operand.activep, VAccess::READ},
                                    new AstLogNot{flp, checkp}};
                failp = failp ? static_cast<AstNodeExpr*>(new AstLogOr{flp, failp, branchFailp})
                              : branchFailp;
            }
            if (failp) {
                continuationp
                    = new AstIf{flp, failp, new AstPExprClause{flp, false}, continuationp};
            }
            if (index != 0) {
                const unsigned delay = static_cast<unsigned>(offset - orderedOffsets[index - 1]);
                AstBegin* const delayedp = new AstBegin{flp, "", nullptr, true};
                delayedp->addStmtsp(new AstDelay{flp, new AstConst{flp, delay}, /*isCycle=*/true});
                delayedp->addStmtsp(continuationp);
                continuationp = delayedp;
            }
        }
        bodyp->addStmtsp(continuationp);
        for (Operand& operand : operands) {
            VL_DO_DANGLING(pushDeletep(operand.consequentp), operand.consequentp);
            VL_DO_DANGLING(pushDeletep(operand.implicationp), operand.implicationp);
        }
        return bodyp;
    }

    AstNode* lowerFinitePropertyControlBody(AstNodeExpr* bodyp, AstSenItem* currentClockp,
                                            const std::vector<AstVar*>& attemptLocals,
                                            AstNode* onMatchp) {
        FileLine* const flp = bodyp->fileline();
        if (isFinitePropertyControlTree(bodyp)) {
            return lowerFinitePropertyControlTree(bodyp, currentClockp, attemptLocals, onMatchp);
        }
        if (isLinearPropertyDisjunction(bodyp)) {
            return lowerLinearPropertyDisjunction(bodyp, attemptLocals, onMatchp, currentClockp);
        }
        if (AstSWithin* const withinp = VN_CAST(bodyp, SWithin)) {
            UASSERT_OBJ(isFiniteWithinSequenceWithinLimit(withinp), withinp,
                        "Unsupported property-control within branch");
            return lowerFiniteWithinSequence(
                withinp, /*startOffset=*/0, ParallelEndpointMode::FIRST, onMatchp,
                newLinearReject(flp,
                                m_underCover ? LinearRejectKind::NONE : LinearRejectKind::FAIL),
                attemptLocals, currentClockp);
        }
        if (AstSIntersect* const intersectp = VN_CAST(bodyp, SIntersect)) {
            UASSERT_OBJ(isFiniteIntersectSequenceWithinLimit(intersectp), intersectp,
                        "Unsupported property-control intersect branch");
            return lowerFiniteIntersectSequence(
                intersectp, /*startOffset=*/0, ParallelEndpointMode::FIRST, onMatchp,
                newLinearReject(flp,
                                m_underCover ? LinearRejectKind::NONE : LinearRejectKind::FAIL),
                attemptLocals, currentClockp);
        }
        if (AstSAnd* const andp = VN_CAST(bodyp, SAnd)) {
            UASSERT_OBJ(!andp->propertyControl() && isFiniteAndSequenceWithinLimit(andp), andp,
                        "Unsupported property-control sequence-and branch");
            return lowerFiniteAndSequence(
                andp, /*startOffset=*/0, ParallelEndpointMode::FIRST, onMatchp,
                newLinearReject(flp,
                                m_underCover ? LinearRejectKind::NONE : LinearRejectKind::FAIL),
                attemptLocals, currentClockp);
        }
        if (AstSConsRep* const repp = VN_CAST(bodyp, SConsRep)) {
            UASSERT_OBJ(isFiniteMultiCycleRepetition(
                            repp, static_cast<size_t>(v3Global.opt.assertUnrollLimit())),
                        repp, "Unsupported property-control repetition branch");
            return lowerFiniteMultiCycleRepetitionProperty(repp, attemptLocals, currentClockp,
                                                           onMatchp, currentClockp);
        }
        UASSERT_OBJ(isLinearImplicationTree(bodyp), bodyp,
                    "Unsupported property-control branch reached dynamic lowering");
        return lowerLinearImplicationTree(bodyp, onMatchp, currentClockp, &attemptLocals);
    }

    AstNode* lowerFinitePropertyControlTree(AstNodeExpr* nodep, AstSenItem* currentClockp,
                                            const std::vector<AstVar*>& attemptLocals,
                                            AstNode* onMatchp = nullptr) {
        if (!onMatchp) onMatchp = new AstPExprClause{nodep->fileline()};
        if (AstSExpr* const sexprp = VN_CAST(nodep, SExpr)) {
            FileLine* const flp = sexprp->fileline();
            AstNodeExpr* const prefixp
                = sexprp->preExprp() ? sexprp->preExprp()->unlinkFrBack() : nullptr;
            AstNodeExpr* const endpointp = sexprp->exprp()->unlinkFrBack();
            const unsigned delay = VN_AS(VN_AS(sexprp->delayp(), Delay)->lhsp(), Const)->toUInt();

            AstNode* continuationp
                = isFinitePropertyControlTree(endpointp)
                      ? lowerFinitePropertyControlTree(endpointp, currentClockp, attemptLocals,
                                                       onMatchp)
                      : lowerFixedLinearSequence(endpointp, onMatchp,
                                                 m_underCover ? LinearRejectKind::NONE
                                                              : LinearRejectKind::FAIL,
                                                 currentClockp);
            for (unsigned i = 0; i < delay; ++i) {
                if (currentClockp) {
                    continuationp = makeMulticlockWait(flp, currentClockp,
                                                       /*allowCurrentTick=*/false, continuationp);
                } else {
                    AstBegin* const delayedp = new AstBegin{flp, "", nullptr, true};
                    delayedp->addStmtsp(
                        new AstDelay{flp, new AstConst{flp, 1U}, /*isCycle=*/true});
                    delayedp->addStmtsp(continuationp);
                    continuationp = delayedp;
                }
            }
            AstNode* const resultp
                = prefixp ? (isFinitePropertyControlTree(prefixp)
                                 ? lowerFinitePropertyControlTree(prefixp, currentClockp,
                                                                  attemptLocals, continuationp)
                                 : lowerFixedLinearSequence(prefixp, continuationp,
                                                            m_underCover ? LinearRejectKind::NONE
                                                                         : LinearRejectKind::FAIL,
                                                            currentClockp))
                          : continuationp;
            VL_DO_DANGLING(pushDeletep(sexprp), sexprp);
            return resultp;
        }
        if (VN_IS(nodep, Implication)) {
            return lowerLinearImplicationTree(nodep, onMatchp, currentClockp, &attemptLocals);
        }
        AstSAnd* const andp = VN_AS(nodep, SAnd);
        UASSERT_OBJ(andp->propertyControl(), andp,
                    "Property-control lowering reached a sequence conjunction");
        std::vector<AstImplication*> branches;
        const auto collectBranches = [&](const auto& self, AstNodeExpr* exprp) -> void {
            if (AstSAnd* const subAndp = VN_CAST(exprp, SAnd)) {
                if (subAndp->propertyControl()) {
                    self(self, subAndp->lhsp());
                    self(self, subAndp->rhsp());
                    return;
                }
            }
            AstImplication* const branchp = VN_CAST(exprp, Implication);
            UASSERT_OBJ(branchp && branchp->isOverlapped() && !branchp->isFollowedBy(), exprp,
                        "Property-control leaf is not an overlapped implication");
            branches.push_back(branchp);
        };
        collectBranches(collectBranches, andp);

        AstNode* selectedp
            = m_underCover ? nullptr : new AstPExprClause{andp->fileline(), true, true};
        for (auto it = branches.rbegin(); it != branches.rend(); ++it) {
            AstImplication* const branchp = *it;
            AstNodeExpr* const guardp = branchp->lhsp()->unlinkFrBack();
            AstNodeExpr* const bodyp = branchp->rhsp()->unlinkFrBack();
            AstNode* const loweredp = lowerFinitePropertyControlBody(
                bodyp, currentClockp, attemptLocals, onMatchp->cloneTree(true));
            selectedp = new AstIf{branchp->fileline(), guardp, loweredp, selectedp};
        }
        VL_DO_DANGLING(pushDeletep(onMatchp), onMatchp);
        VL_DO_DANGLING(pushDeletep(andp), andp);
        return selectedp;
    }

    AstNode* lowerLinearImplicationTree(AstNodeExpr* nodep, AstNode* onMatchp,
                                        AstSenItem* currentClockp = nullptr,
                                        const std::vector<AstVar*>* attemptLocalsp = nullptr,
                                        AstVar* detachedCounterp = nullptr) {
        if (AstSAnd* const andp = VN_CAST(nodep, SAnd)) {
            if (!andp->propertyControl()) {
                FileLine* const flp = andp->fileline();
                if (isFiniteAndMatchSequence(andp)) {
                    const std::vector<AstVar*> emptyAttemptLocals;
                    return lowerFiniteAndSequence(
                        andp, /*startOffset=*/0, ParallelEndpointMode::FIRST, onMatchp,
                        newLinearReject(flp, m_underCover ? LinearRejectKind::NONE
                                                          : LinearRejectKind::FAIL),
                        attemptLocalsp ? *attemptLocalsp : emptyAttemptLocals);
                }
                AstNodeExpr* const combinedp
                    = conjoinFixedSequences(andp->lhsp(), andp->rhsp(), flp);
                VL_DO_DANGLING(pushDeletep(andp), andp);
                return lowerFixedLinearSequence(
                    combinedp, onMatchp,
                    m_underCover ? LinearRejectKind::NONE : LinearRejectKind::FAIL, currentClockp);
            }
            std::vector<AstImplication*> branches;
            const auto collectBranches = [&](const auto& self, AstNodeExpr* exprp) -> void {
                if (AstSAnd* const subAndp = VN_CAST(exprp, SAnd)) {
                    UASSERT_OBJ(subAndp->propertyControl(), subAndp,
                                "Nested property-control conjunction lost its marker");
                    self(self, subAndp->lhsp());
                    self(self, subAndp->rhsp());
                } else {
                    AstImplication* const branchp = VN_CAST(exprp, Implication);
                    UASSERT_OBJ(branchp && branchp->isOverlapped() && !branchp->isFollowedBy(),
                                exprp, "Property-control leaf is not an overlapped implication");
                    branches.push_back(branchp);
                }
            };
            collectBranches(collectBranches, andp);

            AstNode* selectedp
                = m_underCover ? nullptr : new AstPExprClause{andp->fileline(), true, true};
            for (auto it = branches.rbegin(); it != branches.rend(); ++it) {
                AstImplication* const branchp = *it;
                AstNodeExpr* const guardp = branchp->lhsp()->unlinkFrBack();
                AstNodeExpr* const bodyp = branchp->rhsp()->unlinkFrBack();
                AstNode* const branchMatchp = onMatchp->cloneTree(true);
                AstNode* const loweredp = lowerLinearImplicationTree(
                    bodyp, branchMatchp, currentClockp, attemptLocalsp, detachedCounterp);
                selectedp = new AstIf{branchp->fileline(), guardp, loweredp, selectedp};
            }
            VL_DO_DANGLING(onMatchp->deleteTree(), onMatchp);
            VL_DO_DANGLING(pushDeletep(andp), andp);
            return selectedp;
        }
        AstImplication* const implp = VN_CAST(nodep, Implication);
        if (!implp) {
            return lowerFixedLinearSequence(
                nodep, onMatchp, m_underCover ? LinearRejectKind::NONE : LinearRejectKind::FAIL,
                currentClockp);
        }

        const std::vector<AstVar*> emptyAttemptLocals;
        const std::vector<AstVar*>& attemptLocals
            = attemptLocalsp ? *attemptLocalsp : emptyAttemptLocals;
        if (isProcessConsAntecedent(implp)) {
            return lowerConsAntecedent(implp, attemptLocals, onMatchp, currentClockp);
        }
        if (isProcessGotoAntecedent(implp) || isProcessNonConsAntecedent(implp)) {
            return lowerOccurrenceRepAntecedent(implp, isProcessNonConsAntecedent(implp),
                                                attemptLocals, onMatchp, currentClockp);
        }

        FileLine* const flp = implp->fileline();
        AstNodeExpr* antecedentp = implp->lhsp()->unlinkFrBack();
        AstNodeExpr* const consequentp = implp->rhsp()->unlinkFrBack();
        if (AstSAnd* const antecedentAndp = VN_CAST(antecedentp, SAnd)) {
            if (!isFiniteAndMatchSequence(antecedentAndp)) {
                antecedentp
                    = conjoinFixedSequences(antecedentAndp->lhsp(), antecedentAndp->rhsp(), flp);
                VL_DO_DANGLING(pushDeletep(antecedentAndp), antecedentAndp);
            }
        }
        const auto lowerConsequent = [&](AstNodeExpr* consequencep, AstNode* branchMatchp,
                                         AstSenItem* sourceClockp) -> AstNode* {
            AstNode* continuationp = nullptr;
            AstFuncRef* const propertyRefp = VN_CAST(consequencep, FuncRef);
            const AstProperty* const nestedPropp
                = propertyRefp ? VN_CAST(propertyRefp->taskp(), Property) : nullptr;
            if (nestedPropp) {
                UASSERT_OBJ(canLowerNestedDisabledProperty(nestedPropp), propertyRefp,
                            "Unsupported property reference reached implication lowering");
                continuationp
                    = lowerNestedDisabledProperty(propertyRefp, branchMatchp, sourceClockp);
                if (!implp->isOverlapped()) {
                    if (sourceClockp) {
                        continuationp = makeMulticlockWait(
                            flp, sourceClockp, /*allowCurrentTick=*/false, continuationp);
                    } else {
                        AstBegin* const delayedp = new AstBegin{flp, "", nullptr, true};
                        delayedp->addStmtsp(
                            new AstDelay{flp, new AstConst{flp, 1U}, /*isCycle=*/true});
                        delayedp->addStmtsp(continuationp);
                        continuationp = delayedp;
                    }
                }
            } else if (AstAbortOn* const abortp = VN_CAST(consequencep, AbortOn)) {
                UASSERT_OBJ(isProcessAbortBody(abortp->propp()), abortp,
                            "Unsupported abort consequent reached process lowering");
                const VAbortKind kind = abortp->kind();
                AstNodeExpr* const condp = abortp->condp()->unlinkFrBack();
                AstNodeExpr* const bodyp = abortp->propp()->unlinkFrBack();
                VL_DO_DANGLING(pushDeletep(abortp), abortp);
                AstNode* loweredp = nullptr;
                if (finiteMultiCycleRepetitionExpr(bodyp)) {
                    loweredp = lowerFiniteMultiCycleRepetitionProperty(
                        bodyp, attemptLocals, sourceClockp, branchMatchp, sourceClockp);
                } else if (VN_IS(bodyp, Implication)) {
                    loweredp = lowerLinearImplicationTree(bodyp, branchMatchp, sourceClockp,
                                                          &attemptLocals, detachedCounterp);
                } else {
                    loweredp = lowerFixedLinearSequence(bodyp, branchMatchp,
                                                        m_underCover ? LinearRejectKind::NONE
                                                                     : LinearRejectKind::FAIL,
                                                        sourceClockp);
                }
                continuationp = lowerProcessAbort(flp, condp, kind, loweredp, sourceClockp);
            } else if (AstSClocked* const clockedp = VN_CAST(consequencep, SClocked)) {
                AstSenItem* const destinationClockp = clockedp->sensesp()->unlinkFrBackWithNext();
                AstNodeExpr* const destinationExprp = clockedp->exprp()->unlinkFrBack();
                SampleClockVisitor{destinationExprp, destinationClockp};
                continuationp
                    = isFinitePropertyControlTree(destinationExprp)
                          ? lowerFinitePropertyControlTree(destinationExprp, destinationClockp,
                                                           attemptLocals, branchMatchp)
                          : lowerLinearImplicationTree(destinationExprp, branchMatchp,
                                                       destinationClockp, attemptLocalsp,
                                                       detachedCounterp);
                if (!sourceClockp || !sourceClockp->sameTree(destinationClockp)) {
                    continuationp = makeMulticlockWait(flp, destinationClockp,
                                                       implp->isOverlapped(), continuationp);
                } else if (!implp->isOverlapped()) {
                    continuationp = makeMulticlockWait(flp, destinationClockp,
                                                       /*allowCurrentTick=*/false, continuationp);
                }
                VL_DO_DANGLING(pushDeletep(destinationClockp), destinationClockp);
                VL_DO_DANGLING(pushDeletep(clockedp), clockedp);
            } else {
                if (finiteExpandedFollowedByExpr(
                        consequencep, static_cast<size_t>(v3Global.opt.assertUnrollLimit()))) {
                    continuationp = lowerFiniteExpandedFollowedByProperty(
                        consequencep, attemptLocals, sourceClockp, branchMatchp);
                } else if (finiteMultiCycleRepetitionExpr(consequencep)) {
                    continuationp = lowerFiniteMultiCycleRepetitionProperty(
                        consequencep, attemptLocals, sourceClockp, branchMatchp, sourceClockp);
                } else {
                    continuationp
                        = isFinitePropertyControlTree(consequencep)
                              ? lowerFinitePropertyControlTree(consequencep, sourceClockp,
                                                               attemptLocals, branchMatchp)
                              : lowerLinearImplicationTree(consequencep, branchMatchp,
                                                           sourceClockp, attemptLocalsp,
                                                           detachedCounterp);
                }
                if (!implp->isOverlapped()) {
                    if (sourceClockp) {
                        continuationp = makeMulticlockWait(
                            flp, sourceClockp, /*allowCurrentTick=*/false, continuationp);
                    } else {
                        AstBegin* const delayedp = new AstBegin{flp, "", nullptr, true};
                        delayedp->addStmtsp(
                            new AstDelay{flp, new AstConst{flp, 1U}, /*isCycle=*/true});
                        delayedp->addStmtsp(continuationp);
                        continuationp = delayedp;
                    }
                }
            }
            return continuationp;
        };
        const LinearRejectKind antReject
            = m_underCover
                  ? LinearRejectKind::NONE
                  : (implp->isFollowedBy() ? LinearRejectKind::FAIL : LinearRejectKind::VACUOUS);
        AstNode* resultp = nullptr;
        if (AstSOr* const orp = VN_CAST(antecedentp, SOr)) {
            std::vector<AstNodeExpr*> branches;
            const auto collectBranches = [&](const auto& self, AstNodeExpr* branchp) -> void {
                if (AstSOr* const subOrp = VN_CAST(branchp, SOr)) {
                    AstNodeExpr* const leftp = subOrp->lhsp()->unlinkFrBack();
                    AstNodeExpr* const rightp = subOrp->rhsp()->unlinkFrBack();
                    VL_DO_DANGLING(pushDeletep(subOrp), subOrp);
                    self(self, leftp);
                    self(self, rightp);
                } else {
                    if (isFixedLinearSequence(branchp)) {
                        branches.push_back(branchp);
                    } else if (isUnboundedLinearRange(branchp)) {
                        branches.push_back(branchp);
                    } else {
                        // Materialize every finite endpoint realization before creating the
                        // sequence-or branch frames. This gives each ranged endpoint its own
                        // payload copy and consequence, exactly like a source-level OR leaf.
                        size_t count = 0;
                        UASSERT_OBJ(finiteRangeExpansionCount(
                                        branchp,
                                        static_cast<size_t>(v3Global.opt.assertUnrollLimit()),
                                        count),
                                    branchp, "Sequence-or branch is not finitely expandable");
                        std::vector<AstNodeExpr*> paths;
                        expandFiniteRangePaths(branchp, paths);
                        VL_DO_DANGLING(pushDeletep(branchp), branchp);
                        branches.insert(branches.end(), paths.begin(), paths.end());
                    }
                }
            };
            collectBranches(collectBranches, orp);
            UASSERT_OBJ(branches.size() >= 2, nodep,
                        "Sequence-or antecedent has fewer than two branches");
            AstBegin* const bodyp = new AstBegin{flp, "", nullptr, true};
            AstFork* const branchForkp = new AstFork{flp, VJoinType::JOIN};
            // Taskify before V3Scope so cycle-delay and handoff state stays in this assertion
            // attempt's automatic branch frame instead of becoming module-shared temporaries.
            branchForkp->immediateStart(true);
            std::vector<AstVar*> branchMatchedVars;
            for (size_t index = 0; index < branches.size(); ++index) {
                AstVar* const matchedp
                    = new AstVar{flp, VVarType::BLOCKTEMP,
                                 "__VsequenceOrMatched" + cvtToStr(index), nodep->findBitDType()};
                matchedp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
                bodyp->addDeclsp(matchedp);
                bodyp->addStmtsp(new AstAssign{flp, new AstVarRef{flp, matchedp, VAccess::WRITE},
                                               new AstConst{flp, AstConst::BitFalse{}}});
                branchMatchedVars.push_back(matchedp);
                AstNodeExpr* const branchp = branches[index];
                const bool last = index + 1 == branches.size();
                AstNode* const continuationp
                    = lowerConsequent(last ? consequentp : consequentp->cloneTree(false),
                                      last ? onMatchp : onMatchp->cloneTree(true),
                                      fixedLinearEndpointClock(branchp, currentClockp));
                branchForkp->addForksp(newLinearOrBranch(flp, branchp, continuationp, matchedp,
                                                         attemptLocals, currentClockp));
            }
            bodyp->addStmtsp(branchForkp);
            if (AstNode* const rejectp = newLinearReject(flp, antReject)) {
                AstNodeExpr* anyMatchedp = nullptr;
                for (AstVar* const matchedp : branchMatchedVars) {
                    AstNodeExpr* const refp = new AstVarRef{flp, matchedp, VAccess::READ};
                    anyMatchedp
                        = anyMatchedp
                              ? static_cast<AstNodeExpr*>(new AstLogOr{flp, anyMatchedp, refp})
                              : refp;
                }
                UASSERT_OBJ(anyMatchedp, nodep, "Sequence-or has no branch match state");
                bodyp->addStmtsp(new AstIf{flp, new AstLogNot{flp, anyMatchedp}, rejectp});
            }
            resultp = bodyp;
        } else {
            if (AstSWithin* const withinp = VN_CAST(antecedentp, SWithin)) {
                validateParallelFlowOut(withinp->lhsp(), withinp->rhsp(), consequentp, "within",
                                        attemptLocals);
            } else if (VN_IS(antecedentp, SAnd) || VN_IS(antecedentp, SIntersect)) {
                validateParallelTreeFlowOut(antecedentp, consequentp, attemptLocals);
            }
            AstNode* const continuationp = lowerConsequent(consequentp, onMatchp, currentClockp);
            if (AstSWithin* const withinp = VN_CAST(antecedentp, SWithin)) {
                AstNode* const endpointp
                    = newRepeatedEndpointFrame(flp, continuationp, attemptLocals);
                resultp = lowerFiniteWithinSequence(
                    withinp, /*startOffset=*/0, ParallelEndpointMode::ALL, endpointp,
                    newLinearReject(flp, antReject), attemptLocals);
            } else if (AstSIntersect* const intersectp = VN_CAST(antecedentp, SIntersect)) {
                AstNode* const endpointp
                    = newRepeatedEndpointFrame(flp, continuationp, attemptLocals);
                resultp = lowerFiniteIntersectSequence(
                    intersectp, /*startOffset=*/0, ParallelEndpointMode::ALL, endpointp,
                    newLinearReject(flp, antReject), attemptLocals);
            } else if (AstSAnd* const andp = VN_CAST(antecedentp, SAnd)) {
                AstNode* const endpointp
                    = newRepeatedEndpointFrame(flp, continuationp, attemptLocals);
                resultp = lowerFiniteAndSequence(andp, /*startOffset=*/0,
                                                 ParallelEndpointMode::ALL, endpointp,
                                                 newLinearReject(flp, antReject), attemptLocals);
            } else if (isMultiEndpointLinearAntecedent(antecedentp)) {
                resultp = lowerRangedAntecedentSequence(antecedentp, continuationp, antReject,
                                                        currentClockp, attemptLocals,
                                                        detachedCounterp);
            } else {
                resultp = lowerFixedLinearSequence(antecedentp, continuationp, antReject,
                                                   currentClockp);
            }
        }
        pushDeletep(implp);
        return resultp;
    }

    static void rebindAttemptLocals(AstNode* rootp,
                                    const std::unordered_map<const AstVar*, AstVar*>& localMap) {
        for (AstNode* siblingp = rootp; siblingp; siblingp = siblingp->nextp()) {
            siblingp->foreach([&](AstVarRef* refp) {
                const auto it = localMap.find(refp->varp());
                if (it != localMap.end()) refp->varp(it->second);
            });
        }
    }

    AstBegin* newLinearOrBranch(FileLine* flp, AstNodeExpr* branchp, AstNode* continuationp,
                                AstVar* branchMatchedp, const std::vector<AstVar*>& attemptLocals,
                                AstSenItem* currentClockp = nullptr) {
        AstBegin* const bodyp = new AstBegin{flp, "", nullptr, true};
        std::unordered_map<const AstVar*, AstVar*> localMap;
        for (AstVar* const localp : attemptLocals) {
            AstVar* const newVarp = new AstVar{localp->fileline(), VVarType::BLOCKTEMP,
                                               m_propVarNames.get(localp), localp->dtypep()};
            copyOriginalName(newVarp, localp);
            newVarp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
            localMap.emplace(localp, newVarp);
            bodyp->addDeclsp(newVarp);
        }
        for (AstVar* const localp : attemptLocals) {
            bodyp->addStmtsp(new AstAssign{flp,
                                           new AstVarRef{flp, localMap.at(localp), VAccess::WRITE},
                                           new AstVarRef{flp, localp, VAccess::READ}});
        }

        rebindAttemptLocals(branchp, localMap);
        rebindAttemptLocals(continuationp, localMap);

        std::vector<AstVar*> branchLocals;
        branchLocals.reserve(attemptLocals.size());
        for (AstVar* const localp : attemptLocals) branchLocals.push_back(localMap.at(localp));

        AstBegin* const matchedp = new AstBegin{flp, "", nullptr, true};
        matchedp->addStmtsp(new AstAssign{flp, new AstVarRef{flp, branchMatchedp, VAccess::WRITE},
                                          new AstConst{flp, AstConst::BitTrue{}}});
        // The outer fork already gives each sequence-or branch an independent process and
        // automatic payload frame. A fixed-linear branch continues at its one endpoint; an
        // unbounded range clones the same continuation for every endpoint it publishes.
        matchedp->addStmtsp(continuationp);
        if (isUnboundedLinearRange(branchp)) {
            bodyp->addStmtsp(lowerRangedAntecedentSequence(
                branchp, matchedp, LinearRejectKind::NONE, currentClockp, branchLocals));
        } else {
            bodyp->addStmtsp(lowerFixedLinearSequence(branchp, matchedp, LinearRejectKind::NONE));
        }
        return bodyp;
    }

    AstNode* newRangedAntecedentEndpoint(FileLine* flp, AstNodeExpr* endpointp,
                                         AstNode* continuationp, AstVar* matchedp,
                                         const std::vector<AstVar*>& attemptLocals,
                                         AstVar* detachedCounterp) {
        AstBegin* const endpointFramep = new AstBegin{flp, "", nullptr, true};
        std::unordered_map<const AstVar*, AstVar*> localMap;
        for (AstVar* const localp : attemptLocals) {
            AstVar* const newVarp = new AstVar{localp->fileline(), VVarType::BLOCKTEMP,
                                               m_propVarNames.get(localp), localp->dtypep()};
            copyOriginalName(newVarp, localp);
            newVarp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
            localMap.emplace(localp, newVarp);
            endpointFramep->addDeclsp(newVarp);
        }
        for (AstVar* const localp : attemptLocals) {
            endpointFramep->addStmtsp(
                new AstAssign{flp, new AstVarRef{flp, localMap.at(localp), VAccess::WRITE},
                              new AstVarRef{flp, localp, VAccess::READ}});
        }
        rebindAttemptLocals(endpointp, localMap);
        rebindAttemptLocals(continuationp, localMap);

        AstBegin* const outcomeBodyp = new AstBegin{flp, "", nullptr, true};
        outcomeBodyp->addStmtsp(new AstAssign{flp, new AstVarRef{flp, matchedp, VAccess::WRITE},
                                              new AstConst{flp, AstConst::BitTrue{}}});
        if (detachedCounterp) {
            outcomeBodyp->addStmtsp(
                new AstAssign{flp, new AstVarRef{flp, detachedCounterp, VAccess::WRITE},
                              new AstAdd{flp, new AstVarRef{flp, detachedCounterp, VAccess::READ},
                                         new AstConst{flp, 1U}}});
        }
        AstBegin* const consequencep = new AstBegin{flp, "", continuationp, true};
        if (detachedCounterp) {
            consequencep->addStmtsp(
                new AstAssign{flp, new AstVarRef{flp, detachedCounterp, VAccess::WRITE},
                              new AstSub{flp, new AstVarRef{flp, detachedCounterp, VAccess::READ},
                                         new AstConst{flp, 1U}}});
        }
        AstFork* const forkp = new AstFork{flp, VJoinType::JOIN_NONE};
        forkp->addForksp(consequencep);
        outcomeBodyp->addStmtsp(forkp);
        endpointFramep->addStmtsp(
            lowerFixedLinearSequence(endpointp, outcomeBodyp, LinearRejectKind::NONE));
        return endpointFramep;
    }

    // A ranged antecedent publishes every successful endpoint. Each endpoint starts an
    // independent consequent process; it must not use the first-success policy of an ordinary
    // ranged consequent.
    AstNode* lowerRangedAntecedentSequence(AstNodeExpr* nodep, AstNode* continuationp,
                                           LinearRejectKind rejectKind, AstSenItem* currentClockp,
                                           const std::vector<AstVar*>& attemptLocals,
                                           AstVar* detachedCounterp = nullptr) {
        AstSExpr* const sexprp = VN_AS(nodep, SExpr);
        FileLine* const flp = sexprp->fileline();
        AstDelay* const delayp = VN_AS(sexprp->delayp(), Delay);
        UASSERT_OBJ(isMultiEndpointLinearAntecedent(sexprp), sexprp,
                    "Ranged antecedent must be a direct linear sequence");
        const unsigned lo = VN_AS(delayp->lhsp(), Const)->toUInt();
        const bool unbounded = delayp->isUnbounded();
        const unsigned hi = unbounded ? 0 : VN_AS(delayp->rhsp(), Const)->toUInt();
        AstNodeExpr* const prefixp
            = sexprp->preExprp()
                  ? sexprp->preExprp()->unlinkFrBack()
                  : static_cast<AstNodeExpr*>(new AstConst{flp, AstConst::BitTrue{}});
        AstNodeExpr* const endpointp = sexprp->exprp()->unlinkFrBack();

        AstBegin* const searchp = new AstBegin{flp, "", nullptr, true};
        AstVar* const matchedp = new AstVar{flp, VVarType::BLOCKTEMP, "__VrangedAntecedentMatched",
                                            nodep->findBitDType()};
        matchedp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
        AstVar* const remainingp
            = new AstVar{flp, VVarType::BLOCKTEMP, "__VrangedAntecedentRemaining",
                         nodep->findBasicDType(VBasicDTypeKwd::UINT32)};
        remainingp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
        searchp->addDeclsp(matchedp);
        searchp->addDeclsp(remainingp);
        searchp->addStmtsp(new AstAssign{flp, new AstVarRef{flp, matchedp, VAccess::WRITE},
                                         new AstConst{flp, AstConst::BitFalse{}}});

        const auto waitTick = [&](AstNode* nextp) -> AstNode* {
            if (currentClockp) {
                return makeMulticlockWait(flp, currentClockp, /*allowCurrentTick=*/false, nextp);
            }
            AstBegin* const delayedp = new AstBegin{flp, "", nullptr, true};
            delayedp->addStmtsp(new AstDelay{flp, new AstConst{flp, 1U}, /*isCycle=*/true});
            delayedp->addStmtsp(nextp);
            return delayedp;
        };

        AstNode* firstEndpointp = newRangedAntecedentEndpoint(
            flp, endpointp->cloneTree(false), continuationp->cloneTree(false), matchedp,
            attemptLocals, detachedCounterp);
        for (unsigned i = 0; i < lo; ++i) firstEndpointp = waitTick(firstEndpointp);
        searchp->addStmtsp(firstEndpointp);
        if (unbounded || hi > lo) {
            if (!unbounded) {
                searchp->addStmtsp(new AstAssign{flp,
                                                 new AstVarRef{flp, remainingp, VAccess::WRITE},
                                                 new AstConst{flp, hi - lo}});
            }
            AstLoop* const loopp = new AstLoop{flp};
            AstNodeExpr* const loopCondp
                = unbounded ? static_cast<AstNodeExpr*>(new AstConst{flp, AstConst::BitTrue{}})
                            : static_cast<AstNodeExpr*>(
                                  new AstNeq{flp, new AstVarRef{flp, remainingp, VAccess::READ},
                                             new AstConst{flp, 0U}});
            loopp->addStmtsp(new AstLoopTest{flp, loopp, loopCondp});
            AstBegin* const nextEndpointp = new AstBegin{flp, "", nullptr, true};
            if (!unbounded) {
                nextEndpointp->addStmtsp(
                    new AstAssign{flp, new AstVarRef{flp, remainingp, VAccess::WRITE},
                                  new AstSub{flp, new AstVarRef{flp, remainingp, VAccess::READ},
                                             new AstConst{flp, 1U}}});
            }
            nextEndpointp->addStmtsp(newRangedAntecedentEndpoint(
                flp, endpointp->cloneTree(false), continuationp->cloneTree(false), matchedp,
                attemptLocals, detachedCounterp));
            loopp->addStmtsp(waitTick(nextEndpointp));
            searchp->addStmtsp(loopp);
        }
        if (!unbounded && rejectKind != LinearRejectKind::NONE) {
            searchp->addStmtsp(
                new AstIf{flp, new AstLogNot{flp, new AstVarRef{flp, matchedp, VAccess::READ}},
                          newLinearReject(flp, rejectKind)});
        }
        VL_DO_DANGLING(pushDeletep(continuationp), continuationp);
        VL_DO_DANGLING(pushDeletep(endpointp), endpointp);
        VL_DO_DANGLING(pushDeletep(sexprp), sexprp);
        return lowerFixedLinearSequence(prefixp, searchp, rejectKind, currentClockp);
    }

    void substituteSequenceCall(AstFuncRef* funcrefp, AstSequence* seqp,
                                AstBegin* const framep = nullptr,
                                std::vector<AstVar*>* const attemptLocalsp = nullptr) {
        // IEEE 1800-2023 16.7 (sequence declarations), 16.8 (sequence instances)
        // Inline the sequence body at the call site, replacing the FuncRef
        AstNodeExpr* bodyExprp = getSequenceBodyExprp(seqp);
        UASSERT_OBJ(bodyExprp, funcrefp, "Sequence has no body expression");
        // Clone the body expression since the sequence may be referenced multiple times
        AstNodeExpr* clonedp = bodyExprp->cloneTree(false);
        // Build substitution map, then do a single traversal to replace all formals
        // (textual substitution per IEEE 16.8.2).
        const V3TaskConnects tconnects = V3Task::taskConnects(funcrefp, seqp->stmtsp());
        std::unordered_map<const AstVar*, AstNodeExpr*> portMap;
        std::unordered_map<const AstVar*, AstVar*> localFormalMap;
        AstNode* callInitsp = nullptr;
        for (const auto& tconnect : tconnects) {
            const AstVar* const formalp = tconnect.first;
            if (formalp->svaLocalFormal()) {
                AstVar* const capturedp
                    = new AstVar{formalp->fileline(), VVarType::BLOCKTEMP,
                                 m_propVarNames.get(formalp), formalp->dtypep()};
                copyOriginalName(capturedp, formalp);
                capturedp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
                localFormalMap[formalp] = capturedp;
                if (framep) {
                    framep->addDeclsp(capturedp);
                } else {
                    m_dynamicPropLocals.push_back(capturedp);
                }
                if (attemptLocalsp) attemptLocalsp->push_back(capturedp);
                callInitsp = AstNode::addNextNull(
                    callInitsp,
                    new AstAssign{funcrefp->fileline(),
                                  new AstVarRef{funcrefp->fileline(), capturedp, VAccess::WRITE},
                                  tconnect.second->exprp()->cloneTree(false)});
            } else {
                portMap[formalp] = tconnect.second->exprp();
            }
        }
        // A sequence-local variable belongs to each evaluation attempt (IEEE 1800-2023
        // 16.10). Keep it in the same automatic frame as the process-based sequence lowering;
        // a module temporary would alias overlapping attempts.
        std::unordered_map<const AstVar*, AstVar*> localVarMap;
        for (AstNode* stmtp = seqp->stmtsp(); stmtp; stmtp = stmtp->nextp()) {
            if (AstVar* const varp = VN_CAST(stmtp, Var)) {
                if (!varp->isIO()) {
                    AstVar* const newVarp = new AstVar{varp->fileline(), VVarType::BLOCKTEMP,
                                                       m_propVarNames.get(varp), varp->dtypep()};
                    copyOriginalName(newVarp, varp);
                    newVarp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
                    localVarMap[varp] = newVarp;
                    if (framep) {
                        framep->addDeclsp(newVarp);
                    } else {
                        m_dynamicPropLocals.push_back(newVarp);
                    }
                    if (attemptLocalsp) attemptLocalsp->push_back(newVarp);
                }
            }
        }
        const auto substituteRefs = [&](AstNode* rootp) {
            for (AstNode* siblingp = rootp; siblingp; siblingp = siblingp->nextp()) {
                siblingp->foreach([&](AstVarRef* refp) {
                    const auto localFormalIt = localFormalMap.find(refp->varp());
                    if (localFormalIt != localFormalMap.end()) {
                        refp->varp(localFormalIt->second);
                        return;
                    }
                    const auto portIt = portMap.find(refp->varp());
                    if (portIt != portMap.end()) {
                        refp->replaceWith(portIt->second->cloneTree(false));
                        VL_DO_DANGLING(pushDeletep(refp), refp);
                        return;
                    }
                    const auto localIt = localVarMap.find(refp->varp());
                    if (localIt != localVarMap.end()) refp->varp(localIt->second);
                });
            }
        };
        if (AstVarRef* const rootRefp = VN_CAST(clonedp, VarRef)) {
            const auto localFormalIt = localFormalMap.find(rootRefp->varp());
            const auto portIt = portMap.find(rootRefp->varp());
            if (localFormalIt != localFormalMap.end()) {
                rootRefp->varp(localFormalIt->second);
            } else if (portIt != portMap.end()) {
                clonedp = portIt->second->cloneTree(false);
                VL_DO_DANGLING(pushDeletep(rootRefp), rootRefp);
            } else {
                const auto localIt = localVarMap.find(rootRefp->varp());
                if (localIt != localVarMap.end()) rootRefp->varp(localIt->second);
            }
        } else {
            substituteRefs(clonedp);
        }
        // A sequence-local initializer executes when this sequence instance starts, not when an
        // enclosing property attempt starts. Turn it into a zero-delay leading sequence element
        // so fixed-linear continuation lowering retains that call-site position through nested
        // sequences, implication consequents, and delayed continuations.
        for (AstNode* stmtp = seqp->stmtsp(); stmtp; stmtp = stmtp->nextp()) {
            if (!VN_IS(stmtp, InitialStaticStmt) && !VN_IS(stmtp, InitialAutomaticStmt)) continue;
            bool explicitInitializer = false;
            stmtp->foreach([&](const AstAssign* assignp) {
                if (!VN_IS(assignp->rhsp(), CReset)) explicitInitializer = true;
            });
            AstNode* const initWrapperp = stmtp->cloneTree(false);
            substituteRefs(initWrapperp);
            AstNode* initp = nullptr;
            if (AstInitialStaticStmt* const staticp = VN_CAST(initWrapperp, InitialStaticStmt)) {
                initp = staticp->stmtsp()->unlinkFrBackWithNext();
            } else {
                AstInitialAutomaticStmt* const automaticp
                    = VN_AS(initWrapperp, InitialAutomaticStmt);
                initp = automaticp->stmtsp()->unlinkFrBackWithNext();
            }
            pushDeletep(initWrapperp);
            if (explicitInitializer || framep) {
                callInitsp = AstNode::addNextNull(callInitsp, initp);
            } else if (initp) {
                m_dynamicPropInits.push_back(initp);
            }
        }
        if (callInitsp) {
            FileLine* const flp = funcrefp->fileline();
            AstExprStmt* const prologuep
                = new AstExprStmt{flp, callInitsp, new AstConst{flp, AstConst::BitTrue{}}};
            AstSClocked* effectiveClockp = VN_CAST(clonedp, SClocked);
            while (effectiveClockp && VN_IS(effectiveClockp->exprp(), SClocked)) {
                effectiveClockp = VN_AS(effectiveClockp->exprp(), SClocked);
            }
            if (effectiveClockp) {
                AstNodeExpr* const bodyp = effectiveClockp->exprp()->unlinkFrBack();
                effectiveClockp->exprp(new AstSExpr{
                    flp, prologuep, new AstDelay{flp, new AstConst{flp, 0U}, /*isCycle=*/true},
                    bodyp});
            } else {
                clonedp = new AstSExpr{flp, prologuep,
                                       new AstDelay{flp, new AstConst{flp, 0U}, /*isCycle=*/true},
                                       clonedp};
            }
        }
        clonedp = VN_AS(
            V3Width::widthParamsLateEdit(clonedp, /*suppressWarnings=*/!seqp->untypedBodyp()),
            NodeExpr);
        for (const auto& tconnect : tconnects) {
            pushDeletep(tconnect.second->exprp()->unlinkFrBack());
        }
        // Replace the FuncRef with the inlined body
        funcrefp->replaceWith(clonedp);
        VL_DO_DANGLING(pushDeletep(funcrefp), funcrefp);
        // Clear referenced flag; sequences with isReferenced==false are deleted in assertPreAll
        seqp->isReferenced(false);
    }

    void substituteAllSequenceCalls(AstNode* rootp, AstBegin* const framep = nullptr,
                                    std::vector<AstVar*>* const attemptLocalsp = nullptr) {
        bool changed = true;
        while (changed) {
            changed = false;
            rootp->foreach([&](AstFuncRef* funcrefp) {
                if (changed) return;
                if (AstSequence* const seqp = VN_CAST(funcrefp->taskp(), Sequence)) {
                    substituteSequenceCall(funcrefp, seqp, framep, attemptLocalsp);
                    changed = true;
                }
            });
        }
    }

    static bool canInlineNestedPropertyExpr(const AstProperty* propp,
                                            std::set<const AstProperty*>& visiting) {
        if (propp->recursive() || !visiting.emplace(propp).second) return false;
        const AstPropSpec* const specp = getPropertyExprp(propp);
        bool supported = specp && !specp->sensesp() && !specp->disablep()
                         && specp->propStrength() == VPropStrength::DEFAULT;
        for (const AstNode* stmtp = propp->stmtsp(); supported && stmtp; stmtp = stmtp->nextp()) {
            if (const AstVar* const varp = VN_CAST(stmtp, Var)) {
                if (!varp->isIO() || varp->svaLocalFormal()) supported = false;
            }
        }
        if (supported) {
            specp->propp()->foreach([&](const AstFuncRef* refp) {
                if (!supported) return;
                if (const AstProperty* const nestedp = VN_CAST(refp->taskp(), Property)) {
                    supported = canInlineNestedPropertyExpr(nestedp, visiting);
                }
            });
        }
        visiting.erase(propp);
        return supported;
    }

    static bool canInlineNestedPropertyExpr(const AstProperty* propp) {
        std::set<const AstProperty*> visiting;
        return canInlineNestedPropertyExpr(propp, visiting);
    }

    static bool canInstantiateNestedSequenceExpr(const AstSequence* const seqp,
                                                 std::set<const AstSequence*>& visiting) {
        if (!visiting.emplace(seqp).second) return false;
        const AstNodeExpr* const bodyp = getSequenceBodyExprp(seqp);
        bool supported = bodyp
                         && (isFixedLinearSequence(bodyp) || isFiniteRangedLinearSequence(bodyp))
                         && !bodyp->exists([](const AstSClocked*) { return true; });
        if (supported) {
            bodyp->foreach([&](const AstFuncRef* const refp) {
                if (!supported) return;
                if (const AstSequence* const nestedp = VN_CAST(refp->taskp(), Sequence)) {
                    supported = canInstantiateNestedSequenceExpr(nestedp, visiting);
                } else if (VN_IS(refp->taskp(), Property)) {
                    supported = false;
                }
            });
        }
        visiting.erase(seqp);
        return supported;
    }

    static bool canInstantiateNestedSequenceExpr(const AstSequence* const seqp) {
        std::set<const AstSequence*> visiting;
        return canInstantiateNestedSequenceExpr(seqp, visiting);
    }

    static bool canInstantiateNestedPropertyExpr(const AstProperty* const propp,
                                                 std::set<const AstProperty*>& visiting) {
        if (propp->recursive() || !visiting.emplace(propp).second) return false;
        const AstPropSpec* const specp = getPropertyExprp(propp);
        bool supported = specp && !specp->sensesp() && !specp->disablep()
                         && specp->propStrength() == VPropStrength::DEFAULT
                         && isFixedLinearSequence(VN_AS(specp->propp(), NodeExpr));
        const AstFuncRef* const rootRefp = specp ? VN_CAST(specp->propp(), FuncRef) : nullptr;
        if (supported) {
            specp->propp()->foreach([&](const AstFuncRef* const refp) {
                if (!supported) return;
                if (const AstSequence* const seqp = VN_CAST(refp->taskp(), Sequence)) {
                    supported = canInstantiateNestedSequenceExpr(seqp);
                } else if (const AstProperty* const nestedp = VN_CAST(refp->taskp(), Property)) {
                    // A direct wrapper call has one activation point and therefore one precise
                    // place for local-input capture and declaration initialization. Property
                    // calls below operators require the general property-outcome scheduler.
                    supported
                        = refp == rootRefp && canInstantiateNestedPropertyExpr(nestedp, visiting);
                }
            });
        }
        visiting.erase(propp);
        return supported;
    }

    static bool canInstantiateNestedPropertyExpr(const AstProperty* const propp) {
        std::set<const AstProperty*> visiting;
        return canInstantiateNestedPropertyExpr(propp, visiting);
    }

    AstPropSpec* cloneNestedPropertySpec(AstFuncRef* const funcrefp,
                                         const AstProperty* const propp,
                                         AstBegin* const framep = nullptr,
                                         AstNode** const initpp = nullptr,
                                         std::vector<AstVar*>* const attemptLocalsp = nullptr) {
        AstPropSpec* const specp = getPropertyExprp(propp);
        UASSERT_OBJ(specp, funcrefp, "Property has no body PropSpec");
        AstPropSpec* clonedp = specp->cloneTree(false);
        const V3TaskConnects tconnects = V3Task::taskConnects(funcrefp, propp->stmtsp());
        std::unordered_map<const AstVar*, AstNodeExpr*> portMap;
        std::unordered_map<const AstVar*, AstVar*> localFormalMap;
        for (const auto& tconnect : tconnects) {
            const AstVar* const formalp = tconnect.first;
            if (formalp->svaLocalFormal()) {
                UASSERT_OBJ(framep && initpp, funcrefp,
                            "Nested local formal has no activation frame");
                AstVar* const capturedp
                    = new AstVar{formalp->fileline(), VVarType::BLOCKTEMP,
                                 m_propVarNames.get(formalp), formalp->dtypep()};
                copyOriginalName(capturedp, formalp);
                capturedp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
                framep->addDeclsp(capturedp);
                if (attemptLocalsp) attemptLocalsp->push_back(capturedp);
                localFormalMap[formalp] = capturedp;
                *initpp = AstNode::addNextNull(
                    *initpp,
                    new AstAssign{funcrefp->fileline(),
                                  new AstVarRef{funcrefp->fileline(), capturedp, VAccess::WRITE},
                                  tconnect.second->exprp()->cloneTree(false)});
            } else {
                portMap[formalp] = tconnect.second->exprp();
            }
        }

        std::unordered_map<const AstVar*, AstVar*> localVarMap;
        for (AstNode* stmtp = propp->stmtsp(); stmtp; stmtp = stmtp->nextp()) {
            AstVar* const varp = VN_CAST(stmtp, Var);
            if (!varp || varp->isIO()) continue;
            UASSERT_OBJ(framep && initpp, funcrefp,
                        "Nested property local has no activation frame");
            AstVar* const localp = new AstVar{varp->fileline(), VVarType::BLOCKTEMP,
                                              m_propVarNames.get(varp), varp->dtypep()};
            copyOriginalName(localp, varp);
            localp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
            framep->addDeclsp(localp);
            if (attemptLocalsp) attemptLocalsp->push_back(localp);
            localVarMap[varp] = localp;
        }

        const auto substituteRefs = [&](AstNode* const rootp) {
            rootp->foreach([&](AstVarRef* const refp) {
                const auto localFormalIt = localFormalMap.find(refp->varp());
                if (localFormalIt != localFormalMap.end()) {
                    refp->varp(localFormalIt->second);
                    return;
                }
                const auto portIt = portMap.find(refp->varp());
                if (portIt != portMap.end()) {
                    refp->replaceWith(portIt->second->cloneTree(false));
                    VL_DO_DANGLING(pushDeletep(refp), refp);
                    return;
                }
                const auto localIt = localVarMap.find(refp->varp());
                if (localIt != localVarMap.end()) refp->varp(localIt->second);
            });
        };
        substituteRefs(clonedp);
        // Instantiate nested properties only after this call site's formal values have been
        // substituted. A process-owned activation frame can then give every nested local and
        // local input its own storage; the static expression path remains restricted to
        // payload-free textual substitution.
        if (framep) {
            substituteAllNestedPropertyActivations(clonedp, framep, attemptLocalsp);
            substituteAllSequenceCalls(clonedp, framep, attemptLocalsp);
        } else {
            substituteAllNestedPropertyExprs(clonedp);
        }
        if (framep) {
            for (AstNode* stmtp = propp->stmtsp(); stmtp; stmtp = stmtp->nextp()) {
                if (!VN_IS(stmtp, InitialStaticStmt) && !VN_IS(stmtp, InitialAutomaticStmt)) {
                    continue;
                }
                AstNode* const initWrapperp = stmtp->cloneTree(false);
                substituteRefs(initWrapperp);
                AstNode* initp = nullptr;
                if (AstInitialStaticStmt* const staticp
                    = VN_CAST(initWrapperp, InitialStaticStmt)) {
                    initp = staticp->stmtsp()->unlinkFrBackWithNext();
                } else {
                    AstInitialAutomaticStmt* const automaticp
                        = VN_AS(initWrapperp, InitialAutomaticStmt);
                    initp = automaticp->stmtsp()->unlinkFrBackWithNext();
                }
                pushDeletep(initWrapperp);
                if (initp) *initpp = AstNode::addNextNull(*initpp, initp);
            }
        }
        clonedp = VN_AS(
            V3Width::widthParamsLateEdit(clonedp, /*suppressWarnings=*/!propp->untypedBodyp()),
            PropSpec);
        for (const auto& tconnect : tconnects) {
            pushDeletep(tconnect.second->exprp()->unlinkFrBack());
        }
        return clonedp;
    }

    void substituteNestedPropertyActivation(AstFuncRef* const funcrefp,
                                            const AstProperty* const propp, AstBegin* const framep,
                                            std::vector<AstVar*>* const attemptLocalsp = nullptr) {
        UASSERT_OBJ(canInstantiateNestedPropertyExpr(propp), funcrefp,
                    "Unsupported nested property reached activation instantiation");
        AstNode* initsp = nullptr;
        AstPropSpec* const instancep
            = cloneNestedPropertySpec(funcrefp, propp, framep, &initsp, attemptLocalsp);
        UASSERT_OBJ(!instancep->sensesp() && !instancep->disablep(), instancep,
                    "Activation-inline property retained a clock or disable condition");
        AstNodeExpr* clonedp = VN_AS(instancep->propp()->unlinkFrBack(), NodeExpr);
        VL_DO_DANGLING(pushDeletep(instancep), instancep);
        if (initsp) {
            FileLine* const flp = funcrefp->fileline();
            AstExprStmt* const prologuep
                = new AstExprStmt{flp, initsp, new AstConst{flp, AstConst::BitTrue{}}};
            clonedp = new AstSExpr{flp, prologuep,
                                   new AstDelay{flp, new AstConst{flp, 0U}, /*isCycle=*/true},
                                   clonedp};
        }
        funcrefp->replaceWith(clonedp);
        VL_DO_DANGLING(pushDeletep(funcrefp), funcrefp);
    }

    void substituteAllNestedPropertyActivations(AstNode* const rootp, AstBegin* const framep,
                                                std::vector<AstVar*>* const attemptLocalsp
                                                = nullptr) {
        while (true) {
            AstFuncRef* nestedRefp = nullptr;
            rootp->foreach([&](AstFuncRef* const refp) {
                if (nestedRefp) return;
                const AstProperty* const propp = VN_CAST(refp->taskp(), Property);
                if (propp && canInstantiateNestedPropertyExpr(propp)) nestedRefp = refp;
            });
            if (!nestedRefp) return;
            substituteNestedPropertyActivation(nestedRefp, VN_AS(nestedRefp->taskp(), Property),
                                               framep, attemptLocalsp);
        }
    }

    void substituteNestedPropertyExpr(AstFuncRef* funcrefp, const AstProperty* propp) {
        AstPropSpec* const instancep = cloneNestedPropertySpec(funcrefp, propp);
        UASSERT_OBJ(!instancep->sensesp() && !instancep->disablep(), instancep,
                    "Expression-inline property retained a clock or disable condition");
        AstNodeExpr* const clonedp = VN_AS(instancep->propp()->unlinkFrBack(), NodeExpr);
        VL_DO_DANGLING(pushDeletep(instancep), instancep);
        funcrefp->replaceWith(clonedp);
        VL_DO_DANGLING(pushDeletep(funcrefp), funcrefp);
    }

    void substituteAllNestedPropertyExprs(AstNode* rootp) {
        while (true) {
            AstFuncRef* nestedRefp = nullptr;
            rootp->foreach([&](AstFuncRef* refp) {
                if (nestedRefp) return;
                const AstProperty* const propp = VN_CAST(refp->taskp(), Property);
                if (propp && canInlineNestedPropertyExpr(propp)) nestedRefp = refp;
            });
            if (!nestedRefp) return;
            substituteNestedPropertyExpr(nestedRefp, VN_AS(nestedRefp->taskp(), Property));
        }
    }

    AstPropSpec* substitutePropertyCall(AstPropSpec* nodep) {
        if (AstFuncRef* const funcrefp = VN_CAST(nodep->propp(), FuncRef)) {
            if (const AstProperty* const propp = VN_CAST(funcrefp->taskp(), Property)) {
                AstPropSpec* propExprp = getPropertyExprp(propp);
                // Clone before substituting nested calls. Mutating the declaration would make a
                // later call reuse the first call site's automatic locals and leave references to
                // a frame that may already have gone out of scope.
                propExprp = propExprp->cloneTree(false);
                const size_t dynamicInitBegin = m_dynamicPropInits.size();
                // Build substitution maps for formal arguments and property-local
                // variables, then perform a single foreach to apply all replacements.
                // Map port vars to their actual argument expressions
                const V3TaskConnects tconnects = V3Task::taskConnects(funcrefp, propp->stmtsp());
                std::unordered_map<const AstVar*, AstNodeExpr*> portMap;
                std::unordered_map<const AstVar*, AstVar*> localFormalMap;
                std::vector<AstNode*> propertyFormalInitsp;
                for (const auto& tconnect : tconnects) {
                    const AstVar* const formalp = tconnect.first;
                    if (formalp->svaLocalFormal()) {
                        AstVar* const capturedp
                            = new AstVar{formalp->fileline(), VVarType::BLOCKTEMP,
                                         m_propVarNames.get(formalp), formalp->dtypep()};
                        copyOriginalName(capturedp, formalp);
                        capturedp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
                        localFormalMap[formalp] = capturedp;
                        m_dynamicPropLocals.push_back(capturedp);
                        propertyFormalInitsp.push_back(new AstAssign{
                            funcrefp->fileline(),
                            new AstVarRef{funcrefp->fileline(), capturedp, VAccess::WRITE},
                            tconnect.second->exprp()->cloneTree(false)});
                    } else {
                        portMap[formalp] = tconnect.second->exprp();
                    }
                }
                m_dynamicPropInits.insert(m_dynamicPropInits.begin() + dynamicInitBegin,
                                          propertyFormalInitsp.begin(),
                                          propertyFormalInitsp.end());

                // Promote property-local variables (non-port vars, IEEE 16.10) to temps. A
                // process-matched implication owns automatic locals in its attempt frame;
                // payload-free fixed-delay NFA lowering may retain the module-temp/$past path.
                const bool dynamicPayload
                    = !m_dynamicPropLocals.empty()
                      || propExprp->exists([](const AstFuncRef* refp) {
                             return VN_IS(refp->taskp(), Property)
                                    || VN_IS(refp->taskp(), Sequence);
                         })
                      || hasSequenceMatchItems(VN_AS(propExprp->propp(), NodeExpr))
                      || isProcessMatchSpec(propExprp) || isProcessFirstMatchSpec(propExprp)
                      || isProcessFirstMatchConsequentSpec(propExprp)
                      || isProcessFirstMatchAntecedentSpec(propExprp)
                      || isProcessFiniteWithinSpec(propExprp)
                      || isProcessFiniteWithinAntecedentSpec(propExprp)
                      || isProcessFiniteAndSpec(propExprp)
                      || isProcessFiniteAndAntecedentSpec(propExprp)
                      || isProcessFiniteIntersectSpec(propExprp)
                      || isProcessFiniteIntersectAntecedentSpec(propExprp)
                      || isProcessRangedFollowedBySpec(propExprp)
                      || isProcessOccurrenceFollowedBySpec(propExprp)
                      || isProcessOccurrenceSuffixFollowedBySpec(propExprp)
                      || isProcessFiniteExpandedFollowedBySpec(propExprp)
                      || isProcessThroughoutGotoSpec(propExprp)
                      || isProcessMaterializedThroughoutSpec(propExprp)
                      || isProcessBoundedAlwaysConsequentSpec(propExprp)
                      || isProcessBoundedAlwaysSpec(propExprp)
                      || isProcessNexttimeConsequentSpec(propExprp)
                      || isProcessLivenessPropertyBinaryConsequentSpec(propExprp)
                      || isProcessFixedPropertyBinary(VN_AS(propExprp->propp(), NodeExpr))
                      || isProcessBareSequenceSpec(propExprp)
                      || isProcessMultiEndpointSpec(propExprp)
                      || isProcessConsAntecedentSpec(propExprp)
                      || isProcessGotoAntecedentSpec(propExprp)
                      || isProcessNonConsAntecedentSpec(propExprp)
                      || isProcessDirectNonConsRangeSpec(propExprp)
                      || isProcessDirectOccurrenceRangeSuffixSpec(propExprp)
                      || isProcessLinearOrSpec(propExprp)
                      || isFinitePropertyControlTree(VN_AS(propExprp->propp(), NodeExpr))
                      || isProcessUnboundedRepeatedRangePropertySpec(propExprp)
                      || unboundedMultiCycleRepetition(propExprp)
                      || unboundedBranchingMultiCycleRepetition(propExprp);
                std::unordered_map<const AstVar*, AstVar*> localVarMap;
                for (AstNode* stmtp = propp->stmtsp(); stmtp; stmtp = stmtp->nextp()) {
                    if (AstVar* const varp = VN_CAST(stmtp, Var)) {
                        if (!varp->isIO()) {
                            const string newName = m_propVarNames.get(varp);
                            AstVar* const newVarp = new AstVar{
                                varp->fileline(),
                                dynamicPayload ? VVarType::BLOCKTEMP : VVarType::MODULETEMP,
                                newName, varp->dtypep()};
                            copyOriginalName(newVarp, varp);
                            newVarp->lifetime(dynamicPayload ? VLifetime::AUTOMATIC_EXPLICIT
                                                             : VLifetime::STATIC_EXPLICIT);
                            if (dynamicPayload) {
                                m_dynamicPropLocals.push_back(newVarp);
                            } else {
                                m_modp->addStmtsp(newVarp);
                            }
                            localVarMap[varp] = newVarp;
                        }
                    }
                }

                if (dynamicPayload) {
                    std::vector<AstNode*> propertyInitsp;
                    for (AstNode* stmtp = propp->stmtsp(); stmtp; stmtp = stmtp->nextp()) {
                        AstNode* initWrapperp = nullptr;
                        if (VN_IS(stmtp, InitialStaticStmt)
                            || VN_IS(stmtp, InitialAutomaticStmt)) {
                            initWrapperp = stmtp->cloneTree(false);
                        }
                        if (!initWrapperp) continue;
                        AstNode* initp = nullptr;
                        if (AstInitialStaticStmt* const staticp
                            = VN_CAST(initWrapperp, InitialStaticStmt)) {
                            initp = staticp->stmtsp()->unlinkFrBackWithNext();
                        } else {
                            AstInitialAutomaticStmt* const automaticp
                                = VN_AS(initWrapperp, InitialAutomaticStmt);
                            initp = automaticp->stmtsp()->unlinkFrBackWithNext();
                        }
                        pushDeletep(initWrapperp);
                        if (initp) propertyInitsp.push_back(initp);
                    }
                    m_dynamicPropInits.insert(m_dynamicPropInits.begin() + dynamicInitBegin
                                                  + propertyFormalInitsp.size(),
                                              propertyInitsp.begin(), propertyInitsp.end());
                }

                // Single traversal: substitute ports and update local var references
                const auto substitutePropertyRefs = [&](AstNode* rootp) {
                    for (AstNode* siblingp = rootp; siblingp; siblingp = siblingp->nextp()) {
                        siblingp->foreach([&](AstVarRef* refp) {
                            const auto localFormalIt = localFormalMap.find(refp->varp());
                            if (localFormalIt != localFormalMap.end()) {
                                refp->varp(localFormalIt->second);
                                return;
                            }
                            const auto portIt = portMap.find(refp->varp());
                            if (portIt != portMap.end()) {
                                refp->replaceWith(portIt->second->cloneTree(false));
                                VL_DO_DANGLING(pushDeletep(refp), refp);
                                return;
                            }
                            const auto localIt = localVarMap.find(refp->varp());
                            if (localIt != localVarMap.end()) refp->varp(localIt->second);
                        });
                    }
                };
                const auto checkPropertyRefs = [&](AstNode* rootp) {
                    for (const AstNode* siblingp = rootp; siblingp; siblingp = siblingp->nextp()) {
                        siblingp->foreach([&](const AstVarRef* refp) {
                            UASSERT_OBJ(!localVarMap.count(refp->varp()), refp,
                                        "Unsubstituted property-local reference");
                        });
                    }
                };
                substitutePropertyRefs(propExprp);
                for (size_t i = dynamicInitBegin; i < m_dynamicPropInits.size(); ++i) {
                    substitutePropertyRefs(m_dynamicPropInits[i]);
                }
                // A direct forwarding property must likewise wait until this layer's actuals are
                // present.  Attach the root temporarily because replaceWith() requires an owner.
                AstProperty* const holderp
                    = new AstProperty{propExprp->fileline(), "__VpropertyInline", propExprp};
                propExprp = substitutePropertyCall(propExprp);
                propExprp->unlinkFrBack();
                pushDeletep(holderp);
                // Nested unclocked property expressions are specialized only after the outer
                // actuals have been substituted.  Doing this in declaration order would width
                // an inner untyped formal against the outer declaration's width-zero placeholder
                // instead of the original call-site value.
                substituteAllNestedPropertyExprs(propExprp);
                substituteAllSequenceCalls(propExprp);
                checkPropertyRefs(propExprp);
                for (size_t i = dynamicInitBegin; i < m_dynamicPropInits.size(); ++i) {
                    checkPropertyRefs(m_dynamicPropInits[i]);
                }

                propExprp = VN_AS(
                    V3Width::widthParamsLateEdit(propExprp,
                                                 /*suppressWarnings=*/!propp->untypedBodyp()),
                    PropSpec);

                // Clean up argument expressions
                for (const auto& tconnect : tconnects) {
                    pushDeletep(tconnect.second->exprp()->unlinkFrBack());
                }

                // Handle case with 2 disable iff statement (IEEE 1800-2023 16.12.1)
                if (nodep->disablep() && propExprp->disablep()) {
                    nodep->v3error("disable iff expression before property call and in its "
                                   "body is not legal");
                    pushDeletep(propExprp->disablep()->unlinkFrBack());
                }
                // If disable iff is in outer property, move it to inner
                if (nodep->disablep()) {
                    AstNodeExpr* const disablep = nodep->disablep()->unlinkFrBack();
                    propExprp->disablep(disablep);
                }

                if (nodep->sensesp() && propExprp->sensesp()) {
                    nodep->v3warn(E_UNSUPPORTED,
                                  "Unsupported: Clock event before property call and in its body");
                    pushDeletep(propExprp->sensesp()->unlinkFrBack());
                }
                // If clock event is in outer property, move it to inner
                if (nodep->sensesp()) {
                    AstSenItem* const sensesp = nodep->sensesp();
                    sensesp->unlinkFrBack();
                    propExprp->sensesp(sensesp);
                }

                // Now substitute property reference with property body
                nodep->replaceWith(propExprp);
                VL_DO_DANGLING(pushDeletep(nodep), nodep);
                return propExprp;
            }
        }
        return nodep;
    }

    // VISITORS
    //========== Statements
    void visit(AstClocking* const nodep) override {
        VL_RESTORER(m_clockingp);
        m_clockingp = nodep;
        UINFO(8, "   CLOCKING" << nodep);
        if (nodep->isDefault()) {
            if (m_defaultClockingp) {
                nodep->v3error("Only one default clocking block allowed per module"
                               " (IEEE 1800-2023 14.12)");
            } else {
                m_defaultClockingp = nodep;
                m_defaultClkEvtVarp = nodep->ensureEventp();
            }
        }
        iterateChildren(nodep);
        if (nodep->eventp()) nodep->addNextHere(nodep->eventp()->unlinkFrBack());
        VL_DO_DANGLING(pushDeletep(nodep->unlinkFrBack()), nodep);
    }
    void visit(AstModportClockingRef* const nodep) override {
        // It has to be converted to a list of ModportClockingVarRefs,
        // because clocking blocks are removed in this pass
        for (AstNode* itemp = nodep->clockingp()->itemsp(); itemp; itemp = itemp->nextp()) {
            if (const AstClockingItem* citemp = VN_CAST(itemp, ClockingItem)) {
                if (AstVar* const varp
                    = citemp->varp() ? citemp->varp() : VN_AS(citemp->user1p(), Var)) {
                    AstModportVarRef* const modVarp = new AstModportVarRef{
                        nodep->fileline(), varp->name(), citemp->direction()};
                    modVarp->varp(varp);
                    nodep->addNextHere(modVarp);
                }
            }
        }
        VL_DO_DANGLING(pushDeletep(nodep->unlinkFrBack()), nodep);
    }
    void visit(AstClockingItem* const nodep) override {
        // Get a ref to the sampled/driven variable
        AstVar* const varp = nodep->varp();
        if (!varp) {
            // Unused item
            return;
        }
        FileLine* const flp = nodep->fileline();
        V3Const::constifyEdit(nodep->skewp());
        if (!VN_IS(nodep->skewp(), Const)) {
            nodep->skewp()->v3error("Skew must be constant (IEEE 1800-2023 14.4)");
            return;
        }
        AstConst* const skewp = VN_AS(nodep->skewp(), Const);
        if (skewp->num().isNegative()) skewp->v3error("Skew cannot be negative");
        AstNodeExpr* const exprp = nodep->exprp();
        varp->name(m_clockingp->name() + "__DOT__" + varp->name());
        m_clockingp->addNextHere(varp->unlinkFrBack());
        nodep->user1p(varp);
        varp->user1p(nodep);
        if (nodep->direction() == VDirection::OUTPUT) {
            exprp->foreach([](const AstNodeVarRef* varrefp) {
                // Prevent confusing BLKANDNBLK warnings on clockvars due to generated assignments
                varrefp->fileline()->warnOff(V3ErrorCode::BLKANDNBLK, true);
            });
            AstVarRef* const skewedReadRefp = new AstVarRef{flp, varp, VAccess::READ};
            skewedReadRefp->user1(true);
            // Initialize the clockvar
            AstVarRef* const skewedWriteRefp = new AstVarRef{flp, varp, VAccess::WRITE};
            skewedWriteRefp->user1(true);
            AstInitialStatic* const initClockvarp = new AstInitialStatic{
                flp, new AstAssign{flp, skewedWriteRefp, exprp->cloneTreePure(false)}};
            m_modp->addStmtsp(initClockvarp);
            // A synchronous drive must update the signal even if its value matches the last
            // drive. Conversely, a cycle without a write must leave procedural signal changes
            // intact (IEEE 1800-2023 14.16.2).
            AstVar* const pendingVarp
                = new AstVar{flp, VVarType::MODULETEMP, "__Vclocking_pending__" + varp->name(),
                             nodep->findBitDType()};
            pendingVarp->lifetime(VLifetime::STATIC_EXPLICIT);
            m_modp->addStmtsp(pendingVarp);
            m_clockingPendingVarps.emplace(varp, pendingVarp);
            AstAssign* const assignp
                = new AstAssign{flp, exprp->cloneTreePure(false), skewedReadRefp};
            AstIf* const ifp
                = new AstIf{flp, new AstVarRef{flp, pendingVarp, VAccess::READ},
                            new AstAssign{flp, new AstVarRef{flp, pendingVarp, VAccess::WRITE},
                                          new AstConst{flp, AstConst::BitFalse{}}}};
            // Consume the write before the output skew suspends this process. A later write
            // must remain pending for the next clocking event.
            ifp->addThensp(assignp);
            if (skewp->isZero()) {
                // Drive the var in Re-NBA (IEEE 1800-2023 14.16)
                AstSenTree* senTreep
                    = new AstSenTree{flp, m_clockingp->sensesp()->cloneTree(false)};
                senTreep->addSensesp(new AstSenItem{
                    flp, VEdgeType::ET_CHANGED, new AstVarRef{flp, pendingVarp, VAccess::READ}});
                AstCMethodHard* const trigp = new AstCMethodHard{
                    nodep->fileline(),
                    new AstVarRef{flp, m_clockingp->ensureEventp(), VAccess::READ},
                    VCMethod::EVENT_IS_TRIGGERED};
                trigp->dtypeSetBit();
                ifp->condp(new AstLogAnd{flp, ifp->condp()->unlinkFrBack(), trigp});
                m_clockingp->addNextHere(new AstAlwaysReactive{flp, senTreep, ifp});
            } else if (skewp->fileline()->timingOn()) {
                // Create a fork so that this AlwaysObserved can be retriggered before the
                // assignment happens. Also then it can be combo, avoiding the need for creating
                // new triggers.
                AstFork* const forkp = new AstFork{flp, VJoinType::JOIN_NONE};
                forkp->addForksp(new AstBegin{flp, "", ifp, true});
                // Use Observed for this to make sure we do not miss the event
                m_clockingp->addNextHere(new AstAlwaysObserved{
                    flp, new AstSenTree{flp, m_clockingp->sensesp()->cloneTree(false)}, forkp});
                if (v3Global.opt.timing().isSetTrue()) {
                    AstDelay* const delayp = new AstDelay{flp, skewp->unlinkFrBack(), false};
                    delayp->timeunit(m_modp->timeunit());
                    assignp->timingControlp(delayp);
                } else if (v3Global.opt.timing().isSetFalse()) {
                    nodep->v3warn(E_NOTIMING,
                                  "Clocking output skew greater than #0 requires --timing");
                } else {
                    nodep->v3warn(E_NEEDTIMINGOPT,
                                  "Use --timing or --no-timing to specify how "
                                  "clocking output skew greater than #0 should be handled");
                }
            }
        } else if (nodep->direction() == VDirection::INPUT) {
            // Ref to the clockvar
            AstVarRef* const refp = new AstVarRef{flp, varp, VAccess::WRITE};
            refp->user1(true);
            if (skewp->num().is1Step()) {
                // #1step means the value that is sampled is always the signal's last value
                // before the clock edge (IEEE 1800-2023 14.4)
                AstSampled* const sampledp
                    = new AstSampled{flp, exprp->cloneTreePure(false), exprp->dtypep(), true};
                AstAssign* const assignp = new AstAssign{flp, refp, sampledp};
                m_clockingp->addNextHere(new AstAlways{
                    flp, VAlwaysKwd::ALWAYS,
                    new AstSenTree{flp, m_clockingp->sensesp()->cloneTree(false)}, assignp});
            } else if (skewp->isZero()) {
                // #0 means the var has to be sampled in Observed (IEEE 1800-2023 14.13)
                AstAssign* const assignp = new AstAssign{flp, refp, exprp->cloneTreePure(false)};
                m_clockingp->addNextHere(new AstAlwaysObserved{
                    flp, new AstSenTree{flp, m_clockingp->sensesp()->cloneTree(false)}, assignp});
            } else {
                // Store both timestamps and skew in global time-precision ticks.  A clocking skew
                // can be fractional in the module's timeunit (for example #0.1 with timeunit
                // 1ns), so passing the raw constant to the integer runtime API would truncate it.
                UASSERT_OBJ(!m_netlistp->timeprecision().isNone(), nodep,
                            "Clocking input skew has no time precision");
                const double timeScale
                    = m_modp->timeunit().multiplier() / m_netlistp->timeprecision().multiplier();
                UASSERT_OBJ(timeScale >= 1.0, nodep, "Clocking input skew has invalid timescale");
                const double skewValue = skewp->isDouble()
                                             ? skewp->num().toDouble()
                                             : static_cast<double>(skewp->num().toUQuad());
                const uint64_t skewTicks
                    = static_cast<uint64_t>(std::round(skewValue * timeScale));
                // Create a queue where we'll store sampled values with timestamps
                AstSampleQueueDType* const queueDtp
                    = new AstSampleQueueDType{flp, exprp->dtypep()};
                m_netlistp->typeTablep()->addTypesp(queueDtp);
                AstVar* const queueVarp
                    = new AstVar{flp, VVarType::MODULETEMP, "__Vqueue__" + varp->name(), queueDtp};
                queueVarp->lifetime(VLifetime::STATIC_EXPLICIT);
                m_clockingp->addNextHere(queueVarp);
                // Create a process like this:
                //     always queue.push(<time>, <sampled var>, <skew>);
                AstCMethodHard* const pushp = new AstCMethodHard{
                    flp, new AstVarRef{flp, queueVarp, VAccess::WRITE}, VCMethod::DYN_PUSH,
                    new AstTime{nodep->fileline(), m_netlistp->timeprecision()}};
                pushp->addPinsp(exprp->cloneTreePure(false));
                pushp->addPinsp(new AstConst{flp, AstConst::Unsized64{}, skewTicks});
                pushp->dtypeSetVoid();
                m_clockingp->addNextHere(
                    new AstAlways{flp, VAlwaysKwd::ALWAYS, nullptr, pushp->makeStmt()});
                // Create a process like this:
                //     always @<clocking event> queue.pop(<skew>, /*out*/<skewed var>);
                AstCMethodHard* const popp = new AstCMethodHard{
                    flp, new AstVarRef{flp, queueVarp, VAccess::READWRITE}, VCMethod::DYN_POP,
                    new AstTime{nodep->fileline(), m_netlistp->timeprecision()}};
                popp->addPinsp(new AstConst{flp, AstConst::Unsized64{}, skewTicks});
                popp->addPinsp(refp);
                popp->dtypeSetVoid();
                m_clockingp->addNextHere(
                    new AstAlways{flp, VAlwaysKwd::ALWAYS,
                                  new AstSenTree{flp, m_clockingp->sensesp()->cloneTree(false)},
                                  popp->makeStmt()});
            }
        } else {
            nodep->v3fatalSrc("Invalid direction");
        }
    }
    void visit(AstDelay* nodep) override {
        m_hasCycleDelay |= nodep->isCycleDelay();
        // Only cycle delays are relevant in this stage; also only process once
        if (!nodep->isCycleDelay()) {
            if (m_inSynchDrive) {
                nodep->v3error("Only cycle delays can be used in synchronous drives"
                               " (IEEE 1800-2023 14.16)");
            }
            iterateChildren(nodep);
            return;
        }
        if (m_inAssign && !m_inSynchDrive) {
            nodep->v3error("Cycle delays not allowed as intra-assignment delays"
                           " (IEEE 1800-2023 14.11)");
            VL_DO_DANGLING(nodep->unlinkFrBack()->deleteTree(), nodep);
            return;
        }
        if (nodep->stmtsp()) nodep->addNextHere(nodep->stmtsp()->unlinkFrBackWithNext());
        FileLine* const flp = nodep->fileline();
        AstNodeExpr* valuep = V3Const::constifyEdit(nodep->lhsp()->unlinkFrBack());
        const AstConst* const constp = VN_CAST(valuep, Const);
        if (!constp) {
            // V3AssertNfa handles non-const delays before this pass and
            // replaces the property; this branch should never be reached.
            nodep->v3fatalSrc("Non-constant cycle delay in assertion: "
                              "should have been caught by V3AssertNfa");
        } else if (constp->isZero()) {
            VL_DO_DANGLING(pushDeletep(valuep), valuep);
            if (m_inSynchDrive) {
                // ##0 has no effect in synchronous drives (IEEE 1800-2023 14.11)
                VL_DO_DANGLING(pushDeletep(nodep->unlinkFrBack()), nodep);
                return;
            }
            if (m_pexprp) {
                // ##0 in sequence context = zero delay = same clock tick
                VL_DO_DANGLING(pushDeletep(nodep->unlinkFrBack()), nodep);
                return;
            }
            // Procedural ##0: synchronize with default clocking event (IEEE 1800-2023 14.11)
            // If the clocking event has not yet occurred this timestep, wait for it;
            // otherwise continue without suspension.
            if (!m_defaultClockingp) {
                nodep->v3error("Usage of cycle delays requires default clocking"
                               " (IEEE 1800-2023 14.11)");
                VL_DO_DANGLING(pushDeletep(nodep->unlinkFrBack()), nodep);
                return;
            }
            AstVar* const evtVarp = m_defaultClkEvtVarp;
            UASSERT_OBJ(evtVarp, nodep, "Default clocking event var not pre-created");
            AstCMethodHard* const isTriggeredp = new AstCMethodHard{
                flp, new AstVarRef{flp, evtVarp, VAccess::READ}, VCMethod::EVENT_IS_TRIGGERED};
            isTriggeredp->dtypeSetBit();
            AstEventControl* const waitp = new AstEventControl{
                flp,
                new AstSenTree{flp, new AstSenItem{flp, VEdgeType::ET_EVENT,
                                                   new AstVarRef{flp, evtVarp, VAccess::READ}}},
                nullptr};
            AstIf* const ifp = new AstIf{flp, new AstNot{flp, isTriggeredp}, waitp};
            nodep->replaceWith(ifp);
            VL_DO_DANGLING(pushDeletep(nodep), nodep);
            return;
        }
        AstSenItem* sensesp = nullptr;
        if (!m_defaultClockingp) {
            if (!m_pexprp) {
                nodep->v3error("Usage of cycle delays requires default clocking"
                               " (IEEE 1800-2023 14.11)");
                VL_DO_DANGLING(nodep->unlinkFrBack()->deleteTree(), nodep);
                VL_DO_DANGLING(valuep->deleteTree(), valuep);
                return;
            }
            sensesp = m_senip;
        } else {
            sensesp = m_defaultClockingp->sensesp();
        }
        AstEventControl* const controlp = new AstEventControl{
            nodep->fileline(), new AstSenTree{flp, sensesp->cloneTree(false)}, nullptr};
        const std::string delayName = m_cycleDlyNames.get(nodep);
        AstNodeExpr* throughoutp
            = nodep->throughoutp() ? nodep->throughoutp()->unlinkFrBack() : nullptr;

        AstVar* const cntVarp = new AstVar{flp, VVarType::BLOCKTEMP, delayName + "__counter",
                                           nodep->findBasicDType(VBasicDTypeKwd::UINT32)};
        cntVarp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
        AstBegin* const beginp = new AstBegin{flp, delayName + "__block", cntVarp, true};
        beginp->addStmtsp(new AstAssign{flp, new AstVarRef{flp, cntVarp, VAccess::WRITE}, valuep});

        // Throughout: create flag tracking whether condition held every tick
        AstVar* throughoutOkp = nullptr;
        if (throughoutp) {
            throughoutOkp = new AstVar{flp, VVarType::BLOCKTEMP, delayName + "__throughoutOk",
                                       nodep->findBasicDType(VBasicDTypeKwd::LOGIC_IMPLICIT)};
            throughoutOkp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
            beginp->addStmtsp(throughoutOkp);
            beginp->addStmtsp(new AstAssign{flp, new AstVarRef{flp, throughoutOkp, VAccess::WRITE},
                                            new AstConst{flp, AstConst::BitTrue{}}});
            // Check condition at tick 0 (sequence start, before entering loop)
            beginp->addStmtsp(
                new AstIf{flp, new AstLogNot{flp, throughoutp->cloneTreePure(false)},
                          new AstAssign{flp, new AstVarRef{flp, throughoutOkp, VAccess::WRITE},
                                        new AstConst{flp, AstConst::BitFalse{}}}});
        }

        {
            AstLoop* const loopp = new AstLoop{flp};
            // When throughout is present, exit loop early if condition fails
            AstNodeExpr* loopCondp
                = new AstGt{flp, new AstVarRef{flp, cntVarp, VAccess::READ}, new AstConst{flp, 0}};
            if (throughoutOkp) {
                loopCondp = new AstLogAnd{flp, loopCondp,
                                          new AstVarRef{flp, throughoutOkp, VAccess::READ}};
            }
            loopp->addStmtsp(new AstLoopTest{flp, loopp, loopCondp});
            loopp->addStmtsp(controlp);
            loopp->addStmtsp(
                new AstAssign{flp, new AstVarRef{flp, cntVarp, VAccess::WRITE},
                              new AstSub{flp, new AstVarRef{flp, cntVarp, VAccess::READ},
                                         new AstConst{flp, 1}}});
            if (m_pexprp && v3Global.opt.vpi() && !throughoutp) {
                loopp->addStmtsp(
                    new AstIf{flp,
                              new AstNeq{flp, new AstVarRef{flp, cntVarp, VAccess::READ},
                                         new AstConst{flp, 0U}},
                              newPExprStep(flp, true)});
            }
            // Check throughout condition at each tick during delay (IEEE 1800-2023 16.9.9)
            if (throughoutp) {
                loopp->addStmtsp(
                    new AstIf{flp, new AstLogNot{flp, throughoutp},
                              new AstAssign{flp, new AstVarRef{flp, throughoutOkp, VAccess::WRITE},
                                            new AstConst{flp, AstConst::BitFalse{}}}});
            }
            beginp->addStmtsp(loopp);
        }
        // Compose wrappers on remaining sequence: throughout gate (inner), disable iff (outer)
        AstNode* remainp = nodep->nextp() ? nodep->nextp()->unlinkFrBackWithNext() : nullptr;
        if (throughoutOkp) {
            // If condition failed during delay, fail assertion
            remainp = new AstIf{flp, new AstVarRef{flp, throughoutOkp, VAccess::READ}, remainp,
                                new AstPExprClause{flp, /*pass=*/false}};
        }
        if (m_disableSeqIfp && remainp) {
            AstIf* const disableSeqIfp = m_disableSeqIfp->cloneTree(false);
            // Keep continuation statements in a proper statement-list container.
            disableSeqIfp->addThensp(new AstBegin{flp, "", remainp, true});
            remainp = disableSeqIfp;
        }
        if (remainp) {
            if (throughoutOkp) {
                // throughoutOkp is declared in beginp scope -- check must be inside it
                beginp->addStmtsp(remainp);
            } else {
                nodep->addNextHere(remainp);
            }
        }
        nodep->replaceWith(beginp);
        VL_DO_DANGLING(nodep->deleteTree(), nodep);
    }
    void visit(AstAwaitObserved* nodep) override {
        if (!m_pexprp || !m_disableSeqIfp || !nodep->nextp()) return;
        // A clock/region handoff resumes and then crosses into Observed or Reactive. Cancel the
        // entire remaining continuation if disable iff changed while the attempt was suspended;
        // merely gating one expression would allow later match items and outcomes to escape.
        AstNode* const remainp = nodep->nextp()->unlinkFrBackWithNext();
        AstIf* const enabledp = m_disableSeqIfp->cloneTree(false);
        enabledp->addThensp(new AstBegin{nodep->fileline(), "", remainp, true});
        nodep->addNextHere(enabledp);
    }
    void visit(AstEventControl* nodep) override {
        iterateChildren(nodep);
        if (!m_pexprp || !m_disableSeqIfp || !m_disableCancelp || nodep->stmtsp()) return;
        FileLine* const flp = nodep->fileline();
        AstIf* const canceledp = m_disableSeqIfp->cloneTree(false);
        AstNodeExpr* const stillEnabledp = canceledp->condp()->unlinkFrBack();
        canceledp->condp(new AstLogNot{flp, stillEnabledp});
        canceledp->addThensp(new AstAssign{flp,
                                           new AstVarRef{flp, m_disableCancelp, VAccess::WRITE},
                                           new AstConst{flp, AstConst::BitTrue{}}});
        nodep->addNextHere(canceledp);
    }
    void visit(AstLoopTest* nodep) override {
        iterateChildren(nodep);
        if (!m_pexprp || !m_disableCancelp) return;
        AstNodeExpr* const oldCondp = nodep->condp()->unlinkFrBack();
        nodep->condp(new AstLogAnd{
            nodep->fileline(),
            new AstLogNot{nodep->fileline(),
                          new AstVarRef{nodep->fileline(), m_disableCancelp, VAccess::READ}},
            oldCondp});
    }
    void visit(AstPExprClause* nodep) override {
        if (!m_pexprp || !m_disableCancelp || nodep->user1()) return;
        nodep->user1(true);
        FileLine* const flp = nodep->fileline();
        VNRelinker relinker;
        nodep->unlinkFrBack(&relinker);
        relinker.relink(new AstIf{
            flp, new AstLogNot{flp, new AstVarRef{flp, m_disableCancelp, VAccess::READ}}, nodep});
    }
    void visit(AstSenTree* nodep) override {
        if (m_inSynchDrive) {
            nodep->v3error("Event controls cannot be used in "
                           "synchronous drives (IEEE 1800-2023 14.16)");
        }

        const AstSampled* sampledp;
        if (nodep->exists([&sampledp](const AstSampled* const sp) {
                sampledp = sp;
                return true;
            })) {
            sampledp->v3warn(E_UNSUPPORTED, "Unsupported: $sampled inside sensitivity list");
        }
    }
    void visit(AstNodeVarRef* nodep) override {
        UINFO(8, " -varref:  " << nodep);
        UINFO(8, " -varref-var-back:  " << nodep->varp()->backp());
        UINFO(8, " -varref-var-user1:  " << nodep->varp()->user1p());
        if (AstClockingItem* const itemp = VN_CAST(
                nodep->varp()->user1p() ? nodep->varp()->user1p() : nodep->varp()->firstAbovep(),
                ClockingItem)) {
            if (nodep->user1()) return;

            // ensure linking still works, this has to be done only once
            if (AstVarXRef* xrefp = VN_CAST(nodep, VarXRef)) {
                UINFO(8, " -clockvarxref-in:  " << xrefp);
                string dotted = xrefp->dotted();
                const size_t dotPos = dotted.rfind('.');
                dotted.erase(dotPos, string::npos);
                xrefp->dotted(dotted);
                UINFO(8, " -clockvarxref-out: " << xrefp);
                m_xrefsp.emplace_back(xrefp);
            }

            if (nodep->access().isReadOrRW() && itemp->direction() == VDirection::OUTPUT) {
                nodep->v3error("Cannot read from output clockvar (IEEE 1800-2023 14.3)");
            }
            if (nodep->access().isWriteOrRW()) {
                if (itemp->direction() == VDirection::OUTPUT) {
                    if (!m_inAssignDlyLhs) {
                        nodep->v3error("Only non-blocking assignments can write "
                                       "to clockvars (IEEE 1800-2023 14.16)");
                    }
                    if (m_inAssign) m_inSynchDrive = true;
                } else if (itemp->direction() == VDirection::INPUT) {
                    nodep->v3error("Cannot write to input clockvar (IEEE 1800-2023 14.3)");
                }
            }
            nodep->user1(true);
        }
    }
    void visit(AstMemberSel* nodep) override {
        if (AstClockingItem* const itemp = VN_CAST(
                nodep->varp()->user1p() ? nodep->varp()->user1p() : nodep->varp()->firstAbovep(),
                ClockingItem)) {
            if (nodep->access().isReadOrRW() && itemp->direction() == VDirection::OUTPUT) {
                nodep->v3error("Cannot read from output clockvar (IEEE 1800-2023 14.3)");
            }
            if (nodep->access().isWriteOrRW()) {
                if (itemp->direction() == VDirection::OUTPUT) {
                    if (!m_inAssignDlyLhs) {
                        nodep->v3error("Only non-blocking assignments can write "
                                       "to clockvars (IEEE 1800-2023 14.16)");
                    }
                    if (m_inAssign) m_inSynchDrive = true;
                } else if (itemp->direction() == VDirection::INPUT) {
                    nodep->v3error("Cannot write to input clockvar (IEEE 1800-2023 14.3)");
                }
            }
        }
    }
    void visit(AstNodeAssign* nodep) override {
        if (nodep->user1()) return;
        VL_RESTORER(m_inAssign);
        VL_RESTORER(m_inSynchDrive);
        m_inAssign = true;
        m_inSynchDrive = false;
        {
            VL_RESTORER(m_inAssignDlyLhs);
            m_inAssignDlyLhs = VN_IS(nodep, AssignDly);
            iterate(nodep->lhsp());
        }
        iterate(nodep->rhsp());
        if (nodep->timingControlp()) {
            iterate(nodep->timingControlp());
        } else if (m_inSynchDrive) {
            AstAssign* const assignp = new AstAssign{
                nodep->fileline(), nodep->lhsp()->unlinkFrBack(), nodep->rhsp()->unlinkFrBack()};
            assignp->user1(true);
            assignp->user2(true);
            nodep->replaceWith(assignp);
            VL_DO_DANGLING(nodep->deleteTree(), nodep);
            return;
        }
        if (m_inSynchDrive) nodep->user2(true);
    }
    void visit(AstAlways* nodep) override {
        VL_RESTORER(m_underProcedure);
        m_underProcedure = true;
        iterateAndNextNull(nodep->sentreep());
        if (nodep->sentreep()) m_seniAlwaysp = nodep->sentreep()->sensesp();
        iterateAndNextNull(nodep->stmtsp());
        m_seniAlwaysp = nullptr;
    }
    void visit(AstNodeProcedure* nodep) override {
        VL_RESTORER(m_underProcedure);
        m_underProcedure = true;
        iterateChildren(nodep);
    }

    void visit(AstNodeCoverOrAssert* nodep) override {
        if (nodep->sentreep()) return;  // Already processed

        VL_RESTORER(m_senip);
        VL_RESTORER(m_disablep);
        m_senip = nullptr;
        m_disablep = nullptr;

        // Find Clocking's buried under nodep->exprsp
        iterateChildren(nodep);
        if (!nodep->immediate()) nodep->sentreep(newSenTree(nodep, nullptr, nodep));
    }
    void visit(AstFalling* nodep) override {
        if (nodep->user1SetOnce()) return;
        iterateChildren(nodep);
        checkSamplingFuncDType(nodep, nodep->exprp());
        FileLine* const fl = nodep->fileline();
        AstNodeExpr* exprp = nodep->exprp()->unlinkFrBack();
        if (exprp->width() > 1) exprp = new AstSel{fl, exprp, 0, 1};
        AstNodeExpr* const futurep = new AstFuture{fl, exprp, newSenTree(nodep)};
        futurep->dtypeFrom(exprp);
        exprp = new AstAnd{fl, exprp->cloneTreePure(false), new AstNot{fl, futurep}};
        exprp->dtypeSetBit();
        nodep->replaceWith(exprp);
        VL_DO_DANGLING(pushDeletep(nodep), nodep);
    }
    void visit(AstFell* nodep) override {
        if (nodep->user1SetOnce()) return;
        iterateChildren(nodep);
        checkSamplingFuncDType(nodep, nodep->exprp());
        FileLine* const fl = nodep->fileline();
        AstNodeExpr* exprp = nodep->exprp()->unlinkFrBack();
        if (exprp->width() > 1) exprp = new AstSel{fl, exprp, 0, 1};
        AstSenTree* sentreep = nodep->sentreep();
        if (sentreep) sentreep->unlinkFrBack();
        AstPast* const pastp = new AstPast{fl, exprp, nullptr};
        pastp->dtypeFrom(exprp);
        pastp->sentreep(newSenTree(nodep, sentreep));
        // IEEE 1800-2023 16.9.3/F.3.4.4 defines this as
        // `$past(bit) !== 0 && bit === 0`, so the result is always two-state even when one
        // sampled value is X or Z.
        exprp
            = new AstLogAnd{fl, new AstNeqCase{fl, pastp, new AstConst{fl, AstConst::BitFalse{}}},
                            new AstEqCase{fl, exprp->cloneTreePure(false),
                                          new AstConst{fl, AstConst::BitFalse{}}}};
        exprp->dtypeSetBit();
        nodep->replaceWith(exprp);
        VL_DO_DANGLING(pushDeletep(nodep), nodep);
    }
    void visit(AstFuture* nodep) override {
        if (nodep->user1SetOnce()) return;
        iterateChildren(nodep);
        checkSamplingFuncDType(nodep, nodep->exprp());
        AstSenTree* const sentreep = nodep->sentreep();
        if (sentreep) VL_DO_DANGLING(pushDeletep(sentreep->unlinkFrBack()), sentreep);
        nodep->sentreep(newSenTree(nodep));
    }
    void visit(AstPast* nodep) override {
        checkSamplingFuncDType(nodep, nodep->exprp(), true);
        if (nodep->sentreep()) return;  // Already processed
        iterateChildren(nodep);
        nodep->sentreep(newSenTree(nodep));
    }
    void visit(AstSConsRep* nodep) override {
        // IEEE 1800-2023 16.9.2 -- Lower standalone exact [*N] (N >= 2) via saturating counter.
        // Range/unbounded forms and SExpr-contained forms are lowered by V3AssertNfa.
        iterateChildren(nodep);
        // V3AssertNfa handles unbounded/ranged forms upstream, so this fast-path
        // is effectively unreachable when NFA is enabled.
        if (nodep->unbounded() || nodep->maxCountp()) return;  // LCOV_EXCL_LINE
        const AstConst* const constp = VN_CAST(nodep->countp(), Const);
        if (VL_UNLIKELY(!constp || constp->toSInt() < 1)) {
            nodep->v3fatalSrc("Consecutive repetition count must be a positive constant"
                              " (should have been caught by V3Width)");
            return;
        }
        const int n = constp->toSInt();
        FileLine* const flp = nodep->fileline();
        AstNodeExpr* const exprp = nodep->exprp()->unlinkFrBack();
        if (n == 1) {
            nodep->replaceWith(exprp);
            VL_DO_DANGLING(pushDeletep(nodep), nodep);
            return;
        }
        // Saturating counter: if (expr) cnt <= min(cnt+1, N); else cnt <= 0;
        AstVar* const cntVarp = new AstVar{flp, VVarType::MODULETEMP, m_consRepNames.get(""),
                                           nodep->findBasicDType(VBasicDTypeKwd::UINT32)};
        cntVarp->lifetime(VLifetime::STATIC_EXPLICIT);
        m_modp->addStmtsp(cntVarp);
        AstNodeExpr* const exprClonep = exprp->cloneTreePure(false);
        AstNodeExpr* const saturatingIncrp = new AstCond{
            flp,
            new AstLt{flp, new AstVarRef{flp, cntVarp, VAccess::READ},
                      new AstConst{flp, static_cast<uint32_t>(n)}},
            new AstAdd{flp, new AstVarRef{flp, cntVarp, VAccess::READ}, new AstConst{flp, 1u}},
            new AstConst{flp, static_cast<uint32_t>(n)}};
        AstAssignDly* const incrAssignp
            = new AstAssignDly{flp, new AstVarRef{flp, cntVarp, VAccess::WRITE}, saturatingIncrp};
        AstAssignDly* const resetAssignp = new AstAssignDly{
            flp, new AstVarRef{flp, cntVarp, VAccess::WRITE}, new AstConst{flp, 0u}};
        AstIf* const ifp = new AstIf{flp, exprClonep, incrAssignp, resetAssignp};
        AstSenTree* const senTreep = newSenTree(nodep);
        AstAlways* const alwaysp = new AstAlways{flp, VAlwaysKwd::ALWAYS, senTreep, ifp};
        cntVarp->addNextHere(alwaysp);
        // Match: cnt >= N-1 (previous cycles via NBA) && expr (current cycle)
        AstNodeExpr* const cntCheckp = new AstGte{flp, new AstVarRef{flp, cntVarp, VAccess::READ},
                                                  new AstConst{flp, static_cast<uint32_t>(n - 1)}};
        cntCheckp->dtypeSetBit();
        AstNodeExpr* const matchp = new AstAnd{flp, cntCheckp, exprp};
        matchp->dtypeSetBit();
        nodep->replaceWith(matchp);
        VL_DO_DANGLING(pushDeletep(nodep), nodep);
    }
    void visit(AstRising* nodep) override {
        if (nodep->user1SetOnce()) return;
        iterateChildren(nodep);
        checkSamplingFuncDType(nodep, nodep->exprp());
        FileLine* const fl = nodep->fileline();
        AstNodeExpr* exprp = nodep->exprp()->unlinkFrBack();
        if (exprp->width() > 1) exprp = new AstSel{fl, exprp, 0, 1};
        AstNodeExpr* const futurep = new AstFuture{fl, exprp, newSenTree(nodep)};
        futurep->dtypeFrom(exprp);
        exprp = new AstAnd{fl, new AstNot{fl, exprp->cloneTreePure(false)}, futurep};
        exprp->dtypeSetBit();
        nodep->replaceWith(exprp);
        VL_DO_DANGLING(pushDeletep(nodep), nodep);
    }
    void visit(AstRose* nodep) override {
        if (nodep->user1SetOnce()) return;
        iterateChildren(nodep);
        checkSamplingFuncDType(nodep, nodep->exprp());
        FileLine* const fl = nodep->fileline();
        AstNodeExpr* exprp = nodep->exprp()->unlinkFrBack();
        if (exprp->width() > 1) exprp = new AstSel{fl, exprp, 0, 1};
        AstSenTree* sentreep = nodep->sentreep();
        if (sentreep) sentreep->unlinkFrBack();
        AstPast* const pastp = new AstPast{fl, exprp, nullptr};
        pastp->dtypeFrom(exprp);
        pastp->sentreep(newSenTree(nodep, sentreep));
        // IEEE 1800-2023 16.9.3/F.3.4.4 defines this as
        // `$past(bit) !== 1 && bit === 1`, so X/Z-to-one counts as a rose while a current X/Z
        // does not leave a four-state condition behind.
        exprp = new AstLogAnd{
            fl, new AstNeqCase{fl, pastp, new AstConst{fl, AstConst::BitTrue{}}},
            new AstEqCase{fl, exprp->cloneTreePure(false), new AstConst{fl, AstConst::BitTrue{}}}};
        exprp->dtypeSetBit();
        nodep->replaceWith(exprp);
        VL_DO_DANGLING(pushDeletep(nodep), nodep);
    }
    static AstAssocArrayDType* getProcessAssocArrayType(FileLine* const flp) {
        // Type of __VassertsActive___x[std::process]
        AstNodeDType* valp
            = v3Global.rootp()->typeTablep()->findBasicDType(flp, VBasicDTypeKwd::BIT);
        AstClassRefDType* keyp
            = new AstClassRefDType{flp, v3Global.rootp()->stdPackageProcessp(), nullptr};
        keyp->classOrPackagep(v3Global.rootp()->stdPackageProcessp());
        v3Global.rootp()->typeTablep()->addTypesp(keyp);
        AstAssocArrayDType* const typep = new AstAssocArrayDType{flp, valp, keyp};
        typep->dtypep(typep);
        v3Global.rootp()->typeTablep()->addTypesp(typep);
        return typep;
    }
    static AstStmtExpr* getProcessAssocArrayDelete(AstVarRef* const refp) {
        // Constructs refp.delete(std::process::self()) statement
        FileLine* const flp = refp->fileline();
        AstCMethodHard* const deletep = new AstCMethodHard{
            flp, refp, VCMethod::ASSOC_ERASE, v3Global.rootp()->stdPackageProcessSelfp(flp)};
        deletep->dtypep(refp->findVoidDType());
        return new AstStmtExpr{flp, deletep};
    }
    static AstNodeExpr* getProcessAssocArraySize(AstVarRef* const refp) {
        // Constructs refp.size() statement
        AstCMethodHard* const sizep
            = new AstCMethodHard{refp->fileline(), refp, VCMethod::ASSOC_SIZE};
        sizep->dtypep(refp->findBasicDType(VBasicDTypeKwd::UINT32));
        return sizep;
    }

    static bool hasStrongSemantics(const AstPropSpec* const specp) {
        if (specp->propStrength() != VPropStrength::DEFAULT) {
            return specp->propStrength() == VPropStrength::STRONG;
        }
        return specp->fileline()->language() <= V3LangCode::L1800_2005;
    }

    static AstNodeCoverOrAssert* enclosingAssertion(AstNode* nodep) {
        for (AstNode* parentp = nodep ? nodep->backp() : nullptr; parentp;
             parentp = parentp->backp()) {
            if (AstNodeCoverOrAssert* const assertionp = VN_CAST(parentp, NodeCoverOrAssert)) {
                return assertionp;
            }
            if (VN_IS(parentp, NodeModule)) break;
        }
        return nullptr;
    }

    static AstNodeStmt* newProcessFinalOutcome(AstNodeCoverOrAssert* const assertionp, bool pass,
                                               bool vacuous = false) {
        FileLine* const flp = assertionp->fileline();
        UASSERT_OBJ(assertionp->assertStateVarp(), assertionp,
                    "Process-backed assertion has no assertion-control state");
        AstVar* const activeCountp
            = new AstVar{flp, VVarType::BLOCKTEMP, "__VassertCount",
                         assertionp->findBasicDType(VBasicDTypeKwd::UINT32)};
        activeCountp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
        AstCExpr* const processCountp = new AstCExpr{flp, AstCExpr::Pure{}};
        processCountp->add("vlSymsp->_vm_contextp__->assertProcessCount(&");
        processCountp->add(new AstVarRef{flp, assertionp->assertStateVarp(), VAccess::READ});
        processCountp->add(")");
        processCountp->dtypeSetUInt32();

        AstBegin* const finalp = new AstBegin{flp, "", nullptr, true};
        finalp->addDeclsp(activeCountp);
        finalp->addStmtsp(
            new AstAssign{flp, new AstVarRef{flp, activeCountp, VAccess::WRITE}, processCountp});
        AstLoop* const loopp = new AstLoop{flp};
        loopp->addStmtsp(
            new AstLoopTest{flp, loopp,
                            new AstNeq{flp, new AstVarRef{flp, activeCountp, VAccess::READ},
                                       new AstConst{flp, 0U}}});
        loopp->addStmtsp(new AstPExprClause{flp, pass, vacuous});
        loopp->addStmtsp(
            new AstAssign{flp, new AstVarRef{flp, activeCountp, VAccess::WRITE},
                          new AstSub{flp, new AstVarRef{flp, activeCountp, VAccess::READ},
                                     new AstConst{flp, 1U}}});
        finalp->addStmtsp(loopp);
        return finalp;
    }

    static AstNodeStmt* newStrongProcessFinal(AstAssert* const assertp) {
        return newProcessFinalOutcome(assertp, false);
    }

    // Convert a fixed-delay linear sequence to a boolean expression sampled at
    // its endpoint. For example, `a ##2 b` becomes `$past(a, 2) && b` with a
    // duration of two ticks. This preserves all overlapping candidate starts
    // when the enclosing eventually operator scans endpoint samples.
    static bool linearizeEventuallySequence(AstNodeExpr* nodep, AstNodeExpr*& endpointp,
                                            unsigned& duration) {
        AstSExpr* const sexprp = VN_CAST(nodep, SExpr);
        if (!sexprp) {
            if (nodep->exists([](const AstSExpr*) { return true; }) || VN_IS(nodep, ExprStmt)
                || nodep->isMultiCycleSva()) {
                return false;
            }
            endpointp = nodep->cloneTreePure(false);
            duration = 0;
            return true;
        }
        AstDelay* const delayp = VN_CAST(sexprp->delayp(), Delay);
        const AstConst* const delayConstp = delayp ? VN_CAST(delayp->lhsp(), Const) : nullptr;
        if (!delayp || delayp->isRangeDelay() || !delayConstp) return false;

        AstNodeExpr* bodyEndpointp = nullptr;
        unsigned bodyDuration = 0;
        if (!linearizeEventuallySequence(sexprp->exprp(), bodyEndpointp, bodyDuration)) {
            return false;
        }
        const uint64_t delay = delayConstp->toUQuad();
        const uint64_t bodyStartOffset = delay + bodyDuration;
        if (bodyStartOffset > std::numeric_limits<unsigned>::max()) {
            VL_DO_DANGLING(bodyEndpointp->deleteTree(), bodyEndpointp);
            return false;
        }
        if (!sexprp->preExprp()) {
            endpointp = bodyEndpointp;
            duration = static_cast<unsigned>(bodyStartOffset);
            return true;
        }

        AstNodeExpr* preEndpointp = nullptr;
        unsigned preDuration = 0;
        if (!linearizeEventuallySequence(sexprp->preExprp(), preEndpointp, preDuration)) {
            VL_DO_DANGLING(bodyEndpointp->deleteTree(), bodyEndpointp);
            return false;
        }
        const uint64_t totalDuration = preDuration + bodyStartOffset;
        if (totalDuration > std::numeric_limits<unsigned>::max()) {
            VL_DO_DANGLING(preEndpointp->deleteTree(), preEndpointp);
            VL_DO_DANGLING(bodyEndpointp->deleteTree(), bodyEndpointp);
            return false;
        }
        if (bodyStartOffset > 0) {
            AstPast* const pastp = new AstPast{
                nodep->fileline(), preEndpointp,
                new AstConst{nodep->fileline(), static_cast<uint32_t>(bodyStartOffset)}};
            pastp->dtypeFrom(preEndpointp);
            preEndpointp = pastp;
        }
        endpointp = new AstLogAnd{nodep->fileline(), preEndpointp, bodyEndpointp};
        duration = static_cast<unsigned>(totalDuration);
        return true;
    }

    struct EventuallyEndpoint final {
        AstNodeExpr* exprp;
        unsigned duration;
    };

    enum class EventuallyEndpointsStatus : uint8_t { VALID, UNSUPPORTED, EXCEEDS_LIMIT };

    EventuallyEndpointsStatus
    collectEventuallyEndpoints(AstNodeExpr* nodep, size_t limit,
                               std::vector<EventuallyEndpoint>& endpoints) {
        if (const AstSOr* const orp = VN_CAST(nodep, SOr)) {
            const EventuallyEndpointsStatus leftStatus
                = collectEventuallyEndpoints(orp->lhsp(), limit, endpoints);
            if (leftStatus != EventuallyEndpointsStatus::VALID) return leftStatus;
            return collectEventuallyEndpoints(orp->rhsp(), limit, endpoints);
        }

        const bool needsExpansion = nodep->exists([](const AstSConsRep*) { return true; })
                                    || nodep->exists([](const AstDelay* delayp) {
                                           return delayp->isCycleDelay() && delayp->isRangeDelay();
                                       });
        std::vector<AstNodeExpr*> paths;
        if (needsExpansion) {
            const size_t remaining = endpoints.size() < limit ? limit - endpoints.size() : 0;
            std::vector<int> offsets;
            const EndpointOffsetsStatus offsetsStatus
                = finiteRangeEndOffsetsStatus(nodep, remaining, offsets);
            if (offsetsStatus == EndpointOffsetsStatus::EXCEEDS_LIMIT) {
                return EventuallyEndpointsStatus::EXCEEDS_LIMIT;
            }
            if (offsetsStatus != EndpointOffsetsStatus::VALID) {
                return EventuallyEndpointsStatus::UNSUPPORTED;
            }
            expandFiniteRangePaths(nodep, paths);
        } else {
            if (endpoints.size() >= limit) return EventuallyEndpointsStatus::EXCEEDS_LIMIT;
            paths.push_back(nodep->cloneTree(false));
        }

        for (AstNodeExpr* const pathp : paths) {
            AstNodeExpr* endpointp = nullptr;
            unsigned duration = 0;
            if (!linearizeEventuallySequence(pathp, endpointp, duration)) {
                if (endpointp) VL_DO_DANGLING(endpointp->deleteTree(), endpointp);
                for (AstNodeExpr* const deletep : paths) {
                    VL_DO_DANGLING(pushDeletep(deletep), deletep);
                }
                return EventuallyEndpointsStatus::UNSUPPORTED;
            }
            endpoints.push_back(EventuallyEndpoint{endpointp, duration});
        }
        for (AstNodeExpr* const pathp : paths) { VL_DO_DANGLING(pushDeletep(pathp), pathp); }
        return EventuallyEndpointsStatus::VALID;
    }

    void visit(AstSEventually* nodep) override {
        UASSERT(v3Global.rootp()->stdPackagep(), "Should be imported");

        AstSenTree* const sentreep = newSenTree(nodep);
        if (!sentreep->sensesp()) {
            VL_DO_DANGLING(pushDeletep(sentreep), sentreep);
            nodep->replaceWith(new AstConst{nodep->fileline(), AstConst::BitFalse{}});
            VL_DO_DANGLING(pushDeletep(nodep), nodep);
            return;
        }

        FileLine* const flp = nodep->fileline();
        const AstConst* const loConstp = VN_AS(nodep->loBoundp(), Const);
        unsigned lo = loConstp->toUInt();
        const bool unbounded = VN_IS(nodep->hiBoundp(), Unbounded);
        unsigned hi = unbounded ? 0 : VN_AS(nodep->hiBoundp(), Const)->toUInt();
        AstVar* elapsedp = nullptr;
        unsigned elapsedCeiling = 0;
        if (nodep->exprp()->isMultiCycleSva()
            || nodep->exprp()->exists([](const AstSExpr*) { return true; })) {
            std::vector<EventuallyEndpoint> endpoints;
            const size_t limit = static_cast<size_t>(v3Global.opt.assertUnrollLimit());
            const EventuallyEndpointsStatus status
                = collectEventuallyEndpoints(nodep->exprp(), limit, endpoints);
            bool boundsOverflow = endpoints.empty();
            unsigned minDuration = std::numeric_limits<unsigned>::max();
            unsigned maxDuration = 0;
            for (const EventuallyEndpoint& endpoint : endpoints) {
                minDuration = std::min(minDuration, endpoint.duration);
                maxDuration = std::max(maxDuration, endpoint.duration);
                boundsOverflow |= endpoint.duration > std::numeric_limits<unsigned>::max() - lo;
                if (!unbounded) {
                    boundsOverflow
                        |= endpoint.duration > std::numeric_limits<unsigned>::max() - hi;
                }
            }
            if (status != EventuallyEndpointsStatus::VALID || boundsOverflow) {
                for (const EventuallyEndpoint& endpoint : endpoints) {
                    VL_DO_DANGLING(endpoint.exprp->deleteTree(), endpoint.exprp);
                }
                const char* const messagep
                    = status == EventuallyEndpointsStatus::EXCEEDS_LIMIT
                          ? "Unsupported: eventually endpoint expansion exceeds "
                            "--assert-unroll-limit"
                          : "Unsupported: non-linear or unbounded sequence in eventually";
                nodep->v3warn(E_UNSUPPORTED, messagep);
                nodep->replaceWith(new AstConst{flp, AstConst::BitFalse{}});
                VL_DO_DANGLING(pushDeletep(nodep), nodep);
                VL_DO_DANGLING(pushDeletep(sentreep), sentreep);
                return;
            }

            AstNodeExpr* endpointp = nullptr;
            if (minDuration == maxDuration) {
                for (const EventuallyEndpoint& endpoint : endpoints) {
                    endpointp = endpointp ? static_cast<AstNodeExpr*>(
                                                new AstLogOr{flp, endpointp, endpoint.exprp})
                                          : endpoint.exprp;
                }
                lo += minDuration;
                if (!unbounded) hi += minDuration;
            } else {
                elapsedp = new AstVar{flp, VVarType::BLOCKTEMP, "__VeventuallyElapsed",
                                      nodep->findBasicDType(VBasicDTypeKwd::UINT32)};
                elapsedp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
                for (const EventuallyEndpoint& endpoint : endpoints) {
                    const unsigned pathLo = lo + endpoint.duration;
                    AstNodeExpr* gatep
                        = new AstGte{flp, new AstVarRef{flp, elapsedp, VAccess::READ},
                                     new AstConst{flp, pathLo}};
                    if (!unbounded) {
                        const unsigned pathHi = hi + endpoint.duration;
                        gatep = new AstLogAnd{
                            flp, gatep,
                            new AstLte{flp, new AstVarRef{flp, elapsedp, VAccess::READ},
                                       new AstConst{flp, pathHi}}};
                    }
                    AstNodeExpr* const candidatep = new AstLogAnd{flp, gatep, endpoint.exprp};
                    endpointp
                        = endpointp
                              ? static_cast<AstNodeExpr*>(new AstLogOr{flp, endpointp, candidatep})
                              : candidatep;
                }
                lo += minDuration;
                elapsedCeiling = unbounded ? lo - minDuration + maxDuration : hi + maxDuration;
                if (!unbounded) hi = elapsedCeiling;
            }
            AstNodeExpr* const oldExprp = nodep->exprp()->unlinkFrBack();
            nodep->exprp(endpointp);
            VL_DO_DANGLING(pushDeletep(oldExprp), oldExprp);
        }
        bool usedSenTree = false;
        const auto nextSenTreep = [&]() {
            if (!usedSenTree) {
                usedSenTree = true;
                return sentreep;
            }
            return sentreep->cloneTree(true);
        };

        // Each process key identifies one assertion attempt. Attempts before the
        // lower bound and attempts in the search window have different end-of-
        // simulation semantics, so keep them in separate sets.
        AstVar* const activep = new AstVar{flp, VVarType::MODULETEMP, m_activeNames.get(""),
                                           getProcessAssocArrayType(flp)};
        activep->lifetime(VLifetime::STATIC_EXPLICIT);
        m_modp->addStmtsp(activep);
        AstVar* waitingp = nullptr;
        if (lo > 0) {
            waitingp = new AstVar{flp, VVarType::MODULETEMP, m_activeNames.get(""),
                                  getProcessAssocArrayType(flp)};
            waitingp->lifetime(VLifetime::STATIC_EXPLICIT);
            m_modp->addStmtsp(waitingp);
        }

        AstSampled* const condTemplatep
            = new AstSampled{flp, nodep->exprp()->unlinkFrBack(), nullptr, true};
        const auto condClonep = [&]() { return condTemplatep->cloneTreePure(false); };
        const auto insertAttemptp = [&](AstVar* setp) {
            AstAssocSel* const selp
                = new AstAssocSel{flp, new AstVarRef{flp, setp, VAccess::WRITE},
                                  v3Global.rootp()->stdPackageProcessSelfp(flp)};
            return new AstAssign{flp, selp, new AstConst{flp, 1}};
        };

        // Main assertion block
        AstBegin* const bodyp = new AstBegin{flp, "", nullptr, true};
        if (elapsedp) bodyp->addDeclsp(elapsedp);
        if (waitingp) {
            AstVar* const waitCountp
                = new AstVar{flp, VVarType::BLOCKTEMP, "__VeventuallyWaitCount",
                             nodep->findBasicDType(VBasicDTypeKwd::UINT32)};
            waitCountp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
            bodyp->addDeclsp(waitCountp);
            bodyp->addStmtsp(insertAttemptp(waitingp));
            bodyp->addStmtsp(new AstAssign{flp, new AstVarRef{flp, waitCountp, VAccess::WRITE},
                                           new AstConst{flp, lo}});
            AstLoop* const waitLoopp = new AstLoop{flp};
            waitLoopp->addStmtsp(
                new AstLoopTest{flp, waitLoopp,
                                new AstNeq{flp, new AstVarRef{flp, waitCountp, VAccess::READ},
                                           new AstConst{flp, 0}}});
            waitLoopp->addStmtsp(new AstEventControl{flp, nextSenTreep(), nullptr});
            waitLoopp->addStmtsp(
                new AstAssign{flp, new AstVarRef{flp, waitCountp, VAccess::WRITE},
                              new AstSub{flp, new AstVarRef{flp, waitCountp, VAccess::READ},
                                         new AstConst{flp, 1}}});
            bodyp->addStmtsp(waitLoopp);
            bodyp->addStmtsp(
                getProcessAssocArrayDelete(new AstVarRef{flp, waitingp, VAccess::WRITE}));
        }
        if (elapsedp) {
            bodyp->addStmtsp(new AstAssign{flp, new AstVarRef{flp, elapsedp, VAccess::WRITE},
                                           new AstConst{flp, lo}});
        }
        bodyp->addStmtsp(insertAttemptp(activep));
        const auto advanceElapsedp = [&]() -> AstNodeStmt* {
            if (!elapsedp) return nullptr;
            return new AstIf{
                flp,
                new AstLt{flp, new AstVarRef{flp, elapsedp, VAccess::READ},
                          new AstConst{flp, elapsedCeiling}},
                new AstAssign{flp, new AstVarRef{flp, elapsedp, VAccess::WRITE},
                              new AstAdd{flp, new AstVarRef{flp, elapsedp, VAccess::READ},
                                         new AstConst{flp, 1U}}}};
        };
        if (unbounded) {
            AstLoop* const searchLoopp = new AstLoop{flp};
            searchLoopp->addStmtsp(
                new AstLoopTest{flp, searchLoopp, new AstLogNot{flp, condClonep()}});
            searchLoopp->addStmtsp(new AstEventControl{flp, nextSenTreep(), nullptr});
            if (AstNodeStmt* const advancep = advanceElapsedp()) {
                searchLoopp->addStmtsp(advancep);
            }
            bodyp->addStmtsp(searchLoopp);
            bodyp->addStmtsp(new AstPExprClause{flp});
        } else {
            AstVar* const searchCountp
                = new AstVar{flp, VVarType::BLOCKTEMP, "__VeventuallySearchCount",
                             nodep->findBasicDType(VBasicDTypeKwd::UINT32)};
            searchCountp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
            bodyp->addDeclsp(searchCountp);
            bodyp->addStmtsp(new AstAssign{flp, new AstVarRef{flp, searchCountp, VAccess::WRITE},
                                           new AstConst{flp, hi - lo}});
            AstLoop* const searchLoopp = new AstLoop{flp};
            searchLoopp->addStmtsp(new AstLoopTest{
                flp, searchLoopp,
                new AstLogAnd{flp, new AstLogNot{flp, condClonep()},
                              new AstNeq{flp, new AstVarRef{flp, searchCountp, VAccess::READ},
                                         new AstConst{flp, 0}}}});
            searchLoopp->addStmtsp(new AstEventControl{flp, nextSenTreep(), nullptr});
            if (AstNodeStmt* const advancep = advanceElapsedp()) {
                searchLoopp->addStmtsp(advancep);
            }
            searchLoopp->addStmtsp(
                new AstAssign{flp, new AstVarRef{flp, searchCountp, VAccess::WRITE},
                              new AstSub{flp, new AstVarRef{flp, searchCountp, VAccess::READ},
                                         new AstConst{flp, 1}}});
            bodyp->addStmtsp(searchLoopp);
            bodyp->addStmtsp(new AstIf{flp, condClonep(), new AstPExprClause{flp},
                                       new AstPExprClause{flp, false}});
        }
        bodyp->addStmtsp(getProcessAssocArrayDelete(new AstVarRef{flp, activep, VAccess::WRITE}));

        // Resolve every still-live root attempt at end of simulation.  Use the assertion process
        // registry as the authority rather than the search bookkeeping above: disable iff and
        // $assertkill destroy a suspended coroutine immediately, before it can erase its process
        // key from waitingp/activep.  Counting those stale keys would publish a phantom strong
        // failure or weak success after a canceled attempt.  The process registry already groups
        // child branches by root and excludes completed or killed processes.
        AstNodeStmt* finalp = nullptr;
        if (AstNodeCoverOrAssert* const assertionp = enclosingAssertion(nodep)) {
            finalp = newProcessFinalOutcome(assertionp, /*pass=*/!nodep->isStrong());
        } else {
            // A liveness-property combiner temporarily detaches its child eventually operands
            // before lowering them.  Their finalizers are consumed by the outer outcome tree,
            // so retain local accounting until that combiner installs its root-owned finalizer.
            AstVar* const activeCountp = new AstVar{flp, VVarType::BLOCKTEMP, "__VassertCount",
                                                    nodep->findBasicDType(VBasicDTypeKwd::UINT32)};
            activeCountp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
            AstBegin* const localFinalp = new AstBegin{flp, "", nullptr, true};
            localFinalp->addDeclsp(activeCountp);
            const auto addFinalSet = [&](AstVar* setp) {
                localFinalp->addStmtsp(new AstAssign{
                    flp, new AstVarRef{flp, activeCountp, VAccess::WRITE},
                    getProcessAssocArraySize(new AstVarRef{flp, setp, VAccess::READ})});
                AstLoop* const finalLoopp = new AstLoop{flp};
                finalLoopp->addStmtsp(new AstLoopTest{
                    flp, finalLoopp,
                    new AstNeq{flp, new AstVarRef{flp, activeCountp, VAccess::READ},
                               new AstConst{flp, 0}}});
                finalLoopp->addStmtsp(new AstPExprClause{flp, /*pass=*/!nodep->isStrong()});
                finalLoopp->addStmtsp(
                    new AstAssign{flp, new AstVarRef{flp, activeCountp, VAccess::WRITE},
                                  new AstSub{flp, new AstVarRef{flp, activeCountp, VAccess::READ},
                                             new AstConst{flp, 1}}});
                localFinalp->addStmtsp(finalLoopp);
            };
            if (waitingp) addFinalSet(waitingp);
            addFinalSet(activep);
            finalp = localFinalp;
        }
        if (!usedSenTree) VL_DO_DANGLING(pushDeletep(sentreep), sentreep);
        VL_DO_DANGLING(pushDeletep(condTemplatep), condTemplatep);

        m_pexprp = new AstPExpr{flp, bodyp, finalp, nodep->dtypep()};
        // Unlike cycle-delay lowering, eventually uses explicit event controls in its search
        // loops. Mark it so generic PExpr disable handling can terminate those loops without
        // emitting an assertion outcome while still running their unconditional cleanup.
        m_pexprp->user3(true);
        VL_RESTORER(m_hasCycleDelay);
        m_hasCycleDelay = false;
        iterate(bodyp);
        iterate(finalp);

        if (m_hasCycleDelay) {
            nodep->v3warn(E_UNSUPPORTED, "Unsupported: cycle delay in s_eventually");
            nodep->replaceWith(new AstConst{nodep->fileline(), AstConst::BitFalse{}});
            VL_DO_DANGLING(pushDeletep(nodep), nodep);
            VL_DO_DANGLING(m_pexprp->deleteTree(), m_pexprp);
            return;
        }

        nodep->replaceWith(m_pexprp);
        VL_DO_DANGLING(pushDeletep(nodep), nodep);
    }
    void visit(AstStable* nodep) override {
        if (nodep->user1SetOnce()) return;
        iterateChildren(nodep);
        checkSamplingFuncDType(nodep, nodep->exprp(), true);
        FileLine* const fl = nodep->fileline();
        AstNodeExpr* exprp = nodep->exprp()->unlinkFrBack();
        AstSenTree* sentreep = nodep->sentreep();
        if (sentreep) sentreep->unlinkFrBack();
        AstPast* const pastp = new AstPast{fl, exprp, nullptr};
        pastp->dtypeFrom(exprp);
        pastp->sentreep(newSenTree(nodep, sentreep));
        // `$stable` is case equality, not logical equality (IEEE 1800-2023
        // 16.9.3/F.3.4.4); in particular X-to-X and Z-to-Z are stable.
        exprp = new AstEqCase{fl, pastp, exprp->cloneTreePure(false)};
        exprp->dtypeSetBit();
        nodep->replaceWith(exprp);
        VL_DO_DANGLING(pushDeletep(nodep), nodep);
    }
    void visit(AstSteady* nodep) override {
        if (nodep->user1SetOnce()) return;
        iterateChildren(nodep);
        checkSamplingFuncDType(nodep, nodep->exprp());
        FileLine* const fl = nodep->fileline();
        AstNodeExpr* exprp = nodep->exprp()->unlinkFrBack();
        if (exprp->width() > 1) exprp = new AstSel{fl, exprp, 0, 1};
        AstNodeExpr* const futurep = new AstFuture{fl, exprp, newSenTree(nodep)};
        futurep->dtypeFrom(exprp);
        exprp = new AstEq{fl, exprp->cloneTreePure(false), futurep};
        exprp->dtypeSetBit();
        nodep->replaceWith(exprp);
        VL_DO_DANGLING(pushDeletep(nodep), nodep);
    }
    void visit(AstSampled* nodep) override {
        iterateChildren(nodep);
        if (!nodep->internal()) checkSamplingFuncDType(nodep, nodep->exprp());
    }

    // Validate repetition count: must be a non-negative elaboration-time constant.
    // Shared by goto [->N] and nonconsecutive [=N] repetition.
    // On error, replaces nodep with BitFalse placeholder and returns nullptr.
    const AstConst* validateRepCount(AstNode* nodep, AstNodeExpr*& countp) {
        countp = V3Const::constifyEdit(countp);
        const AstConst* const constp = VN_CAST(countp, Const);
        if (!constp) {
            nodep->v3error("Repetition count is not an elaboration-time constant"
                           " (IEEE 1800-2023 16.9.2)");
            VL_DO_DANGLING(pushDeletep(countp), countp);
            nodep->replaceWith(new AstConst{nodep->fileline(), AstConst::BitFalse{}});
            VL_DO_DANGLING(pushDeletep(nodep), nodep);
            return nullptr;
        }
        if (constp->toSInt() < 0) {
            nodep->v3error("Repetition count must be non-negative"
                           " (IEEE 1800-2023 16.9.2)");
            VL_DO_DANGLING(pushDeletep(countp), countp);
            nodep->replaceWith(new AstConst{nodep->fileline(), AstConst::BitFalse{}});
            VL_DO_DANGLING(pushDeletep(nodep), nodep);
            return nullptr;
        }
        // V3Width rejects an empty match where IEEE 1800-2023 16.12.22 forbids one, while
        // V3AssertNfa expands legal zero-minimum concatenations before this process-only path.
        UASSERT_OBJ(!constp->isZero(), nodep,
                    "Zero repetition count should have been handled before V3AssertPre");
        return constp;
    }

    // Lower goto/nonconsecutive repetition to a counter-based PExpr loop.
    // IEEE 1800-2023 16.9.2:
    //   Goto [->N]: count N occurrences, then check consequent
    //   Nonconsec [=N] = [->N] ##1 !b[*0:$]: count N, then scan trailing !b window
    // Generated structure for goto [->N]:
    //   begin
    //     automatic uint32 cnt = 0;
    //     loop { test(cnt < N); if (sampled(expr)) cnt++; if (cnt < N) @(clk); }
    //     // consequent check or pass clause
    //   end
    // Generated structure for nonconsec [=N] with implication:
    //   begin
    //     automatic uint32 cnt = 0;
    //     loop { test(cnt < N); if (sampled(expr)) cnt++; if (cnt < N) @(clk); }
    //     @(clk);  // ##1
    //     if (!isOverlapped) @(clk);  // |=> delay
    //     loop { if (sampled(expr)) fail; if (sampled(rhs)) pass; @(clk); }
    //   end
    AstPExpr* createRepPExpr(FileLine* flp, AstNodeExpr* exprp, AstNodeExpr* countp,
                             AstNodeExpr* rhsp, bool isOverlapped, bool isNonConsec,
                             AstNodeExpr* throughoutp = nullptr) {
        AstSenItem* const sensesp = m_senip;
        UASSERT_OBJ(sensesp, exprp, "Repetition requires a clock");

        AstNode* matchItemsp = nullptr;
        if (AstExprStmt* const itemp = VN_CAST(exprp, ExprStmt)) {
            exprp = itemp->resultp()->unlinkFrBack();
            if (itemp->stmtsp()) matchItemsp = itemp->stmtsp()->unlinkFrBackWithNext();
            VL_DO_DANGLING(pushDeletep(itemp), itemp);
        }

        const std::string name
            = isNonConsec ? m_nonConsRepNames.get(exprp) : m_gotoRepNames.get(exprp);
        AstVar* const cntVarp = new AstVar{flp, VVarType::BLOCKTEMP, name + "__counter",
                                           exprp->findBasicDType(VBasicDTypeKwd::UINT32)};
        cntVarp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);

        AstBegin* const beginp = new AstBegin{flp, name + "__block", cntVarp, true};
        beginp->addStmtsp(
            new AstAssign{flp, new AstVarRef{flp, cntVarp, VAccess::WRITE}, new AstConst{flp, 0}});

        AstVar* activep = nullptr;
        if (throughoutp) {
            activep = new AstVar{flp, VVarType::BLOCKTEMP, name + "__throughoutActive",
                                 exprp->findBitDType()};
            activep->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
            beginp->addDeclsp(activep);
            beginp->addStmtsp(new AstAssign{flp, new AstVarRef{flp, activep, VAccess::WRITE},
                                            new AstConst{flp, AstConst::BitTrue{}}});
        }

        // IEEE 1800-2023 16.9.2.1 makes (!expr[*0] ##1 expr) equivalent to
        // (##0 expr), so an occurrence on the attempt's start tick is eligible. The loop waits
        // only while it still needs another occurrence.

        // Counting loop: find N occurrences of expr (shared by goto and nonconsec)
        AstLoop* const loopp = new AstLoop{flp};
        AstNodeExpr* loopCondp = new AstLt{flp, new AstVarRef{flp, cntVarp, VAccess::READ},
                                           countp->cloneTreePure(false)};
        AstIf* throughoutCheckp = nullptr;
        if (activep) {
            loopCondp = new AstLogAnd{flp, new AstVarRef{flp, activep, VAccess::READ}, loopCondp};
            AstBegin* const failedp = new AstBegin{flp, "", nullptr, true};
            failedp->addStmtsp(new AstPExprClause{flp, false});
            failedp->addStmtsp(new AstAssign{flp, new AstVarRef{flp, activep, VAccess::WRITE},
                                             new AstConst{flp, AstConst::BitFalse{}}});
            throughoutCheckp = new AstIf{flp, new AstLogNot{flp, throughoutp}, failedp};
        }
        loopp->addStmtsp(new AstLoopTest{flp, loopp, loopCondp});
        if (throughoutCheckp) loopp->addStmtsp(throughoutCheckp);
        // if (expr) cnt++ -- sampled is applied to whole property expr by V3Assert
        AstBegin* const occurrencep = new AstBegin{flp, "", matchItemsp, true};
        occurrencep->addStmtsp(new AstAssign{
            flp, new AstVarRef{flp, cntVarp, VAccess::WRITE},
            new AstAdd{flp, new AstVarRef{flp, cntVarp, VAccess::READ}, new AstConst{flp, 1}}});
        AstNodeExpr* occurrenceCondp = exprp;
        if (activep) {
            occurrenceCondp
                = new AstLogAnd{flp, new AstVarRef{flp, activep, VAccess::READ}, occurrenceCondp};
        }
        loopp->addStmtsp(new AstIf{flp, occurrenceCondp, occurrencep});
        AstNodeExpr* waitp = new AstLt{flp, new AstVarRef{flp, cntVarp, VAccess::READ}, countp};
        if (activep) {
            waitp = new AstLogAnd{flp, new AstVarRef{flp, activep, VAccess::READ}, waitp};
        }
        loopp->addStmtsp(new AstIf{
            flp, waitp,
            new AstEventControl{flp, new AstSenTree{flp, sensesp->cloneTree(false)}, nullptr}});

        beginp->addStmtsp(loopp);

        if (isNonConsec && rhsp) {
            // IEEE 16.9.2: b[=N] = b[->N] ##1 !b[*0:$]
            // Trailing window: ##1 advance, then scan !expr cycles checking rhs.
            // Window closes when expr becomes true again (fail if rhs was never true).
            beginp->addStmtsp(new AstEventControl{
                flp, new AstSenTree{flp, sensesp->cloneTree(false)}, nullptr});  // ##1
            if (!isOverlapped) {
                beginp->addStmtsp(new AstEventControl{
                    flp, new AstSenTree{flp, sensesp->cloneTree(false)}, nullptr});  // |=>
            }
            // Window loop: check rhs at each !expr cycle (done variable for termination)
            AstVar* const doneVarp
                = new AstVar{flp, VVarType::BLOCKTEMP, name + "__done", exprp->findBitDType()};
            doneVarp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
            // Keep declarations in the begin's declaration list. Placing this variable in the
            // statement list after timing controls makes V3Fork/V3Task split its declaration
            // and references across different coroutine scopes, leaving a stale AstVarScope
            // when the extracted task is inlined.
            beginp->addDeclsp(doneVarp);
            beginp->addStmtsp(new AstAssign{flp, new AstVarRef{flp, doneVarp, VAccess::WRITE},
                                            new AstConst{flp, AstConst::BitFalse{}}});
            auto setDone = [&]() {
                return new AstAssign{flp, new AstVarRef{flp, doneVarp, VAccess::WRITE},
                                     new AstConst{flp, AstConst::BitTrue{}}};
            };
            AstLoop* const windowp = new AstLoop{flp};
            // LoopTest: continue while !done
            windowp->addStmtsp(new AstLoopTest{
                flp, windowp, new AstNot{flp, new AstVarRef{flp, doneVarp, VAccess::READ}}});
            // if (expr) { fail; done = 1; } -- window closed, expr true again
            AstBegin* const failBlockp = new AstBegin{flp, "", nullptr, true};
            failBlockp->addStmtsp(new AstPExprClause{flp, false});
            failBlockp->addStmtsp(setDone());
            windowp->addStmtsp(new AstIf{flp, exprp->cloneTreePure(false), failBlockp});
            // if (rhs) { pass; done = 1; } -- consequent true at this !expr endpoint
            AstBegin* const passBlockp = new AstBegin{flp, "", nullptr, true};
            passBlockp->addStmtsp(new AstPExprClause{flp, true});
            passBlockp->addStmtsp(setDone());
            windowp->addStmtsp(new AstIf{flp, rhsp, passBlockp});
            // @(clk) -- advance to next cycle in window
            windowp->addStmtsp(
                new AstEventControl{flp, new AstSenTree{flp, sensesp->cloneTree(false)}, nullptr});
            beginp->addStmtsp(windowp);
        } else if (isNonConsec) {
            // The empty trailing suffix makes the final occurrence tick itself the earliest
            // endpoint of a standalone nonconsecutive repetition.
            beginp->addStmtsp(new AstPExprClause{flp, true});
        } else if (rhsp) {
            // Goto rep: check consequent once at match endpoint
            if (!isOverlapped) {
                beginp->addStmtsp(new AstEventControl{
                    flp, new AstSenTree{flp, sensesp->cloneTree(false)}, nullptr});
            }
            beginp->addStmtsp(new AstIf{flp, rhsp, new AstPExprClause{flp, true},
                                        new AstPExprClause{flp, false}});
        } else {
            // Standalone goto: pass after counting
            AstNode* const passedp = new AstPExprClause{flp, true};
            beginp->addStmtsp(activep
                                  ? static_cast<AstNode*>(new AstIf{
                                        flp, new AstVarRef{flp, activep, VAccess::READ}, passedp})
                                  : passedp);
        }

        return new AstPExpr{flp, beginp, exprp->findBitDType()};
    }

    // Reject a [=M:N] nonconsecutive range that has no process-owned consumer.
    // Direct properties and simple implication consequents consume the earliest legal endpoint;
    // antecedents and cover sequences use separate all-endpoint producers. More complex parent
    // expressions must not silently treat the repetition as a Boolean leaf.
    bool rejectNonconsecRange(AstNode* nodep, AstNodeExpr* maxCountp) {
        if (!maxCountp) return false;
        nodep->v3warn(E_UNSUPPORTED, "Unsupported: [=M:N] nonconsecutive range repetition"
                                     " (IEEE 1800-2023 16.9.2)");
        nodep->replaceWith(new AstConst{nodep->fileline(), AstConst::BitFalse{}});
        VL_DO_DANGLING(pushDeletep(nodep), nodep);
        return true;
    }

    void visit(AstSGotoRep* nodep) override {
        // Standalone goto rep (not inside implication antecedent)
        iterateChildren(nodep);
        FileLine* const flp = nodep->fileline();
        AstNodeExpr* countp = nodep->countp()->unlinkFrBack();
        if (!validateRepCount(nodep, countp)) return;
        AstNodeExpr* const exprp = nodep->exprp()->unlinkFrBack();
        AstPExpr* const pexprp = createRepPExpr(flp, exprp, countp, nullptr, true, false);
        nodep->replaceWith(pexprp);
        VL_DO_DANGLING(pushDeletep(nodep), nodep);
    }

    void visit(AstSNonConsRep* nodep) override {
        // Standalone nonconsecutive rep (not inside implication antecedent)
        iterateChildren(nodep);
        FileLine* const flp = nodep->fileline();
        AstNodeExpr* countp = nodep->countp()->unlinkFrBack();
        if (!validateRepCount(nodep, countp)) return;
        // A direct property or implication consequent has existential sequence semantics. The
        // first endpoint of [=M:N] is therefore the first endpoint of [=M]; later accepted counts
        // matter only to all-endpoint consumers or to a following sequence concatenation.
        AstNodeExpr* const exprp = nodep->exprp()->unlinkFrBack();
        AstPExpr* const pexprp = createRepPExpr(flp, exprp, countp, nullptr, true, true);
        nodep->replaceWith(pexprp);
        VL_DO_DANGLING(pushDeletep(nodep), nodep);
    }

    void visit(AstFuncRef* nodep) override {
        // IEEE 1800-2023 16.8: Inline sequence instances wherever they appear
        // in the expression tree (inside implications, boolean ops, nested refs, etc.)
        if (AstSequence* const seqp = VN_CAST(nodep->taskp(), Sequence)) {
            substituteSequenceCall(nodep, seqp);
            // The FuncRef has been replaced; do not access nodep after this point.
            // The replacement node will be visited by the parent's iterateChildren.
            return;
        }
        iterateChildren(nodep);
    }

    AstNode* detachDirectMatchItems(AstNodeExpr*& exprp) {
        AstExprStmt* const itemp = VN_CAST(exprp, ExprStmt);
        if (!itemp) return nullptr;
        exprp = itemp->resultp()->unlinkFrBack();
        AstNode* const itemsp
            = itemp->stmtsp() ? itemp->stmtsp()->unlinkFrBackWithNext() : nullptr;
        VL_DO_DANGLING(pushDeletep(itemp), itemp);
        return itemsp;
    }

    // Advance every fixed-suffix candidate of ##[N:$] in one attempt-owned queue. Each queue
    // record is an endpoint token containing its due clock, suffix state, and a complete copy of
    // the assertion locals. Processing records in launch order makes the first successful token
    // the earliest match; setting done immediately suppresses later candidates and side effects.
    AstNode* lowerUnboundedFirstMatchMultiCycleSuffix(AstSExpr* rangedp, AstNode* onMatchp,
                                                      LinearRejectKind rejectKind) {
        FileLine* const flp = rangedp->fileline();
        AstDelay* const delayp = VN_AS(rangedp->delayp(), Delay);
        const unsigned lo = VN_AS(delayp->lhsp(), Const)->toUInt();
        AstNodeExpr* const prefixp
            = rangedp->preExprp()
                  ? rangedp->preExprp()->unlinkFrBack()
                  : static_cast<AstNodeExpr*>(new AstConst{flp, AstConst::BitTrue{}});
        AstNodeExpr* const suffixp = rangedp->exprp()->unlinkFrBack();
        const std::vector<AstVar*> attemptLocals = m_dynamicPropLocals;

        AstBegin* const searchp = new AstBegin{flp, "", nullptr, true};
        std::unordered_map<const AstVar*, AstVar*> suffixLocalMap;
        std::vector<AstVar*> suffixLocals;
        for (AstVar* const localp : attemptLocals) {
            AstVar* const scratchp
                = new AstVar{localp->fileline(), VVarType::BLOCKTEMP,
                             m_propVarNames.get(localp) + "__firstMatchSuffix", localp->dtypep()};
            copyOriginalName(scratchp, localp);
            scratchp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
            suffixLocalMap.emplace(localp, scratchp);
            suffixLocals.push_back(scratchp);
            searchp->addDeclsp(scratchp);
        }
        rebindAttemptLocals(suffixp, suffixLocalMap);
        rebindAttemptLocals(onMatchp, suffixLocalMap);

        struct State final {
            unsigned id;
            int offset;
            unsigned nextId;
            int nextOffset;
            bool final;
            std::vector<FixedPathCheck> checks;
        };
        std::map<int, std::vector<FixedPathCheck>> offsetChecks;
        const int suffixEnd = flattenFixedPathChecks(suffixp, 0, offsetChecks);
        UASSERT_OBJ(suffixEnd >= 0 && !offsetChecks.empty(), suffixp,
                    "Unflattenable unbounded first_match suffix");
        std::vector<State> states;
        for (const auto& pair : offsetChecks) {
            states.push_back(State{static_cast<unsigned>(states.size()), pair.first, 0U, 0, false,
                                   pair.second});
        }
        for (size_t index = 0; index < states.size(); ++index) {
            if (index + 1 < states.size()) {
                states[index].nextId = states[index + 1].id;
                states[index].nextOffset = states[index + 1].offset;
            } else {
                states[index].final = true;
            }
        }

        AstNodeDType* const uint32DTypep = rangedp->findBasicDType(VBasicDTypeKwd::UINT32);
        AstNodeDType* const uint64DTypep = rangedp->findUInt64DType();
        TemporalStateTokenQueues queues{
            newAutomaticQueue(flp, "__VfirstMatchSuffixDueQueue", uint64DTypep),
            newAutomaticQueue(flp, "__VfirstMatchSuffixStateQueue", uint32DTypep),
            {}};
        searchp->addDeclsp(queues.duep);
        searchp->addDeclsp(queues.statep);
        for (AstVar* const localp : attemptLocals) {
            AstVar* const queuep = newAutomaticQueue(
                flp, m_propVarNames.get(localp) + "__firstMatchSuffixQueue", localp->dtypep());
            queues.localsp.push_back(queuep);
            searchp->addDeclsp(queuep);
        }

        AstVar* const cyclep
            = new AstVar{flp, VVarType::BLOCKTEMP, "__VfirstMatchSuffixCycle", uint64DTypep};
        AstVar* const duep
            = new AstVar{flp, VVarType::BLOCKTEMP, "__VfirstMatchSuffixDue", uint64DTypep};
        AstVar* const statep
            = new AstVar{flp, VVarType::BLOCKTEMP, "__VfirstMatchSuffixState", uint32DTypep};
        AstVar* const pendingp
            = new AstVar{flp, VVarType::BLOCKTEMP, "__VfirstMatchSuffixPending", uint32DTypep};
        AstVar* const indexp
            = new AstVar{flp, VVarType::BLOCKTEMP, "__VfirstMatchSuffixIndex", uint32DTypep};
        AstVar* const tokenActivep = new AstVar{
            flp, VVarType::BLOCKTEMP, "__VfirstMatchSuffixTokenActive", rangedp->findBitDType()};
        AstVar* const donep = new AstVar{flp, VVarType::BLOCKTEMP, "__VfirstMatchSuffixDone",
                                         rangedp->findBitDType()};
        for (AstVar* const varp : {cyclep, duep, statep, pendingp, indexp, tokenActivep, donep}) {
            varp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
            searchp->addDeclsp(varp);
        }
        searchp->addStmtsp(new AstAssign{flp, new AstVarRef{flp, cyclep, VAccess::WRITE},
                                         new AstConst{flp, AstConst::Unsized64{}, lo}});
        searchp->addStmtsp(new AstAssign{flp, new AstVarRef{flp, donep, VAccess::WRITE},
                                         new AstConst{flp, AstConst::BitFalse{}}});

        AstVar* disableCntp = nullptr;
        AstVar* initialCntp = nullptr;
        if (m_disablep) {
            disableCntp
                = new AstVar{flp, VVarType::MODULETEMP, m_disableCntNames.get(""), uint32DTypep};
            disableCntp->lifetime(VLifetime::STATIC_EXPLICIT);
            AstAssign* const incrp
                = new AstAssign{flp, new AstVarRef{flp, disableCntp, VAccess::WRITE},
                                new AstAdd{flp, new AstVarRef{flp, disableCntp, VAccess::READ},
                                           new AstConst{flp, 1U}}};
            disableCntp->addNextHere(
                new AstAlways{flp, VAlwaysKwd::ALWAYS,
                              new AstSenTree{flp, new AstSenItem{flp, VEdgeType::ET_POSEDGE,
                                                                 m_disablep->cloneTree(false)}},
                              incrp});
            m_modp->addStmtsp(disableCntp);
            initialCntp = new AstVar{flp, VVarType::BLOCKTEMP, "__VfirstMatchSuffixDisableEpoch",
                                     uint32DTypep};
            initialCntp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
            searchp->addDeclsp(initialCntp);
            searchp->addStmtsp(new AstAssign{flp, new AstVarRef{flp, initialCntp, VAccess::WRITE},
                                             new AstVarRef{flp, disableCntp, VAccess::READ}});
        }
        const auto activep = [&]() -> AstNodeExpr* {
            if (!disableCntp) return new AstConst{flp, AstConst::BitTrue{}};
            return new AstEq{flp, new AstVarRef{flp, initialCntp, VAccess::READ},
                             new AstVarRef{flp, disableCntp, VAccess::READ}};
        };

        if (lo) { searchp->addStmtsp(new AstDelay{flp, new AstConst{flp, lo}, /*isCycle=*/true}); }

        AstCaseItem* caseItemsp = nullptr;
        for (const State& state : states) {
            AstBegin* const stateBodyp = new AstBegin{flp, "", nullptr, true};
            stateBodyp->addStmtsp(new AstAssign{flp,
                                                new AstVarRef{flp, tokenActivep, VAccess::WRITE},
                                                new AstConst{flp, AstConst::BitTrue{}}});
            for (const FixedPathCheck& check : state.checks) {
                if (check.condp) {
                    stateBodyp->addStmtsp(new AstIf{
                        flp, new AstVarRef{flp, tokenActivep, VAccess::READ},
                        new AstAssign{flp, new AstVarRef{flp, tokenActivep, VAccess::WRITE},
                                      check.condp->cloneTreePure(false)}});
                } else if (check.itemsp) {
                    stateBodyp->addStmtsp(
                        new AstIf{flp, new AstVarRef{flp, tokenActivep, VAccess::READ},
                                  check.itemsp->cloneTree(true)});
                }
            }
            AstBegin* const acceptedp = new AstBegin{flp, "", nullptr, true};
            if (state.final) {
                acceptedp->addStmtsp(new AstAssign{flp, new AstVarRef{flp, donep, VAccess::WRITE},
                                                   new AstConst{flp, AstConst::BitTrue{}}});
                acceptedp->addStmtsp(onMatchp);
            } else {
                addTemporalStateToken(
                    acceptedp, flp, queues,
                    new AstAdd{
                        flp, new AstVarRef{flp, cyclep, VAccess::READ},
                        new AstConst{flp, AstConst::Unsized64{},
                                     static_cast<uint64_t>(state.nextOffset - state.offset)}},
                    new AstConst{flp, state.nextId}, suffixLocals);
            }
            stateBodyp->addStmtsp(
                new AstIf{flp, new AstVarRef{flp, tokenActivep, VAccess::READ}, acceptedp});
            AstCaseItem* const itemp
                = new AstCaseItem{flp, new AstConst{flp, state.id}, stateBodyp};
            caseItemsp = AstNode::addNextNull(caseItemsp, itemp);
        }
        AstCase* const stateCasep = new AstCase{
            flp, VCaseType::CT_CASE, new AstVarRef{flp, statep, VAccess::READ}, caseItemsp};

        AstLoop* const loopp = new AstLoop{flp};
        loopp->unroll(VOptionBool::OPT_FALSE);
        loopp->addStmtsp(new AstLoopTest{
            flp, loopp,
            new AstLogAnd{flp, activep(),
                          new AstLogNot{flp, new AstVarRef{flp, donep, VAccess::READ}}}});
        AstBegin* const publishp = new AstBegin{flp, "", nullptr, true};
        addTemporalStateToken(
            publishp, flp, queues,
            new AstAdd{flp, new AstVarRef{flp, cyclep, VAccess::READ},
                       new AstConst{flp, AstConst::Unsized64{},
                                    static_cast<uint64_t>(states.front().offset)}},
            new AstConst{flp, states.front().id}, attemptLocals);
        loopp->addStmtsp(publishp);
        loopp->addStmtsp(new AstAssign{flp, new AstVarRef{flp, pendingp, VAccess::WRITE},
                                       newQueueSize(flp, queues.duep)});
        loopp->addStmtsp(
            new AstAssign{flp, new AstVarRef{flp, indexp, VAccess::WRITE}, new AstConst{flp, 0U}});
        AstLoop* const tokenLoopp = new AstLoop{flp};
        tokenLoopp->unroll(VOptionBool::OPT_FALSE);
        tokenLoopp->addStmtsp(
            new AstLoopTest{flp, tokenLoopp,
                            new AstLt{flp, new AstVarRef{flp, indexp, VAccess::READ},
                                      new AstVarRef{flp, pendingp, VAccess::READ}}});
        tokenLoopp->addStmtsp(newQueuePopFront(flp, queues.duep, duep));
        tokenLoopp->addStmtsp(newQueuePopFront(flp, queues.statep, statep));
        for (size_t index = 0; index < suffixLocals.size(); ++index) {
            tokenLoopp->addStmtsp(
                newQueuePopFront(flp, queues.localsp[index], suffixLocals[index]));
        }
        AstBegin* const futurep = new AstBegin{flp, "", nullptr, true};
        addTemporalStateToken(futurep, flp, queues, new AstVarRef{flp, duep, VAccess::READ},
                              new AstVarRef{flp, statep, VAccess::READ}, suffixLocals);
        AstNodeExpr* const canRunp = new AstLogAnd{
            flp, activep(), new AstLogNot{flp, new AstVarRef{flp, donep, VAccess::READ}}};
        AstIf* const dueCheckp
            = new AstIf{flp,
                        new AstLogAnd{flp, canRunp,
                                      new AstLte{flp, new AstVarRef{flp, duep, VAccess::READ},
                                                 new AstVarRef{flp, cyclep, VAccess::READ}}},
                        stateCasep, futurep};
        tokenLoopp->addStmtsp(dueCheckp);
        tokenLoopp->addStmtsp(new AstAssign{
            flp, new AstVarRef{flp, indexp, VAccess::WRITE},
            new AstAdd{flp, new AstVarRef{flp, indexp, VAccess::READ}, new AstConst{flp, 1U}}});
        loopp->addStmtsp(tokenLoopp);
        AstBegin* const advancep = new AstBegin{flp, "", nullptr, true};
        advancep->addStmtsp(new AstDelay{flp, new AstConst{flp, 1U}, /*isCycle=*/true});
        advancep->addStmtsp(
            new AstAssign{flp, new AstVarRef{flp, cyclep, VAccess::WRITE},
                          new AstAdd{flp, new AstVarRef{flp, cyclep, VAccess::READ},
                                     new AstConst{flp, AstConst::Unsized64{}, 1ULL}}});
        loopp->addStmtsp(
            new AstIf{flp,
                      new AstLogAnd{flp, activep(),
                                    new AstLogNot{flp, new AstVarRef{flp, donep, VAccess::READ}}},
                      advancep});
        searchp->addStmtsp(loopp);

        AstNode* const resultp = lowerFixedLinearSequence(prefixp, searchp, rejectKind);
        VL_DO_DANGLING(pushDeletep(suffixp), suffixp);
        VL_DO_DANGLING(pushDeletep(rangedp), rangedp);
        return resultp;
    }

    AstNode* lowerFirstMatchItems(AstExprStmt* nodep, AstNode* onMatchp,
                                  LinearRejectKind rejectKind, bool* handlesDisablep = nullptr) {
        AstSFirstMatch* const firstp = VN_CAST(nodep->resultp(), SFirstMatch);
        UASSERT_OBJ(firstp, nodep, "First-match lowering requires first_match expression");
        if (handlesDisablep) *handlesDisablep = false;

        // IEEE 1800-2023 16.9.8 and 16.11: first_match selects the earliest endpoint, then
        // executes its sequence match items in source order. Use a coroutine per assertion
        // start so overlapping attempts cannot share endpoint selection or payload lifetime.
        FileLine* const flp = nodep->fileline();
        AstNodeExpr* const sequencep = firstp->lhsp();
        const bool fixedLinear = isFixedLinearSequence(sequencep);
        const auto hasOnlyDirectItem = [](const AstNodeExpr* exprp) {
            const AstExprStmt* const itemp = VN_CAST(exprp, ExprStmt);
            return itemp ? !itemp->resultp()->exists([](const AstExprStmt*) { return true; })
                         : !exprp->exists([](const AstExprStmt*) { return true; });
        };
        const AstSExpr* const sequenceSExprp = VN_CAST(sequencep, SExpr);
        const bool branchingLinear = isLinearPropertyDisjunction(sequencep);
        const bool unboundedBranching = isUnboundedFirstMatchDisjunction(sequencep);
        const bool finiteExpanded = isFiniteRangedFirstMatchMultiCycleSuffix(sequencep);
        const bool unboundedMultiCycle = unboundedFirstMatchMultiCycleSuffix(sequencep) != nullptr;
        const bool finiteParallel
            = isFiniteAndSequenceWithinLimit(VN_CAST(sequencep, SAnd))
              || isFiniteIntersectSequenceWithinLimit(VN_CAST(sequencep, SIntersect))
              || isFiniteWithinSequenceWithinLimit(VN_CAST(sequencep, SWithin));
        const bool supportedRangePrefix = sequenceSExprp
                                          && (!sequenceSExprp->preExprp()
                                              || (isFixedLinearSequence(sequenceSExprp->preExprp())
                                                  && !sequenceSExprp->preExprp()->exists(
                                                      [](const AstSClocked*) { return true; })));
        const bool supportedNestedItems
            = fixedLinear || branchingLinear || unboundedBranching || finiteExpanded
              || unboundedMultiCycle || finiteParallel
              || (supportedRangePrefix && hasOnlyDirectItem(sequenceSExprp->exprp()));
        if (!supportedNestedItems) {
            nodep->v3warn(E_UNSUPPORTED,
                          "Unsupported: nested sequence match item inside first_match with "
                          "match items (IEEE 1800-2023 16.9.8, 16.11)");
            VL_DO_DANGLING(pushDeletep(onMatchp), onMatchp);
            return nullptr;
        }
        AstSExpr* const sexprp = VN_CAST(sequencep, SExpr);
        AstDelay* const delayp = sexprp ? VN_CAST(sexprp->delayp(), Delay) : nullptr;
        const bool finiteRange = delayp && delayp->isCycleDelay() && !delayp->isUnbounded()
                                 && VN_IS(delayp->lhsp(), Const)
                                 && (!delayp->isRangeDelay() || VN_IS(delayp->rhsp(), Const))
                                 && supportedRangePrefix && !hasMultiCycleSva(sexprp->exprp());
        const bool unboundedRange = delayp && delayp->isCycleDelay() && delayp->isUnbounded()
                                    && VN_IS(delayp->lhsp(), Const) && supportedRangePrefix
                                    && !hasMultiCycleSva(sexprp->exprp());
        if (!fixedLinear && !branchingLinear && !unboundedBranching && !finiteExpanded
            && !unboundedMultiCycle && !finiteParallel && !finiteRange && !unboundedRange) {
            nodep->v3warn(E_UNSUPPORTED,
                          "Unsupported: first_match with sequence match items on a non-linear "
                          "or unbounded sequence (IEEE 1800-2023 16.9.8, 16.11)");
            VL_DO_DANGLING(pushDeletep(onMatchp), onMatchp);
            return nullptr;
        }

        AstNode* const matchItemsp
            = nodep->stmtsp() ? nodep->stmtsp()->unlinkFrBackWithNext() : nullptr;
        AstBegin* const matchedp = new AstBegin{flp, "", matchItemsp, true};
        matchedp->addStmtsp(onMatchp);
        AstBegin* const bodyp = new AstBegin{flp, "", nullptr, true};

        if (fixedLinear) {
            AstNodeExpr* const linearp = firstp->lhsp()->unlinkFrBack();
            bodyp->addStmtsp(lowerFixedLinearSequence(linearp, matchedp, rejectKind));
            return bodyp;
        }
        if (branchingLinear) {
            AstNodeExpr* const branchesp = firstp->lhsp()->unlinkFrBack();
            bodyp->addStmtsp(lowerLinearPropertyDisjunction(branchesp, m_dynamicPropLocals,
                                                            matchedp, nullptr, rejectKind,
                                                            /*preserveTiedMatches=*/true));
            return bodyp;
        }
        if (unboundedBranching) {
            if (handlesDisablep) *handlesDisablep = true;
            AstSOr* const branchesp = VN_AS(firstp->lhsp()->unlinkFrBack(), SOr);
            bodyp->addStmtsp(lowerUnboundedFirstMatchDisjunction(branchesp, m_dynamicPropLocals,
                                                                 matchedp, rejectKind));
            return bodyp;
        }
        if (finiteExpanded) {
            AstSExpr* const rangedp = VN_AS(firstp->lhsp()->unlinkFrBack(), SExpr);
            AstDelay* const rangeDelayp = VN_AS(rangedp->delayp(), Delay);
            const unsigned lo = VN_AS(rangeDelayp->lhsp(), Const)->toUInt();
            const unsigned hi = VN_AS(rangeDelayp->rhsp(), Const)->toUInt();
            AstNodeExpr* const prefixp
                = rangedp->preExprp()
                      ? rangedp->preExprp()->unlinkFrBack()
                      : static_cast<AstNodeExpr*>(new AstConst{flp, AstConst::BitTrue{}});
            AstNodeExpr* const suffixp = rangedp->exprp()->unlinkFrBack();
            AstNodeExpr* disjunctionp = nullptr;
            for (unsigned offset = lo;; ++offset) {
                AstNodeExpr* const branchp
                    = new AstSExpr{flp, new AstConst{flp, AstConst::BitTrue{}},
                                   new AstDelay{rangeDelayp->fileline(), new AstConst{flp, offset},
                                                /*isCycle=*/true},
                                   suffixp->cloneTree(false)};
                disjunctionp
                    = disjunctionp
                          ? static_cast<AstNodeExpr*>(new AstSOr{flp, disjunctionp, branchp})
                          : branchp;
                if (offset == hi) break;
            }
            AstNode* const suffixSearchp = lowerLinearPropertyDisjunction(
                disjunctionp, m_dynamicPropLocals, matchedp, nullptr, rejectKind,
                /*preserveTiedMatches=*/true);
            bodyp->addStmtsp(lowerFixedLinearSequence(prefixp, suffixSearchp, rejectKind));
            VL_DO_DANGLING(pushDeletep(suffixp), suffixp);
            VL_DO_DANGLING(pushDeletep(rangedp), rangedp);
            return bodyp;
        }
        if (unboundedMultiCycle) {
            if (handlesDisablep) *handlesDisablep = true;
            AstSExpr* const rangedp = VN_AS(firstp->lhsp()->unlinkFrBack(), SExpr);
            bodyp->addStmtsp(
                lowerUnboundedFirstMatchMultiCycleSuffix(rangedp, matchedp, rejectKind));
            return bodyp;
        }
        if (finiteParallel) {
            AstNodeExpr* const parallelp = firstp->lhsp()->unlinkFrBack();
            if (AstSWithin* const withinp = VN_CAST(parallelp, SWithin)) {
                validateParallelFlowOut(withinp->lhsp(), withinp->rhsp(), matchedp, "within",
                                        m_dynamicPropLocals);
                bodyp->addStmtsp(lowerFiniteWithinSequence(
                    withinp, /*startOffset=*/0, ParallelEndpointMode::FIRST_ALL_TIES, matchedp,
                    newLinearReject(flp, rejectKind), m_dynamicPropLocals));
            } else if (AstSIntersect* const intersectp = VN_CAST(parallelp, SIntersect)) {
                validateParallelTreeFlowOut(intersectp, matchedp, m_dynamicPropLocals);
                bodyp->addStmtsp(lowerFiniteIntersectSequence(
                    intersectp, /*startOffset=*/0, ParallelEndpointMode::FIRST_ALL_TIES, matchedp,
                    newLinearReject(flp, rejectKind), m_dynamicPropLocals));
            } else {
                AstSAnd* const andp = VN_AS(parallelp, SAnd);
                validateParallelTreeFlowOut(andp, matchedp, m_dynamicPropLocals);
                bodyp->addStmtsp(lowerFiniteAndSequence(
                    andp, /*startOffset=*/0, ParallelEndpointMode::FIRST_ALL_TIES, matchedp,
                    newLinearReject(flp, rejectKind), m_dynamicPropLocals));
            }
            return bodyp;
        }
        AstNode* const rejectedp = newLinearReject(flp, rejectKind);

        // The direct ranged search below owns an explicit disable epoch because cancellation must
        // terminate its loop, not merely skip the statements after one delay.  Tell a standalone
        // caller not to install the generic delay-continuation guard a second time.
        if (handlesDisablep) *handlesDisablep = true;

        AstVar* disableCntp = nullptr;
        AstVar* initialCntp = nullptr;
        if (m_disablep) {
            disableCntp = new AstVar{flp, VVarType::MODULETEMP, m_disableCntNames.get(""),
                                     nodep->findBasicDType(VBasicDTypeKwd::UINT32)};
            disableCntp->lifetime(VLifetime::STATIC_EXPLICIT);
            AstAssign* const incrp
                = new AstAssign{flp, new AstVarRef{flp, disableCntp, VAccess::WRITE},
                                new AstAdd{flp, new AstVarRef{flp, disableCntp, VAccess::READ},
                                           new AstConst{flp, 1U}}};
            disableCntp->addNextHere(
                new AstAlways{flp, VAlwaysKwd::ALWAYS,
                              new AstSenTree{flp, new AstSenItem{flp, VEdgeType::ET_POSEDGE,
                                                                 m_disablep->cloneTree(false)}},
                              incrp});
            m_modp->addStmtsp(disableCntp);

            initialCntp = new AstVar{flp, VVarType::BLOCKTEMP, "__VfirstMatchDisableEpoch",
                                     nodep->findBasicDType(VBasicDTypeKwd::UINT32)};
            initialCntp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
            bodyp->addDeclsp(initialCntp);
            bodyp->addStmtsp(new AstAssign{flp, new AstVarRef{flp, initialCntp, VAccess::WRITE},
                                           new AstVarRef{flp, disableCntp, VAccess::READ}});
        }
        const auto activep = [&]() -> AstNodeExpr* {
            if (!disableCntp) return new AstConst{flp, AstConst::BitTrue{}};
            return new AstEq{flp, new AstVarRef{flp, initialCntp, VAccess::READ},
                             new AstVarRef{flp, disableCntp, VAccess::READ}};
        };

        {
            const unsigned lo = VN_AS(delayp->lhsp(), Const)->toUInt();
            const unsigned hi = finiteRange && delayp->isRangeDelay()
                                    ? VN_AS(delayp->rhsp(), Const)->toUInt()
                                    : lo;
            AstNodeExpr* prefixp
                = sexprp->preExprp()
                      ? sexprp->preExprp()->unlinkFrBack()
                      : static_cast<AstNodeExpr*>(new AstConst{flp, AstConst::BitTrue{}});
            AstNodeExpr* endpointp = sexprp->exprp()->unlinkFrBack();
            AstNode* const endpointItemsp = detachDirectMatchItems(endpointp);
            AstBegin* const searchp = new AstBegin{flp, "", nullptr, true};
            AstVar* const candidatep = new AstVar{flp, VVarType::BLOCKTEMP,
                                                  "__VfirstMatchCandidate", nodep->findBitDType()};
            candidatep->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
            searchp->addDeclsp(candidatep);
            const auto newCandidatep = [&]() {
                AstBegin* const candidateBodyp = new AstBegin{flp, "", nullptr, true};
                candidateBodyp->addStmtsp(
                    new AstAssign{flp, new AstVarRef{flp, candidatep, VAccess::WRITE},
                                  endpointp->cloneTreePure(false)});
                if (endpointItemsp) {
                    candidateBodyp->addStmtsp(
                        new AstIf{flp, new AstVarRef{flp, candidatep, VAccess::READ},
                                  new AstBegin{flp, "", endpointItemsp->cloneTree(true), true}});
                }
                return candidateBodyp;
            };
            if (lo != 0) {
                searchp->addStmtsp(new AstDelay{flp, new AstConst{flp, lo}, /*isCycle=*/true});
            }
            searchp->addStmtsp(new AstIf{flp, activep(), newCandidatep()});
            if (unboundedRange) {
                AstLoop* const loopp = new AstLoop{flp};
                loopp->addStmtsp(new AstLoopTest{
                    flp, loopp,
                    new AstLogAnd{
                        flp, activep(),
                        new AstLogNot{flp, new AstVarRef{flp, candidatep, VAccess::READ}}}});
                loopp->addStmtsp(new AstDelay{flp, new AstConst{flp, 1U}, /*isCycle=*/true});
                loopp->addStmtsp(new AstIf{flp, activep(), newCandidatep()});
                searchp->addStmtsp(loopp);
            } else if (hi > lo) {
                AstVar* const remainingp
                    = new AstVar{flp, VVarType::BLOCKTEMP, "__VfirstMatchRemaining",
                                 nodep->findBasicDType(VBasicDTypeKwd::UINT32)};
                remainingp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
                searchp->addDeclsp(remainingp);
                searchp->addStmtsp(new AstAssign{flp,
                                                 new AstVarRef{flp, remainingp, VAccess::WRITE},
                                                 new AstConst{flp, hi - lo}});
                AstLoop* const loopp = new AstLoop{flp};
                loopp->addStmtsp(new AstLoopTest{
                    flp, loopp,
                    new AstLogAnd{
                        flp, activep(),
                        new AstLogAnd{
                            flp, new AstLogNot{flp, new AstVarRef{flp, candidatep, VAccess::READ}},
                            new AstNeq{flp, new AstVarRef{flp, remainingp, VAccess::READ},
                                       new AstConst{flp, 0U}}}}});
                loopp->addStmtsp(new AstDelay{flp, new AstConst{flp, 1U}, /*isCycle=*/true});
                AstBegin* const nextCandidatep = new AstBegin{flp, "", nullptr, true};
                nextCandidatep->addStmtsp(newCandidatep());
                nextCandidatep->addStmtsp(
                    new AstAssign{flp, new AstVarRef{flp, remainingp, VAccess::WRITE},
                                  new AstSub{flp, new AstVarRef{flp, remainingp, VAccess::READ},
                                             new AstConst{flp, 1U}}});
                loopp->addStmtsp(new AstIf{flp, activep(), nextCandidatep});
                searchp->addStmtsp(loopp);
            }
            AstNodeExpr* const didMatchp
                = new AstLogAnd{flp, activep(), new AstVarRef{flp, candidatep, VAccess::READ}};
            AstNode* const finalElsep
                = rejectedp ? static_cast<AstNode*>(new AstIf{flp, activep(), rejectedp})
                            : nullptr;
            searchp->addStmtsp(new AstIf{flp, didMatchp, matchedp, finalElsep});
            bodyp->addStmtsp(lowerFixedLinearSequence(prefixp, searchp, rejectKind));
            VL_DO_DANGLING(pushDeletep(endpointp), endpointp);
            if (endpointItemsp) VL_DO_DANGLING(pushDeletep(endpointItemsp), endpointItemsp);
        }

        return bodyp;
    }

    void visit(AstExprStmt* nodep) override {
        if (rejectSuspendingMatchItems(nodep)) return;
        if (!VN_IS(nodep->resultp(), SFirstMatch)) {
            iterateChildren(nodep);
            return;
        }

        FileLine* const flp = nodep->fileline();
        bool handlesDisable = false;
        AstNode* const loweredp = lowerFirstMatchItems(
            nodep, new AstPExprClause{flp},
            m_underCover ? LinearRejectKind::NONE : LinearRejectKind::FAIL, &handlesDisable);
        if (!loweredp) {
            nodep->replaceWith(new AstConst{flp, AstConst::BitFalse{}});
            VL_DO_DANGLING(pushDeletep(nodep), nodep);
            deleteDynamicAttemptLocals();
            return;
        }
        AstBegin* const bodyp = new AstBegin{flp, "", nullptr, true};
        addDynamicAttemptLocals(bodyp);
        bodyp->addStmtsp(loweredp);

        AstPExpr* const pexprp = new AstPExpr{flp, bodyp, nodep->dtypep()};
        pexprp->user2(handlesDisable);
        nodep->replaceWith(pexprp);
        VL_DO_DANGLING(pushDeletep(nodep), nodep);
        iterate(pexprp);
    }
    void visit(AstImplication* nodep) override {
        if (nodep->sentreep()) return;  // Already processed

        // IEEE 1800-2023 16.11 permits a subroutine call as a sequence match item, but the
        // subroutine must return in the same time slot. A task containing an event/delay/wait
        // control would suspend the assertion evaluation and is therefore illegal. Diagnose it
        // while the linked task body is still available, then leave a well-formed replacement
        // for later passes so a user error cannot become an internal error.
        if (AstExprStmt* const exprStmtp = VN_CAST(nodep->lhsp(), ExprStmt)) {
            if (rejectSuspendingMatchItems(exprStmtp)) {
                nodep->replaceWith(new AstConst{nodep->fileline(), AstConst::BitFalse{}});
                VL_DO_DANGLING(pushDeletep(nodep), nodep);
                return;
            }
        }

        // Top-level followed-by is claimed by V3AssertNfa; anything reaching here
        // is nested inside iff/implies/or. IEEE 1800-2023 16.12.9 permits the
        // composition, but silent lowering would drop non-vacuous-fail semantics.
        if (nodep->isFollowedBy() && !isProcessConsAntecedent(nodep)
            && !isProcessGotoAntecedent(nodep) && !isProcessNonConsAntecedent(nodep)) {
            nodep->v3warn(E_UNSUPPORTED,
                          "Unsupported: followed-by (#-# / #=#) nested inside property operator"
                          " (iff/implies/or) (IEEE 1800-2023 16.12.9)");
            nodep->replaceWith(new AstConst{nodep->fileline(), AstConst::BitFalse{}});
            VL_DO_DANGLING(pushDeletep(nodep), nodep);
            return;
        }

        // A payload-free fixed sequence conjunction has exactly one endpoint. Canonicalize it
        // before visiting either implication operand so a process-backed consequent remains the
        // complete AstPExpr instead of being embedded below a separately lowered antecedent
        // PExpr. Besides avoiding an invalid asynchronous-expression tree, the combined fixed
        // schedule preserves the shorter operand's completed state until the later endpoint.
        if (AstSAnd* const andp = VN_CAST(nodep->lhsp(), SAnd)) {
            if (!andp->propertyControl() && canConjoinFixedSequences(andp->lhsp(), andp->rhsp())) {
                AstNodeExpr* const combinedp
                    = conjoinFixedSequences(andp->lhsp(), andp->rhsp(), andp->fileline());
                andp->replaceWith(combinedp);
                VL_DO_DANGLING(pushDeletep(andp), andp);
            }
        }

        // A first_match antecedent selects one earliest endpoint and carries that endpoint's
        // payload into the implication continuation. Keep the search and fixed-linear
        // consequence in one attempt-owned coroutine so later candidates cannot overwrite the
        // selected locals or publish additional outcomes.
        AstExprStmt* antecedentp = VN_CAST(nodep->lhsp(), ExprStmt);
        const bool directFirstMatch = VN_IS(nodep->lhsp(), SFirstMatch)
                                      && isFiniteRangedConsequenceSequence(nodep->rhsp());
        if ((antecedentp && VN_IS(antecedentp->resultp(), SFirstMatch)) || directFirstMatch) {
            if (isFixedLinearSequence(nodep->rhsp())
                || isFiniteRangedConsequenceSequence(nodep->rhsp())) {
                FileLine* const flp = nodep->fileline();
                AstNodeExpr* const consequentp = nodep->rhsp()->unlinkFrBack();
                if (directFirstMatch) {
                    AstSFirstMatch* const firstp
                        = VN_AS(nodep->lhsp()->unlinkFrBack(), SFirstMatch);
                    antecedentp = new AstExprStmt{flp, nullptr, firstp};
                } else {
                    antecedentp->unlinkFrBack();
                }
                AstNode* consequentBodyp = lowerFixedLinearSequence(
                    consequentp, new AstPExprClause{flp},
                    m_underCover ? LinearRejectKind::NONE : LinearRejectKind::FAIL);
                if (!nodep->isOverlapped()) {
                    AstBegin* const delayedp = new AstBegin{flp, "", nullptr, true};
                    delayedp->addStmtsp(
                        new AstDelay{flp, new AstConst{flp, 1U}, /*isCycle=*/true});
                    delayedp->addStmtsp(consequentBodyp);
                    consequentBodyp = delayedp;
                }
                AstNode* const antecedentBodyp = lowerFirstMatchItems(
                    antecedentp, consequentBodyp,
                    m_underCover ? LinearRejectKind::NONE : LinearRejectKind::VACUOUS);
                if (!antecedentBodyp) {
                    nodep->replaceWith(new AstConst{flp, AstConst::BitFalse{}});
                    VL_DO_DANGLING(pushDeletep(antecedentp), antecedentp);
                    VL_DO_DANGLING(pushDeletep(nodep), nodep);
                    deleteDynamicAttemptLocals();
                    return;
                }
                AstBegin* const bodyp = new AstBegin{flp, "", nullptr, true};
                addDynamicAttemptLocals(bodyp);
                bodyp->addStmtsp(antecedentBodyp);
                AstPExpr* const pexprp = new AstPExpr{flp, bodyp, nodep->dtypep()};
                nodep->replaceWith(pexprp);
                VL_DO_DANGLING(pushDeletep(antecedentp), antecedentp);
                VL_DO_DANGLING(pushDeletep(nodep), nodep);
                iterate(pexprp);
                return;
            }
        }

        // A first_match payload used directly as an implication consequent still belongs to the
        // implication's attempt. Lower the antecedent and earliest-endpoint search into one
        // coroutine so the match items run only after a non-vacuous antecedent match.
        if (AstExprStmt* const consequentp = VN_CAST(nodep->rhsp(), ExprStmt)) {
            if (VN_IS(consequentp->resultp(), SFirstMatch)
                && isFixedLinearSequence(nodep->lhsp())) {
                FileLine* const flp = nodep->fileline();
                AstNodeExpr* const antecedentp = nodep->lhsp()->unlinkFrBack();
                consequentp->unlinkFrBack();
                AstNode* consequentBodyp = lowerFirstMatchItems(
                    consequentp, new AstPExprClause{flp},
                    m_underCover ? LinearRejectKind::NONE : LinearRejectKind::FAIL);
                if (!consequentBodyp) {
                    nodep->replaceWith(new AstConst{flp, AstConst::BitFalse{}});
                    VL_DO_DANGLING(pushDeletep(antecedentp), antecedentp);
                    VL_DO_DANGLING(pushDeletep(consequentp), consequentp);
                    VL_DO_DANGLING(pushDeletep(nodep), nodep);
                    deleteDynamicAttemptLocals();
                    return;
                }
                if (!nodep->isOverlapped()) {
                    AstBegin* const delayedp = new AstBegin{flp, "", nullptr, true};
                    delayedp->addStmtsp(
                        new AstDelay{flp, new AstConst{flp, 1U}, /*isCycle=*/true});
                    delayedp->addStmtsp(consequentBodyp);
                    consequentBodyp = delayedp;
                }
                const LinearRejectKind antReject
                    = m_underCover ? LinearRejectKind::NONE : LinearRejectKind::VACUOUS;
                AstBegin* const bodyp = new AstBegin{flp, "", nullptr, true};
                addDynamicAttemptLocals(bodyp);
                bodyp->addStmtsp(
                    lowerFixedLinearSequence(antecedentp, consequentBodyp, antReject));
                AstPExpr* const pexprp = new AstPExpr{flp, bodyp, nodep->dtypep()};
                nodep->replaceWith(pexprp);
                VL_DO_DANGLING(pushDeletep(consequentp), consequentp);
                VL_DO_DANGLING(pushDeletep(nodep), nodep);
                iterate(pexprp);
                return;
            }
        }

        if (isProcessConsAntecedent(nodep)) {
            FileLine* const flp = nodep->fileline();
            AstNodeDType* const dtypep = nodep->dtypep();
            VNRelinker relinker;
            nodep->unlinkFrBack(&relinker);
            const std::vector<AstVar*> attemptLocals = m_dynamicPropLocals;
            AstBegin* const bodyp = new AstBegin{flp, "", nullptr, true};
            addDynamicAttemptLocals(bodyp);
            bodyp->addStmtsp(
                lowerConsAntecedent(nodep, attemptLocals, new AstPExprClause{flp}, nullptr));
            AstPExpr* const pexprp = new AstPExpr{flp, bodyp, dtypep};
            relinker.relink(pexprp);
            iterate(pexprp);
            return;
        }

        if (isProcessGotoAntecedent(nodep) || isProcessNonConsAntecedent(nodep)) {
            FileLine* const flp = nodep->fileline();
            AstNodeDType* const dtypep = nodep->dtypep();
            const bool isNonCons = isProcessNonConsAntecedent(nodep);
            VNRelinker relinker;
            nodep->unlinkFrBack(&relinker);
            const std::vector<AstVar*> attemptLocals = m_dynamicPropLocals;
            AstBegin* const bodyp = new AstBegin{flp, "", nullptr, true};
            addDynamicAttemptLocals(bodyp);
            bodyp->addStmtsp(lowerOccurrenceRepAntecedent(nodep, isNonCons, attemptLocals,
                                                          new AstPExprClause{flp}, nullptr));
            AstPExpr* const pexprp = new AstPExpr{flp, bodyp, dtypep};
            relinker.relink(pexprp);
            iterate(pexprp);
            return;
        }

        // General fixed-linear match-item path. Every assertion-clock start owns one coroutine
        // frame, and every match item executes at its sequence endpoint before the continuation.
        // This preserves source order, overlapping-attempt payload isolation, and the distinction
        // between a rejected antecedent (vacuous success) and a rejected consequent (failure).
        const bool proceduralIndependentClock
            = m_underProcedure && (m_senip || m_defaultClockingp);
        if ((m_ftaskp || proceduralIndependentClock || hasSequenceMatchItems(nodep->lhsp())
             || hasSequenceMatchItems(nodep->rhsp()))
            && isFixedLinearSequence(nodep->lhsp()) && isFixedLinearSequence(nodep->rhsp())) {
            FileLine* const flp = nodep->fileline();
            AstNodeExpr* const antecedentp = nodep->lhsp()->unlinkFrBack();
            AstNodeExpr* const consequentp = nodep->rhsp()->unlinkFrBack();
            AstNode* consequentBodyp = lowerFixedLinearSequence(
                consequentp, new AstPExprClause{flp}, LinearRejectKind::FAIL);
            if (!nodep->isOverlapped()) {
                AstBegin* const delayedp = new AstBegin{flp, "", nullptr, true};
                delayedp->addStmtsp(new AstDelay{flp, new AstConst{flp, 1U}, /*isCycle=*/true});
                delayedp->addStmtsp(consequentBodyp);
                consequentBodyp = delayedp;
            }
            const LinearRejectKind antReject
                = m_underCover ? LinearRejectKind::NONE : LinearRejectKind::VACUOUS;
            AstBegin* const bodyp = new AstBegin{flp, "", nullptr, true};
            addDynamicAttemptLocals(bodyp);
            bodyp->addStmtsp(lowerFixedLinearSequence(antecedentp, consequentBodyp, antReject));

            AstPExpr* const pexprp = new AstPExpr{flp, bodyp, nodep->dtypep()};
            nodep->replaceWith(pexprp);
            VL_DO_DANGLING(pushDeletep(nodep), nodep);
            iterate(pexprp);
            return;
        }

        // A ranged antecedent creates one consequent evaluation for every endpoint. Keep those
        // outcomes distinct inside the owning attempt instead of OR-reducing them in the static
        // NFA. An unbounded upper range keeps publishing endpoints without producing a final
        // antecedent rejection.
        if (!nodep->isFollowedBy() && !nodep->rhsp()->isMultiCycleSva()) {
            AstSExpr* const antSeqp = VN_CAST(nodep->lhsp(), SExpr);
            AstDelay* const antDelayp = antSeqp ? VN_CAST(antSeqp->delayp(), Delay) : nullptr;
            if (antDelayp && antDelayp->isCycleDelay() && antDelayp->isRangeDelay()
                && VN_IS(antDelayp->lhsp(), Const)
                && (antDelayp->isUnbounded() || VN_IS(antDelayp->rhsp(), Const))
                && (!antSeqp->preExprp() || !antSeqp->preExprp()->isMultiCycleSva())
                && !antSeqp->exprp()->isMultiCycleSva()) {
                FileLine* const flp = nodep->fileline();
                const unsigned lo = VN_AS(antDelayp->lhsp(), Const)->toUInt();
                const bool unbounded = antDelayp->isUnbounded();
                const unsigned hi = unbounded ? 0 : VN_AS(antDelayp->rhsp(), Const)->toUInt();
                AstNodeExpr* const prefixp
                    = antSeqp->preExprp()
                          ? antSeqp->preExprp()->unlinkFrBack()
                          : static_cast<AstNodeExpr*>(new AstConst{flp, AstConst::BitTrue{}});
                AstNodeExpr* const endpointp = antSeqp->exprp()->unlinkFrBack();
                AstNodeExpr* const consequentp = nodep->rhsp()->unlinkFrBack();

                AstVar* const matchedp = new AstVar{flp, VVarType::BLOCKTEMP,
                                                    "__VantecedentMatched", nodep->findBitDType()};
                matchedp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
                AstVar* const remainingp
                    = new AstVar{flp, VVarType::BLOCKTEMP, "__VantecedentRangeRemaining",
                                 nodep->findBasicDType(VBasicDTypeKwd::UINT32)};
                remainingp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);

                AstBegin* const bodyp = new AstBegin{flp, "", nullptr, true};
                bodyp->addDeclsp(matchedp);
                bodyp->addDeclsp(remainingp);
                bodyp->addStmtsp(new AstAssign{flp, new AstVarRef{flp, matchedp, VAccess::WRITE},
                                               new AstConst{flp, AstConst::BitFalse{}}});

                const auto newEndpointp = [&]() {
                    AstBegin* const outcomeBodyp = new AstBegin{flp, "", nullptr, true};
                    outcomeBodyp->addStmtsp(
                        new AstAssign{flp, new AstVarRef{flp, matchedp, VAccess::WRITE},
                                      new AstConst{flp, AstConst::BitTrue{}}});
                    AstNode* consequentCheckp
                        = new AstIf{flp, consequentp->cloneTreePure(false),
                                    new AstPExprClause{flp}, new AstPExprClause{flp, false}};
                    if (!nodep->isOverlapped()) {
                        AstBegin* const delayedp = new AstBegin{flp, "", nullptr, true};
                        delayedp->addStmtsp(
                            new AstDelay{flp, new AstConst{flp, 1U}, /*isCycle=*/true});
                        delayedp->addStmtsp(consequentCheckp);
                        consequentCheckp = delayedp;
                    }
                    AstFork* const continuationForkp = new AstFork{flp, VJoinType::JOIN_NONE};
                    continuationForkp->addForksp(new AstBegin{flp, "", consequentCheckp, true});
                    outcomeBodyp->addStmtsp(continuationForkp);
                    return new AstIf{flp, endpointp->cloneTreePure(false), outcomeBodyp};
                };

                AstBegin* const searchp = new AstBegin{flp, "", nullptr, true};
                if (lo != 0) {
                    searchp->addStmtsp(new AstDelay{flp, new AstConst{flp, lo}, /*isCycle=*/true});
                }
                searchp->addStmtsp(newEndpointp());
                if (!unbounded) {
                    searchp->addStmtsp(
                        new AstAssign{flp, new AstVarRef{flp, remainingp, VAccess::WRITE},
                                      new AstConst{flp, hi - lo}});
                }
                AstLoop* const moreEndpointsp = new AstLoop{flp};
                moreEndpointsp->addStmtsp(new AstLoopTest{
                    flp, moreEndpointsp,
                    unbounded ? static_cast<AstNodeExpr*>(new AstConst{flp, AstConst::BitTrue{}})
                              : static_cast<AstNodeExpr*>(
                                    new AstNeq{flp, new AstVarRef{flp, remainingp, VAccess::READ},
                                               new AstConst{flp, 0U}})});
                moreEndpointsp->addStmtsp(
                    new AstDelay{flp, new AstConst{flp, 1U}, /*isCycle=*/true});
                if (!unbounded) {
                    moreEndpointsp->addStmtsp(new AstAssign{
                        flp, new AstVarRef{flp, remainingp, VAccess::WRITE},
                        new AstSub{flp, new AstVarRef{flp, remainingp, VAccess::READ},
                                   new AstConst{flp, 1U}}});
                }
                moreEndpointsp->addStmtsp(newEndpointp());
                searchp->addStmtsp(moreEndpointsp);
                if (!unbounded && !m_underCover) {
                    searchp->addStmtsp(new AstIf{
                        flp, new AstLogNot{flp, new AstVarRef{flp, matchedp, VAccess::READ}},
                        new AstPExprClause{flp, true, true}});
                }
                AstNode* const vacuousp
                    = m_underCover ? nullptr : new AstPExprClause{flp, true, true};
                bodyp->addStmtsp(new AstIf{flp, prefixp, searchp, vacuousp});

                AstPExpr* const pexprp = new AstPExpr{flp, bodyp, nodep->dtypep()};
                nodep->replaceWith(pexprp);
                VL_DO_DANGLING(pushDeletep(nodep), nodep);
                VL_DO_DANGLING(pushDeletep(endpointp), endpointp);
                VL_DO_DANGLING(pushDeletep(consequentp), consequentp);
                iterate(pexprp);
                return;
            }
        }

        // Process-based match-item path. Each assertion clock forks one coroutine, so automatic
        // property locals cannot be overwritten by a later overlapping attempt and subroutine
        // match items execute exactly once, in source order, after the antecedent matches.
        if (AstExprStmt* const exprStmtp = VN_CAST(nodep->lhsp(), ExprStmt)) {
            AstSExpr* const sexprp = VN_CAST(nodep->rhsp(), SExpr);
            AstDelay* const delayp = sexprp ? VN_CAST(sexprp->delayp(), Delay) : nullptr;
            const bool simpleRhsp = !nodep->rhsp()->isMultiCycleSva();
            const bool linearSExpr
                = delayp && delayp->isCycleDelay() && !delayp->isUnbounded()
                  && VN_IS(delayp->lhsp(), Const)
                  && (!delayp->isRangeDelay() || VN_IS(delayp->rhsp(), Const))
                  && (!sexprp->preExprp() || !sexprp->preExprp()->isMultiCycleSva())
                  && !sexprp->exprp()->isMultiCycleSva();
            if (simpleRhsp || linearSExpr) {
                FileLine* const flp = nodep->fileline();
                AstNodeExpr* const antp = exprStmtp->resultp()->unlinkFrBack();
                AstNode* const matchItemsp
                    = exprStmtp->stmtsp() ? exprStmtp->stmtsp()->unlinkFrBackWithNext() : nullptr;
                AstBegin* const evalp = new AstBegin{flp, "", nullptr, true};
                if (!nodep->isOverlapped()) {
                    evalp->addStmtsp(new AstDelay{flp, new AstConst{flp, 1U}, /*isCycle=*/true});
                }

                if (simpleRhsp) {
                    AstNodeExpr* const endpointp = nodep->rhsp()->unlinkFrBack();
                    evalp->addStmtsp(new AstIf{flp, endpointp, new AstPExprClause{flp},
                                               new AstPExprClause{flp, false}});
                } else {
                    const unsigned lo = VN_AS(delayp->lhsp(), Const)->toUInt();
                    const unsigned hi
                        = delayp->isRangeDelay() ? VN_AS(delayp->rhsp(), Const)->toUInt() : lo;
                    AstNodeExpr* const prep
                        = sexprp->preExprp() ? sexprp->preExprp()->unlinkFrBack() : nullptr;
                    AstNodeExpr* const endpointp = sexprp->exprp()->unlinkFrBack();
                    AstBegin* const delayedp = new AstBegin{flp, "", nullptr, true};
                    if (lo != 0) {
                        delayedp->addStmtsp(
                            new AstDelay{flp, new AstConst{flp, lo}, /*isCycle=*/true});
                    }
                    if (hi > lo) {
                        AstVar* const remainingp
                            = new AstVar{flp, VVarType::BLOCKTEMP, "__VpayloadRangeRemaining",
                                         nodep->findBasicDType(VBasicDTypeKwd::UINT32)};
                        remainingp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
                        delayedp->addDeclsp(remainingp);
                        delayedp->addStmtsp(
                            new AstAssign{flp, new AstVarRef{flp, remainingp, VAccess::WRITE},
                                          new AstConst{flp, hi - lo}});
                        AstLoop* const searchp = new AstLoop{flp};
                        searchp->addStmtsp(new AstLoopTest{
                            flp, searchp,
                            new AstLogAnd{flp, new AstLogNot{flp, endpointp->cloneTreePure(false)},
                                          new AstNeq{flp,
                                                     new AstVarRef{flp, remainingp, VAccess::READ},
                                                     new AstConst{flp, 0U}}}});
                        searchp->addStmtsp(
                            new AstDelay{flp, new AstConst{flp, 1U}, /*isCycle=*/true});
                        searchp->addStmtsp(new AstAssign{
                            flp, new AstVarRef{flp, remainingp, VAccess::WRITE},
                            new AstSub{flp, new AstVarRef{flp, remainingp, VAccess::READ},
                                       new AstConst{flp, 1U}}});
                        delayedp->addStmtsp(searchp);
                    }
                    delayedp->addStmtsp(new AstIf{flp, endpointp, new AstPExprClause{flp},
                                                  new AstPExprClause{flp, false}});
                    if (prep) {
                        evalp->addStmtsp(
                            new AstIf{flp, prep, delayedp, new AstPExprClause{flp, false}});
                    } else {
                        evalp->addStmtsp(delayedp);
                    }
                }
                AstBegin* const triggeredp = new AstBegin{flp, "", matchItemsp, true};
                triggeredp->addStmtsp(evalp);
                AstNode* vacuousp = m_underCover ? nullptr : new AstPExprClause{flp, true, true};
                AstBegin* const bodyp = new AstBegin{flp, "", nullptr, true};
                addDynamicAttemptLocals(bodyp);
                bodyp->addStmtsp(new AstIf{flp, antp, triggeredp, vacuousp});

                AstPExpr* const pexprp = new AstPExpr{flp, bodyp, nodep->dtypep()};
                nodep->replaceWith(pexprp);
                VL_DO_DANGLING(pushDeletep(nodep), nodep);
                iterate(pexprp);
                return;
            }
        }

        // Handle goto repetition as antecedent before iterateChildren,
        // so the standalone AstSGotoRep visitor doesn't process it
        if (AstSGotoRep* const gotop = VN_CAST(nodep->lhsp(), SGotoRep)) {
            iterateChildren(gotop);
            iterateAndNextNull(nodep->rhsp());
            FileLine* const flp = nodep->fileline();
            AstNodeExpr* countp = gotop->countp()->unlinkFrBack();
            if (!validateRepCount(nodep, countp)) return;
            AstNodeExpr* const exprp = gotop->exprp()->unlinkFrBack();
            AstNodeExpr* const rhsp = nodep->rhsp()->unlinkFrBack();
            AstPExpr* const pexprp
                = createRepPExpr(flp, exprp, countp, rhsp, nodep->isOverlapped(), false);
            nodep->replaceWith(pexprp);
            VL_DO_DANGLING(pushDeletep(nodep), nodep);
            return;
        }

        // Handle nonconsecutive repetition as antecedent before iterateChildren,
        // so the standalone AstSNonConsRep visitor doesn't process it
        if (AstSNonConsRep* const ncrp = VN_CAST(nodep->lhsp(), SNonConsRep)) {
            iterateChildren(ncrp);
            iterateAndNextNull(nodep->rhsp());
            if (rejectNonconsecRange(nodep, ncrp->maxCountp())) return;
            FileLine* const flp = nodep->fileline();
            AstNodeExpr* countp = ncrp->countp()->unlinkFrBack();
            if (!validateRepCount(nodep, countp)) return;
            AstNodeExpr* const exprp = ncrp->exprp()->unlinkFrBack();
            AstNodeExpr* const rhsp = nodep->rhsp()->unlinkFrBack();
            AstPExpr* const pexprp
                = createRepPExpr(flp, exprp, countp, rhsp, nodep->isOverlapped(), true);
            nodep->replaceWith(pexprp);
            VL_DO_DANGLING(pushDeletep(nodep), nodep);
            return;
        }

        iterateChildren(nodep);

        FileLine* const flp = nodep->fileline();
        AstNodeExpr* const rhsp = nodep->rhsp()->unlinkFrBack();
        AstNodeExpr* lhsp = nodep->lhsp()->unlinkFrBack();

        // Lower sequence match items (IEEE 16.11): (expr, var = val, ...) |-> / |=>
        if (AstExprStmt* const exprStmtp = VN_CAST(lhsp, ExprStmt)) {
            AstNodeExpr* const antExprp = exprStmtp->resultp()->unlinkFrBack();

            if (nodep->isOverlapped()) {
                // |-> : assign to __Vpropvar via always_comb (continuous).
                // The assign evaluates RHS once; V3Sampled snapshots the
                // result so all consequent refs read the same value.
                AstNode* matchAssignsp = nullptr;
                for (AstNode* stmtp = exprStmtp->stmtsp(); stmtp;) {
                    AstNode* const nextp = stmtp->nextp();
                    if (AstAssign* const assignp = VN_CAST(stmtp, Assign)) {
                        assignp->unlinkFrBack();
                        matchAssignsp = AstNode::addNextNull(matchAssignsp, assignp);
                    }
                    stmtp = nextp;
                }
                VL_DO_DANGLING(pushDeletep(lhsp), lhsp);
                lhsp = antExprp;

                if (matchAssignsp) {
                    AstAlways* const alwaysp
                        = new AstAlways{flp, VAlwaysKwd::ALWAYS_COMB, nullptr, matchAssignsp};
                    m_modp->addStmtsp(alwaysp);
                }
            } else {
                // |=> : assign to __Vpropvar via NBA in a clocked always block.
                // The NBA commits before the next cycle's sampled snapshot,
                // so the consequent (which already references __Vpropvar)
                // sees the captured value.
                AstNode* matchAssignsp = nullptr;
                for (AstNode* stmtp = exprStmtp->stmtsp(); stmtp;) {
                    AstNode* const nextp = stmtp->nextp();
                    if (AstAssign* const assignp = VN_CAST(stmtp, Assign)) {
                        assignp->unlinkFrBack();
                        AstNodeExpr* const assignLhsp = assignp->lhsp()->unlinkFrBack();
                        AstNodeExpr* const assignRhsp = assignp->rhsp()->unlinkFrBack();
                        AstAssignDly* const dlyp = new AstAssignDly{flp, assignLhsp, assignRhsp};
                        VL_DO_DANGLING(pushDeletep(assignp), assignp);
                        matchAssignsp = AstNode::addNextNull(matchAssignsp, dlyp);
                    }
                    stmtp = nextp;
                }
                VL_DO_DANGLING(pushDeletep(lhsp), lhsp);
                lhsp = antExprp;

                if (matchAssignsp) {
                    AstIf* const condp
                        = new AstIf{flp, antExprp->cloneTreePure(false), matchAssignsp};
                    AstAlways* const alwaysp
                        = new AstAlways{flp, VAlwaysKwd::ALWAYS, newSenTree(nodep), condp};
                    m_modp->addStmtsp(alwaysp);
                }
            }
        }

        if (AstPExpr* const pexprp = VN_CAST(rhsp, PExpr)) {
            // Implication with sequence expression on RHS (IEEE 1800-2023 16.11, 16.12.7).
            // The PExpr was lowered from the property expression earlier in this pass.
            // Wrap the PExpr body with the antecedent check so the sequence only
            // starts when the antecedent holds.
            // Every assertion-clock evaluation owns one root process.  Gate that process with
            // the antecedent sampled on this clock; for |=>, make the consequent start on the
            // next assertion clock with a real event wait.  Looking backward through a shared
            // $past history loses the root identity and is also sensitive to whether the
            // coroutine first runs before or after the history update.  In particular, adjacent
            // true antecedents could collapse into one same-tick until failure.
            AstNodeExpr* const condp = lhsp;
            // Wrap existing PExpr body: if (antecedent) { <original body> } else { /* vacuous pass
            // */ }
            AstBegin* const bodyp = pexprp->bodyp();
            AstNode* const origStmtsp = bodyp->stmtsp()->unlinkFrBackWithNext();
            AstBegin* const triggeredp = new AstBegin{flp, "", nullptr, true};
            if (!nodep->isOverlapped()) {
                triggeredp->addStmtsp(new AstEventControl{flp, newSenTree(nodep), nullptr});
            }
            triggeredp->addStmtsp(origStmtsp);
            AstIf* const guardp = new AstIf{flp, condp, triggeredp};
            bodyp->addStmtsp(guardp);
            nodep->replaceWith(pexprp);
            // Don't iterate pexprp here -- it was already iterated when created
            // (in visit(AstSExpr*)), so delays and disable iff are already processed.
        } else if (nodep->isOverlapped()) {
            AstNodeExpr* const exprp
                = m_underCover ? static_cast<AstNodeExpr*>(new AstLogAnd{flp, lhsp, rhsp})
                               : new AstLogOr{flp, new AstLogNot{flp, lhsp}, rhsp};
            nodep->replaceWith(exprp);
        } else {
            if (m_disablep) {
                lhsp = new AstAnd{flp, new AstNot{flp, m_disablep->cloneTreePure(false)}, lhsp};
            }

            AstPast* const pastp = new AstPast{flp, lhsp};
            pastp->dtypeFrom(lhsp);
            pastp->sentreep(newSenTree(nodep));
            AstNodeExpr* const exprp
                = m_underCover ? static_cast<AstNodeExpr*>(new AstAnd{flp, pastp, rhsp})
                               : new AstOr{flp, new AstNot{flp, pastp}, rhsp};
            exprp->dtypeSetBit();
            nodep->replaceWith(exprp);
        }
        VL_DO_DANGLING(pushDeletep(nodep), nodep);
    }
    void visit(AstUntil* nodep) override {
        FileLine* const flp = nodep->fileline();
        UASSERT_OBJ(
            !m_pexprp, nodep,
            "'" << nodep->verilogKwd()
                << "' in complex property expression should have been rejected by V3AssertNfa");
        // Reaching this pass means the static assertion NFA could not own this until expression,
        // so it must be lowered into a suspendable per-attempt process. Keep the static NFA fast
        // path usable without --timing, but diagnose the process path before constructing timing
        // controls that later passes cannot lower.
        if (nodep->fileline()->timingOn() && !v3Global.opt.timing().isSetTrue()) {
            if (v3Global.opt.timing().isSetFalse()) {
                nodep->v3warn(E_NOTIMING, "Temporal assertion process requires --timing");
            } else {
                nodep->v3warn(E_NEEDTIMINGOPT,
                              "Use --timing or --no-timing to specify how temporal assertion "
                              "processes should be handled");
            }
            nodep->replaceWith(new AstConst{flp, AstConst::BitFalse{}});
            VL_DO_DANGLING(pushDeletep(nodep), nodep);
            return;
        }
        if (nodep->isStrong()) {
            // p s_until q / p s_until_with q: q must eventually be true. Until then, p must
            // be true on every sampled tick. For s_until, check q first: when q is true on
            // this tick, p is not required. For s_until_with, p must be true on the q tick too.
            AstNodeExpr* const rawLhsp = nodep->lhsp()->unlinkFrBack();
            AstNodeExpr* const rawRhsp = nodep->rhsp()->unlinkFrBack();
            AstSampled* const lhsp = new AstSampled{flp, rawLhsp, rawLhsp->dtypep(), true};
            AstSampled* const rhsp = new AstSampled{flp, rawRhsp, rawRhsp->dtypep(), true};
            AstNodeExpr* finalCondp = rhsp->cloneTreePure(false);
            if (nodep->isOverlapping()) {
                finalCondp = new AstLogAnd{flp, lhsp->cloneTreePure(false), finalCondp};
            }

            // Track active assertion attempts. Only the count is needed to emit final failures.
            AstVar* const activep = new AstVar{flp, VVarType::MODULETEMP, m_activeNames.get(""),
                                               nodep->findBasicDType(VBasicDTypeKwd::UINT32)};
            activep->lifetime(VLifetime::STATIC_EXPLICIT);
            m_modp->addStmtsp(activep);

            AstVar* const donep
                = new AstVar{flp, VVarType::BLOCKTEMP, "__VassertDone", nodep->findBitDType()};
            donep->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
            auto setDone = [&]() {
                return new AstAssign{flp, new AstVarRef{flp, donep, VAccess::WRITE},
                                     new AstConst{flp, AstConst::BitTrue{}}};
            };

            AstLoop* const loopp = new AstLoop{flp};
            AstAssign* const decrementVar = new AstAssign{
                flp, new AstVarRef{flp, activep, VAccess::WRITE},
                new AstSub{flp, new AstVarRef{flp, activep, VAccess::READ}, new AstConst{flp, 1}}};
            loopp->addStmtsp(new AstLoopTest{
                flp, loopp, new AstLogNot{flp, new AstVarRef{flp, donep, VAccess::READ}}});
            {
                AstBegin* const passp = new AstBegin{flp, "", nullptr, true};
                passp->addStmtsp(new AstPExprClause{flp});
                passp->addStmtsp(decrementVar);
                passp->addStmtsp(setDone());
                AstNodeExpr* passCondp = rhsp;
                if (nodep->isOverlapping()) {
                    passCondp = new AstLogAnd{flp, lhsp->cloneTreePure(false), passCondp};
                }
                loopp->addStmtsp(new AstIf{flp, passCondp, passp});
            }
            {
                AstBegin* const failp = new AstBegin{flp, "", nullptr, true};
                failp->addStmtsp(new AstPExprClause{flp, false});
                failp->addStmtsp(decrementVar->cloneTree(false));
                failp->addStmtsp(setDone());
                loopp->addStmtsp(new AstIf{
                    flp,
                    new AstLogAnd{flp,
                                  new AstLogNot{flp, new AstVarRef{flp, donep, VAccess::READ}},
                                  new AstLogNot{flp, lhsp}},
                    failp});
            }
            loopp->addStmtsp(
                new AstIf{flp, new AstLogNot{flp, new AstVarRef{flp, donep, VAccess::READ}},
                          new AstEventControl{flp, newSenTree(nodep), nullptr}});

            // Main assertion block
            AstBegin* const bodyp = new AstBegin{flp, "", nullptr, true};
            bodyp->addStmtsp(donep);
            bodyp->addStmtsp(new AstAssign{flp, new AstVarRef{flp, donep, VAccess::WRITE},
                                           new AstConst{flp, AstConst::BitFalse{}}});
            FileLine* const flp = activep->fileline();
            bodyp->addStmtsp(
                new AstAssign{flp, new AstVarRef{flp, activep, VAccess::WRITE},
                              new AstAdd{flp, new AstVarRef{flp, activep, VAccess::READ},
                                         new AstConst{flp, 1}}});
            bodyp->addStmtsp(loopp);

            // Validate assertion condition for each active assert
            AstVar* const activeCountp = new AstVar{flp, VVarType::BLOCKTEMP, "__VassertCount",
                                                    nodep->findBasicDType(VBasicDTypeKwd::UINT32)};
            activeCountp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);

            AstAssign* const initActiveCountp
                = new AstAssign{flp, new AstVarRef{flp, activeCountp, VAccess::WRITE},
                                new AstVarRef{flp, activep, VAccess::READ}};
            AstLoop* const finalLoopp = new AstLoop{flp};
            finalLoopp->addStmtsp(
                new AstLoopTest{flp, finalLoopp,
                                new AstNeq{flp, new AstVarRef{flp, activeCountp, VAccess::READ},
                                           new AstConst{flp, 0}}});
            finalLoopp->addStmtsp(new AstIf{flp, finalCondp, new AstPExprClause{flp},
                                            new AstPExprClause{flp, false}});
            finalLoopp->addStmtsp(
                new AstAssign{flp, new AstVarRef{flp, activeCountp, VAccess::WRITE},
                              new AstSub{flp, new AstVarRef{flp, activeCountp, VAccess::READ},
                                         new AstConst{flp, 1}}});

            // Final assertion block
            AstBegin* const finalp = new AstBegin{flp, "", nullptr, true};
            finalp->addDeclsp(activeCountp);
            finalp->addStmtsp(initActiveCountp);
            finalp->addStmtsp(finalLoopp);

            AstPExpr* const pexprp = new AstPExpr{flp, bodyp, finalp, nodep->dtypep()};
            VL_RESTORER(m_pexprp);
            VL_RESTORER(m_hasCycleDelay);
            m_pexprp = pexprp;
            m_hasCycleDelay = false;
            iterate(bodyp);
            iterate(finalp);

            UASSERT_OBJ(!m_hasCycleDelay, nodep,
                        "s_until cycle delay should have been handled by V3AssertNfa");

            nodep->replaceWith(pexprp);
            VL_DO_DANGLING(pushDeletep(nodep), nodep);
            return;
        }
        AstLoop* const loopp = new AstLoop{flp};
        AstNodeExpr* const rhsp = nodep->rhsp()->unlinkFrBack();
        AstNodeExpr* const lhsp = nodep->lhsp()->unlinkFrBack();
        AstLogAnd* const loopCondp = new AstLogAnd{flp, lhsp, new AstLogNot{flp, rhsp}};
        loopp->addStmtsp(new AstLoopTest{flp, loopp, loopCondp});
        loopp->addStmtsp(new AstEventControl{flp, newSenTree(nodep), nullptr});

        AstNodeExpr* const rhsCopyp = rhsp->cloneTreePure(false);
        AstNodeExpr* const passCondp
            = nodep->isOverlapping() ? new AstLogAnd{flp, lhsp->cloneTreePure(false), rhsCopyp}
                                     : rhsCopyp;
        AstBegin* const beginp = new AstBegin{flp, "", loopp, true};
        beginp->addStmtsp(
            new AstIf{flp, passCondp, new AstPExprClause{flp}, new AstPExprClause{flp, false}});

        AstPExpr* const pexprp = new AstPExpr{flp, beginp, nodep->dtypep()};
        pexprp->user1(1);
        nodep->replaceWith(pexprp);
        VL_DO_DANGLING(pushDeletep(nodep), nodep);
    }

    void visit(AstDefaultDisable* nodep) override {
        VL_DO_DANGLING(pushDeletep(nodep->unlinkFrBack()), nodep);
    }
    void visit(AstInferredDisable* nodep) override {
        AstNode* newp;
        if (m_defaultDisablep) {
            newp = m_defaultDisablep->condp()->cloneTreePure(true);
        } else {
            newp = new AstConst{nodep->fileline(), AstConst::BitFalse{}};
        }
        nodep->replaceWith(newp);
        VL_DO_DANGLING(pushDeletep(nodep), nodep);
    }

    void visit(AstPropSpec* nodep) override {
        VL_RESTORER_COPY(m_dynamicPropLocals);
        VL_RESTORER_COPY(m_dynamicPropInits);
        VL_RESTORER(m_assertStepState);
        m_dynamicPropLocals.clear();
        m_dynamicPropInits.clear();
        m_assertStepState = 0;
        nodep = substitutePropertyCall(nodep);
        // Replacing a named-property call installs a fresh AstPropSpec in the current visitor
        // position. The generic iterator can encounter that replacement again after this
        // invocation returns; do not lower its already sampled PExpr a second time.
        if (nodep->user4SetOnce()) return;
        substituteAllSequenceCalls(nodep);
        MatchItemWriteMarkerVisitor{nodep->propp()};
        if (!hoistLeadingClock(nodep)) deleteDynamicAttemptLocals();
        V3AssertCommon::normalizeFourStateTruth(nodep);
        if (AstNodeCoverOrAssert* const assertionp = VN_CAST(nodep->backp(), NodeCoverOrAssert)) {
            if (assertionp->assertCtlStatep()) {
                assertionp->assertCtlStatep()->exactStepEvents(
                    assertionp->assertCtlStatep()->exactAttemptEvents()
                    && hasExactClockSteps(VN_AS(nodep->propp(), NodeExpr)));
            }
        }

        // Keep unsupported nonconsecutive ranges as a property-level error path. Replacing the
        // nested repetition while its containing SExpr is being iterated can leave the sibling
        // delay linked through the removed node and turn a user-facing Unsupported diagnostic
        // into a broken AST.
        const AstCover* const ownerCoverp = VN_CAST(nodep->backp(), Cover);
        const bool processNonConsCover
            = ownerCoverp && ownerCoverp->isCoverSeq() && isProcessNonConsCoverSpec(nodep);
        const bool processNonConsAntecedent = isProcessNonConsAntecedentSpec(nodep);
        const bool processDirectNonConsRange = isProcessDirectNonConsRangeSpec(nodep);
        bool processDirectOccurrenceRangeSuffix = isProcessDirectOccurrenceRangeSuffixSpec(nodep);
        const bool processOccurrenceSuffixFollowedBy
            = isProcessOccurrenceSuffixFollowedBySpec(nodep);
        const bool processFiniteExpandedFollowedBy = isProcessFiniteExpandedFollowedBySpec(nodep);
        const bool processThroughoutGoto = isProcessThroughoutGotoSpec(nodep);
        const bool processMaterializedThroughout
            = isProcessMaterializedThroughoutSpec(nodep)
              && (!m_dynamicPropLocals.empty()
                  || hasSequenceMatchItems(VN_AS(nodep->propp(), NodeExpr)));
        AstSNonConsRep* unsupportedNonConsp = nullptr;
        nodep->propp()->foreach([&](AstSNonConsRep* repp) {
            if (!processNonConsCover && !processNonConsAntecedent && !processDirectNonConsRange
                && !processDirectOccurrenceRangeSuffix && !processOccurrenceSuffixFollowedBy
                && !unsupportedNonConsp && repp->maxCountp()) {
                unsupportedNonConsp = repp;
            }
        });
        if (unsupportedNonConsp) {
            unsupportedNonConsp->v3warn(E_UNSUPPORTED,
                                        "Unsupported: [=M:N] nonconsecutive range repetition"
                                        " (IEEE 1800-2023 16.9.2)");
            AstNode* const oldp = nodep->propp()->unlinkFrBack();
            nodep->propp(new AstConst{oldp->fileline(), AstConst::BitFalse{}});
            pushDeletep(oldp);
            deleteDynamicAttemptLocals();
        }

        AstTaskRef* suspendingMatchRefp = nullptr;
        nodep->propp()->foreach([&](AstExprStmt* exprStmtp) {
            if (!suspendingMatchRefp) {
                suspendingMatchRefp = findSuspendingMatchItem(exprStmtp->stmtsp());
            }
        });
        if (suspendingMatchRefp) {
            suspendingMatchRefp->v3error(
                "A subroutine called from a sequence match item may not suspend"
                " (IEEE 1800-2023 16.11)");
            AstNode* const oldp = nodep->propp()->unlinkFrBack();
            nodep->propp(new AstConst{oldp->fileline(), AstConst::BitFalse{}});
            pushDeletep(oldp);
            deleteDynamicAttemptLocals();
        }

        // The process lowering currently owns a first_match payload only when it is the complete
        // property body. Do not let an embedded match-item node degrade into a Boolean leaf in
        // the static NFA or execute before first_match has selected an endpoint.
        AstExprStmt* embeddedFirstp = nullptr;
        nodep->propp()->foreach([&](AstExprStmt* exprStmtp) {
            if (!embeddedFirstp && exprStmtp != nodep->propp()
                && VN_IS(exprStmtp->resultp(), SFirstMatch)
                && !(isProcessFirstMatchConsequentSpec(nodep)
                     && VN_AS(nodep->propp(), Implication)->rhsp() == exprStmtp)
                && !(isProcessFirstMatchAntecedentSpec(nodep)
                     && VN_AS(nodep->propp(), Implication)->lhsp() == exprStmtp)) {
                embeddedFirstp = exprStmtp;
            }
        });
        AstSIntersect* unsupportedIntersectp = nullptr;
        nodep->propp()->foreach([&](AstSIntersect* intersectp) {
            if (!unsupportedIntersectp && hasSequenceMatchItems(intersectp)) {
                unsupportedIntersectp = intersectp;
            }
        });
        if (isProcessFiniteIntersectSpec(nodep) || isProcessFiniteIntersectAntecedentSpec(nodep)
            || isProcessFiniteAndSpec(nodep) || isProcessFiniteAndAntecedentSpec(nodep)
            || isProcessFiniteParallelFirstMatchSpec(nodep) || finiteIntersectExceedsLimit(nodep)
            || finiteAndExceedsLimit(nodep) || isProcessBoundedAlwaysSpec(nodep)
            || isProcessBoundedAlwaysConsequentSpec(nodep)) {
            unsupportedIntersectp = nullptr;
        }
        AstSAnd* unsupportedAndp = nullptr;
        nodep->propp()->foreach([&](AstSAnd* andp) {
            if (!unsupportedAndp && !andp->propertyControl() && hasSequenceMatchItems(andp)
                && !andp->exists([](const AstImplication*) { return true; })) {
                unsupportedAndp = andp;
            }
        });
        if (isProcessFiniteAndSpec(nodep) || isProcessFiniteAndAntecedentSpec(nodep)
            || isProcessFiniteIntersectSpec(nodep) || isProcessFiniteIntersectAntecedentSpec(nodep)
            || isProcessFiniteParallelFirstMatchSpec(nodep) || finiteAndExceedsLimit(nodep)
            || finiteIntersectExceedsLimit(nodep) || isProcessBoundedAlwaysSpec(nodep)
            || isProcessBoundedAlwaysConsequentSpec(nodep)) {
            unsupportedAndp = nullptr;
        }
        const bool unboundedRepeatedRange = !(ownerCoverp && ownerCoverp->isCoverSeq())
                                            && isProcessUnboundedRepeatedRangePropertySpec(nodep);
        const AstSConsRep* const unboundedMultiCycleRep = unboundedMultiCycleRepetition(nodep);
        const AstSConsRep* const unboundedBranchingMultiCycleRep
            = unboundedBranchingMultiCycleRepetition(nodep);
        const bool processUnboundedBranchingMultiCycleRep
            = unboundedBranchingMultiCycleRep
              && ((ownerCoverp && ownerCoverp->isCoverSeq())
                  || VN_IS(nodep->propp(), Implication));
        const bool multiclockCoverSequenceOr
            = ownerCoverp && ownerCoverp->isCoverSeq() && isProcessMulticlockOrSequence(nodep);
        if (embeddedFirstp && !isProcessLinearPropertyDisjunctionSpec(nodep)
            && !isProcessFixedPropertyBinary(VN_AS(nodep->propp(), NodeExpr))) {
            embeddedFirstp->v3warn(
                E_UNSUPPORTED,
                "Unsupported: first_match with sequence match items embedded inside a complex "
                "property expression (IEEE 1800-2023 16.9.8, 16.11)");
            AstNode* const oldp = nodep->propp()->unlinkFrBack();
            nodep->propp(new AstConst{oldp->fileline(), AstConst::BitFalse{}});
            pushDeletep(oldp);
            deleteDynamicAttemptLocals();
        } else if (fixedScheduleOffsetExceedsLimit(nodep)) {
            nodep->v3warn(
                E_UNSUPPORTED,
                "Unsupported: cumulative SVA cycle delay exceeds implementation limit of "
                "2147483647");
            AstNode* const oldp = nodep->propp()->unlinkFrBack();
            nodep->propp(new AstConst{oldp->fileline(), AstConst::BitFalse{}});
            pushDeletep(oldp);
            deleteDynamicAttemptLocals();
        } else if (const AstImplication* const implp
                   = finiteExpandedFollowedByExceedsLimit(nodep)) {
            implp->v3warn(E_UNSUPPORTED,
                          "Unsupported: finite followed-by antecedent endpoint expansion "
                          "exceeds --assert-unroll-limit");
            AstNode* const oldp = nodep->propp()->unlinkFrBack();
            nodep->propp(new AstConst{oldp->fileline(), AstConst::BitFalse{}});
            pushDeletep(oldp);
            deleteDynamicAttemptLocals();
        } else if (const AstDelay* const delayp = directOccurrenceRangeSuffixExceedsLimit(nodep)) {
            if (ownerCoverp && ownerCoverp->isCoverSeq()) {
                delayp->v3warn(COVERIGN,
                               "Ignoring unsupported: occurrence repetition suffix endpoint "
                               "expansion exceeds --assert-unroll-limit");
            } else {
                delayp->v3warn(
                    E_UNSUPPORTED,
                    "Unsupported: occurrence repetition suffix endpoint expansion exceeds "
                    "--assert-unroll-limit");
            }
            AstNode* const oldp = nodep->propp()->unlinkFrBack();
            nodep->propp(new AstConst{oldp->fileline(), AstConst::BitFalse{}});
            pushDeletep(oldp);
            deleteDynamicAttemptLocals();
            processDirectOccurrenceRangeSuffix = false;
        } else if (isProcessMulticlockSpec(nodep) && !multiclockCoverSequenceOr
                   && !isProcessLinearOrSpec(nodep)
                   && !isFixedLinearSequence(VN_AS(nodep->propp(), NodeExpr))
                   && !isLinearImplicationTree(VN_AS(nodep->propp(), NodeExpr))
                   && !isFinitePropertyControlTree(VN_AS(nodep->propp(), NodeExpr))) {
            nodep->v3warn(E_UNSUPPORTED,
                          "Unsupported: non-linear multiclocked sequence or property"
                          " (IEEE 1800-2023 16.13)");
            AstNode* const oldp = nodep->propp()->unlinkFrBack();
            nodep->propp(new AstConst{oldp->fileline(), AstConst::BitFalse{}});
            pushDeletep(oldp);
            deleteDynamicAttemptLocals();
        } else if (ownerCoverp && ownerCoverp->isCoverSeq()
                   && expandedCoverRangeExceedsLimit(nodep)) {
            nodep->v3warn(COVERIGN,
                          "Ignoring unsupported: cover sequence endpoint expansion exceeds "
                          "--assert-unroll-limit");
            AstNode* const oldp = nodep->propp()->unlinkFrBack();
            nodep->propp(new AstConst{oldp->fileline(), AstConst::BitFalse{}});
            pushDeletep(oldp);
            deleteDynamicAttemptLocals();
        } else if (expandedRangePropertyExceedsLimit(nodep)) {
            nodep->v3warn(E_UNSUPPORTED,
                          "Unsupported: finite endpoint expansion exceeds --assert-unroll-limit");
            AstNode* const oldp = nodep->propp()->unlinkFrBack();
            nodep->propp(new AstConst{oldp->fileline(), AstConst::BitFalse{}});
            pushDeletep(oldp);
            deleteDynamicAttemptLocals();
        } else if (finiteMultiCycleRepetitionExceedsLimit(nodep)) {
            nodep->v3warn(E_UNSUPPORTED,
                          "Unsupported: multi-cycle repetition endpoint expansion exceeds "
                          "--assert-unroll-limit");
            AstNode* const oldp = nodep->propp()->unlinkFrBack();
            nodep->propp(new AstConst{oldp->fileline(), AstConst::BitFalse{}});
            pushDeletep(oldp);
            deleteDynamicAttemptLocals();
        } else if (expandedSequencePropertyExceedsLimit(nodep)) {
            nodep->v3warn(E_UNSUPPORTED, "Unsupported: sequence endpoint expansion exceeds "
                                         "--assert-unroll-limit");
            AstNode* const oldp = nodep->propp()->unlinkFrBack();
            nodep->propp(new AstConst{oldp->fileline(), AstConst::BitFalse{}});
            pushDeletep(oldp);
            deleteDynamicAttemptLocals();
        } else if (finiteWithinExceedsLimit(nodep)) {
            nodep->v3warn(E_UNSUPPORTED,
                          "Unsupported: within endpoint expansion exceeds --assert-unroll-limit");
            AstNode* const oldp = nodep->propp()->unlinkFrBack();
            nodep->propp(new AstConst{oldp->fileline(), AstConst::BitFalse{}});
            pushDeletep(oldp);
            deleteDynamicAttemptLocals();
        } else if (finiteAndExceedsLimit(nodep)) {
            nodep->v3warn(E_UNSUPPORTED, "Unsupported: sequence 'and' endpoint expansion exceeds "
                                         "--assert-unroll-limit");
            AstNode* const oldp = nodep->propp()->unlinkFrBack();
            nodep->propp(new AstConst{oldp->fileline(), AstConst::BitFalse{}});
            pushDeletep(oldp);
            deleteDynamicAttemptLocals();
        } else if (finiteIntersectExceedsLimit(nodep)) {
            nodep->v3warn(
                E_UNSUPPORTED,
                "Unsupported: intersect endpoint expansion exceeds --assert-unroll-limit");
            AstNode* const oldp = nodep->propp()->unlinkFrBack();
            nodep->propp(new AstConst{oldp->fileline(), AstConst::BitFalse{}});
            pushDeletep(oldp);
            deleteDynamicAttemptLocals();
        } else if (unsupportedAndp) {
            unsupportedAndp->v3warn(
                E_UNSUPPORTED,
                "Unsupported: sequence 'and' match items in this sequence composition"
                " (IEEE 1800-2023 16.9.5, 16.10, 16.11)");
            AstNode* const oldp = nodep->propp()->unlinkFrBack();
            nodep->propp(new AstConst{oldp->fileline(), AstConst::BitFalse{}});
            pushDeletep(oldp);
            deleteDynamicAttemptLocals();
        } else if (unsupportedIntersectp) {
            unsupportedIntersectp->v3warn(
                E_UNSUPPORTED, "Unsupported: intersect match items in this sequence composition"
                               " (IEEE 1800-2023 16.9.6, 16.10, 16.11)");
            AstNode* const oldp = nodep->propp()->unlinkFrBack();
            nodep->propp(new AstConst{oldp->fileline(), AstConst::BitFalse{}});
            pushDeletep(oldp);
            deleteDynamicAttemptLocals();
        } else if (!m_dynamicPropLocals.empty() && !isProcessMatchSpec(nodep)
                   && !isProcessFirstMatchSpec(nodep) && !isProcessFirstMatchConsequentSpec(nodep)
                   && !isProcessFirstMatchAntecedentSpec(nodep)
                   && !isProcessFiniteWithinSpec(nodep)
                   && !isProcessFiniteWithinAntecedentSpec(nodep) && !isProcessFiniteAndSpec(nodep)
                   && !isProcessFiniteAndAntecedentSpec(nodep)
                   && !isProcessFiniteIntersectSpec(nodep)
                   && !isProcessFiniteIntersectAntecedentSpec(nodep)
                   && !isProcessRangedFollowedBySpec(nodep)
                   && !isProcessOccurrenceFollowedBySpec(nodep)
                   && !isProcessOccurrenceSuffixFollowedBySpec(nodep)
                   && !isProcessFiniteExpandedFollowedBySpec(nodep)
                   && !isProcessThroughoutGotoSpec(nodep)
                   && !isProcessMaterializedThroughoutSpec(nodep)
                   && !isProcessBoundedAlwaysConsequentSpec(nodep)
                   && !isProcessNexttimeConsequentSpec(nodep)
                   && !isProcessLivenessPropertyBinaryConsequentSpec(nodep)
                   && !isProcessFixedPropertyBinary(VN_AS(nodep->propp(), NodeExpr))
                   && !isProcessBareSequenceSpec(nodep)
                   && !isProcessDynamicLinearImplicationSpec(nodep)
                   && !isProcessExpandedRangePropertySpec(nodep) && !unboundedRepeatedRange
                   && !finiteMultiCycleRepetition(nodep) && !unboundedMultiCycleRep
                   && !processUnboundedBranchingMultiCycleRep
                   && !isProcessExpandedSequencePropertySpec(nodep)
                   && !isProcessFixedConjunctionSpec(nodep)
                   && !isProcessLinearPropertyConjunctionSpec(nodep)
                   && !isProcessLinearPropertyDisjunctionSpec(nodep)
                   && !isFinitePropertyControlTree(VN_AS(nodep->propp(), NodeExpr))
                   && !nestedDisabledPropertyConsequent(nodep)
                   && !isProcessMultiEndpointSpec(nodep) && !isProcessConsAntecedentSpec(nodep)
                   && !isProcessGotoAntecedentSpec(nodep) && !isProcessNonConsAntecedentSpec(nodep)
                   && !isProcessDirectNonConsRangeSpec(nodep)
                   && !isProcessDirectOccurrenceRangeSuffixSpec(nodep)
                   && !isProcessLinearOrSpec(nodep) && !isProcessMulticlockSpec(nodep)
                   && !isProcessLivenessPropertyBinarySpec(nodep)
                   && !isProcessBoundedAlwaysSpec(nodep)) {
            nodep->v3warn(E_UNSUPPORTED,
                          "Unsupported: assertion local variables in this property composition "
                          "(IEEE 1800-2023 16.10)");
            AstNode* const oldp = nodep->propp()->unlinkFrBack();
            nodep->propp(new AstConst{oldp->fileline(), AstConst::BitFalse{}});
            pushDeletep(oldp);
            deleteDynamicAttemptLocals();
        }
        iterateAndNextNull(nodep->sensesp());
        if (m_senip && m_senip != nodep->sensesp())
            nodep->v3warn(E_UNSUPPORTED, "Unsupported: Only one PSL clock allowed per assertion");
        const AstCover* const coverp = VN_CAST(nodep->backp(), Cover);
        const bool seqEvent = coverp && coverp->isSeqEvent();
        if (!nodep->disablep() && m_defaultDisablep && !seqEvent) {
            nodep->disablep(m_defaultDisablep->condp()->cloneTreePure(true));
        }
        m_disablep = nodep->disablep();
        // Unlink and just keep a pointer to it, convert to sentree as needed
        m_senip = nodep->sensesp();
        AstSenItem* const semanticClockp
            = m_senip ? m_senip
                      : (m_defaultClockingp ? m_defaultClockingp->sensesp() : m_seniAlwaysp);
        if (isProcessMulticlockSpec(nodep) && !semanticClockp) {
            nodep->v3error("Multiclocked property has no semantic leading clock"
                           " (IEEE 1800-2023 16.16.1)");
            AstNode* const oldp = nodep->propp()->unlinkFrBack();
            nodep->propp(new AstConst{oldp->fileline(), AstConst::BitFalse{}});
            pushDeletep(oldp);
            deleteDynamicAttemptLocals();
        }
        iterateNull(nodep->disablep());
        // A bare fixed-linear sequence with match items needs the same per-attempt coroutine as
        // an implication. This is the form used by checker cover properties that capture a local
        // value and compare it at a later endpoint.
        VL_RESTORER(m_underCover);
        m_underCover = VN_IS(nodep->backp(), Cover);
        AstNodeCoverOrAssert* const assertionp = VN_CAST(nodep->backp(), NodeCoverOrAssert);
        const bool processNestedDisabledProperty
            = nestedDisabledPropertyConsequent(nodep) != nullptr;
        const AstProperty* const directNestedDisabledPropertyp
            = nestedDisabledPropertyOperand(nodep);
        bool propertyBinaryNegated = false;
        const AstNodeExpr* const unnegatedPropertyBinaryp
            = stripPropertyNots(VN_AS(nodep->propp(), NodeExpr), propertyBinaryNegated);
        const bool processFixedPropertyBinary
            = !isProcessLinearPropertyConjunctionSpec(nodep)
              && isProcessFixedPropertyBinary(unnegatedPropertyBinaryp);
        const bool nestedDisabledPropertyEosPass
            = processNestedDisabledProperty
              && !hasStrongSemantics(getPropertyExprp(nestedDisabledPropertyConsequent(nodep)));
        const bool nestedDisabledPropertyHasUnboundedAntecedent
            = processNestedDisabledProperty
              && hasUnboundedRangedAntecedent(VN_AS(
                  getPropertyExprp(nestedDisabledPropertyConsequent(nodep))->propp(), NodeExpr));
        AstFuncRef* remainingPropertyRefp = nullptr;
        nodep->propp()->foreach([&](AstFuncRef* const refp) {
            if (!remainingPropertyRefp && VN_IS(refp->taskp(), Property)) {
                remainingPropertyRefp = refp;
            }
        });
        if (remainingPropertyRefp && !processNestedDisabledProperty
            && !directNestedDisabledPropertyp && !processFixedPropertyBinary) {
            remainingPropertyRefp->v3warn(
                E_UNSUPPORTED,
                "Unsupported: property instance inside a multi-cycle property expression");
            // The rejected property declaration may own named-sequence references that are
            // intentionally discarded with it. Clear their cleanup marker before removing the
            // call tree, while other call sites remain independently discoverable and inlineable.
            clearDiscardedSequenceReferences(remainingPropertyRefp);
            AstNode* const oldp = nodep->propp()->unlinkFrBack();
            nodep->propp(new AstConst{oldp->fileline(), AstConst::BitFalse{}});
            pushDeletep(oldp);
            deleteDynamicAttemptLocals();
        }
        const bool isExpect = assertionp && assertionp->userType() == VAssertType::EXPECT;
        const AstSConsRep* const expectFiniteRepp
            = isExpect ? VN_CAST(nodep->propp(), SConsRep) : nullptr;
        const AstConst* const expectFiniteMinp
            = expectFiniteRepp ? VN_CAST(expectFiniteRepp->countp(), Const) : nullptr;
        const AstConst* const expectFiniteMaxp
            = expectFiniteRepp && expectFiniteRepp->maxCountp()
                  ? VN_CAST(expectFiniteRepp->maxCountp(), Const)
                  : expectFiniteMinp;
        size_t expectFinitePaths = 0;
        const bool processExpectFiniteRep
            = expectFiniteRepp && !expectFiniteRepp->unbounded() && expectFiniteMinp
              && expectFiniteMaxp && !expectFiniteMinp->isZero()
              && expectFiniteMaxp->toUInt() >= expectFiniteMinp->toUInt()
              && finiteRangeExpansionCount(expectFiniteRepp,
                                           static_cast<size_t>(v3Global.opt.assertUnrollLimit()),
                                           expectFinitePaths);
        const AstSWithin* const expectFiniteWithinp
            = isExpect ? VN_CAST(nodep->propp(), SWithin) : nullptr;
        const bool processExpectFiniteWithin
            = expectFiniteWithinp && isFiniteWithinSequenceWithinLimit(expectFiniteWithinp);
        const AstSIntersect* const expectFiniteIntersectp
            = isExpect ? VN_CAST(nodep->propp(), SIntersect) : nullptr;
        const bool processExpectFiniteIntersect
            = expectFiniteIntersectp
              && isFiniteIntersectSequenceWithinLimit(expectFiniteIntersectp);
        bool propertyControlNegated = false;
        const AstNodeExpr* const unnegatedPropertyControlp
            = stripPropertyNots(VN_AS(nodep->propp(), NodeExpr), propertyControlNegated);
        const bool finitePropertyControl = isFinitePropertyControlTree(unnegatedPropertyControlp);
        const bool processPropertyControl = nodep->propp()->exists([](const AstSAnd* const andp) {
            return andp->propertyControl();
        }) && assertionp;
        const AstAbortOn* const processAbort = processAttemptAbort(nodep);
        // The dedicated linear conjunction lowering retains the vacuous/nonvacuous state of
        // every implication operand.  Do not let the more general Boolean-outcome combiner
        // intercept that subset and turn vacuous successes into pass-action events.
        const bool processLivenessPropertyBinary
            = isProcessLivenessPropertyBinary(unnegatedPropertyBinaryp);
        const AstImplication* const livenessPropertyBinaryConsequentp
            = processLivenessPropertyBinaryConsequent(nodep);
        const bool processBoundedAlways = isProcessBoundedAlwaysSpec(nodep);
        const AstPropNexttime* const nexttimeConsequentp = processNexttimeConsequent(nodep);
        const AstPropAlways* const boundedAlwaysConsequentp
            = processBoundedAlwaysConsequent(nodep);
        if (directNestedDisabledPropertyp) {
            FileLine* const flp = nodep->propp()->fileline();
            AstNodeExpr* propertyp = VN_AS(nodep->propp()->unlinkFrBack(), NodeExpr);
            bool negated = false;
            while (AstLogNot* const notp = VN_CAST(propertyp, LogNot)) {
                if (!notp->fromProperty()) break;
                negated = !negated;
                propertyp = notp->lhsp()->unlinkFrBack();
                VL_DO_DANGLING(pushDeletep(notp), notp);
            }
            AstFuncRef* const refp = VN_AS(propertyp, FuncRef);
            AstBegin* const bodyp = new AstBegin{flp, "", nullptr, true};
            addDynamicAttemptLocals(bodyp);
            bodyp->addStmtsp(
                lowerNestedDisabledProperty(refp, new AstPExprClause{flp}, semanticClockp));
            if (negated) invertPExprClauses(bodyp);
            AstPExpr* const pexprp = new AstPExpr{flp, bodyp, nodep->dtypep()};
            UASSERT_OBJ(assertionp, nodep, "Nested property operand has no enclosing assertion");
            const AstPropSpec* const nestedSpecp = getPropertyExprp(directNestedDisabledPropertyp);
            // An unbounded antecedent remains an open endpoint producer at EOS. It has no one
            // aggregate property outcome to publish; completed endpoint consequences have
            // already delivered their own actions.
            if (!hasUnboundedRangedAntecedent(VN_AS(nestedSpecp->propp(), NodeExpr))) {
                const bool eosPass = !hasStrongSemantics(nestedSpecp);
                pexprp->finalp(newProcessFinalOutcome(assertionp, negated ? !eosPass : eosPass));
            }
            nodep->propp(pexprp);
        } else if (livenessPropertyBinaryConsequentp) {
            AstImplication* const implicationp
                = VN_AS(nodep->propp()->unlinkFrBack(), Implication);
            AstPExpr* const pexprp
                = lowerLivenessPropertyBinaryConsequent(implicationp, assertionp, semanticClockp);
            addDynamicAttemptLocals(pexprp->bodyp());
            if (assertionp->assertCtlStatep())
                assertionp->assertCtlStatep()->exactStepEvents(false);
            nodep->propp(pexprp);
        } else if (nexttimeConsequentp) {
            FileLine* const flp = nodep->propp()->fileline();
            const bool strong = nexttimeConsequentp->isStrong();
            AstImplication* const implicationp
                = VN_AS(nodep->propp()->unlinkFrBack(), Implication);
            AstBegin* const bodyp = new AstBegin{flp, "", nullptr, true};
            addDynamicAttemptLocals(bodyp);
            bodyp->addStmtsp(lowerNexttimeConsequent(implicationp, semanticClockp));
            AstPExpr* const pexprp = new AstPExpr{flp, bodyp, nodep->dtypep()};
            UASSERT_OBJ(assertionp, nodep, "nexttime consequence has no enclosing assertion");
            pexprp->finalp(newProcessFinalOutcome(assertionp, !strong));
            nodep->propp(pexprp);
        } else if (boundedAlwaysConsequentp) {
            FileLine* const flp = nodep->propp()->fileline();
            const bool strong = boundedAlwaysConsequentp->isStrong();
            AstImplication* const implicationp
                = VN_AS(nodep->propp()->unlinkFrBack(), Implication);
            const std::vector<AstVar*> attemptLocals = m_dynamicPropLocals;
            AstBegin* const bodyp = new AstBegin{flp, "", nullptr, true};
            addDynamicAttemptLocals(bodyp);
            bodyp->addStmtsp(
                lowerBoundedAlwaysConsequent(implicationp, semanticClockp, attemptLocals));
            AstPExpr* const pexprp = new AstPExpr{flp, bodyp, nodep->dtypep()};
            UASSERT_OBJ(assertionp, nodep,
                        "Bounded always consequence has no enclosing assertion");
            pexprp->finalp(newProcessFinalOutcome(assertionp, !strong));
            nodep->propp(pexprp);
        } else if (processBoundedAlways) {
            AstPropAlways* const alwaysp = VN_AS(nodep->propp()->unlinkFrBack(), PropAlways);
            const uint64_t lo = VN_AS(alwaysp->loBoundp(), Const)->toUQuad();
            const uint64_t hi = VN_AS(alwaysp->hiBoundp(), Const)->toUQuad();
            const uint64_t limit = static_cast<uint64_t>(v3Global.opt.assertUnrollLimit());
            if (hi - lo >= limit) {
                alwaysp->v3warn(E_UNSUPPORTED,
                                "Unsupported: temporal bounded always window exceeds "
                                "--assert-unroll-limit");
                FileLine* const flp = alwaysp->fileline();
                VL_DO_DANGLING(pushDeletep(alwaysp), alwaysp);
                nodep->propp(new AstConst{flp, AstConst::BitFalse{}});
                deleteDynamicAttemptLocals();
            } else {
                FileLine* const flp = alwaysp->fileline();
                const bool strong = alwaysp->isStrong();
                const std::vector<AstVar*> attemptLocals = m_dynamicPropLocals;
                AstBegin* const bodyp = new AstBegin{flp, "", nullptr, true};
                addDynamicAttemptLocals(bodyp);
                bodyp->addStmtsp(lowerBoundedAlways(alwaysp, semanticClockp, attemptLocals));
                AstPExpr* const pexprp = new AstPExpr{flp, bodyp, nodep->dtypep()};
                UASSERT_OBJ(assertionp, nodep, "Bounded always has no enclosing assertion");
                nodep->propp(pexprp);
                pexprp->finalp(newProcessFinalOutcome(assertionp, !strong));
            }
        } else if (processLivenessPropertyBinary) {
            AstNodeExpr* propertyp = VN_AS(nodep->propp()->unlinkFrBack(), NodeExpr);
            while (AstLogNot* const notp = VN_CAST(propertyp, LogNot)) {
                propertyp = notp->lhsp()->unlinkFrBack();
                VL_DO_DANGLING(pushDeletep(notp), notp);
            }
            AstPExpr* const pexprp
                = lowerLivenessPropertyBinary(propertyp, assertionp, semanticClockp);
            addDynamicAttemptLocals(pexprp->bodyp());
            if (propertyBinaryNegated) invertPExprClauses(pexprp);
            if (assertionp->assertCtlStatep()) {
                // Binary nodes do not expose stable per-step identities, but every root attempt
                // and final outcome retains an exact public Assertion VPI identity.
                assertionp->assertCtlStatep()->exactStepEvents(false);
            }
            nodep->propp(pexprp);
        } else if (processFixedPropertyBinary) {
            FileLine* const flp = nodep->propp()->fileline();
            AstNodeExpr* propertyp = VN_AS(nodep->propp()->unlinkFrBack(), NodeExpr);
            while (AstLogNot* const notp = VN_CAST(propertyp, LogNot)) {
                propertyp = notp->lhsp()->unlinkFrBack();
                VL_DO_DANGLING(pushDeletep(notp), notp);
            }
            AstBegin* const bodyp = new AstBegin{flp, "", nullptr, true};
            addDynamicAttemptLocals(bodyp);
            bodyp->addStmtsp(lowerFixedPropertyBinary(propertyp, semanticClockp));
            if (propertyBinaryNegated) invertPExprClauses(bodyp);
            nodep->propp(new AstPExpr{flp, bodyp, nodep->dtypep()});
        } else if (processPropertyControl && finitePropertyControl) {
            FileLine* const flp = nodep->propp()->fileline();
            AstNodeExpr* propertyp = VN_AS(nodep->propp()->unlinkFrBack(), NodeExpr);
            while (AstLogNot* const notp = VN_CAST(propertyp, LogNot)) {
                propertyp = notp->lhsp()->unlinkFrBack();
                VL_DO_DANGLING(pushDeletep(notp), notp);
            }
            AstBegin* const bodyp = new AstBegin{flp, "", nullptr, true};
            addDynamicAttemptLocals(bodyp);
            {
                VL_RESTORER(m_underCover);
                // A negated cover must retain the original property's failure clauses so their
                // complement can become cover endpoints. Ordinary cover lowering discards them.
                if (propertyControlNegated) m_underCover = false;
                bodyp->addStmtsp(lowerFinitePropertyControlTree(propertyp, semanticClockp,
                                                                m_dynamicPropLocals));
            }
            if (propertyControlNegated) invertPExprClauses(bodyp);
            nodep->propp(new AstPExpr{flp, bodyp, nodep->dtypep()});
        } else if (processPropertyControl && isLinearImplicationTree(unnegatedPropertyControlp)) {
            // Preserve the fixed-linear property-control fast path. Finite nonlinear selected
            // branches, including branches below an implication continuation, are owned by the
            // explicit endpoint dispatcher above.
            FileLine* const flp = nodep->propp()->fileline();
            AstNodeExpr* propertyp = VN_AS(nodep->propp()->unlinkFrBack(), NodeExpr);
            while (AstLogNot* const notp = VN_CAST(propertyp, LogNot)) {
                propertyp = notp->lhsp()->unlinkFrBack();
                VL_DO_DANGLING(pushDeletep(notp), notp);
            }
            const std::vector<AstVar*> attemptLocals = m_dynamicPropLocals;
            AstBegin* const bodyp = new AstBegin{flp, "", nullptr, true};
            addDynamicAttemptLocals(bodyp);
            {
                VL_RESTORER(m_underCover);
                if (propertyControlNegated) m_underCover = false;
                bodyp->addStmtsp(lowerLinearImplicationTree(propertyp, new AstPExprClause{flp},
                                                            semanticClockp, &attemptLocals));
            }
            if (propertyControlNegated) invertPExprClauses(bodyp);
            nodep->propp(new AstPExpr{flp, bodyp, nodep->dtypep()});
        } else if (processPropertyControl) {
            nodep->v3warn(E_UNSUPPORTED,
                          "Unsupported: non-linear property if/case with pass action or cover");
            AstNode* const oldp = nodep->propp()->unlinkFrBack();
            nodep->propp(new AstConst{oldp->fileline(), AstConst::BitFalse{}});
            pushDeletep(oldp);
            deleteDynamicAttemptLocals();
        } else if (isExpect && isLinearImplicationTree(VN_AS(nodep->propp(), NodeExpr))) {
            FileLine* const flp = nodep->propp()->fileline();
            AstNodeExpr* const propertyp = VN_AS(nodep->propp()->unlinkFrBack(), NodeExpr);
            AstBegin* const bodyp = new AstBegin{flp, "", nullptr, true};
            addDynamicAttemptLocals(bodyp);
            bodyp->addStmtsp(lowerLinearImplicationTree(propertyp, new AstPExprClause{flp}));
            nodep->propp(new AstPExpr{flp, bodyp, nodep->dtypep()});
        } else if (isExpect && isFiniteEarliestSequence(VN_AS(nodep->propp(), NodeExpr))) {
            FileLine* const flp = nodep->propp()->fileline();
            AstNodeExpr* const propertyp = VN_AS(nodep->propp()->unlinkFrBack(), NodeExpr);
            AstExprStmt* holderp = VN_CAST(propertyp, ExprStmt);
            if (!holderp) {
                AstSFirstMatch* const firstp = VN_CAST(propertyp, SFirstMatch)
                                                   ? VN_AS(propertyp, SFirstMatch)
                                                   : new AstSFirstMatch{flp, propertyp};
                holderp = new AstExprStmt{flp, nullptr, firstp};
            }
            AstNode* const loweredp
                = lowerFirstMatchItems(holderp, new AstPExprClause{flp}, LinearRejectKind::FAIL);
            AstBegin* const bodyp = new AstBegin{flp, "", nullptr, true};
            addDynamicAttemptLocals(bodyp);
            bodyp->addStmtsp(loweredp);
            nodep->propp(new AstPExpr{flp, bodyp, nodep->dtypep()});
            VL_DO_DANGLING(pushDeletep(holderp), holderp);
        } else if (processExpectFiniteRep) {
            FileLine* const flp = nodep->propp()->fileline();
            AstNodeExpr* const propertyp = VN_AS(nodep->propp()->unlinkFrBack(), NodeExpr);
            const std::vector<AstVar*> attemptLocals = m_dynamicPropLocals;
            AstBegin* const bodyp = new AstBegin{flp, "", nullptr, true};
            addDynamicAttemptLocals(bodyp);
            bodyp->addStmtsp(
                lowerFiniteMultiCycleRepetitionProperty(propertyp, attemptLocals, semanticClockp));
            nodep->propp(new AstPExpr{flp, bodyp, nodep->dtypep()});
        } else if (processAbort) {
            FileLine* const flp = processAbort->fileline();
            const std::vector<AstVar*> attemptLocals = m_dynamicPropLocals;
            AstBegin* const bodyp = new AstBegin{flp, "", nullptr, true};
            addDynamicAttemptLocals(bodyp);
            AstNodeExpr* propertyp = VN_AS(nodep->propp()->unlinkFrBack(), NodeExpr);
            bool negated = false;
            while (AstLogNot* const notp = VN_CAST(propertyp, LogNot)) {
                negated = !negated;
                propertyp = notp->lhsp()->unlinkFrBack();
                VL_DO_DANGLING(pushDeletep(notp), notp);
            }
            {
                VL_RESTORER(m_underCover);
                // A negated cover needs the wrapped failure outcomes so they can become cover
                // endpoints after truth inversion.
                if (negated) m_underCover = false;
                if (AstAbortOn* const abortp = VN_CAST(propertyp, AbortOn)) {
                    const VAbortKind kind = abortp->kind();
                    AstNodeExpr* const condp = abortp->condp()->unlinkFrBack();
                    AstNodeExpr* const wrappedp = abortp->propp()->unlinkFrBack();
                    VL_DO_DANGLING(pushDeletep(abortp), abortp);
                    AstNode* loweredp = nullptr;
                    if (finiteMultiCycleRepetitionExpr(wrappedp)) {
                        loweredp = lowerFiniteMultiCycleRepetitionProperty(wrappedp, attemptLocals,
                                                                           semanticClockp);
                    } else if (VN_IS(wrappedp, Implication)) {
                        loweredp = lowerLinearImplicationTree(wrappedp, new AstPExprClause{flp},
                                                              semanticClockp, &attemptLocals);
                    } else {
                        loweredp = lowerFixedLinearSequence(wrappedp, new AstPExprClause{flp},
                                                            m_underCover ? LinearRejectKind::NONE
                                                                         : LinearRejectKind::FAIL,
                                                            semanticClockp);
                    }
                    bodyp->addStmtsp(
                        lowerProcessAbort(flp, condp, kind, loweredp, semanticClockp));
                } else {
                    bodyp->addStmtsp(lowerLinearImplicationTree(propertyp, new AstPExprClause{flp},
                                                                semanticClockp, &attemptLocals));
                }
            }
            if (negated) invertPExprClauses(bodyp);
            nodep->propp(new AstPExpr{flp, bodyp, nodep->dtypep()});
        } else if (processDirectOccurrenceRangeSuffix) {
            AstNodeExpr* const propertyp = VN_AS(nodep->propp()->unlinkFrBack(), NodeExpr);
            nodep->propp(lowerDirectOccurrenceRangeSuffixProperty(propertyp));
        } else if (processOccurrenceSuffixFollowedBy) {
            AstNodeExpr* const propertyp = VN_AS(nodep->propp()->unlinkFrBack(), NodeExpr);
            AstPExpr* const pexprp = lowerDirectOccurrenceRangeSuffixProperty(propertyp);
            if (AstAssert* const assertp = VN_CAST(nodep->backp(), Assert)) {
                pexprp->finalp(newStrongProcessFinal(assertp));
            }
            nodep->propp(pexprp);
        } else if (processFiniteExpandedFollowedBy) {
            FileLine* const flp = nodep->propp()->fileline();
            AstNodeExpr* const propertyp = VN_AS(nodep->propp()->unlinkFrBack(), NodeExpr);
            const std::vector<AstVar*> attemptLocals = m_dynamicPropLocals;
            AstBegin* const bodyp = new AstBegin{flp, "", nullptr, true};
            addDynamicAttemptLocals(bodyp);
            bodyp->addStmtsp(
                lowerFiniteExpandedFollowedByProperty(propertyp, attemptLocals, semanticClockp));
            nodep->propp(new AstPExpr{flp, bodyp, nodep->dtypep()});
        } else if (processThroughoutGoto) {
            AstNodeExpr* const propertyp = VN_AS(nodep->propp()->unlinkFrBack(), NodeExpr);
            nodep->propp(lowerThroughoutGotoProperty(propertyp));
        } else if (processMaterializedThroughout) {
            FileLine* const flp = nodep->propp()->fileline();
            AstImplication* const implicationp
                = VN_AS(nodep->propp()->unlinkFrBack(), Implication);
            const std::vector<AstVar*> attemptLocals = m_dynamicPropLocals;
            AstBegin* const bodyp = new AstBegin{flp, "", nullptr, true};
            addDynamicAttemptLocals(bodyp);
            bodyp->addStmtsp(lowerMaterializedThroughoutProperty(implicationp, attemptLocals));
            nodep->propp(new AstPExpr{flp, bodyp, nodep->dtypep()});
        } else if (processDirectNonConsRange && !(ownerCoverp && ownerCoverp->isCoverSeq())) {
            AstNodeExpr* const propertyp = VN_AS(nodep->propp()->unlinkFrBack(), NodeExpr);
            nodep->propp(lowerDirectNonConsRangeProperty(propertyp));
        } else if (isProcessRangedFollowedBySpec(nodep)
                   || isProcessOccurrenceFollowedBySpec(nodep)) {
            FileLine* const flp = nodep->propp()->fileline();
            const bool pendingFollowedBy
                = hasUnboundedRangedFollowedBy(VN_AS(nodep->propp(), NodeExpr))
                  || isProcessOccurrenceFollowedBySpec(nodep);
            AstNodeExpr* const propertyp = VN_AS(nodep->propp()->unlinkFrBack(), NodeExpr);
            const std::vector<AstVar*> attemptLocals = m_dynamicPropLocals;
            AstBegin* const bodyp = new AstBegin{flp, "", nullptr, true};
            addDynamicAttemptLocals(bodyp);
            bodyp->addStmtsp(lowerLinearImplicationTree(propertyp, new AstPExprClause{flp},
                                                        semanticClockp, &attemptLocals));
            AstPExpr* const pexprp = new AstPExpr{flp, bodyp, nodep->dtypep()};
            if (pendingFollowedBy) {
                if (AstAssert* const assertp = VN_CAST(nodep->backp(), Assert)) {
                    pexprp->finalp(newStrongProcessFinal(assertp));
                }
            }
            nodep->propp(pexprp);
        } else if (isProcessLinearOrSpec(nodep)) {
            FileLine* const flp = nodep->propp()->fileline();
            AstNodeExpr* const propertyp = VN_AS(nodep->propp()->unlinkFrBack(), NodeExpr);
            const std::vector<AstVar*> attemptLocals = m_dynamicPropLocals;
            AstBegin* const bodyp = new AstBegin{flp, "", nullptr, true};
            addDynamicAttemptLocals(bodyp);
            bodyp->addStmtsp(lowerLinearImplicationTree(propertyp, new AstPExprClause{flp},
                                                        semanticClockp, &attemptLocals));
            nodep->propp(new AstPExpr{flp, bodyp, nodep->dtypep()});
        } else if (isProcessFiniteWithinAntecedentSpec(nodep)) {
            FileLine* const flp = nodep->propp()->fileline();
            AstNodeExpr* const propertyp = VN_AS(nodep->propp()->unlinkFrBack(), NodeExpr);
            const std::vector<AstVar*> attemptLocals = m_dynamicPropLocals;
            AstBegin* const bodyp = new AstBegin{flp, "", nullptr, true};
            addDynamicAttemptLocals(bodyp);
            bodyp->addStmtsp(lowerLinearImplicationTree(propertyp, new AstPExprClause{flp},
                                                        semanticClockp, &attemptLocals));
            nodep->propp(new AstPExpr{flp, bodyp, nodep->dtypep()});
        } else if (isProcessFiniteAndAntecedentSpec(nodep)) {
            FileLine* const flp = nodep->propp()->fileline();
            AstNodeExpr* const propertyp = VN_AS(nodep->propp()->unlinkFrBack(), NodeExpr);
            const std::vector<AstVar*> attemptLocals = m_dynamicPropLocals;
            AstBegin* const bodyp = new AstBegin{flp, "", nullptr, true};
            addDynamicAttemptLocals(bodyp);
            bodyp->addStmtsp(lowerLinearImplicationTree(propertyp, new AstPExprClause{flp},
                                                        semanticClockp, &attemptLocals));
            nodep->propp(new AstPExpr{flp, bodyp, nodep->dtypep()});
        } else if (isProcessFiniteIntersectAntecedentSpec(nodep)) {
            FileLine* const flp = nodep->propp()->fileline();
            AstNodeExpr* const propertyp = VN_AS(nodep->propp()->unlinkFrBack(), NodeExpr);
            const std::vector<AstVar*> attemptLocals = m_dynamicPropLocals;
            AstBegin* const bodyp = new AstBegin{flp, "", nullptr, true};
            addDynamicAttemptLocals(bodyp);
            bodyp->addStmtsp(lowerLinearImplicationTree(propertyp, new AstPExprClause{flp},
                                                        semanticClockp, &attemptLocals));
            nodep->propp(new AstPExpr{flp, bodyp, nodep->dtypep()});
        } else if (isProcessFiniteWithinSpec(nodep) || processExpectFiniteWithin) {
            FileLine* const flp = nodep->propp()->fileline();
            AstNodeExpr* const propertyp = VN_AS(nodep->propp()->unlinkFrBack(), NodeExpr);
            const std::vector<AstVar*> attemptLocals = m_dynamicPropLocals;
            AstBegin* const bodyp = new AstBegin{flp, "", nullptr, true};
            addDynamicAttemptLocals(bodyp);
            bodyp->addStmtsp(lowerFiniteWithinProperty(
                propertyp, ownerCoverp && ownerCoverp->isCoverSeq(), attemptLocals));
            nodep->propp(new AstPExpr{flp, bodyp, nodep->dtypep()});
        } else if (isProcessFiniteAndSpec(nodep)) {
            FileLine* const flp = nodep->propp()->fileline();
            AstNodeExpr* const propertyp = VN_AS(nodep->propp()->unlinkFrBack(), NodeExpr);
            const std::vector<AstVar*> attemptLocals = m_dynamicPropLocals;
            AstBegin* const bodyp = new AstBegin{flp, "", nullptr, true};
            addDynamicAttemptLocals(bodyp);
            bodyp->addStmtsp(lowerFiniteAndProperty(
                propertyp, ownerCoverp && ownerCoverp->isCoverSeq(), attemptLocals));
            nodep->propp(new AstPExpr{flp, bodyp, nodep->dtypep()});
        } else if (isProcessFiniteIntersectSpec(nodep) || processExpectFiniteIntersect) {
            FileLine* const flp = nodep->propp()->fileline();
            AstNodeExpr* const propertyp = VN_AS(nodep->propp()->unlinkFrBack(), NodeExpr);
            const std::vector<AstVar*> attemptLocals = m_dynamicPropLocals;
            AstBegin* const bodyp = new AstBegin{flp, "", nullptr, true};
            addDynamicAttemptLocals(bodyp);
            bodyp->addStmtsp(lowerFiniteIntersectProperty(
                propertyp, ownerCoverp && ownerCoverp->isCoverSeq(), attemptLocals));
            nodep->propp(new AstPExpr{flp, bodyp, nodep->dtypep()});
        } else if (isProcessLinearPropertyDisjunctionSpec(nodep)
                   && !(ownerCoverp && ownerCoverp->isCoverSeq())) {
            if (const AstDelay* const delayp
                = propertyOrRangeExceedsLimit(VN_AS(nodep->propp(), NodeExpr))) {
                delayp->v3warn(
                    E_UNSUPPORTED,
                    "Unsupported: property 'or' ranged branch exceeds --assert-unroll-limit");
                AstNode* const oldp = nodep->propp()->unlinkFrBack();
                nodep->propp(new AstConst{oldp->fileline(), AstConst::BitFalse{}});
                pushDeletep(oldp);
                deleteDynamicAttemptLocals();
            } else {
                FileLine* const flp = nodep->propp()->fileline();
                AstNodeExpr* const propertyp = VN_AS(nodep->propp()->unlinkFrBack(), NodeExpr);
                const std::vector<AstVar*> attemptLocals = m_dynamicPropLocals;
                AstBegin* const bodyp = new AstBegin{flp, "", nullptr, true};
                addDynamicAttemptLocals(bodyp);
                bodyp->addStmtsp(lowerLinearPropertyDisjunction(propertyp, attemptLocals));
                nodep->propp(new AstPExpr{flp, bodyp, nodep->dtypep()});
            }
        } else if (isProcessExpandedRangePropertySpec(nodep)) {
            FileLine* const flp = nodep->propp()->fileline();
            AstImplication* const implicationp
                = VN_AS(nodep->propp()->unlinkFrBack(), Implication);
            const std::vector<AstVar*> attemptLocals = m_dynamicPropLocals;
            AstBegin* const bodyp = new AstBegin{flp, "", nullptr, true};
            addDynamicAttemptLocals(bodyp);
            bodyp->addStmtsp(lowerExpandedRangeProperty(implicationp, attemptLocals));
            nodep->propp(new AstPExpr{flp, bodyp, nodep->dtypep()});
        } else if (unboundedMultiCycleRep) {
            FileLine* const flp = nodep->propp()->fileline();
            AstNodeExpr* const propertyp = VN_AS(nodep->propp()->unlinkFrBack(), NodeExpr);
            const std::vector<AstVar*> attemptLocals = m_dynamicPropLocals;
            AstBegin* const bodyp = new AstBegin{flp, "", nullptr, true};
            addDynamicAttemptLocals(bodyp);
            bodyp->addStmtsp(lowerUnboundedMultiCycleRepetitionProperty(
                propertyp, ownerCoverp && ownerCoverp->isCoverSeq(), attemptLocals,
                semanticClockp));
            nodep->propp(new AstPExpr{flp, bodyp, nodep->dtypep()});
        } else if (processUnboundedBranchingMultiCycleRep) {
            FileLine* const flp = nodep->propp()->fileline();
            AstNodeExpr* const propertyp = VN_AS(nodep->propp()->unlinkFrBack(), NodeExpr);
            const std::vector<AstVar*> attemptLocals = m_dynamicPropLocals;
            AstBegin* const bodyp = new AstBegin{flp, "", nullptr, true};
            addDynamicAttemptLocals(bodyp);
            bodyp->addStmtsp(lowerUnboundedBranchingMultiCycleRepetitionProperty(
                propertyp, attemptLocals, semanticClockp));
            nodep->propp(new AstPExpr{flp, bodyp, nodep->dtypep()});
        } else if (finiteMultiCycleRepetition(nodep)) {
            FileLine* const flp = nodep->propp()->fileline();
            AstNodeExpr* const propertyp = VN_AS(nodep->propp()->unlinkFrBack(), NodeExpr);
            const std::vector<AstVar*> attemptLocals = m_dynamicPropLocals;
            AstBegin* const bodyp = new AstBegin{flp, "", nullptr, true};
            addDynamicAttemptLocals(bodyp);
            if (ownerCoverp && ownerCoverp->isCoverSeq()) {
                std::vector<AstNodeExpr*> paths;
                expandFiniteRangePaths(propertyp, paths);
                VL_DO_DANGLING(pushDeletep(propertyp), propertyp);
                AstFork* const forkp = new AstFork{flp, VJoinType::JOIN};
                forkp->immediateStart(true);
                AstVar* const anyMatchedp = new AstVar{
                    flp, VVarType::BLOCKTEMP, "__VmultiRepCoverMatched", nodep->findBitDType()};
                anyMatchedp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
                bodyp->addDeclsp(anyMatchedp);
                bodyp->addStmtsp(new AstAssign{flp,
                                               new AstVarRef{flp, anyMatchedp, VAccess::WRITE},
                                               new AstConst{flp, AstConst::BitFalse{}}});
                for (AstNodeExpr* const pathp : paths) {
                    forkp->addForksp(newLinearOrBranch(pathp->fileline(), pathp,
                                                       new AstPExprClause{pathp->fileline()},
                                                       anyMatchedp, attemptLocals));
                }
                bodyp->addStmtsp(forkp);
            } else {
                bodyp->addStmtsp(lowerFiniteMultiCycleRepetitionProperty(propertyp, attemptLocals,
                                                                         semanticClockp));
            }
            nodep->propp(new AstPExpr{flp, bodyp, nodep->dtypep()});
        } else if (isProcessExpandedSequencePropertySpec(nodep)
                   && !(ownerCoverp && ownerCoverp->isCoverSeq())) {
            FileLine* const flp = nodep->propp()->fileline();
            AstNodeExpr* const sequencep = VN_AS(nodep->propp()->unlinkFrBack(), NodeExpr);
            const std::vector<AstVar*> attemptLocals = m_dynamicPropLocals;
            AstBegin* const bodyp = new AstBegin{flp, "", nullptr, true};
            addDynamicAttemptLocals(bodyp);
            bodyp->addStmtsp(lowerMaterializedSequenceProperty(sequencep, attemptLocals));
            nodep->propp(new AstPExpr{flp, bodyp, nodep->dtypep()});
        } else if (unboundedRepeatedRange) {
            FileLine* const flp = nodep->propp()->fileline();
            AstNodeExpr* const propertyp = VN_AS(nodep->propp()->unlinkFrBack(), NodeExpr);
            const std::vector<AstVar*> attemptLocals = m_dynamicPropLocals;
            AstBegin* const bodyp = new AstBegin{flp, "", nullptr, true};
            addDynamicAttemptLocals(bodyp);
            bodyp->addStmtsp(
                lowerUnboundedRepeatedRangeProperty(propertyp, attemptLocals, semanticClockp));
            nodep->propp(new AstPExpr{flp, bodyp, nodep->dtypep()});
        } else if (isProcessLinearPropertyConjunctionSpec(nodep)) {
            FileLine* const flp = nodep->propp()->fileline();
            AstSAnd* const andp = VN_AS(nodep->propp()->unlinkFrBack(), SAnd);
            AstBegin* const bodyp = new AstBegin{flp, "", nullptr, true};
            addDynamicAttemptLocals(bodyp);
            bodyp->addStmtsp(lowerLinearPropertyConjunction(andp));
            nodep->propp(new AstPExpr{flp, bodyp, nodep->dtypep()});
        } else if (multiclockCoverSequenceOr) {
            FileLine* const flp = nodep->propp()->fileline();
            AstSOr* const orp = VN_AS(nodep->propp()->unlinkFrBack(), SOr);
            AstNodeExpr* const leftp = orp->lhsp()->unlinkFrBack();
            AstNodeExpr* const rightp = orp->rhsp()->unlinkFrBack();
            const std::vector<AstVar*> attemptLocals = m_dynamicPropLocals;
            AstBegin* const bodyp = new AstBegin{flp, "", nullptr, true};
            addDynamicAttemptLocals(bodyp);
            AstVar* const anyMatchedp = new AstVar{
                flp, VVarType::BLOCKTEMP, "__VmulticlockOrMatched", nodep->findBitDType()};
            anyMatchedp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
            bodyp->addDeclsp(anyMatchedp);
            bodyp->addStmtsp(new AstAssign{flp, new AstVarRef{flp, anyMatchedp, VAccess::WRITE},
                                           new AstConst{flp, AstConst::BitFalse{}}});
            AstFork* const branchForkp = new AstFork{flp, VJoinType::JOIN};
            branchForkp->immediateStart(true);
            branchForkp->addForksp(newLinearOrBranch(flp, leftp, new AstPExprClause{flp},
                                                     anyMatchedp, attemptLocals));
            branchForkp->addForksp(newLinearOrBranch(flp, rightp, new AstPExprClause{flp},
                                                     anyMatchedp, attemptLocals));
            bodyp->addStmtsp(branchForkp);
            nodep->propp(new AstPExpr{flp, bodyp, nodep->dtypep()});
            VL_DO_DANGLING(pushDeletep(orp), orp);
        } else if ((v3Global.opt.vpi() && !VN_IS(nodep->propp(), PExpr)
                    && m_dynamicPropLocals.empty()
                    && !hasSequenceMatchItems(VN_AS(nodep->propp(), NodeExpr))
                    && isLinearImplicationTree(VN_AS(nodep->propp(), NodeExpr)))
                   || hasNestedLinearImplication(VN_AS(nodep->propp(), NodeExpr))
                   || processNestedDisabledProperty || isProcessFixedConjunctionSpec(nodep)
                   || (isProcessMulticlockSpec(nodep)
                       && isLinearImplicationTree(VN_AS(nodep->propp(), NodeExpr)))
                   || (isProcessMultiEndpointSpec(nodep)
                       && hasSequenceMatchItems(VN_AS(nodep->propp(), NodeExpr)))
                   || (!m_dynamicPropLocals.empty()
                       && isProcessDynamicLinearImplicationSpec(nodep))) {
            FileLine* const flp = nodep->propp()->fileline();
            const bool multiclock = isProcessMulticlockSpec(nodep);
            AstNodeExpr* const propertyp = VN_AS(nodep->propp()->unlinkFrBack(), NodeExpr);
            const std::vector<AstVar*> attemptLocals = m_dynamicPropLocals;
            AstBegin* const bodyp = new AstBegin{flp, "", nullptr, true};
            addDynamicAttemptLocals(bodyp);
            bodyp->addStmtsp(lowerLinearImplicationTree(propertyp, new AstPExprClause{flp},
                                                        multiclock ? semanticClockp : nullptr,
                                                        &attemptLocals));
            AstPExpr* const pexprp = new AstPExpr{flp, bodyp, nodep->dtypep()};
            if (processNestedDisabledProperty && !nestedDisabledPropertyHasUnboundedAntecedent) {
                UASSERT_OBJ(assertionp, nodep,
                            "Nested property consequence has no enclosing assertion");
                pexprp->finalp(newProcessFinalOutcome(assertionp, nestedDisabledPropertyEosPass));
            }
            nodep->propp(pexprp);
        } else if (isProcessMulticlockSpec(nodep)
                   && isFixedLinearSequence(VN_AS(nodep->propp(), NodeExpr))) {
            FileLine* const flp = nodep->propp()->fileline();
            AstNodeExpr* const sequencep = VN_AS(nodep->propp()->unlinkFrBack(), NodeExpr);
            AstBegin* const bodyp = new AstBegin{flp, "", nullptr, true};
            addDynamicAttemptLocals(bodyp);
            bodyp->addStmtsp(lowerFixedLinearSequence(
                sequencep, new AstPExprClause{flp},
                m_underCover ? LinearRejectKind::NONE : LinearRejectKind::FAIL, semanticClockp));
            nodep->propp(new AstPExpr{flp, bodyp, nodep->dtypep()});
        } else if (ownerCoverp && ownerCoverp->isCoverSeq() && isProcessCoverRangeSpec(nodep)) {
            FileLine* const flp = nodep->propp()->fileline();
            AstSExpr* const sexprp = VN_AS(nodep->propp()->unlinkFrBack(), SExpr);
            AstBegin* const bodyp = new AstBegin{flp, "", nullptr, true};
            addDynamicAttemptLocals(bodyp);
            bodyp->addStmtsp(lowerCoverRange(sexprp));
            nodep->propp(new AstPExpr{flp, bodyp, nodep->dtypep()});
        } else if (ownerCoverp && ownerCoverp->isCoverSeq()
                   && isProcessExpandedCoverRangeSpec(nodep)) {
            FileLine* const flp = nodep->propp()->fileline();
            AstNodeExpr* const sequencep = VN_AS(nodep->propp()->unlinkFrBack(), NodeExpr);
            AstBegin* const bodyp = new AstBegin{flp, "", nullptr, true};
            addDynamicAttemptLocals(bodyp);
            bodyp->addStmtsp(lowerExpandedCoverRange(sequencep));
            nodep->propp(new AstPExpr{flp, bodyp, nodep->dtypep()});
        } else if (ownerCoverp && ownerCoverp->isCoverSeq() && isProcessGotoCoverSpec(nodep)) {
            FileLine* const flp = nodep->propp()->fileline();
            AstSGotoRep* const gotop = VN_AS(nodep->propp()->unlinkFrBack(), SGotoRep);
            AstBegin* const bodyp = new AstBegin{flp, "", nullptr, true};
            addDynamicAttemptLocals(bodyp);
            bodyp->addStmtsp(lowerGotoCover(gotop));
            nodep->propp(new AstPExpr{flp, bodyp, nodep->dtypep()});
        } else if (processNonConsCover) {
            FileLine* const flp = nodep->propp()->fileline();
            AstSNonConsRep* const repp = VN_AS(nodep->propp()->unlinkFrBack(), SNonConsRep);
            AstBegin* const bodyp = new AstBegin{flp, "", nullptr, true};
            addDynamicAttemptLocals(bodyp);
            bodyp->addStmtsp(lowerNonConsCover(repp));
            nodep->propp(new AstPExpr{flp, bodyp, nodep->dtypep()});
        } else if ((v3Global.opt.vpi() && !VN_IS(nodep->propp(), Implication)
                    && !VN_IS(nodep->propp(), PExpr)
                    && VN_AS(nodep->propp(), NodeExpr)->isMultiCycleSva()
                    && isFixedLinearSequence(VN_AS(nodep->propp(), NodeExpr)))
                   || isProcessBareSequenceSpec(nodep)
                   || (seqEvent && hasAutomaticVarRef(nodep->propp())
                       && isFixedLinearSequence(VN_AS(nodep->propp(), NodeExpr)))) {
            FileLine* const flp = nodep->propp()->fileline();
            AstNodeExpr* const sequencep = VN_AS(nodep->propp()->unlinkFrBack(), NodeExpr);
            AstBegin* const bodyp = new AstBegin{flp, "", nullptr, true};
            addDynamicAttemptLocals(bodyp);
            bodyp->addStmtsp(lowerFixedLinearSequence(sequencep, new AstPExprClause{flp},
                                                      m_underCover ? LinearRejectKind::NONE
                                                                   : LinearRejectKind::FAIL));
            nodep->propp(new AstPExpr{flp, bodyp, nodep->dtypep()});
        }
        const AstNodeExpr* const remainingExpectp = VN_CAST(nodep->propp(), NodeExpr);
        if (isExpect && remainingExpectp && remainingExpectp->isMultiCycleSva()) {
            nodep->v3warn(E_UNSUPPORTED, "Unsupported: non-linear expect property expression"
                                         " (IEEE 1800-2023 16.17)");
            AstNode* const oldp = nodep->propp()->unlinkFrBack();
            nodep->propp(new AstConst{oldp->fileline(), AstConst::BitFalse{}});
            pushDeletep(oldp);
            deleteDynamicAttemptLocals();
        }
        // Every still-suspended process represents one pending strong attempt at end of
        // simulation. The assertion process registry is also the $assertkill ownership table,
        // so killed attempts are removed by coroutine destruction and cannot become phantom
        // EOS failures. Operator-specific PExpr lowerings may provide a more detailed finalizer.
        if (AstPExpr* const pexprp = VN_CAST(nodep->propp(), PExpr)) {
            AstAssert* const assertp = VN_CAST(nodep->backp(), Assert);
            if (assertp && !isExpect && hasStrongSemantics(nodep) && !pexprp->finalp()) {
                pexprp->finalp(newStrongProcessFinal(assertp));
            }
        }
        if (!VN_AS(nodep->backp(), NodeCoverOrAssert)->immediate()) {
            const AstNodeDType* const propDtp = nodep->propp()->dtypep();
            nodep->propp(new AstSampled{nodep->fileline(), nodep->propp()->unlinkFrBack(),
                                        propDtp->dtypep(), true});
        }
        // cover counts non-vacuous matches only (IEEE 1800-2023 16.15.2), so an
        // implication antecedent must hold; assert passes vacuously instead.
        iterate(nodep->propp());
    }
    void visit(AstPExpr* nodep) override {
        const bool hasTimingControl = nodep->bodyp()->exists(
            [](const AstNode* const itemp) { return itemp->isTimingControl(); });
        if (hasTimingControl && nodep->fileline()->timingOn()
            && !v3Global.opt.timing().isSetTrue()) {
            if (v3Global.opt.timing().isSetFalse()) {
                nodep->v3warn(E_NOTIMING, "Temporal assertion process requires --timing");
            } else {
                nodep->v3warn(E_NEEDTIMINGOPT,
                              "Use --timing or --no-timing to specify how temporal assertion "
                              "processes should be handled");
            }
            nodep->replaceWith(new AstConst{nodep->fileline(), AstConst::BitFalse{}});
            VL_DO_DANGLING(pushDeletep(nodep), nodep);
            return;
        }
        // V3AssertNfa handles multi-cycle property expressions before this pass,
        // so the following unsupported paths are defensive and typically unreached.
        if (m_pexprp && m_pexprp->user1()) {  // LCOV_EXCL_START
            nodep->v3warn(E_UNSUPPORTED,
                          "Unsupported: Complex property expression inside 'until''");
            nodep->replaceWith(new AstConst{nodep->fileline(), AstConst::BitFalse{}});
            VL_DO_DANGLING(pushDeletep(nodep), nodep);
            return;
        }  // LCOV_EXCL_STOP
        if (AstLogNot* const notp = VN_CAST(nodep->backp(), LogNot)) {
            notp->replaceWith(nodep->unlinkFrBack());
            VL_DO_DANGLING(pushDeletep(notp), notp);
            iterate(nodep);
            return;
        }
        // Sequence expression as antecedent of implication is not yet supported
        if (AstImplication* const implp = VN_CAST(nodep->backp(), Implication)) {
            if (implp->lhsp() == nodep) {  // LCOV_EXCL_START
                implp->v3warn(E_UNSUPPORTED,
                              "Unsupported: Implication with sequence expression as antecedent");
                nodep->replaceWith(new AstConst{nodep->fileline(), AstConst::BitFalse{}});
                VL_DO_DANGLING(pushDeletep(nodep), nodep);
                return;
            }  // LCOV_EXCL_STOP
        }
        VL_RESTORER(m_pexprp);
        VL_RESTORER(m_disableSeqIfp);
        VL_RESTORER(m_disableCancelp);
        m_pexprp = nodep;
        m_disableCancelp = nullptr;

        if (m_disablep && !nodep->user2()) {
            FileLine* const flp = nodep->fileline();
            AstNodeExpr* disableTriggerp = nullptr;
            if (m_disablep->exists([](const AstSampled*) { return true; })) {
                // A sampled disable expression changes only when its sampled operands are
                // updated. Keep it out of the sensitivity tree itself: sensitivity expressions
                // cannot contain sampled-value operators, while a continuously driven proxy
                // has exactly the required value-change behavior.
                AstVar* const sampledDisablep
                    = new AstVar{flp, VVarType::MODULETEMP, m_disableCntNames.get("__sampled"),
                                 nodep->findBitDType()};
                sampledDisablep->lifetime(VLifetime::STATIC_EXPLICIT);
                m_modp->addStmtsp(sampledDisablep);
                sampledDisablep->addNextHere(new AstAlways{
                    flp, VAlwaysKwd::ALWAYS, newSenTree(nodep),
                    new AstAssign{flp, new AstVarRef{flp, sampledDisablep, VAccess::WRITE},
                                  m_disablep->cloneTree(false)}});
                disableTriggerp = new AstVarRef{flp, sampledDisablep, VAccess::READ};
            } else {
                disableTriggerp = m_disablep->cloneTree(false);
            }
            // Add counter which counts times the condition turned true
            AstVar* const disableCntp
                = new AstVar{flp, VVarType::MODULETEMP, m_disableCntNames.get(""),
                             nodep->findBasicDType(VBasicDTypeKwd::UINT32)};
            disableCntp->lifetime(VLifetime::STATIC_EXPLICIT);
            m_modp->addStmtsp(disableCntp);
            AstVarRef* const readCntRefp = new AstVarRef{flp, disableCntp, VAccess::READ};
            AstVarRef* const writeCntRefp = new AstVarRef{flp, disableCntp, VAccess::WRITE};
            AstAssign* const incrStmtp = new AstAssign{
                flp, writeCntRefp, new AstAdd{flp, readCntRefp, new AstConst{flp, 1}}};
            AstNode* disableStmtp = incrStmtp;
            if (AstNodeCoverOrAssert* const assertionp = enclosingAssertion(nodep)) {
                if (assertionp->assertStateVarp()) {
                    AstBegin* const cancelp = new AstBegin{flp, "", incrStmtp, true};
                    AstCStmt* const killp = new AstCStmt{flp};
                    killp->add("vlSymsp->_vm_contextp__->assertProcessKill(&");
                    killp->add(new AstVarRef{flp, assertionp->assertStateVarp(), VAccess::READ});
                    killp->add(");\n");
                    cancelp->addStmtsp(killp);
                    disableStmtp = cancelp;
                }
            }
            AstAlways* const alwaysp = new AstAlways{
                flp, VAlwaysKwd::ALWAYS,
                new AstSenTree{flp, new AstSenItem{flp, VEdgeType::ET_POSEDGE, disableTriggerp}},
                disableStmtp};
            disableCntp->addNextHere(alwaysp);

            // Store value of that counter at the beginning of sequence evaluation
            AstBegin* const bodyp = nodep->bodyp();
            AstVar* const initialCntp = new AstVar{flp, VVarType::BLOCKTEMP, "__VinitialCnt",
                                                   nodep->findBasicDType(VBasicDTypeKwd::UINT32)};
            initialCntp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
            AstAssign* const assignp
                = new AstAssign{flp, new AstVarRef{flp, initialCntp, VAccess::WRITE},
                                readCntRefp->cloneTree(false)};
            AstAssign* cancelInitp = nullptr;
            if (nodep->user3()) {
                m_disableCancelp
                    = new AstVar{flp, VVarType::BLOCKTEMP, m_disableCntNames.get("__canceled"),
                                 nodep->findBitDType()};
                m_disableCancelp->lifetime(VLifetime::AUTOMATIC_EXPLICIT);
                cancelInitp
                    = new AstAssign{flp, new AstVarRef{flp, m_disableCancelp, VAccess::WRITE},
                                    new AstConst{flp, AstConst::BitFalse{}}};
            }
            if (nodep->user4()) {
                // A liveness binary owns two child operand processes. Put the disable snapshot
                // and cancellation bit in the same dynamic fork frame as those children so the
                // variables remain alive until join_any has killed the losing branch.
                AstFork* disableFramep = nullptr;
                for (AstNode* itemp = bodyp->stmtsp(); itemp; itemp = itemp->nextp()) {
                    if ((disableFramep = VN_CAST(itemp, Fork))) break;
                }
                UASSERT_OBJ(disableFramep, nodep,
                            "Binary liveness PExpr has no top-level fork frame");
                disableFramep->addDeclsp(initialCntp);
                if (m_disableCancelp) disableFramep->addDeclsp(m_disableCancelp);
                disableFramep->addStmtsp(assignp);
                if (cancelInitp) disableFramep->addStmtsp(cancelInitp);
            } else {
                // Prepend to the sequence body to keep statement list structure valid.
                AstNode* const origStmtsp = bodyp->stmtsp()->unlinkFrBackWithNext();
                bodyp->addStmtsp(initialCntp);
                if (m_disableCancelp) initialCntp->addNextHere(m_disableCancelp);
                (m_disableCancelp ? static_cast<AstNode*>(m_disableCancelp)
                                  : static_cast<AstNode*>(initialCntp))
                    ->addNextHere(assignp);
                if (cancelInitp) assignp->addNextHere(cancelInitp);
                bodyp->addStmtsp(origStmtsp);
            }

            m_disableSeqIfp
                = new AstIf{flp, new AstEq{flp, new AstVarRef{flp, initialCntp, VAccess::READ},
                                           readCntRefp->cloneTree(false)}};
            // Delete it, because it is always copied before insetion to the AST
            pushDeletep(m_disableSeqIfp);
            nodep->user2(true);
        }
        iterate(nodep->bodyp());
        m_disableCancelp = nullptr;
        iterateNull(nodep->finalp());
    }
    void visit(AstNodeModule* nodep) override {
        VL_RESTORER(m_defaultClockingp);
        VL_RESTORER(m_defaultClkEvtVarp);
        VL_RESTORER(m_defaultDisablep);
        VL_RESTORER(m_modp);
        m_defaultClockingp = nullptr;
        m_defaultClkEvtVarp = nullptr;
        m_defaultDisablep = nodep->defaultDisablep();
        m_modp = nodep;
        iterateChildren(nodep);
    }
    void visit(AstGenBlock* nodep) override {
        VL_RESTORER(m_defaultDisablep);
        m_defaultDisablep = nodep->defaultDisablep();
        iterateChildren(nodep);
    }
    void visit(AstNodeFTask* nodep) override {
        VL_RESTORER(m_ftaskp);
        m_ftaskp = nodep;
        iterateChildren(nodep);
    }
    void visit(AstProperty* nodep) override {
        // The body will be visited when will be substituted in place of property reference
        // (AstFuncRef)
        VL_DO_DANGLING(pushDeletep(nodep->unlinkFrBack()), nodep);
    }
    void visit(AstSequence* nodep) override {
        // Sequence declarations are not visited directly; their bodies are inlined
        // at call sites by visit(AstFuncRef*). Collect for post-traversal cleanup.
        m_seqsToCleanup.push_back(nodep);
    }
    void visit(AstNode* nodep) override { iterateChildren(nodep); }

public:
    // CONSTRUCTORS
    explicit AssertPreVisitor(AstNetlist* nodep)
        : m_netlistp{nodep} {
        // Process
        iterate(nodep);
        // All clocking declarations must be lowered before instrumenting writes from other
        // modules or classes, regardless of declaration order.
        ClockingDriveVisitor{*this, nodep};
        // Fix up varref names
        for (AstVarXRef* xrefp : m_xrefsp) xrefp->name(xrefp->varp()->name());
        // Clean up sequence declarations after inlining. Every legal sequence reference is an
        // AstFuncRef and visit(AstFuncRef*) substitutes it regardless of its owning assertion
        // context. Sequence event controls and endpoint methods are lowered earlier and also
        // clear the flag. A remaining reference therefore indicates a missed lowering path,
        // not a user-facing unsupported construct.
        for (AstSequence* seqp : m_seqsToCleanup) {
            UASSERT_OBJ(!seqp->isReferenced(), seqp, "Sequence reference was not inlined");
            VL_DO_DANGLING(seqp->unlinkFrBack()->deleteTree(), seqp);
        }
    }
    ~AssertPreVisitor() override = default;
};

//######################################################################
// Top Assert class

void V3AssertPre::assertPreAll(AstNetlist* nodep) {
    UINFO(2, __FUNCTION__ << ":");
    { AssertPreVisitor{nodep}; }  // Destruct before checking
    V3Global::dumpCheckGlobalTree("assertpre", 0, dumpTreeEitherLevel() >= 3);
}
