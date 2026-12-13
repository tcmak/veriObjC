#include "veriobjc/VeriObjCVisitor.h"

#include <clang/Analysis/CFG.h>
#include <cstring>
#include <deque>
#include <functional>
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
