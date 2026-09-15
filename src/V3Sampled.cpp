// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
// DESCRIPTION: Verilator: Removal of SAMPLED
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
// V3Sampled's Transformations:
//
// Top Scope:
//   Replace each variable reference under SAMPLED with a new variable.
//   Remove SAMPLED.
//
//*************************************************************************

#include "V3PchAstNoMT.h"  // VL_MT_DISABLED_CODE_UNIT

#include "V3Sampled.h"

VL_DEFINE_DEBUG_FUNCTIONS;

//######################################################################
// Clock state, as a visitor of each AstNode

class SampledVisitor final : public VNVisitor {
    // NODE STATE
    //  AstVarScope::user1()  -> AstVarScope*. The VarScope that stores sampled value
    //  AstVarRef::user1()    -> bool. Whether already converted
    const VNUser1InUse m_user1InUse;

    // STATE - for current visit position (use VL_RESTORER)
    AstScope* m_scopep = nullptr;  // Current scope
    bool m_inSampled = false;  // True inside a sampled expression

    // METHODS

    static bool isForkDynScopeReference(const AstNodeExpr* exprp) {
        const AstNodeExpr* fromp = exprp;
        if (const AstMemberSel* const memberselp = VN_CAST(fromp, MemberSel)) {
            fromp = memberselp->fromp();
        }
        if (const AstNullCheck* const nullp = VN_CAST(fromp, NullCheck)) fromp = nullp->lhsp();
        const AstNodeVarRef* const refp = VN_CAST(fromp, NodeVarRef);
        if (!refp) return false;
        const AstClassRefDType* const dtypep
            = VN_CAST(refp->dtypep()->skipRefp(), ClassRefDType);
        return dtypep && dtypep->classp()
               && dtypep->classp()->name().find("__VDynScope_") != string::npos;
    }

    AstVarScope* createSampledVar(AstVarScope* vscp) {
        if (vscp->user1p()) return VN_AS(vscp->user1p(), VarScope);
        const AstVar* const varp = vscp->varp();
        AstScope* const sourceScopep = vscp->scopep();
        const string newvarname
            = "__Vsampled_" + sourceScopep->nameDotless() + "__" + varp->name();
        FileLine* const flp = vscp->fileline();
        AstVar* const newvarp = new AstVar{flp, VVarType::MODULETEMP, newvarname, varp->dtypep()};
        // The sampled value belongs to the variable being sampled, not to the scope containing
        // the assertion.  These are normally identical, but differ when a class method samples
        // a static class/package member.  Placing the backing variable in the method's object
        // scope makes the top-level sample routine emit an invalid static access to an instance
        // member, and also makes the first assertion to visit a cross-scope variable determine
        // its storage owner.
        sourceScopep->modp()->addStmtsp(newvarp);
        AstVarScope* const newvscp = new AstVarScope{flp, sourceScopep, newvarp};
        newvarp->sampled(true);
        vscp->user1p(newvscp);
        sourceScopep->addVarsp(newvscp);
        // At the top of _eval, assign them (use valuep here as temporary storage during V3Sched)
        newvarp->valuep(new AstVarRef{flp, vscp, VAccess::READ});
        UINFO(4, "New Sampled: " << newvscp);
        return newvscp;
    }

    // VISITORS
    void visit(AstScope* nodep) override {
        VL_RESTORER(m_scopep);
        m_scopep = nodep;
        iterateChildren(nodep);
    }
    void visit(AstSampled* nodep) override {
        // A fork dynamic-scope member is already private storage in the root attempt's coroutine
        // frame.  Sampling its handle into a module temporary would both destroy reentrancy and
        // try to access a function-local argument from the global sample routine.  Design values
        // used to initialize or update the member are sampled separately before they are stored.
        const AstNodeExpr* const exprp = VN_CAST(nodep->exprp(), NodeExpr);
        if (nodep->internal() && exprp && isForkDynScopeReference(exprp)) {
            nodep->replaceWith(nodep->exprp()->unlinkFrBack());
            VL_DO_DANGLING(pushDeletep(nodep), nodep);
            return;
        }
        VL_RESTORER(m_inSampled);
        m_inSampled = true;
        iterateChildren(nodep);
        nodep->replaceWith(nodep->exprp()->unlinkFrBack());
        VL_DO_DANGLING(pushDeletep(nodep), nodep);
    }
    void visit(AstVarRef* nodep) override {
        iterateChildren(nodep);
        // Constant-pool entries cannot change between sampling and evaluation.  In particular,
        // sampling one must not create a backing variable in the synthetic constant-pool module,
        // whose variables are required to have constant initializers.
        if (m_inSampled && nodep->varp()->constPoolEntry()) {
            nodep->user1SetOnce();
            return;
        }
        // A dynamic-scope handle is part of the coroutine frame itself.  Keep that handle in
        // the expression while sampling any ordinary design values around it; attempting to
        // create module-level sampled storage for a task-local handle emits an inaccessible
        // function argument and aliases overlapping assertion attempts.
        if (m_inSampled && isForkDynScopeReference(nodep)) {
            nodep->user1SetOnce();
            return;
        }
        if (m_inSampled && !nodep->user1SetOnce()) {
            UASSERT_OBJ(nodep->access().isReadOnly(), nodep, "Should have failed in V3Access");
            AstVarScope* const varscp = nodep->varScopep();
            AstVarScope* const lastscp = createSampledVar(varscp);
            AstNode* const newp = new AstVarRef{nodep->fileline(), lastscp, VAccess::READ};
            newp->user1SetOnce();  // Don't sample this one
            nodep->replaceWith(newp);
            VL_DO_DANGLING(pushDeletep(nodep), nodep);
        }
    }

    //--------------------
    void visit(AstNode* nodep) override { iterateChildren(nodep); }

public:
    // CONSTRUCTORS
    explicit SampledVisitor(AstNetlist* netlistp) { iterate(netlistp); }
    ~SampledVisitor() override = default;
};

//######################################################################
// Sampled class functions

void V3Sampled::sampledAll(AstNetlist* nodep) {
    UINFO(2, __FUNCTION__ << ":");
    { SampledVisitor{nodep}; }  // Destruct before checking
    V3Global::dumpCheckGlobalTree("sampled", 0, dumpTreeEitherLevel() >= 3);
}
