// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
// DESCRIPTION: Verilator: Rename scope references to module-local references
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
// DESCOPE TRANSFORMATIONS:
//      All modules:
//          Each VARREF/FUNCCALL
//              Change varref name() to be relative to current module
//              Remove varScopep()
//          This allows for better V3Combine'ing.
//
//*************************************************************************

#include "V3PchAstNoMT.h"  // VL_MT_DISABLED_CODE_UNIT

#include "V3Descope.h"

#include "V3EmitCBase.h"

VL_DEFINE_DEBUG_FUNCTIONS;

//######################################################################

class DescopeVisitor final : public VNVisitor {
    // NODE STATE
    //  Cleared entire netlist
    //   AstCFunc::user()               // bool.  Indicates processing completed
    const VNUser1InUse m_inuser1;

    // TYPES
    using FuncMmap = std::multimap<std::string, AstCFunc*>;
    struct ScopeSelfPtr final {
        VSelfPointerText thisPtr = VSelfPointerText{VSelfPointerText::Empty()};
        VSelfPointerText vlSymsPtr = VSelfPointerText{VSelfPointerText::Empty()};
    };
    struct CallInfo final {
        AstNodeCCall* callp;
        AstCFunc* callerp;
        const AstScope* callerScopep;
        AstNodeModule* callerModp;
    };
    struct SchedulerBinding final {
        AstVarScope* targetp;
        AstVar* argp;
    };

    // STATE
    AstNodeModule* m_modp = nullptr;  // Current module
    const AstScope* m_scopep = nullptr;  // Current scope
    AstCFunc* m_funcp = nullptr;  // Current function
    bool m_modSingleton = false;  // m_modp is only instantiated once
    FuncMmap m_modFuncs;  // Name of public functions added
    std::map<const AstScope*, ScopeSelfPtr> m_scopeToSelf;  // Scope to self pointers
    std::map<AstCFunc*, std::vector<const AstScope*>> m_funcContextScopes;
    std::map<AstCFunc*, std::vector<SchedulerBinding>> m_funcSchedulers;
    std::map<AstCFunc*, std::vector<AstCFunc*>> m_funcCallbacks;
    std::vector<AstCFunc*> m_internalFTasks;  // Stable AST order for dependency propagation
    std::vector<CallInfo> m_calls;

    // METHODS

    static bool contextScope(const AstScope* const scopep) {
        return VN_IS(scopep->modp(), Module) || VN_IS(scopep->modp(), Iface);
    }

    static std::string contextName(size_t index) {
        return VIdProtect::protectIf("__Vscopep" + std::to_string(index),
                                     v3Global.opt.protectIds());
    }

    static std::string schedulerName(size_t index) {
        return "__VtrigSchedp" + std::to_string(index);
    }

    static std::string callbackName(size_t index) {
        return VIdProtect::protectIf("__VbeforeTrigp" + std::to_string(index),
                                     v3Global.opt.protectIds());
    }

    size_t addContextScope(AstCFunc* const funcp, const AstScope* const scopep) {
        auto& scopes = m_funcContextScopes[funcp];
        const auto it = std::find(scopes.begin(), scopes.end(), scopep);
        if (it != scopes.end()) {
            return static_cast<size_t>(std::distance(scopes.begin(), it));
        }
        scopes.emplace_back(scopep);
        return scopes.size() - 1;
    }

    size_t addScheduler(AstCFunc* const funcp, AstVarScope* const targetp) {
        auto& bindings = m_funcSchedulers[funcp];
        const auto it = std::find_if(bindings.begin(), bindings.end(),
                                     [targetp](const SchedulerBinding& binding) {
                                         return binding.targetp == targetp;
                                     });
        if (it != bindings.end()) {
            return static_cast<size_t>(std::distance(bindings.begin(), it));
        }
        AstVar* const argp = new AstVar{targetp->fileline(), VVarType::BLOCKTEMP,
                                        schedulerName(bindings.size()), targetp->dtypep()};
        argp->funcLocal(true);
        argp->direction(VDirection::REF);
        funcp->addArgsp(argp);
        bindings.push_back(SchedulerBinding{targetp, argp});
        return bindings.size() - 1;
    }

    size_t addCallback(AstCFunc* const funcp, AstCFunc* const targetp) {
        auto& callbacks = m_funcCallbacks[funcp];
        const auto it = std::find(callbacks.begin(), callbacks.end(), targetp);
        if (it != callbacks.end()) {
            return static_cast<size_t>(std::distance(callbacks.begin(), it));
        }
        callbacks.emplace_back(targetp);
        return callbacks.size() - 1;
    }

    VSelfPointerText contextSelfPointer(const AstScope* const scopep,
                                        VSelfPointerText fallback) {
        if (!m_funcp || !m_funcp->internalFTask() || !contextScope(scopep)
            || !fallback.isVlSym()) {
            return fallback;
        }
        const size_t index = addContextScope(m_funcp, scopep);
        return VSelfPointerText{VSelfPointerText::Raw{}, contextName(index)};
    }

    // Construct a 'this' self pointer for the given scope
    VSelfPointerText scopeThis(const AstScope* scopep) {
        auto& ret = m_scopeToSelf[scopep];
        if (ret.thisPtr.isEmpty()) {
            string name = scopep->name();
            string::size_type pos = name.rfind('.');
            if (pos != string::npos) name.erase(0, pos + 1);
            ret.thisPtr = VSelfPointerText{VSelfPointerText::This{}, name};
        }
        return ret.thisPtr;
    }
    // Construct a 'vlSyms' self pointer for the given scope
    VSelfPointerText scopeVlSyms(const AstScope* scopep) {
        const bool stableLibraryReference = v3Global.opt.outputGroupsLibrary() > 0
                                            && EmitCUtil::modInLibrary(m_modp)
                                            && EmitCUtil::modIsSingleton(scopep->modp());
        if (stableLibraryReference) {
            return VSelfPointerText{VSelfPointerText::VlSymsAccessor{},
                                    EmitCUtil::classPackageAccessorName(scopep->modp())};
        }
        auto& ret = m_scopeToSelf[scopep];
        if (ret.vlSymsPtr.isEmpty()) {
            const bool stableClassPackage
                = v3Global.opt.outputGroupsStable() && VN_IS(scopep->modp(), ClassPackage);
            if (stableClassPackage) {
                ret.vlSymsPtr
                    = VSelfPointerText{VSelfPointerText::VlSymsAccessor{},
                                       EmitCUtil::classPackageAccessorName(scopep->modp())};
            } else {
                ret.vlSymsPtr
                    = VSelfPointerText{VSelfPointerText::VlSyms(), scopep->nameDotless()};
            }
        }
        return ret.vlSymsPtr;
    }

    // Construct the best self pointer to reference an object in 'scopep'  from a CFunc in
    // 'm_scopep'. Result may be relative ("this->[...]") or absolute ("vlSyms->[...]").
    //
    // Using relative references allows V3Combine'ing code across multiple instances of the same
    // module.
    VSelfPointerText descopedSelfPointer(const AstScope* scopep) {
        UASSERT(scopep, "Var/Func not scoped");
        // Static functions can't use relative references via 'this->'
        const bool relativeRefOk = !m_funcp->isStatic();

        UINFO(8, "      Descope ref under " << m_scopep);
        UINFO(8, "              ref to    " << scopep);
        UINFO(8, "             aboveScope " << scopep->aboveScopep());

        if (VN_IS(scopep->modp(), Class)) {
            // Direct reference to class members are from within the class itself, references from
            // outside the class must go via AstMemberSel
            return VSelfPointerText{VSelfPointerText::This{}};
        } else if (relativeRefOk && scopep == m_scopep) {
            return VSelfPointerText{VSelfPointerText::This{}};
        } else if (relativeRefOk && !m_modSingleton && scopep->aboveScopep() == m_scopep
                   && VN_IS(scopep->modp(), Module)) {
            // Reference to scope of instance directly under this module, can just "this->cell",
            // which can potentially be V3Combined, but note this requires one extra pointer
            // dereference which is slower, so we only use it if the source scope is not a
            // singleton.
            return scopeThis(scopep);
        } else {
            // Reference to something elsewhere, or relative references are disabled. Use global
            // variable
            return scopeVlSyms(scopep);
        }
    }

    void finalizeTaskContexts() {
        // If one internal task calls another, it must forward every scope pointer required by the
        // callee.  Propagate these requirements to a fixed point so chains of task calls remain
        // instance independent as well.
        std::map<AstCFunc*, std::vector<const CallInfo*>> callers;
        for (const CallInfo& info : m_calls) {
            if (info.callerp && info.callerp->internalFTask()
                && info.callp->funcp()->internalFTask()) {
                callers[info.callp->funcp()].push_back(&info);
            }
        }
        std::deque<AstCFunc*> work;
        std::set<AstCFunc*> queued;
        for (AstCFunc* const funcp : m_internalFTasks) {
            if (m_funcContextScopes.count(funcp) || m_funcSchedulers.count(funcp)
                || m_funcCallbacks.count(funcp)) {
                work.push_back(funcp);
                queued.insert(funcp);
            }
        }
        while (!work.empty()) {
            AstCFunc* const calleep = work.front();
            work.pop_front();
            queued.erase(calleep);
            const auto callersIt = callers.find(calleep);
            if (callersIt == callers.end()) continue;
            for (const CallInfo* const infop : callersIt->second) {
                AstCFunc* const callerp = infop->callerp;
                bool changed = false;
                const auto calleeIt = m_funcContextScopes.find(calleep);
                if (calleeIt != m_funcContextScopes.end()) {
                    for (const AstScope* const scopep : calleeIt->second) {
                        if (scopep == infop->callerScopep) continue;
                        auto& callerScopes = m_funcContextScopes[callerp];
                        if (std::find(callerScopes.begin(), callerScopes.end(), scopep)
                            == callerScopes.end()) {
                            callerScopes.emplace_back(scopep);
                            changed = true;
                        }
                    }
                }
                const auto schedIt = m_funcSchedulers.find(calleep);
                if (schedIt != m_funcSchedulers.end()) {
                    for (const SchedulerBinding& binding : schedIt->second) {
                        const size_t oldSize = m_funcSchedulers[callerp].size();
                        addScheduler(callerp, binding.targetp);
                        changed |= m_funcSchedulers[callerp].size() != oldSize;
                    }
                }
                const auto callbackIt = m_funcCallbacks.find(calleep);
                if (callbackIt != m_funcCallbacks.end()) {
                    for (AstCFunc* const targetp : callbackIt->second) {
                        const size_t oldSize = m_funcCallbacks[callerp].size();
                        addCallback(callerp, targetp);
                        changed |= m_funcCallbacks[callerp].size() != oldSize;
                    }
                }
                if (changed && queued.insert(callerp).second) work.push_back(callerp);
            }
        }

        // Add the hidden scope-pointer parameters.  Raw parameters keep the generated coroutine
        // frame compact: one pointer per referenced scope instead of one reference per signal.
        for (const auto& pair : m_funcContextScopes) {
            AstCFunc* const funcp = pair.first;
            std::string args = funcp->argTypes();
            for (size_t index = 0; index < pair.second.size(); ++index) {
                if (!args.empty()) args += ", ";
                args += EmitCUtil::prefixNameProtect(pair.second[index]->modp()) + "* "
                        + contextName(index);
            }
            const auto callbackIt = m_funcCallbacks.find(funcp);
            if (callbackIt != m_funcCallbacks.end()) {
                for (size_t index = 0; index < callbackIt->second.size(); ++index) {
                    AstCFunc* const targetp = callbackIt->second[index];
                    if (!args.empty()) args += ", ";
                    args += "void (*" + callbackName(index) + ")(" + EmitCUtil::prefixNameProtect(
                                targetp->scopep()->modp())
                            + "*, const char*)";
                }
            }
            funcp->argTypes(args);
        }

        // Tasks that only need a scheduler or callback do not necessarily have a scope context.
        for (const auto& pair : m_funcCallbacks) {
            if (m_funcContextScopes.count(pair.first)) continue;
            std::string args = pair.first->argTypes();
            for (size_t index = 0; index < pair.second.size(); ++index) {
                AstCFunc* const targetp = pair.second[index];
                if (!args.empty()) args += ", ";
                args += "void (*" + callbackName(index) + ")(" + EmitCUtil::prefixNameProtect(
                            targetp->scopep()->modp())
                        + "*, const char*)";
            }
            pair.first->argTypes(args);
        }

        // Supply the hidden parameters at each call site.  Calls from another shareable task use
        // that task's own context parameter; top-level scheduling wrappers use the absolute model
        // address and stay small, instance-specific shells.
        for (const CallInfo& info : m_calls) {
            const auto calleeIt = m_funcContextScopes.find(info.callp->funcp());
            std::string args = info.callp->argTypes();
            if (calleeIt != m_funcContextScopes.end()) {
                for (const AstScope* const scopep : calleeIt->second) {
                    std::string expression;
                    if (info.callerp && info.callerp->internalFTask()) {
                        if (scopep == info.callerScopep) {
                            expression = "vlSelf";
                        } else {
                            const auto callerIt = m_funcContextScopes.find(info.callerp);
                            UASSERT_OBJ(callerIt != m_funcContextScopes.end(), info.callp,
                                        "Missing caller task context");
                            const auto scopeIt = std::find(callerIt->second.begin(),
                                                           callerIt->second.end(), scopep);
                            UASSERT_OBJ(scopeIt != callerIt->second.end(), info.callp,
                                        "Missing forwarded task context");
                            expression = contextName(static_cast<size_t>(
                                std::distance(callerIt->second.begin(), scopeIt)));
                        }
                    } else {
                        VL_RESTORER(m_modp);
                        m_modp = info.callerModp;
                        expression
                            = scopeVlSyms(scopep).protect(false, v3Global.opt.protectIds());
                    }
                    if (!args.empty()) args += ", ";
                    args += expression;
                }
            }
            const auto callbackIt = m_funcCallbacks.find(info.callp->funcp());
            if (callbackIt != m_funcCallbacks.end()) {
                for (AstCFunc* const targetp : callbackIt->second) {
                    std::string expression;
                    if (info.callerp && info.callerp->internalFTask()) {
                        const auto callerIt = m_funcCallbacks.find(info.callerp);
                        UASSERT_OBJ(callerIt != m_funcCallbacks.end(), info.callp,
                                    "Missing caller task callback");
                        const auto targetIt
                            = std::find(callerIt->second.begin(), callerIt->second.end(), targetp);
                        UASSERT_OBJ(targetIt != callerIt->second.end(), info.callp,
                                    "Missing forwarded task callback");
                        expression = callbackName(
                            static_cast<size_t>(std::distance(callerIt->second.begin(), targetIt)));
                    } else {
                        const std::string className
                            = EmitCUtil::prefixNameProtect(targetp->scopep()->modp());
                        const std::string functionName
                            = className + "__" + targetp->nameProtect();
                        expression = "&" + functionName;
                        UASSERT_OBJ(info.callerp, info.callp,
                                    "Task callback call outside a CFunc");
                        // Record the address use in the AST so V3CUse emits a namespace-scope
                        // declaration.  A raw declaration in the wrapper body is rejected by
                        // GCC when that wrapper is itself a coroutine.
                        auto* const declp = new AstCStmt{info.callp->fileline()};
                        declp->add("(void)");
                        declp->add(new AstAddrOfCFunc{info.callp->fileline(), targetp});
                        declp->add(";");
                        if (info.callerp->stmtsp()) {
                            info.callerp->stmtsp()->addHereThisAsNext(declp);
                        } else {
                            info.callerp->addStmtsp(declp);
                        }
                    }
                    if (!args.empty()) args += ", ";
                    args += expression;
                }
            }
            info.callp->argTypes(args);

            const auto schedIt = m_funcSchedulers.find(info.callp->funcp());
            if (schedIt == m_funcSchedulers.end()) continue;
            for (const SchedulerBinding& binding : schedIt->second) {
                AstVarRef* argp = nullptr;
                if (info.callerp && info.callerp->internalFTask()) {
                    const auto callerIt = m_funcSchedulers.find(info.callerp);
                    UASSERT_OBJ(callerIt != m_funcSchedulers.end(), info.callp,
                                "Missing caller task scheduler");
                    const auto targetIt = std::find_if(
                        callerIt->second.begin(), callerIt->second.end(),
                        [&binding](const SchedulerBinding& candidate) {
                            return candidate.targetp == binding.targetp;
                        });
                    UASSERT_OBJ(targetIt != callerIt->second.end(), info.callp,
                                "Missing forwarded task scheduler");
                    argp = new AstVarRef{info.callp->fileline(), targetIt->argp, VAccess::READ};
                } else {
                    argp = new AstVarRef{info.callp->fileline(), binding.targetp->varp(),
                                         VAccess::READ};
                    VL_RESTORER(m_modp);
                    m_modp = info.callerModp;
                    argp->selfPointer(scopeVlSyms(binding.targetp->scopep()));
                }
                info.callp->addArgsp(argp);
            }
        }
    }

    void makePublicFuncWrappers() {
        // We recorded all public functions in m_modFuncs.
        // If for any given name only one function exists, we can use that function directly.
        // If multiple functions exist, we need to select the appropriate scope.
        for (FuncMmap::iterator it = m_modFuncs.begin(); it != m_modFuncs.end(); ++it) {
            const string name = it->first;
            AstCFunc* const topFuncp = it->second;
            auto nextIt1 = it;
            ++nextIt1;
            const bool moreOfSame1 = (nextIt1 != m_modFuncs.end() && nextIt1->first == name);
            if (moreOfSame1) {
                // Multiple functions under this name, need a wrapper function
                UINFO(6, "  Wrapping " << name << " multifuncs");
                AstCFunc* const newfuncp = topFuncp->cloneTree(false);
                if (newfuncp->varsp()) newfuncp->varsp()->unlinkFrBackWithNext()->deleteTree();
                if (newfuncp->stmtsp()) newfuncp->stmtsp()->unlinkFrBackWithNext()->deleteTree();
                newfuncp->name(name);
                newfuncp->isStatic(false);
                topFuncp->addNextHere(newfuncp);
                // In the body, call each function if it matches the given scope
                for (FuncMmap::iterator eachIt = it;
                     eachIt != m_modFuncs.end() && eachIt->first == name; ++eachIt) {
                    it = eachIt;
                    AstCFunc* const funcp = eachIt->second;
                    auto nextIt2 = eachIt;
                    ++nextIt2;
                    const bool moreOfSame
                        = (nextIt2 != m_modFuncs.end() && nextIt2->first == name);
                    UASSERT_OBJ(funcp->scopep(), funcp, "Not scoped");

                    UINFO(6, "     Wrapping " << name << " " << funcp);
                    UINFO(6, "  at " << newfuncp->argTypes() << " und " << funcp->argTypes());
                    funcp->declPrivate(true);
                    AstVarRef* argsp = nullptr;
                    for (AstNode* stmtp = newfuncp->argsp(); stmtp; stmtp = stmtp->nextp()) {
                        if (AstVar* const portp = VN_CAST(stmtp, Var)) {
                            if (portp->isIO() && !portp->isFuncReturn()) {
                                AstVarRef* const newp = new AstVarRef{
                                    portp->fileline(), portp,
                                    portp->isWritable() ? VAccess::WRITE : VAccess::READ};
                                argsp = AstNode::addNext(argsp, newp);
                            }
                        }
                    }

                    AstCCall* const callp = new AstCCall{funcp->fileline(), funcp, argsp};
                    if (AstNodeDType* const dtypep = funcp->dtypep()) {
                        callp->dtypep(dtypep);
                    } else {
                        callp->dtypeSetVoid();
                    }
                    AstNode* const returnp = new AstCReturn{funcp->fileline(), callp};

                    if (moreOfSame) {
                        AstIf* const ifp = new AstIf{
                            funcp->fileline(),
                            new AstEq{funcp->fileline(),
                                      new AstCExpr{funcp->fileline(), "this", 64},
                                      new AstCExpr{funcp->fileline(),
                                                   scopeVlSyms(funcp->scopep()).asString(), 64}},
                            returnp};
                        newfuncp->addStmtsp(ifp);
                    } else {
                        newfuncp->addStmtsp(returnp);
                    }
                }
                // Not really any way the user could do this, and we'd need
                // to come up with some return value
                // newfuncp->addStmtsp(new AstDisplay{newfuncp->fileline(),
                //                                   VDisplayType::DT_WARNING,
                //                                   "%%Error: "s+name+"() called with bad
                //                                   scope", nullptr});
                // newfuncp->addStmtsp(new AstStop{newfuncp->fileline()});
                UINFOTREE(9, newfuncp, "", "newfunc");
            } else {
                // Only a single function under this name, we can rename it
                UINFO(6, "  Wrapping " << name << " just one " << topFuncp);
                topFuncp->name(name);
            }
        }
    }

    // VISITORS
    void visit(AstNodeModule* nodep) override {
        VL_RESTORER(m_modp);
        m_modp = nodep;
        m_modFuncs.clear();
        m_modSingleton = EmitCUtil::modIsSingleton(m_modp);
        iterateChildren(nodep);
        makePublicFuncWrappers();
    }
    void visit(AstScope* nodep) override {
        VL_RESTORER(m_scopep);
        m_scopep = nodep;
        iterateChildren(nodep);
    }
    void visit(AstVarScope* nodep) override {
        // Delete the varscope when we're finished
        VL_DO_DANGLING(pushDeletep(nodep->unlinkFrBack()), nodep);
    }
    void visit(AstNodeVarRef* nodep) override {
        iterateChildren(nodep);
        if (!nodep->varScopep()) {
            // Unscoped package/static references retain their semantic owner directly.  The
            // EmitCParentModule user field is only populated later, during C++ emission.
            const AstNodeModule* const varModp = nodep->classOrPackagep();
            const AstPackage* const packagep = VN_CAST(varModp, Package);
            if (v3Global.opt.outputGroupsLibrary() > 0 && EmitCUtil::modInLibrary(m_modp)
                && nodep->varp()->isStatic() && packagep && packagep->isDollarUnit()) {
                // Synthetic static variables such as enum lookup tables in $unit are created
                // after scoping and therefore have no AstVarScope.  Library code must still
                // resolve them through the consuming design's ABI rather than baking in its
                // generated class layout.
                nodep->selfPointer(
                    VSelfPointerText{VSelfPointerText::VlSymsVarAccessor{},
                                     EmitCUtil::moduleVarAccessorName(varModp, nodep->varp())});
                return;
            }
            UASSERT_OBJ(nodep->varp()->isFuncLocal(), nodep,
                        "unscoped reference can only appear to function locals at this point");
            return;
        }
        // Convert the hierch name
        UINFO(9, "  ref-in " << nodep);
        UASSERT_OBJ(m_scopep, nodep, "Node not under scope");
        AstVarScope* const originalVscp = nodep->varScopep();
        const AstVar* const varp = originalVscp->varp();
        const AstScope* const scopep = originalVscp->scopep();
        if (m_funcp && m_funcp->internalFTask() && scopep != m_scopep && varp->basicp()
            && varp->basicp()->isTriggerScheduler()) {
            const size_t index = addScheduler(m_funcp, originalVscp);
            nodep->varp(m_funcSchedulers[m_funcp][index].argp);
            nodep->varScopep(nullptr);
            nodep->selfPointer(VSelfPointerText{VSelfPointerText::Empty{}});
            return;
        }
        const AstPackage* const scopePackagep = VN_CAST(scopep->modp(), Package);
        const bool dollarUnitReference = scopePackagep && scopePackagep->isDollarUnit();
        if (varp->isFuncLocal()) {
            // Reference to function locals need no self pointer
            nodep->selfPointer(VSelfPointerText{VSelfPointerText::Empty()});
        } else if (scopep->modp() == v3Global.rootp()->constPoolp()->modp()) {
            if (v3Global.opt.outputGroupsLibrary() > 0 && EmitCUtil::modInLibrary(m_modp)) {
                // Reusable library code must not bake the consuming model's prefix into
                // constant-pool references.  Resolve them through the stable library ABI.
                nodep->selfPointer(
                    VSelfPointerText{VSelfPointerText::VlSymsVarAccessor{},
                                     EmitCUtil::moduleVarAccessorName(scopep->modp(), varp)});
            } else {
                // Reference to constant pool value need no self pointer.
                nodep->selfPointer(VSelfPointerText{VSelfPointerText::Empty()});
            }
        } else if (v3Global.opt.outputGroupsLibrary() > 0 && EmitCUtil::modInLibrary(m_modp)
                   && (dollarUnitReference || !scopep->aboveScopep())) {
            nodep->selfPointer(
                VSelfPointerText{VSelfPointerText::VlSymsVarAccessor{},
                                 EmitCUtil::moduleVarAccessorName(scopep->modp(), varp)});
        } else {
            nodep->selfPointer(contextSelfPointer(scopep, descopedSelfPointer(scopep)));
        }
        nodep->varScopep(nullptr);
        UINFO(9, "  refout " << nodep << " selfPtr=" << nodep->selfPointer().asString());
    }
    void visit(AstCCall* nodep) override {
        // UINFO(9, "       " << nodep);
        iterateChildren(nodep);
        // Convert the hierch name
        UASSERT_OBJ(m_scopep, nodep, "Node not under scope");
        const AstScope* const scopep = nodep->funcp()->scopep();
        nodep->selfPointer(
            nodep->funcp()->isSymsBridge()
                ? VSelfPointerText{VSelfPointerText::Empty{}}
                : contextSelfPointer(scopep, descopedSelfPointer(scopep)));
        if (m_funcp && m_funcp->internalFTask() && !nodep->funcp()->isSymsBridge()
            && nodep->funcp()->beforeTrigger()) {
            const size_t index = addCallback(m_funcp, nodep->funcp());
            nodep->overrideName(callbackName(index));
        }
        m_calls.push_back(CallInfo{nodep, m_funcp, m_scopep, m_modp});
        // Can't do this, as we may have more calls later
        // nodep->funcp()->scopep(nullptr);
    }
    void visit(AstCMethodCall* nodep) override {
        iterateChildren(nodep);
        if (nodep->funcp()->internalFTask()) {
            m_calls.push_back(CallInfo{nodep, m_funcp, m_scopep, m_modp});
        }
    }
    void visit(AstCNew* nodep) override { iterateChildren(nodep); }
    void visit(AstCFunc* nodep) override {
        VL_RESTORER(m_funcp);
        if (!nodep->user1()) {
            // Static functions should have been moved under the corresponding AstClassPackage
            UASSERT_OBJ(!(nodep->isStatic() && VN_IS(m_modp, Class)), nodep,
                        "Static function under AstClass");
            m_funcp = nodep;
            if (nodep->internalFTask()) m_internalFTasks.push_back(nodep);
            iterateChildren(nodep);
            nodep->user1(true);
            // If it's under a scope, move it up to the top
            if (m_scopep) {
                nodep->unlinkFrBack();
                m_modp->addStmtsp(nodep);

                if (nodep->funcPublic()) {
                    // There may be multiple public functions by the same name;
                    // record for later correction or making of shells
                    m_modFuncs.emplace(nodep->name(), nodep);
                    nodep->name(m_scopep->nameDotless() + "__" + nodep->name());
                }
            }
        }
    }
    void visit(AstVar*) override {}
    void visit(AstNode* nodep) override { iterateChildren(nodep); }

public:
    // CONSTRUCTORS
    explicit DescopeVisitor(AstNetlist* nodep) {
        iterate(nodep);
        finalizeTaskContexts();
    }
    ~DescopeVisitor() override = default;
};

//######################################################################
// Descope class functions

void V3Descope::descopeAll(AstNetlist* nodep) {
    UINFO(2, __FUNCTION__ << ":");
    { DescopeVisitor{nodep}; }  // Destruct before checking
    V3Global::dumpCheckGlobalTree("descope", 0, dumpTreeEitherLevel() >= 3);
}
