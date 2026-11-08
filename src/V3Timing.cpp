// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
// DESCRIPTION: Verilator: Prepare AST for timing features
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
// TimingSuspendableVisitor does not perform any AST transformations.
// Instead it propagates two types of flags:
// - flag "suspendable": (for detecting what will need to become a coroutine)
//     The visitor locates all C++ functions and processes that contain timing controls,
//     and marks them as suspendable. If a process calls a suspendable function,
//     then it is also marked as suspendable. If a function calls or overrides
//     a suspendable function, it is also marked as suspendable.
//     TimingSuspendableVisitor creates a dependency graph to propagate this property.
// - flag "needs process": (for detecting what needs a VlProcess argument in signature)
//   The visitor distinguishes 4 types of nodes:
//     - T_ALLOCS_PROC: nodes that can allocate VlProcess (forks, always, initial etc.),
//     - T_FORCES_PROC: nodes that make it necessary for the previous type to allocate VlProcess
//       (like process::self which then wraps it, allowing use inside Verilog).
//     - T_NEEDS_PROC: nodes that should obtain VlProcess if it will be allocated
//       (all of the previous type + timing controls, so they could update process state),
//     - T_HAS_PROC: nodes that are going to be emitted with a VlProcess argument.
//   T_FORCES_PROC and T_NEEDS_PROC are propagated upwards up to the nodes of type T_ALLOCS_PROC,
//   this is to detect which processes have to allocate VlProcess. Then nodes of these processes
//   get marked as T_HAS_PROC and the flag is propagated downwards through nodes
//   type T_NEEDS_PROC. Using only nodes type T_NEEDS_PROC assures the flags are only propagated
//   through paths leading to nodes that actually use VlProcess.
//
// TimingControlVisitor is the one that actually performs transformations:
// - for each intra-assignment timing control:
//     - if it's a continuous assignment, transform it into an always
//     - introduce an intermediate variable
//     - write the original RHS to the intermediate variable before the timing control
//     - write the intermediate variable to the original LHS after the timing control
// - for each delay:
//     - scale it according to the module's timescale
//     - replace it with a CAwait statement waiting on the global delay scheduler (with the
//       specified delay value)
//       - if there is no global delay scheduler (see verilated_timing.{h,cpp}), create it
// - for each event control:
//     - if there is no corresponding trigger scheduler (see verilated_timing.{h,cpp}), create it
//     - replace with a CAwait statement waiting on the corresponding trigger scheduler
// - for each wait(cond) statement:
//     - replace it with a loop like: while (!cond) @(<vars from cond>)
// - for each fork:
//     - put each statement in a begin if it isn't in one already
//     - if it's not a fork..join_none:
//         - create a join sync variable
//         - create statements that sync the main process with its children
//
// See the internals documentation docs/internals.rst for more details.
//
//*************************************************************************

#include "V3PchAstNoMT.h"  // VL_MT_DISABLED_CODE_UNIT

#include "V3Timing.h"

#include "V3Const.h"
#include "V3EmitCBase.h"
#include "V3EmitV.h"
#include "V3File.h"
#include "V3Global.h"
#include "V3Graph.h"
#include "V3MemberMap.h"
#include "V3SenExprBuilder.h"
#include "V3SenTree.h"
#include "V3Stats.h"
#include "V3UniqueNames.h"

#include <limits>
#include <queue>

VL_DEFINE_DEBUG_FUNCTIONS;

// ######################################################################

enum NodeFlag : uint8_t {
    T_SUSPENDEE = 1 << 0,  // Suspendable (due to dependence on another suspendable)
    T_SUSPENDER = 1 << 1,  // Suspendable (has timing control)
    T_ALLOCS_PROC = 1 << 2,  // Can allocate VlProcess
    T_FORCES_PROC = 1 << 3,  // Forces VlProcess allocation
    T_NEEDS_PROC = 1 << 4,  // Needs access to VlProcess if it's allocated
    T_HAS_PROC = 1 << 5,  // Has VlProcess argument in the signature
};

enum ForkType : uint8_t {
    F_NONE = 0,  // Not under a fork
    F_MIGHT_SUSPEND = 1 << 0,  // Fork might suspend the execution of current process
    F_MIGHT_NEED_PROC = 1 << 1,  // Fork might need a process (any fork really)
};

enum PropagationType : uint8_t {
    P_CALL = 1,  // Propagation through call to a function/task/method
    P_FORK = 2,  // Propagation due to fork's behavior
    P_SIGNATURE = 3,  // Propagation required to maintain C++ function's signature requirements
};

// Add timing flag to a node
static void addFlags(AstNode* const nodep, uint8_t flags) { nodep->user2Or(flags); }
// Check if a node has ALL of the expected flags set
static bool hasFlags(AstNode* const nodep, uint8_t flags) { return !(~nodep->user2() & flags); }

// ######################################################################
//  Detect nodes affected by timing and/or requiring a process

// An event variable can denote a different event on the next entry to a control. Identify
// written event storage once, so immutable module events retain static trigger scheduling.
class MutableEventHandles final : private VNVisitorConst {
    std::unordered_set<const AstVar*> m_written;

    void record(const AstVar* const varp) {
        AstNodeDType* dtypep = varp->dtypep()->skipRefp();
        while (VN_IS(dtypep, NodeArrayDType) || VN_IS(dtypep, DynArrayDType)
               || VN_IS(dtypep, QueueDType) || VN_IS(dtypep, AssocArrayDType)) {
            dtypep = dtypep->subDTypep()->skipRefp();
        }
        if (const AstBasicDType* const basicp = VN_CAST(dtypep, BasicDType)) {
            if (basicp->isEvent()) m_written.emplace(varp);
        }
    }
    void visit(AstFireEvent*) override {}  // Firing does not reassign the event handle.
    void visit(AstNodeVarRef* const nodep) override {
        if (nodep->access().isWriteOrRW()) record(nodep->varp());
    }
    void visit(AstMemberSel* const nodep) override {
        if (nodep->access().isWriteOrRW()) record(nodep->varp());
        iterateChildrenConst(nodep);
    }
    void visit(AstVar*) override {}
    void visit(AstNode* const nodep) override { iterateChildrenConst(nodep); }

public:
    explicit MutableEventHandles(AstNetlist* const netlistp) {
        if (v3Global.assignsEvents()) iterateConst(netlistp);
        V3Stats::addStat("Timing, assigned event storage", m_written.size());
    }
    static const AstVar* directStorage(const AstNodeExpr* exprp) {
        while (const AstArraySel* const selp = VN_CAST(exprp, ArraySel)) {
            if (!VN_IS(selp->bitp(), Const)) return nullptr;
            exprp = selp->fromp();
        }
        const AstNodeVarRef* const refp = VN_CAST(exprp, NodeVarRef);
        return refp ? refp->varp() : nullptr;
    }
    static bool hasRuntimeReceiver(const AstNode* const nodep) {
        const AstSenTree* const treep = VN_CAST(nodep, SenTree);
        if (!treep) return false;
        for (const AstSenItem* itemp = treep->sensesp(); itemp;
             itemp = VN_AS(itemp->nextp(), SenItem)) {
            if (itemp->edgeType() == VEdgeType::ET_EVENT && !directStorage(itemp->sensp())) {
                return true;
            }
        }
        return false;
    }
    bool needsCapture(const AstNode* const nodep) const {
        const AstSenTree* const treep = VN_CAST(nodep, SenTree);
        if (!treep) return false;
        for (const AstSenItem* itemp = treep->sensesp(); itemp;
             itemp = VN_AS(itemp->nextp(), SenItem)) {
            if (itemp->edgeType() != VEdgeType::ET_EVENT) continue;
            const AstVar* const varp = directStorage(itemp->sensp());
            if (!varp || m_written.count(varp)) return true;
        }
        return false;
    }
};

class TimingSuspendableVisitor final : public VNVisitor {
    // TYPES
    // Vertex of a dependency graph of suspendable nodes, e.g. if a node (process or task) is
    // suspendable, all its dependents should also be suspendable
    class DepVtx VL_NOT_FINAL : public V3GraphVertex {
        VL_RTTI_IMPL(DepVtx, V3GraphVertex)
        AstClass* const m_classp;  // Class associated with a method
        AstNode* const m_nodep;  // AST node represented by this graph vertex

        // ACCESSORS
        string name() const override {
            if (m_classp) {
                if (VN_IS(nodep(), CFunc)) {
                    return cvtToHex(nodep()) + ' ' + classp()->name() + "::" + nodep()->name();
                }
            }
            return cvtToHex(nodep()) + ' ' + nodep()->prettyTypeName();
        }
        FileLine* fileline() const override { return nodep()->fileline(); }

    public:
        // CONSTRUCTORS
        DepVtx(V3Graph* graphp, AstNode* nodep, AstClass* classp)
            : V3GraphVertex{graphp}
            , m_classp{classp}
            , m_nodep{nodep} {}
        ~DepVtx() override = default;

        // ACCESSORS
        virtual AstNode* nodep() const VL_MT_STABLE { return m_nodep; }
        virtual AstNode* classp() const VL_MT_STABLE { return m_classp; }
    };

    class SuspendDepVtx final : public DepVtx {
        VL_RTTI_IMPL(SuspendDepVtx, DepVtx)
        string dotColor() const override {
            if (hasFlags(nodep(), T_SUSPENDER)) return "red";
            if (hasFlags(nodep(), T_SUSPENDEE)) return "blue";
            return "black";
        }

    public:
        SuspendDepVtx(V3Graph* graphp, AstNode* nodep, AstClass* classp)
            : DepVtx{graphp, nodep, classp} {}
        ~SuspendDepVtx() override = default;
    };

    class NeedsProcDepVtx final : public DepVtx {
        VL_RTTI_IMPL(NeedsProcDepVtx, DepVtx)
        string dotColor() const override {
            if (hasFlags(nodep(), T_HAS_PROC)) return "blue";
            if (hasFlags(nodep(), T_NEEDS_PROC)) return "green";
            if (hasFlags(nodep(), T_FORCES_PROC)) return "red";
            return "black";
        }

    public:
        NeedsProcDepVtx(V3Graph* graphp, AstNode* nodep, AstClass* classp)
            : DepVtx{graphp, nodep, classp} {}
        ~NeedsProcDepVtx() override = default;
    };

    // NODE STATE
    //  AstClass::user1()                        -> bool.               Set true if the class
    //                                                                  member cache has been
    //                                                                  refreshed.
    //  Ast{NodeProcedure,CFunc,Begin}::user2()  -> int.                Set to >= T_SUSP if
    //                                                                  process/task suspendable
    //                                                                  and to T_PROC if it
    //                                                                  needs process metadata.
    //  Ast{NodeProcedure,CFunc,Begin}::user3()  -> DependencyVertex*.  Vertex in m_suspGraph
    //  Ast{NodeProcedure,CFunc,Begin}::user3()  -> DependencyVertex*.  Vertex in m_procGraph
    const VNUser3InUse m_user3InUse;
    const VNUser4InUse m_user4InUse;

    // STATE
    const MutableEventHandles& m_eventHandles;  // Event storage that can be reassigned
    bool m_captureImplicitEvent = false;  // Current active needs per-entry event capture
    VMemberMap m_memberMap;  // Member names cached for fast lookup
    AstClass* m_classp = nullptr;  // Current class
    AstNode* m_procp = nullptr;  // NodeProcedure/CFunc/Begin we're under
    uint8_t m_underFork = F_NONE;  // F_NONE or flags of a fork we are under
    V3Graph m_suspGraph;  // Dependency graph where a node is a dependency of another if it being
                          // suspendable makes the other node suspendable
    V3Graph m_procGraph;  // Dependency graph where a node is a dependency of another if it being
                          // suspendable makes the other node suspendable

    // METHODS
    // Get or create the dependency vertex for the given node
    DepVtx* getSuspendDepVtx(AstNode* const nodep) {
        AstClass* classp = nullptr;
        if (AstCFunc* funcp = VN_CAST(nodep, CFunc)) {
            if (funcp->scopep() && funcp->scopep()->modp()) {
                classp = VN_CAST(funcp->scopep()->modp(), Class);
            }
        }
        if (!nodep->user3p()) nodep->user3p(new SuspendDepVtx{&m_suspGraph, nodep, classp});
        return nodep->user3u().to<SuspendDepVtx*>();
    }
    DepVtx* getNeedsProcDepVtx(AstNode* const nodep) {
        AstClass* classp = nullptr;
        if (AstCFunc* funcp = VN_CAST(nodep, CFunc)) {
            if (funcp->scopep() && funcp->scopep()->modp()) {
                classp = VN_CAST(funcp->scopep()->modp(), Class);
            }
        }
        if (!nodep->user4p()) nodep->user4p(new NeedsProcDepVtx{&m_procGraph, nodep, classp});
        return nodep->user4u().to<NeedsProcDepVtx*>();
    }
    // Pass timing flag between nodes
    bool passFlag(const AstNode* from, AstNode* to, NodeFlag flag) {
        if ((from->user2() & flag) && !(to->user2() & flag)) {
            addFlags(to, flag);
            return true;
        }
        return false;
    }
    // Propagate flag to all nodes that depend on the given one
    void propagateFlags(DepVtx* const vxp, NodeFlag flag) {
        auto* const parentp = vxp->nodep();
        for (V3GraphEdge& edge : vxp->outEdges()) {
            auto* const depVxp = static_cast<DepVtx*>(edge.top());
            AstNode* const depp = depVxp->nodep();
            if (passFlag(parentp, depp, flag)) propagateFlags(depVxp, flag);
        }
    }
    template <typename T_Predicate>
    void propagateFlagsIf(DepVtx* const vxp, NodeFlag flag, T_Predicate p) {
        auto* const parentp = vxp->nodep();
        for (V3GraphEdge& edge : vxp->outEdges()) {
            auto* const depVxp = static_cast<DepVtx*>(edge.top());
            AstNode* const depp = depVxp->nodep();
            if (p(&edge) && passFlag(parentp, depp, flag)) propagateFlagsIf(depVxp, flag, p);
        }
    }
    template <typename T_Predicate>
    void propagateFlagsReversedIf(DepVtx* const vxp, NodeFlag flag, T_Predicate p) {
        auto* const parentp = vxp->nodep();
        for (V3GraphEdge& edge : vxp->inEdges()) {
            auto* const depVxp = static_cast<DepVtx*>(edge.fromp());
            AstNode* const depp = depVxp->nodep();
            if (p(&edge) && passFlag(parentp, depp, flag))
                propagateFlagsReversedIf(depVxp, flag, p);
        }
    }

    // VISITORS
    void visit(AstClass* nodep) override {
        UASSERT_OBJ(!m_classp, nodep, "Class under class");
        VL_RESTORER(m_classp);
        m_classp = nodep;
        iterateChildren(nodep);
    }
    void visit(AstActive* nodep) override {
        VL_RESTORER(m_captureImplicitEvent);
        m_captureImplicitEvent = m_eventHandles.needsCapture(nodep->sentreep());
        iterateChildren(nodep);
    }
    void visit(AstNodeProcedure* nodep) override {
        VL_RESTORER(m_procp);
        m_procp = nodep;
        if (VN_IS(nodep, Always) && m_captureImplicitEvent) {
            v3Global.setUsesTiming();
            addFlags(nodep, T_SUSPENDEE | T_SUSPENDER | T_NEEDS_PROC);
            getSuspendDepVtx(nodep);
        }
        getNeedsProcDepVtx(nodep);
        addFlags(nodep, T_ALLOCS_PROC);
        if (nodep->reactive()) { addFlags(nodep, T_FORCES_PROC | T_NEEDS_PROC); }
        if (VN_IS(nodep, Always)) {
            UINFO(9, "Always does " << (nodep->needProcess() ? "" : "NOT ") << "need process");
        }
        iterateChildren(nodep);
    }
    void visit(AstDisableFork* nodep) override {
        visit(static_cast<AstNode*>(nodep));
        addFlags(m_procp, T_FORCES_PROC | T_NEEDS_PROC);
    }
    void visit(AstWaitFork* nodep) override {
        visit(static_cast<AstNode*>(nodep));
        addFlags(m_procp, T_FORCES_PROC | T_NEEDS_PROC);
    }
    void visit(AstWait* nodep) override {
        UINFO(9, "suspendable-visit " << nodep);
        AstNodeExpr* const condp = V3Const::constifyEdit(nodep->condp());
        AstConst* const constp = VN_CAST(condp, Const);
        if (constp) {
            if (!nodep->fileline()->warnIsOff(V3ErrorCode::WAITCONST)) {
                condp->v3warn(WAITCONST, "Wait statement condition is constant");
            }
            if (!constp->isZero()) {
                // Remove AstWait before we track process as T_SUSPENDER
                if (AstNode* const stmtsp = nodep->stmtsp()) {
                    stmtsp->unlinkFrBackWithNext();
                    nodep->replaceWith(stmtsp);
                } else {
                    nodep->unlinkFrBack();
                }
                VL_DO_DANGLING(pushDeletep(nodep), nodep);
                return;
            }
        }
        v3Global.setUsesTiming();
        // A constant-false wait suspends forever via VlForever{vlProcess}, so the
        // enclosing process must be allocated a VlProcess handle
        const uint8_t forceProc = constp ? T_FORCES_PROC : 0;
        if (m_procp) addFlags(m_procp, T_SUSPENDEE | T_SUSPENDER | T_NEEDS_PROC | forceProc);
        iterateChildren(nodep);
    }
    void visit(AstAwaitObserved* nodep) override {
        v3Global.setUsesTiming();
        if (m_procp) {
            addFlags(m_procp, T_SUSPENDEE | T_SUSPENDER | T_FORCES_PROC | T_NEEDS_PROC);
        }
        iterateChildren(nodep);
    }
    void visit(AstCFunc* nodep) override {
        VL_RESTORER(m_procp);
        m_procp = nodep;
        // A consumer can make a library method need a VlProcess indirectly through a call to a
        // consumer-defined override.  That requirement propagates back through ordinary (not
        // only virtual) library methods and otherwise changes the precompiled library ABI from
        // one consumer to another.  A process handle is cheap to pass, so make the entire
        // reusable side conservative and project-independent.
        if (v3Global.opt.outputGroupsLibrary() > 0 && !nodep->dpiExportDispatcher()
            && !nodep->dpiImportPrototype() && !nodep->dpiImportWrapper() && nodep->scopep()
            && EmitCUtil::modInLibrary(nodep->scopep()->modp())) {
            nodep->setNeedProcess();
        }
        // V3Task gives reusable SV tasks a coroutine ABI even when their current body does
        // not suspend. Propagate that signature through callers and virtual overrides too.
        if (nodep->isCoroutine()) addFlags(nodep, T_SUSPENDEE);
        iterateChildren(nodep);
        if (nodep->needProcess()) addFlags(nodep, T_FORCES_PROC | T_NEEDS_PROC);
        DepVtx* const sVxp = getSuspendDepVtx(nodep);
        DepVtx* const pVxp = getNeedsProcDepVtx(nodep);
        if (!m_classp) return;

        // Go over overridden functions

        std::queue<AstClassExtends*> extends;
        if (m_classp->extendsp()) extends.push(m_classp->extendsp());

        while (!extends.empty()) {
            AstClassExtends* ext_list = extends.front();
            extends.pop();

            for (AstClassExtends* cextp = ext_list; cextp;
                 cextp = VN_AS(cextp->nextp(), ClassExtends)) {
                // TODO: It is possible that a methods the same name in the base class is not
                // actually overridden by our method. If this causes a problem, traverse to
                // the root of the inheritance hierarchy and check if the original method is
                // virtual or not.
                if (auto* const overriddenp
                    = VN_CAST(m_memberMap.findMember(cextp->classp(), nodep->name()), CFunc)) {
                    // Suspendability and process affects typing, so they propagate both ways
                    DepVtx* const overriddenSVxp = getSuspendDepVtx(overriddenp);
                    DepVtx* const overriddenPVxp = getNeedsProcDepVtx(overriddenp);
                    new V3GraphEdge{&m_suspGraph, sVxp, overriddenSVxp, P_SIGNATURE};
                    new V3GraphEdge{&m_suspGraph, overriddenSVxp, sVxp, P_SIGNATURE};
                    new V3GraphEdge{&m_procGraph, pVxp, overriddenPVxp, P_SIGNATURE};
                    new V3GraphEdge{&m_procGraph, overriddenPVxp, pVxp, P_SIGNATURE};
                } else {
                    AstClassExtends* more_extends = cextp->classp()->extendsp();
                    if (more_extends) extends.push(more_extends);
                }
            }
        }
    }
    void visit(AstNodeCCall* nodep) override {
        AstCFunc* const funcp = nodep->funcp();
        UASSERT_OBJ(funcp, nodep, "AstNodeCCall must have non-null funcp post-link");
        UASSERT_OBJ(m_procp, nodep, "AstNodeCCall must be inside a procedure/CFunc/Begin");

        UINFO(9, "V3Timing: Processing CCall to " << funcp->name() << " in dependency graph\n");
        new V3GraphEdge{&m_suspGraph, getSuspendDepVtx(funcp), getSuspendDepVtx(m_procp), P_CALL};

        new V3GraphEdge{&m_procGraph, getNeedsProcDepVtx(funcp), getNeedsProcDepVtx(m_procp),
                        P_CALL};

        iterateChildren(nodep);
    }
    void visit(AstBegin* nodep) override {
        VL_RESTORER(m_procp);
        VL_RESTORER(m_underFork);

        if (!m_underFork || (m_underFork & F_MIGHT_SUSPEND))
            new V3GraphEdge{&m_suspGraph, getSuspendDepVtx(nodep), getSuspendDepVtx(m_procp),
                            m_underFork ? P_FORK : P_CALL};

        new V3GraphEdge{&m_procGraph, getNeedsProcDepVtx(nodep), getNeedsProcDepVtx(m_procp),
                        P_CALL};

        if (m_underFork) addFlags(nodep, T_NEEDS_PROC | T_ALLOCS_PROC);
        // Earlier lowering passes may insert code that directly references vlProcess without
        // adding another timing-control node. Honor that explicit requirement when building the
        // process dependency graph so awaits in the same branch retain the process handle.
        if (nodep->needProcess()) addFlags(nodep, T_FORCES_PROC | T_NEEDS_PROC);

        m_procp = nodep;
        m_underFork = 0;
        iterateChildren(nodep);
    }
    void visit(AstFork* nodep) override {
        UINFO(9, "suspendable-visit " << nodep);
        VL_RESTORER(m_underFork);

        v3Global.setUsesTiming();  // Even if there are no event controls, we have to set this flag
                                   // so that transformForks() in V3SchedTiming gets called and
                                   // removes all forks and begins
        if (nodep->isTimingControl() && m_procp) {
            addFlags(m_procp, T_SUSPENDEE | T_SUSPENDER);
            m_underFork |= F_MIGHT_SUSPEND;
        }
        // Immediate-start forks are used for deferred assertion reports.  The child must keep
        // the executing process as its parent so process flush points can cancel pending reports.
        if (nodep->deferredParent() && m_procp) {
            addFlags(m_procp, T_FORCES_PROC | T_NEEDS_PROC);
        }
        m_underFork |= F_MIGHT_NEED_PROC;
        iterateChildren(nodep);
    }
    void visit(AstAssignDly* nodep) override {
        if (!VN_IS(m_procp, NodeProcedure)) v3Global.setUsesTiming();
        visit(static_cast<AstNode*>(nodep));
    }
    void visit(AstAssignW* nodep) override {
        if (nodep->timingControlp()) v3Global.setUsesTiming();
        // Containing process will not suspend, don't mark it
    }
    void visit(AstSenItem* nodep) override {
        // A dynamic event expression such as `object.ev` must be captured as a shared event
        // handle when its control is entered.  Enable assignable event representation before
        // TimingControlVisitor creates that capture, even if the source contains no explicit
        // event-variable assignment that V3Width would otherwise detect.
        if (nodep->edgeType() == VEdgeType::ET_EVENT && !VN_IS(nodep->sensp(), VarRef)) {
            v3Global.setAssignsEvents();
        }
        iterateChildren(nodep);
    }
    void visit(AstNode* nodep) override {
        if (nodep->isTimingControl()) {
            v3Global.setUsesTiming();
            if (m_procp) addFlags(m_procp, T_SUSPENDEE | T_SUSPENDER | T_NEEDS_PROC);
        }
        iterateChildren(nodep);
    }

    //--------------------
    void visit(AstVar*) override {}  // Accelerate

public:
    // CONSTRUCTORS
    TimingSuspendableVisitor(AstNetlist* const nodep, const MutableEventHandles& eventHandles)
        : m_eventHandles{eventHandles} {
        iterate(nodep);
        if (v3Global.opt.outputGroupsLibrary() > 0) {
            // A library ABI keeps process arguments even for methods with no live callers.
            // Preserve that signature on every override before reducing the dependency graph;
            // allocation-path propagation alone cannot reach unused project overrides.
            for (V3GraphVertex& vtx : m_procGraph.vertices()) {
                DepVtx& depVtx = static_cast<DepVtx&>(vtx);
                AstCFunc* const funcp = VN_CAST(depVtx.nodep(), CFunc);
                if (!funcp || !funcp->needProcess()) continue;
                addFlags(funcp, T_HAS_PROC);
                propagateFlagsIf(&depVtx, T_HAS_PROC, [](const V3GraphEdge* edgep) {
                    return edgep->weight() == P_SIGNATURE;
                });
            }
        }
        m_suspGraph.removeTransitiveEdges();
        m_procGraph.removeTransitiveEdges();
        // Propagate suspendability
        for (V3GraphVertex& vtx : m_suspGraph.vertices()) {
            DepVtx& depVtx = static_cast<DepVtx&>(vtx);
            if (hasFlags(depVtx.nodep(), T_SUSPENDEE)) propagateFlags(&depVtx, T_SUSPENDEE);
        }
        if (dumpGraphLevel() >= 6) m_suspGraph.dumpDotFilePrefixed("timing_deps");

        // Propagate T_HAS_PROCESS
        for (V3GraphVertex& vtx : m_procGraph.vertices()) {
            DepVtx& depVtx = static_cast<DepVtx&>(vtx);
            // Find processes that'll allocate VlProcess
            if (hasFlags(depVtx.nodep(), T_FORCES_PROC)) {
                propagateFlagsIf(&depVtx, T_FORCES_PROC, [&](const V3GraphEdge* e) -> bool {
                    return !hasFlags(static_cast<DepVtx*>(e->fromp())->nodep(), T_ALLOCS_PROC);
                });
            }
            // Mark nodes on paths between processes and statements that use VlProcess
            if (hasFlags(depVtx.nodep(), T_NEEDS_PROC)) {
                propagateFlagsIf(&depVtx, T_NEEDS_PROC, [&](const V3GraphEdge* e) -> bool {
                    return !hasFlags(static_cast<DepVtx*>(e->top())->nodep(), T_ALLOCS_PROC);
                });
            }
        }
        for (V3GraphVertex& vtx : m_procGraph.vertices()) {
            DepVtx& depVtx = static_cast<DepVtx&>(vtx);
            // Mark nodes that will be emitted with a VlProcess argument
            if (hasFlags(depVtx.nodep(), T_ALLOCS_PROC | T_FORCES_PROC)) {
                addFlags(depVtx.nodep(), T_HAS_PROC);
                propagateFlagsReversedIf(&depVtx, T_HAS_PROC, [&](const V3GraphEdge* e) -> bool {
                    return hasFlags(static_cast<DepVtx*>(e->fromp())->nodep(), T_NEEDS_PROC);
                });
            }
        }
        if (dumpGraphLevel() >= 6) m_procGraph.dumpDotFilePrefixed("proc_deps");
    }
    ~TimingSuspendableVisitor() override = default;
};

// ######################################################################
//  Transform nodes affected by timing

class DynamicSampleCollector final : public VNVisitor {
    // STATE
    const std::function<AstVarScope*(AstSampled*)> m_makeTempp;
    std::vector<AstNodeStmt*>& m_updates;

    static bool needsDynamicStorage(const AstSampled* nodep) {
        bool dynamic = false;
        nodep->exprp()->foreach([&](const AstVarRef* const refp) {
            const AstVarScope* const vscp = refp->varScopep();
            if (vscp && VN_IS(vscp->scopep()->modp(), Class)) dynamic = true;
        });
        return dynamic;
    }

    void visit(AstSampled* nodep) override {
        if (!needsDynamicStorage(nodep)) {
            iterateChildren(nodep);
            return;
        }
        FileLine* const flp = nodep->fileline();
        AstVarScope* const sampleVscp = m_makeTempp(nodep);
        AstNodeExpr* const exprp = VN_AS(nodep->exprp()->unlinkFrBack(), NodeExpr);
        m_updates.push_back(
            new AstAssign{flp, new AstVarRef{flp, sampleVscp, VAccess::WRITE}, exprp});
        nodep->replaceWith(new AstVarRef{flp, sampleVscp, VAccess::READ});
        VL_DO_DANGLING(pushDeletep(nodep), nodep);
    }
    // A later timing control owns the samples in its continuation.
    void visit(AstEventControl* nodep) override {}
    void visit(AstCAwait* nodep) override {}
    void visit(AstNode* nodep) override { iterateChildren(nodep); }

public:
    DynamicSampleCollector(AstNode* nodep,
                           const std::function<AstVarScope*(AstSampled*)>& makeTempp,
                           std::vector<AstNodeStmt*>& updates)
        : m_makeTempp{makeTempp}
        , m_updates{updates} {
        iterate(nodep);
    }
};

class TimingControlVisitor final : public VNVisitor {
    // NODE STATE
    //  Ast{Always,NodeCCall,Fork,NodeAssign}::user1()  -> bool.         Set true if the node has
    //                                                                   been processed.
    //  AstAssignW::user1()                             -> bool.         Set true if the assignment
    //                                                                   represents the net delay
    //  AstSenTree::user1()                             -> AstVarScope*. Trigger scheduler assigned
    //                                                                   to this sentree
    //  Ast{NodeProcedure,CFunc,Begin}::user2()         -> bool.         Set true if process/task
    //                                                                   is suspendable
    //  Ast{EventControl}::user2()                      -> bool.         Set true if event control
    //                                                                   should immediately be
    //                                                                   committed
    //  AstSenTree::user2()                             -> AstCExpr*.    Debug info passed to the
    //                                                                   timing schedulers
    // const VNUser1InUse m_user1InUse;      (Allocated for use in SuspendableVisitor)
    // const VNUser2InUse m_user2InUse;      (Allocated for use in SuspendableVisitor)

    // STATE
    // Current context
    const MutableEventHandles& m_eventHandles;  // Shared immutable assignment analysis
    AstNetlist* const m_netlistp;  // Root node
    AstScope* const m_scopeTopp = m_netlistp->topScopep()->scopep();  // Scope at the top
    AstClass* m_classp = nullptr;  // Current class
    AstScope* m_scopep = nullptr;  // Current scope
    AstActive* m_activep = nullptr;  // Current active
    AstNode* m_procp = nullptr;  // NodeProcedure/CFunc/Begin we're under
    bool m_hasProcess = false;  // True if current scope has a VlProcess handle available
    bool m_reactiveRegion = false;  // Current process executes in the Reactive region
    int m_forkCnt = 0;  // Number of forks inside a module
    bool m_underJumpBlock = false;  // True if we are inside of a jump-block
    bool m_underProcedure = false;  // True if we are under an always or initial
    bool m_underIfaceCFunc = false;  // True if we are under a CFunc owned by an interface scope
    bool m_hasStaticZeroDelay = false;  // True if we have a static #0 delay
    std::vector<FileLine*> m_unknownDelayFlps;  // Locations of AstDelay with non-constant value

    // Unique names
    V3UniqueNames m_dlyforkNames{"__Vdlyfork"};  // Names for temp AssignW vars
    V3UniqueNames m_contAsgnTmpNames{"__VassignWtmp"};  // Names for temp AssignW vars
    V3UniqueNames m_contAsgnGenNames{"__VassignWgen"};  // Continuous assign generation name
                                                        // generator
    V3UniqueNames m_intraValueNames{"__Vintraval"};  // Intra assign delay value var names
    V3UniqueNames m_intraIndexNames{"__Vintraidx"};  // Intra assign delay index var names
    V3UniqueNames m_intraLsbNames{"__Vintralsb"};  // Intra assign delay LSB var names
    V3UniqueNames m_intraHandleNames{"__Vintrahandle"};  // Intra assign delay handle var names
    V3UniqueNames m_intraCondNames{"__Vintracond"};  // Intra assign delay LHS guard names
    V3UniqueNames m_trigSchedNames{"__VtrigSched"};  // Trigger scheduler name generator
    V3UniqueNames m_dynTrigNames{"__VdynTrigger"};  // Dynamic trigger name generator
    V3UniqueNames m_dynSampleNames{"__VdynSample"};  // Dynamic sampled-value name generator
    V3UniqueNames m_dynEventNames{"__VdynEvent"};  // Dynamic event-handle name generator

    // DTypes
    AstBasicDType* m_forkDtp = nullptr;  // Fork variable type
    AstBasicDType* m_trigSchedDtp = nullptr;  // Trigger scheduler type

    // Timing-related globals
    AstVarScope* m_delaySchedp = nullptr;  // Global delay scheduler
    AstVarScope* m_dynamicSchedp = nullptr;  // Global dynamic trigger scheduler
    AstVarScope* m_dynamicEventSchedp = nullptr;  // Event-only dynamic trigger scheduler
    AstVarScope* m_processSchedp = nullptr;  // Global Active-region process scheduler
    AstVarScope* m_observedSchedp = nullptr;  // Global Observed-region process scheduler
    AstVarScope* m_reactiveSchedp = nullptr;  // Global Reactive-region scheduler
    AstSenTree* m_delaySensesp = nullptr;  // Domain to trigger if a delayed coroutine is resumed
    AstSenTree* m_dynamicSensesp = nullptr;  // Domain to trigger if a dynamic trigger is set
    AstSenTree* m_dynamicEventSensesp = nullptr;  // Event-only dynamic trigger domain

    // Other
    SenTreeFinder m_finder{m_netlistp};  // Sentree finder and uniquifier
    SenExprBuilder* m_senExprBuilderp = nullptr;  // Sens expression builder for current m_scope

    // Stats
    size_t m_statZeroDelays = 0;  // Number of statically known #0 delays
    size_t m_statConstDelays = 0;  // Number of statically known #const (non-zero) delays
    size_t m_statVariableDelays = 0;  // Number of delays with value unknown at compile time
    size_t m_statDynamicMemberNbas = 0;  // Number of dynamically targeted member NBAs
    size_t m_statDynamicTriggers = 0;  // Number of dynamic event controls
    size_t m_statDynamicDirectEvents = 0;  // Direct named events using event scheduler
    size_t m_statDynamicSampledEvents = 0;  // Direct events kept general for $sampled
    size_t m_statDynamicComplexEvents = 0;  // Named events with runtime receiver or index
    size_t m_statDynamicPredicates = 0;  // Dynamic controls that are not named-event-only
    size_t m_statStaticFourstateEdges = 0;  // Internal four-state edge precalculations made static

    // METHODS
    string temporaryName(V3UniqueNames& names, const AstNode* const nodep) const {
        return v3Global.opt.outputGroupsLibrary() > 0 ? names.getStable(nodep) : names.get(nodep);
    }

    // Return the outermost member whose receiver identifies a runtime-selected target.
    static AstMemberSel* dynamicMemberLvaluep(AstNodeExpr* exprp) {
        while (exprp) {
            if (AstSel* const selp = VN_CAST(exprp, Sel)) {
                exprp = selp->fromp();
            } else if (AstNodeSel* const selp = VN_CAST(exprp, NodeSel)) {
                exprp = selp->fromp();
            } else if (AstStructSel* const selp = VN_CAST(exprp, StructSel)) {
                exprp = selp->fromp();
            } else if (AstResizeLValue* const resizep = VN_CAST(exprp, ResizeLValue)) {
                exprp = resizep->lhsp();
            } else if (AstExprStmt* const stmtp = VN_CAST(exprp, ExprStmt)) {
                exprp = stmtp->resultp();
            } else if (AstCond* const condp = VN_CAST(exprp, Cond)) {
                if (AstMemberSel* const memberp = dynamicMemberLvaluep(condp->thenp())) {
                    return memberp;
                }
                exprp = condp->elsep();
            } else if (AstCMethodHard* const methodp = VN_CAST(exprp, CMethodHard)) {
                if (methodp->method() != VCMethod::ARRAY_AT_WRITE
                    && methodp->method() != VCMethod::DYN_AT_WRITE_APPEND
                    && methodp->method() != VCMethod::DYN_AT_WRITE_APPEND_BACK) {
                    return nullptr;
                }
                exprp = methodp->fromp();
            } else if (AstMemberSel* const memberp = VN_CAST(exprp, MemberSel)) {
                if (memberp->fromp()->isClassHandleValue()) return memberp;
                if (const AstIfaceRefDType* const ifacep
                    = VN_CAST(memberp->fromp()->dtypep()->skipRefp(), IfaceRefDType)) {
                    if (ifacep->isVirtual()) return memberp;
                }
                exprp = memberp->fromp();
            } else {
                return nullptr;
            }
        }
        return nullptr;
    }

    enum class EventSensitivityKind : uint8_t { NOT_EVENT, DIRECT_EVENT, COMPLEX_EVENT };

    static EventSensitivityKind eventSensitivityKind(const AstSenTree* sentreep) {
        bool found = false;
        bool complex = false;
        for (const AstSenItem* itemp = sentreep->sensesp(); itemp;
             itemp = VN_AS(itemp->nextp(), SenItem)) {
            if (itemp->edgeType() != VEdgeType::ET_EVENT) {
                return EventSensitivityKind::NOT_EVENT;
            }
            // Distinguish direct storage from an event reached through a runtime receiver or
            // index for statistics.  Both forms bind the denoted event when control is entered;
            // the distinction does not change that language semantic.
            if (!VN_IS(itemp->sensp(), VarRef)) complex = true;
            found = true;
        }
        if (!found) return EventSensitivityKind::NOT_EVENT;
        return complex ? EventSensitivityKind::COMPLEX_EVENT
                       : EventSensitivityKind::DIRECT_EVENT;
    }

    // Transform an assignment with an intra timing control into a timing control with the
    // assignment under it
    AstNode* factorOutTimingControl(AstNodeAssign* nodep) const {
        AstNode* stmtp = nodep;
        AstNode* const controlp = nodep->timingControlp();
        if (AstDelay* const delayp = VN_CAST(controlp, Delay)) {
            stmtp->replaceWith(delayp->unlinkFrBack());
            delayp->addStmtsp(stmtp);
            stmtp = delayp;
        } else if (AstSenTree* const sentreep = VN_CAST(controlp, SenTree)) {
            AstEventControl* const eventControlp
                = new AstEventControl{sentreep->fileline(), sentreep->unlinkFrBack(), nullptr};
            stmtp->replaceWith(eventControlp);
            eventControlp->addStmtsp(stmtp);
            stmtp = eventControlp;
        } else if (AstBegin* const beginp = VN_CAST(controlp, Begin)) {
            // Begin from V3AssertPre
            stmtp->replaceWith(beginp->unlinkFrBack());
            beginp->addStmtsp(stmtp);
            stmtp = beginp;
        }
        return stmtp == nodep ? nullptr : stmtp;
    }
    // Calculate the factor to scale delays by
    double calculateTimescaleFactor(AstNode* nodep, VTimescale timeunit) const {
        UASSERT_OBJ(!timeunit.isNone(), nodep, "timenunit must be set");
        const int scalePowerOfTen
            = timeunit.powerOfTen() - m_netlistp->timeprecision().powerOfTen();
        return std::pow(10.0, scalePowerOfTen);
    }
    static bool staticallyNonZeroDelay(const AstNodeExpr* valuep) {
        if (const AstConst* const constp = VN_CAST(valuep, Const)) return !constp->isZero();
        if (const AstCond* const condp = VN_CAST(valuep, Cond)) {
            return staticallyNonZeroDelay(condp->thenp())
                   && staticallyNonZeroDelay(condp->elsep());
        }
        if (const AstMul* const mulp = VN_CAST(valuep, Mul)) {
            const AstConst* const lhsConstp = VN_CAST(mulp->lhsp(), Const);
            const AstConst* const rhsConstp = VN_CAST(mulp->rhsp(), Const);
            if (lhsConstp && !lhsConstp->isZero()) return staticallyNonZeroDelay(mulp->rhsp());
            if (rhsConstp && !rhsConstp->isZero()) return staticallyNonZeroDelay(mulp->lhsp());
        }
        return false;
    }
    // Creates the global delay scheduler variable
    AstVarScope* getCreateDelayScheduler() {
        if (m_delaySchedp) return m_delaySchedp;
        auto* const dlySchedDtp = new AstBasicDType{
            m_scopeTopp->fileline(), VBasicDTypeKwd::DELAY_SCHEDULER, VSigning::UNSIGNED};
        m_netlistp->typeTablep()->addTypesp(dlySchedDtp);
        m_delaySchedp = m_scopeTopp->createTemp("__VdlySched", dlySchedDtp);
        m_delaySchedp->varp()->isInternal(true);
        // Delay scheduler has to be accessible from top
        m_delaySchedp->varp()->sigPublic(true);
        m_netlistp->delaySchedulerp(m_delaySchedp->varp());
        return m_delaySchedp;
    }
    // Creates the delay sentree
    AstSenTree* getCreateDelaySenTree() {
        if (m_delaySensesp) return m_delaySensesp;
        FileLine* const flp = m_scopeTopp->fileline();
        auto* const awaitingCurrentTimep
            = new AstCMethodHard{flp, new AstVarRef{flp, getCreateDelayScheduler(), VAccess::READ},
                                 VCMethod::SCHED_AWAITING_CURRENT_TIME};
        awaitingCurrentTimep->dtypeSetBit();
        m_delaySensesp
            = new AstSenTree{flp, new AstSenItem{flp, VEdgeType::ET_TRUE, awaitingCurrentTimep}};
        m_netlistp->topScopep()->addSenTreesp(m_delaySensesp);
        return m_delaySensesp;
    }
    // Creates the global dynamic trigger scheduler variable
    AstVarScope* getCreateDynamicTriggerScheduler(bool eventOnly = false) {
        AstVarScope*& schedulerp = eventOnly ? m_dynamicEventSchedp : m_dynamicSchedp;
        if (schedulerp) return schedulerp;
        auto* const dynSchedDtp
            = new AstBasicDType{m_scopeTopp->fileline(), VBasicDTypeKwd::DYNAMIC_TRIGGER_SCHEDULER,
                                VSigning::UNSIGNED};
        m_netlistp->typeTablep()->addTypesp(dynSchedDtp);
        schedulerp = m_scopeTopp->createTemp(eventOnly ? "__VdynEventSched" : "__VdynSched",
                                             dynSchedDtp);
        schedulerp->varp()->isInternal(true);
        return schedulerp;
    }
    // Creates the scheduler that owns module/interface coroutines awaiting the Active region
    AstVarScope* getCreateProcessScheduler() {
        if (m_processSchedp) return m_processSchedp;
        AstCDType* const dtypep = new AstCDType{m_scopeTopp->fileline(), "VlProcessScheduler"};
        m_netlistp->typeTablep()->addTypesp(dtypep);
        m_processSchedp = m_scopeTopp->createTemp("__VprocessSched", dtypep);
        m_processSchedp->varp()->isInternal(true);
        m_netlistp->processSchedulerp(m_processSchedp);
        return m_processSchedp;
    }
    // Creates the scheduler for deferred assertions awaiting the Observed region
    AstVarScope* getCreateObservedScheduler() {
        if (m_observedSchedp) return m_observedSchedp;
        AstCDType* const dtypep = new AstCDType{m_scopeTopp->fileline(), "VlProcessScheduler"};
        m_netlistp->typeTablep()->addTypesp(dtypep);
        m_observedSchedp = m_scopeTopp->createTemp("__VobservedSched", dtypep);
        m_observedSchedp->varp()->isInternal(true);
        m_netlistp->observedSchedulerp(m_observedSchedp);
        return m_observedSchedp;
    }
    // Creates the scheduler that owns coroutines awaiting the Reactive region
    AstVarScope* getCreateReactiveScheduler() {
        if (m_reactiveSchedp) return m_reactiveSchedp;
        AstCDType* const dtypep = new AstCDType{m_scopeTopp->fileline(), "VlProcessScheduler"};
        m_netlistp->typeTablep()->addTypesp(dtypep);
        m_reactiveSchedp = m_scopeTopp->createTemp("__VreactiveSched", dtypep);
        m_reactiveSchedp->varp()->isInternal(true);
        m_netlistp->reactiveSchedulerp(m_reactiveSchedp);
        return m_reactiveSchedp;
    }
    template <typename T_Node>
    void addProcessScheduler(T_Node* nodep) {
        AstCStmt* const schedulerp = new AstCStmt{nodep->fileline()};
        schedulerp->add("vlProcess->schedulerp(&");
        schedulerp->add(new AstVarRef{nodep->fileline(),
                                      m_reactiveRegion ? getCreateReactiveScheduler()
                                                       : getCreateProcessScheduler(),
                                      VAccess::READ});
        schedulerp->add(");");
        if (nodep->stmtsp()) {
            nodep->stmtsp()->addHereThisAsNext(schedulerp);
        } else {
            nodep->addStmtsp(schedulerp);
        }
    }
    // Creates the dynamic trigger sentree
    AstSenTree* getCreateDynamicTriggerSenTree(bool eventOnly = false) {
        AstSenTree*& sensesp = eventOnly ? m_dynamicEventSensesp : m_dynamicSensesp;
        if (sensesp) return sensesp;
        FileLine* const flp = m_scopeTopp->fileline();
        auto* const awaitingCurrentTimep = new AstCMethodHard{
            flp, new AstVarRef{flp, getCreateDynamicTriggerScheduler(eventOnly), VAccess::READ},
            VCMethod::SCHED_EVALUATE};
        if (eventOnly) {
            awaitingCurrentTimep->addPinsp(new AstCExpr{
                flp, AstCExpr::Pure{}, "vlSymsp->eventGeneration()", 64});
        }
        awaitingCurrentTimep->dtypeSetBit();
        sensesp
            = new AstSenTree{flp, new AstSenItem{flp, VEdgeType::ET_TRUE, awaitingCurrentTimep}};
        m_netlistp->topScopep()->addSenTreesp(sensesp);
        return sensesp;
    }
    // Creates the event variable to trigger in NBA region
    AstEventControl* createNbaEventControl(FileLine* flp) {
        if (!m_netlistp->nbaEventp()) {
            auto* const nbaEventDtp = new AstBasicDType{m_scopeTopp->fileline(),
                                                        VBasicDTypeKwd::EVENT, VSigning::UNSIGNED};
            m_netlistp->typeTablep()->addTypesp(nbaEventDtp);
            m_netlistp->nbaEventp(m_scopeTopp->createTemp("__VnbaEvent", nbaEventDtp));
            m_netlistp->nbaEventp()->varp()->isInternal(true);
            v3Global.setHasEvents();
        }
        return new AstEventControl{
            flp,
            new AstSenTree{
                flp, new AstSenItem{flp, VEdgeType::ET_EVENT,
                                    new AstVarRef{flp, m_netlistp->nbaEventp(), VAccess::READ}}},
            nullptr};
    }
    // Creates the variable that, if set, causes the NBA event to be triggered
    AstAssign* createNbaEventTriggerAssignment(FileLine* flp) {
        if (!m_netlistp->nbaEventTriggerp()) {
            m_netlistp->nbaEventTriggerp(m_scopeTopp->createTemp("__VnbaEventTrigger", 1));
            m_netlistp->nbaEventTriggerp()->varp()->isInternal(true);
        }
        return new AstAssign{flp,
                             new AstVarRef{flp, m_netlistp->nbaEventTriggerp(), VAccess::WRITE},
                             new AstConst{flp, AstConst::BitTrue{}}};
    }
    // Returns true if we are under a class or interface function, or the tree references locals.
    // These are cases where static, globally-evaluated triggers are not suitable.
    bool needDynamicTrigger(AstNode* const nodep) const {
        return m_classp || m_underIfaceCFunc || m_eventHandles.needsCapture(nodep)
               || nodep->exists([](AstNode* const nodep) {
            if (AstNodeVarRef* varp = VN_CAST(nodep, NodeVarRef)) {
                return varp->varp()->isFuncLocal();
            }
            return !nodep->isPure();
        });
    }
    // Returns true when four-state lowering is the only reason a sensitivity is impure.  Such
    // expressions write only compiler temporaries while calculating an exact 0/1/X/Z edge
    // signature, so the ordinary static trigger evaluator can safely own the calculation.
    bool canStaticallyScheduleFourstateEdge(const AstSenTree* const sentreep) const {
        if (m_classp || m_underIfaceCFunc) return false;
        if (sentreep->exists([](const AstNodeVarRef* const refp) {
                return refp->varp()->isFuncLocal();
            })) {
            return false;
        }
        bool foundFourstatePrecalc = false;
        for (const AstSenItem* itemp = sentreep->sensesp(); itemp;
             itemp = VN_AS(itemp->nextp(), SenItem)) {
            if (itemp->sensp()->isPure()) continue;
            if (!itemp->fourStateEdge()) return false;
            const AstExprStmt* const exprp = VN_CAST(itemp->sensp(), ExprStmt);
            if (!exprp || !exprp->stmtsp() || !exprp->resultp()->isPure()) return false;
            for (const AstNode* stmtp = exprp->stmtsp(); stmtp; stmtp = stmtp->nextp()) {
                const AstAssign* const assignp = VN_CAST(stmtp, Assign);
                if (!assignp || !assignp->rhsp()->isPure()) return false;
                const AstVarRef* const refp = VN_CAST(assignp->lhsp(), VarRef);
                if (!refp || !refp->varp()->isTemp() || refp->varp()->isFuncLocal()) return false;
            }
            foundFourstatePrecalc = true;
        }
        return foundFourstatePrecalc;
    }
    // Creates a trigger scheduler variable
    AstVarScope* getCreateTriggerSchedulerp(AstSenTree* const sentreep) {
        if (!sentreep->user1p()) {
            if (!m_trigSchedDtp) {
                m_trigSchedDtp
                    = new AstBasicDType{m_scopeTopp->fileline(), VBasicDTypeKwd::TRIGGER_SCHEDULER,
                                        VSigning::UNSIGNED};
                m_netlistp->typeTablep()->addTypesp(m_trigSchedDtp);
            }
            AstVarScope* const trigSchedp
                = m_scopeTopp->createTemp(m_trigSchedNames.get(sentreep), m_trigSchedDtp);
            trigSchedp->varp()->isInternal(true);
            sentreep->user1p(trigSchedp);
        }
        return VN_AS(sentreep->user1p(), VarScope);
    }
    // Creates a string describing the sentree
    AstCExpr* createEventDescription(AstSenTree* const sentreep) const {
        if (!sentreep->user2p()) {
            std::stringstream ss;
            ss << '"';
            // Internal task bodies are cloned once per elaborated instance before timing
            // lowering.  A fully-qualified sensitivity description makes otherwise identical
            // coroutine bodies differ only by their instance names and prevents V3Combine from
            // sharing them.  The description is diagnostic-only, so retain the expression while
            // spelling scoped variables relative to the task body.
            if (const AstCFunc* const funcp = VN_CAST(m_procp, CFunc);
                funcp && funcp->internalFTask()) {
                AstSenTree* const relativep = sentreep->cloneTree(true);
                relativep->foreach([](AstVarRef* const refp) { refp->varScopep(nullptr); });
                V3EmitV::verilogForTree(relativep, ss);
                VL_DO_DANGLING(relativep->deleteTree(), relativep);
            } else {
                V3EmitV::verilogForTree(sentreep, ss);
            }
            ss << '"';
            // possibly a multiline string
            std::string comment = ss.str();
            std::replace(comment.begin(), comment.end(), '\n', ' ');
            AstCExpr* const commentp = new AstCExpr{sentreep->fileline(), comment};
            commentp->dtypeSetString();
            sentreep->user2p(commentp);
            return commentp;
        }
        return VN_AS(sentreep->user2p(), CExpr)->cloneTree(false);
    }
    // Adds debug info to a hardcoded method call
    void addDebugInfo(AstCMethodHard* const methodp) const {
        FileLine* const flp = methodp->fileline();
        const bool protectIds = v3Global.opt.protectIds();
        AstCExpr* const ap
            = new AstCExpr{flp, protectIds ? "VL_UNKNOWN" : '"' + flp->filenameEsc() + '"'};
        ap->dtypeSetString();
        methodp->addPinsp(ap);
        AstCExpr* const bp = new AstCExpr{flp, protectIds ? "0" : cvtToStr(flp->lineno())};
        bp->dtypeSetString();
        methodp->addPinsp(bp);
    }
    // Adds debug info to a trigSched.trigger() call
    void addEventDebugInfo(AstCMethodHard* const methodp, AstSenTree* const sentreep) const {
        if (v3Global.opt.protectIds()) {
            FileLine* const flp = sentreep->fileline();
            AstCExpr* const descp = new AstCExpr{flp, "VL_UNKNOWN"};
            descp->dtypeSetString();
            methodp->addPinsp(descp);
            addDebugInfo(methodp);
            return;
        }
        methodp->addPinsp(createEventDescription(sentreep));
        addDebugInfo(methodp);
    }
    // Adds process pointer to a hardcoded method call
    void addProcessInfo(AstCMethodHard* const methodp) const {
        FileLine* const flp = methodp->fileline();
        AstCExpr* const ap
            = new AstCExpr{flp, (m_procp && m_hasProcess) ? "vlProcess" : "nullptr"};
        methodp->addPinsp(ap);
    }
    // Creates the fork handle type and returns it
    AstBasicDType* getCreateForkSyncDTypep() {
        if (m_forkDtp) return m_forkDtp;
        m_forkDtp = new AstBasicDType{m_scopeTopp->fileline(), VBasicDTypeKwd::FORK_SYNC,
                                      VSigning::UNSIGNED};
        m_netlistp->typeTablep()->addTypesp(m_forkDtp);
        return m_forkDtp;
    }
    // Move `nodep` into `AstCLocalScope`.
    AstCLocalScope* addCLocalScope(FileLine* const flp, AstNode* const nodep) const {
        if (!nodep) return nullptr;
        VNRelinker handle;
        nodep->unlinkFrBack(&handle);
        AstCLocalScope* const cscopep = new AstCLocalScope{flp, nodep};
        handle.relink(cscopep);
        return cscopep;
    }
    // Create a temp variable and optionally put it before the specified node (mark local if so)
    AstVarScope* createTemp(FileLine* const flp, const std::string& name,
                            AstNodeDType* const dtypep, AstNode* const insertBeforep = nullptr) {
        AstVar* varp;
        if (insertBeforep) {
            varp = new AstVar{flp, VVarType::BLOCKTEMP, name, dtypep};
            varp->funcLocal(true);
            insertBeforep->addHereThisAsNext(varp);
        } else {
            varp = new AstVar{flp, VVarType::MODULETEMP, name, dtypep};
            m_scopep->modp()->addStmtsp(varp);
        }
        AstVarScope* vscp = new AstVarScope{flp, m_scopep, varp};
        m_scopep->addVarsp(vscp);
        return vscp;
    }
    // Add a done() call on the fork sync
    void addForkDone(AstBegin* const beginp, AstVarScope* const forkVscp) const {
        FileLine* const flp = beginp->fileline();
        auto* const donep = new AstCMethodHard{
            beginp->fileline(), new AstVarRef{flp, forkVscp, VAccess::WRITE}, VCMethod::FORK_DONE};
        donep->dtypeSetVoid();
        addDebugInfo(donep);
        beginp->addStmtsp(donep->makeStmt());
    }
    static bool hasDisableQueuePushSelfPrefix(AstBegin* const beginp) {
        // LinkJump prepends disable-by-name registration as:
        //   __VprocessQueue_*.push_back(std::process::self())
        // V3LiftExpr lifts std::process::self() into an assignment to a temporary, then V3Task
        // lowers that assignment's function call into a leading comment and AstStmtExpr. Thus the
        // push_back is no longer necessarily the first statement. Scan across this generated
        // prefix for it, stopping at the fork-start sentinel or the branch body. Registrations for
        // nested forks live in sub-blocks and so are not in this statement list.
        for (AstNode* stmtp = beginp->stmtsp(); stmtp; stmtp = stmtp->nextp()) {
            if (VN_IS(stmtp, Comment)) continue;
            AstStmtExpr* const stmtExprp = VN_CAST(stmtp, StmtExpr);
            if (!stmtExprp) break;
            if (stmtExprp->isDisableQueuePushSelfStmt()) return true;
        }
        return false;
    }
    // Register a callback so killing a process-backed fork branch decrements the join counter
    void addForkOnKill(AstBegin* const beginp, AstVarScope* const forkVscp) const {
        if (!beginp->needProcess() && !hasDisableQueuePushSelfPrefix(beginp)) return;
        FileLine* const flp = beginp->fileline();
        AstCMethodHard* const onKillp = new AstCMethodHard{
            flp, new AstVarRef{flp, forkVscp, VAccess::WRITE}, VCMethod::FORK_ON_KILL};
        onKillp->dtypeSetVoid();
        AstCExpr* const processp = new AstCExpr{flp, "vlProcess"};
        processp
            ->dtypeSetVoid();  // Opaque process reference; type is irrelevant for hardcoded emit
        onKillp->addPinsp(processp);
        AstNodeStmt* const stmtp = onKillp->makeStmt();
        if (beginp->stmtsp()) {
            beginp->stmtsp()->addHereThisAsNext(stmtp);
        } else {
            beginp->addStmtsp(stmtp);
        }
    }
    // Handle the 'join' part of a fork..join
    void makeForkJoin(AstFork* const forkp) {
        // Create a fork sync var
        FileLine* const flp = forkp->fileline();
        // Insert the sync var directly before the fork
        AstNode* const insertBeforep = forkp;
        // Make sure all references to the fork var are contained within a single scope to prevent
        // moving statements accessing it in case of large functions splitting.
        addCLocalScope(flp, insertBeforep);
        AstVarScope* forkVscp
            = createTemp(flp, forkp->name() + "__sync", getCreateForkSyncDTypep(), insertBeforep);
        unsigned joinCount = 0;  // Needed for join counter
        // Add a <fork sync>.done() to each begin
        for (AstNode* beginp = forkp->forksp(); beginp; beginp = beginp->nextp()) {
            addForkOnKill(VN_AS(beginp, Begin), forkVscp);
            addForkDone(VN_AS(beginp, Begin), forkVscp);
            joinCount++;
        }
        if (forkp->joinType().joinAny()) joinCount = 1;
        // Set the join counter
        auto* const initp = new AstCMethodHard{flp, new AstVarRef{flp, forkVscp, VAccess::WRITE},
                                               VCMethod::FORK_INIT, new AstConst{flp, joinCount}};
        initp->dtypeSetVoid();
        addProcessInfo(initp);
        forkp->addHereThisAsNext(initp->makeStmt());
        // Await the join at the end
        auto* const joinp = new AstCMethodHard{flp, new AstVarRef{flp, forkVscp, VAccess::WRITE},
                                               VCMethod::FORK_JOIN};
        joinp->dtypeSetVoid();
        addProcessInfo(joinp);
        addDebugInfo(joinp);
        forkp->addNextHere(new AstCAwait{flp, joinp});
    }

    // `procp` shall be a NodeProcedure/CFunc/Begin and within it vars from `varsp` will be placed.
    // `varsp` vector of vars which shall be localized.
    static void localizeVars(AstNode* const procp, const std::vector<AstVar*>& varsp) {
        UASSERT(procp, "procp is nullptr");
        AstNode* firstStmtp;
        if (AstNodeProcedure* const nodeProcp = VN_CAST(procp, NodeProcedure)) {
            firstStmtp = nodeProcp->stmtsp();
        } else if (AstCFunc* const cfuncp = VN_CAST(procp, CFunc)) {
            if (!cfuncp->varsp()) {
                for (AstVar* const varp : varsp) {
                    varp->funcLocal(true);
                    cfuncp->addVarsp(varp->unlinkFrBack());
                }
                return;
            }
            firstStmtp = cfuncp->varsp();
        } else if (AstBegin* const beginp = VN_CAST(procp, Begin)) {
            firstStmtp = beginp->stmtsp();
        } else {
            procp->v3fatalSrc(
                procp->prettyNameQ()
                << " is not of an expected type NodeProcedure/CFunc/Begin instead it is: "
                << procp->prettyTypeName());
        }
        UASSERT_OBJ(firstStmtp, procp,
                    procp->prettyNameQ() << " has no non-var statement. 'localizeVars()' is ment "
                                            "to be called on non-empty NodeProcedure/CFunc/Begin");
        for (AstVar* const varp : varsp) {
            varp->funcLocal(true);
            firstStmtp->addHereThisAsNext(varp->unlinkFrBack());
        }
    }

    AstNodeExpr* delayToIntegral(AstDelay* nodep, AstNodeExpr* valuep) {
        FileLine* const flp = nodep->fileline();
        AstConst* const constp = VN_CAST(valuep, Const);
        const bool isForkSentinel
            = constp && (constp->toUQuad() == std::numeric_limits<uint64_t>::max());
        if (!isForkSentinel && (!constp || !constp->isZero())) {
            // Scale the delay
            const double timescaleFactorD = calculateTimescaleFactor(nodep, nodep->timeunit());
            if (valuep->dtypep()->skipRefp()->isDouble()) {
                AstConst* const tsfp = new AstConst{flp, AstConst::RealDouble{}, timescaleFactorD};
                valuep = new AstMulD{flp, valuep, tsfp};
                valuep = new AstRToIRoundS{flp, valuep};
                valuep->dtypeSetBitSized(64, VSigning::UNSIGNED);
            } else {
                valuep->dtypeSetBitSized(64, VSigning::UNSIGNED);
                const uint64_t timescaleFactorU = static_cast<uint64_t>(timescaleFactorD);
                AstConst* const tsfp = new AstConst{flp, AstConst::Unsized64{}, timescaleFactorU};
                valuep = new AstMul{flp, valuep, tsfp};
            }
            valuep = V3Const::constifyEdit(valuep);  // Simplify
        }
        return valuep;
    }

    // VISITORS
    void visit(AstNodeModule* nodep) override {
        UASSERT_OBJ(!m_classp, nodep, "Module or class under class");
        VL_RESTORER(m_classp);
        m_classp = VN_CAST(nodep, Class);
        VL_RESTORER(m_forkCnt);
        VL_RESTORER_COPY(m_contAsgnTmpNames);
        VL_RESTORER_COPY(m_contAsgnGenNames);
        VL_RESTORER_COPY(m_dynTrigNames);
        VL_RESTORER_COPY(m_dynSampleNames);
        VL_RESTORER_COPY(m_dynEventNames);
        VL_RESTORER_COPY(m_intraValueNames);
        VL_RESTORER_COPY(m_intraIndexNames);
        VL_RESTORER_COPY(m_intraLsbNames);
        VL_RESTORER_COPY(m_intraHandleNames);
        VL_RESTORER_COPY(m_intraCondNames);
        m_contAsgnTmpNames.reset();
        m_contAsgnGenNames.reset();
        m_dynTrigNames.reset();
        m_dynSampleNames.reset();
        m_dynEventNames.reset();
        m_intraValueNames.reset();
        m_intraIndexNames.reset();
        m_intraLsbNames.reset();
        m_intraHandleNames.reset();
        m_intraCondNames.reset();
        m_forkCnt = 0;
        iterateChildren(nodep);
    }
    void visit(AstScope* nodep) override {
        VL_RESTORER(m_scopep);
        m_scopep = nodep;
        SenExprBuilder senExprBuilder{m_scopep};
        {  // Restore m_senExprBuilderp before destroying senExprBuilder
            VL_RESTORER(m_senExprBuilderp);
            m_senExprBuilderp = &senExprBuilder;
            iterateChildren(nodep);
        }
    }
    void visit(AstActive* nodep) override {
        VL_RESTORER(m_activep);
        m_activep = nodep;
        iterateChildren(nodep);
    }
    void visit(AstNodeProcedure* nodep) override {
        VL_RESTORER(m_procp);
        VL_RESTORER(m_hasProcess);
        VL_RESTORER(m_reactiveRegion);
        m_procp = nodep;
        m_hasProcess = hasFlags(nodep, T_HAS_PROC);
        m_reactiveRegion = nodep->reactive();
        VL_RESTORER(m_underProcedure);
        m_underProcedure = true;
        iterateChildren(nodep);
        if (hasFlags(nodep, T_HAS_PROC)) addProcessScheduler(nodep);
        if (hasFlags(nodep, T_SUSPENDEE)) nodep->setSuspendable();
        if (hasFlags(nodep, T_HAS_PROC)) nodep->setNeedProcess();
    }
    void visit(AstInitial* nodep) override {
        visit(static_cast<AstNodeProcedure*>(nodep));
        if (nodep->needProcess() && !nodep->user1SetOnce()) {
            nodep->addStmtsp(new AstCStmt{nodep->fileline(), "vlProcess->finish();"});
        }
    }
    void visit(AstJumpBlock* nodep) override {
        VL_RESTORER(m_underJumpBlock);
        m_underJumpBlock = true;
        visit(static_cast<AstNodeStmt*>(nodep));
    }
    void visit(AstAlways* nodep) override {
        if (nodep->user1SetOnce()) return;
        VL_RESTORER(m_procp);
        VL_RESTORER(m_hasProcess);
        VL_RESTORER(m_reactiveRegion);
        m_procp = nodep;
        m_hasProcess = hasFlags(nodep, T_HAS_PROC);
        m_reactiveRegion = nodep->reactive();
        VL_RESTORER(m_underProcedure);
        m_underProcedure = true;
        // Workaround for killing `always` processes (doing that is pretty much UB)
        // TODO: Disallow killing `always` at runtime (throw an error)
        // Skip for combinational blocks; if the body has timing controls
        // iterateChildren will add T_SUSPENDEE, otherwise it would spin.
        if (hasFlags(nodep, T_HAS_PROC)
            && !(m_activep && m_activep->sentreep() && m_activep->sentreep()->hasCombo()))
            addFlags(nodep, T_SUSPENDEE);

        AstSenTree* implicitSentreep = nullptr;
        if (nodep->timingImplicitSen()) {
            std::unordered_set<AstVarScope*> seen;
            AstSenItem* senHeadp = nullptr;
            AstSenItem* senTailp = nullptr;
            nodep->stmtsp()->foreachAndNext([&](const AstNodeVarRef* const refp) {
                if (!refp->access().isReadOrRW() || !seen.emplace(refp->varScopep()).second) return;
                auto* const senItemp
                    = new AstSenItem{refp->fileline(), VEdgeType::ET_CHANGED,
                                     new AstVarRef{refp->fileline(), refp->varScopep(), VAccess::READ}};
                if (senTailp) {
                    senTailp->addNextHere(senItemp);
                } else {
                    senHeadp = senItemp;
                }
                senTailp = senItemp;
            });
            // A prior optimization can remove all reads.  In particular, an invalid nested @*
            // control is diagnosed below and its surrounding assignments can already be dead.
            // Leave the inferred tree empty so the normal user-facing diagnostic is emitted
            // instead of turning invalid input into an internal error.
            if (senHeadp) implicitSentreep = new AstSenTree{nodep->fileline(), senHeadp};
        }

        iterateChildren(nodep);
        if (hasFlags(nodep, T_HAS_PROC)) addProcessScheduler(nodep);
        if (hasFlags(nodep, T_HAS_PROC)) nodep->setNeedProcess();
        if (!hasFlags(nodep, T_SUSPENDEE)) return;
        nodep->setSuspendable();
        FileLine* const flp = nodep->fileline();
        AstSenTree* const sentreep = m_activep->sentreep();
        if (implicitSentreep) {
            // Combinational processes execute once at time zero.  On subsequent iterations,
            // suspend until one of the variables read by the original always @* body changes.
            AstNode* const bodysp = nodep->stmtsp()->unlinkFrBackWithNext();
            nodep->addStmtsp(bodysp);
            auto* const controlp = new AstEventControl{flp, implicitSentreep, nullptr};
            nodep->addStmtsp(controlp);
            iterate(controlp);
        } else if (sentreep->hasClocked()) {
            // This event control belongs to the process itself, so it must be armed before
            // synthetic initialization events are dispatched. Explicit event controls in the
            // body remain ordinary runtime waits.
            // A runtime receiver can be constructed by an Active time-zero initializer.
            // Keep its wait in Active rather than dereferencing it during X-edge pre-arming.
            nodep->timingInitialArm(!MutableEventHandles::hasRuntimeReceiver(sentreep));
            AstNode* const bodysp = nodep->stmtsp()->unlinkFrBackWithNext();
            auto* const controlp
                = new AstEventControl{flp,
                                      implicitSentreep ? implicitSentreep
                                                       : sentreep->cloneTree(false),
                                      bodysp};
            nodep->addStmtsp(controlp);
            iterate(controlp);
        }
        // Note: The 'while (true)' outer loop will be added in V3Sched
        auto* const activep = new AstActive{
            flp, "", new AstSenTree{flp, new AstSenItem{flp, AstSenItem::Initial{}}}};
        activep->senTreeStorep(activep->sentreep());
        activep->addStmtsp(nodep->unlinkFrBack());
        m_activep->addNextHere(activep);
    }
    void visit(AstCFunc* nodep) override {
        VL_RESTORER(m_procp);
        VL_RESTORER(m_hasProcess);
        VL_RESTORER(m_underIfaceCFunc);
        m_procp = nodep;
        const bool reusableLibrary
            = v3Global.opt.outputGroupsLibrary() > 0 && !nodep->dpiExportDispatcher()
              && !nodep->dpiImportPrototype() && !nodep->dpiImportWrapper() && nodep->scopep()
              && EmitCUtil::modInLibrary(nodep->scopep()->modp());
        m_hasProcess = hasFlags(nodep, T_HAS_PROC) || reusableLibrary;
        m_underIfaceCFunc = VN_IS(m_scopep->modp(), Iface);
        iterateChildren(nodep);
        if (hasFlags(nodep, T_HAS_PROC) || reusableLibrary) addProcessScheduler(nodep);
        if (hasFlags(nodep, T_HAS_PROC) || reusableLibrary) nodep->setNeedProcess();
        if (!(hasFlags(nodep, T_SUSPENDEE))) return;

        nodep->rtnType("VlCoroutine");
        // If in a class, create a shared pointer to 'this'
        if (m_classp) {
            AstCStmt* const cstmtp = new AstCStmt{nodep->fileline(), "VL_KEEP_THIS;"};
            if (AstNode* const stmtsp = nodep->stmtsp()) {
                stmtsp->addHereThisAsNext(cstmtp);
            } else {
                nodep->addStmtsp(cstmtp);
            }
        }
        if (nodep->dpiExportImpl()) {
            nodep->exists([](AstCAwait* const awaitp) -> bool {
                // A DPI-exported coroutine won't be able to block the calling code
                // Error on the await node; fall back to the function node
                awaitp->v3warn(E_UNSUPPORTED,
                               "Unsupported: Timing controls inside DPI-exported tasks");
                return true;
            });
        }
    }
    void visit(AstNodeCCall* nodep) override {
        AstCFunc* const funcp = nodep->funcp();

        // Skip automatic covergroup sampling calls
        if (funcp->isCovergroupSample()) {
            iterateChildren(nodep);
            return;
        }

        if (funcp->needProcess()) m_hasProcess = true;
        if (hasFlags(funcp, T_SUSPENDEE) && !nodep->user1SetOnce()) {  // If suspendable
            // Calls to suspendables are always void return type, hence parent must be StmtExpr
            AstStmtExpr* const stmtp = VN_AS(nodep->backp(), StmtExpr);
            stmtp->replaceWith(new AstCAwait{nodep->fileline(), nodep->unlinkFrBack()});
            VL_DO_DANGLING(pushDeletep(stmtp), stmtp);
        }
        iterateChildren(nodep);
    }
    void visit(AstAwaitObserved* nodep) override {
        FileLine* const flp = nodep->fileline();
        AstCExpr* const awaitp = new AstCExpr{flp, AstCExpr::Pure{}};
        // The scheduler mutates its opaque C++ state, but this is not a write to an HDL value.
        // Marking this READWRITE creates a false combinational dependency between the process
        // enqueue and the Observed-region resume loop.
        AstVarScope* const schedulerp
            = nodep->reactive() ? getCreateReactiveScheduler() : getCreateObservedScheduler();
        awaitp->add(new AstVarRef{flp, schedulerp, VAccess::READ});
        awaitp->add(nodep->committed() ? ".deferCommitted(vlProcess, \"" : ".defer(vlProcess, \"");
        awaitp->add(V3OutFormatter::quoteNameControls(flp->filename()));
        awaitp->add("\", " + std::to_string(flp->lineno()) + ")");
        AstNodeStmt* const awaitStmtp = new AstCAwait{flp, awaitp};
        if (nodep->deferredReport()) {
            AstCStmt* const markp = new AstCStmt{flp, "vlProcess->deferredAssertionReport(true);"};
            AstNode::addNext<AstNodeStmt, AstNodeStmt>(markp, awaitStmtp);
            nodep->replaceWith(markp);
        } else {
            nodep->replaceWith(awaitStmtp);
        }
        VL_DO_DANGLING(pushDeletep(nodep), nodep);
    }
    void visit(AstDelay* nodep) override {
        UASSERT_OBJ(!nodep->isCycleDelay(), nodep,
                    "Cycle delays should have been handled in V3AssertPre");
        FileLine* const flp = nodep->fileline();

        AstNodeExpr* valuep = nodep->lhsp()->unlinkFrBack();
        if (VN_IS(valuep, Const) && VN_AS(valuep, Const)->num().is1Step()) {
            // #1step special case
            VL_DO_DANGLING(valuep->deleteTree(), valuep);
            valuep = new AstConst{flp, AstConst::Unsized64{}, 1};
            valuep->dtypeSetBitSized(64, VSigning::UNSIGNED);
        } else {
            valuep = delayToIntegral(nodep, valuep);
        }

        // Statistics
        if (valuep->isZero()) {
            ++m_statZeroDelays;
        } else if (VN_IS(valuep, Const)) {
            ++m_statConstDelays;
        } else {
            ++m_statVariableDelays;
        }

        // Decide scheduling support for #0
        if (v3Global.opt.schedZeroDelay().isSetTrue()) {
            // User said to schedule for #0 support, nothing else to do
            v3Global.setUsesZeroDelay();
        } else if (v3Global.opt.schedZeroDelay().isSetFalse()) {
            // User said to schedule without #0 support. Still warn if a static #0 delay exists
            if (valuep->isZero()) {
                nodep->v3warn(
                    ZERODLY,
                    "Static #0 delay exists, but '--no-sched-zero-delay' was given.\n"
                        << nodep->warnMore()  //
                        << "... Can proceed, but this will fail at runtime if executed.");
            }
        } else {
            // User did not express preference, decide based on presence of delays
            if (valuep->isZero()) {
                // Statically known #0 delay exists, schedule for #0 support
                v3Global.setUsesZeroDelay();
                m_hasStaticZeroDelay = true;
                // Don't warn on variable delays, as no point
                m_unknownDelayFlps.clear();
            } else if (staticallyNonZeroDelay(valuep)) {
                // Delay is dynamic, but every statically known outcome is non-zero.
                // So we don't need #0 delay support and there should be no warning.
            } else if (!VN_IS(valuep, Const)) {
                // Delay is not known at compiile time. Conservatively schedule for #0 support,
                // but warn if no static #0 delays used as performance might be improved
                v3Global.setUsesZeroDelay();
                if (!m_hasStaticZeroDelay) m_unknownDelayFlps.push_back(nodep->fileline());
            }
        }

        // Replace self with a 'co_await dlySched.delay(<valuep>)'
        AstCMethodHard* const delayMethodp = new AstCMethodHard{
            flp, new AstVarRef{flp, getCreateDelayScheduler(), VAccess::WRITE},
            VCMethod::SCHED_DELAY, valuep};
        delayMethodp->dtypeSetVoid();
        addProcessInfo(delayMethodp);
        addDebugInfo(delayMethodp);
        // Create the co_await
        AstNode* const awaitp = new AstCAwait{flp, delayMethodp, getCreateDelaySenTree()};
        AstNode* const stmtsp
            = nodep->stmtsp() ? nodep->stmtsp()->unlinkFrBackWithNext() : nullptr;
        if (m_hasProcess) {
            AstCStmt* const flushp = new AstCStmt{flp, "vlProcess->flushDeferredAssertions();"};
            awaitp->addNext(flushp);
            if (stmtsp) AstNode::addNext<AstNode, AstNode>(flushp, stmtsp);
        } else if (stmtsp) {
            awaitp->addNext(stmtsp);
        }
        nodep->replaceWith(awaitp);
        VL_DO_DANGLING(nodep->deleteTree(), nodep);
    }
    void visit(AstEventControl* nodep) override {
        // Do not allow waiting on local named events, as they get enqueued for clearing, but can
        // go out of scope before that happens
        if (!nodep->sentreep()) {
            nodep->v3warn(E_UNSUPPORTED,
                          "Unsupported: Event control with implicit sensitivity (@*)"
                          " in this context; use an explicit sensitivity list instead");
            VL_DO_DANGLING(pushDeletep(nodep->unlinkFrBack()), nodep);
            return;
        }
        FileLine* const flp = nodep->fileline();
        AstCStmt* const flushp
            = m_hasProcess ? new AstCStmt{flp, "vlProcess->flushDeferredAssertions();"} : nullptr;
        const bool staticFourstateTrigger
            = canStaticallyScheduleFourstateEdge(nodep->sentreep());
        const bool dynamicTrigger
            = !staticFourstateTrigger && needDynamicTrigger(nodep->sentreep());
        if (staticFourstateTrigger) ++m_statStaticFourstateEdges;
        std::vector<AstNodeStmt*> dynamicSampleUpdates;
        if (dynamicTrigger && nodep->stmtsp()) {
            DynamicSampleCollector{nodep->stmtsp(),
                                   [&](AstSampled* const sampledp) {
                                       return createTemp(sampledp->fileline(),
                                                         temporaryName(m_dynSampleNames, sampledp),
                                                         sampledp->dtypep(), nodep);
                                   },
                                   dynamicSampleUpdates};
        }
        // Relink child statements after the event control
        if (nodep->stmtsp()) nodep->addNextHere(nodep->stmtsp()->unlinkFrBackWithNext());
        if (dynamicTrigger) {
            // A task return is lowered to a jump past the task body. Keep dynamic-wait
            // temporaries in an inner C++ scope so that jump cannot cross initialization of
            // non-trivial types such as VlAssignableEvent.
            if (m_underJumpBlock) addCLocalScope(flp, nodep);
            auto* const sentreep = nodep->sentreep();
            // Dynamically-owned $sampled expressions must still run in every time slot so they
            // capture the Preponed value before an event can fire in Active.
            const EventSensitivityKind eventKind = eventSensitivityKind(sentreep);
            const bool namedEventsOnly = eventKind != EventSensitivityKind::NOT_EVENT;
            const bool eventScheduler
                = dynamicSampleUpdates.empty() && namedEventsOnly;
            ++m_statDynamicTriggers;
            if (eventKind == EventSensitivityKind::DIRECT_EVENT
                && dynamicSampleUpdates.empty()) {
                ++m_statDynamicDirectEvents;
            } else if (eventKind == EventSensitivityKind::DIRECT_EVENT) {
                ++m_statDynamicSampledEvents;
            } else if (eventKind == EventSensitivityKind::COMPLEX_EVENT) {
                ++m_statDynamicComplexEvents;
            } else {
                ++m_statDynamicPredicates;
            }
            AstVarScope* const dynamicSchedp = getCreateDynamicTriggerScheduler(eventScheduler);
            AstSenTree* const dynamicSensesp = getCreateDynamicTriggerSenTree(eventScheduler);
            // Create the trigger variable and init it with 0
            AstVarScope* const trigvscp = createTemp(flp, temporaryName(m_dynTrigNames, nodep),
                                                     nodep->findBitDType(), nodep);
            auto* const initp = new AstAssign{flp, new AstVarRef{flp, trigvscp, VAccess::WRITE},
                                              new AstConst{flp, AstConst::BitFalse{}}};
            // Await the eval step with the dynamic trigger scheduler. First, create the method
            // call
            auto* const evalMethodp = new AstCMethodHard{
                flp, new AstVarRef{flp, dynamicSchedp, VAccess::WRITE},
                VCMethod::SCHED_EVALUATION};
            evalMethodp->dtypeSetVoid();
            addProcessInfo(evalMethodp);
            addEventDebugInfo(evalMethodp, sentreep);
            // Create the co_await
            AstCAwait* const awaitEvalp = new AstCAwait{flp, evalMethodp, dynamicSensesp};
            // An event control binds to the event denoted when the control is encountered.  Keep
            // that handle in the coroutine frame so later assignments to the source event
            // variable neither retarget the wait nor undermine the event-generation fast path.
            std::vector<AstNodeStmt*> dynamicEventInits;
            if (v3Global.assignsEvents()) {
                for (AstSenItem* itemp = sentreep->sensesp(); itemp;
                     itemp = VN_AS(itemp->nextp(), SenItem)) {
                    // A mixed sensitivity remains on the ordinary dynamic scheduler, but each
                    // named-event item still binds its event handle when control is entered.
                    if (itemp->edgeType() != VEdgeType::ET_EVENT) continue;
                    // This coroutine re-enters its event control after each body. Its
                    // capture belongs to this wait, not to a permanently elaborated trigger.
                    itemp->staticEvent(false);
                    AstNodeExpr* const eventp = itemp->sensp()->unlinkFrBack();
                    AstVarScope* const captureVscp
                        = createTemp(flp, temporaryName(m_dynEventNames, itemp), eventp->dtypep(),
                                     nodep);
                    dynamicEventInits.push_back(new AstAssign{
                        flp, new AstVarRef{flp, captureVscp, VAccess::WRITE}, eventp});
                    itemp->sensp(new AstVarRef{flp, captureVscp, VAccess::READ});
                }
            }
            // Construct the sen expression for this sentree
            UASSERT_OBJ(m_senExprBuilderp, nodep, "No SenExprBuilder for this scope");
            auto* const assignp = new AstAssign{flp, new AstVarRef{flp, trigvscp, VAccess::WRITE},
                                                m_senExprBuilderp->build(sentreep).first};
            // Get the SenExprBuilder results
            const SenExprBuilder::Results senResults = m_senExprBuilderp->getAndClearResults();
            localizeVars(m_procp, senResults.m_vars);
            // If post updates are destructive (e.g. clearFired on events), perform a
            // conservative pre-clear once before entering the wait loop so stale state from a
            // previous wait does not cause an immediate false-positive trigger.
            const bool hasDestructivePostUpdates = !senResults.m_destructivePostUpdates.empty();
            // Create the trigger eval loop, which will await the evaluation step and check the
            // trigger
            AstNodeExpr* const condp
                = new AstLogNot{flp, new AstVarRef{flp, trigvscp, VAccess::READ}};
            AstLoop* const loopp = new AstLoop{flp};
            loopp->addStmtsp(new AstLoopTest{flp, loopp, condp});
            if (!dynamicSampleUpdates.empty()) {
                auto* const sampleMethodp = new AstCMethodHard{
                    flp, new AstVarRef{flp, dynamicSchedp, VAccess::WRITE},
                    VCMethod::SCHED_SAMPLING};
                sampleMethodp->dtypeSetVoid();
                addProcessInfo(sampleMethodp);
                addEventDebugInfo(sampleMethodp, sentreep);
                loopp->addStmtsp(new AstCAwait{flp, sampleMethodp, dynamicSensesp});
                for (AstNodeStmt* const updatep : dynamicSampleUpdates) {
                    loopp->addStmtsp(updatep);
                }
            }
            loopp->addStmtsp(awaitEvalp);
            // Put pre updates before the trigger check and assignment
            for (AstNodeStmt* const stmtp : senResults.m_preUpdates) loopp->addStmtsp(stmtp);
            // Then the trigger check and assignment
            loopp->addStmtsp(assignp);
            // Let the dynamic trigger scheduler know if this trigger was set
            // If it was, a call to the scheduler's evaluate() will return true
            AstCMethodHard* const anyTriggeredMethodp = new AstCMethodHard{
                flp, new AstVarRef{flp, dynamicSchedp, VAccess::WRITE},
                VCMethod::SCHED_ANY_TRIGGERED, new AstVarRef{flp, trigvscp, VAccess::READ}};
            anyTriggeredMethodp->dtypeSetVoid();
            loopp->addStmtsp(anyTriggeredMethodp->makeStmt());
            // If the post update is destructive (e.g. event vars are cleared), create an await for
            // the post update step
            if (hasDestructivePostUpdates) {
                AstCAwait* const awaitPostUpdatep = awaitEvalp->cloneTree(false);
                VN_AS(awaitPostUpdatep->exprp(), CMethodHard)->method(VCMethod::SCHED_POST_UPDATE);
                loopp->addStmtsp(awaitPostUpdatep);
            }
            // Put the post updates at the end of the loop
            for (AstNodeStmt* const stmtp : senResults.m_postUpdates) loopp->addStmtsp(stmtp);
            // Finally, await the resumption step in 'act'
            AstCAwait* const awaitResumep = awaitEvalp->cloneTree(false);
            VN_AS(awaitResumep->exprp(), CMethodHard)->method(VCMethod::SCHED_RESUMPTION);
            AstNode::addNext<AstNodeStmt, AstNodeStmt>(loopp, awaitResumep);
            if (flushp) { AstNode::addNext<AstNodeStmt, AstNodeStmt>(awaitResumep, flushp); }
            // Replace the event control with one explicit stmt chain:
            //   init -> [inits] -> [optional destructive pre-clears] -> loop -> awaitResumption
            AstNodeStmt* chainp = nullptr;
            chainp = AstNode::addNextNull(chainp, initp);
            for (AstNodeStmt* const stmtp : dynamicEventInits) {
                chainp = AstNode::addNextNull(chainp, stmtp);
            }
            for (AstNodeStmt* const stmtp : senResults.m_inits) {
                chainp = AstNode::addNextNull(chainp, stmtp);
            }
            if (hasDestructivePostUpdates) {
                for (AstNodeStmt* const stmtp : senResults.m_destructivePostUpdates) {
                    chainp = AstNode::addNextNull(chainp, stmtp->cloneTree(false));
                }
            }
            chainp = AstNode::addNextNull(chainp, loopp);
            nodep->replaceWith(chainp);
        } else {
            auto* const sentreep = m_finder.getSenTree(nodep->sentreep());
            nodep->sentreep()->unlinkFrBack()->deleteTree();
            // Get this sentree's trigger scheduler
            // Replace self with a 'co_await trigSched.trigger()'
            auto* const triggerMethodp = new AstCMethodHard{
                flp, new AstVarRef{flp, getCreateTriggerSchedulerp(sentreep), VAccess::WRITE},
                VCMethod::SCHED_TRIGGER};
            triggerMethodp->dtypeSetVoid();
            // If it should be committed immediately, pass true, otherwise false
            triggerMethodp->addPinsp(nodep->user2() ? new AstConst{flp, AstConst::BitTrue{}}
                                                    : new AstConst{flp, AstConst::BitFalse{}});
            addProcessInfo(triggerMethodp);
            addEventDebugInfo(triggerMethodp, sentreep);
            // Create the co_await
            AstCAwait* const awaitp = new AstCAwait{flp, triggerMethodp, sentreep};
            if (flushp) { AstNode::addNext<AstNodeStmt, AstNodeStmt>(awaitp, flushp); }
            nodep->replaceWith(awaitp);
        }
        VL_DO_DANGLING(nodep->deleteTree(), nodep);
    }
    void visit(AstNodeAssign* nodep) override {
        // Only process once to avoid infinite loops (due to the net delay)
        if (nodep->user1SetOnce()) return;
        UINFO(9, "control-visit " << nodep);
        FileLine* const flp = nodep->fileline();
        AstNode* controlp = factorOutTimingControl(nodep);
        const bool inAssignDly = VN_IS(nodep, AssignDly);
        AstMemberSel* const dynamicMemberp
            = inAssignDly ? dynamicMemberLvaluep(nodep->lhsp()) : nullptr;
        const bool dynamicMemberNba = dynamicMemberp;
        // Handle the intra assignment timing control
        // Transform if:
        // * there's a timing control in the assignment
        // * the assignment is an AssignDly in a non-inlined function
        // * the assignment is an AssignDly to a dynamically selected class object
        if (!controlp && (!inAssignDly || (m_underProcedure && !dynamicMemberNba))) {
            iterateChildren(nodep);
            return;
        }
        // Insert new vars before the timing control if we're in a function; in a process we can't
        // do that. These intra-assignment vars will later be passed to forked processes by value.
        AstNode* insertBeforep = m_underProcedure ? nullptr : controlp;
        // Special case for NBA
        if (inAssignDly) {
            // Put it in a fork so it doesn't block
            // Could already be the only thing directly under a fork, reuse that if possible
            AstFork* forkp = !nodep->nextp() ? VN_CAST(nodep->firstAbovep(), Fork) : nullptr;
            if (!forkp) forkp = new AstFork{flp, VJoinType::JOIN_NONE};
            if (!m_underProcedure || dynamicMemberNba) {
                // A function NBA is not handled by V3Delayed. A class member NBA has no single
                // static target for V3Delayed, so commit both through the dynamic NBA event.
                // Put it behind an additional named event that gets triggered in the NBA region
                AstEventControl* const nbaEventControlp = createNbaEventControl(flp);
                AstAssign* const trigAssignp = createNbaEventTriggerAssignment(flp);
                nodep->replaceWith(trigAssignp);
                trigAssignp->addNextHere(nbaEventControlp);
                nbaEventControlp->addStmtsp(nodep);
                insertBeforep = forkp;
                if (!controlp) controlp = nbaEventControlp;
            }
            controlp->replaceWith(forkp);
            AstBegin* beginp = VN_CAST(controlp, Begin);
            if (!beginp) beginp = new AstBegin{nodep->fileline(), "", controlp, false};
            forkp->addForksp(beginp);
            controlp = forkp;
        }
        UASSERT_OBJ(nodep, controlp, "Assignment should have timing control");
        // Move `insertBeforep` into `AstCLocalScope` if necessary to avoid jumping over
        // a variable initialization that would be inserted before `insertBeforep`. All
        // access to this variable should be contained within returned `AstCLocalScope`.
        if (m_underJumpBlock) addCLocalScope(flp, insertBeforep);
        // Function for replacing values with intermediate variables
        const auto replaceWithIntermediate
            = [&](AstNodeExpr* const valuep, const std::string& name) {
                  // Null has no handle type of its own. Preserve the assignment target's type so
                  // the saved value remains a null handle rather than becoming a one-bit integer.
                  AstNodeDType* const dtypep
                      = valuep->isNull() ? nodep->lhsp()->dtypep() : valuep->dtypep();
                  AstVarScope* const newvscp = createTemp(flp, name, dtypep, insertBeforep);
                  valuep->replaceWith(new AstVarRef{flp, newvscp, VAccess::READ});
                  controlp->addHereThisAsNext(
                      new AstAssign{flp, new AstVarRef{flp, newvscp, VAccess::WRITE}, valuep});
              };
        // V3Unknown guards dynamic lvalues with a conditional expression. Its condition can
        // contain the original index evaluation, so save it before reading the normalized index
        // temporaries below and before detaching the NBA process.
        AstCond* const lhsCondp = VN_CAST(nodep->lhsp(), Cond);
        if (lhsCondp) {
            replaceWithIntermediate(lhsCondp->condp(),
                                    temporaryName(m_intraCondNames, nodep));
        }
        // The object denoted by an NBA lvalue is fixed when the assignment executes. Save its
        // handle before starting the detached process so a later handle replacement or loop
        // iteration cannot redirect the update to another object.
        if (dynamicMemberp) {
            replaceWithIntermediate(dynamicMemberp->fromp(),
                                    temporaryName(m_intraHandleNames, nodep));
        }
        // NBAs with delays evaluate LHS indices immediately
        if (inAssignDly) {
            // Create the intermediate select vars. Note: because 'foreach' proceeds in pre-order,
            // and we replace indices in selects with variables, we cannot reach another select
            // under the index position. This is exactly what we want as only the top level selects
            // are LValues. As an example, this transforms 'x[a[i]][b[j]] = y' into 't1 = a[i]; t0
            // = b[j]; x[t1][t0] = y'.
            nodep->lhsp()->foreach([&](AstSel* selp) {
                if (VN_IS(selp->lsbp(), Const)) return;
                replaceWithIntermediate(selp->lsbp(), temporaryName(m_intraLsbNames, nodep));
                // widthp should be const
            });
            nodep->lhsp()->foreach([&](AstNodeSel* selp) {
                if (VN_IS(selp->bitp(), Const)) return;
                replaceWithIntermediate(selp->bitp(), temporaryName(m_intraIndexNames, nodep));
            });
        }
        // Replace the RHS with an intermediate value var
        replaceWithIntermediate(nodep->rhsp(), temporaryName(m_intraValueNames, nodep));
        if (dynamicMemberNba) {
            // The detached branch already waits for the global NBA event. Leave a blocking
            // assignment as its payload so V3Delayed does not try to assign the dynamic class
            // target with one of its static-variable schemes.
            AstNodeStmt* commitp;
            if (lhsCondp) {
                AstNodeExpr* const condp = lhsCondp->condp()->unlinkFrBack();
                AstNodeExpr* const thenLhsp = lhsCondp->thenp()->unlinkFrBack();
                AstNodeExpr* const elseLhsp = lhsCondp->elsep()->unlinkFrBack();
                AstNodeExpr* const rhsp = nodep->rhsp()->unlinkFrBack();
                pushDeletep(nodep->lhsp()->unlinkFrBack());
                commitp = new AstIf{
                    flp, condp, new AstAssign{flp, thenLhsp, rhsp->cloneTree(false)},
                    new AstAssign{flp, elseLhsp, rhsp}};
            } else {
                commitp = new AstAssign{flp, nodep->lhsp()->unlinkFrBack(),
                                        nodep->rhsp()->unlinkFrBack()};
            }
            nodep->replaceWith(commitp);
            VL_DO_DANGLING(pushDeletep(nodep), nodep);
            ++m_statDynamicMemberNbas;
        }
    }
    void visit(AstAssignW* nodep) override {
        FileLine* const flp = nodep->fileline();
        // Get the net delay unless this assignment was created for handling the net delay (user1)
        AstDelay* const netDelayp = nodep->user1() ? nullptr : nodep->getLhsNetDelay();
        if (netDelayp) {
            if (nodep->timingControlp()) {
                // If this assignment has a delay, create another one to handle the net delay
                AstVarScope* const newvscp
                    = createTemp(flp, temporaryName(m_contAsgnTmpNames, nodep), nodep->dtypep());
                AstAssignW* assignp = new AstAssignW{
                    nodep->fileline(), nodep->lhsp()->unlinkFrBack(),
                    new AstVarRef{flp, newvscp, VAccess::READ}, netDelayp->cloneTree(false)};
                assignp->user1(true);
                nodep->addNextHere(assignp);
                nodep->lhsp(new AstVarRef{flp, newvscp, VAccess::WRITE});
            } else {
                // Else just use this one with the net delay
                nodep->timingControlp(netDelayp->cloneTree(false));
            }
        }
        if (!nodep->timingControlp()) return;
        // There will be some circular logic here, suppress the warning for newly created vars
        flp->modifyWarnOff(V3ErrorCode::UNOPTFLAT, true);
        // Also suppress the warning for the LHS var, for cases like `assign #1 clk = ~clk;`
        // TODO: Restore the warning for other, non-delayed drivers
        nodep->lhsp()->foreach([](AstVarRef* refp) {
            if (refp->access().isWriteOrRW()) {
                refp->varp()->fileline()->modifyWarnOff(V3ErrorCode::UNOPTFLAT, true);
            }
        });
        // Should be under an always
        AstAlways* const alwaysp = VN_AS(m_procp, Always);
        // Convert it to an Assign; the new assign with intra delay will be handled by
        // visit(AstNodeAssign*)
        AstNodeExpr* const lhs1p = nodep->lhsp()->unlinkFrBack();
        AstNodeExpr* const rhs1p = nodep->rhsp()->unlinkFrBack();
        AstNode* const controlp = nodep->timingControlp()->unlinkFrBack();
        if (AstDelay* const delayp = VN_CAST(controlp, Delay)) {
            if (AstNodeExpr* fallDelayp = delayp->fallDelay()) {
                fallDelayp = fallDelayp->unlinkFrBack();
                AstNodeExpr* lhsp = delayp->lhsp()->unlinkFrBack();
                // Use fall only for an all-zero value, rise otherwise.
                lhsp = delayToIntegral(delayp, lhsp);
                fallDelayp = delayToIntegral(delayp, fallDelayp);
                delayp->lhsp(
                    new AstCond{flp, new AstEq{flp, rhs1p->cloneTree(false), new AstConst{flp, 0}},
                                fallDelayp, lhsp});
            }
        }
        AstAssign* const assignp = new AstAssign{nodep->fileline(), lhs1p, rhs1p, controlp};
        // Put the assignment in a fork..join_none.
        AstFork* const forkp = new AstFork{flp, VJoinType::JOIN_NONE};
        nodep->replaceWith(forkp);
        VL_DO_DANGLING(pushDeletep(nodep), nodep);
        AstBegin* const beginp = new AstBegin{flp, "", assignp, false};
        forkp->addForksp(beginp);
        visit(forkp);  // Visit now as we need to do some post-processing
        // IEEE 1800-2023 10.3.3 - if the RHS value differs from the currently scheduled value to
        // be assigned, the currently scheduled assignment is descheduled. To keep track if an
        // assignment should be descheduled, each scheduled assignment event has a 'generation',
        // and if at assignment time its generation differs from the current generation, it won't
        // be performed
        AstAssign* const preAssignp = VN_AS(beginp->stmtsp(), Assign);
        UASSERT_OBJ(preAssignp, alwaysp, "Pre-assign should be there from visit(AstFork)");
        AstAssign* const postAssignp = VN_AS(preAssignp->nextp()->nextp(), Assign);
        UASSERT_OBJ(postAssignp, alwaysp, "Post-assign should be there from visit(AstFork)");
        // Increment generation and copy it to a local
        AstVarScope* const generationVarp = createTemp(
            flp, temporaryName(m_contAsgnGenNames, alwaysp), alwaysp->findUInt64DType());
        AstVarScope* const genLocalVarp
            = createTemp(flp, generationVarp->varp()->name() + "__local",
                         alwaysp->findUInt64DType(), preAssignp);
        preAssignp->addHereThisAsNext(
            new AstAssign{flp, new AstVarRef{flp, generationVarp, VAccess::WRITE},
                          new AstAdd{flp, new AstVarRef{flp, generationVarp, VAccess::READ},
                                     new AstConst{flp, 1}}});
        preAssignp->addHereThisAsNext(
            new AstAssign{flp, new AstVarRef{flp, genLocalVarp, VAccess::WRITE},
                          new AstVarRef{flp, generationVarp, VAccess::READ}});
        // If the current generation is same as the one saved in the local var, assign
        beginp->addStmtsp(
            new AstIf{flp,
                      new AstEq{flp, new AstVarRef{flp, generationVarp, VAccess::READ},
                                new AstVarRef{flp, genLocalVarp, VAccess::READ}},
                      postAssignp->unlinkFrBack()});
        // Save scheduled RHS value before delay
        AstVarScope* const tmpVarp = createTemp(flp, temporaryName(m_contAsgnTmpNames, alwaysp),
                                                preAssignp->rhsp()->dtypep());
        AstVarRef* const tmpAssignRhsp = VN_AS(preAssignp->lhsp(), VarRef)->cloneTree(false);
        tmpAssignRhsp->access(VAccess::WRITE);
        preAssignp->addNextHere(
            new AstAssign{flp, new AstVarRef{flp, tmpVarp, VAccess::WRITE}, tmpAssignRhsp});
        // If the RHS is different from the currently scheduled value, schedule the new assignment
        // The generation will increase, effectively 'descheduling' the previous assignment.
        AstNodeExpr* const didNotInitp
            = new AstLogNot{flp, new AstCExpr{flp, "vlSymsp->__Vm_didInit", 1}};
        AstVarRef* const firstIterp
            = new AstVarRef{flp, m_netlistp->stlFirstIterationp(), VAccess::READ};
        AstNodeExpr* const schedCondp
            = new AstLogOr{flp,
                           new AstNeq{flp, preAssignp->rhsp()->cloneTree(false),
                                      new AstVarRef{flp, tmpVarp, VAccess::READ}},
                           new AstLogAnd{flp, didNotInitp, firstIterp}};
        alwaysp->addStmtsp(new AstIf{flp, schedCondp, forkp->unlinkFrBack()});
    }
    void visit(AstDisableFork* nodep) override {
        if (m_hasProcess) return;
        // never reached by any process; remove to avoid compilation error
        VL_DO_DANGLING(nodep->unlinkFrBack()->deleteTree(), nodep);
    }
    void visit(AstWaitFork* nodep) override {
        if (m_hasProcess) {
            FileLine* const flp = nodep->fileline();
            AstCExpr* const exprp = new AstCExpr{flp, "vlProcess->completedFork()", 1};
            AstWait* const waitp = new AstWait{flp, exprp, nullptr};
            nodep->replaceWith(waitp);
        } else {
            // never reached by any process; remove to avoid compilation error
            nodep->unlinkFrBack();
        }
        VL_DO_DANGLING(nodep->deleteTree(), nodep);
    }
    void visit(AstWait* nodep) override {
        // Wait on changed events related to the vars in the wait statement
        UINFO(9, "control-visit " << nodep);
        FileLine* const flp = nodep->fileline();
        AstNode* const stmtsp = nodep->stmtsp();
        if (stmtsp) stmtsp->unlinkFrBackWithNext();
        AstNodeExpr* const condp = V3Const::constifyEdit(nodep->condp()->unlinkFrBack());
        auto* const constp = VN_CAST(condp, Const);
        if (constp) {
            if (constp->isZero()) {
                // We have to await forever instead of simply returning in case we're deep in a
                // callstack
                AstCExpr* const foreverp = new AstCExpr{flp, "VlForever{vlProcess}"};
                AstCAwait* const awaitp = new AstCAwait{flp, foreverp};
                nodep->replaceWith(awaitp);
                if (stmtsp) VL_DO_DANGLING(stmtsp->deleteTree(), stmtsp);
                VL_DO_DANGLING(condp->deleteTree(), condp);
            } else {
                nodep->v3fatalSrc("constant wait should have been removed in "
                                  "TimingSuspendableVisitor::visit(AstWait)");
            }
        } else if (needDynamicTrigger(condp)) {
            // No point in making a sentree, just use the expression as sensitivity
            // Put the event control in an if so we only wait if the condition isn't met already
            auto* const ifp = new AstIf{
                flp, new AstLogNot{flp, condp},
                new AstEventControl{flp,
                                    new AstSenTree{flp, new AstSenItem{flp, VEdgeType::ET_TRUE,
                                                                       condp->cloneTree(false)}},
                                    nullptr}};
            if (stmtsp) AstNode::addNext<AstNode, AstNode>(ifp, stmtsp);
            nodep->replaceWith(ifp);
        } else {
            // We are using a global sentree, so we cannot use ET_TRUE, as that could lead to the
            // active region never converging. Because of this, we need to use ET_CHANGED in a
            // loop.
            AstEventControl* const controlp = new AstEventControl{
                flp,
                new AstSenTree{
                    flp, new AstSenItem{flp, VEdgeType::ET_CHANGED, condp->cloneTree(false)}},
                nullptr};
            controlp->user2(true);  // Commit immediately
            AstLoop* const loopp = new AstLoop{flp};
            loopp->addStmtsp(new AstLoopTest{flp, loopp, new AstLogNot{flp, condp}});
            loopp->addStmtsp(controlp);
            if (stmtsp) AstNode::addNext<AstNode, AstNode>(loopp, stmtsp);
            nodep->replaceWith(loopp);
        }
        VL_DO_DANGLING(nodep->deleteTree(), nodep);
    }
    void visit(AstBegin* nodep) override {
        VL_RESTORER(m_procp);
        VL_RESTORER(m_hasProcess);
        m_hasProcess |= hasFlags(nodep, T_HAS_PROC);
        m_procp = nodep;
        if (m_hasProcess) nodep->setNeedProcess();
        iterateChildren(nodep);
        const AstFork* const forkp = VN_CAST(nodep->backp(), Fork);
        // Observed deferred reports are resumed directly by their region scheduler.  Giving
        // these branch processes an Active/Reactive scheduler is unnecessary and, for a
        // structural assertion, would leak a vlProcess reference into static evaluation code
        // when V3Fork extracts the branch task.
        if (hasFlags(nodep, T_HAS_PROC) && !(forkp && forkp->deferredReport())) {
            addProcessScheduler(nodep);
        }
    }
    void visit(AstFork* nodep) override {
        if (nodep->user1SetOnce()) return;
        UINFO(9, "control-visit " << nodep);
        v3Global.setUsesTiming();

        // Create a unique name for this fork
        nodep->name("__Vfork_" + std::to_string(++m_forkCnt));

        // TODO: Should process nodep->stmtsp() in case an earlier pass
        //       inserted something there, but as of today we don't need to.

        // Process and name each fork
        size_t idx = 0;  // Index for naming begins
        for (AstBegin *itemp = nodep->forksp(), *nextp; itemp; itemp = nextp) {
            nextp = VN_AS(itemp->nextp(), Begin);
            iterate(itemp);
            // Note: Even if we do not find any awaits, we cannot simply inline
            // the process here, as new awaits could be added later.

            // Name the begin (later the name will be used for a new function)
            itemp->name(nodep->name() + "__" + std::to_string(idx++));
        }
        if (!nodep->joinType().joinNone()) makeForkJoin(nodep);
    }

    //--------------------
    void visit(AstVar*) override {}  // Accelerate
    void visit(AstNode* nodep) override { iterateChildren(nodep); }

public:
    // CONSTRUCTORS
    TimingControlVisitor(AstNetlist* const nodep, const MutableEventHandles& eventHandles)
        : m_eventHandles{eventHandles}
        , m_netlistp{nodep} {
        iterate(nodep);

        // If there is no static #0 in the design, but an unknown delay was found,
        // and the user did not specify preference, then warn on all unknown delays
        // as we will be assuming they can be #0, which can cause performance degradation.
        for (FileLine* const flp : m_unknownDelayFlps) {
            flp->v3warn(ZERODLY,
                        "Value of # delay control statically unknown. Assuming it can be #0.\n"
                            << flp->warnMore()  //
                            << "... If all # delays are non-zero at runtime,\n"
                            << flp->warnMore()  //
                            << "... use '--no-sched-zero-delay' for improved performance.\n"
                            << flp->warnMore()  //
                            << "... If a real #0 is expected at runtime,\n"
                            << flp->warnMore()  //
                            << "... use '--sched-zero-delay' to suppress this warning.");
        }
    }
    ~TimingControlVisitor() override {
        V3Stats::addStat("Timing, known #0 delays", m_statZeroDelays);
        V3Stats::addStat("Timing, known #const delays", m_statConstDelays);
        V3Stats::addStat("Timing, unknown #variable delays", m_statVariableDelays);
        V3Stats::addStat("Timing, dynamic member NBAs", m_statDynamicMemberNbas);
        V3Stats::addStat("Timing, dynamic triggers", m_statDynamicTriggers);
        V3Stats::addStat("Timing, dynamic direct events", m_statDynamicDirectEvents);
        V3Stats::addStat("Timing, dynamic sampled direct events", m_statDynamicSampledEvents);
        V3Stats::addStat("Timing, dynamic complex events", m_statDynamicComplexEvents);
        V3Stats::addStat("Timing, dynamic ordinary predicates", m_statDynamicPredicates);
        V3Stats::addStat("Timing, static four-state edge controls", m_statStaticFourstateEdges);
    }
};

//######################################################################
// Timing class functions

void V3Timing::timingAll(AstNetlist* nodep) {
    UINFO(2, __FUNCTION__ << ":");
    {
        const VNUser1InUse m_user1InUse;
        const VNUser2InUse m_user2InUse;
        const MutableEventHandles eventHandles{nodep};
        { TimingSuspendableVisitor{nodep, eventHandles}; }
        if (v3Global.usesTiming()) TimingControlVisitor{nodep, eventHandles};
    }
    V3Global::dumpCheckGlobalTree("timing", 0, dumpTreeEitherLevel() >= 3);
}
