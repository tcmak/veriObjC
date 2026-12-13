#pragma once

#include "veriobjc/GeneratedCheckRegistry.inc"

#include <clang/AST/ASTContext.h>
#include <clang/AST/Attr.h>
#include <clang/AST/Decl.h>
#include <clang/AST/DeclGroup.h>
#include <clang/AST/DeclObjC.h>
#include <clang/AST/Expr.h>
#include <clang/AST/ExprObjC.h>
#include <clang/AST/RecursiveASTVisitor.h>
#include <clang/AST/Stmt.h>
#include <clang/AST/StmtObjC.h>
#include <clang/Basic/Diagnostic.h>
#include <clang/Basic/SourceManager.h>
#include <llvm/ADT/DenseMap.h>
#include <llvm/ADT/DenseSet.h>
#include <llvm/ADT/SmallVector.h>
#include <llvm/ADT/StringMap.h>
#include <llvm/ADT/StringRef.h>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace llvm {
class PassBuilder;
} // namespace llvm

namespace clang {
class Preprocessor;
} // namespace clang

namespace veriobjc {

class VeriObjCDiagStream {
private:
    clang::DiagnosticsEngine *Diag;
    clang::SourceLocation Loc;
    std::string_view CheckID;
    std::string_view Replacement;
    std::optional<clang::DiagnosticBuilder> ErrBuilder;

public:
    VeriObjCDiagStream(
        clang::DiagnosticsEngine &D,
        clang::SourceLocation L,
        unsigned ErrDiagID,
        std::string_view CID,
        std::string_view Repl
    )
        : Diag(&D),
          Loc(L),
          CheckID(CID),
          Replacement(Repl),
          ErrBuilder(D.Report(L, ErrDiagID)) {}

    VeriObjCDiagStream(const VeriObjCDiagStream &) = delete;
    VeriObjCDiagStream &operator=(const VeriObjCDiagStream &) = delete;

    VeriObjCDiagStream(VeriObjCDiagStream &&Other) noexcept
        : Diag(Other.Diag),
          Loc(Other.Loc),
          CheckID(Other.CheckID),
          Replacement(Other.Replacement),
          ErrBuilder(std::move(Other.ErrBuilder)) {
        Other.Diag = nullptr;
        Other.ErrBuilder.reset();
    }

    ~VeriObjCDiagStream() {
        if (!ErrBuilder.has_value()) {
            return;
        }
        // Flush primary error DiagnosticBuilder before opening the Note builder
        // (Clang's DiagnosticsEngine forbids two active DiagnosticBuilders).
        ErrBuilder.reset();
        if (Diag && !Replacement.empty()) {
            unsigned NoteID = Diag->getCustomDiagID(
                clang::DiagnosticsEngine::Note,
                "VeriObjC approved replacement: %0 (see 'veriobjc-cc --explain %1')"
            );
            Diag->Report(Loc, NoteID)
                << llvm::StringRef(Replacement.data(), Replacement.size())
                << llvm::StringRef(CheckID.data(), CheckID.size());
        }
    }

    template <typename T>
    VeriObjCDiagStream &operator<<(const T &Val) {
        *ErrBuilder << Val;
        return *this;
    }
};

#define VERIOBJC_REPORT_CHECK(CheckIDLiteral, LocExpr, FmtLiteral)                     \
    ([&]() -> ::veriobjc::VeriObjCDiagStream {                                         \
        static_assert(                                                                 \
            ::veriobjc::isRegisteredCheckId(CheckIDLiteral),                           \
            "Unregistered VeriObjC check ID: add descriptor to checks.json first!"     \
        );                                                                             \
        return reportCheckImpl(                                                        \
            (CheckIDLiteral), (LocExpr), "[" CheckIDLiteral "] " FmtLiteral            \
        );                                                                             \
    }())

inline uint16_t computeVeriObjCTypeTag(llvm::StringRef ClsName) {
    if (ClsName.empty()) return 0u;
    uint32_t H = 0x811c9dc5u;
    for (unsigned char C : ClsName) {
        H ^= static_cast<uint32_t>(C);
        H *= 0x01000193u;
    }
    return static_cast<uint16_t>(((H >> 16u) ^ (H & 0xFFFFu)) | 1u);
}

void resetStaticDispatchModuleState();
void registerVeriObjCPassBuilderCallbacks(llvm::PassBuilder &PB);

struct VeriObjCPluginOptions {
    bool EmitEffectsReport = false;
    bool EmitBranchReport = false;
    bool EmitOpaqueReport = false;
    bool EmitMonoReport = false;
    bool EmitExportHeader = false;
    bool EmitSmtReport = false;
    bool SmtVerify = false;
    uint32_t SmtTimeoutMs = 2000u;
    std::string Z3Path;
};

struct CompiledDFA {
    uint32_t NumStates = 0;
    uint32_t StartState = 0;
    std::vector<uint8_t> Transitions; // NumStates * 256
    std::vector<uint8_t> AcceptMask;  // NumStates
};

class VeriObjCVisitor : public clang::RecursiveASTVisitor<VeriObjCVisitor> {
private:
    struct ErrFromReq {
        std::string TargetFrame;
        clang::SourceLocation Loc;
    };

    struct VConstexprState {
        static constexpr unsigned MAX_STEPS = 4096;
        static constexpr unsigned MAX_DEPTH = 64;
        unsigned StepsUsed = 0;
        unsigned MaxDepthSeen = 0;
        bool FuelExhausted = false;
        const clang::FunctionDecl *ActiveFD = nullptr;
    };

    struct MonoGenericEntry {
        std::string Package;
        std::string GenericName;
        unsigned UniqueCount = 0;
        unsigned DedupedCount = 0;
        uint32_t CodeBytes = 0;
    };

    struct DAGEdgeRecord {
        std::string From;
        std::string To;
        uint32_t WCET = 0;
        clang::SourceLocation Loc;
    };

    struct DspOpSite {
        std::string OpStr;
        unsigned Line = 0;
        clang::SourceLocation Loc;
        bool IsOpaqueCall = false;
    };

    struct HwKernelRecord {
        const clang::Decl *KernelDecl = nullptr;
        std::string KernelName;
        clang::SourceLocation Loc;
    };

    struct HelperParamSummary {
        llvm::SmallVector<unsigned, 4> ReturnedParams;
        std::vector<std::pair<unsigned, std::string>> GlobalSinks;
        llvm::SmallVector<std::pair<unsigned, unsigned>, 4> OutParamSinks;
    };

    struct SteadyRegionMarker {
        clang::SourceLocation ExpLoc;
        bool IsBegin = false;
    };

    clang::ASTContext *Context;
    VeriObjCPluginOptions Opts;
    clang::Preprocessor *PP = nullptr;
    llvm::StringMap<clang::FunctionDecl *> DirectMethodDecls;
    std::vector<clang::FunctionDecl *> SynthesizedDefs;
    llvm::DenseMap<const clang::FunctionDecl *, std::vector<ErrFromReq>> DirectRaisesFrom;
    llvm::DenseMap<const clang::FunctionDecl *, llvm::SmallVector<std::pair<const clang::FunctionDecl *, clang::SourceLocation>, 4>> CallEdges;
    llvm::DenseMap<const clang::Decl *, std::vector<DspOpSite>> DirectDspOps;
    llvm::DenseMap<const clang::Decl *, llvm::SmallVector<std::pair<const clang::Decl *, clang::SourceLocation>, 4>> DspCallEdges;
    std::vector<HwKernelRecord> HwKernels;
    llvm::DenseMap<const clang::Decl *, HelperParamSummary> CallableSummaryCache;
    llvm::DenseMap<const clang::VarDecl *, clang::FunctionDecl *> MonomorphizedBlocks;
    llvm::DenseMap<const clang::VarDecl *, llvm::SmallVector<clang::VarDecl *, 4>> BlockCapturedVars;
    llvm::StringMap<clang::FunctionDecl *> DedupBlockDecls;
    llvm::StringMap<MonoGenericEntry> MonoGenericStats;
    std::vector<DAGEdgeRecord> DAGEdges;
    std::vector<const clang::FunctionDecl *> ContractedFunctions;
    unsigned MonoBlockCounter = 0;
    std::map<std::pair<const clang::FunctionDecl *, std::vector<int64_t>>, int64_t> VConstexprMemo;
    llvm::StringMap<clang::VarDecl *> CompiledDFADecls;
    std::vector<clang::Decl *> SynthesizedVarDefs;
    llvm::DenseMap<const clang::VarDecl *, std::string> SPSCChannelProducer;
    std::vector<const clang::ObjCInterfaceDecl *> KnownInterfaces;
    llvm::DenseSet<const clang::ObjCInterfaceDecl *> KnownInterfaceSet;
    llvm::DenseMap<const clang::ObjCInterfaceDecl *, const clang::ObjCImplementationDecl *> KnownImplementations;
    std::vector<const clang::ObjCCategoryDecl *> KnownClassExtensions;
    llvm::DenseSet<const clang::ObjCCategoryDecl *> KnownClassExtensionSet;
    const clang::ObjCInterfaceDecl *ActiveImplInterface = nullptr;
    std::vector<const clang::Decl *> AuditedCallables;
    std::vector<SteadyRegionMarker> SteadyRegionMarkers;
    llvm::DenseSet<unsigned> SeenSteadyMarkerLocs;
    std::vector<const clang::VarDecl *> UserGlobalStorageVars;
    llvm::DenseSet<const clang::VarDecl *> SeenUserGlobalVars;
    std::vector<const clang::Decl *> AllUserBodyCallables;
    llvm::DenseSet<const clang::Decl *> SeenUserBodyCallables;
    llvm::DenseSet<const clang::FunctionDecl *> VerifiedExportDecls;
    unsigned DFACounter = 0;

    // -----------------------------------------------------------------------
    // Shared Diagnostic & AST Construction Helpers
    // -----------------------------------------------------------------------

    template <unsigned N>
    VeriObjCDiagStream reportCheckImpl(
        std::string_view CheckID,
        clang::SourceLocation Loc,
        const char (&PrefixedFmt)[N]
    ) {
        clang::DiagnosticsEngine &Diag = Context->getDiagnostics();
        unsigned ID = Diag.getCustomDiagID(clang::DiagnosticsEngine::Error, PrefixedFmt);
        const RegisteredCheckEntry *Entry = lookupRegisteredCheck(CheckID);
        std::string_view Repl = Entry ? Entry->Replacement : std::string_view{};
        return VeriObjCDiagStream(Diag, Loc, ID, CheckID, Repl);
    }

    bool isInRuntimeHeader(clang::SourceLocation Loc) const {
        llvm::StringRef File = Context->getSourceManager().getFilename(Loc);
        return File.ends_with("veriobjc_runtime.h") ||
               File.contains("/include/veriobjc/") ||
               File.contains("/rt/include/") || File.starts_with("rt/include/") ||
               File.contains("/vstd/include/") || File.starts_with("vstd/include/") ||
               File.contains("/sys0/include/") || File.starts_with("sys0/include/") ||
               File.contains("/hw/include/") || File.starts_with("hw/include/") ||
               File.contains("/host/include/") || File.starts_with("host/include/");
    }

    clang::DeclRefExpr *buildDeclRef(clang::ValueDecl *VD, clang::SourceLocation Loc) {
        return clang::DeclRefExpr::Create(
            *Context, clang::NestedNameSpecifierLoc(), clang::SourceLocation(),
            VD, /*RefersToEnclosingVariableOrCapture=*/false, Loc, VD->getType(), clang::VK_LValue
        );
    }

    clang::ImplicitCastExpr *buildRValueRef(clang::ValueDecl *VD, clang::SourceLocation Loc) {
        clang::DeclRefExpr *Ref = buildDeclRef(VD, Loc);
        return clang::ImplicitCastExpr::Create(
            *Context, VD->getType(), clang::CK_LValueToRValue, Ref, nullptr, clang::VK_PRValue, clang::FPOptionsOverride()
        );
    }

    clang::ImplicitCastExpr *buildFnPtrDecay(clang::FunctionDecl *FD, clang::SourceLocation Loc) {
        clang::DeclRefExpr *Ref = buildDeclRef(FD, Loc);
        return clang::ImplicitCastExpr::Create(
            *Context, Context->getPointerType(FD->getType()),
            clang::CK_FunctionToPointerDecay, Ref, nullptr, clang::VK_PRValue, clang::FPOptionsOverride()
        );
    }

    clang::ImplicitCastExpr *buildArrayDecay(clang::Expr *ArrExpr, clang::QualType ElemPtrTy) {
        return clang::ImplicitCastExpr::Create(
            *Context, ElemPtrTy, clang::CK_ArrayToPointerDecay, ArrExpr, nullptr, clang::VK_PRValue, clang::FPOptionsOverride()
        );
    }

    static bool isCallableEffectOrGuaranteeTag(llvm::StringRef Ann) {
        return Ann == "objc_nolatency" || Ann == "objc_pure" || Ann == "objc_cold" ||
               Ann == "objc_effect_alloc" || Ann == "objc_effect_io" ||
               Ann == "objc_effect_blocking" || Ann == "objc_effect_fence" ||
               Ann == "objc_effect_shared_retain";
    }

    // Union across all redeclarations of D (and across matching parameter indices
    // when D is a ParmVarDecl). Fail-closed for callee effects/permissions,
    // structural tags, and caller body obligations.
    static bool hasVeriObjCAnnotation(const clang::Decl *D, llvm::StringRef Tag) {
        if (!D) return false;
        for (const clang::Decl *Redecl : D->redecls()) {
            for (const auto *A : Redecl->specific_attrs<clang::AnnotateAttr>()) {
                if (A->getAnnotation() == Tag) return true;
            }
        }
        if (const auto *PVD = llvm::dyn_cast<clang::ParmVarDecl>(D)) {
            if (const auto *ParentFD = llvm::dyn_cast_or_null<clang::FunctionDecl>(PVD->getDeclContext())) {
                unsigned Idx = PVD->getFunctionScopeIndex();
                for (const clang::FunctionDecl *FnRedecl : ParentFD->redecls()) {
                    if (Idx < FnRedecl->getNumParams()) {
                        for (const auto *A : FnRedecl->getParamDecl(Idx)->specific_attrs<clang::AnnotateAttr>()) {
                            if (A->getAnnotation() == Tag) return true;
                        }
                    }
                }
            }
        }
        return false;
    }

    static bool hasExplicitVeriObjCAnnotation(const clang::Decl *D, llvm::StringRef Tag) {
        if (!D) return false;
        for (const auto *A : D->specific_attrs<clang::AnnotateAttr>()) {
            if (!A->isInherited() && A->getAnnotation() == Tag) return true;
        }
        return false;
    }

    // Intersection across all redeclarations of D that carry at least one explicit
    // (`!isInherited()`) callable effect/guarantee annotation (returning false when
    // zero redeclarations carry Tag). Fail-closed for callee guarantees (`nolatency`,
    // `pure`) and caller `@cold` quarantine permission across conflicting redecls,
    // while allowing unannotated C forward prototypes to defer to their annotated redecl.
    static bool hasIntersectedRedeclAnnotation(const clang::Decl *D, llvm::StringRef Tag) {
        if (!D) return false;
        if (llvm::isa<clang::ObjCMethodDecl>(D)) {
            return hasEffectiveCallableAnnotation(D, Tag);
        }
        unsigned AnnotatedRedecls = 0u;
        for (const clang::Decl *Redecl : D->redecls()) {
            bool RedeclHasAnyCallableTag = false;
            bool RedeclHasExplicitTarget = false;
            for (const auto *A : Redecl->specific_attrs<clang::AnnotateAttr>()) {
                if (A->isInherited()) continue;
                llvm::StringRef Ann = A->getAnnotation();
                if (isCallableEffectOrGuaranteeTag(Ann)) {
                    RedeclHasAnyCallableTag = true;
                }
                if (Ann == Tag) {
                    RedeclHasExplicitTarget = true;
                }
            }
            if (RedeclHasAnyCallableTag) {
                ++AnnotatedRedecls;
                if (!RedeclHasExplicitTarget) {
                    return false;
                }
            }
        }
        return AnnotatedRedecls > 0u;
    }

    static const clang::ObjCMethodDecl *findClassExtensionMethodOnClass(
        const clang::ObjCInterfaceDecl *ID,
        clang::Selector Sel,
        bool IsInstance
    ) {
        if (!ID) return nullptr;
        const clang::ObjCInterfaceDecl *Def = ID->getDefinition() ? ID->getDefinition() : ID;
        if (!Def->hasDefinition()) return nullptr;
        for (const clang::ObjCCategoryDecl *Ext : Def->known_extensions()) {
            if (!Ext) continue;
            if (const clang::ObjCMethodDecl *M = Ext->getMethod(Sel, IsInstance)) {
                return M;
            }
        }
        return nullptr;
    }

    static const clang::ObjCMethodDecl *findDeclaredMethodOnClassOrExtension(
        const clang::ObjCInterfaceDecl *ID,
        clang::Selector Sel,
        bool IsInstance
    ) {
        if (!ID) return nullptr;
        const clang::ObjCInterfaceDecl *Def = ID->getDefinition() ? ID->getDefinition() : ID;
        if (const clang::ObjCMethodDecl *M = Def->getMethod(Sel, IsInstance)) {
            return M;
        }
        return findClassExtensionMethodOnClass(Def, Sel, IsInstance);
    }

    static bool isPrivateExtensionMessageSend(const clang::ObjCMessageExpr *OME) {
        if (!OME) return false;
        const clang::ObjCInterfaceDecl *RecvCls = OME->getReceiverInterface();
        if (!RecvCls) return false;
        if (RecvCls->getDefinition() &&
            RecvCls->getDefinition()->getMethod(OME->getSelector(), OME->isInstanceMessage())) {
            return false;
        }
        return findClassExtensionMethodOnClass(
                   RecvCls, OME->getSelector(), OME->isInstanceMessage()
               ) != nullptr;
    }

    static bool hasAnyCallableEffectOrGuaranteeAnnotation(const clang::Decl *Callable) {
        if (!Callable) return false;
        for (const clang::Decl *Redecl : Callable->redecls()) {
            for (const auto *A : Redecl->specific_attrs<clang::AnnotateAttr>()) {
                if (A->isInherited()) continue;
                if (isCallableEffectOrGuaranteeTag(A->getAnnotation())) {
                    return true;
                }
            }
        }
        if (const auto *MD = llvm::dyn_cast<clang::ObjCMethodDecl>(Callable)) {
            if (const clang::ObjCInterfaceDecl *ID = MD->getClassInterface()) {
                if (const clang::ObjCMethodDecl *IfaceMD =
                        findDeclaredMethodOnClassOrExtension(ID, MD->getSelector(), MD->isInstanceMethod())) {
                    if (IfaceMD != MD) {
                        for (const auto *A : IfaceMD->specific_attrs<clang::AnnotateAttr>()) {
                            if (!A->isInherited() && isCallableEffectOrGuaranteeTag(A->getAnnotation())) {
                                return true;
                            }
                        }
                    }
                }
            }
        }
        return false;
    }

    static bool hasEffectiveCallableAnnotation(const clang::Decl *Callable, llvm::StringRef Tag) {
        if (!Callable) return false;
        if (hasVeriObjCAnnotation(Callable, Tag)) return true;
        if (const auto *MD = llvm::dyn_cast<clang::ObjCMethodDecl>(Callable)) {
            if (const clang::ObjCInterfaceDecl *ID = MD->getClassInterface()) {
                if (const clang::ObjCMethodDecl *IfaceMD =
                        findDeclaredMethodOnClassOrExtension(ID, MD->getSelector(), MD->isInstanceMethod())) {
                    return hasVeriObjCAnnotation(IfaceMD, Tag);
                }
            }
        }
        return false;
    }

    static bool isSealedClass(const clang::ObjCInterfaceDecl *D) {
        return hasVeriObjCAnnotation(D, "objc_sealed");
    }

    static bool isFinalClass(const clang::ObjCInterfaceDecl *D) {
        return hasVeriObjCAnnotation(D, "objc_final") ||
               (D && D->hasAttr<clang::ObjCSubclassingRestrictedAttr>());
    }

    static bool isRequiredCollaboratorIvar(const clang::ObjCIvarDecl *Ivar) {
        if (!Ivar || Ivar->getAccessControl() != clang::ObjCIvarDecl::Private) {
            return false;
        }
        clang::QualType T = Ivar->getType();
        if (!T->isObjCObjectPointerType()) {
            return false;
        }
        auto NK = T->getNullability();
        return !(NK && *NK == clang::NullabilityKind::Nullable);
    }

    static bool isCollaboratorWiringInitSelector(clang::Selector Sel) {
        std::string Full = Sel.getAsString();
        llvm::StringRef Slot0(Full);
        return Slot0.starts_with("init") ||
               Slot0.starts_with("boot") ||
               Slot0.starts_with("wire");
    }

    static bool isAbstractMethod(const clang::ObjCMethodDecl *MD) {
        return MD && hasExplicitVeriObjCAnnotation(MD, "objc_abstract");
    }

    static bool isInferredSignatureType(clang::QualType T) {
        if (T.isNull()) return false;
        if (T->getAs<clang::AutoType>() != nullptr) return true;
        const auto *RT = T->getAs<clang::RecordType>();
        return RT && RT->getDecl()->getName() == "__veriobjc_inferred_auto";
    }

    static bool extractAnnotatedCapacity(const clang::Decl *D, llvm::StringRef Prefix, uint32_t &OutCap) {
        if (!D) return false;
        for (const auto *A : D->specific_attrs<clang::AnnotateAttr>()) {
            llvm::StringRef Ann = A->getAnnotation();
            if (Ann.starts_with(Prefix)) {
                unsigned Val = 0;
                if (!Ann.drop_front(Prefix.size()).getAsInteger(10, Val)) {
                    OutCap = Val;
                    return true;
                }
            }
        }
        return false;
    }

    static const clang::VarDecl *extractVarDecl(const clang::Expr *E) {
        if (!E) return nullptr;
        E = E->IgnoreParenCasts();
        if (const auto *UO = llvm::dyn_cast<clang::UnaryOperator>(E); UO && UO->getOpcode() == clang::UO_AddrOf) {
            E = UO->getSubExpr()->IgnoreParenCasts();
        }
        const auto *DRE = llvm::dyn_cast<clang::DeclRefExpr>(E);
        return DRE ? llvm::dyn_cast<clang::VarDecl>(DRE->getDecl()) : nullptr;
    }

    void reportBannedId(clang::SourceLocation Loc) {
        VERIOBJC_REPORT_CHECK(
            "VOBJC-DYN-001",
            Loc,
            "VeriObjC Violation: Banned use of generic 'id' type. Use strict nominal object typing."
        );
    }

    void reportEscapingBlock(clang::SourceLocation Loc) {
        VERIOBJC_REPORT_CHECK(
            "VOBJC-MEM-002",
            Loc,
            "VeriObjC Violation: Banned escaping function block: Escaping function block is banned. Function blocks must be non-escaping and monomorphized at compile time."
        );
    }

    void reportConsumedVar(
        clang::SourceLocation Loc,
        llvm::StringRef VarName,
        llvm::StringRef RootName,
        llvm::StringRef StateName,
        llvm::StringRef FnName
    ) {
        unsigned Line = Context->getSourceManager().getSpellingLineNumber(Loc);
        VERIOBJC_REPORT_CHECK(
            "VOBJC-MEM-005",
            Loc,
            "VeriObjC Violation: Use of consumed linear variable '%0' (root '%1', state '%2') in function '%3' at line %4 after move or free."
        ) << VarName << RootName << StateName << FnName << Line;
    }

    void reportStackEscape(
        clang::SourceLocation Loc,
        llvm::StringRef RootName,
        unsigned RootDepth,
        llvm::StringRef SinkDesc,
        llvm::StringRef FnName
    ) {
        unsigned Line = Context->getSourceManager().getSpellingLineNumber(Loc);
        VERIOBJC_REPORT_CHECK(
            "VOBJC-MEM-001",
            Loc,
            "VeriObjC Violation: Escaping data-stack reference '%0' (rooted at scope depth %1) escapes to %2 in function '%3' at line %4."
        ) << RootName << RootDepth << SinkDesc << FnName << Line;
    }

    // -----------------------------------------------------------------------
    // AstBanChecks.cpp
    // -----------------------------------------------------------------------
    bool validateRegexSyntax(llvm::StringRef Pattern, clang::SourceLocation Loc);
    bool compileRegexToMinimizedDFA(llvm::StringRef Pattern, clang::SourceLocation Loc, CompiledDFA &OutDFA);
    clang::VarDecl *synthesizeByteTableVar(llvm::StringRef Name, const std::vector<uint8_t> &Bytes, clang::SourceLocation Loc);
    clang::VarDecl *getOrCreateDFAObjectVar(llvm::StringRef Pattern, clang::SourceLocation Loc);
    clang::Expr *buildLoweredVRegexMatch(clang::CallExpr *CE);

    bool consumeFuel(VConstexprState &State, unsigned Depth);
    static bool evalBinaryIntOp(clang::BinaryOperator::Opcode Op, int64_t L, int64_t R, int64_t &OutVal);
    bool evalVConstexprBinaryOp(
        const clang::BinaryOperator *BO,
        llvm::DenseMap<const clang::VarDecl *, int64_t> &Env,
        VConstexprState &State,
        unsigned Depth,
        int64_t &OutVal
    );
    bool evalVConstexprExpr(
        const clang::Expr *E,
        llvm::DenseMap<const clang::VarDecl *, int64_t> &Env,
        VConstexprState &State,
        unsigned Depth,
        int64_t &OutVal
    );
    bool evalVConstexprStmt(
        const clang::Stmt *S,
        llvm::DenseMap<const clang::VarDecl *, int64_t> &Env,
        VConstexprState &State,
        unsigned Depth,
        bool &HasReturned,
        int64_t &RetVal
    );
    bool evalVConstexprCall(
        const clang::FunctionDecl *FD,
        const std::vector<int64_t> &Args,
        VConstexprState &State,
        unsigned Depth,
        int64_t &OutVal
    );
    bool evalConstPair(const clang::Expr *E1, const clang::Expr *E2, int64_t &Out1, int64_t &Out2);
    clang::Expr *tryFoldVConstexprCall(clang::CallExpr *CE, const clang::FunctionDecl *CalleeFD);
    clang::Expr *tryFoldReflectFieldCount(clang::CallExpr *CE);

    void verifyStreamZipCall(clang::CallExpr *E);
    void verifyReduceLatencyCall(clang::CallExpr *E);
    static llvm::StringRef classifyCallEffect(const clang::FunctionDecl *CalleeFD);
    void inspectCallSiteEffects(const clang::CallExpr *CE, const clang::Decl *CallerDecl, std::vector<std::string> &Survivors);
    void inspectMessageSendEffects(const clang::ObjCMessageExpr *OME, const clang::Decl *CallerDecl, std::vector<std::string> &Survivors);
    void walkCallableEffects(const clang::Stmt *S, const clang::Decl *CallerDecl, std::vector<std::string> &Survivors);
    static bool exprContainsBuiltinExpect(const clang::Stmt *S);
    void walkFunctionBranches(const clang::Stmt *S, unsigned &Proven, unsigned &Hinted, unsigned &Unproven);
    void walkCallableOpaqueConstructs(const clang::Stmt *S, std::vector<std::string> &OpaqueSites);
    void auditCallableEffectsAndReport(const clang::Decl *Callable);
    void verifyAllSameFileSealedHierarchies();
    void verifyAllObjCMethodOverrideContracts();
    void verifyAllCallableEffectsAndReport();
    void verifyAllVConstexprCalls();
    void verifyAllFnEffectConversions();
    void verifyAllOpaqueCapAggregateInits();
    void verifyAllSteadyRegions();
    bool isAllowedFFIBoundaryType(clang::QualType T) const;
    void verifyExportFunctionAndEmitHeader(const clang::FunctionDecl *D);
    void checkPartitionedRecord(const clang::RecordDecl *D);
    const clang::EnumDecl *extractVVariantTagEnum(const clang::Expr *Cond, std::string &OutVariantName) const;
    void handleMonoInstantiateCall(clang::CallExpr *E);
    void recordDAGEdgeCall(clang::CallExpr *E);
    bool verifyTaskDAGAndComputeWCET(clang::SourceLocation DefaultLoc, uint32_t &OutWCET);

    // -----------------------------------------------------------------------
    // CfgDataflowChecks.cpp
    // -----------------------------------------------------------------------
    static bool isStackAllocExpr(const clang::Expr *E);
    bool canTypeCarryStackReference(clang::QualType T) const;
    void collectClosedWorldMethodImpls(
        const clang::ObjCMessageExpr *OME,
        llvm::SmallVectorImpl<const clang::ObjCMethodDecl *> &OutImpls
    ) const;
    HelperParamSummary getCallableParamSummary(const clang::Decl *Callable);
    void analyzeFunctionCFGDataflow(clang::Stmt *Body, clang::DeclContext *DC);
    void recordDspGraphForBody(const clang::Decl *OwnerDecl, const clang::Stmt *Body);
    void registerHwKernelRoot(const clang::Decl *KernelDecl, llvm::StringRef KernelName, clang::SourceLocation Loc);
    void verifyAllHwKernelsZeroDsp();
    void collectErrorReturnGraph(const clang::Stmt *S, const clang::FunctionDecl *CallerFD);
    void verifyMultiFrameErrorReturns();

    // -----------------------------------------------------------------------
    // ContainerChecks.cpp
    // -----------------------------------------------------------------------
    bool extractVVectorCapacityFromRecord(const clang::RecordDecl *RD, uint32_t &OutCap) const;
    static bool extractVBlocklistBounds(const clang::RecordDecl *RD, uint32_t &OutBlockCap, uint32_t &OutMaxBlocks);

    // -----------------------------------------------------------------------
    // SmtContractVerifier.cpp
    // -----------------------------------------------------------------------
    static bool hasContractAnnotations(const clang::FunctionDecl *FD);
    void verifyFunctionContractWithZ3(const clang::FunctionDecl *FD);
    void verifyAllContractedFunctions();
    const clang::FieldDecl *findNonFlatField(clang::QualType T) const;
    void checkFlatPayloadType(clang::QualType T, llvm::StringRef TypeName, clang::SourceLocation Loc);
    static const clang::VarDecl *extractVResultIsOkVar(const clang::Expr *Cond);
    void verifyVResultDominanceCFG(clang::Stmt *Body, clang::DeclContext *DC);
    void collectRequiredCollaboratorIvars(
        const clang::ObjCInterfaceDecl *RawID,
        llvm::SmallVectorImpl<const clang::ObjCIvarDecl *> &OutIvars
    ) const;
    void verifyCollaboratorInitMethodCFG(
        const clang::ObjCInterfaceDecl *OwnerID,
        const clang::ObjCMethodDecl *MD,
        llvm::ArrayRef<const clang::ObjCIvarDecl *> ReqIvars
    );
    void verifyAllCollaboratorClassImplementations();
    void verifyUnwiredAllocDominanceCFG(clang::Stmt *Body, clang::DeclContext *DC);
    static bool containsVAsyncReadyCall(const clang::Stmt *S);
    static bool isRawSimdIntrinsicName(llvm::StringRef Name);
    void analyzeVResultAndStackArrays(
        const clang::Stmt *S,
        llvm::StringRef EnclosingFnName,
        bool IsNoLatencyFn,
        llvm::DenseMap<const clang::VarDecl *, const clang::VarDecl *> &ActiveStackArray,
        llvm::DenseMap<const clang::VarDecl *, uint32_t> &VVectorPushCounts,
        llvm::DenseMap<const clang::VarDecl *, uint32_t> &VHashInsertCounts,
        llvm::DenseMap<const clang::VarDecl *, uint32_t> &VDmaRingCounts,
        llvm::DenseMap<const clang::VarDecl *, uint32_t> &VBlocklistPushCounts
    );
    void checkInterfaceByValueRecord(const clang::RecordDecl *D, clang::SourceLocation Loc);

    // -----------------------------------------------------------------------
    // StaticDispatchLowering.cpp
    // -----------------------------------------------------------------------
    void checkLightweightGenerics(clang::QualType T, clang::SourceLocation Loc);
    static bool hasValidSealedGenericBound(const clang::ObjCTypeParamDecl *TPD);
    static std::string mangleSelectorForSymbol(clang::Selector Sel);
    void markHeaderDirectHelperIfPresent(const clang::ObjCInterfaceDecl *ID, clang::Selector Sel);
    void collectBodyMessageSendsPostOrder(const clang::Stmt *S, llvm::StringRef IRFuncName);
    void remapMethodVarRefs(clang::Stmt *S, const llvm::DenseMap<const clang::ValueDecl *, clang::ValueDecl *> &DeclMap);
    clang::ObjCIvarDecl *findBoundedArrayIvar(clang::Expr *Coll, clang::VarDecl *ElemVD, const clang::ConstantArrayType *&OutCAT);
    clang::Stmt *buildLoweredForCollection(clang::ObjCForCollectionStmt *OFS, clang::DeclContext *DC);
    clang::FunctionDecl *synthesizeMonomorphizedBlock(clang::BlockExpr *BE, llvm::SmallVectorImpl<clang::VarDecl *> &OutCaptures);
    clang::Expr *buildMonomorphizedBlockCall(clang::CallExpr *CE, clang::FunctionDecl *BlockFD, llvm::ArrayRef<clang::VarDecl *> Captures);
    void rewriteDeclStmtBlocks(clang::DeclStmt *DS);
    clang::Expr *tryRewriteCallExpr(clang::CallExpr *CE);
    void rewriteStmtTree(clang::Stmt *S, clang::DeclContext *DC);
    void analyzeCallableBodyReadOnly(clang::Stmt *Body, clang::DeclContext *DC);

public:
    explicit VeriObjCVisitor(
        clang::ASTContext *Context,
        VeriObjCPluginOptions Opts = {},
        clang::Preprocessor *PP = nullptr
    )
        : Context(Context), Opts(Opts), PP(PP) {}

    std::vector<clang::FunctionDecl *> &getSynthesizedDefs() { return SynthesizedDefs; }
    std::vector<clang::Decl *> &getSynthesizedVarDefs() { return SynthesizedVarDefs; }

    void finalizeTranslationUnitAudits();
    void verifyAllClassExtensions();
    bool isAbstractSealedClass(const clang::ObjCInterfaceDecl *ID) const;
    void verifyAllAbstractSealedContracts();
    void lowerTopLevelDecl(clang::Decl *D);

    bool TraverseDecl(clang::Decl *D) {
        const clang::ObjCInterfaceDecl *Prev = ActiveImplInterface;
        if (D) {
            if (const auto *ImplD = llvm::dyn_cast<clang::ObjCImplementationDecl>(D)) {
                ActiveImplInterface = ImplD->getClassInterface();
            } else {
                for (const clang::DeclContext *DC = D->getLexicalDeclContext(); DC; DC = DC->getLexicalParent()) {
                    if (const auto *ImplDC = llvm::dyn_cast<clang::ObjCImplementationDecl>(DC)) {
                        ActiveImplInterface = ImplDC->getClassInterface();
                        break;
                    }
                }
            }
        }
        bool Res = clang::RecursiveASTVisitor<VeriObjCVisitor>::TraverseDecl(D);
        ActiveImplInterface = Prev;
        return Res;
    }

    bool VisitObjCImplementationDecl(clang::ObjCImplementationDecl *D);
    bool VisitDecl(clang::Decl *D);
    bool VisitVarDecl(clang::VarDecl *D);
    bool VisitSwitchStmt(clang::SwitchStmt *SS);
    bool VisitParmVarDecl(clang::ParmVarDecl *D);
    bool VisitFunctionDecl(clang::FunctionDecl *D);
    bool VisitObjCCategoryDecl(clang::ObjCCategoryDecl *D);
    bool VisitObjCCategoryImplDecl(clang::ObjCCategoryImplDecl *D);
    bool VisitObjCPropertyImplDecl(clang::ObjCPropertyImplDecl *D);
    bool VisitObjCAtTryStmt(clang::ObjCAtTryStmt *S);
    bool VisitStmtExpr(clang::StmtExpr *E);
    bool VisitObjCMethodDecl(clang::ObjCMethodDecl *D);
    bool VisitFieldDecl(clang::FieldDecl *D);
    bool VisitReturnStmt(clang::ReturnStmt *S);
    bool VisitBinaryOperator(clang::BinaryOperator *BO);
    bool VisitTypedefNameDecl(clang::TypedefNameDecl *D);
    bool VisitRecordDecl(clang::RecordDecl *D);
    bool VisitObjCInterfaceDecl(clang::ObjCInterfaceDecl *D);
    bool VisitCastExpr(clang::CastExpr *CE);
    bool VisitCallExpr(clang::CallExpr *E);
    bool VisitObjCMessageExpr(clang::ObjCMessageExpr *E);
};

} // namespace veriobjc
