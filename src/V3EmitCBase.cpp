// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
// DESCRIPTION: Verilator: Emit C++ for tree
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

#include "V3PchAstMT.h"

#include "V3EmitCBase.h"

#include "V3Stats.h"
#include "V3Task.h"

VL_DEFINE_DEBUG_FUNCTIONS;

//######################################################################
// EmitCParentModule implementation

EmitCParentModule::EmitCParentModule() {
    const auto setAll = [](AstNodeModule* modp) -> void {
        for (AstNode* nodep = modp->stmtsp(); nodep; nodep = nodep->nextp()) {
            if (VN_IS(nodep, CFunc) || VN_IS(nodep, Var) || VN_IS(nodep, NodeCoverDecl)) {
                nodep->user4p(modp);
            }
        }
        modp->foreach([&](AstNodeCoverDecl* nodep) { nodep->user4p(modp); });
    };
    for (AstNode* modp = v3Global.rootp()->modulesp(); modp; modp = modp->nextp()) {
        setAll(VN_AS(modp, NodeModule));
    }
    setAll(v3Global.rootp()->constPoolp()->modp());
}

//######################################################################
// EmitCUtil implementation

namespace {

const AstNodeModule* emittedModulep(const AstNodeModule* const modp) {
    if (const AstClass* const classp = VN_CAST(modp, Class)) {
        if (classp->classOrPackagep()) return classp->classOrPackagep();
    }
    return modp;
}

bool isBuiltinLibraryModule(const AstNodeModule* const modp) {
    return modp->fileline()->filename() == V3Options::getStdPackagePath();
}

class LibraryProjectDependencyVisitor final : public VNVisitorConst {
    const AstNodeModule* const m_modp;
    std::set<const AstNodeDType*> m_visitedDTypes;
    std::set<const AstNodeModule*> m_dependencies;

    bool checkModule(const AstNodeModule* modp) {
        modp = emittedModulep(modp);
        if (!modp || modp == m_modp) return false;
        if (!modp->internal()) m_dependencies.emplace(modp);
        return true;
    }

    void visitDType(AstNodeDType* const nodep) {
        if (!m_visitedDTypes.emplace(nodep).second) return;
        if (nodep->dtypep() && nodep->dtypep() != nodep) iterateConst(nodep->dtypep());
        if (nodep->virtRefDTypep()) iterateConst(nodep->virtRefDTypep());
        if (nodep->virtRefDType2p()) iterateConst(nodep->virtRefDType2p());
        iterateChildrenConst(nodep);
    }

    void visit(AstClassRefDType* nodep) override {
        // The referenced class package is analyzed separately.  Following its dtype graph here
        // makes every UVM class rewalk much of the complete UVM type closure, turning this pass
        // quadratic.  The module dependency fixed point below propagates any project-owned type.
        if (checkModule(nodep->classp()) || checkModule(nodep->classOrPackagep())) return;
        visitDType(nodep);
    }
    void visit(AstIfaceRefDType* nodep) override {
        if (checkModule(nodep->ifaceViaCellp())) return;
        visitDType(nodep);
    }
    void visit(AstNodeUOrStructDType* nodep) override {
        if (checkModule(nodep->classOrPackagep())) return;
        visitDType(nodep);
    }
    void visit(AstRefDType* nodep) override {
        if (checkModule(nodep->classOrPackagep())) return;
        visitDType(nodep);
    }
    void visit(AstNodeDType* nodep) override { visitDType(nodep); }
    void visit(AstNode* nodep) override {
        if (nodep->dtypep()) iterateConst(nodep->dtypep());
        iterateChildrenConst(nodep);
    }

public:
    explicit LibraryProjectDependencyVisitor(const AstNodeModule* const modp)
        : m_modp{modp} {
        iterateConst(const_cast<AstNodeModule*>(modp));
        if (const AstClassPackage* const packagep = VN_CAST(modp, ClassPackage)) {
            iterateConst(packagep->classp());
        }
    }
    const std::set<const AstNodeModule*>& dependencies() const { return m_dependencies; }
};

class LibrarySymsDependencyVisitor final : public VNVisitorConst {
    bool m_required = false;

    void check(const VSelfPointerText& selfPointer) {
        if (selfPointer.isVlSym() && !selfPointer.isProtectedAccessor()) m_required = true;
    }
    void visit(AstNodeVarRef* nodep) override { check(nodep->selfPointer()); }
    void visit(AstNodeCCall* nodep) override {
        // Descope also passes referenced scopes through the hidden C++ argument list.
        // A caller that supplies a direct scope address needs the project layout even
        // when its receiver uses an opaque library accessor.
        if (nodep->argTypes().find("vlSymsp->") != string::npos) m_required = true;
        if (!m_required) iterateChildrenConst(nodep);
    }
    void visit(AstCCall* nodep) override {
        check(nodep->selfPointer());
        visit(static_cast<AstNodeCCall*>(nodep));
    }
    void visit(AstNode* nodep) override {
        if (!m_required) iterateChildrenConst(nodep);
    }

public:
    explicit LibrarySymsDependencyVisitor(const AstNodeModule* modp) {
        iterateConst(const_cast<AstNodeModule*>(modp));
        if (const AstClassPackage* const packagep = VN_CAST(modp, ClassPackage)) {
            iterateConst(packagep->classp());
        }
    }
    bool required() const { return m_required; }
};

class LibraryAbiVarVisitor final : public VNVisitorConst {
    std::set<const AstVar*> m_varps;

    void visit(AstNodeVarRef* nodep) override {
        if (nodep->selfPointer().isVarAccessor() || nodep->varp()->constPoolEntry()) {
            m_varps.emplace(nodep->varp());
        }
        iterateChildrenConst(nodep);
    }
    void visit(AstNode* nodep) override { iterateChildrenConst(nodep); }

public:
    explicit LibraryAbiVarVisitor(const std::set<const AstNodeModule*>& libraryModules) {
        for (const AstNodeModule* modp : libraryModules) {
            iterateConst(const_cast<AstNodeModule*>(modp));
            if (const AstClassPackage* const packagep = VN_CAST(modp, ClassPackage)) {
                iterateConst(packagep->classp());
            }
        }
    }
    const std::set<const AstVar*>& varps() const { return m_varps; }
};

class LibraryCoverageVisitor final : public VNVisitorConst {
    std::set<const AstNodeModule*> m_modules;

    void record(AstNodeCoverDecl* declp) {
        m_modules.emplace(EmitCParentModule::get(declp->dataDeclThisp()));
    }
    void visit(AstNodeCoverDecl* nodep) override { record(nodep); }
    void visit(AstCoverInc* nodep) override {
        record(nodep->declp());
        iterateChildrenConst(nodep);
    }
    void visit(AstNode* nodep) override { iterateChildrenConst(nodep); }

public:
    explicit LibraryCoverageVisitor(const AstNodeModule* modp) {
        iterateConst(const_cast<AstNodeModule*>(modp));
        if (const AstClassPackage* const packagep = VN_CAST(modp, ClassPackage)) {
            iterateConst(packagep->classp());
        }
    }
    const std::set<const AstNodeModule*>& modules() const { return m_modules; }
};

bool hasDepthSplitTemporary(const AstNodeModule* const modp) {
    bool sensitive = false;
    const auto findDepthTemp = [&sensitive](const AstNode* const treep) {
        treep->foreach([&](const AstVar* const varp) {
            // V3Depth can choose a different split point after otherwise harmless whole-design
            // optimization changes. Keep such implementations project-local; their stable
            // declarations can still be used by cached library callers.
            if (varp->name().rfind("__Vdeeptemp", 0) == 0) sensitive = true;
        });
    };
    findDepthTemp(modp);
    if (const AstClassPackage* const packagep = VN_CAST(modp, ClassPackage)) {
        findDepthTemp(packagep->classp());
    }
    return sensitive;
}

}  // namespace

std::set<const AstVar*>
EmitCUtil::libraryAbiVarps(const std::set<const AstNodeModule*>& libraryModules) {
    const LibraryAbiVarVisitor visitor{libraryModules};
    return visitor.varps();
}

bool EmitCUtil::modNeedsProjectSyms(const AstNodeModule* modp) {
    // Emission does not mutate self pointers. Scan each implementation once, including class
    // bodies emitted with a ClassPackage, rather than rescanning every split output file.
    static const std::set<const AstNodeModule*> s_required = [] {
        std::set<const AstNodeModule*> required;
        for (const AstNodeModule* modp = v3Global.rootp()->modulesp(); modp;
             modp = VN_AS(modp->nextp(), NodeModule)) {
            if (VN_IS(modp, Class)) continue;
            if (LibrarySymsDependencyVisitor{modp}.required()) required.emplace(modp);
        }
        return required;
    }();
    return s_required.count(emittedModulep(modp));
}

std::vector<const AstNodeModule*> EmitCUtil::libraryCoverageModules(const AstNodeModule* modp) {
    const LibraryCoverageVisitor visitor{modp};
    std::vector<const AstNodeModule*> modules{visitor.modules().begin(), visitor.modules().end()};
    std::sort(modules.begin(), modules.end(),
              [](const AstNodeModule* lhs, const AstNodeModule* rhs) {
                  return moduleCoverageAccessorName(lhs) < moduleCoverageAccessorName(rhs);
              });
    return modules;
}

std::set<const AstNodeModule*> EmitCUtil::reusableLibraryModules() {
    // Header and implementation emission both need this classification after all lowering is
    // complete.  It is immutable at that point, and computing it twice is especially expensive
    // for class-heavy libraries, so retain the process-local result.
    static const std::set<const AstNodeModule*> s_reusable = [] {
        std::map<std::string, const AstNodeModule*> modulesByName;
        std::map<const AstCFunc*, const AstNodeModule*> functionModules;
        std::set<const AstNodeModule*> libraryCandidates;
        for (const AstNodeModule* modp = v3Global.rootp()->modulesp(); modp;
             modp = VN_AS(modp->nextp(), NodeModule)) {
            modulesByName.emplace(modp->name(), modp);
            for (const AstNode* itemp = modp->stmtsp(); itemp; itemp = itemp->nextp()) {
                if (const AstCFunc* const funcp = VN_CAST(itemp, CFunc)) {
                    functionModules.emplace(funcp, emittedModulep(modp));
                }
            }
            const AstPackage* const packagep = VN_CAST(modp, Package);
            // $unit combines declarations from library and project source files, so its generated
            // C++ can change whenever the user adds a top-level declaration even when the
            // package's first source location came from a library file.
            if (modInLibrary(modp) && (!modp->internal() || isBuiltinLibraryModule(modp))
                && (!modp->parameterizedSpecialization() || modp->libraryIntrinsicSpecialization())
                && !(packagep && packagep->isDollarUnit())) {
                libraryCandidates.emplace(modp);
            }
        }

        // A specialization originating in a library is not reusable when its emitted declaration
        // exposes a user type, or when its implementation directly uses project-owned code.
        // Header unsafety propagates through type references (for example
        // uvm_pool<string, uvm_resource#(virtual user_if)>), but implementation unsafety does not:
        // static archives may intentionally leave stable symbols to be resolved by the project.
        std::map<const AstNodeModule*, std::set<const AstNodeModule*>> includeDependencies;
        std::map<const AstNodeModule*, std::set<const AstNodeModule*>> typeDependencies;
        std::set<const AstNodeModule*> headerUnsafe;
        std::set<const AstNodeModule*> implementationUnsafe;
        std::set<const AstNodeModule*> depthUnsafe;
        std::set<const AstNodeModule*> hierarchyUnsafe;
        for (const AstNodeModule* const modp : libraryCandidates) {
            if (modNeedsProjectSyms(modp)) {
                implementationUnsafe.emplace(modp);
                hierarchyUnsafe.emplace(modp);
            }
            if (hasDepthSplitTemporary(modp)) {
                implementationUnsafe.emplace(modp);
                depthUnsafe.emplace(modp);
            }
            std::set<const AstNodeModule*>& moduleIncludes = includeDependencies[modp];
            for (const AstNode* itemp = modp->stmtsp(); itemp; itemp = itemp->nextp()) {
                const AstCUse* const usep = VN_CAST(itemp, CUse);
                if (!usep) continue;
                const auto depIt = modulesByName.find(usep->name());
                if (depIt == modulesByName.end()) {
                    implementationUnsafe.emplace(modp);  // Unknown ownership: fail closed.
                    continue;
                }
                const AstNodeModule* const depp = depIt->second;
                if (depp != modp && !depp->internal()) {
                    moduleIncludes.emplace(depp);
                    if (!libraryCandidates.count(depp)) implementationUnsafe.emplace(modp);
                }
            }
            const auto findProjectCall = [&implementationUnsafe, &libraryCandidates,
                                          &functionModules, modp](const AstNode* const treep) {
                treep->foreach([&implementationUnsafe, &libraryCandidates, &functionModules,
                                modp](const AstCCall* const callp) {
                    // A symbol-table bridge exposes no project class or layout to the
                    // caller. Its implementation is resolved by the consuming model.
                    if (callp->funcp()->isSymsBridge()) return;
                    // Late constructor/coverage splitting creates functions without an
                    // SV scope. Their actual declaration still identifies the owner.
                    const auto ownerIt = functionModules.find(callp->funcp());
                    if (ownerIt == functionModules.end()) {
                        implementationUnsafe.emplace(modp);
                        return;
                    }
                    const AstNodeModule* const depp = ownerIt->second;
                    if (!depp->internal() && !libraryCandidates.count(depp)) {
                        implementationUnsafe.emplace(modp);
                    }
                });
            };
            findProjectCall(modp);
            if (const AstClassPackage* const packagep = VN_CAST(modp, ClassPackage)) {
                findProjectCall(packagep->classp());
            }
            const LibraryProjectDependencyVisitor dependencyVisitor{modp};
            std::set<const AstNodeModule*>& moduleTypes = typeDependencies[modp];
            const std::set<const AstNodeModule*>& dependencies = dependencyVisitor.dependencies();
            moduleTypes.insert(dependencies.begin(), dependencies.end());
            moduleTypes.erase(modp);
            const auto directUnsafeIt
                = std::find_if(moduleTypes.begin(), moduleTypes.end(),
                               [&libraryCandidates](const AstNodeModule* const depp) {
                                   return !libraryCandidates.count(depp);
                               });
            if (directUnsafeIt != moduleTypes.end()) {
                headerUnsafe.emplace(modp);
                UINFO(4, "Library output direct project type: " << modp->name() << " -> "
                                                                << (*directUnsafeIt)->name());
            }
        }

        bool changed;
        do {
            changed = false;
            for (const AstNodeModule* const modp : libraryCandidates) {
                if (headerUnsafe.count(modp)) continue;
                if (std::any_of(typeDependencies.at(modp).begin(), typeDependencies.at(modp).end(),
                                [&headerUnsafe](const AstNodeModule* const depp) {
                                    return headerUnsafe.count(depp);
                                })) {
                    headerUnsafe.emplace(modp);
                    changed = true;
                }
            }
        } while (changed);

        std::set<const AstNodeModule*> reusable;
        for (const AstNodeModule* const modp : libraryCandidates) {
            const auto unsafeIncludeIt = std::find_if(
                includeDependencies.at(modp).begin(), includeDependencies.at(modp).end(),
                [&headerUnsafe](const AstNodeModule* const depp) {
                    return headerUnsafe.count(depp);
                });
            if (!headerUnsafe.count(modp) && !implementationUnsafe.count(modp)
                && unsafeIncludeIt == includeDependencies.at(modp).end()) {
                reusable.emplace(modp);
                continue;
            }
            string reason;
            if (headerUnsafe.count(modp)) {
                const auto unsafeTypeIt = std::find_if(
                    typeDependencies.at(modp).begin(), typeDependencies.at(modp).end(),
                    [&libraryCandidates, &headerUnsafe](const AstNodeModule* const depp) {
                        return !libraryCandidates.count(depp) || headerUnsafe.count(depp);
                    });
                reason = " exposes project-dependent type ";
                reason += unsafeTypeIt == typeDependencies.at(modp).end()
                              ? "<unknown>"
                              : (*unsafeTypeIt)->name();
            } else if (depthUnsafe.count(modp)) {
                reason = " has a whole-design-sensitive wide implementation";
            } else if (hierarchyUnsafe.count(modp)) {
                reason = " directly accesses the project symbol table";
            } else if (implementationUnsafe.count(modp)) {
                reason = " directly uses project-owned code";
            } else {
                reason = " includes project-dependent declaration " + (*unsafeIncludeIt)->name();
            }
            UINFO(4, "Library output kept project-local: " << modp->name() << reason);
        }
        return reusable;
    }();
    return s_reusable;
}

string EmitCUtil::prefixNameProtect(const AstNode* nodep) VL_MT_STABLE {
    const AstNodeModule* modp = VN_CAST(nodep, NodeModule);
    if (!modp) {
        if (const AstNodeDType* const dtypep = VN_CAST(nodep, NodeDType)) {
            if (const AstClassRefDType* const classRefp
                = VN_CAST(dtypep->skipRefp(), ClassRefDType)) {
                modp = classRefp->classp();
            } else if (const AstNodeUOrStructDType* const structp
                       = VN_CAST(dtypep->skipRefp(), NodeUOrStructDType)) {
                modp = structp->classOrPackagep();
            }
        }
    }
    if (!modp) modp = VN_CAST(nodep->user4p(), NodeModule);
    if (!modp) {
        if (const AstCUse* const usep = VN_CAST(nodep, CUse)) {
            // Only reusable-library prefixes depend on the referenced module. A normal
            // project prefix must not rescan all modules for every include in every split file.
            if (v3Global.opt.outputGroupsLibrary() > 0) {
                if (v3Global.opt.stats()) {
                    V3Stats::addStatSum("EmitC, Library include module searches", 1);
                }
                for (const AstNodeModule* candidatep = v3Global.rootp()->modulesp(); candidatep;
                     candidatep = VN_AS(candidatep->nextp(), NodeModule)) {
                    if (candidatep->name() == usep->name()) {
                        modp = candidatep;
                        break;
                    }
                }
            }
        }
    }
    const string& basePrefix
        = (v3Global.opt.outputGroupsLibrary() > 0 && modp && modInLibrary(modp))
              ? libraryPrefix()
              : v3Global.opt.modPrefix();
    const string prefix = basePrefix + "_" + VIdProtect::protect(nodep->name());
    // If all-uppercase prefix conflicts with a previous usage of the
    // prefix with different capitalization, rename to avoid conflict.
    // This is to support OSes where filename compares are non-case significant.
    // STATIC:
    static V3Mutex s_mutex;
    const V3LockGuard lock{s_mutex};  // Otherwise map access is unsafe
    static std::map<std::string, std::string> s_memoized;
    static std::map<std::string, std::string> s_ucToPrefix;
    // Memoize results
    const auto mit = s_memoized.find(prefix);
    if (mit != s_memoized.end()) return mit->second;
    //
    // Check capitalization
    const string prefixUpper = VString::upcase(prefix);
    string result;
    {
        const auto it = s_ucToPrefix.find(prefixUpper);
        if (it == s_ucToPrefix.end()) {
            s_ucToPrefix.emplace(prefixUpper, prefix);
            result = prefix;
        } else if (it->second == prefix) {
            result = prefix;  // Same capitialization as last time
        } else {
            VHashSha256 hash{prefix};
            result = prefix + "__Vphsh" + hash.digestSymbol();
        }
    }
    s_memoized.emplace(prefix, result);
    return result;
}

//######################################################################
// EmitCBaseVisitor implementation

string EmitCBaseVisitorConst::funcNameProtect(const AstCFunc* nodep, const AstNodeModule* modp) {
    modp = modp ? modp : EmitCParentModule::get(nodep);
    string name;
    if (nodep->isConstructor()) {
        name += "init";
    } else if (nodep->isDestructor()) {
        name += "~";
        name += EmitCUtil::prefixNameProtect(modp);
    } else {
        if (nodep->isLoose()) {
            name += nodep->isSymsBridge() ? EmitCUtil::libraryPrefix()
                                          : EmitCUtil::prefixNameProtect(modp);
            name += "__";
        }
        name += nodep->nameProtect();
    }
    return name;
}

string EmitCBaseVisitorConst::cFuncArgs(const AstCFunc* nodep) {
    // Return argument list for given C function
    string args;
    if (nodep->isSymsBridge()) {
        UASSERT_OBJ(nodep->isLoose() && !nodep->isStatic(), nodep,
                    "Symbol-table bridge must be a non-static loose function");
        args += EmitCUtil::symClassVar();
    } else if (nodep->isLoose() && !nodep->isStatic()) {
        if (nodep->isConst().trueKnown()) args += "const ";
        args += EmitCUtil::prefixNameProtect(EmitCParentModule::get(nodep));
        args += "* vlSelf";
    }
    if (nodep->needProcess()) {
        if (!args.empty()) args += ", ";
        args += "VlProcessRef vlProcess";
    }
    if (!nodep->argTypes().empty()) {
        if (!args.empty()) args += ", ";
        args += nodep->argTypes();
    }
    // Might be a user function with argument list.
    for (const AstNode* stmtp = nodep->argsp(); stmtp; stmtp = stmtp->nextp()) {
        if (const AstVar* const portp = VN_CAST(stmtp, Var)) {
            if (portp->isIO() && !portp->isFuncReturn()) {
                if (!args.empty()) args += ", ";
                if (nodep->dpiImportPrototype() || nodep->dpiExportDispatcher()) {
                    args += portp->dpiArgType(true, false);
                } else if (nodep->funcPublic()) {
                    args += portp->cPubArgType(true, false);
                } else {
                    args += portp->vlArgType(true, false, true);
                }
            }
        }
    }
    return args;
}

void EmitCBaseVisitorConst::emitCDefaultConstructor(const AstNodeModule* const modp) {
    const std::string name = EmitCUtil::prefixNameProtect(modp);
    puts(name);
    if (v3Global.opt.outputGroupsStable()) {
        puts("();\n");
        puts(name + "(const " + name + "&);\n");
    } else {
        puts("() = default;\n");
    }
}

void EmitCBaseVisitorConst::emitCFuncHeader(const AstCFunc* funcp, const AstNodeModule* modp,
                                            bool withScope) {
    if (funcp->slow()) putns(funcp, "VL_ATTR_COLD ");
    if (funcp->dpiCDeclOverride()) {
        putns(funcp, funcp->dpiCDecl() + ";\n");
        return;
    }
    if (!funcp->isDestructor()) {
        putns(funcp, funcp->rtnTypeVoid());
        puts(" ");
    }
    if (withScope) {
        if (funcp->dpiExportDispatcher()) {
            putns(funcp, EmitCUtil::topClassName() + "::");
        } else if (funcp->isProperMethod()) {
            putns(funcp, EmitCUtil::prefixNameProtect(modp) + "::");
        }
    }
    putns(funcp, funcNameProtect(funcp, modp));
    puts("(" + cFuncArgs(funcp) + ")");
    if (funcp->isConst().trueKnown() && funcp->isProperMethod()) puts(" const");
}

void EmitCBaseVisitorConst::emitCFuncDecl(const AstCFunc* funcp, const AstNodeModule* modp,
                                          bool cLinkage) {
    ensureNewLine();
    if (!funcp->ifdef().empty()) putns(funcp, "#ifdef " + funcp->ifdef() + "\n");
    if (funcp->isConstructor()) emitCDefaultConstructor(modp);
    if (cLinkage) putns(funcp, "extern \"C\" ");
    if (funcp->isStatic() && funcp->isProperMethod()) putns(funcp, "static ");
    if (funcp->isVirtual()) {
        UASSERT_OBJ(funcp->isProperMethod(), funcp, "Virtual function is not a proper method");
        putns(funcp, "virtual ");
        // Intentionally no emit for "override" instead, as clang will then enable warning
        // on other methods where virtual vs override is needed, and this is not tracked yet
    }
    emitCFuncHeader(funcp, modp, /* withScope: */ false);
    const AstClass* const classp = VN_CAST(modp, Class);
    if (funcp->emptyBody() && !funcp->isLoose() && !funcp->isDestructor() && !cLinkage
        && !(funcp->isConstructor() && classp && classp->isInterfaceClass())) {
        putns(funcp, " {}\n");
    } else {
        putns(funcp, ";\n");
    }
    if (!funcp->ifdef().empty()) putns(funcp, "#endif  // " + funcp->ifdef() + "\n");
}

void EmitCBaseVisitorConst::emitVarDecl(const AstVar* nodep, bool asRef) {
    const AstBasicDType* const basicp = nodep->basicp();
    const bool refNeedParens = VN_IS(nodep->dtypeSkipRefp(), UnpackArrayDType);
    if (nodep->mtaskCacheLineAlign() && !asRef) putns(nodep, "alignas(VL_CACHE_LINE_BYTES) ");

    const auto emitDeclArrayBrackets = [this](const AstVar* nodep) -> void {
        // This isn't very robust and may need cleanup for other data types
        for (const AstUnpackArrayDType* arrayp = VN_CAST(nodep->dtypeSkipRefp(), UnpackArrayDType);
             arrayp; arrayp = VN_CAST(arrayp->subDTypep()->skipRefp(), UnpackArrayDType)) {
            putns(arrayp, "[" + cvtToStr(arrayp->elementsConst()) + "]");
        }
    };

    if (nodep->isPrimaryIO() && nodep->isSc()) {
        UASSERT_OBJ(basicp, nodep, "Unimplemented: Outputting this data type");
        if (nodep->isInout()) {
            putns(nodep, "sc_core::sc_inout<");
        } else if (nodep->isWritable()) {
            putns(nodep, "sc_core::sc_out<");
        } else if (nodep->isNonOutput()) {
            putns(nodep, "sc_core::sc_in<");
        } else {
            nodep->v3fatalSrc("Unknown type");
        }
        puts(nodep->scType());
        puts("> ");
        if (asRef) {
            if (refNeedParens) putns(nodep, "(");
            putns(nodep, "&");
        }
        putns(nodep, nodep->nameProtect());
        if (asRef && refNeedParens) puts(")");
        emitDeclArrayBrackets(nodep);
        puts(";\n");
    } else if (nodep->isVLIO()) {
        if (nodep->isInout()) {
            putns(nodep, "VL_INOUT");
        } else if (nodep->isWritable()) {
            putns(nodep, "VL_OUT");
        } else if (nodep->isNonOutput()) {
            putns(nodep, "VL_IN");
        } else {
            nodep->v3fatalSrc("Unknown type");
        }

        if (nodep->isQuad()) {
            puts("64");
        } else if (nodep->widthMin() <= 8) {
            puts("8");
        } else if (nodep->widthMin() <= 16) {
            puts("16");
        } else if (nodep->isWide()) {
            puts("W");
        }

        puts("(");
        if (asRef) {
            if (refNeedParens) puts("(");
            puts("&");
        }
        puts(nodep->nameProtect());
        if (asRef && refNeedParens) puts(")");
        emitDeclArrayBrackets(nodep);
        // If it's a packed struct/array then nodep->width is the whole
        // thing, msb/lsb is just lowest dimension
        puts("," + cvtToStr(basicp->lo() + nodep->width() - 1) + "," + cvtToStr(basicp->lo()));
        if (nodep->isWide()) puts("," + cvtToStr(nodep->widthWords()));
        puts(");\n");
    } else {
        // Strings and other fundamental C types
        if (nodep->isFuncLocal() && nodep->isString()) {
            const string name = nodep->name();
            const string suffix = V3Task::dpiTemporaryVarSuffix();
            // String temporary variable for DPI-C needs to be static because c_str() will be
            // passed to C code and the lifetime of the variable must be long enough. See also
            // Issue 2622.
            const bool beStatic = name.size() >= suffix.size()
                                  && name.substr(name.size() - suffix.size()) == suffix;
            if (beStatic) puts("static thread_local ");
        }
        putns(nodep, nodep->vlArgType(true, false, false, "", asRef));
        puts(";\n");
    }
}

void EmitCBaseVisitorConst::emitVarAccessors(const AstVar* nodep) {
    assert(nodep->name().rfind("__Vm_sig_") == 0 && nodep->isIO());
    const string privateName = nodep->name();
    const string publicName = nodep->name().substr(strlen("__Vm_sig_"));

    puts("decltype("s + privateName + ") "s + publicName + "() {return "s + privateName + ";}\n");
    puts("void "s + publicName + "(decltype(" + privateName + ") v) {"s + privateName + "=v;}\n");
}

void EmitCBaseVisitorConst::emitModCUse(const AstNodeModule* modp, VUseType useType) {
    bool nl = false;
    forModCUse(modp, useType, [&](const string& entry) {
        puts(entry);
        nl = true;
    });
    if (nl) puts("\n");
}

std::pair<string, FileLine*> EmitCBaseVisitorConst::scSection(const AstNodeModule* modp,
                                                              VSystemCSectionType type) {
    if (!v3Global.hasSystemCSections()) return std::make_pair("", nullptr);
    string text;
    FileLine* fl = nullptr;
    int last_line = -999;
    for (AstNode* nodep = modp->stmtsp(); nodep; nodep = nodep->nextp()) {
        const AstSystemCSection* const ssp = VN_CAST(nodep, SystemCSection);
        if (!ssp) continue;
        if (ssp->sectionType() != type) continue;
        if (text.empty()) {
            fl = ssp->fileline();
            text += "\n";
            if (v3Global.opt.decoration()) {
                text += "\n//*** Below code from `systemc in Verilog file\n";
            }
        }
        if (last_line + 1 != nodep->fileline()->lineno() && v3Global.opt.decoration()) {
            text += "// From `systemc at " + nodep->fileline()->ascii() + "\n";
        }
        last_line = ssp->fileline()->lineno();
        text += ssp->text();
    }
    if (!text.empty()) {
        if (v3Global.opt.decoration()) text += "//*** Above code from `systemc in Verilog file\n";
        text += "\n";
        // Substitute `systemc_class_name
        string::size_type pos;
        while ((pos = text.find("`systemc_class_name")) != string::npos) {
            text.replace(pos, std::strlen("`systemc_class_name"),
                         EmitCUtil::prefixNameProtect(modp));
        }
    }
    return std::make_pair(text, fl);
}

void EmitCBaseVisitorConst::emitSystemCSection(const AstNodeModule* modp,
                                               VSystemCSectionType type) {
    // Short circuit if nothing to do. This can save a lot of time on large designs as this
    // function needs to traverse the entire module linearly.
    auto textAndFileline = scSection(modp, type);
    if (!textAndFileline.first.empty()) ofp()->putsNoTracking(textAndFileline.first);
}
