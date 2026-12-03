// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
// DESCRIPTION: Verilator: Handle SV classes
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
// V3CUse's Transformations:
//
// Each module:
//   Each cell:
//      Create CUse for cell forward declaration
//   Search for dtypes referencing class, and create CUse for forward declaration
//
//*************************************************************************

#include "V3PchAstNoMT.h"  // VL_MT_DISABLED_CODE_UNIT

#include "V3CUse.h"

#include <unordered_map>
#include <vector>

VL_DEFINE_DEBUG_FUNCTIONS;

//######################################################################

// Visit within a module all nodes and data types they reference, finding
// any classes so we can make sure they are defined when Verilated code
// compiles
class CUseVisitor final : public VNVisitorConst {
    // NODE STATE
    //  AstNode::user1()     -> bool.  True if already visited
    const VNUser1InUse m_inuser1;

    // MEMBERS
    AstNodeModule* const m_modp;  // Current module
    const std::map<const AstCFunc*, const AstNodeModule*>& m_funcOwners;
    const std::map<const AstVar*, const AstNodeModule*>& m_varOwners;
    std::map<std::string, std::pair<FileLine*, VUseType>> m_didUse;  // What we already used

    // METHODS
    void addNewUse(const AstNode* nodep, VUseType useType, const string& name) {
        auto e = m_didUse.emplace(name, std::make_pair(nodep->fileline(), useType));
        if (e.second || ((e.first->second.second & useType) != useType)) {
            e.first->second.second = e.first->second.second | useType;
        }
    }
    void addClassRefUse(const AstNode* nodep, const AstClassRefDType* dtypep) {
        addNewUse(nodep, VUseType::INT_FWD_CLASS, dtypep->classp()->name());
        if (const AstClassPackage* const packagep = dtypep->classp()->classOrPackagep()) {
            addNewUse(nodep, VUseType::IMP_INCLUDE, packagep->name());
        }
    }
    void addIfaceRefUse(const AstNode* nodep, const AstIfaceRefDType* dtypep) {
        const string& name = dtypep->ifaceViaCellp()->name();
        addNewUse(nodep, VUseType::INT_FWD_CLASS, name);
        // Virtual interface members require the complete interface in implementation files.
        // A reusable library implementation cannot rely on the project symbol-table header
        // to provide this include transitively.
        addNewUse(nodep, VUseType::IMP_INCLUDE, name);
    }

    // VISITORS
    void visit(AstClassRefDType* nodep) override { addClassRefUse(nodep, nodep); }
    void visit(AstIfaceRefDType* nodep) override { addIfaceRefUse(nodep, nodep); }
    void visit(AstCFunc* nodep) override {
        if (nodep->user1SetOnce()) return;
        iterateAndNextConstNull(nodep->argsp());
        iterateAndNextConstNull(nodep->stmtsp());
    }
    void visit(AstNodeCCall* nodep) override {
        const AstCFunc* const funcp = nodep->funcp();
        const auto ownerIt = m_funcOwners.find(funcp);
        if (ownerIt != m_funcOwners.end()) {
            const AstNodeModule* const ownerp = ownerIt->second;
            const AstClassPackage* packagep = VN_CAST(ownerp, ClassPackage);
            if (const AstClass* const classp = VN_CAST(ownerp, Class)) {
                packagep = classp->classOrPackagep();
            }
            if (packagep) addNewUse(nodep, VUseType::IMP_INCLUDE, packagep->name());
            if (const AstPackage* const svPackagep = VN_CAST(ownerp, Package)) {
                addNewUse(nodep, VUseType::IMP_INCLUDE, svPackagep->name());
            }
        }
        for (const AstNode* argp = funcp->argsp(); argp; argp = argp->nextp()) {
            if (const AstVar* const varp = VN_CAST(argp, Var)) iterateConst(varp->dtypep());
        }
        if (nodep->dtypep()) iterateConst(nodep->dtypep());
        iterateChildrenConst(nodep);
    }
    void visit(AstCReturn* nodep) override {
        UASSERT_OBJ(!nodep->user1SetOnce(), nodep, "Visited same return twice");
        iterateConst(nodep->lhsp()->dtypep());
        iterateChildrenConst(nodep);
    }
    void visit(AstMemberSel* nodep) override {
        if (nodep->user1SetOnce()) return;
        // Lowered member expressions may have a storage dtype distinct from the declaration.
        // Follow the selected variable as well so nested virtual interface accesses retain
        // their implementation include.
        iterateConst(nodep->varp()->dtypep());
        if (nodep->dtypep()) iterateConst(nodep->dtypep());
        iterateChildrenConst(nodep);
    }
    void visit(AstVarRef* nodep) override {
        const auto ownerIt = m_varOwners.find(nodep->varp());
        if (ownerIt != m_varOwners.end()) {
            const AstNodeModule* const ownerp = ownerIt->second;
            const AstClassPackage* packagep = VN_CAST(ownerp, ClassPackage);
            if (const AstClass* const classp = VN_CAST(ownerp, Class)) {
                packagep = classp->classOrPackagep();
            }
            if (packagep) addNewUse(nodep, VUseType::IMP_INCLUDE, packagep->name());
            if (const AstPackage* const svPackagep = VN_CAST(ownerp, Package)) {
                // Stable table accessors already declare their type in the caller header;
                // importing their project-owned $unit would invalidate unrelated libraries.
                if (!svPackagep->isDollarUnit() && !nodep->selfPointer().isVarAccessor()
                    && !nodep->varp()->constPoolEntry()) {
                    addNewUse(nodep, VUseType::IMP_INCLUDE, svPackagep->name());
                }
            }
        }
        // Timing lowering may give an event reference a scalar storage dtype while the
        // underlying declaration remains a virtual interface, including inherited statics.
        iterateConst(nodep->varp()->dtypep());
        if (nodep->dtypep()) iterateConst(nodep->dtypep());
        iterateChildrenConst(nodep);
    }
    void visit(AstNodeDType* nodep) override {
        if (nodep->user1SetOnce()) return;  // Process once
        if (nodep->virtRefDTypep()) iterateConst(nodep->virtRefDTypep());
        if (nodep->virtRefDType2p()) iterateConst(nodep->virtRefDType2p());

        // Add a CUse for every struct that requires a declaration
        AstNodeUOrStructDType* const stypep = VN_CAST(nodep->skipRefp(), NodeUOrStructDType);
        if (stypep && stypep->classOrPackagep()) {
            addNewUse(nodep, VUseType::INT_INCLUDE, stypep->classOrPackagep()->name());
            iterateChildrenConst(stypep);
        } else if (const AstClassRefDType* const classp
                   = VN_CAST(nodep->skipRefp(), ClassRefDType)) {
            addClassRefUse(nodep, classp);
        } else if (const AstIfaceRefDType* const ifacep
                   = VN_CAST(nodep->skipRefp(), IfaceRefDType)) {
            addIfaceRefUse(nodep, ifacep);
        }
    }
    void visit(AstNode* nodep) override {
        if (nodep->user1SetOnce()) return;  // Process once
        if (nodep->dtypep()) iterateConst(nodep->dtypep());
        iterateChildrenConst(nodep);
    }
    void visit(AstCell* nodep) override {
        if (nodep->user1SetOnce()) return;  // Process once
        if (v3Global.opt.outputGroupsStable() && VN_IS(nodep->modp(), ClassPackage)) {
            iterateChildrenConst(nodep);
            return;
        }
        addNewUse(nodep, VUseType::INT_FWD_CLASS, nodep->modp()->name());
        addNewUse(nodep, VUseType::IMP_INCLUDE, nodep->modp()->name());
        iterateChildrenConst(nodep);
    }

public:
    // Uses of one function's body, named as the module's CUse nodes
    CUseVisitor(AstCFunc* funcp,
                const std::map<const AstCFunc*, const AstNodeModule*>& funcOwners,
                const std::map<const AstVar*, const AstNodeModule*>& varOwners,
                const std::unordered_map<std::string, const AstCUse*>& modUses)
        : m_modp{nullptr}
        , m_funcOwners{funcOwners}
        , m_varOwners{varOwners} {
        iterateConst(funcp);
        std::vector<const AstCUse*> uses;
        for (const auto& used : m_didUse) {
            if (!used.second.second.containsAny(VUseType::IMP_INCLUDE)) continue;
            const auto it = modUses.find(used.first);
            UASSERT_OBJ(it != modUses.end(), funcp, "Function use missing from its module");
            uses.push_back(it->second);
        }
        funcp->impUses(std::move(uses));
    }
    // CONSTRUCTORS
    CUseVisitor(AstNodeModule* modp,
                const std::map<const AstCFunc*, const AstNodeModule*>& funcOwners,
                const std::map<const AstVar*, const AstNodeModule*>& varOwners)
        : m_modp{modp}
        , m_funcOwners{funcOwners}
        , m_varOwners{varOwners} {
        iterateConst(modp);

        for (const auto& used : m_didUse) {
            AstCUse* const newp = new AstCUse{used.second.first, used.second.second, used.first};
            m_modp->addStmtsp(newp);
            UINFO(8, "Insert " << newp);
        }
    }
    ~CUseVisitor() override = default;
    VL_UNCOPYABLE(CUseVisitor);
};

//######################################################################
// Class class functions

void V3CUse::cUseAll() {
    UINFO(2, __FUNCTION__ << ":");
    std::map<const AstCFunc*, const AstNodeModule*> funcOwners;
    std::map<const AstVar*, const AstNodeModule*> varOwners;
    for (AstNodeModule* modp = v3Global.rootp()->modulesp(); modp;
         modp = VN_AS(modp->nextp(), NodeModule)) {
        for (AstNode* nodep = modp->stmtsp(); nodep; nodep = nodep->nextp()) {
            if (const AstCFunc* const funcp = VN_CAST(nodep, CFunc))
                funcOwners.emplace(funcp, modp);
            if (const AstVar* const varp = VN_CAST(nodep, Var)) varOwners.emplace(varp, modp);
        }
    }
    // Call visitor separately for each module, so visitor state is cleared
    for (AstNodeModule* modp = v3Global.rootp()->modulesp(); modp;
         modp = VN_AS(modp->nextp(), NodeModule)) {
        // Insert under this module; someday we should e.g. make Ast
        // for each output file and put under that
        CUseVisitor{modp, funcOwners, varOwners};
        // Stable output splits a module's functions over many files: record what each
        // function needs, so a file includes only the headers of its own functions
        if (!v3Global.opt.outputGroupsStable()) continue;
        std::unordered_map<std::string, const AstCUse*> modUses;
        for (AstNode* nodep = modp->stmtsp(); nodep; nodep = nodep->nextp()) {
            if (const AstCUse* const usep = VN_CAST(nodep, CUse)) {
                if (usep->useType().containsAny(VUseType::IMP_INCLUDE)) {
                    modUses.emplace(usep->name(), usep);
                }
            }
        }
        for (AstNode* nodep = modp->stmtsp(); nodep; nodep = nodep->nextp()) {
            if (AstCFunc* const funcp = VN_CAST(nodep, CFunc)) {
                CUseVisitor{funcp, funcOwners, varOwners, modUses};
            }
        }
    }
    V3Global::dumpCheckGlobalTree("cuse", 0, dumpTreeEitherLevel() >= 3);
}
