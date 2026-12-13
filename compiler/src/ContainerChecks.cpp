#include "veriobjc/VeriObjCVisitor.h"

#include <clang/Analysis/CFG.h>
#include <algorithm>
#include <cstring>
#include <deque>
#include <functional>
#include <map>
#include <set>

using namespace clang;

namespace veriobjc {

bool VeriObjCVisitor::extractVVectorCapacityFromRecord(const RecordDecl *RD, uint32_t &OutCap) const {
    if (!RD) return false;
    if (extractAnnotatedCapacity(RD, "objc_vvector:", OutCap)) {
        return true;
    }
    if (!hasVeriObjCAnnotation(RD, "veriobjc_vvector")) {
        return false;
    }
    for (const FieldDecl *FD : RD->fields()) {
        if (FD->getName() != "buf") continue;
        if (const ConstantArrayType *CAT = Context->getAsConstantArrayType(FD->getType())) {
            OutCap = static_cast<uint32_t>(CAT->getSize().getZExtValue());
            return true;
        }
    }
    return false;
}

bool VeriObjCVisitor::extractVBlocklistBounds(const RecordDecl *RD, uint32_t &OutBlockCap, uint32_t &OutMaxBlocks) {
    if (!RD) return false;
    for (const auto *A : RD->specific_attrs<AnnotateAttr>()) {
        llvm::StringRef Ann = A->getAnnotation();
        if (!Ann.starts_with("objc_vblocklist:")) continue;
        llvm::StringRef Payload = Ann.drop_front(std::strlen("objc_vblocklist:"));
        auto [BlkStr, MaxStr] = Payload.split(':');
        unsigned Blk = 0, MaxB = 0;
        if (!BlkStr.empty() && !MaxStr.empty() &&
            !BlkStr.getAsInteger(10, Blk) && !MaxStr.getAsInteger(10, MaxB)) {
            OutBlockCap = Blk;
            OutMaxBlocks = MaxB;
            return true;
        }
    }
    return false;
}

const FieldDecl *VeriObjCVisitor::findNonFlatField(QualType T) const {
    if (T.isNull()) return nullptr;
    while (const auto *AT = Context->getAsArrayType(T)) T = AT->getElementType();

    const auto *RT = T->getAs<RecordType>();
    const RecordDecl *RD = RT ? RT->getDecl()->getDefinition() : nullptr;
    if (!RD) return nullptr;

    for (const FieldDecl *FD : RD->fields()) {
        QualType FT = FD->getType();
        while (const auto *FAT = Context->getAsArrayType(FT)) FT = FAT->getElementType();
        if (FT->isPointerType() || FT->isObjCObjectPointerType() ||
            FT->isBlockPointerType() || FT->isReferenceType()) {
            return FD;
        }
        if (const FieldDecl *NestedBad = findNonFlatField(FT)) return NestedBad;
    }
    return nullptr;
}

void VeriObjCVisitor::checkFlatPayloadType(QualType T, llvm::StringRef TypeName, SourceLocation Loc) {
    if (const FieldDecl *BadFD = findNonFlatField(T)) {
        VERIOBJC_REPORT_CHECK(
            "VOBJC-MEM-003",
            Loc,
            "VeriObjC Violation: Non-flat channel payload type '%0' contains pointer or reference field '%1'. Cross-core channels require flat values."
        ) << TypeName << BadFD->getName();
    }
}

const VarDecl *VeriObjCVisitor::extractVResultIsOkVar(const Expr *Cond) {
    if (!Cond) return nullptr;
    Cond = Cond->IgnoreParenImpCasts();
    if (const auto *CE = dyn_cast<CallExpr>(Cond)) {
        if (const FunctionDecl *Callee = CE->getDirectCallee();
            Callee && Callee->getName() == "__vresult_check_ok" && CE->getNumArgs() == 1) {
            Cond = CE->getArg(0)->IgnoreParenImpCasts();
        }
    }
    if (const auto *ME = dyn_cast<MemberExpr>(Cond)) {
        if (ME->getMemberDecl()->getName() == "is_ok") {
            return extractVarDecl(ME->getBase());
        }
    }
    return nullptr;
}

namespace {

struct VResultDomState {
    bool Initialized = false;
    std::set<const VarDecl *> ProvenOk;
};

bool joinVResultDomState(VResultDomState &Dst, const VResultDomState &Src) {
    if (!Src.Initialized) return false;
    if (!Dst.Initialized) {
        Dst = Src;
        return true;
    }
    bool Changed = false;
    for (auto It = Dst.ProvenOk.begin(); It != Dst.ProvenOk.end();) {
        if (Src.ProvenOk.count(*It) == 0u) {
            It = Dst.ProvenOk.erase(It);
            Changed = true;
        } else {
            ++It;
        }
    }
    return Changed;
}

} // namespace

void VeriObjCVisitor::verifyVResultDominanceCFG(Stmt *Body, DeclContext *DC) {
    if (!Body || !DC) return;
    auto *OwnerDecl = dyn_cast<Decl>(DC);
    if (!OwnerDecl) return;

    CFG::BuildOptions CfgBuildOpts;
    std::unique_ptr<CFG> Cfg = CFG::buildCFG(OwnerDecl, Body, Context, CfgBuildOpts);
    if (!Cfg) return;

    std::function<const VarDecl *(const Expr *, bool &)> extractCondPolarity =
        [&](const Expr *Cond, bool &OutProvesOkWhenTrue) -> const VarDecl * {
            if (!Cond) return nullptr;
            Cond = Cond->IgnoreParenImpCasts();
            if (const VarDecl *DirectVD = extractVResultIsOkVar(Cond)) {
                OutProvesOkWhenTrue = true;
                return DirectVD;
            }
            if (const auto *UO = dyn_cast<UnaryOperator>(Cond); UO && UO->getOpcode() == UO_LNot) {
                bool SubPol = true;
                if (const VarDecl *SubVD = extractCondPolarity(UO->getSubExpr(), SubPol)) {
                    OutProvesOkWhenTrue = !SubPol;
                    return SubVD;
                }
                return nullptr;
            }
            if (const auto *BO = dyn_cast<BinaryOperator>(Cond);
                BO && (BO->getOpcode() == BO_EQ || BO->getOpcode() == BO_NE)) {
                auto trySide = [&](const Expr *ProbeSide, const Expr *ConstSide) -> const VarDecl * {
                    if (!ProbeSide || !ConstSide || ConstSide->isValueDependent()) return nullptr;
                    Expr::EvalResult EvalRes;
                    if (!ConstSide->EvaluateAsInt(EvalRes, *Context)) return nullptr;
                    bool SubPol = true;
                    const VarDecl *SubVD = extractCondPolarity(ProbeSide, SubPol);
                    if (!SubVD) return nullptr;
                    bool ConstNonZero = (EvalRes.Val.getInt() != 0);
                    bool KeepPol = (BO->getOpcode() == BO_EQ) ? ConstNonZero : !ConstNonZero;
                    OutProvesOkWhenTrue = KeepPol ? SubPol : !SubPol;
                    return SubVD;
                };
                if (const VarDecl *L = trySide(BO->getLHS(), BO->getRHS())) return L;
                if (const VarDecl *R = trySide(BO->getRHS(), BO->getLHS())) return R;
            }
            return nullptr;
        };

    llvm::DenseSet<unsigned> EmittedVResultDiags;

    auto transferVResultStmt = [&](auto &self,
                                   const Stmt *S,
                                   bool IsTopCfgElem,
                                   VResultDomState &St,
                                   llvm::DenseSet<const Stmt *> &Visited) -> void {
        if (!S) return;
        if (!IsTopCfgElem) {
            if (isa<AbstractConditionalOperator>(S) ||
                isa<IfStmt>(S) || isa<WhileStmt>(S) || isa<ForStmt>(S) ||
                isa<DoStmt>(S) || isa<SwitchStmt>(S) || isa<CompoundStmt>(S)) {
                return;
            }
            if (const auto *BO = dyn_cast<BinaryOperator>(S);
                BO && (BO->getOpcode() == BO_LAnd || BO->getOpcode() == BO_LOr)) {
                return;
            }
        }
        if (!Visited.insert(S).second) return;

        if (const auto *DS = dyn_cast<DeclStmt>(S)) {
            for (const Decl *D : DS->decls()) {
                if (const auto *VD = dyn_cast<VarDecl>(D)) {
                    if (const Expr *Init = VD->getInit()) {
                        self(self, Init, /*IsTopCfgElem=*/false, St, Visited);
                    }
                    St.ProvenOk.erase(VD);
                }
            }
            return;
        }

        if (const auto *BO = dyn_cast<BinaryOperator>(S)) {
            if (BO->getOpcode() == BO_LAnd || BO->getOpcode() == BO_LOr) {
                return;
            }
            if (BO->isAssignmentOp()) {
                self(self, BO->getRHS(), /*IsTopCfgElem=*/false, St, Visited);
                self(self, BO->getLHS(), /*IsTopCfgElem=*/false, St, Visited);
                if (const VarDecl *LHS = extractVarDecl(BO->getLHS())) {
                    St.ProvenOk.erase(LHS);
                }
                return;
            }
        }

        if (isa<AbstractConditionalOperator>(S) ||
            isa<IfStmt>(S) || isa<WhileStmt>(S) || isa<ForStmt>(S) ||
            isa<DoStmt>(S) || isa<SwitchStmt>(S) || isa<CompoundStmt>(S)) {
            return;
        }

        if (const auto *UO = dyn_cast<UnaryOperator>(S); UO && UO->getOpcode() == UO_AddrOf) {
            self(self, UO->getSubExpr(), /*IsTopCfgElem=*/false, St, Visited);
            if (const VarDecl *SubVD = extractVarDecl(UO->getSubExpr())) {
                St.ProvenOk.erase(SubVD);
            }
            return;
        }

        if (const auto *ME = dyn_cast<MemberExpr>(S)) {
            self(self, ME->getBase(), /*IsTopCfgElem=*/false, St, Visited);
            if (ME->getMemberDecl()->getName() == "value") {
                const auto *RT = ME->getBase()->IgnoreParenImpCasts()->getType()->getAs<RecordType>();
                const RecordDecl *RD = RT ? RT->getDecl()->getDefinition() : nullptr;
                if (RD && hasVeriObjCAnnotation(RD, "objc_vresult")) {
                    const VarDecl *BaseVD = extractVarDecl(ME->getBase());
                    if (!BaseVD || St.ProvenOk.count(BaseVD) == 0u) {
                        unsigned RawLoc = ME->getMemberLoc().getRawEncoding();
                        if (EmittedVResultDiags.insert(RawLoc).second) {
                            VERIOBJC_REPORT_CHECK(
                                "VOBJC-MEM-014",
                                ME->getMemberLoc(),
                                "VeriObjC Violation: Unchecked vresult access on '%0': '.value' may only be accessed after proving '.is_ok' in an enclosing branch."
                            ) << (BaseVD ? BaseVD->getName() : "vresult");
                        }
                    }
                }
            }
            return;
        }

        for (const Stmt *Child : S->children()) {
            self(self, Child, /*IsTopCfgElem=*/false, St, Visited);
        }
    };

    unsigned NumBlocks = Cfg->getNumBlockIDs();
    std::vector<VResultDomState> InStates(NumBlocks);
    unsigned EntryID = Cfg->getEntry().getBlockID();
    InStates[EntryID].Initialized = true;

    std::deque<const CFGBlock *> Worklist;
    std::vector<uint8_t> InQueue(NumBlocks, 0u);
    Worklist.push_back(&Cfg->getEntry());
    InQueue[EntryID] = 1u;

    while (!Worklist.empty()) {
        const CFGBlock *B = Worklist.front();
        Worklist.pop_front();
        unsigned BID = B->getBlockID();
        InQueue[BID] = 0u;

        VResultDomState Cur = InStates[BID];
        if (!Cur.Initialized) continue;

        llvm::DenseSet<const Stmt *> VisitedInBlock;
        for (const CFGElement &Elem : *B) {
            if (auto CS = Elem.getAs<CFGStmt>()) {
                const Stmt *S = CS->getStmt();
                transferVResultStmt(transferVResultStmt, S, /*IsTopCfgElem=*/true, Cur, VisitedInBlock);
            }
        }

        const VarDecl *CondVD = nullptr;
        bool ProvesOkWhenTrue = true;
        if (B->succ_size() == 2u) {
            CondVD = extractCondPolarity(B->getLastCondition(), ProvesOkWhenTrue);
        }

        unsigned SuccIdx = 0u;
        for (auto SuccIt = B->succ_begin(); SuccIt != B->succ_end(); ++SuccIt, ++SuccIdx) {
            const CFGBlock *Succ = *SuccIt;
            if (!Succ) continue;
            VResultDomState EdgeState = Cur;
            if (CondVD) {
                if (SuccIdx == 0u && ProvesOkWhenTrue) {
                    EdgeState.ProvenOk.insert(CondVD);
                } else if (SuccIdx == 1u && !ProvesOkWhenTrue) {
                    EdgeState.ProvenOk.insert(CondVD);
                }
            }
            unsigned SuccID = Succ->getBlockID();
            if (joinVResultDomState(InStates[SuccID], EdgeState) && !InQueue[SuccID]) {
                Worklist.push_back(Succ);
                InQueue[SuccID] = 1u;
            }
        }
    }
}

namespace {

using NonNullTarget = std::pair<const VarDecl *, const FieldDecl *>;

bool extractNonNullTarget(const Expr *E, NonNullTarget &Out) {
    if (!E) return false;
    E = E->IgnoreParenCasts();
    if (const auto *DRE = dyn_cast<DeclRefExpr>(E)) {
        if (const auto *VD = dyn_cast<VarDecl>(DRE->getDecl())) {
            Out = {VD, nullptr};
            return true;
        }
    }
    if (const auto *ME = dyn_cast<MemberExpr>(E)) {
        if (!ME->isArrow()) {
            if (const auto *FD = dyn_cast<FieldDecl>(ME->getMemberDecl())) {
                if (const auto *DRE = dyn_cast<DeclRefExpr>(ME->getBase()->IgnoreParenCasts())) {
                    if (const auto *VD = dyn_cast<VarDecl>(DRE->getDecl())) {
                        Out = {VD, FD};
                        return true;
                    }
                }
            }
        }
    }
    return false;
}

bool isSelfReceiverExpr(const Expr *E) {
    if (!E) return false;
    if (const auto *DRE = dyn_cast<DeclRefExpr>(E->IgnoreParenCasts())) {
        if (const auto *IPD = dyn_cast<ImplicitParamDecl>(DRE->getDecl())) {
            return IPD->getName() == "self";
        }
        if (const auto *VD = dyn_cast<VarDecl>(DRE->getDecl())) {
            return VD->getName() == "self";
        }
    }
    return false;
}

struct InitWiringState {
    bool Initialized = false;
    std::set<const ObjCIvarDecl *> WiredIvars;
    std::set<NonNullTarget> MaybeNullTargets;
};

bool joinInitWiringState(InitWiringState &Dst, const InitWiringState &Src) {
    if (!Src.Initialized) return false;
    if (!Dst.Initialized) {
        Dst = Src;
        return true;
    }
    bool Changed = false;
    for (auto It = Dst.WiredIvars.begin(); It != Dst.WiredIvars.end(); ) {
        if (Src.WiredIvars.count(*It) == 0u) {
            It = Dst.WiredIvars.erase(It);
            Changed = true;
        } else {
            ++It;
        }
    }
    for (const NonNullTarget &T : Src.MaybeNullTargets) {
        if (Dst.MaybeNullTargets.insert(T).second) {
            Changed = true;
        }
    }
    return Changed;
}

using AllocSlot = std::pair<const VarDecl *, const FieldDecl *>;

struct UnwiredAllocState {
    bool Initialized = false;
    std::set<AllocSlot> UnwiredSlots;
    std::map<const VarDecl *, std::set<AllocSlot>> PendingInitVars;
};

bool joinUnwiredAllocState(UnwiredAllocState &Dst, const UnwiredAllocState &Src) {
    if (!Src.Initialized) return false;
    if (!Dst.Initialized) {
        Dst = Src;
        return true;
    }
    bool Changed = false;
    for (const AllocSlot &S : Src.UnwiredSlots) {
        if (Dst.UnwiredSlots.insert(S).second) {
            Changed = true;
        }
    }
    for (auto It = Dst.PendingInitVars.begin(); It != Dst.PendingInitVars.end(); ) {
        auto SIt = Src.PendingInitVars.find(It->first);
        if (SIt == Src.PendingInitVars.end() || SIt->second != It->second) {
            It = Dst.PendingInitVars.erase(It);
            Changed = true;
        } else {
            ++It;
        }
    }
    return Changed;
}

} // namespace

void VeriObjCVisitor::collectRequiredCollaboratorIvars(
    const ObjCInterfaceDecl *RawID,
    llvm::SmallVectorImpl<const ObjCIvarDecl *> &OutIvars
) const {
    OutIvars.clear();
    if (!RawID) return;
    const SourceManager &SM = Context->getSourceManager();

    llvm::SmallVector<const ObjCInterfaceDecl *, 8> Chain;
    for (const ObjCInterfaceDecl *Cur = RawID; Cur; Cur = Cur->getSuperClass()) {
        const ObjCInterfaceDecl *Def = Cur->getDefinition() ? Cur->getDefinition() : Cur;
        Chain.push_back(Def);
    }
    std::reverse(Chain.begin(), Chain.end());

    llvm::DenseSet<const ObjCIvarDecl *> Seen;
    for (const ObjCInterfaceDecl *Cur : Chain) {
        if (!Cur || !Cur->hasDefinition()) continue;
        if (isInRuntimeHeader(Cur->getLocation()) || SM.isInSystemHeader(Cur->getLocation())) {
            continue;
        }
        for (const ObjCIvarDecl *Ivar : Cur->ivars()) {
            if (isRequiredCollaboratorIvar(Ivar) && Seen.insert(Ivar->getCanonicalDecl()).second) {
                OutIvars.push_back(Ivar);
            }
        }
    }
}

void VeriObjCVisitor::verifyCollaboratorInitMethodCFG(
    const ObjCInterfaceDecl *OwnerID,
    const ObjCMethodDecl *MD,
    llvm::ArrayRef<const ObjCIvarDecl *> ReqIvars
) {
    if (!OwnerID || !MD || !MD->hasBody() || ReqIvars.empty()) return;
    Stmt *Body = MD->getBody();
    const SourceManager &SM = Context->getSourceManager();
    llvm::StringRef Sign = MD->isInstanceMethod() ? "-" : "+";
    std::string MethodLabel = (Sign + "[" + OwnerID->getName() + " " + MD->getSelector().getAsString() + "]").str();

    llvm::DenseSet<const ObjCIvarDecl *> ReqSet;
    for (const ObjCIvarDecl *Iv : ReqIvars) {
        ReqSet.insert(Iv->getCanonicalDecl());
    }

    CFG::BuildOptions CfgBuildOpts;
    std::unique_ptr<CFG> Cfg = CFG::buildCFG(const_cast<ObjCMethodDecl *>(MD), Body, Context, CfgBuildOpts);
    if (!Cfg) return;

    auto isNullPtrConstOrCast = [&](const Expr *E) -> bool {
        if (!E) return false;
        if (E->isNullPointerConstant(*Context, Expr::NPC_ValueDependentIsNull) != Expr::NPCK_NotNull) {
            return true;
        }
        QualType ET = E->getType();
        const Expr *Inner = E->IgnoreParenCasts();
        if (Inner && !ET.isNull() && (ET->isPointerType() || ET->isObjCObjectPointerType()) &&
            Inner->isNullPointerConstant(*Context, Expr::NPC_ValueDependentIsNull) != Expr::NPCK_NotNull) {
            return true;
        }
        return false;
    };

    auto isNullishExpr = [&](const Expr *E, const InitWiringState &St) -> bool {
        if (!E) return true;
        if (isNullPtrConstOrCast(E)) {
            return true;
        }
        NonNullTarget Tgt;
        if (extractNonNullTarget(E, Tgt) && St.MaybeNullTargets.count(Tgt) > 0u) {
            return true;
        }
        return false;
    };

    auto isVResultErrorReturnExpr = [&](const Expr *E) -> bool {
        if (!E) return false;
        const Expr *Cur = E->IgnoreParenCasts();
        if (const auto *CLE = dyn_cast<CompoundLiteralExpr>(Cur)) {
            Cur = CLE->getInitializer()->IgnoreParenCasts();
        }
        if (const auto *ILE = dyn_cast<InitListExpr>(Cur)) {
            QualType ET = E->getType();
            if (ET.isNull()) return false;
            const auto *RT = ET->getAs<RecordType>();
            const RecordDecl *RD = RT ? RT->getDecl()->getDefinition() : nullptr;
            if (!RD || !hasVeriObjCAnnotation(RD, "objc_vresult")) return false;
            unsigned Idx = 0u;
            for (const FieldDecl *FD : RD->fields()) {
                if (FD->getName() == "is_ok" && Idx < ILE->getNumInits()) {
                    const Expr *FieldInit = ILE->getInit(Idx);
                    if (FieldInit && !FieldInit->isValueDependent()) {
                        Expr::EvalResult Eval;
                        if (FieldInit->EvaluateAsInt(Eval, *Context)) {
                            return Eval.Val.getInt() == 0;
                        }
                    }
                }
                ++Idx;
            }
        }
        return false;
    };

    QualType RetTy = MD->getReturnType();
    if (RetTy.isNull()) return;
    bool IsVResultRet = false;
    if (const auto *RT = RetTy->getAs<RecordType>()) {
        if (const RecordDecl *RD = RT->getDecl()->getDefinition()) {
            IsVResultRet = hasVeriObjCAnnotation(RD, "objc_vresult");
        }
    }

    auto isErrorReturnStmt = [&](const ReturnStmt *RS, const InitWiringState &St) -> bool {
        const Expr *RetE = RS ? RS->getRetValue() : nullptr;
        if (RetTy->isVoidType()) {
            return false;
        }
        if (!RetE) return false;
        if (RetTy->isBooleanType()) {
            if (!RetE->isValueDependent()) {
                Expr::EvalResult Eval;
                if (RetE->EvaluateAsInt(Eval, *Context)) {
                    return Eval.Val.getInt() == 0;
                }
            }
            return false;
        }
        if (IsVResultRet) {
            return isVResultErrorReturnExpr(RetE);
        }
        if (RetTy->isPointerType() || RetTy->isObjCObjectPointerType()) {
            return isNullishExpr(RetE, St);
        }
        return false;
    };

    std::function<bool(const Expr *, NonNullTarget &, bool &)> extractPtrNonNullPolarity =
        [&](const Expr *Cond, NonNullTarget &OutTarget, bool &OutNonNullWhenTrue) -> bool {
            if (!Cond) return false;
            Cond = Cond->IgnoreParenImpCasts();
            QualType CT = Cond->getType();
            if (!CT.isNull() && (CT->isPointerType() || CT->isObjCObjectPointerType())) {
                if (extractNonNullTarget(Cond, OutTarget)) {
                    OutNonNullWhenTrue = true;
                    return true;
                }
            }
            if (const auto *UO = dyn_cast<UnaryOperator>(Cond); UO && UO->getOpcode() == UO_LNot) {
                bool SubPol = true;
                if (extractPtrNonNullPolarity(UO->getSubExpr(), OutTarget, SubPol)) {
                    OutNonNullWhenTrue = !SubPol;
                    return true;
                }
                return false;
            }
            if (const auto *BO = dyn_cast<BinaryOperator>(Cond);
                BO && (BO->getOpcode() == BO_EQ || BO->getOpcode() == BO_NE)) {
                const Expr *L = BO->getLHS();
                const Expr *R = BO->getRHS();
                bool LNull = isNullPtrConstOrCast(L);
                bool RNull = isNullPtrConstOrCast(R);
                if (RNull && extractNonNullTarget(L, OutTarget)) {
                    OutNonNullWhenTrue = (BO->getOpcode() == BO_NE);
                    return true;
                }
                if (LNull && extractNonNullTarget(R, OutTarget)) {
                    OutNonNullWhenTrue = (BO->getOpcode() == BO_NE);
                    return true;
                }
            }
            return false;
        };

    llvm::DenseSet<unsigned> ReportedLocs;
    llvm::DenseSet<const ObjCIvarDecl *> OpaqueIvarsReported;

    auto transferInitStmt = [&](auto &self,
                                const Stmt *S,
                                bool IsTopCfgElem,
                                InitWiringState &St,
                                llvm::DenseSet<const Stmt *> &Visited) -> void {
        if (!S) return;
        if (!IsTopCfgElem) {
            if (isa<AbstractConditionalOperator>(S) ||
                isa<IfStmt>(S) || isa<WhileStmt>(S) || isa<ForStmt>(S) ||
                isa<DoStmt>(S) || isa<SwitchStmt>(S) || isa<CompoundStmt>(S)) {
                return;
            }
            if (const auto *BO = dyn_cast<BinaryOperator>(S);
                BO && (BO->getOpcode() == BO_LAnd || BO->getOpcode() == BO_LOr)) {
                return;
            }
        }
        if (!Visited.insert(S).second) return;

        if (const auto *DS = dyn_cast<DeclStmt>(S)) {
            for (const Decl *D : DS->decls()) {
                if (const auto *VD = dyn_cast<VarDecl>(D)) {
                    if (const Expr *Init = VD->getInit()) {
                        self(self, Init, /*IsTopCfgElem=*/false, St, Visited);
                        QualType VT = VD->getType();
                        if (!VT.isNull() && (VT->isPointerType() || VT->isObjCObjectPointerType()) &&
                            isNullishExpr(Init, St)) {
                            St.MaybeNullTargets.insert({VD, nullptr});
                        } else {
                            St.MaybeNullTargets.erase({VD, nullptr});
                        }
                    }
                }
            }
            return;
        }

        if (const auto *UO = dyn_cast<UnaryOperator>(S); UO && UO->getOpcode() == UO_AddrOf) {
            if (const auto *IVR = dyn_cast<ObjCIvarRefExpr>(UO->getSubExpr()->IgnoreParenCasts())) {
                const ObjCIvarDecl *CanonIv = IVR->getDecl()->getCanonicalDecl();
                if (isSelfReceiverExpr(IVR->getBase()) && ReqSet.contains(CanonIv)) {
                    St.WiredIvars.erase(CanonIv);
                    OpaqueIvarsReported.insert(CanonIv);
                    SourceLocation Loc = SM.getFileLoc(UO->getOperatorLoc());
                    if (ReportedLocs.insert(Loc.getRawEncoding()).second) {
                        unsigned Line = SM.getSpellingLineNumber(Loc);
                        unsigned Col  = SM.getSpellingColumnNumber(Loc);
                        VERIOBJC_REPORT_CHECK(
                            "VOBJC-MEM-036",
                            Loc,
                            "VeriObjC Violation: Collaborator wiring invariant violated: unanalyzed indirect address-of '&self->%0' in '%1' at %2:%3 fails closed (surfaced in '--opaque-report'); assign 'self->%0 = ...' directly."
                        ) << IVR->getDecl()->getName() << MethodLabel << Line << Col;
                    }
                    return;
                }
            }
        }

        if (const auto *BO = dyn_cast<BinaryOperator>(S)) {
            if (BO->getOpcode() == BO_LAnd || BO->getOpcode() == BO_LOr) {
                return;
            }
            if (BO->getOpcode() == BO_Assign) {
                self(self, BO->getRHS(), /*IsTopCfgElem=*/false, St, Visited);
                if (const auto *IVR = dyn_cast<ObjCIvarRefExpr>(BO->getLHS()->IgnoreParenCasts())) {
                    const ObjCIvarDecl *CanonIv = IVR->getDecl()->getCanonicalDecl();
                    if (isSelfReceiverExpr(IVR->getBase()) && ReqSet.contains(CanonIv)) {
                        if (isNullishExpr(BO->getRHS(), St)) {
                            St.WiredIvars.erase(CanonIv);
                        } else {
                            St.WiredIvars.insert(CanonIv);
                        }
                        return;
                    }
                }
                NonNullTarget LhsTgt;
                if (extractNonNullTarget(BO->getLHS(), LhsTgt)) {
                    if (isNullishExpr(BO->getRHS(), St)) {
                        St.MaybeNullTargets.insert(LhsTgt);
                    } else {
                        St.MaybeNullTargets.erase(LhsTgt);
                    }
                }
                return;
            }
        }

        if (const auto *RS = dyn_cast<ReturnStmt>(S)) {
            if (const Expr *RetE = RS->getRetValue()) {
                self(self, RetE, /*IsTopCfgElem=*/false, St, Visited);
            }
            if (!isErrorReturnStmt(RS, St)) {
                SourceLocation Loc = SM.getFileLoc(RS->getReturnLoc());
                if (ReportedLocs.insert(Loc.getRawEncoding()).second) {
                    unsigned Line = SM.getSpellingLineNumber(Loc);
                    unsigned Col  = SM.getSpellingColumnNumber(Loc);
                    for (const ObjCIvarDecl *Req : ReqIvars) {
                        const ObjCIvarDecl *CanonReq = Req->getCanonicalDecl();
                        if (St.WiredIvars.count(CanonReq) == 0u && !OpaqueIvarsReported.contains(CanonReq)) {
                            VERIOBJC_REPORT_CHECK(
                                "VOBJC-MEM-036",
                                Loc,
                                "VeriObjC Violation: Collaborator wiring invariant violated: '%0' can return success at %1:%2 while leaving non-nullable @private collaborator ivar 'self->%3' unassigned or NULL."
                            ) << MethodLabel << Line << Col << Req->getName();
                        }
                    }
                }
            }
            return;
        }

        if (isa<AbstractConditionalOperator>(S) ||
            isa<IfStmt>(S) || isa<WhileStmt>(S) || isa<ForStmt>(S) ||
            isa<DoStmt>(S) || isa<SwitchStmt>(S) || isa<CompoundStmt>(S)) {
            return;
        }

        for (const Stmt *Child : S->children()) {
            self(self, Child, /*IsTopCfgElem=*/false, St, Visited);
        }
    };

    unsigned NumBlocks = Cfg->getNumBlockIDs();
    std::vector<InitWiringState> InStates(NumBlocks);
    unsigned EntryID = Cfg->getEntry().getBlockID();
    InStates[EntryID].Initialized = true;

    std::deque<const CFGBlock *> Worklist;
    std::vector<uint8_t> InQueue(NumBlocks, 0u);
    Worklist.push_back(&Cfg->getEntry());
    InQueue[EntryID] = 1u;

    while (!Worklist.empty()) {
        const CFGBlock *B = Worklist.front();
        Worklist.pop_front();
        unsigned BID = B->getBlockID();
        InQueue[BID] = 0u;

        InitWiringState Cur = InStates[BID];
        if (!Cur.Initialized) continue;

        llvm::DenseSet<const Stmt *> VisitedInBlock;
        for (const CFGElement &Elem : *B) {
            if (auto CS = Elem.getAs<CFGStmt>()) {
                transferInitStmt(transferInitStmt, CS->getStmt(), /*IsTopCfgElem=*/true, Cur, VisitedInBlock);
            }
        }

        NonNullTarget CondTarget{nullptr, nullptr};
        bool HasCondTarget = false;
        bool NonNullWhenTrue = true;
        if (B->succ_size() == 2u) {
            HasCondTarget = extractPtrNonNullPolarity(B->getLastCondition(), CondTarget, NonNullWhenTrue);
        }

        unsigned SuccIdx = 0u;
        for (auto SuccIt = B->succ_begin(); SuccIt != B->succ_end(); ++SuccIt, ++SuccIdx) {
            const CFGBlock *Succ = *SuccIt;
            if (!Succ) continue;
            InitWiringState EdgeState = Cur;
            if (HasCondTarget) {
                bool EdgeProvesNonNull = (SuccIdx == 0u) ? NonNullWhenTrue : !NonNullWhenTrue;
                if (EdgeProvesNonNull) {
                    EdgeState.MaybeNullTargets.erase(CondTarget);
                } else {
                    EdgeState.MaybeNullTargets.insert(CondTarget);
                }
            }
            unsigned SuccID = Succ->getBlockID();
            if (joinInitWiringState(InStates[SuccID], EdgeState) && !InQueue[SuccID]) {
                Worklist.push_back(Succ);
                InQueue[SuccID] = 1u;
            }
        }
    }

    // For void initializers, also verify implicit fallthrough reaching CFG Exit block
    if (RetTy->isVoidType()) {
        unsigned ExitID = Cfg->getExit().getBlockID();
        const InitWiringState &ExitSt = InStates[ExitID];
        if (ExitSt.Initialized) {
            SourceLocation Loc = SM.getFileLoc(MD->getLocation());
            unsigned Line = SM.getSpellingLineNumber(Loc);
            unsigned Col  = SM.getSpellingColumnNumber(Loc);
            for (const ObjCIvarDecl *Req : ReqIvars) {
                const ObjCIvarDecl *CanonReq = Req->getCanonicalDecl();
                if (ExitSt.WiredIvars.count(CanonReq) == 0u && !OpaqueIvarsReported.contains(CanonReq)) {
                    VERIOBJC_REPORT_CHECK(
                        "VOBJC-MEM-036",
                        Loc,
                        "VeriObjC Violation: Collaborator wiring invariant violated: void initializer '%0' at %1:%2 can exit normally while leaving non-nullable @private collaborator ivar 'self->%3' unassigned or NULL."
                    ) << MethodLabel << Line << Col << Req->getName();
                }
            }
        }
    }
}

void VeriObjCVisitor::verifyAllCollaboratorClassImplementations() {
    const SourceManager &SM = Context->getSourceManager();

    for (const ObjCInterfaceDecl *RawID : KnownInterfaces) {
        const ObjCInterfaceDecl *ID = RawID->getDefinition() ? RawID->getDefinition() : RawID;
        if (!ID || isInRuntimeHeader(ID->getLocation()) || SM.isInSystemHeader(ID->getLocation())) {
            continue;
        }
        if (isAbstractSealedClass(ID)) continue;

        const ObjCImplementationDecl *ImplD = KnownImplementations.lookup(ID->getCanonicalDecl());
        if (!ImplD || isInRuntimeHeader(ImplD->getLocation())) continue;

        llvm::SmallVector<const ObjCIvarDecl *, 8> ReqIvars;
        collectRequiredCollaboratorIvars(ID, ReqIvars);
        if (ReqIvars.empty()) continue;

        llvm::DenseSet<const ObjCIvarDecl *> ReqSet;
        for (const ObjCIvarDecl *Iv : ReqIvars) {
            ReqSet.insert(Iv->getCanonicalDecl());
        }

        auto bodyTouchesRequiredSelfIvar = [&](const Stmt *S) -> bool {
            std::function<bool(const Stmt *)> walk = [&](const Stmt *N) -> bool {
                if (!N) return false;
                if (const auto *BO = dyn_cast<BinaryOperator>(N); BO && BO->getOpcode() == BO_Assign) {
                    if (const auto *IVR = dyn_cast<ObjCIvarRefExpr>(BO->getLHS()->IgnoreParenCasts())) {
                        if (isSelfReceiverExpr(IVR->getBase()) && ReqSet.contains(IVR->getDecl()->getCanonicalDecl())) {
                            return true;
                        }
                    }
                } else if (const auto *UO = dyn_cast<UnaryOperator>(N); UO && UO->getOpcode() == UO_AddrOf) {
                    if (const auto *IVR = dyn_cast<ObjCIvarRefExpr>(UO->getSubExpr()->IgnoreParenCasts())) {
                        if (isSelfReceiverExpr(IVR->getBase()) && ReqSet.contains(IVR->getDecl()->getCanonicalDecl())) {
                            return true;
                        }
                    }
                }
                for (const Stmt *C : N->children()) {
                    if (walk(C)) return true;
                }
                return false;
            };
            return walk(S);
        };

        unsigned NumColdWiringInits = 0u;
        for (const ObjCMethodDecl *MD : ImplD->methods()) {
            if (!MD || !MD->hasBody()) continue;
            bool IsColdWiringInit =
                MD->isInstanceMethod() &&
                hasEffectiveCallableAnnotation(MD, "objc_cold") &&
                (isCollaboratorWiringInitSelector(MD->getSelector()) ||
                 bodyTouchesRequiredSelfIvar(MD->getBody()));

            if (IsColdWiringInit) {
                ++NumColdWiringInits;
                verifyCollaboratorInitMethodCFG(ID, MD, ReqIvars);
            } else {
                llvm::StringRef Sign = MD->isInstanceMethod() ? "-" : "+";
                std::string MethodLabel =
                    (Sign + "[" + ID->getName() + " " + MD->getSelector().getAsString() + "]").str();
                std::function<void(const Stmt *)> auditNonInitStmt = [&](const Stmt *N) {
                    if (!N) return;
                    if (const auto *UO = dyn_cast<UnaryOperator>(N); UO && UO->getOpcode() == UO_AddrOf) {
                        if (const auto *IVR = dyn_cast<ObjCIvarRefExpr>(UO->getSubExpr()->IgnoreParenCasts())) {
                            if (isSelfReceiverExpr(IVR->getBase()) &&
                                ReqSet.contains(IVR->getDecl()->getCanonicalDecl())) {
                                SourceLocation Loc = SM.getFileLoc(UO->getOperatorLoc());
                                unsigned Line = SM.getSpellingLineNumber(Loc);
                                unsigned Col  = SM.getSpellingColumnNumber(Loc);
                                VERIOBJC_REPORT_CHECK(
                                    "VOBJC-MEM-036",
                                    Loc,
                                    "VeriObjC Violation: Collaborator wiring invariant violated: unanalyzed indirect address-of '&self->%0' in non-initializer '%1' at %2:%3 fails closed (surfaced in '--opaque-report')."
                                ) << IVR->getDecl()->getName() << MethodLabel << Line << Col;
                                return;
                            }
                        }
                    }
                    if (const auto *BO = dyn_cast<BinaryOperator>(N); BO && BO->getOpcode() == BO_Assign) {
                        if (const auto *IVR = dyn_cast<ObjCIvarRefExpr>(BO->getLHS()->IgnoreParenCasts())) {
                            if (isSelfReceiverExpr(IVR->getBase()) &&
                                ReqSet.contains(IVR->getDecl()->getCanonicalDecl()) &&
                                (BO->getRHS()->isNullPointerConstant(*Context, Expr::NPC_ValueDependentIsNull) != Expr::NPCK_NotNull ||
                                 BO->getRHS()->IgnoreParenCasts()->isNullPointerConstant(*Context, Expr::NPC_ValueDependentIsNull) != Expr::NPCK_NotNull)) {
                                SourceLocation Loc = SM.getFileLoc(BO->getOperatorLoc());
                                unsigned Line = SM.getSpellingLineNumber(Loc);
                                unsigned Col  = SM.getSpellingColumnNumber(Loc);
                                VERIOBJC_REPORT_CHECK(
                                    "VOBJC-MEM-036",
                                    Loc,
                                    "VeriObjC Violation: Collaborator wiring invariant violated: non-initializer '%0' overwrites non-nullable @private collaborator ivar 'self->%1' with NULL at %2:%3."
                                ) << MethodLabel << IVR->getDecl()->getName() << Line << Col;
                                return;
                            }
                        }
                    }
                    for (const Stmt *C : N->children()) {
                        auditNonInitStmt(C);
                    }
                };
                auditNonInitStmt(MD->getBody());
            }
        }

        if (NumColdWiringInits == 0u) {
            SourceLocation Loc = SM.getFileLoc(ImplD->getLocation());
            unsigned Line = SM.getSpellingLineNumber(Loc);
            unsigned Col  = SM.getSpellingColumnNumber(Loc);
            VERIOBJC_REPORT_CHECK(
                "VOBJC-MEM-036",
                Loc,
                "VeriObjC Violation: Collaborator wiring invariant violated: '@implementation %0' at %1:%2 declares non-nullable @private collaborator ivar '%3' without any 'veriObjC(cold)' initializer method."
            ) << ID->getName() << Line << Col << ReqIvars.front()->getName();
        }
    }
}

void VeriObjCVisitor::verifyUnwiredAllocDominanceCFG(Stmt *Body, DeclContext *DC) {
    if (!Body || !DC) return;
    auto *OwnerDecl = dyn_cast<Decl>(DC);
    if (!OwnerDecl || OwnerDecl->isInvalidDecl() || isInRuntimeHeader(OwnerDecl->getLocation())) return;
    const SourceManager &SM = Context->getSourceManager();

    auto isNullPtrConstOrCast = [&](const Expr *E) -> bool {
        if (!E) return false;
        if (E->isNullPointerConstant(*Context, Expr::NPC_ValueDependentIsNull) != Expr::NPCK_NotNull) {
            return true;
        }
        QualType ET = E->getType();
        const Expr *Inner = E->IgnoreParenCasts();
        if (Inner && !ET.isNull() && (ET->isPointerType() || ET->isObjCObjectPointerType()) &&
            Inner->isNullPointerConstant(*Context, Expr::NPC_ValueDependentIsNull) != Expr::NPCK_NotNull) {
            return true;
        }
        return false;
    };

    auto classRequiresCollaboratorWiring = [&](const ObjCInterfaceDecl *ID) -> bool {
        if (!ID) return false;
        llvm::SmallVector<const ObjCIvarDecl *, 4> Req;
        collectRequiredCollaboratorIvars(ID, Req);
        return !Req.empty();
    };

    auto extractSealedAllocInterface = [&](const Expr *E) -> const ObjCInterfaceDecl * {
        if (!E) return nullptr;
        QualType ET = E->getType();
        if (ET.isNull()) return nullptr;
        const auto *OPT = ET->getAs<ObjCObjectPointerType>();
        const ObjCInterfaceDecl *ID = OPT ? OPT->getInterfaceDecl() : nullptr;
        if (!ID) return nullptr;
        const auto *CE = dyn_cast<CallExpr>(E->IgnoreParenCasts());
        const FunctionDecl *Callee = CE ? CE->getDirectCallee() : nullptr;
        if (!Callee || Callee->getName() != "veriobjc_sealed_alloc") return nullptr;
        return classRequiresCollaboratorWiring(ID) ? ID : nullptr;
    };

    auto isWiringInitSend = [&](const ObjCMessageExpr *OME) -> bool {
        if (!OME || !OME->isInstanceMessage()) return false;
        const ObjCInterfaceDecl *RecvCls = OME->getReceiverInterface();
        if (!RecvCls || !classRequiresCollaboratorWiring(RecvCls)) return false;
        const ObjCMethodDecl *DeclMD = findDeclaredMethodOnClassOrExtension(
            RecvCls, OME->getSelector(), /*IsInstance=*/true
        );
        if (!DeclMD) DeclMD = OME->getMethodDecl();
        if (!DeclMD) return false;
        return hasEffectiveCallableAnnotation(DeclMD, "objc_cold") &&
               isCollaboratorWiringInitSelector(OME->getSelector());
    };

    bool HasRelevantAlloc = false;
    llvm::DenseSet<unsigned> ReportedNullArgLocs;
    std::function<void(const Stmt *)> preScan = [&](const Stmt *N) {
        if (!N) return;
        if (const auto *E = dyn_cast<Expr>(N)) {
            if (extractSealedAllocInterface(E)) {
                HasRelevantAlloc = true;
            }
        }
        if (const auto *OME = dyn_cast<ObjCMessageExpr>(N); OME && isWiringInitSend(OME)) {
            const ObjCInterfaceDecl *RecvCls = OME->getReceiverInterface();
            const ObjCMethodDecl *InitMD = findDeclaredMethodOnClassOrExtension(
                RecvCls, OME->getSelector(), /*IsInstance=*/true
            );
            if (!InitMD) InitMD = OME->getMethodDecl();
            if (InitMD) {
                unsigned NumArgs = std::min<unsigned>(OME->getNumArgs(), InitMD->param_size());
                for (unsigned i = 0u; i < NumArgs; ++i) {
                    const ParmVarDecl *PVD = InitMD->parameters()[i];
                    QualType PT = PVD->getType();
                    if (PT.isNull() || !PT->isObjCObjectPointerType()) continue;
                    auto NK = PT->getNullability();
                    if (NK && *NK == NullabilityKind::Nullable) continue;
                    const Expr *ArgE = OME->getArg(i);
                    if (isNullPtrConstOrCast(ArgE)) {
                        SourceLocation Loc = SM.getFileLoc(ArgE->getExprLoc());
                        if (ReportedNullArgLocs.insert(Loc.getRawEncoding()).second) {
                            unsigned Line = SM.getSpellingLineNumber(Loc);
                            unsigned Col  = SM.getSpellingColumnNumber(Loc);
                            std::string InitLabel =
                                ("-[" + RecvCls->getName() + " " + OME->getSelector().getAsString() + "]").str();
                            VERIOBJC_REPORT_CHECK(
                                "VOBJC-MEM-036",
                                Loc,
                                "VeriObjC Violation: Collaborator wiring invariant violated: passing NULL argument to non-nullable collaborator parameter '%0' of '%1' at %2:%3 (mark parameter '_Nullable' if optional)."
                            ) << PVD->getName() << InitLabel << Line << Col;
                        }
                    }
                }
            }
        }
        for (const Stmt *C : N->children()) {
            preScan(C);
        }
    };
    preScan(Body);

    if (!HasRelevantAlloc) return;

    CFG::BuildOptions CfgBuildOpts;
    std::unique_ptr<CFG> Cfg = CFG::buildCFG(OwnerDecl, Body, Context, CfgBuildOpts);
    if (!Cfg) return;

    auto formatSlotName = [](const AllocSlot &S) -> std::string {
        if (!S.first) return "<alloc>";
        if (!S.second) return S.first->getNameAsString();
        return (S.first->getName() + "." + S.second->getName()).str();
    };

    auto getSlotClassName = [](const AllocSlot &S) -> std::string {
        QualType T = S.second ? S.second->getType() : (S.first ? S.first->getType() : QualType());
        if (!T.isNull()) {
            if (const auto *OPT = T->getAs<ObjCObjectPointerType>()) {
                if (const ObjCInterfaceDecl *ID = OPT->getInterfaceDecl()) {
                    return ID->getNameAsString();
                }
            }
        }
        return "<sealed-class>";
    };

    auto collectWiredSlotsFromInitCall = [&](const ObjCMessageExpr *OME,
                                             std::set<AllocSlot> &OutSlots) -> bool {
        if (!OME || !isWiringInitSend(OME)) return false;
        AllocSlot RecvSlot{nullptr, nullptr};
        if (!extractNonNullTarget(OME->getInstanceReceiver(), RecvSlot)) return false;
        OutSlots.insert(RecvSlot);
        if (RecvSlot.second != nullptr) {
            for (unsigned i = 0u; i < OME->getNumArgs(); ++i) {
                const Expr *Arg = OME->getArg(i)->IgnoreParenCasts();
                if (const auto *DRE = dyn_cast<DeclRefExpr>(Arg)) {
                    if (DRE->getDecl() == RecvSlot.first && !RecvSlot.first->getType().isNull()) {
                        if (const auto *RT = RecvSlot.first->getType()->getAs<RecordType>()) {
                            if (const RecordDecl *RD = RT->getDecl()->getDefinition()) {
                                for (const FieldDecl *FD : RD->fields()) {
                                    OutSlots.insert({RecvSlot.first, FD});
                                }
                            }
                        }
                    }
                }
            }
        }
        return true;
    };

    std::function<bool(const Expr *, const UnwiredAllocState &, std::set<AllocSlot> &, bool &)>
        extractInitSuccessPolarity = [&](const Expr *Cond,
                                         const UnwiredAllocState &St,
                                         std::set<AllocSlot> &OutWired,
                                         bool &OutSuccessWhenTrue) -> bool {
            if (!Cond) return false;
            Cond = Cond->IgnoreParenImpCasts();

            if (const auto *OME = dyn_cast<ObjCMessageExpr>(Cond)) {
                if (collectWiredSlotsFromInitCall(OME, OutWired)) {
                    OutSuccessWhenTrue = true;
                    return true;
                }
            }
            if (const VarDecl *VResVD = extractVResultIsOkVar(Cond)) {
                auto It = St.PendingInitVars.find(VResVD);
                if (It != St.PendingInitVars.end()) {
                    OutWired = It->second;
                    OutSuccessWhenTrue = true;
                    return true;
                }
            }
            if (const auto *DRE = dyn_cast<DeclRefExpr>(Cond)) {
                if (const auto *VD = dyn_cast<VarDecl>(DRE->getDecl())) {
                    auto It = St.PendingInitVars.find(VD);
                    if (It != St.PendingInitVars.end()) {
                        OutWired = It->second;
                        OutSuccessWhenTrue = true;
                        return true;
                    }
                }
            }
            if (const auto *UO = dyn_cast<UnaryOperator>(Cond); UO && UO->getOpcode() == UO_LNot) {
                bool SubPol = true;
                if (extractInitSuccessPolarity(UO->getSubExpr(), St, OutWired, SubPol)) {
                    OutSuccessWhenTrue = !SubPol;
                    return true;
                }
                return false;
            }
            if (const auto *BO = dyn_cast<BinaryOperator>(Cond);
                BO && (BO->getOpcode() == BO_EQ || BO->getOpcode() == BO_NE)) {
                auto trySide = [&](const Expr *ProbeSide, const Expr *ConstSide) -> bool {
                    if (!ProbeSide || !ConstSide || ConstSide->isValueDependent()) return false;
                    bool ConstZero = false;
                    if (isNullPtrConstOrCast(ConstSide)) {
                        ConstZero = true;
                    } else {
                        Expr::EvalResult Eval;
                        if (!ConstSide->EvaluateAsInt(Eval, *Context)) return false;
                        ConstZero = (Eval.Val.getInt() == 0);
                    }
                    bool SubPol = true;
                    if (!extractInitSuccessPolarity(ProbeSide, St, OutWired, SubPol)) return false;
                    bool KeepPol = (BO->getOpcode() == BO_EQ) ? !ConstZero : ConstZero;
                    OutSuccessWhenTrue = KeepPol ? SubPol : !SubPol;
                    return true;
                };
                if (trySide(BO->getLHS(), BO->getRHS())) return true;
                if (trySide(BO->getRHS(), BO->getLHS())) return true;
            }
            return false;
        };

    std::string CallerName;
    if (const auto *FD = dyn_cast<FunctionDecl>(OwnerDecl)) {
        CallerName = FD->getNameAsString();
    } else if (const auto *MD = dyn_cast<ObjCMethodDecl>(OwnerDecl)) {
        const ObjCInterfaceDecl *ID = MD->getClassInterface();
        CallerName = ((MD->isInstanceMethod() ? "-[" : "+[") +
                      (ID ? ID->getName() : llvm::StringRef("<cls>")) + " " +
                      MD->getSelector().getAsString() + "]").str();
    }

    llvm::DenseSet<unsigned> ReportedUnwiredLocs;

    auto recordVarOrStructAllocInit = [&](const VarDecl *VD, const Expr *Init, UnwiredAllocState &St) {
        if (!VD || !Init) return;
        const Expr *Clean = Init->IgnoreParenCasts();
        if (extractSealedAllocInterface(Init)) {
            St.UnwiredSlots.insert({VD, nullptr});
            return;
        }
        AllocSlot SrcSlot{nullptr, nullptr};
        if (extractNonNullTarget(Init, SrcSlot) && St.UnwiredSlots.count(SrcSlot) > 0u) {
            St.UnwiredSlots.insert({VD, nullptr});
            return;
        }
        if (const auto *OME = dyn_cast<ObjCMessageExpr>(Clean)) {
            std::set<AllocSlot> Wired;
            if (collectWiredSlotsFromInitCall(OME, Wired)) {
                St.PendingInitVars[VD] = std::move(Wired);
                return;
            }
        }
        if (const auto *CLE = dyn_cast<CompoundLiteralExpr>(Clean)) {
            Clean = CLE->getInitializer()->IgnoreParenCasts();
        }
        if (const auto *ILE = dyn_cast<InitListExpr>(Clean)) {
            QualType VT = VD->getType();
            if (!VT.isNull()) {
                if (const auto *RT = VT->getAs<RecordType>()) {
                    if (const RecordDecl *RD = RT->getDecl()->getDefinition()) {
                        unsigned Idx = 0u;
                        for (const FieldDecl *FD : RD->fields()) {
                            if (Idx < ILE->getNumInits() && extractSealedAllocInterface(ILE->getInit(Idx))) {
                                St.UnwiredSlots.insert({VD, FD});
                            }
                            ++Idx;
                        }
                    }
                }
            }
        }
    };

    auto transferUnwiredStmt = [&](auto &self,
                                   const Stmt *S,
                                   bool IsTopCfgElem,
                                   UnwiredAllocState &St,
                                   llvm::DenseSet<const Stmt *> &Visited) -> void {
        if (!S) return;
        if (!IsTopCfgElem) {
            if (isa<AbstractConditionalOperator>(S) ||
                isa<IfStmt>(S) || isa<WhileStmt>(S) || isa<ForStmt>(S) ||
                isa<DoStmt>(S) || isa<SwitchStmt>(S) || isa<CompoundStmt>(S)) {
                return;
            }
            if (const auto *BO = dyn_cast<BinaryOperator>(S);
                BO && (BO->getOpcode() == BO_LAnd || BO->getOpcode() == BO_LOr)) {
                return;
            }
        }
        if (!Visited.insert(S).second) return;

        if (const auto *DS = dyn_cast<DeclStmt>(S)) {
            for (const Decl *D : DS->decls()) {
                if (const auto *VD = dyn_cast<VarDecl>(D)) {
                    St.PendingInitVars.erase(VD);
                    if (const Expr *Init = VD->getInit()) {
                        self(self, Init, /*IsTopCfgElem=*/false, St, Visited);
                        recordVarOrStructAllocInit(VD, Init, St);
                    }
                }
            }
            return;
        }

        if (const auto *BO = dyn_cast<BinaryOperator>(S)) {
            if (BO->getOpcode() == BO_LAnd || BO->getOpcode() == BO_LOr) {
                return;
            }
            if (BO->getOpcode() == BO_Assign) {
                self(self, BO->getRHS(), /*IsTopCfgElem=*/false, St, Visited);
                AllocSlot LhsSlot{nullptr, nullptr};
                if (extractNonNullTarget(BO->getLHS(), LhsSlot) && !LhsSlot.first->hasGlobalStorage()) {
                    if (LhsSlot.second == nullptr) {
                        St.PendingInitVars.erase(LhsSlot.first);
                    }
                    if (extractSealedAllocInterface(BO->getRHS())) {
                        St.UnwiredSlots.insert(LhsSlot);
                    } else {
                        AllocSlot RhsSlot{nullptr, nullptr};
                        if (extractNonNullTarget(BO->getRHS(), RhsSlot) && St.UnwiredSlots.count(RhsSlot) > 0u) {
                            St.UnwiredSlots.insert(LhsSlot);
                        } else {
                            St.UnwiredSlots.erase(LhsSlot);
                            if (LhsSlot.second == nullptr) {
                                if (const auto *OME = dyn_cast<ObjCMessageExpr>(BO->getRHS()->IgnoreParenCasts())) {
                                    std::set<AllocSlot> Wired;
                                    if (collectWiredSlotsFromInitCall(OME, Wired)) {
                                        St.PendingInitVars[LhsSlot.first] = std::move(Wired);
                                    }
                                }
                            }
                        }
                    }
                    return;
                }
                AllocSlot RhsSlot{nullptr, nullptr};
                if (extractNonNullTarget(BO->getRHS(), RhsSlot) && St.UnwiredSlots.count(RhsSlot) > 0u) {
                    SourceLocation Loc = SM.getFileLoc(BO->getOperatorLoc());
                    if (ReportedUnwiredLocs.insert(Loc.getRawEncoding()).second) {
                        unsigned Line = SM.getSpellingLineNumber(Loc);
                        unsigned Col  = SM.getSpellingColumnNumber(Loc);
                        VERIOBJC_REPORT_CHECK(
                            "VOBJC-MEM-036",
                            Loc,
                            "VeriObjC Violation: Collaborator wiring invariant violated: storing unwired '%0' allocation '%1' at %2:%3 before its 'veriObjC(cold)' initializer succeeds."
                        ) << getSlotClassName(RhsSlot) << formatSlotName(RhsSlot) << Line << Col;
                    }
                }
                return;
            }
        }

        if (const auto *OME = dyn_cast<ObjCMessageExpr>(S)) {
            if (const Expr *Recv = OME->getInstanceReceiver()) {
                self(self, Recv, /*IsTopCfgElem=*/false, St, Visited);
            }
            for (unsigned i = 0u; i < OME->getNumArgs(); ++i) {
                self(self, OME->getArg(i), /*IsTopCfgElem=*/false, St, Visited);
            }

            std::set<AllocSlot> WiredByVoidOrBoot;
            bool IsInit = collectWiredSlotsFromInitCall(OME, WiredByVoidOrBoot);
            if (IsInit) {
                if (!OME->getType().isNull() && OME->getType()->isVoidType()) {
                    for (const AllocSlot &W : WiredByVoidOrBoot) {
                        St.UnwiredSlots.erase(W);
                    }
                }
            } else if (OME->isInstanceMessage()) {
                AllocSlot RecvSlot{nullptr, nullptr};
                if (extractNonNullTarget(OME->getInstanceReceiver(), RecvSlot) &&
                    St.UnwiredSlots.count(RecvSlot) > 0u) {
                    SourceLocation Loc = SM.getFileLoc(OME->getExprLoc());
                    if (ReportedUnwiredLocs.insert(Loc.getRawEncoding()).second) {
                        unsigned Line = SM.getSpellingLineNumber(Loc);
                        unsigned Col  = SM.getSpellingColumnNumber(Loc);
                        VERIOBJC_REPORT_CHECK(
                            "VOBJC-MEM-036",
                            Loc,
                            "VeriObjC Violation: Collaborator wiring invariant violated: message '-%0' sent to unwired '%1' allocation '%2' at %3:%4 before a dominating 'veriObjC(cold)' initializer check."
                        ) << OME->getSelector().getAsString() << getSlotClassName(RecvSlot)
                          << formatSlotName(RecvSlot) << Line << Col;
                    }
                }
            }

            for (unsigned i = 0u; i < OME->getNumArgs(); ++i) {
                AllocSlot ArgSlot{nullptr, nullptr};
                if (extractNonNullTarget(OME->getArg(i), ArgSlot) &&
                    St.UnwiredSlots.count(ArgSlot) > 0u &&
                    WiredByVoidOrBoot.count(ArgSlot) == 0u) {
                    SourceLocation Loc = SM.getFileLoc(OME->getArg(i)->getExprLoc());
                    if (ReportedUnwiredLocs.insert(Loc.getRawEncoding()).second) {
                        unsigned Line = SM.getSpellingLineNumber(Loc);
                        unsigned Col  = SM.getSpellingColumnNumber(Loc);
                        VERIOBJC_REPORT_CHECK(
                            "VOBJC-MEM-036",
                            Loc,
                            "VeriObjC Violation: Collaborator wiring invariant violated: passing unwired '%0' allocation '%1' as argument at %2:%3 before its 'veriObjC(cold)' initializer succeeds."
                        ) << getSlotClassName(ArgSlot) << formatSlotName(ArgSlot) << Line << Col;
                    }
                }
            }
            return;
        }

        if (const auto *CE = dyn_cast<CallExpr>(S)) {
            for (const Expr *Arg : CE->arguments()) {
                self(self, Arg, /*IsTopCfgElem=*/false, St, Visited);
                AllocSlot ArgSlot{nullptr, nullptr};
                if (extractNonNullTarget(Arg, ArgSlot) && St.UnwiredSlots.count(ArgSlot) > 0u) {
                    SourceLocation Loc = SM.getFileLoc(Arg->getExprLoc());
                    if (ReportedUnwiredLocs.insert(Loc.getRawEncoding()).second) {
                        unsigned Line = SM.getSpellingLineNumber(Loc);
                        unsigned Col  = SM.getSpellingColumnNumber(Loc);
                        VERIOBJC_REPORT_CHECK(
                            "VOBJC-MEM-036",
                            Loc,
                            "VeriObjC Violation: Collaborator wiring invariant violated: passing unwired '%0' allocation '%1' to function call at %2:%3 before its 'veriObjC(cold)' initializer succeeds."
                        ) << getSlotClassName(ArgSlot) << formatSlotName(ArgSlot) << Line << Col;
                    }
                }
            }
            return;
        }

        if (const auto *RS = dyn_cast<ReturnStmt>(S)) {
            if (const Expr *RetE = RS->getRetValue()) {
                self(self, RetE, /*IsTopCfgElem=*/false, St, Visited);
                AllocSlot RetSlot{nullptr, nullptr};
                bool ReturningRawUnwired = extractSealedAllocInterface(RetE) != nullptr;
                if (!ReturningRawUnwired &&
                    extractNonNullTarget(RetE, RetSlot) &&
                    St.UnwiredSlots.count(RetSlot) > 0u) {
                    ReturningRawUnwired = true;
                }
                if (ReturningRawUnwired) {
                    SourceLocation Loc = SM.getFileLoc(RS->getReturnLoc());
                    if (ReportedUnwiredLocs.insert(Loc.getRawEncoding()).second) {
                        unsigned Line = SM.getSpellingLineNumber(Loc);
                        unsigned Col  = SM.getSpellingColumnNumber(Loc);
                        std::string ClsStr = RetSlot.first
                            ? getSlotClassName(RetSlot)
                            : extractSealedAllocInterface(RetE)->getNameAsString();
                        std::string SlotStr = RetSlot.first ? formatSlotName(RetSlot) : std::string("veriobjc_alloc_sealed");
                        VERIOBJC_REPORT_CHECK(
                            "VOBJC-MEM-036",
                            Loc,
                            "VeriObjC Violation: Collaborator wiring invariant violated: returning unwired '%0' allocation '%1' from '%2' at %3:%4 before a dominating 'veriObjC(cold)' initializer check."
                        ) << ClsStr << SlotStr << CallerName << Line << Col;
                    }
                }
            }
            return;
        }

        if (isa<AbstractConditionalOperator>(S) ||
            isa<IfStmt>(S) || isa<WhileStmt>(S) || isa<ForStmt>(S) ||
            isa<DoStmt>(S) || isa<SwitchStmt>(S) || isa<CompoundStmt>(S)) {
            return;
        }

        for (const Stmt *Child : S->children()) {
            self(self, Child, /*IsTopCfgElem=*/false, St, Visited);
        }
    };

    unsigned NumBlocks = Cfg->getNumBlockIDs();
    std::vector<UnwiredAllocState> InStates(NumBlocks);
    unsigned EntryID = Cfg->getEntry().getBlockID();
    InStates[EntryID].Initialized = true;

    std::deque<const CFGBlock *> Worklist;
    std::vector<uint8_t> InQueue(NumBlocks, 0u);
    Worklist.push_back(&Cfg->getEntry());
    InQueue[EntryID] = 1u;

    while (!Worklist.empty()) {
        const CFGBlock *B = Worklist.front();
        Worklist.pop_front();
        unsigned BID = B->getBlockID();
        InQueue[BID] = 0u;

        UnwiredAllocState Cur = InStates[BID];
        if (!Cur.Initialized) continue;

        llvm::DenseSet<const Stmt *> VisitedInBlock;
        for (const CFGElement &Elem : *B) {
            if (auto CS = Elem.getAs<CFGStmt>()) {
                transferUnwiredStmt(transferUnwiredStmt, CS->getStmt(), /*IsTopCfgElem=*/true, Cur, VisitedInBlock);
            }
        }

        std::set<AllocSlot> CondWiredSlots;
        bool HasCondWired = false;
        bool SuccessWhenTrue = true;
        if (B->succ_size() == 2u) {
            HasCondWired = extractInitSuccessPolarity(B->getLastCondition(), Cur, CondWiredSlots, SuccessWhenTrue);
        }

        unsigned SuccIdx = 0u;
        for (auto SuccIt = B->succ_begin(); SuccIt != B->succ_end(); ++SuccIt, ++SuccIdx) {
            const CFGBlock *Succ = *SuccIt;
            if (!Succ) continue;
            UnwiredAllocState EdgeState = Cur;
            if (HasCondWired) {
                bool EdgeProvesWired = (SuccIdx == 0u) ? SuccessWhenTrue : !SuccessWhenTrue;
                if (EdgeProvesWired) {
                    for (const AllocSlot &W : CondWiredSlots) {
                        EdgeState.UnwiredSlots.erase(W);
                    }
                }
            }
            unsigned SuccID = Succ->getBlockID();
            if (joinUnwiredAllocState(InStates[SuccID], EdgeState) && !InQueue[SuccID]) {
                Worklist.push_back(Succ);
                InQueue[SuccID] = 1u;
            }
        }
    }
}

bool VeriObjCVisitor::containsVAsyncReadyCall(const Stmt *S) {
    if (!S) return false;
    if (const auto *CE = dyn_cast<CallExpr>(S)) {
        if (const FunctionDecl *Callee = CE->getDirectCallee();
            Callee && Callee->getName() == "__vasync_task_is_ready_raw") {
            return true;
        }
    }
    for (const Stmt *Child : S->children()) {
        if (containsVAsyncReadyCall(Child)) return true;
    }
    return false;
}

bool VeriObjCVisitor::isRawSimdIntrinsicName(llvm::StringRef Name) {
    return Name.starts_with("_mm_") ||
           Name.starts_with("_mm256_") ||
           Name.starts_with("_mm512_") ||
           Name.starts_with("__builtin_ia32_") ||
           Name.starts_with("vaddq_");
}

void VeriObjCVisitor::analyzeVResultAndStackArrays(
    const Stmt *S,
    llvm::StringRef EnclosingFnName,
    bool IsNoLatencyFn,
    llvm::DenseMap<const VarDecl *, const VarDecl *> &ActiveStackArray,
    llvm::DenseMap<const VarDecl *, uint32_t> &VVectorPushCounts,
    llvm::DenseMap<const VarDecl *, uint32_t> &VHashInsertCounts,
    llvm::DenseMap<const VarDecl *, uint32_t> &VDmaRingCounts,
    llvm::DenseMap<const VarDecl *, uint32_t> &VBlocklistPushCounts
) {
    if (!S) return;

    if (const auto *WS = dyn_cast<WhileStmt>(S)) {
        if (containsVAsyncReadyCall(WS->getCond())) {
            VERIOBJC_REPORT_CHECK(
                "VOBJC-MEM-022",
                WS->getWhileLoc(),
                "VeriObjC Violation: Banned polling ring in vasync pipeline: wake-up must be interrupt-driven without busy-wait loops."
            );
        }
    }

    if (const auto *ME = dyn_cast<MemberExpr>(S)) {
        llvm::StringRef MemName = ME->getMemberDecl()->getName();
        if (MemName == "payload_DoNotAccessDirectly") {
            VERIOBJC_REPORT_CHECK(
                "VOBJC-MEM-020",
                ME->getMemberLoc(),
                "VeriObjC Violation: Direct vatomic payload access without linear acquire guard."
            );
        }
    }

    if (const auto *OME = dyn_cast<ObjCMessageExpr>(S)) {
        if (OME->isInstanceMessage() && OME->getSelector().getAsString() == "push:") {
            if (const VarDecl *VecVD = extractVarDecl(OME->getInstanceReceiver())) {
                const ObjCInterfaceDecl *ID = OME->getReceiverInterface();
                uint32_t Cap = 0;
                if (extractAnnotatedCapacity(ID, "objc_vvector:", Cap)) {
                    uint32_t Count = ++VVectorPushCounts[VecVD];
                    if (Count > Cap) {
                        VERIOBJC_REPORT_CHECK(
                            "VOBJC-MEM-016",
                            OME->getExprLoc(),
                            "VeriObjC Violation: vvector push exceeds static capacity %0 on '%1'."
                        ) << Cap << VecVD->getName();
                    }
                }
            }
        }
    }

    if (const auto *CE = dyn_cast<CallExpr>(S)) {
        const FunctionDecl *CalleeFD = CE->getDirectCallee();
        if (CalleeFD) {
            llvm::StringRef CalleeName = CalleeFD->getName();
            if (IsNoLatencyFn && isRawSimdIntrinsicName(CalleeName)) {
                VERIOBJC_REPORT_CHECK(
                    "VOBJC-MEM-023",
                    CE->getExprLoc(),
                    "VeriObjC Violation: Raw SIMD intrinsic in @nolatency code is banned: '%0'; use <vstd/simd.h>."
                ) << CalleeName;
            }
            if (CalleeName == "__vstack_array_init_raw" && CE->getNumArgs() >= 5) {
                const VarDecl *ArrVD = extractVarDecl(CE->getArg(0));
                const VarDecl *StackVD = extractVarDecl(CE->getArg(4));
                if (ArrVD && StackVD) {
                    auto It = ActiveStackArray.find(StackVD);
                    if (It != ActiveStackArray.end() && It->second != ArrVD) {
                        VERIOBJC_REPORT_CHECK(
                            "VOBJC-MEM-015",
                            CE->getExprLoc(),
                            "VeriObjC Violation: Second live vstack_array '%0' on data stack '%1' while '%2' is already active on top of the same stack."
                        ) << ArrVD->getName() << StackVD->getName() << It->second->getName();
                    } else {
                        ActiveStackArray[StackVD] = ArrVD;
                    }
                }
            } else if (CalleeName == "__vvector_alloc_slot_raw" && CE->getNumArgs() >= 1) {
                if (const VarDecl *VecVD = extractVarDecl(CE->getArg(0))) {
                    const auto *RT = VecVD->getType()->getAs<RecordType>();
                    const RecordDecl *RD = RT ? RT->getDecl()->getDefinition() : nullptr;
                    uint32_t Cap = 0;
                    if (extractVVectorCapacityFromRecord(RD, Cap)) {
                        uint32_t Count = ++VVectorPushCounts[VecVD];
                        if (Count > Cap) {
                            VERIOBJC_REPORT_CHECK(
                                "VOBJC-MEM-016",
                                CE->getExprLoc(),
                                "VeriObjC Violation: vvector push exceeds static capacity %0 on '%1'."
                            ) << Cap << VecVD->getName();
                        }
                    }
                }
            } else if (CalleeName == "__vhash_flat_insert_u64_i32" && CE->getNumArgs() >= 1) {
                if (const VarDecl *MapVD = extractVarDecl(CE->getArg(0))) {
                    const auto *RT = MapVD->getType()->getAs<RecordType>();
                    const RecordDecl *RD = RT ? RT->getDecl()->getDefinition() : nullptr;
                    uint32_t Cap = 0;
                    if (extractAnnotatedCapacity(RD, "objc_vhash_flat:", Cap)) {
                        uint32_t MaxLoad = (Cap * 3u) >> 2u;
                        uint32_t Count = ++VHashInsertCounts[MapVD];
                        if (Count > MaxLoad) {
                            VERIOBJC_REPORT_CHECK(
                                "VOBJC-MEM-018",
                                CE->getExprLoc(),
                                "VeriObjC Violation: vhash_flat load-factor ceiling exceeded on '%0' (max load %1 for capacity %2)."
                            ) << MapVD->getName() << MaxLoad << Cap;
                        }
                    }
                }
            } else if (CalleeName == "__vspsc_channel_send_raw" && CE->getNumArgs() >= 1) {
                if (const VarDecl *ChanVD = extractVarDecl(CE->getArg(0)); ChanVD && !EnclosingFnName.empty()) {
                    auto It = SPSCChannelProducer.find(ChanVD);
                    if (It != SPSCChannelProducer.end() && It->second != EnclosingFnName) {
                        VERIOBJC_REPORT_CHECK(
                            "VOBJC-MEM-019",
                            CE->getExprLoc(),
                            "VeriObjC Violation: SPSC invariant violated on channel '%0': multiple producers ('%1' and '%2') detected."
                        ) << ChanVD->getName() << It->second << EnclosingFnName;
                    } else {
                        SPSCChannelProducer[ChanVD] = EnclosingFnName.str();
                    }
                }
            } else if (CalleeName == "__vstream_kv_append_raw" && CE->getNumArgs() >= 6) {
                if (const VarDecl *ArenaVD = extractVarDecl(CE->getArg(0))) {
                    const auto *RT = ArenaVD->getType()->getAs<RecordType>();
                    const RecordDecl *RD = RT ? RT->getDecl()->getDefinition() : nullptr;
                    uint32_t ContextCap = 0;
                    Expr::EvalResult Res;
                    if (extractAnnotatedCapacity(RD, "objc_kv_arena:", ContextCap) &&
                        CE->getArg(5)->EvaluateAsInt(Res, *Context) &&
                        Res.Val.getInt().getZExtValue() >= ContextCap) {
                        VERIOBJC_REPORT_CHECK(
                            "VOBJC-HW-002",
                            CE->getExprLoc(),
                            "VeriObjC Violation: Context cap exceeded — compile error: token index %0 exceeds ContextCap %1 on '%2'."
                        ) << static_cast<unsigned>(Res.Val.getInt().getZExtValue()) << ContextCap << ArenaVD->getName();
                    }
                }
            } else if (CalleeName == "__vdma_ring_submit_raw" && CE->getNumArgs() >= 1) {
                if (const VarDecl *RingVD = extractVarDecl(CE->getArg(0))) {
                    const auto *RT = RingVD->getType()->getAs<RecordType>();
                    const RecordDecl *RD = RT ? RT->getDecl()->getDefinition() : nullptr;
                    uint32_t RingCap = 0;
                    if (extractAnnotatedCapacity(RD, "objc_vdma_ring:", RingCap)) {
                        uint32_t Count = ++VDmaRingCounts[RingVD];
                        if (Count > RingCap) {
                            VERIOBJC_REPORT_CHECK(
                                "VOBJC-MEM-021",
                                CE->getExprLoc(),
                                "VeriObjC Violation: DMA ring capacity exceeded on '%0' (capacity %1)."
                            ) << RingVD->getName() << RingCap;
                        }
                    }
                }
            } else if (CalleeName == "__vdma_ring_poll_raw" && CE->getNumArgs() >= 1) {
                if (const VarDecl *RingVD = extractVarDecl(CE->getArg(0))) {
                    if (VDmaRingCounts[RingVD] > 0u) {
                        VDmaRingCounts[RingVD]--;
                    }
                }
            } else if ((CalleeName == "__vblocklist_init_raw" || CalleeName == "__vblocklist_rewind_raw") && CE->getNumArgs() >= 1) {
                if (const VarDecl *BlVD = extractVarDecl(CE->getArg(0))) {
                    VBlocklistPushCounts[BlVD] = 0u;
                }
            } else if ((CalleeName == "__vblocklist_push_slot_raw" || CalleeName == "__vblocklist_push_copy_raw") && CE->getNumArgs() >= 1) {
                if (const VarDecl *BlVD = extractVarDecl(CE->getArg(0))) {
                    const auto *RT = BlVD->getType()->getAs<RecordType>();
                    const RecordDecl *RD = RT ? RT->getDecl()->getDefinition() : nullptr;
                    uint32_t BlockCap = 0u, MaxBlocks = 0u;
                    if (extractVBlocklistBounds(RD, BlockCap, MaxBlocks)) {
                        uint32_t TotalCap = BlockCap * MaxBlocks;
                        uint32_t Count = ++VBlocklistPushCounts[BlVD];
                        if (Count > TotalCap) {
                            VERIOBJC_REPORT_CHECK(
                                "VOBJC-MEM-027",
                                CE->getExprLoc(),
                                "VeriObjC Violation: vblocklist push exceeds static capacity %0 (BlockCap %1 * MaxBlocks %2) on '%3' in function '%4'."
                            ) << TotalCap << BlockCap << MaxBlocks << BlVD->getName()
                              << (EnclosingFnName.empty() ? "<anonymous>" : EnclosingFnName);
                        }
                    }
                }
            }
        }
    }

    for (const Stmt *Child : S->children()) {
        analyzeVResultAndStackArrays(
            Child, EnclosingFnName, IsNoLatencyFn, ActiveStackArray,
            VVectorPushCounts, VHashInsertCounts, VDmaRingCounts, VBlocklistPushCounts);
    }
}

void VeriObjCVisitor::checkInterfaceByValueRecord(const RecordDecl *D, SourceLocation Loc) {
    if (!D) return;
    for (const auto *Ann : D->specific_attrs<AnnotateAttr>()) {
        StringRef A = Ann->getAnnotation();
        if (!A.starts_with("objc_interface_by_value:")) continue;
        StringRef IFaceName = A.drop_front(std::strlen("objc_interface_by_value:"));

        const ObjCInterfaceDecl *TargetID = nullptr;
        for (const Decl *TopD : Context->getTranslationUnitDecl()->decls()) {
            if (const auto *ID = dyn_cast<ObjCInterfaceDecl>(TopD)) {
                if (ID->getName() == IFaceName) {
                    TargetID = ID;
                    break;
                }
            }
        }

        bool Eligible = false;
        if (TargetID && isSealedClass(TargetID) && isFinalClass(TargetID)) {
            if (IFaceName == "VVector" || hasVeriObjCAnnotation(TargetID, "objc_flat")) {
                Eligible = true;
            }
        }

        if (!Eligible) {
            VERIOBJC_REPORT_CHECK(
                "VOBJC-MEM-017",
                Loc,
                "VeriObjC Violation: Interface '%0' cannot be allocated or returned by value: only @flat @final @sealed interfaces support value semantics (VG-006)."
            ) << IFaceName;
        }
    }

    uint32_t VVecCap = 0;
    if (extractVVectorCapacityFromRecord(D, VVecCap)) {
        for (const FieldDecl *FD : D->fields()) {
            if (FD->getName() != "buf") continue;
            if (const ConstantArrayType *CAT = Context->getAsConstantArrayType(FD->getType())) {
                QualType ElemTy = CAT->getElementType();
                if (const auto *OPT = ElemTy->getAs<ObjCObjectPointerType>()) {
                    if (const ObjCInterfaceDecl *ElemID = OPT->getInterfaceDecl()) {
                        if (!isSealedClass(ElemID) && !isFinalClass(ElemID)) {
                            VERIOBJC_REPORT_CHECK(
                                "VOBJC-META-002",
                                Loc,
                                "VeriObjC Violation: Invalid vgeneric type argument '%0': type arguments to constrained generics must be @sealed classes."
                            ) << ElemID->getName();
                        }
                    }
                }
            }
        }
    }
}

} // namespace veriobjc
