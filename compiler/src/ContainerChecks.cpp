#include "veriobjc/VeriObjCVisitor.h"

#include <cstring>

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
        reportError(Loc, "VeriObjC Violation: Non-flat channel payload type '%0' contains pointer or reference field '%1'. Cross-core channels require flat values.")
            << TypeName << BadFD->getName();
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
bool stmtAlwaysReturns(const Stmt *S) {
    if (!S) return false;
    if (isa<ReturnStmt>(S)) return true;
    if (const auto *CS = dyn_cast<CompoundStmt>(S)) {
        for (const Stmt *Child : CS->body()) {
            if (stmtAlwaysReturns(Child)) return true;
        }
        return false;
    }
    if (const auto *IS = dyn_cast<IfStmt>(S)) {
        return IS->getThen() && IS->getElse() &&
               stmtAlwaysReturns(IS->getThen()) && stmtAlwaysReturns(IS->getElse());
    }
    return false;
}
} // namespace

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
    llvm::DenseSet<const VarDecl *> &ProvenOkVars,
    llvm::DenseMap<const VarDecl *, const VarDecl *> &ActiveStackArray,
    llvm::DenseMap<const VarDecl *, uint32_t> &VVectorPushCounts,
    llvm::DenseMap<const VarDecl *, uint32_t> &VHashInsertCounts,
    llvm::DenseMap<const VarDecl *, uint32_t> &VDmaRingCounts,
    llvm::DenseMap<const VarDecl *, uint32_t> &VBlocklistPushCounts
) {
    if (!S) return;

    auto extractNegatedIsOkVar = [](const Expr *Cond) -> const VarDecl * {
        if (!Cond) return nullptr;
        Cond = Cond->IgnoreParenImpCasts();
        if (const auto *UO = dyn_cast<UnaryOperator>(Cond); UO && UO->getOpcode() == UO_LNot) {
            return extractVResultIsOkVar(UO->getSubExpr());
        }
        return nullptr;
    };

    if (const auto *WS = dyn_cast<WhileStmt>(S)) {
        if (containsVAsyncReadyCall(WS->getCond())) {
            reportError(WS->getWhileLoc(), "VeriObjC Violation: Banned polling ring in vasync pipeline: wake-up must be interrupt-driven without busy-wait loops.");
        }
    }

    if (const auto *CS = dyn_cast<CompoundStmt>(S)) {
        llvm::SmallVector<const VarDecl *, 4> BlockProvenAdded;
        for (const Stmt *Child : CS->body()) {
            analyzeVResultAndStackArrays(
                Child, EnclosingFnName, IsNoLatencyFn, ProvenOkVars, ActiveStackArray,
                VVectorPushCounts, VHashInsertCounts, VDmaRingCounts, VBlocklistPushCounts);
            if (const auto *IS = dyn_cast<IfStmt>(Child); IS && !IS->getElse() && stmtAlwaysReturns(IS->getThen())) {
                if (const VarDecl *NegVD = extractNegatedIsOkVar(IS->getCond())) {
                    if (ProvenOkVars.insert(NegVD).second) {
                        BlockProvenAdded.push_back(NegVD);
                    }
                }
            }
        }
        for (const VarDecl *VD : BlockProvenAdded) {
            ProvenOkVars.erase(VD);
        }
        return;
    }

    if (const auto *BO = dyn_cast<BinaryOperator>(S); BO && BO->isAssignmentOp()) {
        if (const VarDecl *LHS = extractVarDecl(BO->getLHS())) {
            ProvenOkVars.erase(LHS);
        }
    }
    if (const auto *UO = dyn_cast<UnaryOperator>(S); UO && UO->getOpcode() == UO_AddrOf) {
        if (const VarDecl *SubVD = extractVarDecl(UO->getSubExpr())) {
            ProvenOkVars.erase(SubVD);
        }
    }

    if (const auto *CO = dyn_cast<ConditionalOperator>(S)) {
        analyzeVResultAndStackArrays(
            CO->getCond(), EnclosingFnName, IsNoLatencyFn, ProvenOkVars, ActiveStackArray,
            VVectorPushCounts, VHashInsertCounts, VDmaRingCounts, VBlocklistPushCounts);
        const VarDecl *ProvenVD = extractVResultIsOkVar(CO->getCond());
        const VarDecl *NegVD = extractNegatedIsOkVar(CO->getCond());
        bool InsertedThen = ProvenVD && ProvenOkVars.insert(ProvenVD).second;
        analyzeVResultAndStackArrays(
            CO->getTrueExpr(), EnclosingFnName, IsNoLatencyFn, ProvenOkVars, ActiveStackArray,
            VVectorPushCounts, VHashInsertCounts, VDmaRingCounts, VBlocklistPushCounts);
        if (InsertedThen) ProvenOkVars.erase(ProvenVD);
        bool InsertedElse = NegVD && ProvenOkVars.insert(NegVD).second;
        analyzeVResultAndStackArrays(
            CO->getFalseExpr(), EnclosingFnName, IsNoLatencyFn, ProvenOkVars, ActiveStackArray,
            VVectorPushCounts, VHashInsertCounts, VDmaRingCounts, VBlocklistPushCounts);
        if (InsertedElse) ProvenOkVars.erase(NegVD);
        return;
    }

    if (const auto *IS = dyn_cast<IfStmt>(S)) {
        analyzeVResultAndStackArrays(
            IS->getCond(), EnclosingFnName, IsNoLatencyFn, ProvenOkVars, ActiveStackArray,
            VVectorPushCounts, VHashInsertCounts, VDmaRingCounts, VBlocklistPushCounts);
        const VarDecl *ProvenVD = extractVResultIsOkVar(IS->getCond());
        const VarDecl *NegVD = extractNegatedIsOkVar(IS->getCond());
        bool InsertedThen = ProvenVD && ProvenOkVars.insert(ProvenVD).second;
        analyzeVResultAndStackArrays(
            IS->getThen(), EnclosingFnName, IsNoLatencyFn, ProvenOkVars, ActiveStackArray,
            VVectorPushCounts, VHashInsertCounts, VDmaRingCounts, VBlocklistPushCounts);
        if (InsertedThen) ProvenOkVars.erase(ProvenVD);
        if (IS->getElse()) {
            bool InsertedElse = NegVD && ProvenOkVars.insert(NegVD).second;
            analyzeVResultAndStackArrays(
                IS->getElse(), EnclosingFnName, IsNoLatencyFn, ProvenOkVars, ActiveStackArray,
                VVectorPushCounts, VHashInsertCounts, VDmaRingCounts, VBlocklistPushCounts);
            if (InsertedElse) ProvenOkVars.erase(NegVD);
        }
        return;
    }

    if (const auto *ME = dyn_cast<MemberExpr>(S)) {
        llvm::StringRef MemName = ME->getMemberDecl()->getName();
        if (MemName == "value") {
            const auto *RT = ME->getBase()->IgnoreParenImpCasts()->getType()->getAs<RecordType>();
            const RecordDecl *RD = RT ? RT->getDecl()->getDefinition() : nullptr;
            if (RD && hasVeriObjCAnnotation(RD, "objc_vresult")) {
                const VarDecl *BaseVD = extractVarDecl(ME->getBase());
                if (!BaseVD || !ProvenOkVars.contains(BaseVD)) {
                    reportError(ME->getMemberLoc(), "VeriObjC Violation: Unchecked vresult access on '%0': '.value' may only be accessed after proving '.is_ok' in an enclosing branch.")
                        << (BaseVD ? BaseVD->getName() : "vresult");
                }
            }
        } else if (MemName == "payload_DoNotAccessDirectly") {
            reportError(ME->getMemberLoc(), "VeriObjC Violation: Direct vatomic payload access without linear acquire guard.");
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
                        reportError(OME->getExprLoc(), "VeriObjC Violation: vvector push exceeds static capacity %0 on '%1'.")
                            << Cap << VecVD->getName();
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
                reportError(CE->getExprLoc(), "VeriObjC Violation: Raw SIMD intrinsic in @nolatency code is banned: '%0'; use <vstd/simd.h>.")
                    << CalleeName;
            }
            if (CalleeName == "__vstack_array_init_raw" && CE->getNumArgs() >= 5) {
                const VarDecl *ArrVD = extractVarDecl(CE->getArg(0));
                const VarDecl *StackVD = extractVarDecl(CE->getArg(4));
                if (ArrVD && StackVD) {
                    auto It = ActiveStackArray.find(StackVD);
                    if (It != ActiveStackArray.end() && It->second != ArrVD) {
                        reportError(CE->getExprLoc(), "VeriObjC Violation: Second live vstack_array '%0' on data stack '%1' while '%2' is already active on top of the same stack.")
                            << ArrVD->getName() << StackVD->getName() << It->second->getName();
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
                            reportError(CE->getExprLoc(), "VeriObjC Violation: vvector push exceeds static capacity %0 on '%1'.")
                                << Cap << VecVD->getName();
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
                            reportError(CE->getExprLoc(), "VeriObjC Violation: vhash_flat load-factor ceiling exceeded on '%0' (max load %1 for capacity %2).")
                                << MapVD->getName() << MaxLoad << Cap;
                        }
                    }
                }
            } else if (CalleeName == "__vspsc_channel_send_raw" && CE->getNumArgs() >= 1) {
                if (const VarDecl *ChanVD = extractVarDecl(CE->getArg(0)); ChanVD && !EnclosingFnName.empty()) {
                    auto It = SPSCChannelProducer.find(ChanVD);
                    if (It != SPSCChannelProducer.end() && It->second != EnclosingFnName) {
                        reportError(CE->getExprLoc(), "VeriObjC Violation: SPSC invariant violated on channel '%0': multiple producers ('%1' and '%2') detected.")
                            << ChanVD->getName() << It->second << EnclosingFnName;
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
                        reportError(CE->getExprLoc(), "VeriObjC Violation: Context cap exceeded — compile error: token index %0 exceeds ContextCap %1 on '%2'.")
                            << static_cast<unsigned>(Res.Val.getInt().getZExtValue()) << ContextCap << ArenaVD->getName();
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
                            reportError(CE->getExprLoc(), "VeriObjC Violation: DMA ring capacity exceeded on '%0' (capacity %1).")
                                << RingVD->getName() << RingCap;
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
                            reportError(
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
            Child, EnclosingFnName, IsNoLatencyFn, ProvenOkVars, ActiveStackArray,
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
            reportError(Loc, "VeriObjC Violation: Interface '%0' cannot be allocated or returned by value: only @flat @final @sealed interfaces support value semantics (VG-006).")
                << IFaceName;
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
                            reportError(Loc, "VeriObjC Violation: Invalid vgeneric type argument '%0': type arguments to constrained generics must be @sealed classes.")
                                << ElemID->getName();
                        }
                    }
                }
            }
        }
    }
}

} // namespace veriobjc
