// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
// DESCRIPTION: Verilator: Change names for __PVT__'s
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
// V3Name's Transformations:
//
//      Cell/Var's
//              Prepend __PVT__ to variable names
//*************************************************************************

#include "V3PchAstNoMT.h"  // VL_MT_DISABLED_CODE_UNIT

#include "V3Name.h"

#include "V3LanguageWords.h"
#include "V3MemberMap.h"
#include "V3UniqueNames.h"

#include <vector>

VL_DEFINE_DEBUG_FUNCTIONS;

//######################################################################
// Name state, as a visitor of each AstNode

class NameVisitor final : public VNVisitorConst {
    // NODE STATE
    // Cleared on Netlist
    //  AstCell::user1()        -> bool.  Set true if already processed
    //  AstScope::user1()       -> bool.  Set true if already processed
    //  AstVar::user1()         -> bool.  Set true if already processed
    const VNUser1InUse m_inuser1;

    // STATE - for current visit position (use VL_RESTORER)
    const AstNodeModule* m_modp = nullptr;  // Current module
    const AstVar* m_processMemberp = nullptr;  // ABI member used by raw runtime comparison code

    // Rename struct / union field properly
    std::vector<V3UniqueNames> m_nameStack;  // Hierarchy-based renames

    void renameKeywordCheck(AstNode* nodep) {
        const std::string rsvd = V3LanguageWords::isKeyword(nodep->name());
        if (rsvd != "") {
            nodep->v3warn(SYMRSVDWORD, "Symbol matches " + rsvd + ": " << nodep->prettyNameQ());
            const string newname = "__SYM__"s + nodep->name();
            nodep->name(newname);
            nodep->editCountInc();
        }
    }

    // METHODS
    void rename(AstNode* nodep, bool addPvt) {
        if (!nodep->user1()) {  // Not already done
            if (addPvt) {
                const string newname = "__PVT__"s + nodep->name();
                nodep->name(newname);
                nodep->editCountInc();
            } else if (VN_IS(nodep, CFunc) && VN_AS(nodep, CFunc)->isConstructor()) {
            } else if (v3Global.opt.emitAccessors() && VN_IS(nodep, Var)
                       && VN_AS(nodep, Var)->isSigPublic()) {
                const string newname = "__Vm_sig_" + nodep->name();
                nodep->name(newname);
                nodep->editCountInc();
            } else {
                renameKeywordCheck(nodep);
            }
            nodep->user1(1);
        }
    }

    // VISITORS
    void visit(AstNodeModule* nodep) override {
        VL_RESTORER(m_modp);
        m_modp = nodep;
        iterateChildrenConst(nodep);
        rename(nodep, false);
    }
    // Add __PVT__ to names of local signals
    void visit(AstVar* nodep) override {
        // Don't iterate... Don't need temps for RANGES under the Var.
        // Public class members named like the Verilator-generated class
        // methods would collide with those methods in the emitted C++ class,
        // so they need privatizing even though they are public.
        bool generatedMethodCollision = false;
        if (const AstClass* const classp = VN_CAST(m_modp, Class)) {
            if (nodep->name() == "typeName"
                || (nodep->name() == "clone" && !classp->isInterfaceClass()
                    && !classp->isVirtual())) {
                generatedMethodCollision = true;
            }
        }
        // Runtime comparison operators and process helpers refer to this ABI member by name.
        const bool processMember = nodep == m_processMemberp;
        if (processMember) nodep->protect(false);
        rename(nodep,
               ((!m_modp || !m_modp->isTop())
                && (!nodep->isSigPublic() || generatedMethodCollision)
                && !nodep->isFuncLocal()  // Isn't exposed, and would mess up dpi import wrappers
                && !nodep->isTemp()  // Don't bother to rename internal signals
                && !processMember));
        iterateChildrenConst(nodep);
    }
    void visit(AstCFunc* nodep) override {
        if (!nodep->user1()) {
            iterateChildrenConst(nodep);
            rename(nodep, false);
        }
    }
    void visit(AstVarRef* nodep) override { iterateConst(nodep->varp()); }
    void visit(AstCell* nodep) override {
        if (!nodep->user1()) {
            UASSERT_OBJ(nodep->modp(), nodep, "Cell has no module during name processing");
            rename(nodep, (!nodep->modp()->modPublic() && !VN_IS(nodep->modp(), ClassPackage)));
            iterateChildrenConst(nodep);
        }
    }
    void visit(AstNodeUOrStructDType* nodep) override {
        if (nodep->packed()) {
            m_nameStack.emplace_back("", false);
            m_nameStack.back().get("get");
            m_nameStack.back().get("set");
        }
        iterateChildrenConst(nodep);
        if (nodep->packed()) m_nameStack.pop_back();
    }
    void visit(AstMemberDType* nodep) override {
        if (!nodep->user1()) {
            if (!m_nameStack.empty()) {  // Packed member field
                renameKeywordCheck(nodep);
                nodep->name(m_nameStack.back().get(nodep->name()));
                nodep->user1(1);
            } else {
                rename(nodep, true);
            }
            iterateChildrenConst(nodep);
        }
    }
    void visit(AstMemberSel* nodep) override {
        if (!nodep->user1()) {
            rename(nodep, true);
            iterateChildrenConst(nodep);
        }
    }
    void visit(AstStructSel* nodep) override {
        if (!nodep->user1()) {
            rename(nodep, true);
            iterateChildrenConst(nodep);
        }
    }
    void visit(AstScope* nodep) override {
        if (!nodep->user1SetOnce()) {
            if (nodep->aboveScopep()) iterateConst(nodep->aboveScopep());
            if (nodep->aboveCellp()) iterateConst(nodep->aboveCellp());
            UASSERT_OBJ(nodep->isTop() || VN_IS(m_modp, Class) || VN_IS(m_modp, ClassPackage)
                            || (nodep->aboveScopep() && nodep->aboveCellp()),
                        nodep, "Non-top scope has no instance parent during name processing");
            // Always recompute name (as many levels above scope may have changed)
            // Same formula as V3Scope
            nodep->name(nodep->isTop()         ? "TOP"
                        : VN_IS(m_modp, Class) ? ("TOP." + m_modp->name())
                        : VN_IS(m_modp, ClassPackage)
                            ? ("TOP." + m_modp->name())
                            : (nodep->aboveScopep()->name() + "." + nodep->aboveCellp()->name()));
            nodep->editCountInc();
            iterateChildrenConst(nodep);
        }
    }

    //--------------------
    void visit(AstNode* nodep) override { iterateChildrenConst(nodep); }

public:
    // CONSTRUCTORS
    explicit NameVisitor(AstNetlist* nodep) {
        // References may visit a variable before its owning class is visited. Identify this
        // ABI field from its declaration rather than the current reference's module context.
        for (const AstNodeModule* modp = nodep->modulesp(); modp;
             modp = VN_AS(modp->nextp(), NodeModule)) {
            const AstClass* const classp = VN_CAST(modp, Class);
            if (!classp || classp->origName() != "process"
                || classp->fileline()->filename() != V3Options::getStdPackagePath()) {
                continue;
            }
            for (const AstNode* itemp = classp->stmtsp(); itemp; itemp = itemp->nextp()) {
                const AstVar* const varp = VN_CAST(itemp, Var);
                if (varp && varp->origName() == "m_process") m_processMemberp = varp;
            }
        }
        iterateConst(nodep);
    }
    ~NameVisitor() override = default;
};

//######################################################################
// Name class functions

void V3Name::nameAll(AstNetlist* nodep) {
    UINFO(2, __FUNCTION__ << ":");
    { NameVisitor{nodep}; }  // Destruct before checking
    V3Global::dumpCheckGlobalTree("name", 0, dumpTreeEitherLevel() >= 6);
}
