#include "veriobjc/VeriObjCVisitor.h"

#include <clang/Analysis/CFG.h>
#include <algorithm>
#include <deque>
#include <set>

using namespace clang;

namespace veriobjc {
namespace {

enum class LinearValState : uint8_t {
    Unreached  = 0,
    Live       = 1,
    Moved      = 2,
    MaybeMoved = 3
};

LinearValState joinLinearState(LinearValState A, LinearValState B) {
    if (A == LinearValState::Unreached) return B;
    if (B == LinearValState::Unreached) return A;
    if (A == B) return A;
    return LinearValState::MaybeMoved;
}

llvm::StringRef linearStateName(LinearValState S) {
    switch (S) {
        case LinearValState::Moved:      return "Moved";
        case LinearValState::MaybeMoved: return "MaybeMoved";
        case LinearValState::Live:       return "Live";
        case LinearValState::Unreached:  return "Unreached";
    }
    return "Unknown";
}

struct StackProv {
    unsigned Depth = 0;           // 0 = caller/param/global lifetime; >= 1 = StackScoped(Depth)
    bool FromParamArena = false;  // allocated on un-marked caller parameter arena (cannot escape to global)
    bool IsStackArenaRef = false; // derived from veriobjc_stack / local stack (cannot cross FFI or indirect fn-ptr)
    std::string RootName;

    bool hasAnyStackOrigin() const {
        return Depth > 0u || FromParamArena || IsStackArenaRef;
    }
};

StackProv joinStackProv(const StackProv &A, const StackProv &B) {
    StackProv Out;
    Out.Depth = std::max(A.Depth, B.Depth);
    Out.FromParamArena = A.FromParamArena || B.FromParamArena;
    Out.IsStackArenaRef = A.IsStackArenaRef || B.IsStackArenaRef;
    if (B.Depth > A.Depth || (A.RootName.empty() && !B.RootName.empty())) {
        Out.RootName = B.RootName;
    } else {
        Out.RootName = A.RootName;
    }
    return Out;
}

struct LinearTarget {
    const VarDecl *RootVD = nullptr;
    const FieldDecl *Field = nullptr; // nullptr = whole variable; non-null = specific member

    bool operator<(const LinearTarget &O) const {
        if (RootVD != O.RootVD) return RootVD < O.RootVD;
        return Field < O.Field;
    }
    bool operator==(const LinearTarget &O) const {
        return RootVD == O.RootVD && Field == O.Field;
    }
};

std::string formatLinearTargetName(const LinearTarget &T) {
    if (!T.RootVD) return "<unknown>";
    if (!T.Field) return T.RootVD->getNameAsString();
    return T.RootVD->getNameAsString() + "." + T.Field->getNameAsString();
}

LinearTarget extractLinearTarget(const Expr *E) {
    if (!E) return {};
    const Expr *Cur = E->IgnoreParenCasts();
    if (const auto *UO = dyn_cast<UnaryOperator>(Cur); UO && UO->getOpcode() == UO_AddrOf) {
        Cur = UO->getSubExpr()->IgnoreParenCasts();
    }
    while (const auto *ASE = dyn_cast<ArraySubscriptExpr>(Cur)) {
        Cur = ASE->getBase()->IgnoreParenCasts();
    }
    if (const auto *DRE = dyn_cast<DeclRefExpr>(Cur)) {
        if (const auto *VD = dyn_cast<VarDecl>(DRE->getDecl())) {
            return { VD, nullptr };
        }
        return {};
    }
    if (const auto *ME = dyn_cast<MemberExpr>(Cur)) {
        const auto *FD = dyn_cast<FieldDecl>(ME->getMemberDecl());
        const Expr *Base = ME->getBase()->IgnoreParenCasts();
        while (Base) {
            if (const auto *AddrUO = dyn_cast<UnaryOperator>(Base);
                AddrUO && (AddrUO->getOpcode() == UO_AddrOf || AddrUO->getOpcode() == UO_Deref)) {
                Base = AddrUO->getSubExpr()->IgnoreParenCasts();
                continue;
            }
            if (const auto *SubASE = dyn_cast<ArraySubscriptExpr>(Base)) {
                Base = SubASE->getBase()->IgnoreParenCasts();
                continue;
            }
            if (const auto *SubME = dyn_cast<MemberExpr>(Base)) {
                Base = SubME->getBase()->IgnoreParenCasts();
                continue;
            }
            if (const auto *DRE = dyn_cast<DeclRefExpr>(Base)) {
                if (const auto *VD = dyn_cast<VarDecl>(DRE->getDecl())) {
                    return { VD, FD };
                }
            }
            break;
        }
    }
    return {};
}

void collectSubtreeStmts(const Stmt *S, llvm::DenseSet<const Stmt *> &Out) {
    if (!S) return;
    Out.insert(S);
    for (const Stmt *Child : S->children()) {
        collectSubtreeStmts(Child, Out);
    }
}

struct BlocklistDerivedState {
    const VarDecl *OwnerBL = nullptr;
    bool Dangling = false;
};

BlocklistDerivedState joinBlocklistDerived(const BlocklistDerivedState &A, const BlocklistDerivedState &B) {
    if (!A.OwnerBL) return B;
    if (!B.OwnerBL) return A;
    return { A.OwnerBL, A.Dangling || B.Dangling };
}

struct CFGDataflowState {
    bool Initialized = false;
    llvm::DenseMap<const VarDecl *, LinearValState> Linear;
    std::map<LinearTarget, LinearValState> FieldLinear;
    llvm::DenseMap<const VarDecl *, LinearValState> PoolFreed;
    llvm::DenseSet<const VarDecl *> IsPoolSlot;
    std::map<const VarDecl *, std::set<const VarDecl *>> AliasRoots;
    std::map<const VarDecl *, std::set<LinearTarget>> AliasTargets;
    llvm::DenseMap<const VarDecl *, StackProv> Prov;
    llvm::DenseMap<const VarDecl *, StackProv> PointeeProv;
    llvm::DenseMap<const VarDecl *, BlocklistDerivedState> BlocklistDerived;
    std::map<const VarDecl *, std::vector<const VarDecl *>> BlocklistMarkStack;
    llvm::DenseMap<const VarDecl *, bool> BlocklistMarkAmbiguous;
    llvm::DenseMap<const VarDecl *, const VarDecl *> BlocklistMarkOwner;
};

bool joinCFGState(CFGDataflowState &Dst, const CFGDataflowState &Src) {
    if (!Src.Initialized) return false;
    if (!Dst.Initialized) {
        Dst = Src;
        return true;
    }

    bool Changed = false;
    for (const auto &[VD, SrcSt] : Src.Linear) {
        LinearValState Old = Dst.Linear.lookup(VD);
        LinearValState Joined = joinLinearState(Old, SrcSt);
        if (Joined != Old) {
            Dst.Linear[VD] = Joined;
            Changed = true;
        }
    }
    for (const auto &[Tgt, SrcFSt] : Src.FieldLinear) {
        auto It = Dst.FieldLinear.find(Tgt);
        LinearValState Old = (It != Dst.FieldLinear.end()) ? It->second : LinearValState::Unreached;
        LinearValState Joined = joinLinearState(Old, SrcFSt);
        if (Joined != Old) {
            Dst.FieldLinear[Tgt] = Joined;
            Changed = true;
        }
    }
    for (const auto &[VD, SrcFr] : Src.PoolFreed) {
        LinearValState Old = Dst.PoolFreed.lookup(VD);
        LinearValState Joined = joinLinearState(Old, SrcFr);
        if (Joined != Old) {
            Dst.PoolFreed[VD] = Joined;
            Changed = true;
        }
    }
    for (const VarDecl *SlotVD : Src.IsPoolSlot) {
        if (Dst.IsPoolSlot.insert(SlotVD).second) {
            Changed = true;
        }
    }
    for (const auto &[VD, Roots] : Src.AliasRoots) {
        std::set<const VarDecl *> &DstRoots = Dst.AliasRoots[VD];
        for (const VarDecl *R : Roots) {
            if (DstRoots.insert(R).second) {
                Changed = true;
            }
        }
    }
    for (const auto &[VD, Tgts] : Src.AliasTargets) {
        std::set<LinearTarget> &DstTgts = Dst.AliasTargets[VD];
        for (const LinearTarget &T : Tgts) {
            if (DstTgts.insert(T).second) {
                Changed = true;
            }
        }
    }
    for (const auto &[VD, SrcP] : Src.Prov) {
        StackProv Old = Dst.Prov.lookup(VD);
        StackProv Joined = joinStackProv(Old, SrcP);
        if (Joined.Depth != Old.Depth ||
            Joined.FromParamArena != Old.FromParamArena ||
            Joined.IsStackArenaRef != Old.IsStackArenaRef) {
            Dst.Prov[VD] = Joined;
            Changed = true;
        }
    }
    for (const auto &[VD, SrcPP] : Src.PointeeProv) {
        StackProv Old = Dst.PointeeProv.lookup(VD);
        StackProv Joined = joinStackProv(Old, SrcPP);
        if (Joined.Depth != Old.Depth ||
            Joined.FromParamArena != Old.FromParamArena ||
            Joined.IsStackArenaRef != Old.IsStackArenaRef) {
            Dst.PointeeProv[VD] = Joined;
            Changed = true;
        }
    }
    for (const auto &[VD, SrcBD] : Src.BlocklistDerived) {
        auto It = Dst.BlocklistDerived.find(VD);
        if (It == Dst.BlocklistDerived.end()) {
            Dst.BlocklistDerived[VD] = SrcBD;
            Changed = true;
        } else {
            BlocklistDerivedState Joined = joinBlocklistDerived(It->second, SrcBD);
            if (Joined.OwnerBL != It->second.OwnerBL || Joined.Dangling != It->second.Dangling) {
                It->second = Joined;
                Changed = true;
            }
        }
    }
    for (const auto &[BL, SrcAmb] : Src.BlocklistMarkAmbiguous) {
        if (SrcAmb && !Dst.BlocklistMarkAmbiguous.lookup(BL)) {
            Dst.BlocklistMarkAmbiguous[BL] = true;
            Changed = true;
        }
    }
    for (const auto &[MVD, OwnerBL] : Src.BlocklistMarkOwner) {
        auto It = Dst.BlocklistMarkOwner.find(MVD);
        if (It == Dst.BlocklistMarkOwner.end()) {
            Dst.BlocklistMarkOwner[MVD] = OwnerBL;
            Changed = true;
        }
    }
    for (const auto &[BL, SrcStk] : Src.BlocklistMarkStack) {
        auto It = Dst.BlocklistMarkStack.find(BL);
        if (It == Dst.BlocklistMarkStack.end()) {
            Dst.BlocklistMarkStack[BL] = SrcStk;
            Changed = true;
        } else if (It->second != SrcStk && !Dst.BlocklistMarkAmbiguous.lookup(BL)) {
            Dst.BlocklistMarkAmbiguous[BL] = true;
            Changed = true;
        }
    }
    return Changed;
}

std::string getEnclosingCallableName(const DeclContext *DC) {
    if (const auto *FD = dyn_cast_or_null<FunctionDecl>(DC)) {
        return FD->getNameAsString();
    }
    if (const auto *MD = dyn_cast_or_null<ObjCMethodDecl>(DC)) {
        const ObjCInterfaceDecl *ID = MD->getClassInterface();
        std::string Cls = ID ? ID->getNameAsString() : "ObjCClass";
        return Cls + "::" + MD->getSelector().getAsString();
    }
    return "<anonymous>";
}

struct SinkBaseInfo {
    const VarDecl *BaseVD = nullptr;
    std::string FieldName;
    bool DereferencedPointer = false;
};

SinkBaseInfo inspectAssignmentLHS(const Expr *LHS) {
    SinkBaseInfo Info;
    if (!LHS) return Info;
    const Expr *Cur = LHS->IgnoreParenCasts();
    while (Cur) {
        if (const auto *DRE = dyn_cast<DeclRefExpr>(Cur)) {
            Info.BaseVD = dyn_cast<VarDecl>(DRE->getDecl());
            break;
        }
        if (const auto *IVR = dyn_cast<ObjCIvarRefExpr>(Cur)) {
            if (Info.FieldName.empty()) {
                Info.FieldName = IVR->getDecl()->getNameAsString();
            }
            Info.DereferencedPointer = true;
            Cur = IVR->getBase()->IgnoreParenCasts();
            continue;
        }
        if (const auto *ME = dyn_cast<MemberExpr>(Cur)) {
            if (Info.FieldName.empty()) {
                Info.FieldName = ME->getMemberDecl()->getNameAsString();
            }
            const Expr *NextBase = ME->getBase()->IgnoreParenCasts();
            if (ME->isArrow()) {
                if (const auto *AddrUO = dyn_cast<UnaryOperator>(NextBase);
                    AddrUO && AddrUO->getOpcode() == UO_AddrOf) {
                    Cur = AddrUO->getSubExpr()->IgnoreParenCasts();
                    continue;
                }
                Info.DereferencedPointer = true;
            }
            Cur = NextBase;
            continue;
        }
        if (const auto *UO = dyn_cast<UnaryOperator>(Cur); UO && UO->getOpcode() == UO_Deref) {
            Info.DereferencedPointer = true;
            Cur = UO->getSubExpr()->IgnoreParenCasts();
            continue;
        }
        if (const auto *ASE = dyn_cast<ArraySubscriptExpr>(Cur)) {
            QualType BaseTy = ASE->getBase()->IgnoreParenImpCasts()->getType();
            if (BaseTy->isPointerType()) {
                Info.DereferencedPointer = true;
            }
            Cur = ASE->getBase()->IgnoreParenCasts();
            continue;
        }
        break;
    }
    return Info;
}

std::string getDeclDisplayName(const Decl *D) {
    if (const auto *FD = dyn_cast_or_null<FunctionDecl>(D)) {
        return FD->getNameAsString();
    }
    if (const auto *MD = dyn_cast_or_null<ObjCMethodDecl>(D)) {
        const ObjCInterfaceDecl *ID = MD->getClassInterface();
        return (ID ? ID->getNameAsString() : std::string("ObjC")) + "::" + MD->getSelector().getAsString();
    }
    return "<callee>";
}

} // namespace

bool VeriObjCVisitor::isStackAllocExpr(const Expr *E) {
    if (!E) return false;
    const auto *CE = dyn_cast<CallExpr>(E->IgnoreParenCasts());
    const FunctionDecl *FD = CE ? CE->getDirectCallee() : nullptr;
    if (!FD) return false;
    llvm::StringRef Name = FD->getName();
    return Name == "veriobjc_stack_alloc" ||
           Name == "veriobjc_alloc_init" ||
           Name == "veriobjc_sealed_alloc";
}

bool VeriObjCVisitor::canTypeCarryStackReference(QualType T) const {
    if (T.isNull() || T->isVoidType()) return false;
    if (T->isPointerType() || T->isObjCObjectPointerType() ||
        T->isBlockPointerType() || T->isReferenceType() || T->isArrayType()) {
        return true;
    }
    return findNonFlatField(T) != nullptr;
}

namespace {

bool isSubclassOfObjCInterface(const ObjCInterfaceDecl *Sub, const ObjCInterfaceDecl *Base) {
    if (!Sub || !Base) return false;
    const ObjCInterfaceDecl *CanonBase = Base->getCanonicalDecl();
    for (const ObjCInterfaceDecl *Cur = Sub->getSuperClass(); Cur; Cur = Cur->getSuperClass()) {
        if (Cur->getCanonicalDecl() == CanonBase) return true;
    }
    return false;
}

bool isParameterOrSelfVar(const VarDecl *VD) {
    return VD && (isa<ParmVarDecl>(VD) || isa<ImplicitParamDecl>(VD));
}

bool isVeriObjCScopeCleanupVar(const VarDecl *VD) {
    if (!VD) return false;
    for (const auto *CA : VD->specific_attrs<CleanupAttr>()) {
        if (const FunctionDecl *CleanupFD = CA->getFunctionDecl()) {
            llvm::StringRef Name = CleanupFD->getName();
            if (Name == "veriobjc_scope_cleanup" || Name == "VeriObjC_ScopeRelease") {
                return true;
            }
        }
    }
    return false;
}

const Expr *extractScopeGuardArenaExpr(const VarDecl *GuardVD) {
    if (!GuardVD || !GuardVD->hasInit()) return nullptr;
    const Expr *Init = GuardVD->getInit()->IgnoreParenImpCasts();
    if (const auto *ILE = dyn_cast<InitListExpr>(Init)) {
        const InitListExpr *Sem = ILE->isSemanticForm()
            ? ILE
            : (ILE->getSemanticForm() ? ILE->getSemanticForm() : ILE);
        if (Sem && Sem->getNumInits() >= 1) {
            return Sem->getInit(0);
        }
    }
    return Init;
}

const VarDecl *extractArenaRootVar(const Expr *E, bool &OutDereferencedPtr) {
    OutDereferencedPtr = false;
    if (!E) return nullptr;
    const Expr *Cur = E->IgnoreParenCasts();
    if (const auto *UO = dyn_cast<UnaryOperator>(Cur); UO && UO->getOpcode() == UO_AddrOf) {
        Cur = UO->getSubExpr()->IgnoreParenCasts();
    }
    while (Cur) {
        if (const auto *DRE = dyn_cast<DeclRefExpr>(Cur)) {
            return dyn_cast<VarDecl>(DRE->getDecl());
        }
        if (const auto *IVR = dyn_cast<ObjCIvarRefExpr>(Cur)) {
            OutDereferencedPtr = true;
            Cur = IVR->getBase()->IgnoreParenCasts();
            continue;
        }
        if (const auto *ME = dyn_cast<MemberExpr>(Cur)) {
            const Expr *NextBase = ME->getBase()->IgnoreParenCasts();
            if (ME->isArrow()) {
                if (const auto *AddrUO = dyn_cast<UnaryOperator>(NextBase);
                    AddrUO && AddrUO->getOpcode() == UO_AddrOf) {
                    Cur = AddrUO->getSubExpr()->IgnoreParenCasts();
                    continue;
                }
                OutDereferencedPtr = true;
            }
            Cur = NextBase;
            continue;
        }
        if (const auto *ASE = dyn_cast<ArraySubscriptExpr>(Cur)) {
            if (ASE->getBase()->IgnoreParenImpCasts()->getType()->isPointerType()) {
                OutDereferencedPtr = true;
            }
            Cur = ASE->getBase()->IgnoreParenCasts();
            continue;
        }
        if (const auto *UO = dyn_cast<UnaryOperator>(Cur);
            UO && (UO->getOpcode() == UO_AddrOf || UO->getOpcode() == UO_Deref)) {
            if (UO->getOpcode() == UO_Deref) OutDereferencedPtr = true;
            Cur = UO->getSubExpr()->IgnoreParenCasts();
            continue;
        }
        break;
    }
    return nullptr;
}

bool isResourceAliasingType(QualType T) {
    if (T.isNull()) return false;
    if (T->isPointerType() || T->isObjCObjectPointerType() || T->isBlockPointerType()) {
        return true;
    }
    if (const auto *RT = T->getAs<RecordType>()) {
        return RT->getDecl()->getName() == "veriobjc_handle";
    }
    return false;
}

bool isPoolAllocCallExpr(const Expr *E) {
    if (!E) return false;
    const auto *CE = dyn_cast<CallExpr>(E->IgnoreParenCasts());
    const FunctionDecl *FD = CE ? CE->getDirectCallee() : nullptr;
    return FD && (FD->getName() == "veriobjc_pool_alloc" || FD->getName() == "veriobjc_gen_pool_alloc");
}

} // namespace

void VeriObjCVisitor::collectClosedWorldMethodImpls(
    const ObjCMessageExpr *OME,
    llvm::SmallVectorImpl<const ObjCMethodDecl *> &OutImpls
) const {
    if (!OME || !OME->getMethodDecl()) return;
    const ObjCInterfaceDecl *RecvCls = OME->getReceiverInterface();
    if (!RecvCls) return;

    Selector Sel = OME->getSelector();
    bool IsInst = OME->isInstanceMessage();
    bool IsSuperSend = (OME->getReceiverKind() == ObjCMessageExpr::SuperInstance ||
                        OME->getReceiverKind() == ObjCMessageExpr::SuperClass);

    llvm::SmallVector<const ObjCInterfaceDecl *, 8> CandClasses;
    CandClasses.push_back(RecvCls);
    if (!IsSuperSend && !isFinalClass(RecvCls) && !isPrivateExtensionMessageSend(OME)) {
        for (const ObjCInterfaceDecl *KnownID : KnownInterfaces) {
            if (isSubclassOfObjCInterface(KnownID, RecvCls)) {
                CandClasses.push_back(KnownID);
            }
        }
    }

    llvm::DenseSet<const Decl *> SeenImpls;
    for (const ObjCInterfaceDecl *Cand : CandClasses) {
        for (const ObjCInterfaceDecl *Cur = Cand; Cur; Cur = Cur->getSuperClass()) {
            const ObjCInterfaceDecl *Def = Cur->getDefinition() ? Cur->getDefinition() : Cur;
            const ObjCImplementationDecl *Impl = KnownImplementations.lookup(Def->getCanonicalDecl());
            const ObjCMethodDecl *ImplMD = Impl ? Impl->getMethod(Sel, IsInst) : nullptr;
            const ObjCMethodDecl *IfaceMD = findDeclaredMethodOnClassOrExtension(Def, Sel, IsInst);
            if (!ImplMD && !IfaceMD) continue;
            if (ImplMD && ImplMD->hasBody()) {
                if (SeenImpls.insert(ImplMD->getCanonicalDecl()).second) {
                    OutImpls.push_back(ImplMD);
                }
            }
            break;
        }
    }
}

VeriObjCVisitor::HelperParamSummary VeriObjCVisitor::getCallableParamSummary(const Decl *Callable) {
    HelperParamSummary EmptySummary;
    if (!Callable) return EmptySummary;

    auto normalizeCallable = [&](const Decl *D) -> const Decl * {
        if (const auto *FD = dyn_cast_or_null<FunctionDecl>(D)) {
            if (const FunctionDecl *Def = FD->getDefinition()) return Def->getCanonicalDecl();
            return FD->getCanonicalDecl();
        }
        if (const auto *MD = dyn_cast_or_null<ObjCMethodDecl>(D)) {
            return MD->getCanonicalDecl();
        }
        return D->getCanonicalDecl();
    };

    const Decl *CanonRoot = normalizeCallable(Callable);
    if (auto It = CallableSummaryCache.find(CanonRoot); It != CallableSummaryCache.end()) {
        return It->second;
    }

    auto makeBaseRuntimeSummary = [&](const FunctionDecl *FD) -> HelperParamSummary {
        HelperParamSummary Base;
        if (isInRuntimeHeader(FD->getLocation())) {
            if (canTypeCarryStackReference(FD->getReturnType())) {
                for (unsigned i = 0; i < FD->getNumParams(); ++i) {
                    if (canTypeCarryStackReference(FD->getParamDecl(i)->getType())) {
                        Base.ReturnedParams.push_back(i);
                    }
                }
            }
            if (FD->getName() == "__vspan_init_raw" && FD->getNumParams() >= 3) {
                Base.OutParamSinks.push_back({ 2u, 0u });
            }
        }
        return Base;
    };

    // Collect reachable uncached call-graph component so mutually recursive SCCs
    // converge to their unique monotone least fixpoint independent of query order!
    std::vector<const Decl *> Component;
    llvm::DenseSet<const Decl *> InComponent;
    llvm::DenseMap<const Decl *, const Decl *> BodyDeclForCanon;

    std::deque<const Decl *> BFS;
    auto enqueueIfNeeded = [&](const Decl *Cand) {
        if (!Cand) return;
        const Decl *Canon = normalizeCallable(Cand);
        if (CallableSummaryCache.count(Canon) || InComponent.contains(Canon)) return;

        if (const auto *FD = dyn_cast<FunctionDecl>(Cand)) {
            const FunctionDecl *DefFD = FD->getDefinition();
            if (!DefFD || !DefFD->hasBody()) {
                CallableSummaryCache[Canon] = makeBaseRuntimeSummary(FD);
                return;
            }
            InComponent.insert(Canon);
            BodyDeclForCanon[Canon] = DefFD;
            Component.push_back(Canon);
            BFS.push_back(DefFD);
        } else if (const auto *MD = dyn_cast<ObjCMethodDecl>(Cand)) {
            if (!MD->hasBody()) {
                CallableSummaryCache[Canon] = HelperParamSummary{};
                return;
            }
            InComponent.insert(Canon);
            BodyDeclForCanon[Canon] = MD;
            Component.push_back(Canon);
            BFS.push_back(MD);
        }
    };

    enqueueIfNeeded(Callable);
    while (!BFS.empty()) {
        const Decl *CurBodyDecl = BFS.front();
        BFS.pop_front();
        const Stmt *Body = CurBodyDecl->getBody();
        if (!Body) continue;

        auto discoverCallees = [&](auto &self, const Stmt *S) -> void {
            if (!S) return;
            if (const auto *CE = dyn_cast<CallExpr>(S)) {
                if (const FunctionDecl *CalleeFD = CE->getDirectCallee()) {
                    enqueueIfNeeded(CalleeFD);
                }
            } else if (const auto *OME = dyn_cast<ObjCMessageExpr>(S)) {
                llvm::SmallVector<const ObjCMethodDecl *, 4> Impls;
                collectClosedWorldMethodImpls(OME, Impls);
                for (const ObjCMethodDecl *ImplMD : Impls) {
                    enqueueIfNeeded(ImplMD);
                }
            }
            for (const Stmt *Child : S->children()) {
                self(self, Child);
            }
        };
        discoverCallees(discoverCallees, Body);
    }

    if (auto It = CallableSummaryCache.find(CanonRoot); It != CallableSummaryCache.end()) {
        return It->second;
    }

    struct SummarySets {
        std::set<unsigned> ReturnedParams;
        std::set<std::pair<unsigned, std::string>> GlobalSinks;
        std::set<std::pair<unsigned, unsigned>> OutParamSinks;
    };

    std::map<const Decl *, SummarySets> Working;
    auto lookupWorkingSummary = [&](const Decl *Target) -> HelperParamSummary {
        const Decl *Canon = normalizeCallable(Target);
        if (auto CacheIt = CallableSummaryCache.find(Canon); CacheIt != CallableSummaryCache.end()) {
            return CacheIt->second;
        }
        HelperParamSummary Out;
        auto WIt = Working.find(Canon);
        if (WIt != Working.end()) {
            for (unsigned Idx : WIt->second.ReturnedParams) Out.ReturnedParams.push_back(Idx);
            for (const auto &GS : WIt->second.GlobalSinks) Out.GlobalSinks.push_back(GS);
            for (const auto &OPS : WIt->second.OutParamSinks) Out.OutParamSinks.push_back(OPS);
        }
        return Out;
    };

    auto unionMessageSummaries = [&](const ObjCMessageExpr *OME) -> HelperParamSummary {
        HelperParamSummary Joined;
        std::set<unsigned> RetSet;
        std::set<std::pair<unsigned, std::string>> GlobSet;
        std::set<std::pair<unsigned, unsigned>> OutSet;
        llvm::SmallVector<const ObjCMethodDecl *, 4> Impls;
        collectClosedWorldMethodImpls(OME, Impls);
        for (const ObjCMethodDecl *ImplMD : Impls) {
            HelperParamSummary Sub = lookupWorkingSummary(ImplMD);
            RetSet.insert(Sub.ReturnedParams.begin(), Sub.ReturnedParams.end());
            GlobSet.insert(Sub.GlobalSinks.begin(), Sub.GlobalSinks.end());
            OutSet.insert(Sub.OutParamSinks.begin(), Sub.OutParamSinks.end());
        }
        for (unsigned Idx : RetSet) Joined.ReturnedParams.push_back(Idx);
        for (const auto &GS : GlobSet) Joined.GlobalSinks.push_back(GS);
        for (const auto &OPS : OutSet) Joined.OutParamSinks.push_back(OPS);
        return Joined;
    };

    auto evalStepForCallable = [&](const Decl *BodyDecl, SummarySets &DstSets) -> bool {
        std::map<const VarDecl *, std::set<unsigned>> VarParamTaint;
        QualType RetTy;
        if (const auto *FD = dyn_cast<FunctionDecl>(BodyDecl)) {
            RetTy = FD->getReturnType();
            for (unsigned i = 0; i < FD->getNumParams(); ++i) {
                if (canTypeCarryStackReference(FD->getParamDecl(i)->getType())) {
                    VarParamTaint[FD->getParamDecl(i)].insert(i);
                }
            }
        } else if (const auto *MD = dyn_cast<ObjCMethodDecl>(BodyDecl)) {
            RetTy = MD->getReturnType();
            unsigned Offset = 0u;
            if (MD->isInstanceMethod()) {
                Offset = 1u;
                if (const ImplicitParamDecl *SelfD = MD->getSelfDecl()) {
                    VarParamTaint[SelfD].insert(0u);
                }
            }
            for (unsigned i = 0; i < MD->param_size(); ++i) {
                const ParmVarDecl *PVD = MD->parameters()[i];
                if (canTypeCarryStackReference(PVD->getType())) {
                    VarParamTaint[PVD].insert(i + Offset);
                }
            }
        }

        auto evalExprParamTaint = [&](auto &self, const Expr *E, std::set<unsigned> &Out) -> void {
            if (!E) return;
            E = E->IgnoreParenCasts();
            if (!canTypeCarryStackReference(E->getType())) return;

            if (isStackAllocExpr(E)) {
                const auto *CE = cast<CallExpr>(E);
                if (CE->getNumArgs() >= 1) {
                    self(self, CE->getArg(0), Out);
                }
                return;
            }
            if (const auto *DRE = dyn_cast<DeclRefExpr>(E)) {
                if (const auto *VD = dyn_cast<VarDecl>(DRE->getDecl())) {
                    if (auto It = VarParamTaint.find(VD); It != VarParamTaint.end()) {
                        Out.insert(It->second.begin(), It->second.end());
                    }
                }
                return;
            }
            if (const auto *IVR = dyn_cast<ObjCIvarRefExpr>(E)) {
                self(self, IVR->getBase(), Out);
                return;
            }
            if (const auto *UO = dyn_cast<UnaryOperator>(E)) {
                if (UO->getOpcode() == UO_AddrOf) {
                    const Expr *Sub = UO->getSubExpr()->IgnoreParenCasts();
                    if (const auto *ASE = dyn_cast<ArraySubscriptExpr>(Sub)) {
                        self(self, ASE->getBase(), Out);
                        return;
                    }
                    if (const auto *ME = dyn_cast<MemberExpr>(Sub)) {
                        self(self, ME->getBase(), Out);
                        return;
                    }
                    if (const auto *IVR = dyn_cast<ObjCIvarRefExpr>(Sub)) {
                        self(self, IVR->getBase(), Out);
                        return;
                    }
                }
                self(self, UO->getSubExpr(), Out);
                return;
            }
            if (const auto *ME = dyn_cast<MemberExpr>(E)) {
                self(self, ME->getBase(), Out);
                return;
            }
            if (const auto *ASE = dyn_cast<ArraySubscriptExpr>(E)) {
                self(self, ASE->getBase(), Out);
                return;
            }
            if (const auto *BO = dyn_cast<BinaryOperator>(E)) {
                if (BO->getOpcode() == BO_Add || BO->getOpcode() == BO_Sub) {
                    self(self, BO->getLHS(), Out);
                    self(self, BO->getRHS(), Out);
                } else if (BO->getOpcode() == BO_Comma) {
                    self(self, BO->getRHS(), Out);
                }
                return;
            }
            if (const auto *CO = dyn_cast<ConditionalOperator>(E)) {
                self(self, CO->getTrueExpr(), Out);
                self(self, CO->getFalseExpr(), Out);
                return;
            }
            if (const auto *ILE = dyn_cast<InitListExpr>(E)) {
                for (const Expr *InitE : ILE->inits()) {
                    self(self, InitE, Out);
                }
                return;
            }
            if (const auto *CLE = dyn_cast<CompoundLiteralExpr>(E)) {
                self(self, CLE->getInitializer(), Out);
                return;
            }
            if (const auto *CE = dyn_cast<CallExpr>(E)) {
                if (const FunctionDecl *Callee = CE->getDirectCallee()) {
                    HelperParamSummary Sub = lookupWorkingSummary(Callee);
                    for (unsigned Idx : Sub.ReturnedParams) {
                        if (Idx < CE->getNumArgs()) {
                            self(self, CE->getArg(Idx), Out);
                        }
                    }
                }
                return;
            }
            if (const auto *OME = dyn_cast<ObjCMessageExpr>(E)) {
                HelperParamSummary Sub = unionMessageSummaries(OME);
                bool IsInst = OME->isInstanceMessage();
                for (unsigned Idx : Sub.ReturnedParams) {
                    if (IsInst) {
                        if (Idx == 0u && OME->getInstanceReceiver()) {
                            self(self, OME->getInstanceReceiver(), Out);
                        } else if (Idx >= 1u && (Idx - 1u) < OME->getNumArgs()) {
                            self(self, OME->getArg(Idx - 1u), Out);
                        }
                    } else if (Idx < OME->getNumArgs()) {
                        self(self, OME->getArg(Idx), Out);
                    }
                }
                return;
            }
        };

        bool AnyChanged = false;
        bool LocalVarChanged = false;

        auto recordSinkFromLHS = [&](const Expr *LhsExpr, const std::set<unsigned> &RhsTaint) {
            if (!LhsExpr || RhsTaint.empty()) return;
            SinkBaseInfo Sink = inspectAssignmentLHS(LhsExpr);
            if (!Sink.BaseVD) return;
            if (Sink.BaseVD->hasGlobalStorage()) {
                for (unsigned Idx : RhsTaint) {
                    if (DstSets.GlobalSinks.emplace(Idx, Sink.BaseVD->getNameAsString()).second) {
                        AnyChanged = true;
                    }
                }
            } else if (Sink.DereferencedPointer) {
                if (auto DstIt = VarParamTaint.find(Sink.BaseVD); DstIt != VarParamTaint.end()) {
                    for (unsigned SrcIdx : RhsTaint) {
                        for (unsigned DstIdx : DstIt->second) {
                            if (SrcIdx != DstIdx) {
                                if (DstSets.OutParamSinks.emplace(SrcIdx, DstIdx).second) {
                                    AnyChanged = true;
                                }
                            }
                        }
                    }
                }
            } else {
                auto &TSet = VarParamTaint[Sink.BaseVD];
                for (unsigned Idx : RhsTaint) {
                    if (TSet.insert(Idx).second) {
                        LocalVarChanged = true;
                    }
                }
            }
        };

        auto propagateCalleeSummary = [&](const HelperParamSummary &Sub,
                                          llvm::ArrayRef<const Expr *> CallArgs) {
            for (const auto &[SubParam, GlobName] : Sub.GlobalSinks) {
                if (SubParam < CallArgs.size() && CallArgs[SubParam]) {
                    std::set<unsigned> ArgTaint;
                    evalExprParamTaint(evalExprParamTaint, CallArgs[SubParam], ArgTaint);
                    for (unsigned Idx : ArgTaint) {
                        if (DstSets.GlobalSinks.emplace(Idx, GlobName).second) {
                            AnyChanged = true;
                        }
                    }
                }
            }
            for (const auto &[SubSrc, SubDst] : Sub.OutParamSinks) {
                if (SubSrc < CallArgs.size() && SubDst < CallArgs.size() &&
                    CallArgs[SubSrc] && CallArgs[SubDst]) {
                    std::set<unsigned> SrcTaint;
                    evalExprParamTaint(evalExprParamTaint, CallArgs[SubSrc], SrcTaint);
                    if (SrcTaint.empty()) continue;
                    const Expr *DstArg = CallArgs[SubDst]->IgnoreParenCasts();
                    if (const auto *AddrUO = dyn_cast<UnaryOperator>(DstArg);
                        AddrUO && AddrUO->getOpcode() == UO_AddrOf) {
                        recordSinkFromLHS(AddrUO->getSubExpr(), SrcTaint);
                    } else {
                        std::set<unsigned> DstTaint;
                        evalExprParamTaint(evalExprParamTaint, DstArg, DstTaint);
                        for (unsigned SIdx : SrcTaint) {
                            for (unsigned DIdx : DstTaint) {
                                if (SIdx != DIdx) {
                                    if (DstSets.OutParamSinks.emplace(SIdx, DIdx).second) {
                                        AnyChanged = true;
                                    }
                                }
                            }
                        }
                    }
                }
            }
        };

        auto walkHelperStmt = [&](auto &self, const Stmt *S) -> void {
            if (!S) return;
            if (const auto *DS = dyn_cast<DeclStmt>(S)) {
                for (const Decl *D : DS->decls()) {
                    if (const auto *VD = dyn_cast<VarDecl>(D); VD && VD->getInit()) {
                        std::set<unsigned> InitTaint;
                        evalExprParamTaint(evalExprParamTaint, VD->getInit(), InitTaint);
                        auto &TSet = VarParamTaint[VD];
                        for (unsigned Idx : InitTaint) {
                            if (TSet.insert(Idx).second) LocalVarChanged = true;
                        }
                    }
                }
            } else if (const auto *BO = dyn_cast<BinaryOperator>(S); BO && BO->isAssignmentOp()) {
                std::set<unsigned> RhsTaint;
                evalExprParamTaint(evalExprParamTaint, BO->getRHS(), RhsTaint);
                recordSinkFromLHS(BO->getLHS(), RhsTaint);
            } else if (const auto *CE = dyn_cast<CallExpr>(S)) {
                if (const FunctionDecl *Callee = CE->getDirectCallee()) {
                    HelperParamSummary Sub = lookupWorkingSummary(Callee);
                    llvm::SmallVector<const Expr *, 8> Args;
                    for (unsigned i = 0; i < CE->getNumArgs(); ++i) Args.push_back(CE->getArg(i));
                    propagateCalleeSummary(Sub, Args);
                }
            } else if (const auto *OME = dyn_cast<ObjCMessageExpr>(S)) {
                HelperParamSummary Sub = unionMessageSummaries(OME);
                llvm::SmallVector<const Expr *, 8> Args;
                if (OME->isInstanceMessage()) {
                    Args.push_back(OME->getInstanceReceiver());
                }
                for (unsigned i = 0; i < OME->getNumArgs(); ++i) Args.push_back(OME->getArg(i));
                propagateCalleeSummary(Sub, Args);
            } else if (const auto *RS = dyn_cast<ReturnStmt>(S)) {
                if (canTypeCarryStackReference(RetTy)) {
                    std::set<unsigned> RetTaint;
                    evalExprParamTaint(evalExprParamTaint, RS->getRetValue(), RetTaint);
                    for (unsigned Idx : RetTaint) {
                        if (DstSets.ReturnedParams.insert(Idx).second) {
                            AnyChanged = true;
                        }
                    }
                }
            }
            for (const Stmt *Child : S->children()) {
                self(self, Child);
            }
        };

        do {
            LocalVarChanged = false;
            walkHelperStmt(walkHelperStmt, BodyDecl->getBody());
        } while (LocalVarChanged);

        return AnyChanged;
    };

    bool SCCChanged = false;
    do {
        SCCChanged = false;
        for (const Decl *CanonC : Component) {
            const Decl *BodyD = BodyDeclForCanon.lookup(CanonC);
            if (!BodyD) continue;
            if (evalStepForCallable(BodyD, Working[CanonC])) {
                SCCChanged = true;
            }
        }
    } while (SCCChanged);

    for (const Decl *CanonC : Component) {
        HelperParamSummary FinalSum;
        const SummarySets &WS = Working[CanonC];
        for (unsigned Idx : WS.ReturnedParams) FinalSum.ReturnedParams.push_back(Idx);
        for (const auto &GS : WS.GlobalSinks) FinalSum.GlobalSinks.push_back(GS);
        for (const auto &OPS : WS.OutParamSinks) FinalSum.OutParamSinks.push_back(OPS);
        CallableSummaryCache[CanonC] = std::move(FinalSum);
    }

    return CallableSummaryCache.lookup(CanonRoot);
}

void VeriObjCVisitor::analyzeFunctionCFGDataflow(Stmt *Body, DeclContext *DC) {
    if (!Body || !DC) return;
    auto *OwnerDecl = dyn_cast<Decl>(DC);
    if (!OwnerDecl) return;

    std::string FnName = getEnclosingCallableName(DC);

    // 1. Pre-pass: assign lexical scope depths, active VERIOBJC_SCOPED_STACK guards,
    //    and identify veriobjc_move() internal AST nodes
    struct ScopedStackGuardInfo {
        const Expr *ArenaExpr = nullptr;
        unsigned GuardDepth = 0u;
    };

    llvm::DenseMap<const Stmt *, unsigned> StmtScopeDepth;
    llvm::DenseMap<const VarDecl *, unsigned> VarScopeDepth;
    std::map<const Stmt *, llvm::SmallVector<ScopedStackGuardInfo, 2>> StmtActiveGuards;
    std::map<const CallExpr *, LinearTarget> MoveMarkerCalls;
    llvm::DenseSet<const Stmt *> MoveInternalStmts;
    llvm::DenseSet<const DeclRefExpr *> DirectAssignLHSRefs;
    llvm::DenseSet<const MemberExpr *> DirectAssignLHSMembers;
    llvm::DenseSet<const DeclRefExpr *> DirectAssignLHSSubscriptBases;
    llvm::DenseSet<const DeclRefExpr *> MemberBaseRefs;

    if (const auto *FD = dyn_cast<FunctionDecl>(DC)) {
        for (const ParmVarDecl *PVD : FD->parameters()) {
            VarScopeDepth[PVD] = 0u;
        }
    } else if (const auto *MD = dyn_cast<ObjCMethodDecl>(DC)) {
        if (MD->getSelfDecl()) VarScopeDepth[MD->getSelfDecl()] = 0u;
        for (const ParmVarDecl *PVD : MD->parameters()) {
            VarScopeDepth[PVD] = 0u;
        }
    }

    llvm::SmallVector<ScopedStackGuardInfo, 4> ActiveGuardStack;

    auto preScanAST = [&](auto &self, const Stmt *S, unsigned Depth) -> void {
        if (!S) return;
        unsigned NextDepth = Depth;
        if (isa<CompoundStmt>(S)) {
            NextDepth = Depth + 1u;
        }
        StmtScopeDepth[S] = NextDepth;
        if (!ActiveGuardStack.empty()) {
            StmtActiveGuards[S].assign(ActiveGuardStack.begin(), ActiveGuardStack.end());
        }

        if (const auto *ME = dyn_cast<MemberExpr>(S)) {
            if (const auto *BaseDRE = dyn_cast<DeclRefExpr>(ME->getBase()->IgnoreParenCasts())) {
                MemberBaseRefs.insert(BaseDRE);
            }
        }

        if (const auto *CS = dyn_cast<CompoundStmt>(S)) {
            size_t SavedGuardCount = ActiveGuardStack.size();
            for (const Stmt *Child : CS->body()) {
                self(self, Child, NextDepth);
                if (const auto *DS = dyn_cast_or_null<DeclStmt>(Child)) {
                    for (const Decl *D : DS->decls()) {
                        if (const auto *VD = dyn_cast<VarDecl>(D);
                            VD && isVeriObjCScopeCleanupVar(VD)) {
                            ActiveGuardStack.push_back({ extractScopeGuardArenaExpr(VD), NextDepth });
                        }
                    }
                }
            }
            ActiveGuardStack.resize(SavedGuardCount);
            return;
        }

        if (const auto *DS = dyn_cast<DeclStmt>(S)) {
            for (const Decl *D : DS->decls()) {
                if (const auto *VD = dyn_cast<VarDecl>(D)) {
                    VarScopeDepth[VD] = NextDepth;
                }
            }
        } else if (const auto *BO = dyn_cast<BinaryOperator>(S)) {
            if (BO->getOpcode() == BO_Comma) {
                if (const auto *CE = dyn_cast<CallExpr>(BO->getLHS()->IgnoreParenCasts())) {
                    const FunctionDecl *Callee = CE->getDirectCallee();
                    if (Callee && Callee->getName() == "__veriobjc_mark_moved" && CE->getNumArgs() == 1) {
                        LinearTarget MovedTgt = extractLinearTarget(CE->getArg(0));
                        if (MovedTgt.RootVD) {
                            MoveMarkerCalls[CE] = MovedTgt;
                            collectSubtreeStmts(CE->getArg(0), MoveInternalStmts);
                            collectSubtreeStmts(BO->getRHS(), MoveInternalStmts);
                        }
                    }
                }
            } else if (BO->getOpcode() == BO_Assign) {
                const Expr *LhsStripped = BO->getLHS()->IgnoreParenCasts();
                if (const auto *LhsDRE = dyn_cast<DeclRefExpr>(LhsStripped)) {
                    DirectAssignLHSRefs.insert(LhsDRE);
                } else if (const auto *LhsME = dyn_cast<MemberExpr>(LhsStripped)) {
                    DirectAssignLHSMembers.insert(LhsME);
                } else if (const auto *LhsASE = dyn_cast<ArraySubscriptExpr>(LhsStripped)) {
                    const Expr *SubBase = LhsASE->getBase()->IgnoreParenCasts();
                    while (const auto *InnerASE = dyn_cast<ArraySubscriptExpr>(SubBase)) {
                        SubBase = InnerASE->getBase()->IgnoreParenCasts();
                    }
                    if (const auto *BaseDRE = dyn_cast<DeclRefExpr>(SubBase)) {
                        DirectAssignLHSSubscriptBases.insert(BaseDRE);
                    }
                }
            }
        }

        for (const Stmt *Child : S->children()) {
            self(self, Child, NextDepth);
        }
    };
    preScanAST(preScanAST, Body, 0u);

    // 2. Build clang::CFG for path-sensitive forward monotone dataflow
    CFG::BuildOptions CfgBuildOpts;
    std::unique_ptr<CFG> Cfg = CFG::buildCFG(OwnerDecl, Body, Context, CfgBuildOpts);
    if (!Cfg) return;

    std::set<std::pair<unsigned, std::string>> EmittedMoveDiags;
    std::set<unsigned> EmittedEscapeDiags;
    std::set<std::pair<unsigned, std::string>> EmittedBlocklistDiags;

    auto emitBlocklistDanglingOnce = [&](SourceLocation Loc, llvm::StringRef VarName, llvm::StringRef BlName) {
        unsigned RawLoc = Loc.getRawEncoding();
        if (EmittedBlocklistDiags.emplace(RawLoc, VarName.str()).second) {
            unsigned Line = Context->getSourceManager().getSpellingLineNumber(Loc);
            VERIOBJC_REPORT_CHECK(
                "VOBJC-MEM-028",
                Loc,
                "VeriObjC Violation: Dangling vblocklist pointer used after vblocklist_rewind: '%0' (derived from '%1') in function '%2' at line %3."
            ) << VarName << BlName << FnName << Line;
        }
    };

    auto emitBlocklistLifoOnce = [&](SourceLocation Loc, llvm::StringRef BlName, llvm::StringRef MarkName) {
        unsigned RawLoc = Loc.getRawEncoding();
        std::string Key = "lifo:" + BlName.str() + ":" + MarkName.str();
        if (EmittedBlocklistDiags.emplace(RawLoc, Key).second) {
            unsigned Line = Context->getSourceManager().getSpellingLineNumber(Loc);
            VERIOBJC_REPORT_CHECK(
                "VOBJC-MEM-029",
                Loc,
                "VeriObjC Violation: vblocklist rewind violates LIFO mark order on '%0' using mark '%1' in function '%2' at line %3."
            ) << BlName << MarkName << FnName << Line;
        }
    };

    auto evalBlocklistOrigin = [&](auto &self, const Expr *E, const CFGDataflowState &St) -> BlocklistDerivedState {
        if (!E) return {};
        const Expr *Stripped = E->IgnoreParenCasts();
        if (!canTypeCarryStackReference(Stripped->getType()) && !canTypeCarryStackReference(E->getType())) {
            return {};
        }
        if (const auto *DRE = dyn_cast<DeclRefExpr>(Stripped)) {
            if (const auto *VD = dyn_cast<VarDecl>(DRE->getDecl())) {
                return St.BlocklistDerived.lookup(VD);
            }
            return {};
        }
        if (const auto *UO = dyn_cast<UnaryOperator>(Stripped)) {
            if (UO->getOpcode() == UO_AddrOf || UO->getOpcode() == UO_Deref) {
                return self(self, UO->getSubExpr(), St);
            }
        }
        if (const auto *ASE = dyn_cast<ArraySubscriptExpr>(Stripped)) {
            return self(self, ASE->getBase(), St);
        }
        if (const auto *ME = dyn_cast<MemberExpr>(Stripped)) {
            return self(self, ME->getBase(), St);
        }
        if (const auto *BO = dyn_cast<BinaryOperator>(Stripped)) {
            if (BO->getOpcode() == BO_Add || BO->getOpcode() == BO_Sub) {
                return joinBlocklistDerived(self(self, BO->getLHS(), St), self(self, BO->getRHS(), St));
            }
            if (BO->getOpcode() == BO_Comma) {
                return self(self, BO->getRHS(), St);
            }
        }
        if (const auto *CO = dyn_cast<ConditionalOperator>(Stripped)) {
            return joinBlocklistDerived(self(self, CO->getTrueExpr(), St), self(self, CO->getFalseExpr(), St));
        }
        if (const auto *CE = dyn_cast<CallExpr>(Stripped)) {
            if (const FunctionDecl *Callee = CE->getDirectCallee()) {
                llvm::StringRef CName = Callee->getName();
                if ((CName == "__vblocklist_push_slot_raw" ||
                     CName == "__vblocklist_at_raw" ||
                     CName == "__vblocklist_block_data_raw") && CE->getNumArgs() >= 1) {
                    if (const VarDecl *BlVD = extractVarDecl(CE->getArg(0))) {
                        return { BlVD, /*Dangling=*/false };
                    }
                } else if (CName == "__vspan_at_raw" && CE->getNumArgs() >= 1) {
                    return self(self, CE->getArg(0), St);
                } else if (CName == "__vspan_subspan_data" && CE->getNumArgs() >= 1) {
                    return self(self, CE->getArg(0), St);
                }
            }
        }
        return {};
    };

    auto extractBlocklistMarkOwnerCall = [&](const Expr *E) -> const VarDecl * {
        if (!E) return nullptr;
        if (const auto *CE = dyn_cast<CallExpr>(E->IgnoreParenCasts())) {
            if (const FunctionDecl *Callee = CE->getDirectCallee();
                Callee && Callee->getName() == "__vblocklist_mark_raw" && CE->getNumArgs() >= 1) {
                return extractVarDecl(CE->getArg(0));
            }
        }
        return nullptr;
    };

    auto emitConsumedOnce = [&](SourceLocation Loc, llvm::StringRef UsedName, llvm::StringRef RootName, LinearValState StVal) {
        unsigned RawLoc = Loc.getRawEncoding();
        if (EmittedMoveDiags.emplace(RawLoc, UsedName.str()).second) {
            reportConsumedVar(Loc, UsedName, RootName, linearStateName(StVal), FnName);
        }
    };

    auto emitEscapeOnce = [&](SourceLocation Loc, const StackProv &P, llvm::StringRef SinkDesc) {
        unsigned RawLoc = Loc.getRawEncoding();
        if (EmittedEscapeDiags.insert(RawLoc).second) {
            llvm::StringRef Root = P.RootName.empty() ? llvm::StringRef("veriobjc_stack_alloc") : llvm::StringRef(P.RootName);
            unsigned DiagDepth = P.Depth > 0u ? P.Depth : 1u;
            reportStackEscape(Loc, Root, DiagDepth, SinkDesc, FnName);
        }
    };

    auto lookupScopeDepth = [&](const Stmt *S) -> unsigned {
        auto It = StmtScopeDepth.find(S);
        return (It != StmtScopeDepth.end() && It->second > 0u) ? It->second : 1u;
    };

    auto resolveArenaExprRoots = [&](const Expr *ArenaE, const CFGDataflowState &St, std::set<const VarDecl *> &OutRoots) {
        bool Derefed = false;
        const VarDecl *BaseVD = extractArenaRootVar(ArenaE, Derefed);
        if (!BaseVD) return;
        auto It = St.AliasRoots.find(BaseVD);
        if (It != St.AliasRoots.end() && !It->second.empty()) {
            OutRoots.insert(It->second.begin(), It->second.end());
        } else {
            OutRoots.insert(BaseVD);
        }
    };

    // Provenance evaluator over expressions in a CFG state
    auto evalProvenance = [&](auto &self, const Expr *E, llvm::StringRef HintRoot, unsigned CurDepth, const CFGDataflowState &St) -> StackProv {
        if (!E) return {};
        const Expr *Stripped = E->IgnoreParenCasts();
        if (!canTypeCarryStackReference(Stripped->getType()) && !canTypeCarryStackReference(E->getType())) {
            return {};
        }

        auto activeGuardProvForArenaExpr = [&](const Expr *CandidateE) -> StackProv {
            if (!CandidateE) return {};
            QualType CTy = CandidateE->getType();
            const auto *PT = CTy.isNull() ? nullptr : CTy->getAs<PointerType>();
            const auto *RT = PT ? PT->getPointeeType()->getAs<RecordType>() : nullptr;
            if (!RT || RT->getDecl()->getName() != "veriobjc_stack") {
                return {};
            }
            auto GIt = StmtActiveGuards.find(CandidateE);
            if (GIt == StmtActiveGuards.end()) return {};

            std::set<const VarDecl *> CandRoots;
            resolveArenaExprRoots(CandidateE, St, CandRoots);
            unsigned MaxGuardDepth = 0u;
            for (const ScopedStackGuardInfo &G : GIt->second) {
                std::set<const VarDecl *> GuardRoots;
                resolveArenaExprRoots(G.ArenaExpr, St, GuardRoots);
                bool Overlaps = (GuardRoots.empty() || CandRoots.empty());
                if (!Overlaps) {
                    for (const VarDecl *GR : GuardRoots) {
                        if (CandRoots.count(GR) > 0u) {
                            Overlaps = true;
                            break;
                        }
                    }
                }
                if (Overlaps) {
                    MaxGuardDepth = std::max(MaxGuardDepth, G.GuardDepth);
                }
            }
            if (MaxGuardDepth == 0u) return {};
            bool Derefed = false;
            const VarDecl *BaseVD = extractArenaRootVar(CandidateE, Derefed);
            std::string RName = !HintRoot.empty()
                ? HintRoot.str()
                : (BaseVD ? BaseVD->getNameAsString() : std::string("veriobjc_stack_alloc"));
            return { MaxGuardDepth, false, true, RName };
        };

        StackProv ActiveArenaGuardP = activeGuardProvForArenaExpr(Stripped);

        if (isStackAllocExpr(Stripped)) {
            std::string Name = HintRoot.empty() ? "veriobjc_stack_alloc" : HintRoot.str();
            const auto *AllocCE = cast<CallExpr>(Stripped);
            unsigned ArenaDepth = 0u;
            bool FromParam = false;

            if (AllocCE->getNumArgs() >= 1) {
                const Expr *ArenaArg = AllocCE->getArg(0);
                StackProv ArgP = self(self, ArenaArg, "", CurDepth, St);
                ArenaDepth = std::max(ArenaDepth, ArgP.Depth);
                if (ArgP.FromParamArena) FromParam = true;

                bool Derefed = false;
                const VarDecl *BaseVD = extractArenaRootVar(ArenaArg, Derefed);
                std::set<const VarDecl *> AllocRoots;
                resolveArenaExprRoots(ArenaArg, St, AllocRoots);

                if (BaseVD && !Derefed && !BaseVD->getType()->isPointerType() &&
                    BaseVD->hasLocalStorage() && !isParameterOrSelfVar(BaseVD)) {
                    ArenaDepth = std::max(ArenaDepth, VarScopeDepth.lookup(BaseVD));
                }
                for (const VarDecl *R : AllocRoots) {
                    if (!R) continue;
                    if (!R->getType()->isPointerType() && R->hasLocalStorage() && !isParameterOrSelfVar(R)) {
                        ArenaDepth = std::max(ArenaDepth, VarScopeDepth.lookup(R));
                    } else if (!R->hasGlobalStorage()) {
                        FromParam = true;
                    }
                }
                if (AllocRoots.empty()) {
                    FromParam = true;
                }

                if (auto GIt = StmtActiveGuards.find(Stripped); GIt != StmtActiveGuards.end()) {
                    for (const ScopedStackGuardInfo &G : GIt->second) {
                        std::set<const VarDecl *> GuardRoots;
                        resolveArenaExprRoots(G.ArenaExpr, St, GuardRoots);
                        bool Overlaps = (GuardRoots.empty() || AllocRoots.empty());
                        if (!Overlaps) {
                            for (const VarDecl *GR : GuardRoots) {
                                if (AllocRoots.count(GR) > 0u) {
                                    Overlaps = true;
                                    break;
                                }
                            }
                        }
                        if (Overlaps) {
                            ArenaDepth = std::max(ArenaDepth, G.GuardDepth);
                        }
                    }
                }
            } else {
                ArenaDepth = CurDepth;
            }
            return { ArenaDepth, FromParam && (ArenaDepth == 0u), /*IsStackArenaRef=*/true, Name };
        }

        if (const auto *DRE = dyn_cast<DeclRefExpr>(Stripped)) {
            StackProv OutP = ActiveArenaGuardP;
            if (const auto *VD = dyn_cast<VarDecl>(DRE->getDecl())) {
                if (auto It = St.Prov.find(VD); It != St.Prov.end() && It->second.hasAnyStackOrigin()) {
                    OutP = joinStackProv(OutP, It->second);
                }
                if (VD->getType()->isArrayType() && VD->hasLocalStorage()) {
                    unsigned VDepth = VarScopeDepth.lookup(VD);
                    if (VDepth > 0u) {
                        OutP = joinStackProv(OutP, { VDepth, false, true, VD->getNameAsString() });
                    }
                }
            }
            return OutP;
        }

        if (const auto *UO = dyn_cast<UnaryOperator>(Stripped)) {
            if (UO->getOpcode() == UO_AddrOf) {
                const Expr *Sub = UO->getSubExpr()->IgnoreParenCasts();
                if (const auto *ASE = dyn_cast<ArraySubscriptExpr>(Sub)) {
                    return joinStackProv(ActiveArenaGuardP, self(self, ASE->getBase(), HintRoot, CurDepth, St));
                }
                if (const auto *IVR = dyn_cast<ObjCIvarRefExpr>(Sub)) {
                    return joinStackProv(ActiveArenaGuardP, self(self, IVR->getBase(), HintRoot, CurDepth, St));
                }
                if (const auto *ME = dyn_cast<MemberExpr>(Sub)) {
                    if (ME->isArrow()) {
                        return joinStackProv(ActiveArenaGuardP, self(self, ME->getBase(), HintRoot, CurDepth, St));
                    }
                    if (const VarDecl *BaseVD = extractVarDecl(ME->getBase())) {
                        auto BaseP = joinStackProv(ActiveArenaGuardP, St.Prov.lookup(BaseVD));
                        unsigned VDepth = (BaseVD->hasLocalStorage() && !isParameterOrSelfVar(BaseVD))
                            ? VarScopeDepth.lookup(BaseVD)
                            : 0u;
                        if (VDepth > BaseP.Depth) {
                            return joinStackProv(BaseP, { VDepth, false, true, BaseVD->getNameAsString() });
                        }
                        return BaseP;
                    }
                }
                if (const auto *SubDRE = dyn_cast<DeclRefExpr>(Sub)) {
                    if (const auto *VD = dyn_cast<VarDecl>(SubDRE->getDecl());
                        VD && VD->hasLocalStorage() && !isParameterOrSelfVar(VD)) {
                        unsigned VDepth = VarScopeDepth.lookup(VD);
                        StackProv LocalP{ VDepth, false, true, VD->getNameAsString() };
                        return joinStackProv(ActiveArenaGuardP, joinStackProv(St.Prov.lookup(VD), LocalP));
                    }
                }
                return joinStackProv(ActiveArenaGuardP, self(self, Sub, HintRoot, CurDepth, St));
            }
            if (UO->getOpcode() == UO_Deref) {
                return self(self, UO->getSubExpr(), HintRoot, CurDepth, St);
            }
        }

        if (const auto *ASE = dyn_cast<ArraySubscriptExpr>(Stripped)) {
            return self(self, ASE->getBase(), HintRoot, CurDepth, St);
        }

        if (const auto *IVR = dyn_cast<ObjCIvarRefExpr>(Stripped)) {
            if (IVR->getDecl()->getType()->isArrayType()) {
                return self(self, IVR->getBase(), HintRoot, CurDepth, St);
            }
            if (const VarDecl *BaseVD = extractVarDecl(IVR->getBase())) {
                return St.PointeeProv.lookup(BaseVD);
            }
            return {};
        }

        if (const auto *ME = dyn_cast<MemberExpr>(Stripped)) {
            if (ME->isArrow()) {
                const Expr *ArrowBase = ME->getBase()->IgnoreParenCasts();
                if (const auto *AddrUO = dyn_cast<UnaryOperator>(ArrowBase);
                    AddrUO && AddrUO->getOpcode() == UO_AddrOf) {
                    return self(self, AddrUO->getSubExpr(), HintRoot, CurDepth, St);
                }
                if (ME->getMemberDecl()->getType()->isArrayType()) {
                    return self(self, ME->getBase(), HintRoot, CurDepth, St);
                }
                if (const VarDecl *ArrowVD = extractVarDecl(ArrowBase)) {
                    return St.PointeeProv.lookup(ArrowVD);
                }
                return {};
            }
            return self(self, ME->getBase(), HintRoot, CurDepth, St);
        }

        if (const auto *BO = dyn_cast<BinaryOperator>(Stripped)) {
            if (BO->getOpcode() == BO_Add || BO->getOpcode() == BO_Sub) {
                return joinStackProv(
                    self(self, BO->getLHS(), HintRoot, CurDepth, St),
                    self(self, BO->getRHS(), HintRoot, CurDepth, St)
                );
            }
            if (BO->getOpcode() == BO_Comma) {
                return self(self, BO->getRHS(), HintRoot, CurDepth, St);
            }
        }

        if (const auto *CO = dyn_cast<ConditionalOperator>(Stripped)) {
            return joinStackProv(
                self(self, CO->getTrueExpr(), HintRoot, CurDepth, St),
                self(self, CO->getFalseExpr(), HintRoot, CurDepth, St)
            );
        }

        if (const auto *ILE = dyn_cast<InitListExpr>(Stripped)) {
            StackProv Acc;
            for (const Expr *InitE : ILE->inits()) {
                Acc = joinStackProv(Acc, self(self, InitE, HintRoot, CurDepth, St));
            }
            return Acc;
        }

        if (const auto *CLE = dyn_cast<CompoundLiteralExpr>(Stripped)) {
            return self(self, CLE->getInitializer(), HintRoot, CurDepth, St);
        }

        if (const auto *CE = dyn_cast<CallExpr>(Stripped)) {
            if (const FunctionDecl *Callee = CE->getDirectCallee()) {
                HelperParamSummary Sub = getCallableParamSummary(Callee);
                StackProv Acc;
                for (unsigned Idx : Sub.ReturnedParams) {
                    if (Idx < CE->getNumArgs()) {
                        Acc = joinStackProv(Acc, self(self, CE->getArg(Idx), HintRoot, CurDepth, St));
                    }
                }
                return Acc;
            }
        }

        if (const auto *OME = dyn_cast<ObjCMessageExpr>(Stripped)) {
            llvm::SmallVector<const ObjCMethodDecl *, 4> Impls;
            collectClosedWorldMethodImpls(OME, Impls);
            StackProv Acc;
            bool IsInst = OME->isInstanceMessage();
            if (Impls.empty() && canTypeCarryStackReference(OME->getType())) {
                if (IsInst && OME->getInstanceReceiver() &&
                    canTypeCarryStackReference(OME->getInstanceReceiver()->getType())) {
                    Acc = joinStackProv(Acc, self(self, OME->getInstanceReceiver(), HintRoot, CurDepth, St));
                }
                for (unsigned i = 0; i < OME->getNumArgs(); ++i) {
                    if (canTypeCarryStackReference(OME->getArg(i)->getType())) {
                        Acc = joinStackProv(Acc, self(self, OME->getArg(i), HintRoot, CurDepth, St));
                    }
                }
                return Acc;
            }
            for (const ObjCMethodDecl *ImplMD : Impls) {
                HelperParamSummary Sub = getCallableParamSummary(ImplMD);
                for (unsigned Idx : Sub.ReturnedParams) {
                    if (IsInst) {
                        if (Idx == 0u && OME->getInstanceReceiver()) {
                            Acc = joinStackProv(Acc, self(self, OME->getInstanceReceiver(), HintRoot, CurDepth, St));
                        } else if (Idx >= 1u && (Idx - 1u) < OME->getNumArgs()) {
                            Acc = joinStackProv(Acc, self(self, OME->getArg(Idx - 1u), HintRoot, CurDepth, St));
                        }
                    } else if (Idx < OME->getNumArgs()) {
                        Acc = joinStackProv(Acc, self(self, OME->getArg(Idx), HintRoot, CurDepth, St));
                    }
                }
            }
            return Acc;
        }

        return {};
    };

    auto checkVarNotConsumed = [&](const VarDecl *VD, SourceLocation Loc, bool CheckFreedToo, bool WholeStructUse, const CFGDataflowState &St) -> bool {
        if (!VD) return true;
        if (auto TgtsIt = St.AliasTargets.find(VD); TgtsIt != St.AliasTargets.end() && !TgtsIt->second.empty()) {
            for (const LinearTarget &Tgt : TgtsIt->second) {
                if (!Tgt.RootVD) continue;
                LinearValState RSt = St.Linear.lookup(Tgt.RootVD);
                if (RSt == LinearValState::Moved || RSt == LinearValState::MaybeMoved) {
                    emitConsumedOnce(Loc, VD->getName(), Tgt.RootVD->getName(), RSt);
                    return false;
                }
                if (Tgt.Field) {
                    auto FIt = St.FieldLinear.find(Tgt);
                    LinearValState FSt = (FIt != St.FieldLinear.end()) ? FIt->second : LinearValState::Unreached;
                    if (FSt == LinearValState::Moved || FSt == LinearValState::MaybeMoved) {
                        emitConsumedOnce(Loc, VD->getName(), formatLinearTargetName(Tgt), FSt);
                        return false;
                    }
                }
            }
        }
        if (auto RootsIt = St.AliasRoots.find(VD); RootsIt != St.AliasRoots.end() && !RootsIt->second.empty()) {
            for (const VarDecl *R : RootsIt->second) {
                LinearValState RSt = St.Linear.lookup(R);
                if (RSt == LinearValState::Moved || RSt == LinearValState::MaybeMoved) {
                    emitConsumedOnce(Loc, VD->getName(), R->getName(), RSt);
                    return false;
                }
                if (CheckFreedToo) {
                    LinearValState FSt = St.PoolFreed.lookup(R);
                    if (FSt == LinearValState::Moved || FSt == LinearValState::MaybeMoved) {
                        emitConsumedOnce(Loc, VD->getName(), R->getName(), FSt);
                        return false;
                    }
                }
            }
        }
        LinearValState SelfSt = St.Linear.lookup(VD);
        if (SelfSt == LinearValState::Moved || SelfSt == LinearValState::MaybeMoved) {
            emitConsumedOnce(Loc, VD->getName(), VD->getName(), SelfSt);
            return false;
        }
        if (WholeStructUse) {
            for (const auto &[Tgt, FSt] : St.FieldLinear) {
                if (Tgt.RootVD == VD && (FSt == LinearValState::Moved || FSt == LinearValState::MaybeMoved)) {
                    emitConsumedOnce(Loc, VD->getName(), formatLinearTargetName(Tgt), FSt);
                    return false;
                }
            }
        }
        if (CheckFreedToo) {
            LinearValState SelfFr = St.PoolFreed.lookup(VD);
            if (SelfFr == LinearValState::Moved || SelfFr == LinearValState::MaybeMoved) {
                emitConsumedOnce(Loc, VD->getName(), VD->getName(), SelfFr);
                return false;
            }
        }
        return true;
    };

    auto checkTargetNotConsumed = [&](const LinearTarget &Tgt, SourceLocation Loc, const CFGDataflowState &St) -> bool {
        if (!Tgt.RootVD) return true;
        if (!Tgt.Field) {
            return checkVarNotConsumed(Tgt.RootVD, Loc, /*CheckFreedToo=*/true, /*WholeStructUse=*/true, St);
        }
        if (!checkVarNotConsumed(Tgt.RootVD, Loc, /*CheckFreedToo=*/false, /*WholeStructUse=*/false, St)) {
            return false;
        }
        auto FIt = St.FieldLinear.find(Tgt);
        LinearValState FSt = (FIt != St.FieldLinear.end()) ? FIt->second : LinearValState::Unreached;
        if (FSt == LinearValState::Moved || FSt == LinearValState::MaybeMoved) {
            std::string TgtStr = formatLinearTargetName(Tgt);
            emitConsumedOnce(Loc, TgtStr, TgtStr, FSt);
            return false;
        }
        return true;
    };

    auto consumeTargetAndRoots = [&](const LinearTarget &Tgt, CFGDataflowState &St) {
        if (!Tgt.RootVD) return;
        if (!Tgt.Field) {
            St.Linear[Tgt.RootVD] = LinearValState::Moved;
            auto It = St.AliasRoots.find(Tgt.RootVD);
            if (It != St.AliasRoots.end()) {
                for (const VarDecl *R : It->second) {
                    St.Linear[R] = LinearValState::Moved;
                }
            }
            if (auto TIt = St.AliasTargets.find(Tgt.RootVD); TIt != St.AliasTargets.end()) {
                for (const LinearTarget &AT : TIt->second) {
                    if (AT.Field) {
                        St.FieldLinear[AT] = LinearValState::Moved;
                    } else if (AT.RootVD) {
                        St.Linear[AT.RootVD] = LinearValState::Moved;
                    }
                }
            }
        } else {
            St.FieldLinear[Tgt] = LinearValState::Moved;
            if (auto It = St.AliasRoots.find(Tgt.RootVD); It != St.AliasRoots.end()) {
                for (const VarDecl *R : It->second) {
                    St.FieldLinear[{ R, Tgt.Field }] = LinearValState::Moved;
                }
            }
        }
    };

    auto markFreedVarAndRoots = [&](const VarDecl *VD, CFGDataflowState &St) {
        if (!VD) return;
        St.PoolFreed[VD] = LinearValState::Moved;
        auto It = St.AliasRoots.find(VD);
        if (It != St.AliasRoots.end()) {
            for (const VarDecl *R : It->second) {
                St.PoolFreed[R] = LinearValState::Moved;
            }
        }
    };

    auto addExprAliasesToAggregate = [&](auto &self, const VarDecl *AggVD, const Expr *SrcExpr, CFGDataflowState &St) -> void {
        if (!AggVD || !SrcExpr) return;
        const Expr *Stripped = SrcExpr->IgnoreParenCasts();
        if (const auto *ILE = dyn_cast<InitListExpr>(Stripped)) {
            for (const Expr *Elem : ILE->inits()) {
                self(self, AggVD, Elem, St);
            }
            return;
        }
        LinearTarget SrcTgt = extractLinearTarget(Stripped);
        if (!SrcTgt.RootVD) return;
        bool TracksResource = isResourceAliasingType(Stripped->getType()) ||
                              St.IsPoolSlot.contains(SrcTgt.RootVD);
        if (!TracksResource) return;
        if (St.IsPoolSlot.contains(SrcTgt.RootVD)) {
            St.IsPoolSlot.insert(AggVD);
        }
        if (!SrcTgt.Field) {
            auto SrcRootsIt = St.AliasRoots.find(SrcTgt.RootVD);
            if (SrcRootsIt != St.AliasRoots.end() && !SrcRootsIt->second.empty()) {
                St.AliasRoots[AggVD].insert(SrcRootsIt->second.begin(), SrcRootsIt->second.end());
            } else {
                St.AliasRoots[AggVD].insert(SrcTgt.RootVD);
            }
            auto SrcTgtsIt = St.AliasTargets.find(SrcTgt.RootVD);
            if (SrcTgtsIt != St.AliasTargets.end() && !SrcTgtsIt->second.empty()) {
                St.AliasTargets[AggVD].insert(SrcTgtsIt->second.begin(), SrcTgtsIt->second.end());
            } else {
                St.AliasTargets[AggVD].insert(SrcTgt);
            }
        } else {
            auto SrcRootsIt = St.AliasRoots.find(SrcTgt.RootVD);
            if (SrcRootsIt != St.AliasRoots.end() && !SrcRootsIt->second.empty()) {
                for (const VarDecl *R : SrcRootsIt->second) {
                    St.AliasTargets[AggVD].insert({ R, SrcTgt.Field });
                }
            } else {
                St.AliasTargets[AggVD].insert(SrcTgt);
            }
        }
    };

    auto bindVarValue = [&](const VarDecl *DstVD, const Expr *InitExpr, unsigned CurDepth, CFGDataflowState &St) {
        St.Linear[DstVD] = LinearValState::Live;
        for (auto &[Tgt, FSt] : St.FieldLinear) {
            if (Tgt.RootVD == DstVD) {
                FSt = LinearValState::Live;
            }
        }
        St.PoolFreed[DstVD] = LinearValState::Live;
        if (isPoolAllocCallExpr(InitExpr)) {
            St.IsPoolSlot.insert(DstVD);
        } else {
            St.IsPoolSlot.erase(DstVD);
        }
        St.AliasRoots[DstVD].clear();
        St.AliasTargets[DstVD].clear();

        LinearTarget InitTgt = InitExpr ? extractLinearTarget(InitExpr) : LinearTarget{};
        const VarDecl *SrcVD = InitExpr ? extractVarDecl(InitExpr) : nullptr;
        bool IsAliasCarrier = isResourceAliasingType(DstVD->getType()) ||
                              (InitTgt.RootVD && St.IsPoolSlot.contains(InitTgt.RootVD));
        if (InitTgt.RootVD && IsAliasCarrier) {
            if (St.IsPoolSlot.contains(InitTgt.RootVD)) {
                St.IsPoolSlot.insert(DstVD);
            }
            if (!InitTgt.Field) {
                auto SrcRootsIt = St.AliasRoots.find(InitTgt.RootVD);
                if (SrcRootsIt != St.AliasRoots.end() && !SrcRootsIt->second.empty()) {
                    St.AliasRoots[DstVD] = SrcRootsIt->second;
                } else {
                    St.AliasRoots[DstVD].insert(InitTgt.RootVD);
                }
                auto SrcTgtsIt = St.AliasTargets.find(InitTgt.RootVD);
                if (SrcTgtsIt != St.AliasTargets.end() && !SrcTgtsIt->second.empty()) {
                    St.AliasTargets[DstVD] = SrcTgtsIt->second;
                } else {
                    St.AliasTargets[DstVD].insert(InitTgt);
                }
            } else {
                St.AliasRoots[DstVD].insert(DstVD);
                auto SrcRootsIt = St.AliasRoots.find(InitTgt.RootVD);
                if (SrcRootsIt != St.AliasRoots.end() && !SrcRootsIt->second.empty()) {
                    for (const VarDecl *R : SrcRootsIt->second) {
                        St.AliasTargets[DstVD].insert({ R, InitTgt.Field });
                    }
                } else {
                    St.AliasTargets[DstVD].insert(InitTgt);
                }
            }
            if (SrcVD) {
                StackProv SrcPP = St.PointeeProv.lookup(SrcVD);
                if (SrcPP.hasAnyStackOrigin()) {
                    St.PointeeProv[DstVD] = SrcPP;
                } else {
                    St.PointeeProv.erase(DstVD);
                }
            } else {
                St.PointeeProv.erase(DstVD);
            }
        } else {
            St.AliasRoots[DstVD].insert(DstVD);
            St.AliasTargets[DstVD].insert({ DstVD, nullptr });
            St.PointeeProv.erase(DstVD);
            if (DstVD->getType()->isArrayType() && InitExpr) {
                addExprAliasesToAggregate(addExprAliasesToAggregate, DstVD, InitExpr, St);
            }
        }

        if (InitExpr) {
            StackProv P = evalProvenance(evalProvenance, InitExpr, DstVD->getName(), CurDepth, St);
            if (P.hasAnyStackOrigin()) {
                St.Prov[DstVD] = P;
            } else {
                St.Prov.erase(DstVD);
            }

            BlocklistDerivedState BlOrig = evalBlocklistOrigin(evalBlocklistOrigin, InitExpr, St);
            if (BlOrig.OwnerBL) {
                St.BlocklistDerived[DstVD] = BlOrig;
            } else {
                St.BlocklistDerived.erase(DstVD);
            }

            if (const VarDecl *MarkOwnerBL = extractBlocklistMarkOwnerCall(InitExpr)) {
                St.BlocklistMarkOwner[DstVD] = MarkOwnerBL;
                auto &Stk = St.BlocklistMarkStack[MarkOwnerBL];
                Stk.erase(std::remove(Stk.begin(), Stk.end(), DstVD), Stk.end());
                Stk.push_back(DstVD);
            } else {
                St.BlocklistMarkOwner.erase(DstVD);
            }
        } else {
            St.Prov.erase(DstVD);
            St.BlocklistDerived.erase(DstVD);
            St.BlocklistMarkOwner.erase(DstVD);
        }
    };

    auto checkAndRecordLhsSink = [&](const Expr *LhsExpr, const StackProv &SrcP, SourceLocation DiagLoc, CFGDataflowState &St) {
        if (!LhsExpr || (SrcP.Depth == 0u && !SrcP.FromParamArena)) return;
        SinkBaseInfo SinkInfo = inspectAssignmentLHS(LhsExpr);
        const VarDecl *BaseVD = SinkInfo.BaseVD;
        if (!BaseVD) return;

        if (BaseVD->hasGlobalStorage()) {
            std::string Sink = "global '" + BaseVD->getNameAsString() + "'";
            emitEscapeOnce(DiagLoc, SrcP, Sink);
        } else if (SrcP.Depth == 0u) {
            return;
        } else if (isParameterOrSelfVar(BaseVD) && SinkInfo.DereferencedPointer) {
            std::string Sink;
            if (isa<ImplicitParamDecl>(BaseVD)) {
                Sink = SinkInfo.FieldName.empty()
                    ? ("receiver '*" + BaseVD->getNameAsString() + "'")
                    : ("receiver ivar '" + BaseVD->getNameAsString() + "->" + SinkInfo.FieldName + "'");
            } else {
                Sink = SinkInfo.FieldName.empty()
                    ? ("out-parameter '*" + BaseVD->getNameAsString() + "'")
                    : ("out-parameter field '" + BaseVD->getNameAsString() + "->" + SinkInfo.FieldName + "'");
            }
            emitEscapeOnce(DiagLoc, SrcP, Sink);
        } else if (SinkInfo.DereferencedPointer) {
            unsigned TargetDepth = St.Prov.lookup(BaseVD).Depth;
            if (TargetDepth < SrcP.Depth) {
                std::string Sink = SinkInfo.FieldName.empty()
                    ? ("outer pointer '*" + BaseVD->getNameAsString() + "'")
                    : ("outer field '" + BaseVD->getNameAsString() + "->" + SinkInfo.FieldName + "'");
                emitEscapeOnce(DiagLoc, SrcP, Sink);
            } else {
                St.PointeeProv[BaseVD] = joinStackProv(St.PointeeProv.lookup(BaseVD), SrcP);
            }
        } else {
            unsigned HolderDepth = VarScopeDepth.lookup(BaseVD);
            if (HolderDepth < SrcP.Depth) {
                std::string Sink = SinkInfo.FieldName.empty()
                    ? ("outer variable '" + BaseVD->getNameAsString() + "'")
                    : ("outer field '" + BaseVD->getNameAsString() + "." + SinkInfo.FieldName + "'");
                emitEscapeOnce(DiagLoc, SrcP, Sink);
            } else {
                St.Prov[BaseVD] = joinStackProv(St.Prov.lookup(BaseVD), SrcP);
            }
        }
    };

    // Statement transfer function (tracks evaluated Stmts within each basic block)
    auto transferStmt = [&](auto &self, const Stmt *S, unsigned BlockScopeFallback, CFGDataflowState &St, llvm::DenseSet<const Stmt *> &Evaluated) -> void {
        if (!S || !Evaluated.insert(S).second) return;
        unsigned CurDepth = StmtScopeDepth.count(S) ? StmtScopeDepth.lookup(S) : BlockScopeFallback;

        if (const auto *DS = dyn_cast<DeclStmt>(S)) {
            for (const Decl *D : DS->decls()) {
                const auto *VD = dyn_cast<VarDecl>(D);
                if (!VD) continue;
                if (const Expr *Init = VD->getInit()) {
                    self(self, Init, CurDepth, St, Evaluated);
                }
                bindVarValue(VD, VD->getInit(), CurDepth, St);
            }
            return;
        }

        if (const auto *BO = dyn_cast<BinaryOperator>(S)) {
            if (BO->getOpcode() == BO_Assign) {
                self(self, BO->getRHS(), CurDepth, St, Evaluated);
                StackProv SrcP = evalProvenance(evalProvenance, BO->getRHS(), "", CurDepth, St);

                if (const auto *LhsDRE = dyn_cast<DeclRefExpr>(BO->getLHS()->IgnoreParenCasts())) {
                    if (const auto *DstVD = dyn_cast<VarDecl>(LhsDRE->getDecl())) {
                        Evaluated.insert(LhsDRE);
                        if (DstVD->hasGlobalStorage()) {
                            if (SrcP.Depth > 0u || SrcP.FromParamArena) {
                                std::string Sink = "global '" + DstVD->getNameAsString() + "'";
                                emitEscapeOnce(BO->getExprLoc(), SrcP, Sink);
                            }
                        } else if (SrcP.Depth > 0u) {
                            unsigned DstDepth = VarScopeDepth.lookup(DstVD);
                            if (DstDepth < SrcP.Depth) {
                                std::string Sink = "outer destination '" + DstVD->getNameAsString() + "'";
                                emitEscapeOnce(BO->getExprLoc(), SrcP, Sink);
                            }
                        }
                        bindVarValue(DstVD, BO->getRHS(), CurDepth, St);
                        return;
                    }
                }

                const Expr *LhsStripped = BO->getLHS()->IgnoreParenCasts();
                if (const auto *LhsME = dyn_cast<MemberExpr>(LhsStripped)) {
                    LinearTarget LhsTgt = extractLinearTarget(LhsME);
                    if (LhsTgt.RootVD && LhsTgt.Field) {
                        St.FieldLinear[LhsTgt] = LinearValState::Live;
                    }
                } else if (const auto *LhsASE = dyn_cast<ArraySubscriptExpr>(LhsStripped)) {
                    LinearTarget ArrTgt = extractLinearTarget(LhsASE);
                    if (ArrTgt.RootVD && !ArrTgt.Field && ArrTgt.RootVD->getType()->isArrayType()) {
                        addExprAliasesToAggregate(addExprAliasesToAggregate, ArrTgt.RootVD, BO->getRHS(), St);
                    }
                }
                self(self, BO->getLHS(), CurDepth, St, Evaluated);
                checkAndRecordLhsSink(BO->getLHS(), SrcP, BO->getExprLoc(), St);
                return;
            }
        }

        auto applyCalleeParamSummary = [&](const HelperParamSummary &HelperSum,
                                           llvm::StringRef CalleeLabel,
                                           llvm::ArrayRef<const Expr *> CallArgs,
                                           llvm::ArrayRef<StackProv> ArgProvs,
                                           SourceLocation CallLoc) {
            for (const auto &[ParamIdx, GlobName] : HelperSum.GlobalSinks) {
                if (ParamIdx < CallArgs.size() && CallArgs[ParamIdx] &&
                    (ArgProvs[ParamIdx].Depth > 0u || ArgProvs[ParamIdx].FromParamArena)) {
                    std::string SinkDesc = "global '" + GlobName + "' via helper '" + CalleeLabel.str() + "'";
                    emitEscapeOnce(CallArgs[ParamIdx]->getExprLoc(), ArgProvs[ParamIdx], SinkDesc);
                }
            }
            for (const auto &[SrcIdx, DstIdx] : HelperSum.OutParamSinks) {
                if (SrcIdx >= CallArgs.size() || DstIdx >= CallArgs.size() ||
                    !CallArgs[SrcIdx] || !CallArgs[DstIdx]) {
                    continue;
                }
                const StackProv &SrcP = ArgProvs[SrcIdx];
                if (SrcP.Depth == 0u && !SrcP.FromParamArena) continue;

                const Expr *DstArg = CallArgs[DstIdx]->IgnoreParenCasts();
                if (const auto *AddrUO = dyn_cast<UnaryOperator>(DstArg);
                    AddrUO && AddrUO->getOpcode() == UO_AddrOf) {
                    checkAndRecordLhsSink(AddrUO->getSubExpr(), SrcP, CallLoc, St);
                } else if (const VarDecl *DstPtrVD = extractVarDecl(DstArg)) {
                    if (DstPtrVD->hasGlobalStorage()) {
                        std::string SinkDesc = "global pointer '*" + DstPtrVD->getNameAsString() + "' via helper '" + CalleeLabel.str() + "'";
                        emitEscapeOnce(CallLoc, SrcP, SinkDesc);
                    } else if (SrcP.Depth > 0u) {
                        if (isParameterOrSelfVar(DstPtrVD)) {
                            std::string SinkDesc = (isa<ImplicitParamDecl>(DstPtrVD)
                                ? ("receiver '" + DstPtrVD->getNameAsString() + "'")
                                : ("out-parameter '*" + DstPtrVD->getNameAsString() + "'"))
                                + " via helper '" + CalleeLabel.str() + "'";
                            emitEscapeOnce(CallLoc, SrcP, SinkDesc);
                        } else {
                            unsigned TargetDepth = St.Prov.lookup(DstPtrVD).Depth;
                            if (TargetDepth < SrcP.Depth) {
                                std::string SinkDesc = "outer pointer '*" + DstPtrVD->getNameAsString() + "' via helper '" + CalleeLabel.str() + "'";
                                emitEscapeOnce(CallLoc, SrcP, SinkDesc);
                            } else {
                                St.PointeeProv[DstPtrVD] = joinStackProv(St.PointeeProv.lookup(DstPtrVD), SrcP);
                            }
                        }
                    }
                }
            }
        };

        if (const auto *OME = dyn_cast<ObjCMessageExpr>(S)) {
            llvm::SmallVector<const Expr *, 8> CallArgs;
            llvm::SmallVector<StackProv, 8> ArgProvs;
            if (OME->isInstanceMessage()) {
                const Expr *RecvE = OME->getInstanceReceiver();
                if (RecvE) self(self, RecvE, CurDepth, St, Evaluated);
                CallArgs.push_back(RecvE);
                ArgProvs.push_back(RecvE ? evalProvenance(evalProvenance, RecvE, "", CurDepth, St) : StackProv{});
            }
            const ObjCMethodDecl *DeclMD = OME->getMethodDecl();
            for (unsigned i = 0; i < OME->getNumArgs(); ++i) {
                const Expr *Arg = OME->getArg(i);
                self(self, Arg, CurDepth, St, Evaluated);
                CallArgs.push_back(Arg);
                ArgProvs.push_back(evalProvenance(evalProvenance, Arg, "", CurDepth, St));
                if (DeclMD && i < DeclMD->param_size() &&
                    hasVeriObjCAnnotation(DeclMD->parameters()[i], "objc_consumed")) {
                    LinearTarget ConsumedTgt = extractLinearTarget(Arg);
                    if (ConsumedTgt.RootVD) {
                        consumeTargetAndRoots(ConsumedTgt, St);
                    }
                }
            }

            llvm::SmallVector<const ObjCMethodDecl *, 4> Impls;
            collectClosedWorldMethodImpls(OME, Impls);
            for (const ObjCMethodDecl *ImplMD : Impls) {
                HelperParamSummary Sum = getCallableParamSummary(ImplMD);
                std::string Label = getDeclDisplayName(ImplMD);
                applyCalleeParamSummary(Sum, Label, CallArgs, ArgProvs, OME->getExprLoc());
            }
            return;
        }

        if (const auto *CE = dyn_cast<CallExpr>(S)) {
            if (auto MoveIt = MoveMarkerCalls.find(CE); MoveIt != MoveMarkerCalls.end()) {
                const LinearTarget &MovedTgt = MoveIt->second;
                if (checkTargetNotConsumed(MovedTgt, CE->getExprLoc(), St)) {
                    consumeTargetAndRoots(MovedTgt, St);
                }
                return;
            }

            const FunctionDecl *CalleeFD = CE->getDirectCallee();
            if (CalleeFD) {
                llvm::StringRef FnCallee = CalleeFD->getName();
                if ((FnCallee == "veriobjc_pool_free" || FnCallee == "veriobjc_gen_pool_free") && CE->getNumArgs() >= 2) {
                    self(self, CE->getArg(0), CurDepth, St, Evaluated);
                    self(self, CE->getArg(1), CurDepth, St, Evaluated);
                    LinearTarget FreedTgt = extractLinearTarget(CE->getArg(1));
                    if (const VarDecl *FreedVD = FreedTgt.RootVD) {
                        if (checkVarNotConsumed(FreedVD, CE->getArg(1)->getExprLoc(), /*CheckFreedToo=*/true, /*WholeStructUse=*/true, St)) {
                            markFreedVarAndRoots(FreedVD, St);
                        }
                    }
                    return;
                }
                if (FnCallee == "veriobjc_pool_at" && CE->getNumArgs() >= 2) {
                    self(self, CE->getArg(0), CurDepth, St, Evaluated);
                    self(self, CE->getArg(1), CurDepth, St, Evaluated);
                    LinearTarget SlotTgt = extractLinearTarget(CE->getArg(1));
                    if (const VarDecl *SlotVD = SlotTgt.RootVD) {
                        checkVarNotConsumed(SlotVD, CE->getArg(1)->getExprLoc(), /*CheckFreedToo=*/true, /*WholeStructUse=*/false, St);
                    }
                    return;
                }

                if (FnCallee == "__vspan_init_raw" && CE->getNumArgs() >= 3) {
                    // Evaluate source args first so re-initializing an existing vspan does not false-positive
                    for (unsigned i = 2; i < CE->getNumArgs(); ++i) {
                        self(self, CE->getArg(i), CurDepth, St, Evaluated);
                    }
                    StackProv SrcP = evalProvenance(evalProvenance, CE->getArg(2), "", CurDepth, St);
                    BlocklistDerivedState BlOrig = evalBlocklistOrigin(evalBlocklistOrigin, CE->getArg(2), St);
                    const Expr *OutPtrArg = CE->getArg(0)->IgnoreParenCasts();
                    if (const auto *AddrUO = dyn_cast<UnaryOperator>(OutPtrArg);
                        AddrUO && AddrUO->getOpcode() == UO_AddrOf) {
                        checkAndRecordLhsSink(AddrUO->getSubExpr(), SrcP, CE->getExprLoc(), St);
                        SinkBaseInfo SpanSink = inspectAssignmentLHS(AddrUO->getSubExpr());
                        if (SpanSink.BaseVD) {
                            if (BlOrig.OwnerBL) {
                                St.BlocklistDerived[SpanSink.BaseVD] = BlOrig;
                            } else {
                                St.BlocklistDerived.erase(SpanSink.BaseVD);
                            }
                        }
                    }
                    return;
                }

                if (FnCallee == "__vblocklist_init_raw" && CE->getNumArgs() >= 1) {
                    for (unsigned i = 0; i < CE->getNumArgs(); ++i) {
                        self(self, CE->getArg(i), CurDepth, St, Evaluated);
                    }
                    if (const VarDecl *BlVD = extractVarDecl(CE->getArg(0))) {
                        St.BlocklistMarkStack[BlVD].clear();
                        St.BlocklistMarkAmbiguous.erase(BlVD);
                        for (auto &[Var, DSt] : St.BlocklistDerived) {
                            if (DSt.OwnerBL == BlVD) DSt.Dangling = true;
                        }
                    }
                    return;
                }

                if (FnCallee == "__vblocklist_rewind_raw" && CE->getNumArgs() >= 2) {
                    self(self, CE->getArg(0), CurDepth, St, Evaluated);
                    self(self, CE->getArg(1), CurDepth, St, Evaluated);
                    const VarDecl *BlVD = extractVarDecl(CE->getArg(0));
                    const VarDecl *MarkVD = extractVarDecl(CE->getArg(1));
                    llvm::StringRef BlName = BlVD ? BlVD->getName() : llvm::StringRef("vblocklist");
                    llvm::StringRef MarkName = MarkVD ? MarkVD->getName() : llvm::StringRef("<mark>");

                    bool LifoOk = false;
                    if (BlVD && MarkVD &&
                        !St.BlocklistMarkAmbiguous.lookup(BlVD) &&
                        St.BlocklistMarkOwner.lookup(MarkVD) == BlVD) {
                        auto &Stk = St.BlocklistMarkStack[BlVD];
                        if (!Stk.empty() && Stk.back() == MarkVD) {
                            Stk.pop_back();
                            LifoOk = true;
                        }
                    }
                    if (!LifoOk) {
                        emitBlocklistLifoOnce(CE->getExprLoc(), BlName, MarkName);
                    }

                    if (BlVD) {
                        for (auto &[Var, DSt] : St.BlocklistDerived) {
                            if (DSt.OwnerBL == BlVD) {
                                DSt.Dangling = true;
                            }
                        }
                    }
                    return;
                }

                // FFI cross-boundary check on bodyless external functions
                bool IsExternalFFI = !CalleeFD->hasBody() && !isInRuntimeHeader(CalleeFD->getLocation());
                llvm::SmallVector<const Expr *, 4> CallArgs;
                llvm::SmallVector<StackProv, 4> ArgProvs(CE->getNumArgs());
                for (unsigned i = 0; i < CE->getNumArgs(); ++i) {
                    const Expr *Arg = CE->getArg(i);
                    CallArgs.push_back(Arg);
                    self(self, Arg, CurDepth, St, Evaluated);
                    ArgProvs[i] = evalProvenance(evalProvenance, Arg, "", CurDepth, St);
                    if (IsExternalFFI) {
                        const StackProv &ArgP = ArgProvs[i];
                        if (ArgP.Depth > 0u || ArgP.IsStackArenaRef) {
                            unsigned RawLoc = Arg->getExprLoc().getRawEncoding();
                            if (EmittedEscapeDiags.insert(RawLoc).second) {
                                if (!ArgP.RootName.empty() && ArgP.RootName != "veriobjc_stack_alloc") {
                                    VERIOBJC_REPORT_CHECK(
                                        "VOBJC-MEM-008",
                                        Arg->getExprLoc(),
                                        "VeriObjC Violation: Banned cross-boundary ownership: data-stack reference '%0' cannot cross an FFI boundary."
                                    ) << ArgP.RootName;
                                } else {
                                    VERIOBJC_REPORT_CHECK(
                                        "VOBJC-MEM-008",
                                        Arg->getExprLoc(),
                                        "VeriObjC Violation: Banned cross-boundary ownership: data-stack reference cannot cross an FFI boundary."
                                    );
                                }
                            }
                        }
                    }
                    if (i < CalleeFD->getNumParams() && hasVeriObjCAnnotation(CalleeFD->getParamDecl(i), "objc_consumed")) {
                        LinearTarget ConsumedTgt = extractLinearTarget(Arg);
                        if (ConsumedTgt.RootVD) {
                            consumeTargetAndRoots(ConsumedTgt, St);
                        }
                    }
                }
                if (CalleeFD->hasBody() || isInRuntimeHeader(CalleeFD->getLocation())) {
                    HelperParamSummary HelperSum = getCallableParamSummary(CalleeFD);
                    applyCalleeParamSummary(HelperSum, CalleeFD->getName(), CallArgs, ArgProvs, CE->getExprLoc());

                    const FunctionDecl *BodyFD = CalleeFD->getDefinition() ? CalleeFD->getDefinition() : CalleeFD;
                    if (CalleeFD->hasBody()) {
                        for (unsigned i = 0; i < CE->getNumArgs() && i < BodyFD->getNumParams(); ++i) {
                            QualType PT = BodyFD->getParamDecl(i)->getType();
                            if (!PT->isPointerType() || PT->getPointeeType().isConstQualified() ||
                                !canTypeCarryStackReference(PT->getPointeeType())) {
                                continue;
                            }
                            const VarDecl *OutPtrVD = extractVarDecl(CE->getArg(i));
                            if (!OutPtrVD) continue;
                            for (unsigned j = 0; j < CE->getNumArgs(); ++j) {
                                if (j == i || !ArgProvs[j].hasAnyStackOrigin()) continue;
                                St.PointeeProv[OutPtrVD] = joinStackProv(St.PointeeProv.lookup(OutPtrVD), ArgProvs[j]);
                            }
                        }
                    }
                }
                return;
            }

            const Expr *CalleeExpr = CE->getCallee();
            if (CalleeExpr && CalleeExpr->getType()->isFunctionPointerType()) {
                self(self, CalleeExpr, CurDepth, St, Evaluated);
                const Expr *CurCallee = CalleeExpr->IgnoreParenCasts();
                if (const auto *UO = dyn_cast<UnaryOperator>(CurCallee);
                    UO && UO->getOpcode() == UO_Deref) {
                    CurCallee = UO->getSubExpr()->IgnoreParenCasts();
                }
                std::string IndLabel = "<fn-ptr>";
                if (const auto *DRE = dyn_cast<DeclRefExpr>(CurCallee)) {
                    IndLabel = DRE->getDecl()->getNameAsString();
                } else if (const auto *ME = dyn_cast<MemberExpr>(CurCallee)) {
                    IndLabel = ME->getMemberDecl()->getNameAsString();
                }

                const SourceManager &SM = Context->getSourceManager();
                for (unsigned i = 0; i < CE->getNumArgs(); ++i) {
                    const Expr *Arg = CE->getArg(i);
                    self(self, Arg, CurDepth, St, Evaluated);
                    StackProv ArgP = evalProvenance(evalProvenance, Arg, "", CurDepth, St);
                    if (ArgP.Depth > 0u || ArgP.IsStackArenaRef) {
                        SourceLocation FileLoc = SM.getFileLoc(Arg->getExprLoc());
                        unsigned RawLoc = FileLoc.getRawEncoding();
                        if (EmittedEscapeDiags.insert(RawLoc).second) {
                            unsigned Line = SM.getSpellingLineNumber(FileLoc);
                            unsigned Col  = SM.getSpellingColumnNumber(FileLoc);
                            unsigned DiagDepth = ArgP.Depth > 0u ? ArgP.Depth : 1u;
                            llvm::StringRef Root = ArgP.RootName.empty() ? llvm::StringRef("veriobjc_stack_alloc") : llvm::StringRef(ArgP.RootName);
                            VERIOBJC_REPORT_CHECK(
                                "VOBJC-MEM-034",
                                FileLoc,
                                "VeriObjC Violation: Escaping data-stack reference '%0' (rooted at scope depth %1) cannot be passed to indirect function-pointer call '%2' in '%3' at %4:%5; copy flat values out or pass outer/static storage."
                            ) << Root << DiagDepth << IndLabel << FnName << Line << Col;
                        }
                    }
                }
                return;
            }
        }

        if (const auto *RS = dyn_cast<ReturnStmt>(S)) {
            if (const Expr *RetE = RS->getRetValue()) {
                self(self, RetE, CurDepth, St, Evaluated);
                StackProv RetP = evalProvenance(evalProvenance, RetE, "", CurDepth, St);
                if (RetP.Depth > 0u) {
                    emitEscapeOnce(RS->getReturnLoc(), RetP, "caller return value");
                }
            }
            return;
        }

        if (const auto *ME = dyn_cast<MemberExpr>(S)) {
            if (!MoveInternalStmts.contains(ME) && !DirectAssignLHSMembers.contains(ME)) {
                LinearTarget Tgt = extractLinearTarget(ME);
                if (Tgt.RootVD && Tgt.Field) {
                    checkTargetNotConsumed(Tgt, ME->getMemberLoc(), St);
                }
            }
            for (const Stmt *Child : S->children()) {
                self(self, Child, CurDepth, St, Evaluated);
            }
            return;
        }

        if (const auto *DRE = dyn_cast<DeclRefExpr>(S)) {
            if (!MoveInternalStmts.contains(DRE) &&
                !DirectAssignLHSRefs.contains(DRE) &&
                !DirectAssignLHSSubscriptBases.contains(DRE)) {
                if (const auto *VD = dyn_cast<VarDecl>(DRE->getDecl())) {
                    bool WholeStruct = !MemberBaseRefs.contains(DRE);
                    checkVarNotConsumed(VD, DRE->getLocation(), /*CheckFreedToo=*/false, WholeStruct, St);
                    auto BlIt = St.BlocklistDerived.find(VD);
                    if (BlIt != St.BlocklistDerived.end() && BlIt->second.OwnerBL && BlIt->second.Dangling) {
                        emitBlocklistDanglingOnce(DRE->getLocation(), VD->getName(), BlIt->second.OwnerBL->getName());
                    }
                }
            }
            return;
        }

        for (const Stmt *Child : S->children()) {
            self(self, Child, CurDepth, St, Evaluated);
        }
    };

    // 3. Monotone forward worklist iteration over clang::CFG
    unsigned NumBlocks = Cfg->getNumBlockIDs();
    std::vector<CFGDataflowState> InStates(NumBlocks);
    std::vector<CFGDataflowState> OutStates(NumBlocks);

    unsigned EntryID = Cfg->getEntry().getBlockID();
    InStates[EntryID].Initialized = true;
    for (const auto &[VD, Depth] : VarScopeDepth) {
        if (Depth == 0u) {
            InStates[EntryID].Linear[VD] = LinearValState::Live;
            InStates[EntryID].AliasRoots[VD].insert(VD);
            InStates[EntryID].AliasTargets[VD].insert({ VD, nullptr });
        }
    }

    std::deque<const CFGBlock *> Worklist;
    std::vector<uint8_t> InQueue(NumBlocks, 0u);
    Worklist.push_back(&Cfg->getEntry());
    InQueue[EntryID] = 1u;

    while (!Worklist.empty()) {
        const CFGBlock *B = Worklist.front();
        Worklist.pop_front();
        unsigned BID = B->getBlockID();
        InQueue[BID] = 0u;

        CFGDataflowState Cur = InStates[BID];
        if (!Cur.Initialized) continue;

        llvm::DenseSet<const Stmt *> EvaluatedInBlock;
        for (const CFGElement &Elem : *B) {
            if (auto CS = Elem.getAs<CFGStmt>()) {
                const Stmt *S = CS->getStmt();
                transferStmt(transferStmt, S, lookupScopeDepth(S), Cur, EvaluatedInBlock);
            }
        }

        OutStates[BID] = Cur;
        for (auto SuccIt = B->succ_begin(); SuccIt != B->succ_end(); ++SuccIt) {
            const CFGBlock *Succ = *SuccIt;
            if (!Succ) continue;
            unsigned SuccID = Succ->getBlockID();
            if (joinCFGState(InStates[SuccID], Cur) && !InQueue[SuccID]) {
                Worklist.push_back(Succ);
                InQueue[SuccID] = 1u;
            }
        }
    }
}

void VeriObjCVisitor::recordDspGraphForBody(const Decl *OwnerDecl, const Stmt *Body) {
    if (!OwnerDecl || !Body) return;
    const Decl *CanonOwner = OwnerDecl->getCanonicalDecl();

    auto walkDsp = [&](auto &self, const Stmt *S) -> void {
        if (!S) return;
        if (const auto *BO = dyn_cast<BinaryOperator>(S)) {
            BinaryOperator::Opcode Op = BO->getOpcode();
            if (Op == BO_Mul || Op == BO_MulAssign ||
                Op == BO_Div || Op == BO_DivAssign ||
                Op == BO_Rem || Op == BO_RemAssign) {
                Expr::EvalResult ConstRes;
                bool IsConstExpr = !BO->isValueDependent() && BO->EvaluateAsInt(ConstRes, *Context);
                if (!IsConstExpr) {
                    unsigned Line = Context->getSourceManager().getSpellingLineNumber(BO->getOperatorLoc());
                    DirectDspOps[CanonOwner].push_back({
                        BO->getOpcodeStr().str(),
                        Line,
                        BO->getOperatorLoc()
                    });
                }
            }
        } else if (const auto *CE = dyn_cast<CallExpr>(S)) {
            if (const FunctionDecl *CalleeFD = CE->getDirectCallee()) {
                bool IsAllowedHeaderInline =
                    (isInRuntimeHeader(CalleeFD->getLocation()) ||
                     Context->getSourceManager().isInSystemHeader(CalleeFD->getLocation())) &&
                    CalleeFD->hasBody();
                if (CalleeFD->getBuiltinID() == 0 &&
                    !IsAllowedHeaderInline &&
                    !hasVeriObjCAnnotation(CalleeFD, "objc_vconstexpr")) {
                    DspCallEdges[CanonOwner].push_back({
                        CalleeFD->getCanonicalDecl(),
                        CE->getExprLoc()
                    });
                }
            } else {
                unsigned Line = Context->getSourceManager().getSpellingLineNumber(CE->getExprLoc());
                std::string IndirectDesc = "indirect function/block call";
                if (const Expr *CalleeE = CE->getCallee()) {
                    if (const VarDecl *CalleeVD = extractVarDecl(CalleeE)) {
                        IndirectDesc = "indirect call via '" + CalleeVD->getNameAsString() + "'";
                    }
                }
                DirectDspOps[CanonOwner].push_back({
                    IndirectDesc,
                    Line,
                    CE->getExprLoc(),
                    /*IsOpaqueCall=*/true
                });
            }
        } else if (const auto *OME = dyn_cast<ObjCMessageExpr>(S)) {
            if (const ObjCMethodDecl *CalleeMD = OME->getMethodDecl()) {
                if (!isInRuntimeHeader(CalleeMD->getLocation()) &&
                    !Context->getSourceManager().isInSystemHeader(CalleeMD->getLocation())) {
                    DspCallEdges[CanonOwner].push_back({
                        CalleeMD->getCanonicalDecl(),
                        OME->getExprLoc()
                    });
                }
            }
        }
        for (const Stmt *Child : S->children()) {
            self(self, Child);
        }
    };
    walkDsp(walkDsp, Body);
}

void VeriObjCVisitor::registerHwKernelRoot(const Decl *KernelDecl, llvm::StringRef KernelName, SourceLocation Loc) {
    if (!KernelDecl) return;
    HwKernels.push_back({ KernelDecl->getCanonicalDecl(), KernelName.str(), Loc });
}

void VeriObjCVisitor::verifyAllHwKernelsZeroDsp() {
    auto isCalleeBodyMissing = [](const Decl *D) -> bool {
        if (const auto *FD = dyn_cast_or_null<FunctionDecl>(D)) {
            return FD->getDefinition() == nullptr;
        }
        if (const auto *MD = dyn_cast_or_null<ObjCMethodDecl>(D)) {
            if (MD->hasBody()) return false;
            if (const ObjCInterfaceDecl *ID = MD->getClassInterface()) {
                if (const ObjCImplementationDecl *Impl = ID->getImplementation()) {
                    if (const ObjCMethodDecl *ImplMD = Impl->getMethod(MD->getSelector(), MD->isInstanceMethod())) {
                        return !ImplMD->hasBody();
                    }
                }
            }
            return true;
        }
        return false;
    };

    for (const HwKernelRecord &Kernel : HwKernels) {
        // 1. Direct DSP arithmetic or direct indirect calls in the kernel itself
        if (auto DirectIt = DirectDspOps.find(Kernel.KernelDecl);
            DirectIt != DirectDspOps.end() && !DirectIt->second.empty()) {
            for (const DspOpSite &Site : DirectIt->second) {
                if (Site.IsOpaqueCall) {
                    VERIOBJC_REPORT_CHECK(
                        "VOBJC-HW-004",
                        Site.Loc,
                        "VeriObjC Violation: Hardware kernel '%0' contains %1 at line %2; closed-world 0-DSP verification requires statically visible callee bodies."
                    ) << Kernel.KernelName << Site.OpStr << Site.Line;
                } else {
                    VERIOBJC_REPORT_CHECK(
                        "VOBJC-HW-003",
                        Site.Loc,
                        "VeriObjC Violation: Hardware kernel '%0' contains runtime multiplication or division ('%1' at line %2); ternary datapaths must use 0 DSPs."
                    ) << Kernel.KernelName << Site.OpStr << Site.Line;
                }
            }
            continue;
        }

        // 2. Transitive call-graph BFS for DSP arithmetic, indirect calls, or bodyless callees
        struct QueueEntry {
            const Decl *Callee = nullptr;
            SourceLocation CallSiteLoc;
            SourceLocation RootCallLoc;
            std::string Chain;
            bool IsDirectEdge = false;
        };

        std::deque<QueueEntry> Queue;
        llvm::DenseSet<const Decl *> Visited;
        Visited.insert(Kernel.KernelDecl);

        if (auto EdgeIt = DspCallEdges.find(Kernel.KernelDecl); EdgeIt != DspCallEdges.end()) {
            for (const auto &[Callee, CallLoc] : EdgeIt->second) {
                if (Visited.insert(Callee).second) {
                    Queue.push_back({ Callee, CallLoc, CallLoc, getDeclDisplayName(Callee), /*IsDirectEdge=*/true });
                }
            }
        }

        while (!Queue.empty()) {
            QueueEntry Cur = std::move(Queue.front());
            Queue.pop_front();

            if (isCalleeBodyMissing(Cur.Callee)) {
                unsigned Line = Context->getSourceManager().getSpellingLineNumber(Cur.CallSiteLoc);
                if (Cur.IsDirectEdge) {
                    VERIOBJC_REPORT_CHECK(
                        "VOBJC-HW-004",
                        Cur.RootCallLoc,
                        "VeriObjC Violation: Hardware kernel '%0' calls bodyless external function '%1' at line %2; closed-world 0-DSP verification requires statically visible callee bodies."
                    ) << Kernel.KernelName << getDeclDisplayName(Cur.Callee) << Line;
                } else {
                    VERIOBJC_REPORT_CHECK(
                        "VOBJC-HW-004",
                        Cur.RootCallLoc,
                        "VeriObjC Violation: Hardware kernel '%0' transitively invokes bodyless external function '%1' at line %2 via '%3'; closed-world 0-DSP verification requires statically visible callee bodies."
                    ) << Kernel.KernelName << getDeclDisplayName(Cur.Callee) << Line << Cur.Chain;
                }
                break;
            }

            if (auto OpIt = DirectDspOps.find(Cur.Callee); OpIt != DirectDspOps.end() && !OpIt->second.empty()) {
                const DspOpSite &Site = OpIt->second.front();
                if (Site.IsOpaqueCall) {
                    VERIOBJC_REPORT_CHECK(
                        "VOBJC-HW-004",
                        Cur.RootCallLoc,
                        "VeriObjC Violation: Hardware kernel '%0' transitively invokes %1 in '%2' at line %3 via '%4'; closed-world 0-DSP verification requires statically visible callee bodies."
                    ) << Kernel.KernelName << Site.OpStr << getDeclDisplayName(Cur.Callee) << Site.Line << Cur.Chain;
                } else {
                    VERIOBJC_REPORT_CHECK(
                        "VOBJC-HW-003",
                        Cur.RootCallLoc,
                        "VeriObjC Violation: Hardware kernel '%0' transitively invokes DSP arithmetic ('%1' in '%2' at line %3 via '%4'); ternary datapaths must use 0 DSPs."
                    ) << Kernel.KernelName << Site.OpStr << getDeclDisplayName(Cur.Callee) << Site.Line << Cur.Chain;
                }
                break;
            }

            if (auto NextIt = DspCallEdges.find(Cur.Callee); NextIt != DspCallEdges.end()) {
                for (const auto &[NextCallee, NextCallLoc] : NextIt->second) {
                    if (Visited.insert(NextCallee).second) {
                        Queue.push_back({
                            NextCallee,
                            NextCallLoc,
                            Cur.RootCallLoc,
                            Cur.Chain + " -> " + getDeclDisplayName(NextCallee),
                            /*IsDirectEdge=*/false
                        });
                    }
                }
            }
        }
    }
}

void VeriObjCVisitor::collectErrorReturnGraph(const Stmt *S, const FunctionDecl *CallerFD) {
    if (!S || !CallerFD) return;
    if (const auto *CE = dyn_cast<CallExpr>(S)) {
        if (const FunctionDecl *CalleeFD = CE->getDirectCallee()) {
            if (CalleeFD->getName() == "__veriobjc_return_err_from" && CE->getNumArgs() >= 2) {
                if (const auto *SL = dyn_cast<StringLiteral>(CE->getArg(1)->IgnoreParenImpCasts())) {
                    DirectRaisesFrom[CallerFD].push_back({SL->getString().str(), CE->getExprLoc()});
                }
            } else {
                CallEdges[CalleeFD->getCanonicalDecl()].push_back({CallerFD->getCanonicalDecl(), CE->getExprLoc()});
            }
        }
    }
    for (const Stmt *Child : S->children()) {
        collectErrorReturnGraph(Child, CallerFD);
    }
}

void VeriObjCVisitor::verifyMultiFrameErrorReturns() {
    for (const auto &[OriginFD, Reqs] : DirectRaisesFrom) {
        for (const ErrFromReq &Req : Reqs) {
            llvm::SmallVector<std::pair<const FunctionDecl *, SourceLocation>, 8> Worklist = {{OriginFD, Req.Loc}};
            llvm::DenseSet<const FunctionDecl *> Visited;

            while (!Worklist.empty()) {
                auto [CurFD, ReportLoc] = Worklist.pop_back_val();
                if (!Visited.insert(CurFD).second || CurFD->getName() == Req.TargetFrame) continue;

                auto EdgeIt = CallEdges.find(CurFD);
                if (EdgeIt == CallEdges.end() || EdgeIt->second.empty()) {
                    VERIOBJC_REPORT_CHECK(
                        "VOBJC-MEM-025",
                        ReportLoc,
                        "VeriObjC Violation: Uncaught multi-frame error return 'from %0' in function '%1' outside active '%0' frame."
                    ) << Req.TargetFrame << CurFD->getName();
                } else {
                    for (const auto &Edge : EdgeIt->second) Worklist.push_back(Edge);
                }
            }
        }
    }
}

} // namespace veriobjc
