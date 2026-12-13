#include "veriobjc/VeriObjCVisitor.h"

#include <clang/AST/RecordLayout.h>
#include <clang/AST/TypeLoc.h>
#include <clang/Lex/Lexer.h>
#include <clang/Lex/Preprocessor.h>
#include <llvm/Support/Path.h>
#include <llvm/Support/raw_ostream.h>
#include <algorithm>
#include <array>
#include <bitset>
#include <functional>
#include <set>

using namespace clang;

namespace veriobjc {
namespace {

bool isKnownVeriObjCAnnotation(llvm::StringRef Ann) {
    static constexpr llvm::StringRef kExactAllowed[] = {
        "objc_sealed",
        "objc_final",
        "objc_abstract",
        "objc_consumed",
        "objc_flat",
        "objc_vconstexpr",
        "objc_export",
        "objc_hw_kernel",
        "objc_nolatency",
        "objc_pure",
        "objc_cold",
        "objc_effect_alloc",
        "objc_effect_io",
        "objc_effect_blocking",
        "objc_effect_fence",
        "objc_effect_shared_retain",
        "objc_soa",
        "objc_vvariant",
        "objc_variant",
        "objc_vtrait",
        "objc_inplace_only",
        "objc_specialize",
        "objc_vresult",
        "objc_vasync_task",
        "objc_vatomic",
        "objc_opaque_cap",
        "objc_steady_begin",
        "objc_steady_end",
        "objc_partitioned",
        "veriobjc_vvector"
    };
    for (llvm::StringRef Allowed : kExactAllowed) {
        if (Ann == Allowed) return true;
    }

    static constexpr llvm::StringRef kPrefixAllowed[] = {
        "objc_pre:",
        "objc_post:",
        "objc_vflat_map:",
        "objc_vhash_flat:",
        "objc_interface_by_value:",
        "objc_vvector:",
        "objc_vbits:",
        "objc_vstream:",
        "objc_token_shift:",
        "objc_kv_arena:",
        "objc_spsc_channel:",
        "objc_vdma_ring:",
        "objc_vblocklist:"
    };
    for (llvm::StringRef Prefix : kPrefixAllowed) {
        if (Ann.starts_with(Prefix) && Ann.size() > Prefix.size()) {
            return true;
        }
    }
    return false;
}

bool isInternalContainerAnnotation(llvm::StringRef Ann) {
    static constexpr llvm::StringRef kExactInternal[] = {
        "objc_variant",
        "objc_vresult",
        "objc_vasync_task",
        "objc_vatomic",
        "objc_opaque_cap",
        "veriobjc_vvector"
    };
    for (llvm::StringRef Tag : kExactInternal) {
        if (Ann == Tag) return true;
    }

    static constexpr llvm::StringRef kPrefixInternal[] = {
        "objc_vflat_map:",
        "objc_vhash_flat:",
        "objc_interface_by_value:",
        "objc_vvector:",
        "objc_vbits:",
        "objc_vstream:",
        "objc_token_shift:",
        "objc_kv_arena:",
        "objc_spsc_channel:",
        "objc_vdma_ring:",
        "objc_vblocklist:"
    };
    for (llvm::StringRef Prefix : kPrefixInternal) {
        if (Ann.starts_with(Prefix) && Ann.size() > Prefix.size()) {
            return true;
        }
    }
    return false;
}

llvm::StringRef suggestCanonicalVeriObjCAnnotation(llvm::StringRef Raw, bool IsTypeAttr = false) {
    if (IsTypeAttr) {
        if (Raw.contains_insensitive("cold")) return "veriObjC(fn_effect(cold))";
        if (Raw.contains_insensitive("pur")) return "veriObjC(fn_effect(pure))";
        if (Raw.contains_insensitive("nolatency")) return "veriObjC(fn_effect(nolatency))";
        if (Raw.contains_insensitive("effect_io")) return "veriObjC(fn_effect(effect_io))";
        if (Raw.contains_insensitive("effect_alloc")) return "veriObjC(fn_effect(effect_alloc))";
        if (Raw.contains_insensitive("effect_blocking")) return "veriObjC(fn_effect(effect_blocking))";
        if (Raw.contains_insensitive("effect_fence")) return "veriObjC(fn_effect(effect_fence))";
        if (Raw.contains_insensitive("shared")) return "veriObjC(fn_effect(effect_shared_retain))";
        return "veriObjC(fn_effect(...))";
    }
    if (Raw.contains_insensitive("cold")) return "veriObjC(cold)";
    if (Raw.contains_insensitive("pur")) return "veriObjC(pure)";
    if (Raw.contains_insensitive("nolatency")) return "veriObjC(nolatency)";
    if (Raw.contains_insensitive("export")) return "veriObjC(export)";
    if (Raw.contains_insensitive("effect_io")) return "veriObjC(effect_io)";
    if (Raw.contains_insensitive("effect_alloc")) return "veriObjC(effect_alloc)";
    if (Raw.contains_insensitive("effect_blocking")) return "veriObjC(effect_blocking)";
    if (Raw.contains_insensitive("effect_fence")) return "veriObjC(effect_fence)";
    if (Raw.contains_insensitive("shared")) return "veriObjC(effect_shared_retain)";
    if (Raw.contains_insensitive("seal")) return "veriObjC(sealed)";
    if (Raw.contains_insensitive("final")) return "veriObjC(final)";
    if (Raw.contains_insensitive("abstract")) return "veriObjC(abstract)";
    if (Raw.contains_insensitive("flat")) return "veriObjC(flat)";
    if (Raw.contains_insensitive("consumed")) return "veriObjC(consumed)";
    if (Raw.contains_insensitive("vtrait")) return "vtrait";
    if (Raw.contains_insensitive("constexpr")) return "vconstexpr";
    if (Raw.contains_insensitive("hw_kernel")) return "veriObjC(hw_kernel)";
    if (Raw.contains_insensitive("pre")) return "veriObjC(pre(\"...\"))";
    if (Raw.contains_insensitive("post")) return "veriObjC(post(\"...\"))";
    if (Raw.contains_insensitive("partition")) return "veriObjC(partitioned)";
    if (Raw.contains_insensitive("soa")) return "veriObjC(soa)";
    if (Raw.contains_insensitive("vvariant")) return "veriObjC(vvariant)";
    if (Raw.contains_insensitive("inplace")) return "veriObjC(inplace_only)";
    if (Raw.contains_insensitive("specialize")) return "veriObjC(specialize)";
    if (Raw.contains_insensitive("steady_end")) return "veriObjC(steady_end)";
    if (Raw.contains_insensitive("steady")) return "veriObjC(steady_begin)";
    return "veriObjC(...)";
}

} // namespace

bool VeriObjCVisitor::VisitDecl(Decl *D) {
    if (!D || D->isImplicit()) return true;
    SourceManager &SM = Context->getSourceManager();

    auto getDeclName = [&]() -> std::string {
        if (const auto *ND = dyn_cast<NamedDecl>(D); ND && !ND->getNameAsString().empty()) {
            return ND->getNameAsString();
        }
        return "<anonymous>";
    };

    auto verifyAnnotationSurface = [&](SourceLocation AttrLoc, llvm::StringRef Ann, bool IsTypeAttr) {
        if (!Ann.starts_with("veriobjc_") && !Ann.starts_with("objc_")) {
            return;
        }
        SourceLocation ExpLoc = AttrLoc.isValid() ? SM.getExpansionLoc(AttrLoc) : D->getLocation();
        if (ExpLoc.isValid() && SM.isInSystemHeader(ExpLoc)) {
            return;
        }

        if (!isKnownVeriObjCAnnotation(Ann)) {
            unsigned Line = SM.getSpellingLineNumber(ExpLoc);
            unsigned Col = SM.getSpellingColumnNumber(ExpLoc);
            VERIOBJC_REPORT_CHECK(
                "VOBJC-META-012",
                ExpLoc,
                "VeriObjC Violation: Unknown VeriObjC annotation '%0' on '%1' at %2:%3; use canonical '%4' instead of raw annotate(\"...\")."
            ) << Ann << getDeclName() << Line << Col << suggestCanonicalVeriObjCAnnotation(Ann, IsTypeAttr);
            return;
        }

        // Task 7f.3 & Task 7f.6 (VOBJC-META-013 / LG-018): Kit-header macro provenance gate:
        //   1. Only `rt/include/veriobjc_runtime.h` may define private `_VERIOBJC_*`
        //      plumbing directly, and un-macro'd internal structural tags (e.g.
        //      `objc_opaque_cap`) are permitted solely inside official kit headers.
        //   2. Every macro-expanded annotation must enter user/header source via a
        //      public (non-`_`-prefixed) macro whose active `#define` at `ExpLoc`
        //      resides inside an official `rt/`/`vstd/`/`sys0/`/`hw/`/`host/` kit
        //      header (`isInRuntimeHeader(MacroDefLoc)`), preventing user macros from
        //      wrapping `veriObjC(...)` or spoofing official `*_def` macro names while
        //      allowing `vstd/` to add new public macros without compiler edits.
        llvm::StringRef ExpFile = SM.getFilename(ExpLoc);
        if (ExpFile.ends_with("veriobjc_runtime.h")) {
            return;
        }

        SourceLocation SpellLoc = SM.getSpellingLoc(AttrLoc);
        if (!AttrLoc.isMacroID() && isInternalContainerAnnotation(Ann) && isInRuntimeHeader(SpellLoc)) {
            return;
        }

        std::string NonCanonicalDesc;
        if (!AttrLoc.isMacroID()) {
            NonCanonicalDesc = Ann.str();
        } else {
            SourceLocation Cur = AttrLoc;
            SourceLocation TopMacroLoc = AttrLoc;
            while (Cur.isMacroID()) {
                TopMacroLoc = Cur;
                Cur = SM.getImmediateExpansionRange(Cur).getBegin();
            }
            llvm::StringRef TopMacro = Lexer::getImmediateMacroName(TopMacroLoc, SM, Context->getLangOpts());
            if (TopMacro.empty() || TopMacro.starts_with("_")) {
                NonCanonicalDesc = TopMacro.empty() ? Ann.str() : TopMacro.str();
            } else {
                SourceLocation MacroDefLoc;
                if (PP) {
                    MacroDefinition MDef = PP->getMacroDefinitionAtLoc(&Context->Idents.get(TopMacro), ExpLoc);
                    if (const MacroInfo *MI = MDef.getMacroInfo()) {
                        MacroDefLoc = SM.getSpellingLoc(MI->getDefinitionLoc());
                    }
                }
                if (MacroDefLoc.isInvalid() || !isInRuntimeHeader(MacroDefLoc) || !isInRuntimeHeader(SpellLoc)) {
                    NonCanonicalDesc = TopMacro.str();
                }
            }
        }

        if (!NonCanonicalDesc.empty()) {
            unsigned Line = SM.getSpellingLineNumber(ExpLoc);
            unsigned Col = SM.getSpellingColumnNumber(ExpLoc);
            VERIOBJC_REPORT_CHECK(
                "VOBJC-META-013",
                ExpLoc,
                "VeriObjC Violation: Non-canonical VeriObjC annotation spelling '%0' on '%1' at %2:%3; use canonical '%4' (and never reference private '_VERIOBJC_*' plumbing directly)."
            ) << NonCanonicalDesc << getDeclName() << Line << Col
              << suggestCanonicalVeriObjCAnnotation(Ann, IsTypeAttr);
        }
    };

    for (const auto *A : D->specific_attrs<AnnotateAttr>()) {
        if (A->isInherited()) {
            continue;
        }
        verifyAnnotationSurface(A->getLocation(), A->getAnnotation(), /*IsTypeAttr=*/false);
    }

    // Task 7u.8.2 (VOBJC-DYN-021 / LG-014): Validate veriObjC(abstract) placement
    if (hasExplicitVeriObjCAnnotation(D, "objc_abstract")) {
        SourceLocation AbsLoc = SM.getExpansionLoc(D->getLocation());
        if (AbsLoc.isValid() && !isInRuntimeHeader(AbsLoc) && !SM.isInSystemHeader(AbsLoc)) {
            unsigned Line = SM.getSpellingLineNumber(AbsLoc);
            unsigned Col  = SM.getSpellingColumnNumber(AbsLoc);
            if (const auto *MD = dyn_cast<ObjCMethodDecl>(D)) {
                llvm::StringRef Sign = MD->isInstanceMethod() ? "-" : "+";
                std::string SelStr = MD->getSelector().getAsString();
                const DeclContext *DC = MD->getDeclContext();
                if (const auto *ImplDC = dyn_cast_or_null<ObjCImplementationDecl>(DC)) {
                    llvm::StringRef Cls = ImplDC->getClassInterface() ? ImplDC->getClassInterface()->getName() : "<unknown>";
                    VERIOBJC_REPORT_CHECK(
                        "VOBJC-DYN-021",
                        AbsLoc,
                        "VeriObjC Violation: Abstract @sealed contract violated: 'veriObjC(abstract)' cannot be placed on '@implementation' method definition '%0[%1 %2]' at %3:%4."
                    ) << Sign << Cls << SelStr << Line << Col;
                } else if (const auto *CatDC = dyn_cast_or_null<ObjCCategoryDecl>(DC)) {
                    llvm::StringRef Cls = CatDC->getClassInterface() ? CatDC->getClassInterface()->getName() : "<unknown>";
                    VERIOBJC_REPORT_CHECK(
                        "VOBJC-DYN-021",
                        AbsLoc,
                        "VeriObjC Violation: Abstract @sealed contract violated: 'veriObjC(abstract)' cannot be placed on private class-extension method '%0[%1 %2]' at %3:%4."
                    ) << Sign << Cls << SelStr << Line << Col;
                } else if (const auto *OwnerID = dyn_cast_or_null<ObjCInterfaceDecl>(DC)) {
                    if (isFinalClass(OwnerID)) {
                        VERIOBJC_REPORT_CHECK(
                            "VOBJC-DYN-021",
                            AbsLoc,
                            "VeriObjC Violation: Abstract @sealed contract violated: 'veriObjC(abstract)' method '%0[%1 %2]' at %3:%4 is illegal on 'veriObjC(final)' class '%1' because final classes cannot be subclassed."
                        ) << Sign << OwnerID->getName() << SelStr << Line << Col;
                    } else if (!isSealedClass(OwnerID)) {
                        VERIOBJC_REPORT_CHECK(
                            "VOBJC-DYN-021",
                            AbsLoc,
                            "VeriObjC Violation: Abstract @sealed contract violated: 'veriObjC(abstract)' method '%0[%1 %2]' at %3:%4 requires enclosing '@interface %1' to carry 'veriObjC(sealed)'."
                        ) << Sign << OwnerID->getName() << SelStr << Line << Col;
                    }
                } else {
                    VERIOBJC_REPORT_CHECK(
                        "VOBJC-DYN-021",
                        AbsLoc,
                        "VeriObjC Violation: Abstract @sealed contract violated: 'veriObjC(abstract)' on '%0' at %1:%2 is only permitted on primary '@interface' methods of a non-final 'veriObjC(sealed)' base class."
                    ) << SelStr << Line << Col;
                }
            } else {
                VERIOBJC_REPORT_CHECK(
                    "VOBJC-DYN-021",
                    AbsLoc,
                    "VeriObjC Violation: Abstract @sealed contract violated: 'veriObjC(abstract)' on '%0' at %1:%2 is only permitted on primary '@interface' methods of a non-final 'veriObjC(sealed)' base class."
                ) << getDeclName() << Line << Col;
            }
        }
    }

    // Task 7c.2: Collect per-FileID steady-region markers, user global-storage VarDecls,
    // and all user callable bodies (including C functions placed inside @implementation).
    SourceLocation DeclExpLoc = SM.getExpansionLoc(D->getLocation());
    bool IsUserLoc = DeclExpLoc.isValid() && !isInRuntimeHeader(DeclExpLoc) && !SM.isInSystemHeader(DeclExpLoc);
    if (IsUserLoc) {
        if (const auto *TD = dyn_cast<TypedefDecl>(D)) {
            bool IsBegin = hasExplicitVeriObjCAnnotation(TD, "objc_steady_begin");
            bool IsEnd   = hasExplicitVeriObjCAnnotation(TD, "objc_steady_end");
            if ((IsBegin || IsEnd) && SeenSteadyMarkerLocs.insert(DeclExpLoc.getRawEncoding()).second) {
                SteadyRegionMarkers.push_back({DeclExpLoc, IsBegin});
            }
        } else if (const auto *VD = dyn_cast<VarDecl>(D)) {
            if (VD->hasGlobalStorage() && SeenUserGlobalVars.insert(VD).second) {
                UserGlobalStorageVars.push_back(VD);
            }
        } else if (const auto *FD = dyn_cast<FunctionDecl>(D)) {
            if (FD->doesThisDeclarationHaveABody() && SeenUserBodyCallables.insert(FD).second) {
                AllUserBodyCallables.push_back(FD);
            }
        } else if (const auto *MD = dyn_cast<ObjCMethodDecl>(D)) {
            if (MD->hasBody() && SeenUserBodyCallables.insert(MD).second) {
                AllUserBodyCallables.push_back(MD);
            }
        }
    }

    TypeSourceInfo *TSI = nullptr;
    if (const auto *TND = dyn_cast<TypedefNameDecl>(D)) {
        TSI = TND->getTypeSourceInfo();
    } else if (const auto *DD = dyn_cast<DeclaratorDecl>(D)) {
        TSI = DD->getTypeSourceInfo();
    }
    if (TSI) {
        for (TypeLoc CurTL = TSI->getTypeLoc(); !CurTL.isNull(); CurTL = CurTL.getNextTypeLoc()) {
            if (auto ATL = CurTL.getAs<AttributedTypeLoc>()) {
                if (const auto *ATA = dyn_cast_or_null<AnnotateTypeAttr>(ATL.getAttr())) {
                    verifyAnnotationSurface(ATA->getLocation(), ATA->getAnnotation(), /*IsTypeAttr=*/true);
                }
            }
        }
    }

    return true;
}
namespace {

struct NFAState {
    std::bitset<256> MatchBytes;
    int NextOnByte = -1;
    llvm::SmallVector<int, 2> Epsilons;
};

struct NFAFrag {
    int Start = -1;
    int Accept = -1;
};

class ThompsonNFAParser {
private:
    llvm::StringRef Pattern;
    size_t Pos = 0;
    std::vector<NFAState> &NFA;

    int newState() {
        NFA.push_back(NFAState{});
        return static_cast<int>(NFA.size()) - 1;
    }

    std::bitset<256> parseCharClass() {
        std::bitset<256> CharSet;
        bool Negate = (Pos < Pattern.size() && Pattern[Pos] == '^');
        if (Negate) ++Pos;

        while (Pos < Pattern.size() && Pattern[Pos] != ']') {
            uint8_t Lo = static_cast<uint8_t>(Pattern[Pos++]);
            if (Pos + 1 < Pattern.size() && Pattern[Pos] == '-' && Pattern[Pos + 1] != ']') {
                ++Pos;
                uint8_t Hi = static_cast<uint8_t>(Pattern[Pos++]);
                for (uint32_t c = Lo; c <= Hi; ++c) CharSet.set(c);
            } else {
                CharSet.set(Lo);
            }
        }
        if (Pos < Pattern.size() && Pattern[Pos] == ']') ++Pos;
        if (Negate) CharSet.flip();
        return CharSet;
    }

    std::bitset<256> parseEscape() {
        std::bitset<256> CharSet;
        char Esc = Pattern[Pos++];
        if (Esc == 'd') {
            for (uint32_t c = '0'; c <= '9'; ++c) CharSet.set(c);
        } else if (Esc == 'w') {
            for (uint32_t c = '0'; c <= '9'; ++c) CharSet.set(c);
            for (uint32_t c = 'A'; c <= 'Z'; ++c) CharSet.set(c);
            for (uint32_t c = 'a'; c <= 'z'; ++c) CharSet.set(c);
            CharSet.set('_');
        } else {
            CharSet.set(static_cast<uint8_t>(Esc));
        }
        return CharSet;
    }

    NFAFrag parseAtom() {
        if (Pos < Pattern.size() && Pattern[Pos] == '(') {
            ++Pos;
            NFAFrag Inner = parseAlt();
            if (Pos < Pattern.size() && Pattern[Pos] == ')') ++Pos;
            return Inner;
        }

        std::bitset<256> CharSet;
        if (Pos < Pattern.size() && Pattern[Pos] == '[') {
            ++Pos;
            CharSet = parseCharClass();
        } else if (Pos < Pattern.size() && Pattern[Pos] == '.') {
            ++Pos;
            CharSet.set();
        } else if (Pos + 1 < Pattern.size() && Pattern[Pos] == '\\') {
            ++Pos;
            CharSet = parseEscape();
        } else if (Pos < Pattern.size()) {
            CharSet.set(static_cast<uint8_t>(Pattern[Pos++]));
        }

        int S = newState();
        int A = newState();
        NFA[S].MatchBytes = CharSet;
        NFA[S].NextOnByte = A;
        return {S, A};
    }

    NFAFrag parseRepeat() {
        NFAFrag Base = parseAtom();
        while (Pos < Pattern.size() &&
               (Pattern[Pos] == '*' || Pattern[Pos] == '+' || Pattern[Pos] == '?')) {
            char Op = Pattern[Pos++];
            int S = newState();
            int A = newState();
            NFA[S].Epsilons.push_back(Base.Start);
            if (Op == '*' || Op == '?') NFA[S].Epsilons.push_back(A);
            if (Op == '*' || Op == '+') NFA[Base.Accept].Epsilons.push_back(Base.Start);
            NFA[Base.Accept].Epsilons.push_back(A);
            Base = {S, A};
        }
        return Base;
    }

    NFAFrag parseConcat() {
        if (Pos >= Pattern.size() || Pattern[Pos] == ')' || Pattern[Pos] == '|') {
            int S = newState();
            return {S, S};
        }
        NFAFrag Cur = parseRepeat();
        while (Pos < Pattern.size() && Pattern[Pos] != ')' && Pattern[Pos] != '|') {
            NFAFrag Next = parseRepeat();
            NFA[Cur.Accept].Epsilons.push_back(Next.Start);
            Cur.Accept = Next.Accept;
        }
        return Cur;
    }

public:
    ThompsonNFAParser(llvm::StringRef Pattern, std::vector<NFAState> &NFA)
        : Pattern(Pattern), NFA(NFA) {}

    NFAFrag parseAlt() {
        NFAFrag Left = parseConcat();
        while (Pos < Pattern.size() && Pattern[Pos] == '|') {
            ++Pos;
            NFAFrag Right = parseConcat();
            int S = newState();
            int A = newState();
            NFA[S].Epsilons.push_back(Left.Start);
            NFA[S].Epsilons.push_back(Right.Start);
            NFA[Left.Accept].Epsilons.push_back(A);
            NFA[Right.Accept].Epsilons.push_back(A);
            Left = {S, A};
        }
        return Left;
    }
};

void addEpsilonClosure(const std::vector<NFAState> &NFA, std::set<int> &StateSet) {
    llvm::SmallVector<int, 16> Work(StateSet.begin(), StateSet.end());
    while (!Work.empty()) {
        int s = Work.pop_back_val();
        for (int nxt : NFA[s].Epsilons) {
            if (StateSet.insert(nxt).second) Work.push_back(nxt);
        }
    }
}

} // namespace

bool VeriObjCVisitor::validateRegexSyntax(llvm::StringRef Pattern, SourceLocation Loc) {
    for (size_t i = 0; i < Pattern.size(); ++i) {
        bool IsBackref = (Pattern[i] == '\\' && i + 1 < Pattern.size() &&
                          Pattern[i + 1] >= '1' && Pattern[i + 1] <= '9');
        bool IsLookaround = (Pattern[i] == '(' && i + 1 < Pattern.size() && Pattern[i + 1] == '?');
        if (IsBackref || IsLookaround) {
            VERIOBJC_REPORT_CHECK(
                "VOBJC-META-007",
                Loc,
                "VeriObjC Violation: No DFA can exist for this pattern: Banned backreference or lookaround in vregex pattern '%0'. Rewrite as a pure regular expression for O(1)-per-byte DFA execution."
            ) << Pattern;
            return false;
        }
    }

    int Depth = 0;
    for (size_t i = 0; i < Pattern.size(); ++i) {
        if (Pattern[i] == '\\') { ++i; continue; }
        if (Pattern[i] == '(' && ++Depth > 8) {
            VERIOBJC_REPORT_CHECK(
                "VOBJC-META-008",
                Loc,
                "VeriObjC Violation: vregex pattern '%0' exceeds maximum group nesting depth (8) or has unbalanced parentheses."
            ) << Pattern;
            return false;
        }
        if (Pattern[i] == ')' && --Depth < 0) {
            VERIOBJC_REPORT_CHECK(
                "VOBJC-META-008",
                Loc,
                "VeriObjC Violation: vregex pattern '%0' exceeds maximum group nesting depth (8) or has unbalanced parentheses."
            ) << Pattern;
            return false;
        }
    }
    if (Depth != 0) {
        VERIOBJC_REPORT_CHECK(
            "VOBJC-META-008",
            Loc,
            "VeriObjC Violation: vregex pattern '%0' exceeds maximum group nesting depth (8) or has unbalanced parentheses."
        ) << Pattern;
        return false;
    }
    return true;
}

bool VeriObjCVisitor::compileRegexToMinimizedDFA(llvm::StringRef Pattern, SourceLocation Loc, CompiledDFA &OutDFA) {
    if (!validateRegexSyntax(Pattern, Loc)) return false;

    std::vector<NFAState> NFA;
    ThompsonNFAParser Parser(Pattern, NFA);
    NFAFrag Root = Parser.parseAlt();

    static constexpr size_t MAX_DFA_STATES = 64;
    std::vector<std::array<uint32_t, 256>> RawTrans;
    std::vector<uint8_t> RawAccept;
    std::map<std::set<int>, uint32_t> SubsetToID;
    std::vector<std::set<int>> IDToSubset;

    auto getOrAddSubset = [&](const std::set<int> &Sub) -> int32_t {
        auto It = SubsetToID.find(Sub);
        if (It != SubsetToID.end()) return static_cast<int32_t>(It->second);
        if (IDToSubset.size() >= MAX_DFA_STATES) return -1;
        uint32_t NewID = static_cast<uint32_t>(IDToSubset.size());
        SubsetToID[Sub] = NewID;
        IDToSubset.push_back(Sub);
        RawTrans.emplace_back();
        RawTrans.back().fill(0);
        RawAccept.push_back(Sub.count(Root.Accept) ? 1u : 0u);
        return static_cast<int32_t>(NewID);
    };

    getOrAddSubset(std::set<int>{}); // State 0: dead sink state
    std::set<int> StartSet = {Root.Start};
    addEpsilonClosure(NFA, StartSet);
    int32_t StartID = getOrAddSubset(StartSet);
    if (StartID < 0) return false;

    for (size_t idx = 0; idx < IDToSubset.size(); ++idx) {
        if (IDToSubset[idx].empty()) continue;
        for (uint32_t b = 0; b < 256u; ++b) {
            std::set<int> NextSet;
            for (int ns : IDToSubset[idx]) {
                if (NFA[ns].NextOnByte >= 0 && NFA[ns].MatchBytes.test(b)) {
                    NextSet.insert(NFA[ns].NextOnByte);
                }
            }
            if (!NextSet.empty()) addEpsilonClosure(NFA, NextSet);
            int32_t NextID = getOrAddSubset(NextSet);
            if (NextID < 0) {
                VERIOBJC_REPORT_CHECK(
                    "VOBJC-META-008",
                    Loc,
                    "VeriObjC Violation: vregex pattern '%0' exceeded compile-time DFA state/byte budget."
                ) << Pattern;
                return false;
            }
            RawTrans[idx][b] = static_cast<uint32_t>(NextID);
        }
    }

    uint32_t NumRaw = static_cast<uint32_t>(RawAccept.size());
    std::vector<uint32_t> ClassOf(NumRaw, 0);
    uint32_t NumClasses = 1;
    bool HasAccept = false, HasNonAccept = false;
    for (uint8_t acc : RawAccept) {
        if (acc) HasAccept = true; else HasNonAccept = true;
    }
    if (HasAccept && HasNonAccept) {
        NumClasses = 2;
        for (uint32_t s = 0; s < NumRaw; ++s) ClassOf[s] = RawAccept[s] ? 1u : 0u;
    }

    bool Changed = true;
    while (Changed) {
        Changed = false;
        std::map<std::pair<uint32_t, std::array<uint32_t, 256>>, uint32_t> SigToNewClass;
        std::vector<uint32_t> NewClassOf(NumRaw, 0);
        uint32_t NextClass = 0;
        for (uint32_t s = 0; s < NumRaw; ++s) {
            std::array<uint32_t, 256> TransClasses;
            for (uint32_t b = 0; b < 256u; ++b) TransClasses[b] = ClassOf[RawTrans[s][b]];
            auto [It, Inserted] = SigToNewClass.emplace(std::make_pair(ClassOf[s], TransClasses), NextClass);
            if (Inserted) NextClass++;
            NewClassOf[s] = It->second;
        }
        if (NextClass != NumClasses) {
            NumClasses = NextClass;
            ClassOf = std::move(NewClassOf);
            Changed = true;
        }
    }

    if (NumClasses * 256u > 4096u) {
        VERIOBJC_REPORT_CHECK(
            "VOBJC-META-008",
            Loc,
            "VeriObjC Violation: Byte budget exceeded for vregex pattern '%0' (%1 states, %2 bytes exceeds 4096-byte DFA table budget)."
        ) << Pattern << NumClasses << (NumClasses * 256u);
        return false;
    }

    OutDFA.NumStates = NumClasses;
    OutDFA.StartState = ClassOf[static_cast<uint32_t>(StartID)];
    OutDFA.Transitions.assign(static_cast<size_t>(NumClasses) * 256u, 0u);
    OutDFA.AcceptMask.assign(NumClasses, 0u);
    for (uint32_t s = 0; s < NumRaw; ++s) {
        uint32_t c = ClassOf[s];
        OutDFA.AcceptMask[c] = RawAccept[s];
        for (uint32_t b = 0; b < 256u; ++b) {
            OutDFA.Transitions[static_cast<size_t>(c) * 256u + b] = static_cast<uint8_t>(ClassOf[RawTrans[s][b]]);
        }
    }
    return true;
}

VarDecl *VeriObjCVisitor::synthesizeByteTableVar(llvm::StringRef Name, const std::vector<uint8_t> &Bytes, SourceLocation Loc) {
    DeclContext *TU = Context->getTranslationUnitDecl();
    QualType ConstUInt8Ty = Context->UnsignedCharTy.withConst();
    llvm::APInt Len(64, static_cast<uint64_t>(Bytes.size()));
    QualType ArrTy = Context->getConstantArrayType(ConstUInt8Ty, Len, nullptr, ArraySizeModifier::Normal, 0);

    VarDecl *VD = VarDecl::Create(*Context, TU, Loc, Loc, &Context->Idents.get(Name), ArrTy, nullptr, SC_Static);
    VD->addAttr(UsedAttr::CreateImplicit(*Context));

    std::vector<Expr *> Inits;
    Inits.reserve(Bytes.size());
    for (uint8_t v : Bytes) {
        Inits.push_back(IntegerLiteral::Create(*Context, llvm::APInt(8, v), Context->UnsignedCharTy, Loc));
    }
    auto *ILE = new (*Context) InitListExpr(*Context, Loc, Inits, Loc, true);
    ILE->setType(ArrTy);
    VD->setInit(ILE);
    TU->addDecl(VD);
    SynthesizedVarDefs.push_back(VD);
    return VD;
}

VarDecl *VeriObjCVisitor::getOrCreateDFAObjectVar(llvm::StringRef Pattern, SourceLocation Loc) {
    auto MemoIt = CompiledDFADecls.find(Pattern);
    if (MemoIt != CompiledDFADecls.end()) return MemoIt->second;

    CompiledDFA DFA;
    if (!compileRegexToMinimizedDFA(Pattern, Loc, DFA)) return nullptr;

    DeclContext *TU = Context->getTranslationUnitDecl();
    RecordDecl *DFAStructRD = nullptr;
    for (Decl *D : TU->decls()) {
        if (auto *RD = dyn_cast<RecordDecl>(D); RD && RD->getName() == "veriobjc_dfa" && RD->isCompleteDefinition()) {
            DFAStructRD = RD;
            break;
        }
    }
    if (!DFAStructRD) return nullptr;

    unsigned ID = DFACounter++;
    VarDecl *TransVD = synthesizeByteTableVar("__veriobjc_dfa_trans_" + std::to_string(ID), DFA.Transitions, Loc);
    VarDecl *AcceptVD = synthesizeByteTableVar("__veriobjc_dfa_accept_" + std::to_string(ID), DFA.AcceptMask, Loc);

    QualType DFAStructTy = Context->getTypeDeclType(static_cast<const TypeDecl *>(DFAStructRD)).withConst();
    std::string ObjName = "__veriobjc_dfa_obj_" + std::to_string(ID);
    VarDecl *DFAObjVD = VarDecl::Create(*Context, TU, Loc, Loc, &Context->Idents.get(ObjName), DFAStructTy, nullptr, SC_Static);
    DFAObjVD->addAttr(UsedAttr::CreateImplicit(*Context));

    QualType ConstUInt8PtrTy = Context->getPointerType(Context->UnsignedCharTy.withConst());
    Expr *ObjFields[4] = {
        buildArrayDecay(buildDeclRef(TransVD, Loc), ConstUInt8PtrTy),
        buildArrayDecay(buildDeclRef(AcceptVD, Loc), ConstUInt8PtrTy),
        IntegerLiteral::Create(*Context, llvm::APInt(32, DFA.NumStates), Context->UnsignedIntTy, Loc),
        IntegerLiteral::Create(*Context, llvm::APInt(32, DFA.StartState), Context->UnsignedIntTy, Loc)
    };
    auto *ObjILE = new (*Context) InitListExpr(*Context, Loc, ObjFields, Loc, true);
    ObjILE->setType(DFAStructTy);
    DFAObjVD->setInit(ObjILE);
    TU->addDecl(DFAObjVD);
    SynthesizedVarDefs.push_back(DFAObjVD);
    CompiledDFADecls[Pattern] = DFAObjVD;
    return DFAObjVD;
}

Expr *VeriObjCVisitor::buildLoweredVRegexMatch(CallExpr *CE) {
    if (!CE || CE->getNumArgs() < 3) return nullptr;
    const auto *SL = dyn_cast<StringLiteral>(CE->getArg(0)->IgnoreParenImpCasts());
    if (!SL) return nullptr;

    SourceLocation Loc = CE->getExprLoc();
    VarDecl *DFAObjVD = getOrCreateDFAObjectVar(SL->getString(), Loc);
    if (!DFAObjVD) return nullptr;

    FunctionDecl *MatchFD = nullptr;
    for (Decl *D : Context->getTranslationUnitDecl()->decls()) {
        if (auto *FD = dyn_cast<FunctionDecl>(D); FD && FD->getName() == "veriobjc_dfa_match") {
            MatchFD = FD;
            break;
        }
    }
    if (!MatchFD) return nullptr;

    UnaryOperator *DFAObjAddr = UnaryOperator::Create(
        *Context, buildDeclRef(DFAObjVD, Loc), UO_AddrOf,
        Context->getPointerType(DFAObjVD->getType()), VK_PRValue, OK_Ordinary, Loc, false, FPOptionsOverride()
    );
    Expr *CallArgs[3] = { DFAObjAddr, CE->getArg(1), CE->getArg(2) };
    return CallExpr::Create(
        *Context, buildFnPtrDecay(MatchFD, Loc), CallArgs, MatchFD->getReturnType(),
        VK_PRValue, CE->getRParenLoc(), FPOptionsOverride()
    );
}

bool VeriObjCVisitor::consumeFuel(VConstexprState &State, unsigned Depth) {
    if (Depth > State.MaxDepthSeen) State.MaxDepthSeen = Depth;
    if (++State.StepsUsed > VConstexprState::MAX_STEPS || Depth > VConstexprState::MAX_DEPTH) {
        State.FuelExhausted = true;
        return false;
    }
    return true;
}

bool VeriObjCVisitor::evalBinaryIntOp(BinaryOperator::Opcode Op, int64_t L, int64_t R, int64_t &OutVal) {
    switch (Op) {
        case BO_Add:  OutVal = L + R; return true;
        case BO_Sub:  OutVal = L - R; return true;
        case BO_Mul:  OutVal = L * R; return true;
        case BO_Div:  if (R == 0) return false; OutVal = L / R; return true;
        case BO_Rem:  if (R == 0) return false; OutVal = L % R; return true;
        case BO_Shl:  OutVal = L << R; return true;
        case BO_Shr:  OutVal = L >> R; return true;
        case BO_And:  OutVal = L & R; return true;
        case BO_Xor:  OutVal = L ^ R; return true;
        case BO_Or:   OutVal = L | R; return true;
        case BO_LT:   OutVal = (L < R) ? 1 : 0; return true;
        case BO_GT:   OutVal = (L > R) ? 1 : 0; return true;
        case BO_LE:   OutVal = (L <= R) ? 1 : 0; return true;
        case BO_GE:   OutVal = (L >= R) ? 1 : 0; return true;
        case BO_EQ:   OutVal = (L == R) ? 1 : 0; return true;
        case BO_NE:   OutVal = (L != R) ? 1 : 0; return true;
        case BO_LAnd: OutVal = (L && R) ? 1 : 0; return true;
        case BO_LOr:  OutVal = (L || R) ? 1 : 0; return true;
        default:      return false;
    }
}

bool VeriObjCVisitor::evalVConstexprBinaryOp(
    const BinaryOperator *BO,
    llvm::DenseMap<const VarDecl *, int64_t> &Env,
    VConstexprState &State,
    unsigned Depth,
    int64_t &OutVal
) {
    if (BO->getOpcode() == BO_Assign) {
        const auto *LHSRef = dyn_cast<DeclRefExpr>(BO->getLHS()->IgnoreParenImpCasts());
        const auto *VD = LHSRef ? dyn_cast<VarDecl>(LHSRef->getDecl()) : nullptr;
        if (!VD || !evalVConstexprExpr(BO->getRHS(), Env, State, Depth, OutVal)) return false;
        Env[VD] = OutVal;
        return true;
    }
    int64_t L = 0, R = 0;
    if (!evalVConstexprExpr(BO->getLHS(), Env, State, Depth, L)) return false;
    if (!evalVConstexprExpr(BO->getRHS(), Env, State, Depth, R)) return false;
    return evalBinaryIntOp(BO->getOpcode(), L, R, OutVal);
}

bool VeriObjCVisitor::evalVConstexprExpr(
    const Expr *E,
    llvm::DenseMap<const VarDecl *, int64_t> &Env,
    VConstexprState &State,
    unsigned Depth,
    int64_t &OutVal
) {
    if (!E || State.FuelExhausted || !consumeFuel(State, Depth)) return false;
    E = E->IgnoreParenCasts();

    if (const auto *IL = dyn_cast<IntegerLiteral>(E)) {
        OutVal = IL->getValue().getSExtValue();
        return true;
    }
    if (const auto *DRE = dyn_cast<DeclRefExpr>(E)) {
        const auto *VD = dyn_cast<VarDecl>(DRE->getDecl());
        if (!VD) return false;
        if (auto It = Env.find(VD); It != Env.end()) {
            OutVal = It->second;
            return true;
        }
        return VD->getInit() && evalVConstexprExpr(VD->getInit(), Env, State, Depth, OutVal);
    }
    if (const auto *UO = dyn_cast<UnaryOperator>(E)) {
        int64_t Sub = 0;
        if (!evalVConstexprExpr(UO->getSubExpr(), Env, State, Depth, Sub)) return false;
        switch (UO->getOpcode()) {
            case UO_Minus: OutVal = -Sub; return true;
            case UO_Plus:  OutVal = +Sub; return true;
            case UO_Not:   OutVal = ~Sub; return true;
            case UO_LNot:  OutVal = !Sub ? 1 : 0; return true;
            default:       return false;
        }
    }
    if (const auto *BO = dyn_cast<BinaryOperator>(E)) {
        return evalVConstexprBinaryOp(BO, Env, State, Depth, OutVal);
    }
    if (const auto *CE = dyn_cast<CallExpr>(E)) {
        const FunctionDecl *CalleeFD = CE->getDirectCallee();
        if (CalleeFD && hasVeriObjCAnnotation(CalleeFD, "objc_vconstexpr") && CalleeFD->hasBody()) {
            std::vector<int64_t> ArgVals;
            for (const Expr *Arg : CE->arguments()) {
                int64_t V = 0;
                if (!evalVConstexprExpr(Arg, Env, State, Depth, V)) return false;
                ArgVals.push_back(V);
            }
            return evalVConstexprCall(CalleeFD, ArgVals, State, Depth + 1, OutVal);
        }
    }
    Expr::EvalResult EvalRes;
    if (!E->isValueDependent() && E->EvaluateAsInt(EvalRes, *Context)) {
        OutVal = EvalRes.Val.getInt().getSExtValue();
        return true;
    }
    return false;
}

bool VeriObjCVisitor::evalVConstexprStmt(
    const Stmt *S,
    llvm::DenseMap<const VarDecl *, int64_t> &Env,
    VConstexprState &State,
    unsigned Depth,
    bool &HasReturned,
    int64_t &RetVal
) {
    if (!S || State.FuelExhausted || !consumeFuel(State, Depth)) return false;

    if (const auto *CS = dyn_cast<CompoundStmt>(S)) {
        for (const Stmt *Child : CS->body()) {
            if (!evalVConstexprStmt(Child, Env, State, Depth, HasReturned, RetVal)) return false;
            if (HasReturned) return true;
        }
        return true;
    }
    if (const auto *DS = dyn_cast<DeclStmt>(S)) {
        for (const Decl *D : DS->decls()) {
            const auto *VD = dyn_cast<VarDecl>(D);
            if (!VD) continue;
            int64_t InitVal = 0;
            if (VD->getInit() && !evalVConstexprExpr(VD->getInit(), Env, State, Depth, InitVal)) return false;
            Env[VD] = InitVal;
        }
        return true;
    }
    if (const auto *RS = dyn_cast<ReturnStmt>(S)) {
        if (RS->getRetValue() && !evalVConstexprExpr(RS->getRetValue(), Env, State, Depth, RetVal)) return false;
        HasReturned = true;
        return true;
    }
    if (const auto *IS = dyn_cast<IfStmt>(S)) {
        int64_t Cond = 0;
        if (!evalVConstexprExpr(IS->getCond(), Env, State, Depth, Cond)) return false;
        if (Cond != 0) return evalVConstexprStmt(IS->getThen(), Env, State, Depth, HasReturned, RetVal);
        return !IS->getElse() || evalVConstexprStmt(IS->getElse(), Env, State, Depth, HasReturned, RetVal);
    }
    if (const auto *WS = dyn_cast<WhileStmt>(S)) {
        while (true) {
            int64_t Cond = 0;
            if (!evalVConstexprExpr(WS->getCond(), Env, State, Depth, Cond)) return false;
            if (Cond == 0) return true;
            if (!evalVConstexprStmt(WS->getBody(), Env, State, Depth, HasReturned, RetVal)) return false;
            if (HasReturned) return true;
        }
    }
    if (const auto *E = dyn_cast<Expr>(S)) {
        int64_t Unused = 0;
        return evalVConstexprExpr(E, Env, State, Depth, Unused);
    }
    return false;
}

bool VeriObjCVisitor::evalVConstexprCall(
    const FunctionDecl *FD,
    const std::vector<int64_t> &Args,
    VConstexprState &State,
    unsigned Depth,
    int64_t &OutVal
) {
    State.ActiveFD = FD;
    if (!consumeFuel(State, Depth)) return false;

    auto MemoKey = std::make_pair(FD->getCanonicalDecl(), Args);
    if (auto MemoIt = VConstexprMemo.find(MemoKey); MemoIt != VConstexprMemo.end()) {
        OutVal = MemoIt->second;
        return true;
    }

    const FunctionDecl *DefFD = FD->getDefinition() ? FD->getDefinition() : FD;
    if (!DefFD->hasBody() || Args.size() != DefFD->getNumParams()) return false;

    llvm::DenseMap<const VarDecl *, int64_t> Env;
    for (size_t i = 0; i < Args.size(); ++i) Env[DefFD->getParamDecl(i)] = Args[i];

    bool HasReturned = false;
    int64_t RetVal = 0;
    if (!evalVConstexprStmt(DefFD->getBody(), Env, State, Depth, HasReturned, RetVal) || !HasReturned) {
        return false;
    }
    VConstexprMemo[MemoKey] = RetVal;
    OutVal = RetVal;
    return true;
}

bool VeriObjCVisitor::evalConstPair(const Expr *E1, const Expr *E2, int64_t &Out1, int64_t &Out2) {
    llvm::DenseMap<const VarDecl *, int64_t> EmptyEnv;
    VConstexprState S1, S2;
    return evalVConstexprExpr(E1, EmptyEnv, S1, 1, Out1) &&
           evalVConstexprExpr(E2, EmptyEnv, S2, 1, Out2);
}

Expr *VeriObjCVisitor::tryFoldVConstexprCall(CallExpr *CE, const FunctionDecl *CalleeFD) {
    if (!CalleeFD || !CalleeFD->hasBody()) return nullptr;

    std::vector<int64_t> ArgVals;
    llvm::DenseMap<const VarDecl *, int64_t> EmptyEnv;
    VConstexprState ArgState;
    for (const Expr *Arg : CE->arguments()) {
        int64_t V = 0;
        if (!evalVConstexprExpr(Arg, EmptyEnv, ArgState, 1, V) || ArgState.FuelExhausted) {
            return nullptr;
        }
        ArgVals.push_back(V);
    }

    VConstexprState EvalState;
    int64_t ResultVal = 0;
    bool Ok = evalVConstexprCall(CalleeFD, ArgVals, EvalState, 1, ResultVal);
    if (EvalState.FuelExhausted || !Ok || !CE->getType()->isIntegerType()) {
        // Defer fuel-exhaustion and missing-body diagnostics to whole-TU
        // verifyAllVConstexprCalls() in HandleTranslationUnit (Task 9.1.2c).
        return nullptr;
    }

    unsigned BitWidth = Context->getTypeSize(CE->getType());
    llvm::APInt APVal(BitWidth, static_cast<uint64_t>(ResultVal), CE->getType()->isSignedIntegerType());
    return IntegerLiteral::Create(*Context, APVal, CE->getType(), CE->getExprLoc());
}

void VeriObjCVisitor::verifyAllVConstexprCalls() {
    const SourceManager &SM = Context->getSourceManager();
    llvm::DenseSet<unsigned> CheckedLocs;

    auto auditVConstexprCallSite = [&](const CallExpr *CE, llvm::StringRef CallerDisplay) {
        if (!CE) return;
        const FunctionDecl *CalleeFD = CE->getDirectCallee();
        if (!CalleeFD || !hasVeriObjCAnnotation(CalleeFD, "objc_vconstexpr")) {
            return;
        }
        SourceLocation ExpLoc = SM.getExpansionLoc(CE->getExprLoc());
        if (ExpLoc.isInvalid() || isInRuntimeHeader(ExpLoc) || SM.isInSystemHeader(ExpLoc)) {
            return;
        }
        if (!CheckedLocs.insert(CE->getExprLoc().getRawEncoding()).second) {
            return;
        }

        if (!CalleeFD->hasBody()) {
            unsigned Line = SM.getSpellingLineNumber(ExpLoc);
            unsigned Col = SM.getSpellingColumnNumber(ExpLoc);
            VERIOBJC_REPORT_CHECK(
                "VOBJC-META-016",
                ExpLoc,
                "VeriObjC Violation: Bodyless vconstexpr call to '%0' in '%1' at %2:%3: whole-TU vconstexpr evaluation requires a statically visible function definition in the translation unit."
            ) << CalleeFD->getName() << CallerDisplay << Line << Col;
            return;
        }

        std::vector<int64_t> ArgVals;
        llvm::DenseMap<const VarDecl *, int64_t> EmptyEnv;
        VConstexprState ArgState;
        for (const Expr *Arg : CE->arguments()) {
            int64_t V = 0;
            bool ArgConst = evalVConstexprExpr(Arg, EmptyEnv, ArgState, 1, V);
            if (ArgState.FuelExhausted) {
                const FunctionDecl *BlameFD = ArgState.ActiveFD ? ArgState.ActiveFD : CalleeFD;
                VERIOBJC_REPORT_CHECK(
                    "VOBJC-META-005",
                    CE->getExprLoc(),
                    "VeriObjC Violation: Fuel exhausted: vconstexpr evaluation of '%0' exhausted compile-time fuel budget (%1 steps, depth %2)."
                ) << BlameFD->getName() << ArgState.StepsUsed << ArgState.MaxDepthSeen;
                return;
            }
            if (!ArgConst) {
                return;
            }
            ArgVals.push_back(V);
        }

        VConstexprState EvalState;
        int64_t ResultVal = 0;
        (void)evalVConstexprCall(CalleeFD, ArgVals, EvalState, 1, ResultVal);
        if (EvalState.FuelExhausted) {
            const FunctionDecl *BlameFD = EvalState.ActiveFD ? EvalState.ActiveFD : CalleeFD;
            VERIOBJC_REPORT_CHECK(
                "VOBJC-META-005",
                CE->getExprLoc(),
                "VeriObjC Violation: Fuel exhausted: vconstexpr evaluation of '%0' exhausted compile-time fuel budget (%1 steps, depth %2)."
            ) << BlameFD->getName() << EvalState.StepsUsed << EvalState.MaxDepthSeen;
        }
    };

    std::function<void(const Stmt *, llvm::StringRef)> walkStmt = [&](const Stmt *S, llvm::StringRef CallerDisplay) {
        if (!S) return;
        if (const auto *CE = dyn_cast<CallExpr>(S)) {
            auditVConstexprCallSite(CE, CallerDisplay);
        }
        for (const Stmt *Child : S->children()) {
            walkStmt(Child, CallerDisplay);
        }
    };

    for (const Decl *Callable : AuditedCallables) {
        if (!Callable || !Callable->getBody()) continue;
        std::string CallerName;
        if (const auto *FD = dyn_cast<FunctionDecl>(Callable)) {
            CallerName = FD->getNameAsString();
        } else if (const auto *MD = dyn_cast<ObjCMethodDecl>(Callable)) {
            std::string Prefix = MD->isInstanceMethod() ? "-[" : "+[";
            std::string Owner = MD->getClassInterface() ? MD->getClassInterface()->getNameAsString() : "<unknown>";
            CallerName = Prefix + Owner + " " + MD->getSelector().getAsString() + "]";
        } else {
            CallerName = "<callable>";
        }
        walkStmt(Callable->getBody(), CallerName);
    }

    if (const TranslationUnitDecl *TU = Context->getTranslationUnitDecl()) {
        for (const Decl *D : TU->decls()) {
            const auto *VD = dyn_cast<VarDecl>(D);
            if (!VD || !VD->hasInit()) continue;
            SourceLocation VLoc = SM.getExpansionLoc(VD->getLocation());
            if (VLoc.isInvalid() || isInRuntimeHeader(VLoc) || SM.isInSystemHeader(VLoc)) continue;
            std::string InitOwner = "global initializer '" + VD->getNameAsString() + "'";
            walkStmt(VD->getInit(), InitOwner);
        }
    }
}

Expr *VeriObjCVisitor::tryFoldReflectFieldCount(CallExpr *CE) {
    if (!CE || CE->getNumArgs() < 1) return nullptr;
    QualType ArgTy = CE->getArg(0)->getType();
    if (!ArgTy->isPointerType()) return nullptr;
    const auto *RT = ArgTy->getPointeeType()->getAs<RecordType>();
    const RecordDecl *RD = RT ? RT->getDecl()->getDefinition() : nullptr;
    if (!RD) return nullptr;

    uint32_t Count = 0;
    for (const FieldDecl *FD : RD->fields()) {
        (void)FD;
        Count++;
    }
    return IntegerLiteral::Create(*Context, llvm::APInt(32, Count), Context->UnsignedIntTy, CE->getExprLoc());
}

void VeriObjCVisitor::verifyStreamZipCall(CallExpr *E) {
    for (unsigned idx : {0u, 2u}) {
        QualType StreamTy = E->getArg(idx)->IgnoreParenCasts()->getType();
        if (StreamTy->isPointerType()) {
            QualType ElemTy = StreamTy->getPointeeType();
            checkFlatPayloadType(ElemTy, ElemTy.getAsString(), E->getArg(idx)->getExprLoc());
        }
    }
    int64_t W1 = 0, W2 = 0;
    if (evalConstPair(E->getArg(1), E->getArg(3), W1, W2) && W1 != W2) {
        VERIOBJC_REPORT_CHECK(
            "VOBJC-HW-001",
            E->getExprLoc(),
            "VeriObjC Violation: Stream width mismatch in zip: stream A has width %0 but stream B has width %1."
        ) << static_cast<int>(W1) << static_cast<int>(W2);
    }
}

void VeriObjCVisitor::verifyReduceLatencyCall(CallExpr *E) {
    int64_t WidthN = 0, Cycles = 0;
    if (!evalConstPair(E->getArg(0), E->getArg(1), WidthN, Cycles)) return;

    int64_t Expected = 0;
    while ((1LL << Expected) < WidthN) Expected++;
    if (Cycles != Expected) {
        VERIOBJC_REPORT_CHECK(
            "VOBJC-HW-001",
            E->getExprLoc(),
            "VeriObjC Violation: Adder tree latency mismatch: width %0 requires %1 cycles (clog2), but %2 cycles were declared."
        ) << static_cast<int>(WidthN) << static_cast<int>(Expected) << static_cast<int>(Cycles);
    }
}

llvm::StringRef VeriObjCVisitor::classifyCallEffect(const FunctionDecl *CalleeFD) {
    if (!CalleeFD) return "";
    llvm::StringRef Name = CalleeFD->getName();
    if (hasVeriObjCAnnotation(CalleeFD, "objc_effect_alloc") ||
        Name == "malloc" || Name == "calloc" || Name == "realloc") {
        return "@alloc";
    }
    if (hasVeriObjCAnnotation(CalleeFD, "objc_effect_blocking") ||
        Name == "read" || Name == "write" || Name == "recv" ||
        Name == "send" || Name == "accept" || Name == "sleep" || Name == "usleep") {
        return "@blocking";
    }
    if (hasVeriObjCAnnotation(CalleeFD, "objc_effect_shared_retain") ||
        Name == "veriobjc_shared_retain" || Name == "objc_retain") {
        return "@shared-retain";
    }
    if (hasVeriObjCAnnotation(CalleeFD, "objc_effect_io")) return "@io";
    if (hasVeriObjCAnnotation(CalleeFD, "objc_effect_fence")) return "@fence";
    return "";
}

namespace {

std::string formatCallableDisplayName(const Decl *Callable) {
    if (const auto *FD = dyn_cast_or_null<FunctionDecl>(Callable)) {
        return FD->getNameAsString();
    }
    if (const auto *MD = dyn_cast_or_null<ObjCMethodDecl>(Callable)) {
        std::string Prefix = MD->isInstanceMethod() ? "-[" : "+[";
        std::string Owner = "<unknown>";
        if (const ObjCInterfaceDecl *ID = MD->getClassInterface()) {
            Owner = ID->getNameAsString();
        } else if (const auto *PD = dyn_cast_or_null<ObjCProtocolDecl>(MD->getDeclContext())) {
            Owner = PD->getNameAsString();
        }
        return Prefix + Owner + " " + MD->getSelector().getAsString() + "]";
    }
    return "<anonymous>";
}

bool isSubclassOfInterface(const ObjCInterfaceDecl *Cand, const ObjCInterfaceDecl *Base) {
    if (!Cand || !Base) return false;
    const ObjCInterfaceDecl *BaseCanon = Base->getCanonicalDecl();
    for (const ObjCInterfaceDecl *Cur = Cand->getSuperClass(); Cur; Cur = Cur->getSuperClass()) {
        if (Cur->getCanonicalDecl() == BaseCanon) return true;
    }
    return false;
}

void collectReferencedProtocolsRecursive(
    const ObjCProtocolDecl *Proto,
    llvm::SmallVectorImpl<const ObjCProtocolDecl *> &Out,
    llvm::DenseSet<const ObjCProtocolDecl *> &Seen
) {
    if (!Proto) return;
    const ObjCProtocolDecl *Canon = Proto->getCanonicalDecl();
    if (!Seen.insert(Canon).second) return;
    const ObjCProtocolDecl *Def = Proto->getDefinition() ? Proto->getDefinition() : Proto;
    Out.push_back(Def);
    for (const ObjCProtocolDecl *Parent : Def->protocols()) {
        collectReferencedProtocolsRecursive(Parent, Out, Seen);
    }
}

struct MethodHazardSite {
    std::string Kind;    // "@alloc", "@blocking", "@shared-retain", "@io", "@fence", "@cold", "@unannotated-extern"
    std::string Detail;  // Callee or method name triggering the hazard
};

enum FnGuaranteeBit : uint32_t {
    kFnGuarNone      = 0u,
    kFnGuarNolatency = 1u << 0,
    kFnGuarPure      = 1u << 1,
};

enum FnPermissionBit : uint32_t {
    kFnPermNone         = 0u,
    kFnPermCold         = 1u << 0,
    kFnPermAlloc        = 1u << 1,
    kFnPermIo           = 1u << 2,
    kFnPermBlocking     = 1u << 3,
    kFnPermFence        = 1u << 4,
    kFnPermSharedRetain = 1u << 5,
};

struct FnEffectProfile {
    bool IsFnPtr         = false;
    bool IsQualified     = false;
    uint32_t Guarantees  = 0u; // pure => nolatency normalized
    uint32_t Permissions = 0u;
};

struct FnEffectTokenRule {
    llvm::StringRef Ann;
    uint32_t Guarantees;
    uint32_t Permissions;
};

static constexpr FnEffectTokenRule kFnEffectTokenRules[] = {
    {"objc_nolatency",            kFnGuarNolatency,               0u},
    {"objc_pure",                 kFnGuarPure | kFnGuarNolatency, 0u},
    {"objc_cold",                 0u,                             kFnPermCold},
    {"objc_effect_alloc",         0u,                             kFnPermAlloc},
    {"objc_effect_io",            0u,                             kFnPermIo},
    {"objc_effect_blocking",      0u,                             kFnPermBlocking},
    {"objc_effect_fence",         0u,                             kFnPermFence},
    {"objc_effect_shared_retain", 0u,                             kFnPermSharedRetain},
};

static constexpr std::pair<uint32_t, llvm::StringRef> kFnPermHazardTags[] = {
    {kFnPermAlloc,        "@alloc"},
    {kFnPermBlocking,     "@blocking"},
    {kFnPermSharedRetain, "@shared-retain"},
    {kFnPermIo,           "@io"},
    {kFnPermFence,        "@fence"},
};

bool classifyFnEffectToken(llvm::StringRef Ann, uint32_t &Guarantees, uint32_t &Permissions) {
    for (const FnEffectTokenRule &Rule : kFnEffectTokenRules) {
        if (Ann == Rule.Ann) {
            Guarantees  |= Rule.Guarantees;
            Permissions |= Rule.Permissions;
            return true;
        }
    }
    return false;
}

QualType peelSingleSugarStepCollectingFnEffects(
    const ASTContext &Ctx,
    QualType T,
    uint32_t &Guarantees,
    uint32_t &Permissions,
    bool &SawToken
) {
    while (!T.isNull()) {
        const Type *TP = T.getTypePtr();
        if (const auto *AT = dyn_cast<AttributedType>(TP)) {
            if (const auto *ATA = dyn_cast_or_null<AnnotateTypeAttr>(AT->getAttr())) {
                if (classifyFnEffectToken(ATA->getAnnotation(), Guarantees, Permissions)) {
                    SawToken = true;
                }
            }
            T = AT->getModifiedType();
            continue;
        }
        QualType Next = T.getSingleStepDesugaredType(Ctx);
        if (Next.isNull() || Next.getTypePtr() == TP) {
            break;
        }
        T = Next;
    }
    return T;
}

// Task 7c.1 (§1.2): Classify per-token AnnotateTypeAttr nodes on a function pointee
// QualType into guarantee and permission bitmasks, or report unqualified.
FnEffectProfile effectsAndGuaranteesFromPointee(const ASTContext &Ctx, QualType PointeeTy) {
    FnEffectProfile Out;
    bool SawToken = false;
    QualType Base = peelSingleSugarStepCollectingFnEffects(
        Ctx, PointeeTy, Out.Guarantees, Out.Permissions, SawToken);
    if (!Base.isNull() && isa<FunctionType>(Base.getTypePtr())) {
        Out.IsFnPtr = true;
        Out.IsQualified = SawToken;
    }
    return Out;
}

FnEffectProfile effectsAndGuaranteesFromFnPtrType(const ASTContext &Ctx, QualType PtrTy) {
    FnEffectProfile Out;
    uint32_t OuterG = 0u;
    uint32_t OuterP = 0u;
    bool OuterSaw = false;
    QualType BasePtr = peelSingleSugarStepCollectingFnEffects(
        Ctx, PtrTy, OuterG, OuterP, OuterSaw);
    const auto *PT = BasePtr.isNull() ? nullptr : dyn_cast<PointerType>(BasePtr.getTypePtr());
    if (!PT) {
        return Out;
    }
    Out = effectsAndGuaranteesFromPointee(Ctx, PT->getPointeeType());
    if (Out.IsFnPtr) {
        Out.Guarantees |= OuterG;
        Out.Permissions |= OuterP;
        if (OuterSaw) {
            Out.IsQualified = true;
        }
    }
    return Out;
}

FnEffectProfile resolveIndirectCalleeProfile(const ASTContext &Ctx, const Expr *CalleeExpr) {
    if (!CalleeExpr) return {};
    return effectsAndGuaranteesFromFnPtrType(Ctx, CalleeExpr->getType());
}

std::string describeIndirectExprLabel(const Expr *E) {
    if (!E) return "<fn-ptr>";
    const Expr *Cur = E->IgnoreParenImpCasts();
    if (const auto *UO = dyn_cast<UnaryOperator>(Cur);
        UO && (UO->getOpcode() == UO_Deref || UO->getOpcode() == UO_AddrOf)) {
        Cur = UO->getSubExpr()->IgnoreParenImpCasts();
    }
    if (const auto *DRE = dyn_cast<DeclRefExpr>(Cur)) {
        return DRE->getDecl()->getNameAsString();
    }
    if (const auto *ME = dyn_cast<MemberExpr>(Cur)) {
        return ME->getMemberDecl()->getNameAsString();
    }
    if (const auto *ECE = dyn_cast<ExplicitCastExpr>(Cur)) {
        return describeIndirectExprLabel(ECE->getSubExpr());
    }
    return "<fn-ptr>";
}

std::string formatFnMaskTokens(uint32_t Guarantees, uint32_t Permissions) {
    llvm::SmallVector<llvm::StringRef, 8> Toks;
    if (Guarantees & kFnGuarPure) Toks.push_back("pure");
    if (Guarantees & kFnGuarNolatency) Toks.push_back("nolatency");
    if (Permissions & kFnPermCold) Toks.push_back("cold");
    if (Permissions & kFnPermAlloc) Toks.push_back("effect_alloc");
    if (Permissions & kFnPermIo) Toks.push_back("effect_io");
    if (Permissions & kFnPermBlocking) Toks.push_back("effect_blocking");
    if (Permissions & kFnPermFence) Toks.push_back("effect_fence");
    if (Permissions & kFnPermSharedRetain) Toks.push_back("effect_shared_retain");
    if (Toks.empty()) return "{}";
    std::string Out = "{";
    for (size_t i = 0; i < Toks.size(); ++i) {
        if (i > 0) Out += ", ";
        Out += Toks[i].str();
    }
    Out += "}";
    return Out;
}

std::string formatFnEffectProfileForDiag(const FnEffectProfile &P, bool IsDecl) {
    if (!P.IsQualified) {
        return IsDecl ? "unannotated" : "unqualified";
    }
    std::string Inner = formatFnMaskTokens(P.Guarantees, P.Permissions);
    if (Inner.size() >= 2 && Inner.front() == '{' && Inner.back() == '}') {
        Inner = Inner.substr(1, Inner.size() - 2);
    }
    return (IsDecl ? "veriObjC(" : "fn_effect(") + Inner + ")";
}

llvm::StringRef primaryPermissionEffectTag(uint32_t Permissions) {
    for (const auto &[Bit, Tag] : kFnPermHazardTags) {
        if (Permissions & Bit) return Tag;
    }
    return "@cold";
}

} // namespace

void VeriObjCVisitor::inspectCallSiteEffects(const CallExpr *CE, const Decl *CallerDecl, std::vector<std::string> &Survivors) {
    const FunctionDecl *CalleeFD = CE->getDirectCallee();
    if (!CalleeFD) {
        const Expr *CalleeExpr = CE ? CE->getCallee() : nullptr;
        if (!CalleeExpr || CalleeExpr->getType()->isBlockPointerType()) return;

        FnEffectProfile CalleeProf = resolveIndirectCalleeProfile(*Context, CalleeExpr);
        if (!CalleeProf.IsFnPtr) return;

        const SourceManager &SM = Context->getSourceManager();
        SourceLocation FileLoc = SM.getFileLoc(CE->getExprLoc());
        unsigned Line = SM.getSpellingLineNumber(FileLoc);
        unsigned Col  = SM.getSpellingColumnNumber(FileLoc);
        std::string CalleeLabel = describeIndirectExprLabel(CalleeExpr);

        bool IsColdCaller = hasIntersectedRedeclAnnotation(CallerDecl, "objc_cold");
        bool IsNolatency  = hasEffectiveCallableAnnotation(CallerDecl, "objc_nolatency");
        bool IsPure       = hasEffectiveCallableAnnotation(CallerDecl, "objc_pure");
        std::string CallerName = formatCallableDisplayName(CallerDecl);

        if (!CalleeProf.IsQualified) {
            if (IsNolatency || IsPure) {
                llvm::StringRef CtxStr = IsPure ? "@pure" : "@nolatency";
                VERIOBJC_REPORT_CHECK(
                    "VOBJC-META-014",
                    FileLoc,
                    "VeriObjC Violation: Unqualified indirect call via '%0' in %1 '%2' at %3:%4; qualify the function-pointer type with 'veriObjC(fn_effect(...))'."
                ) << CalleeLabel << CtxStr << CallerName << Line << Col;
            }
            return;
        }

        for (const auto &[Bit, Label] : kFnPermHazardTags) {
            if (CalleeProf.Permissions & Bit) {
                Survivors.push_back("Line " + std::to_string(Line) + ": " + Label.str() + " (" + CalleeLabel + ")");
            }
        }

        if ((CalleeProf.Permissions & kFnPermSharedRetain) && !IsColdCaller) {
            VERIOBJC_REPORT_CHECK(
                "VOBJC-MEM-011",
                FileLoc,
                "VeriObjC Violation: @shared retain permitted only in @cold quarantine context (called '%0' outside @cold)."
            ) << CalleeLabel;
            return;
        }
        if ((CalleeProf.Permissions & kFnPermCold) && !IsColdCaller) {
            VERIOBJC_REPORT_CHECK(
                "VOBJC-MEM-006",
                FileLoc,
                "VeriObjC Violation: @cold function '%0' cannot be called from non-@cold function '%1'; mark the caller 'veriObjC(cold)'."
            ) << CalleeLabel << CallerName;
            return;
        }
        if (!IsNolatency && !IsPure) return;

        if (CalleeProf.Permissions & kFnPermBlocking) {
            VERIOBJC_REPORT_CHECK(
                "VOBJC-MEM-010",
                FileLoc,
                "VeriObjC Violation: Banned blocking I/O in @nolatency context: '%0' disrupts deterministic execution."
            ) << CalleeLabel;
        } else if (IsNolatency && (CalleeProf.Permissions & kFnPermAlloc)) {
            VERIOBJC_REPORT_CHECK(
                "VOBJC-MEM-004",
                FileLoc,
                "VeriObjC Violation: @alloc not permitted in @nolatency context: heap allocation '%0' is banned."
            ) << CalleeLabel;
        } else if (IsPure && (CalleeProf.Permissions != 0u)) {
            VERIOBJC_REPORT_CHECK(
                "VOBJC-MEM-035",
                FileLoc,
                "VeriObjC Violation: Effectful call '%0' (%1) is not permitted in a @pure context."
            ) << CalleeLabel << primaryPermissionEffectTag(CalleeProf.Permissions);
        } else if (IsPure && !(CalleeProf.Guarantees & kFnGuarPure)) {
            VERIOBJC_REPORT_CHECK(
                "VOBJC-META-014",
                FileLoc,
                "VeriObjC Violation: Unqualified indirect call via '%0' in @pure '%1' at %2:%3; '@pure' caller requires 'veriObjC(fn_effect(pure))' on '%0'."
            ) << CalleeLabel << CallerName << Line << Col;
        } else if (IsNolatency && !(CalleeProf.Guarantees & kFnGuarNolatency)) {
            VERIOBJC_REPORT_CHECK(
                "VOBJC-META-014",
                FileLoc,
                "VeriObjC Violation: Unqualified indirect call via '%0' in @nolatency '%1' at %2:%3; '@nolatency' caller requires 'veriObjC(fn_effect(nolatency))' on '%0'."
            ) << CalleeLabel << CallerName << Line << Col;
        }
        return;
    }

    llvm::StringRef Name = CalleeFD->getName();
    llvm::StringRef Eff = classifyCallEffect(CalleeFD);
    if (!Eff.empty()) {
        unsigned Line = Context->getSourceManager().getSpellingLineNumber(CE->getExprLoc());
        Survivors.push_back("Line " + std::to_string(Line) + ": " + Eff.str() + " (" + Name.str() + ")");
    }

    bool IsColdCaller = hasIntersectedRedeclAnnotation(CallerDecl, "objc_cold");
    bool IsNolatency  = hasEffectiveCallableAnnotation(CallerDecl, "objc_nolatency");
    bool IsPure       = hasEffectiveCallableAnnotation(CallerDecl, "objc_pure");
    std::string CallerName = formatCallableDisplayName(CallerDecl);

    if (Eff == "@shared-retain" && !IsColdCaller) {
        VERIOBJC_REPORT_CHECK(
            "VOBJC-MEM-011",
            CE->getExprLoc(),
            "VeriObjC Violation: @shared retain permitted only in @cold quarantine context (called '%0' outside @cold)."
        ) << Name;
        return;
    }
    if (hasVeriObjCAnnotation(CalleeFD, "objc_cold") && !IsColdCaller) {
        VERIOBJC_REPORT_CHECK(
            "VOBJC-MEM-006",
            CE->getExprLoc(),
            "VeriObjC Violation: @cold function '%0' cannot be called from non-@cold function '%1'; mark the caller 'veriObjC(cold)'."
        ) << Name << CallerName;
        return;
    }
    if (!IsNolatency && !IsPure) return;

    if (Eff == "@blocking") {
        VERIOBJC_REPORT_CHECK(
            "VOBJC-MEM-010",
            CE->getExprLoc(),
            "VeriObjC Violation: Banned blocking I/O in @nolatency context: '%0' disrupts deterministic execution."
        ) << Name;
    } else if (IsNolatency && Eff == "@alloc") {
        VERIOBJC_REPORT_CHECK(
            "VOBJC-MEM-004",
            CE->getExprLoc(),
            "VeriObjC Violation: @alloc not permitted in @nolatency context: heap allocation '%0' is banned."
        ) << Name;
    } else if (IsPure && !Eff.empty()) {
        VERIOBJC_REPORT_CHECK(
            "VOBJC-MEM-035",
            CE->getExprLoc(),
            "VeriObjC Violation: Effectful call '%0' (%1) is not permitted in a @pure context."
        ) << Name << Eff;
    } else if (Eff.empty() && !CalleeFD->hasBody() && CalleeFD->getBuiltinID() == 0 &&
               !isInRuntimeHeader(CalleeFD->getLocation()) &&
               !hasIntersectedRedeclAnnotation(CalleeFD, "objc_nolatency") &&
               !hasIntersectedRedeclAnnotation(CalleeFD, "objc_pure") &&
               !hasVeriObjCAnnotation(CalleeFD, "objc_vconstexpr")) {
        VERIOBJC_REPORT_CHECK(
            "VOBJC-MEM-007",
            CE->getExprLoc(),
            "VeriObjC Violation: Unannotated extern function '%0' defaults to @cold and cannot be called from a @nolatency context."
        ) << Name;
    }
}

void VeriObjCVisitor::inspectMessageSendEffects(const ObjCMessageExpr *OME, const Decl *CallerDecl, std::vector<std::string> &Survivors) {
    if (!OME) return;
    const ObjCInterfaceDecl *RecvCls = OME->getReceiverInterface();
    if (!RecvCls || !OME->getMethodDecl()) return;

    Selector Sel = OME->getSelector();
    bool IsInst = OME->isInstanceMessage();
    bool IsSuperSend = (OME->getReceiverKind() == ObjCMessageExpr::SuperInstance ||
                        OME->getReceiverKind() == ObjCMessageExpr::SuperClass);

    auto resolveTargetOnClass = [&](const ObjCInterfaceDecl *StartCls,
                                    Selector TargetSel,
                                    bool TargetIsInst,
                                    const ObjCInterfaceDecl *&OutOwner,
                                    const ObjCMethodDecl *&OutIfaceMD,
                                    const ObjCMethodDecl *&OutImplMD) -> bool {
        for (const ObjCInterfaceDecl *Cur = StartCls; Cur; Cur = Cur->getSuperClass()) {
            const ObjCInterfaceDecl *Def = Cur->getDefinition() ? Cur->getDefinition() : Cur;
            const ObjCImplementationDecl *Impl = KnownImplementations.lookup(Def->getCanonicalDecl());
            const ObjCMethodDecl *ImplMD = Impl ? Impl->getMethod(TargetSel, TargetIsInst) : nullptr;
            const ObjCMethodDecl *IfaceMD = findDeclaredMethodOnClassOrExtension(Def, TargetSel, TargetIsInst);
            if (ImplMD || IfaceMD) {
                OutOwner = Def;
                OutIfaceMD = IfaceMD;
                OutImplMD = ImplMD;
                return true;
            }
        }
        return false;
    };

    struct ResolvedMethodTarget {
        const ObjCInterfaceDecl *Owner = nullptr;
        const ObjCMethodDecl *IfaceMD = nullptr;
        const ObjCMethodDecl *ImplMD = nullptr;
    };

    auto collectTargetsForSend = [&](const ObjCMessageExpr *SendExpr,
                                     llvm::SmallVectorImpl<ResolvedMethodTarget> &OutTargets) {
        const ObjCInterfaceDecl *SendRecv = SendExpr->getReceiverInterface();
        if (!SendRecv) return;
        Selector SendSel = SendExpr->getSelector();
        bool SendInst = SendExpr->isInstanceMessage();
        bool SendSuper = (SendExpr->getReceiverKind() == ObjCMessageExpr::SuperInstance ||
                          SendExpr->getReceiverKind() == ObjCMessageExpr::SuperClass);
        llvm::SmallVector<const ObjCInterfaceDecl *, 8> CandClasses;
        CandClasses.push_back(SendRecv);
        if (!SendSuper && !isFinalClass(SendRecv) && !isPrivateExtensionMessageSend(SendExpr)) {
            for (const ObjCInterfaceDecl *KnownID : KnownInterfaces) {
                if (isSubclassOfInterface(KnownID, SendRecv)) {
                    CandClasses.push_back(KnownID);
                }
            }
        }

        llvm::DenseSet<const ObjCInterfaceDecl *> SeenOwners;
        for (const ObjCInterfaceDecl *Cand : CandClasses) {
            const ObjCInterfaceDecl *Owner = nullptr;
            const ObjCMethodDecl *IfaceMD = nullptr;
            const ObjCMethodDecl *ImplMD = nullptr;
            if (!resolveTargetOnClass(Cand, SendSel, SendInst, Owner, IfaceMD, ImplMD)) continue;
            if (!SeenOwners.insert(Owner->getCanonicalDecl()).second) continue;
            OutTargets.push_back({Owner, IfaceMD, ImplMD});
        }
    };

    llvm::SmallVector<ResolvedMethodTarget, 8> Targets;
    if (IsSuperSend) {
        const ObjCInterfaceDecl *Owner = nullptr;
        const ObjCMethodDecl *IfaceMD = nullptr;
        const ObjCMethodDecl *ImplMD = nullptr;
        if (resolveTargetOnClass(RecvCls, Sel, IsInst, Owner, IfaceMD, ImplMD)) {
            Targets.push_back({Owner, IfaceMD, ImplMD});
        }
    } else {
        collectTargetsForSend(OME, Targets);
    }

    auto collectTargetHazards = [&](const ResolvedMethodTarget &Tgt,
                                    llvm::SmallVectorImpl<MethodHazardSite> &Hazards) {
        auto addHazard = [&](llvm::StringRef Kind, llvm::StringRef Detail) {
            for (const MethodHazardSite &Existing : Hazards) {
                if (Existing.Kind == Kind) return;
            }
            Hazards.push_back({Kind.str(), Detail.str()});
        };

        const ObjCMethodDecl *PrimaryMD = Tgt.ImplMD ? Tgt.ImplMD : Tgt.IfaceMD;
        if (!PrimaryMD) return;
        if (isInRuntimeHeader(PrimaryMD->getLocation()) ||
            (Tgt.IfaceMD && isInRuntimeHeader(Tgt.IfaceMD->getLocation()))) {
            return;
        }

        std::string TargetDisp = (IsInst ? "-[" : "+[") + Tgt.Owner->getNameAsString() +
                                 " " + Sel.getAsString() + "]";

        if (hasEffectiveCallableAnnotation(PrimaryMD, "objc_cold")) {
            addHazard("@cold", TargetDisp);
        }
        if (hasEffectiveCallableAnnotation(PrimaryMD, "objc_effect_alloc")) {
            addHazard("@alloc", TargetDisp);
        }
        if (hasEffectiveCallableAnnotation(PrimaryMD, "objc_effect_blocking")) {
            addHazard("@blocking", TargetDisp);
        }
        if (hasEffectiveCallableAnnotation(PrimaryMD, "objc_effect_shared_retain")) {
            addHazard("@shared-retain", TargetDisp);
        }
        if (hasEffectiveCallableAnnotation(PrimaryMD, "objc_effect_io")) {
            addHazard("@io", TargetDisp);
        }
        if (hasEffectiveCallableAnnotation(PrimaryMD, "objc_effect_fence")) {
            addHazard("@fence", TargetDisp);
        }

        if (!Tgt.ImplMD || !Tgt.ImplMD->hasBody()) {
            if (!isAbstractMethod(Tgt.IfaceMD) &&
                !hasEffectiveCallableAnnotation(PrimaryMD, "objc_nolatency") &&
                !hasEffectiveCallableAnnotation(PrimaryMD, "objc_pure")) {
                addHazard("@unannotated-extern", TargetDisp);
            }
            return;
        }

        llvm::DenseSet<const Decl *> Visited;
        Visited.insert(Tgt.ImplMD->getCanonicalDecl());

        std::function<void(const Stmt *)> walkTransitiveStmt = [&](const Stmt *S) {
            if (!S) return;
            if (const auto *CE = dyn_cast<CallExpr>(S)) {
                if (const FunctionDecl *CalleeFD = CE->getDirectCallee()) {
                    llvm::StringRef Eff = classifyCallEffect(CalleeFD);
                    if (!Eff.empty()) {
                        addHazard(Eff, CalleeFD->getName());
                    }
                    if (hasVeriObjCAnnotation(CalleeFD, "objc_cold")) {
                        addHazard("@cold", CalleeFD->getName());
                    }
                    if (Eff.empty() && !CalleeFD->hasBody() && CalleeFD->getBuiltinID() == 0 &&
                        !isInRuntimeHeader(CalleeFD->getLocation()) &&
                        !hasIntersectedRedeclAnnotation(CalleeFD, "objc_nolatency") &&
                        !hasIntersectedRedeclAnnotation(CalleeFD, "objc_pure") &&
                        !hasVeriObjCAnnotation(CalleeFD, "objc_vconstexpr")) {
                        addHazard("@unannotated-extern", CalleeFD->getName());
                    }
                    const FunctionDecl *BodyFD = nullptr;
                    if (CalleeFD->hasBody(BodyFD) && BodyFD &&
                        !isInRuntimeHeader(BodyFD->getLocation()) &&
                        Visited.insert(BodyFD->getCanonicalDecl()).second) {
                        walkTransitiveStmt(BodyFD->getBody());
                    }
                } else if (const Expr *IndCallee = CE->getCallee();
                           IndCallee && !IndCallee->getType()->isBlockPointerType()) {
                    FnEffectProfile IndProf = resolveIndirectCalleeProfile(*Context, IndCallee);
                    if (IndProf.IsFnPtr) {
                        std::string IndLabel = describeIndirectExprLabel(IndCallee);
                        if (!IndProf.IsQualified) {
                            addHazard("@unannotated-extern", IndLabel);
                        } else {
                            if (IndProf.Permissions & kFnPermCold) addHazard("@cold", IndLabel);
                            for (const auto &[Bit, Label] : kFnPermHazardTags) {
                                if (IndProf.Permissions & Bit) addHazard(Label, IndLabel);
                            }
                            if (!(IndProf.Guarantees & kFnGuarNolatency)) {
                                addHazard("@unannotated-extern", IndLabel);
                            }
                        }
                    }
                }
            } else if (const auto *InnerOME = dyn_cast<ObjCMessageExpr>(S)) {
                llvm::SmallVector<ResolvedMethodTarget, 4> InnerTargets;
                collectTargetsForSend(InnerOME, InnerTargets);
                for (const ResolvedMethodTarget &IT : InnerTargets) {
                    const ObjCMethodDecl *IP = IT.ImplMD ? IT.ImplMD : IT.IfaceMD;
                    if (!IP || isInRuntimeHeader(IP->getLocation())) continue;
                    std::string IDisp = formatCallableDisplayName(IP);
                    if (hasEffectiveCallableAnnotation(IP, "objc_cold")) addHazard("@cold", IDisp);
                    if (hasEffectiveCallableAnnotation(IP, "objc_effect_alloc")) addHazard("@alloc", IDisp);
                    if (hasEffectiveCallableAnnotation(IP, "objc_effect_blocking")) addHazard("@blocking", IDisp);
                    if (hasEffectiveCallableAnnotation(IP, "objc_effect_shared_retain")) addHazard("@shared-retain", IDisp);
                    if (hasEffectiveCallableAnnotation(IP, "objc_effect_io")) addHazard("@io", IDisp);
                    if (hasEffectiveCallableAnnotation(IP, "objc_effect_fence")) addHazard("@fence", IDisp);
                    if (IT.ImplMD && IT.ImplMD->hasBody()) {
                        if (Visited.insert(IT.ImplMD->getCanonicalDecl()).second) {
                            walkTransitiveStmt(IT.ImplMD->getBody());
                        }
                    } else if (!isAbstractMethod(IT.IfaceMD) &&
                               !hasEffectiveCallableAnnotation(IP, "objc_nolatency") &&
                               !hasEffectiveCallableAnnotation(IP, "objc_pure")) {
                        addHazard("@unannotated-extern", IDisp);
                    }
                }
            }
            for (const Stmt *Child : S->children()) {
                walkTransitiveStmt(Child);
            }
        };

        walkTransitiveStmt(Tgt.ImplMD->getBody());
    };

    const SourceManager &SM = Context->getSourceManager();
    SourceLocation SendLoc = OME->getExprLoc();
    unsigned Line = SM.getSpellingLineNumber(SendLoc);
    unsigned Col = SM.getSpellingColumnNumber(SendLoc);

    bool IsColdCaller = hasIntersectedRedeclAnnotation(CallerDecl, "objc_cold");
    bool IsNolatency  = hasEffectiveCallableAnnotation(CallerDecl, "objc_nolatency");
    bool IsPure       = hasEffectiveCallableAnnotation(CallerDecl, "objc_pure");

    std::string CallerName = formatCallableDisplayName(CallerDecl);
    llvm::StringRef CallerKind = isa<ObjCMethodDecl>(CallerDecl) ? "method" : "function";
    std::string CallerCtx = IsPure ? ("@pure " + CallerKind.str())
                          : (IsNolatency ? ("@nolatency " + CallerKind.str())
                                         : ("non-@cold " + CallerKind.str()));
    llvm::StringRef SignPrefix = IsInst ? "-" : "+";
    std::string SelStr = Sel.getAsString();

    for (const ResolvedMethodTarget &Tgt : Targets) {
        llvm::SmallVector<MethodHazardSite, 4> Hazards;
        collectTargetHazards(Tgt, Hazards);
        std::string TgtDisp = (IsInst ? "-[" : "+[") + Tgt.Owner->getNameAsString() + " " + SelStr + "]";

        for (const MethodHazardSite &H : Hazards) {
            if (H.Kind == "@alloc" || H.Kind == "@blocking" || H.Kind == "@shared-retain" ||
                H.Kind == "@io" || H.Kind == "@fence") {
                Survivors.push_back("Line " + std::to_string(Line) + ": " + H.Kind + " (" + TgtDisp + ")");
            }

            bool Violated = false;
            if (!IsColdCaller && (H.Kind == "@shared-retain" || H.Kind == "@cold")) {
                Violated = true;
            } else if (IsNolatency &&
                       (H.Kind == "@blocking" || H.Kind == "@alloc" || H.Kind == "@unannotated-extern")) {
                Violated = true;
            } else if (IsPure &&
                       (H.Kind == "@blocking" || H.Kind == "@alloc" || H.Kind == "@shared-retain" ||
                        H.Kind == "@io" || H.Kind == "@fence" || H.Kind == "@unannotated-extern")) {
                Violated = true;
            }

            if (Violated) {
                VERIOBJC_REPORT_CHECK(
                    "VOBJC-MEM-031",
                    SendLoc,
                    "VeriObjC Violation: Sealed message send '[%0 %1]' in %2 '%3' at %4:%5 can dispatch to '%6[%7 %1]', which performs %8 ('%9')."
                ) << RecvCls->getName() << SelStr << CallerCtx << CallerName
                  << Line << Col << SignPrefix << Tgt.Owner->getName() << H.Kind << H.Detail;
            }
        }
    }
}

void VeriObjCVisitor::walkCallableEffects(const Stmt *S, const Decl *CallerDecl, std::vector<std::string> &Survivors) {
    if (!S) return;
    if (const auto *CE = dyn_cast<CallExpr>(S)) {
        inspectCallSiteEffects(CE, CallerDecl, Survivors);
    } else if (const auto *OME = dyn_cast<ObjCMessageExpr>(S)) {
        inspectMessageSendEffects(OME, CallerDecl, Survivors);
    }
    for (const Stmt *Child : S->children()) {
        walkCallableEffects(Child, CallerDecl, Survivors);
    }
}

bool VeriObjCVisitor::exprContainsBuiltinExpect(const Stmt *S) {
    if (!S) return false;
    if (const auto *CE = dyn_cast<CallExpr>(S)) {
        if (const FunctionDecl *Callee = CE->getDirectCallee()) {
            if (Callee->getName() == "__builtin_expect") return true;
        }
    }
    for (const Stmt *Child : S->children()) {
        if (exprContainsBuiltinExpect(Child)) return true;
    }
    return false;
}

void VeriObjCVisitor::walkFunctionBranches(const Stmt *S, unsigned &Proven, unsigned &Hinted, unsigned &Unproven) {
    if (!S) return;
    if (const auto *IS = dyn_cast<IfStmt>(S)) {
        const Expr *Cond = IS->getCond();
        bool BoolVal = false;
        if (Cond && Cond->IgnoreParenImpCasts()->EvaluateAsBooleanCondition(BoolVal, *Context)) {
            ++Proven;
        } else if (exprContainsBuiltinExpect(Cond)) {
            ++Hinted;
        } else {
            ++Unproven;
        }
    }
    for (const Stmt *Child : S->children()) {
        walkFunctionBranches(Child, Proven, Hinted, Unproven);
    }
}

void VeriObjCVisitor::walkCallableOpaqueConstructs(const Stmt *S, std::vector<std::string> &OpaqueSites) {
    if (!S) return;
    const SourceManager &SM = Context->getSourceManager();

    if (const auto *AS = dyn_cast<AsmStmt>(S)) {
        unsigned Line = SM.getSpellingLineNumber(SM.getFileLoc(AS->getAsmLoc()));
        OpaqueSites.push_back("Line " + std::to_string(Line) + ": @inline-asm (asm)");
    } else if (const auto *VAE = dyn_cast<VAArgExpr>(S)) {
        unsigned Line = SM.getSpellingLineNumber(SM.getFileLoc(VAE->getExprLoc()));
        OpaqueSites.push_back("Line " + std::to_string(Line) + ": @va-arg (" + VAE->getType().getAsString() + ")");
    } else if (const auto *UO = dyn_cast<UnaryOperator>(S); UO && UO->getOpcode() == UO_AddrOf) {
        if (const auto *IVR = dyn_cast<ObjCIvarRefExpr>(UO->getSubExpr()->IgnoreParenCasts());
            IVR && isRequiredCollaboratorIvar(IVR->getDecl())) {
            unsigned Line = SM.getSpellingLineNumber(SM.getFileLoc(UO->getOperatorLoc()));
            OpaqueSites.push_back(
                "Line " + std::to_string(Line) + ": @opaque-ivar-addr (&self->" +
                IVR->getDecl()->getNameAsString() + ")"
            );
        }
    } else if (const auto *CE = dyn_cast<CallExpr>(S)) {
        unsigned Line = SM.getSpellingLineNumber(SM.getFileLoc(CE->getExprLoc()));
        if (const FunctionDecl *CalleeFD = CE->getDirectCallee()) {
            if (!CalleeFD->hasBody() && CalleeFD->getBuiltinID() == 0 &&
                !isInRuntimeHeader(CalleeFD->getLocation())) {
                OpaqueSites.push_back(
                    "Line " + std::to_string(Line) + ": @bodyless-extern (" + CalleeFD->getNameAsString() + ")"
                );
            }
        } else if (const Expr *CalleeExpr = CE->getCallee();
                   CalleeExpr && !CalleeExpr->getType()->isBlockPointerType()) {
            FnEffectProfile Prof = resolveIndirectCalleeProfile(*Context, CalleeExpr);
            if (Prof.IsFnPtr && !Prof.IsQualified) {
                OpaqueSites.push_back(
                    "Line " + std::to_string(Line) + ": @unqualified-indirect-call (" +
                    describeIndirectExprLabel(CalleeExpr) + ")"
                );
            }
        }
    } else if (const auto *OME = dyn_cast<ObjCMessageExpr>(S)) {
        const ObjCInterfaceDecl *RecvCls = OME->getReceiverInterface();
        if (RecvCls && OME->getMethodDecl()) {
            Selector Sel = OME->getSelector();
            bool IsInst = OME->isInstanceMessage();
            bool IsSuperSend = (OME->getReceiverKind() == ObjCMessageExpr::SuperInstance ||
                                OME->getReceiverKind() == ObjCMessageExpr::SuperClass);
            llvm::SmallVector<const ObjCInterfaceDecl *, 8> CandClasses;
            CandClasses.push_back(RecvCls);
            if (!IsSuperSend && !isFinalClass(RecvCls) && !isPrivateExtensionMessageSend(OME)) {
                for (const ObjCInterfaceDecl *KnownID : KnownInterfaces) {
                    if (isSubclassOfInterface(KnownID, RecvCls)) {
                        CandClasses.push_back(KnownID);
                    }
                }
            }
            unsigned Line = SM.getSpellingLineNumber(SM.getFileLoc(OME->getExprLoc()));
            llvm::DenseSet<const ObjCInterfaceDecl *> SeenOwners;
            for (const ObjCInterfaceDecl *Cand : CandClasses) {
                for (const ObjCInterfaceDecl *Cur = Cand; Cur; Cur = Cur->getSuperClass()) {
                    const ObjCInterfaceDecl *Def = Cur->getDefinition() ? Cur->getDefinition() : Cur;
                    const ObjCImplementationDecl *Impl = KnownImplementations.lookup(Def->getCanonicalDecl());
                    const ObjCMethodDecl *ImplMD = Impl ? Impl->getMethod(Sel, IsInst) : nullptr;
                    const ObjCMethodDecl *IfaceMD = findDeclaredMethodOnClassOrExtension(Def, Sel, IsInst);
                    if (!ImplMD && !IfaceMD) continue;
                    if (SeenOwners.insert(Def->getCanonicalDecl()).second) {
                        const ObjCMethodDecl *Primary = ImplMD ? ImplMD : IfaceMD;
                        bool HasClosedSealedContract =
                            (isSealedClass(Def) || isFinalClass(Def)) &&
                            IfaceMD != nullptr &&
                            hasAnyCallableEffectOrGuaranteeAnnotation(IfaceMD);
                        if (Primary && !isInRuntimeHeader(Primary->getLocation()) &&
                            !hasVeriObjCAnnotation(Primary, "objc_abstract") &&
                            (!ImplMD || !ImplMD->hasBody()) && !HasClosedSealedContract) {
                            std::string Disp = (IsInst ? "-[" : "+[") + Def->getNameAsString() +
                                               " " + Sel.getAsString() + "]";
                            OpaqueSites.push_back("Line " + std::to_string(Line) + ": @bodyless-method (" + Disp + ")");
                        }
                    }
                    break;
                }
            }
        }
    }

    for (const Stmt *Child : S->children()) {
        walkCallableOpaqueConstructs(Child, OpaqueSites);
    }
}

void VeriObjCVisitor::auditCallableEffectsAndReport(const Decl *Callable) {
    if (!Callable) return;
    const Stmt *Body = Callable->getBody();
    if (!Body) return;

    bool HadPriorError = Context->getDiagnostics().hasErrorOccurred();
    std::vector<std::string> Survivors;
    walkCallableEffects(Body, Callable, Survivors);
    if (Context->getDiagnostics().hasErrorOccurred() || HadPriorError) {
        if (Opts.EmitOpaqueReport && !Callable->isInvalidDecl()) {
            std::vector<std::string> OpaqueSites;
            walkCallableOpaqueConstructs(Body, OpaqueSites);
            if (!OpaqueSites.empty()) {
                std::string DisplayName = formatCallableDisplayName(Callable);
                for (const std::string &Site : OpaqueSites) {
                    llvm::errs() << "[VeriObjC --opaque-report] Function: " << DisplayName
                                 << " | " << Site << "\n";
                }
            }
        }
        return;
    }

    std::string DisplayName = formatCallableDisplayName(Callable);
    if (Opts.EmitEffectsReport) {
        if (Survivors.empty()) {
            llvm::errs() << "[VeriObjC --effects-report] Function: " << DisplayName
                         << " | Survivors: 0 (effect-free)\n";
        } else {
            for (const std::string &Entry : Survivors) {
                llvm::errs() << "[VeriObjC --effects-report] Function: " << DisplayName
                             << " | " << Entry << "\n";
            }
        }
    }

    if (Opts.EmitOpaqueReport) {
        std::vector<std::string> OpaqueSites;
        walkCallableOpaqueConstructs(Body, OpaqueSites);
        if (OpaqueSites.empty()) {
            llvm::errs() << "[VeriObjC --opaque-report] Function: " << DisplayName
                         << " | Opaque: 0 (fully-analyzed)\n";
        } else {
            for (const std::string &Site : OpaqueSites) {
                llvm::errs() << "[VeriObjC --opaque-report] Function: " << DisplayName
                             << " | " << Site << "\n";
            }
        }
    }

    if (Opts.EmitBranchReport &&
        (hasEffectiveCallableAnnotation(Callable, "objc_nolatency") ||
         hasEffectiveCallableAnnotation(Callable, "objc_pure"))) {
        unsigned Proven = 0, Hinted = 0, Unproven = 0;
        walkFunctionBranches(Body, Proven, Hinted, Unproven);
        llvm::errs() << "[VeriObjC --branch-report] Function: " << DisplayName
                     << " | Proven: " << Proven
                     << " | Hinted: " << Hinted
                     << " | Unproven: " << Unproven << "\n";
    }
}

void VeriObjCVisitor::verifyAllFnEffectConversions() {
    const SourceManager &SM = Context->getSourceManager();
    llvm::DenseSet<uint64_t> EmittedConvDiags;

    static constexpr std::pair<llvm::StringRef, uint32_t> kCallablePermAnns[] = {
        {"objc_cold",                 kFnPermCold},
        {"objc_effect_alloc",         kFnPermAlloc},
        {"objc_effect_io",            kFnPermIo},
        {"objc_effect_blocking",      kFnPermBlocking},
        {"objc_effect_fence",         kFnPermFence},
        {"objc_effect_shared_retain", kFnPermSharedRetain},
    };

    auto extractCallableProfile = [&](const Decl *Callable) -> FnEffectProfile {
        FnEffectProfile Out;
        if (!Callable) return Out;
        Out.IsFnPtr = true;

        for (const auto &[AnnName, Bit] : kCallablePermAnns) {
            if (hasEffectiveCallableAnnotation(Callable, AnnName)) {
                Out.Permissions |= Bit;
            }
        }
        if (const auto *FD = dyn_cast<FunctionDecl>(Callable)) {
            llvm::StringRef Name = FD->getName();
            if (Name == "malloc" || Name == "calloc" || Name == "realloc") {
                Out.Permissions |= kFnPermAlloc;
            } else if (Name == "read" || Name == "write" || Name == "recv" ||
                       Name == "send" || Name == "accept" || Name == "sleep" || Name == "usleep") {
                Out.Permissions |= kFnPermBlocking;
            } else if (Name == "veriobjc_shared_retain" || Name == "objc_retain") {
                Out.Permissions |= kFnPermSharedRetain;
            }
        }

        if (hasIntersectedRedeclAnnotation(Callable, "objc_nolatency")) {
            Out.Guarantees |= kFnGuarNolatency;
        }
        if (hasIntersectedRedeclAnnotation(Callable, "objc_pure") ||
            hasVeriObjCAnnotation(Callable, "objc_vconstexpr")) {
            Out.Guarantees |= (kFnGuarPure | kFnGuarNolatency);
        }

        Out.IsQualified = (Out.Guarantees != 0u || Out.Permissions != 0u);
        return Out;
    };

    std::function<void(QualType, const Expr *, llvm::StringRef)> checkConversion =
        [&](QualType DstTy, const Expr *SrcExpr, llvm::StringRef EnclosingName) {
            if (DstTy.isNull() || !SrcExpr) return;
            FnEffectProfile DstProf = effectsAndGuaranteesFromFnPtrType(*Context, DstTy);
            if (!DstProf.IsFnPtr || !DstProf.IsQualified) return;

            const Expr *Peeled = SrcExpr->IgnoreParens();
            if (Peeled->isNullPointerConstant(*Context, Expr::NPC_ValueDependentIsNull) != Expr::NPCK_NotNull) {
                return;
            }
            if (const auto *ACO = dyn_cast<AbstractConditionalOperator>(Peeled)) {
                checkConversion(DstTy, ACO->getTrueExpr(), EnclosingName);
                checkConversion(DstTy, ACO->getFalseExpr(), EnclosingName);
                return;
            }
            if (const auto *ECE = dyn_cast<ExplicitCastExpr>(Peeled)) {
                checkConversion(DstTy, ECE->getSubExpr(), EnclosingName);
                return;
            }

            FnEffectProfile SrcProf;
            std::string SrcLabel;
            bool SrcIsDecl = false;

            const Expr *Core = Peeled->IgnoreParenImpCasts();
            if (const auto *UO = dyn_cast<UnaryOperator>(Core); UO && UO->getOpcode() == UO_AddrOf) {
                Core = UO->getSubExpr()->IgnoreParenImpCasts();
            }

            if (const auto *DRE = dyn_cast<DeclRefExpr>(Core);
                DRE && isa<FunctionDecl>(DRE->getDecl())) {
                const auto *FD = cast<FunctionDecl>(DRE->getDecl());
                SrcProf   = extractCallableProfile(FD);
                SrcLabel  = FD->getNameAsString();
                SrcIsDecl = true;
            } else {
                SrcProf   = resolveIndirectCalleeProfile(*Context, Peeled);
                SrcLabel  = describeIndirectExprLabel(Peeled);
                SrcIsDecl = false;
            }

            bool PermsOk = (SrcProf.Permissions & ~DstProf.Permissions) == 0u;
            bool GuarsOk = (DstProf.Guarantees & ~SrcProf.Guarantees) == 0u;
            if (SrcProf.IsQualified && PermsOk && GuarsOk) {
                return;
            }

            SourceLocation FileLoc = SM.getFileLoc(Peeled->getExprLoc());
            uint64_t DedupKey =
                (static_cast<uint64_t>(FileLoc.getRawEncoding()) << 32) ^
                static_cast<uint64_t>((DstProf.Guarantees << 16) | DstProf.Permissions);
            if (!EmittedConvDiags.insert(DedupKey).second) {
                return;
            }

            unsigned Line = SM.getSpellingLineNumber(FileLoc);
            unsigned Col  = SM.getSpellingColumnNumber(FileLoc);
            std::string SrcDesc  = formatFnEffectProfileForDiag(SrcProf, SrcIsDecl);
            std::string DstDesc  = formatFnEffectProfileForDiag(DstProf, /*IsDecl=*/false);
            std::string ReqPerms = formatFnMaskTokens(0u, DstProf.Permissions);
            std::string ReqGuars = formatFnMaskTokens(DstProf.Guarantees, 0u);

            VERIOBJC_REPORT_CHECK(
                "VOBJC-META-015",
                FileLoc,
                "VeriObjC Violation: Incompatible function-effect conversion of '%0' (%1) to '%2' (%3) in '%4' at %5:%6; target requires permissions <= %7 and guarantees >= %8."
            ) << SrcLabel << SrcDesc << DstTy.getAsString() << DstDesc
              << EnclosingName << Line << Col << ReqPerms << ReqGuars;
        };

    auto checkInitListExpr = [&](const InitListExpr *ILE, llvm::StringRef EnclosingName) {
        if (!ILE) return;
        const InitListExpr *SemILE = ILE->isSemanticForm() ? ILE : ILE->getSemanticForm();
        if (!SemILE) SemILE = ILE;

        QualType AggTy = SemILE->getType();
        if (const auto *RT = AggTy->getAs<RecordType>()) {
            const RecordDecl *RD = RT->getDecl()->getDefinition();
            if (!RD) return;
            unsigned Idx = 0u;
            for (const FieldDecl *Field : RD->fields()) {
                if (Idx >= SemILE->getNumInits()) break;
                if (Field->isUnnamedBitField()) continue;
                checkConversion(Field->getType(), SemILE->getInit(Idx), EnclosingName);
                ++Idx;
            }
        } else if (const auto *AT = Context->getAsArrayType(AggTy)) {
            QualType ElemTy = AT->getElementType();
            for (unsigned Idx = 0u; Idx < SemILE->getNumInits(); ++Idx) {
                checkConversion(ElemTy, SemILE->getInit(Idx), EnclosingName);
            }
        }
    };

    std::function<void(const Stmt *, QualType, llvm::StringRef)> walkStmt =
        [&](const Stmt *S, QualType EnclosingRetTy, llvm::StringRef EnclosingName) {
            if (!S) return;
            if (const auto *DS = dyn_cast<DeclStmt>(S)) {
                for (const Decl *D : DS->decls()) {
                    if (const auto *VD = dyn_cast<VarDecl>(D); VD && VD->hasInit()) {
                        checkConversion(VD->getType(), VD->getInit(), EnclosingName);
                    }
                }
            } else if (const auto *ILE = dyn_cast<InitListExpr>(S)) {
                checkInitListExpr(ILE, EnclosingName);
            } else if (const auto *BO = dyn_cast<BinaryOperator>(S);
                       BO && BO->getOpcode() == BO_Assign) {
                checkConversion(BO->getLHS()->getType(), BO->getRHS(), EnclosingName);
            } else if (const auto *CE = dyn_cast<CallExpr>(S)) {
                if (const FunctionDecl *CalleeFD = CE->getDirectCallee()) {
                    const FunctionDecl *ParamFD = CalleeFD->getDefinition() ? CalleeFD->getDefinition() : CalleeFD;
                    for (unsigned i = 0u; i < CE->getNumArgs() && i < ParamFD->getNumParams(); ++i) {
                        checkConversion(ParamFD->getParamDecl(i)->getType(), CE->getArg(i), EnclosingName);
                    }
                } else if (const Expr *CalleeE = CE->getCallee()) {
                    QualType CalleeTy = CalleeE->getType();
                    if (const auto *PT = CalleeTy->getAs<PointerType>()) {
                        if (const auto *FPT = PT->getPointeeType()->getAs<FunctionProtoType>()) {
                            for (unsigned i = 0u; i < CE->getNumArgs() && i < FPT->getNumParams(); ++i) {
                                checkConversion(FPT->getParamType(i), CE->getArg(i), EnclosingName);
                            }
                        }
                    }
                }
            } else if (const auto *OME = dyn_cast<ObjCMessageExpr>(S)) {
                if (const ObjCMethodDecl *MD = OME->getMethodDecl()) {
                    for (unsigned i = 0u; i < OME->getNumArgs() && i < MD->param_size(); ++i) {
                        checkConversion(MD->parameters()[i]->getType(), OME->getArg(i), EnclosingName);
                    }
                }
            } else if (const auto *RS = dyn_cast<ReturnStmt>(S)) {
                if (RS->getRetValue() && !EnclosingRetTy.isNull()) {
                    checkConversion(EnclosingRetTy, RS->getRetValue(), EnclosingName);
                }
            } else if (const auto *ECE = dyn_cast<ExplicitCastExpr>(S)) {
                checkConversion(ECE->getType(), ECE->getSubExpr(), EnclosingName);
            }

            for (const Stmt *Child : S->children()) {
                walkStmt(Child, EnclosingRetTy, EnclosingName);
            }
        };

    for (const Decl *Callable : AuditedCallables) {
        if (!Callable || !Callable->getBody()) continue;
        QualType RetTy;
        if (const auto *FD = dyn_cast<FunctionDecl>(Callable)) {
            RetTy = FD->getReturnType();
        } else if (const auto *MD = dyn_cast<ObjCMethodDecl>(Callable)) {
            RetTy = MD->getReturnType();
        }
        std::string Name = formatCallableDisplayName(Callable);
        walkStmt(Callable->getBody(), RetTy, Name);
    }

    if (const TranslationUnitDecl *TU = Context->getTranslationUnitDecl()) {
        for (const Decl *D : TU->decls()) {
            const auto *VD = dyn_cast<VarDecl>(D);
            if (!VD || !VD->hasInit()) continue;
            SourceLocation VLoc = SM.getFileLoc(VD->getLocation());
            if (VLoc.isInvalid() || isInRuntimeHeader(VLoc) || SM.isInSystemHeader(VLoc)) continue;
            std::string InitOwner = "global initializer '" + VD->getNameAsString() + "'";
            checkConversion(VD->getType(), VD->getInit(), InitOwner);
            walkStmt(VD->getInit(), QualType(), InitOwner);
        }
    }
}

namespace {

bool isOpaqueCapType(QualType T) {
    if (T.isNull()) return false;
    const auto *RT = T->getAs<RecordType>();
    const RecordDecl *RD = RT ? RT->getDecl()->getDefinition() : nullptr;
    if (!RD) return false;
    for (const auto *A : RD->specific_attrs<AnnotateAttr>()) {
        if (A->getAnnotation() == "objc_opaque_cap") return true;
    }
    return false;
}

bool isDeeplyConstStaticTypeImpl(
    const ASTContext &Ctx,
    QualType T,
    bool InheritedConst,
    llvm::SmallPtrSetImpl<const RecordDecl *> &ActiveRecords
) {
    if (T.isNull()) return false;
    while (const ArrayType *AT = Ctx.getAsArrayType(T)) {
        if (T.isVolatileQualified() || T->isAtomicType()) return false;
        InheritedConst = InheritedConst || T.isConstQualified();
        T = AT->getElementType();
    }
    if (T.isVolatileQualified() || T->isAtomicType()) return false;
    bool SelfConst = InheritedConst || T.isConstQualified();

    if (T->isObjCObjectPointerType() || T->isBlockPointerType()) {
        return false;
    }
    if (const auto *PT = T->getAs<PointerType>()) {
        if (!SelfConst) return false;
        QualType Pointee = PT->getPointeeType();
        if (Pointee->isFunctionType()) return true;
        return isDeeplyConstStaticTypeImpl(Ctx, Pointee, /*InheritedConst=*/false, ActiveRecords);
    }
    if (const auto *RT = T->getAs<RecordType>()) {
        const RecordDecl *RD = RT->getDecl()->getDefinition();
        if (!RD || !SelfConst) return false;
        if (!ActiveRecords.insert(RD).second) return true;
        for (const FieldDecl *FD : RD->fields()) {
            if (!isDeeplyConstStaticTypeImpl(Ctx, FD->getType(), /*InheritedConst=*/true, ActiveRecords)) {
                ActiveRecords.erase(RD);
                return false;
            }
        }
        ActiveRecords.erase(RD);
        return true;
    }
    return SelfConst;
}

bool isSteadyAllowedGlobalVar(const ASTContext &Ctx, const VarDecl *VD) {
    if (!VD || VD->getTLSKind() != VarDecl::TLS_None) return false;
    QualType T = VD->getType();
    if (T.isNull() || T.isVolatileQualified() || T->isAtomicType()) return false;
    if (isOpaqueCapType(T)) return true;
    llvm::SmallPtrSet<const RecordDecl *, 4> ActiveRecords;
    return isDeeplyConstStaticTypeImpl(Ctx, T, /*InheritedConst=*/false, ActiveRecords);
}

} // namespace

void VeriObjCVisitor::verifyAllOpaqueCapAggregateInits() {
    const SourceManager &SM = Context->getSourceManager();
    llvm::DenseSet<uint64_t> EmittedCapDiags;

    auto reportForgedCap = [&](SourceLocation RawLoc, QualType CapTy, llvm::StringRef OwnerName) {
        SourceLocation FileLoc = SM.getFileLoc(RawLoc);
        uint64_t Key = (static_cast<uint64_t>(FileLoc.getRawEncoding()) << 32) ^
                       static_cast<uint64_t>(reinterpret_cast<uintptr_t>(CapTy.getCanonicalType().getTypePtr()));
        if (!EmittedCapDiags.insert(Key).second) return;
        unsigned Line = SM.getSpellingLineNumber(FileLoc);
        unsigned Col  = SM.getSpellingColumnNumber(FileLoc);
        VERIOBJC_REPORT_CHECK(
            "VOBJC-MEM-032",
            FileLoc,
            "VeriObjC Violation: Forged opaque capability aggregate initializer for '%0' in '%1' at %2:%3; construct capabilities exclusively via '@cold @io' 'sys0_boot_*' reservation APIs."
        ) << CapTy.getAsString() << OwnerName << Line << Col;
    };

    std::function<void(const Stmt *, llvm::StringRef)> walkCapInits =
        [&](const Stmt *S, llvm::StringRef OwnerName) {
            if (!S) return;
            if (const auto *ILE = dyn_cast<InitListExpr>(S)) {
                const InitListExpr *SemILE = ILE->isSemanticForm()
                    ? ILE
                    : (ILE->getSemanticForm() ? ILE->getSemanticForm() : ILE);
                if (isOpaqueCapType(SemILE->getType())) {
                    reportForgedCap(SemILE->getExprLoc(), SemILE->getType(), OwnerName);
                } else {
                    for (const Expr *InitE : SemILE->inits()) {
                        if (const auto *IVIE = dyn_cast_or_null<ImplicitValueInitExpr>(InitE);
                            IVIE && isOpaqueCapType(IVIE->getType())) {
                            reportForgedCap(SemILE->getExprLoc(), IVIE->getType(), OwnerName);
                        }
                    }
                }
            }
            for (const Stmt *Child : S->children()) {
                walkCapInits(Child, OwnerName);
            }
        };

    for (const Decl *Callable : AllUserBodyCallables) {
        std::string Name = formatCallableDisplayName(Callable);
        walkCapInits(Callable->getBody(), Name);
    }
    for (const VarDecl *VD : UserGlobalStorageVars) {
        if (!VD->hasInit()) continue;
        std::string InitOwner = "global initializer '" + VD->getNameAsString() + "'";
        walkCapInits(VD->getInit(), InitOwner);
    }
}

void VeriObjCVisitor::verifyAllSteadyRegions() {
    if (SteadyRegionMarkers.empty()) return;
    const SourceManager &SM = Context->getSourceManager();

    struct SteadyInterval {
        unsigned BeginOffset = 0u;
        unsigned EndOffset   = 0u;
    };

    // Group markers per FileID and sort by file byte offset (include-safe by construction).
    std::map<FileID, std::vector<SteadyRegionMarker>> MarkersByFile;
    for (const SteadyRegionMarker &M : SteadyRegionMarkers) {
        FileID FID = SM.getFileID(M.ExpLoc);
        if (FID.isValid()) {
            MarkersByFile[FID].push_back(M);
        }
    }

    std::map<FileID, std::vector<SteadyInterval>> RegionsByFile;
    for (auto &[FID, FileMarkers] : MarkersByFile) {
        std::sort(FileMarkers.begin(), FileMarkers.end(), [&](const SteadyRegionMarker &A, const SteadyRegionMarker &B) {
            return SM.getFileOffset(A.ExpLoc) < SM.getFileOffset(B.ExpLoc);
        });

        bool HasOpen = false;
        SteadyRegionMarker OpenM;
        for (const SteadyRegionMarker &M : FileMarkers) {
            llvm::StringRef FileName = llvm::sys::path::filename(SM.getFilename(M.ExpLoc));
            unsigned Line = SM.getSpellingLineNumber(M.ExpLoc);
            unsigned Col  = SM.getSpellingColumnNumber(M.ExpLoc);
            if (M.IsBegin) {
                if (HasOpen) {
                    unsigned OpenLine = SM.getSpellingLineNumber(OpenM.ExpLoc);
                    VERIOBJC_REPORT_CHECK(
                        "VOBJC-MEM-033",
                        M.ExpLoc,
                        "VeriObjC Violation: Steady-region phase barrier violated: nested 'veriObjC(steady_begin)' in '%0' at %1:%2 (region already opened at line %3); close the active region with 'veriObjC(steady_end)' first."
                    ) << FileName << Line << Col << OpenLine;
                } else {
                    HasOpen = true;
                    OpenM   = M;
                }
            } else {
                if (!HasOpen) {
                    VERIOBJC_REPORT_CHECK(
                        "VOBJC-MEM-033",
                        M.ExpLoc,
                        "VeriObjC Violation: Steady-region phase barrier violated: unmatched 'veriObjC(steady_end)' in '%0' at %1:%2 without a preceding 'veriObjC(steady_begin)' in the same file."
                    ) << FileName << Line << Col;
                } else {
                    RegionsByFile[FID].push_back({
                        SM.getFileOffset(OpenM.ExpLoc),
                        SM.getFileOffset(M.ExpLoc)
                    });
                    HasOpen = false;
                }
            }
        }
        if (HasOpen) {
            llvm::StringRef FileName = llvm::sys::path::filename(SM.getFilename(OpenM.ExpLoc));
            unsigned OpenLine = SM.getSpellingLineNumber(OpenM.ExpLoc);
            unsigned OpenCol  = SM.getSpellingColumnNumber(OpenM.ExpLoc);
            VERIOBJC_REPORT_CHECK(
                "VOBJC-MEM-033",
                OpenM.ExpLoc,
                "VeriObjC Violation: Steady-region phase barrier violated: unclosed 'veriObjC(steady_begin)' in '%0' at %1:%2 reaches end of file without a matching 'veriObjC(steady_end)' in the same file."
            ) << FileName << OpenLine << OpenCol;
        }
    }

    auto isLocInSteadyRegion = [&](SourceLocation RawLoc) -> bool {
        if (RawLoc.isInvalid()) return false;
        SourceLocation ExpLoc = SM.getExpansionLoc(RawLoc);
        FileID FID = SM.getFileID(ExpLoc);
        auto It = RegionsByFile.find(FID);
        if (It == RegionsByFile.end()) return false;
        unsigned Off = SM.getFileOffset(ExpLoc);
        for (const SteadyInterval &Iv : It->second) {
            if (Iv.BeginOffset < Off && Off < Iv.EndOffset) {
                return true;
            }
        }
        return false;
    };

    // 1. Check every global/static/TLS VarDecl declared inside an active steady region.
    for (const VarDecl *VD : UserGlobalStorageVars) {
        if (!isLocInSteadyRegion(VD->getLocation())) continue;
        if (isSteadyAllowedGlobalVar(*Context, VD)) continue;
        SourceLocation FileLoc = SM.getExpansionLoc(VD->getLocation());
        unsigned Line = SM.getSpellingLineNumber(FileLoc);
        unsigned Col  = SM.getSpellingColumnNumber(FileLoc);
        VERIOBJC_REPORT_CHECK(
            "VOBJC-MEM-033",
            FileLoc,
            "VeriObjC Violation: Steady-region phase barrier violated: non-capability mutable or non-deeply-const static '%0' ('%1') declared in steady region at %2:%3; pass mutable state via parameters/ivars or boot-reserved capabilities in a 'veriObjC(cold, effect_io)' region."
        ) << VD->getName() << VD->getType().getAsString() << Line << Col;
    }

    // 2. Check every callable defined inside an active steady region.
    static constexpr std::pair<llvm::StringRef, llvm::StringRef> kForbiddenSteadyDeclTags[] = {
        {"objc_cold",                 "veriObjC(cold)"},
        {"objc_effect_io",            "veriObjC(effect_io)"},
        {"objc_effect_blocking",      "veriObjC(effect_blocking)"},
        {"objc_effect_alloc",         "veriObjC(effect_alloc)"},
        {"objc_effect_shared_retain", "veriObjC(effect_shared_retain)"},
    };

    auto resolveObjCTargets = [&](const ObjCMessageExpr *SendExpr,
                                  llvm::SmallVectorImpl<std::pair<const ObjCInterfaceDecl *, const ObjCMethodDecl *>> &Out) {
        const ObjCInterfaceDecl *SendRecv = SendExpr->getReceiverInterface();
        if (!SendRecv) return;
        Selector Sel = SendExpr->getSelector();
        bool IsInst = SendExpr->isInstanceMessage();
        bool SendSuper = (SendExpr->getReceiverKind() == ObjCMessageExpr::SuperInstance ||
                          SendExpr->getReceiverKind() == ObjCMessageExpr::SuperClass);
        llvm::SmallVector<const ObjCInterfaceDecl *, 8> CandClasses;
        CandClasses.push_back(SendRecv);
        if (!SendSuper && !isFinalClass(SendRecv) && !isPrivateExtensionMessageSend(SendExpr)) {
            for (const ObjCInterfaceDecl *KnownID : KnownInterfaces) {
                if (isSubclassOfInterface(KnownID, SendRecv)) {
                    CandClasses.push_back(KnownID);
                }
            }
        }
        llvm::DenseSet<const ObjCInterfaceDecl *> SeenOwners;
        for (const ObjCInterfaceDecl *Cand : CandClasses) {
            for (const ObjCInterfaceDecl *Cur = Cand; Cur; Cur = Cur->getSuperClass()) {
                const ObjCInterfaceDecl *Def = Cur->getDefinition() ? Cur->getDefinition() : Cur;
                const ObjCImplementationDecl *Impl = KnownImplementations.lookup(Def->getCanonicalDecl());
                const ObjCMethodDecl *ImplMD = Impl ? Impl->getMethod(Sel, IsInst) : nullptr;
                const ObjCMethodDecl *IfaceMD = findDeclaredMethodOnClassOrExtension(Def, Sel, IsInst);
                if (ImplMD || IfaceMD) {
                    if (SeenOwners.insert(Def->getCanonicalDecl()).second) {
                        Out.push_back({Def, ImplMD ? ImplMD : IfaceMD});
                    }
                    break;
                }
            }
        }
    };

    for (const Decl *Callable : AllUserBodyCallables) {
        if (!isLocInSteadyRegion(Callable->getLocation())) continue;
        std::string CallerName = formatCallableDisplayName(Callable);
        SourceLocation DefLoc = SM.getExpansionLoc(Callable->getLocation());

        bool HasForbiddenDeclAttr = false;
        for (const auto &[Tag, Canon] : kForbiddenSteadyDeclTags) {
            if (hasEffectiveCallableAnnotation(Callable, Tag)) {
                unsigned Line = SM.getSpellingLineNumber(DefLoc);
                unsigned Col  = SM.getSpellingColumnNumber(DefLoc);
                VERIOBJC_REPORT_CHECK(
                    "VOBJC-MEM-033",
                    DefLoc,
                    "VeriObjC Violation: Steady-region phase barrier violated: '%0' defined inside steady region at %1:%2 declares forbidden '%3'; move boot/OS/cold routines outside 'veriObjC(steady_begin)'..'veriObjC(steady_end)'."
                ) << CallerName << Line << Col << Canon;
                HasForbiddenDeclAttr = true;
                break;
            }
        }
        if (HasForbiddenDeclAttr) continue;

        llvm::DenseSet<const Decl *> VisitedBodies;
        VisitedBodies.insert(Callable->getCanonicalDecl());
        llvm::DenseSet<unsigned> ReportedSites;

        auto emitCallHazard = [&](SourceLocation SiteLoc, llvm::StringRef HazardTag, llvm::StringRef TargetLabel) {
            SourceLocation FileLoc = SM.getFileLoc(SiteLoc);
            if (!ReportedSites.insert(FileLoc.getRawEncoding()).second) return;
            unsigned Line = SM.getSpellingLineNumber(FileLoc);
            unsigned Col  = SM.getSpellingColumnNumber(FileLoc);
            VERIOBJC_REPORT_CHECK(
                "VOBJC-MEM-033",
                FileLoc,
                "VeriObjC Violation: Steady-region phase barrier violated: steady callable '%0' invokes %1 routine '%2' at %3:%4; move OS/cold/I/O work to a 'veriObjC(cold, effect_io)' region."
            ) << CallerName << HazardTag << TargetLabel << Line << Col;
        };

        std::function<void(const Stmt *, SourceLocation, bool)> walkSteadyBody =
            [&](const Stmt *S, SourceLocation RootSite, bool IsRootBody) {
                if (!S) return;
                if (const auto *DRE = dyn_cast<DeclRefExpr>(S)) {
                    if (const auto *VD = dyn_cast<VarDecl>(DRE->getDecl());
                        VD && VD->hasGlobalStorage() &&
                        !isLocInSteadyRegion(VD->getLocation()) &&
                        !isSteadyAllowedGlobalVar(*Context, VD)) {
                        SourceLocation Site = IsRootBody ? DRE->getExprLoc() : RootSite;
                        SourceLocation FileLoc = SM.getFileLoc(Site);
                        if (ReportedSites.insert(FileLoc.getRawEncoding()).second) {
                            unsigned Line = SM.getSpellingLineNumber(FileLoc);
                            unsigned Col  = SM.getSpellingColumnNumber(FileLoc);
                            VERIOBJC_REPORT_CHECK(
                                "VOBJC-MEM-033",
                                FileLoc,
                                "VeriObjC Violation: Steady-region phase barrier violated: steady callable '%0' references external mutable non-capability global '%1' ('%2') at %3:%4; thread state explicitly from a 'veriObjC(cold, effect_io)' bootstrap region."
                            ) << CallerName << VD->getName() << VD->getType().getAsString() << Line << Col;
                        }
                    }
                }

                if (const auto *CE = dyn_cast<CallExpr>(S)) {
                    SourceLocation Site = IsRootBody ? CE->getExprLoc() : RootSite;
                    if (const FunctionDecl *CalleeFD = CE->getDirectCallee()) {
                        llvm::StringRef Eff = classifyCallEffect(CalleeFD);
                        if (hasVeriObjCAnnotation(CalleeFD, "objc_cold")) {
                            emitCallHazard(Site, "@cold", CalleeFD->getName());
                        } else if (Eff == "@alloc" || Eff == "@blocking" ||
                                   Eff == "@shared-retain" || Eff == "@io") {
                            emitCallHazard(Site, Eff, CalleeFD->getName());
                        } else if (Eff.empty() && !CalleeFD->hasBody() && CalleeFD->getBuiltinID() == 0 &&
                                   !isInRuntimeHeader(CalleeFD->getLocation()) &&
                                   !hasIntersectedRedeclAnnotation(CalleeFD, "objc_nolatency") &&
                                   !hasIntersectedRedeclAnnotation(CalleeFD, "objc_pure") &&
                                   !hasVeriObjCAnnotation(CalleeFD, "objc_vconstexpr")) {
                            emitCallHazard(Site, "@unannotated-extern", CalleeFD->getName());
                        } else {
                            const FunctionDecl *BodyFD = nullptr;
                            if (CalleeFD->hasBody(BodyFD) && BodyFD &&
                                !isInRuntimeHeader(BodyFD->getLocation()) &&
                                VisitedBodies.insert(BodyFD->getCanonicalDecl()).second) {
                                walkSteadyBody(BodyFD->getBody(), Site, /*IsRootBody=*/false);
                            }
                        }
                    } else if (const Expr *IndCallee = CE->getCallee();
                               IndCallee && !IndCallee->getType()->isBlockPointerType()) {
                        FnEffectProfile IndProf = resolveIndirectCalleeProfile(*Context, IndCallee);
                        if (IndProf.IsFnPtr) {
                            std::string IndLabel = describeIndirectExprLabel(IndCallee);
                            llvm::StringRef BadKind;
                            if (!IndProf.IsQualified) BadKind = "@unqualified-fn-ptr";
                            else if (IndProf.Permissions & kFnPermCold) BadKind = "@cold";
                            else if (IndProf.Permissions & kFnPermBlocking) BadKind = "@blocking";
                            else if (IndProf.Permissions & kFnPermAlloc) BadKind = "@alloc";
                            else if (IndProf.Permissions & kFnPermSharedRetain) BadKind = "@shared-retain";
                            else if (IndProf.Permissions & kFnPermIo) BadKind = "@io";
                            else if (!(IndProf.Guarantees & kFnGuarNolatency)) BadKind = "@non-nolatency-fn-ptr";
                            if (!BadKind.empty()) {
                                emitCallHazard(Site, BadKind, IndLabel);
                            }
                        }
                    }
                } else if (const auto *OME = dyn_cast<ObjCMessageExpr>(S)) {
                    SourceLocation Site = IsRootBody ? OME->getExprLoc() : RootSite;
                    llvm::SmallVector<std::pair<const ObjCInterfaceDecl *, const ObjCMethodDecl *>, 8> Targets;
                    resolveObjCTargets(OME, Targets);
                    static constexpr std::pair<llvm::StringRef, llvm::StringRef> kSteadyMethodHazardTags[] = {
                        {"objc_cold",                 "@cold"},
                        {"objc_effect_alloc",         "@alloc"},
                        {"objc_effect_blocking",      "@blocking"},
                        {"objc_effect_shared_retain", "@shared-retain"},
                        {"objc_effect_io",            "@io"},
                    };
                    for (const auto &[Owner, TargetMD] : Targets) {
                        if (!TargetMD || isInRuntimeHeader(TargetMD->getLocation())) continue;
                        std::string TgtDisp = formatCallableDisplayName(TargetMD);
                        llvm::StringRef MethodHazard;
                        for (const auto &[AnnTag, HazLabel] : kSteadyMethodHazardTags) {
                            if (hasEffectiveCallableAnnotation(TargetMD, AnnTag)) {
                                MethodHazard = HazLabel;
                                break;
                            }
                        }
                        if (!MethodHazard.empty()) {
                            emitCallHazard(Site, MethodHazard, TgtDisp);
                        } else if (TargetMD->hasBody()) {
                            if (VisitedBodies.insert(TargetMD->getCanonicalDecl()).second) {
                                walkSteadyBody(TargetMD->getBody(), Site, /*IsRootBody=*/false);
                            }
                        } else if (!hasVeriObjCAnnotation(TargetMD, "objc_abstract") &&
                                   !hasEffectiveCallableAnnotation(TargetMD, "objc_nolatency") &&
                                   !hasEffectiveCallableAnnotation(TargetMD, "objc_pure")) {
                            emitCallHazard(Site, "@unannotated-extern", TgtDisp);
                        }
                    }
                }

                for (const Stmt *Child : S->children()) {
                    walkSteadyBody(Child, RootSite, IsRootBody);
                }
            };

        walkSteadyBody(Callable->getBody(), DefLoc, /*IsRootBody=*/true);
    }
}

void VeriObjCVisitor::verifyAllSameFileSealedHierarchies() {
    const SourceManager &SM = Context->getSourceManager();

    auto findTopmostSealedRoot = [&](const ObjCInterfaceDecl *Cls) -> const ObjCInterfaceDecl * {
        const ObjCInterfaceDecl *TopSealed = nullptr;
        for (const ObjCInterfaceDecl *Cur = Cls; Cur; Cur = Cur->getSuperClass()) {
            const ObjCInterfaceDecl *Def = Cur->getDefinition() ? Cur->getDefinition() : Cur;
            if (isSealedClass(Def)) {
                TopSealed = Def;
            }
        }
        return TopSealed;
    };

    auto classHasAnyExplicitMethod = [&](const ObjCInterfaceDecl *Cls) -> bool {
        const ObjCInterfaceDecl *Def = Cls->getDefinition() ? Cls->getDefinition() : Cls;
        for (const ObjCMethodDecl *M : Def->methods()) {
            if (M && !M->isImplicit()) return true;
        }
        if (Def->hasDefinition()) {
            for (const ObjCCategoryDecl *Ext : Def->known_extensions()) {
                for (const ObjCMethodDecl *M : Ext->methods()) {
                    if (M && !M->isImplicit()) return true;
                }
            }
        }
        if (const ObjCImplementationDecl *Impl = KnownImplementations.lookup(Def->getCanonicalDecl())) {
            for (const ObjCMethodDecl *M : Impl->methods()) {
                if (M && !M->isImplicit()) return true;
            }
        }
        return false;
    };

    // Precompute compiler-derived zero-method marker exemption per topmost @sealed root:
    // exempt ONLY when the @sealed root AND every class in its transitive hierarchy declare 0 methods.
    llvm::DenseMap<const ObjCInterfaceDecl *, bool> RootHasAnyMethod;
    for (const ObjCInterfaceDecl *RawID : KnownInterfaces) {
        const ObjCInterfaceDecl *ID = RawID->getDefinition() ? RawID->getDefinition() : RawID;
        if (!ID) continue;
        const ObjCInterfaceDecl *SealedRoot = findTopmostSealedRoot(ID);
        if (!SealedRoot) continue;
        const ObjCInterfaceDecl *CanonRoot = SealedRoot->getCanonicalDecl();
        if (!RootHasAnyMethod.count(CanonRoot)) {
            RootHasAnyMethod[CanonRoot] = classHasAnyExplicitMethod(SealedRoot);
        }
        if (classHasAnyExplicitMethod(ID)) {
            RootHasAnyMethod[CanonRoot] = true;
        }
    }

    for (const ObjCInterfaceDecl *RawID : KnownInterfaces) {
        const ObjCInterfaceDecl *ID = RawID->getDefinition() ? RawID->getDefinition() : RawID;
        if (!ID || !ID->getSuperClass()) continue;
        if (isInRuntimeHeader(ID->getLocation()) || SM.isInSystemHeader(ID->getLocation())) {
            continue;
        }
        const ObjCInterfaceDecl *SealedRoot = findTopmostSealedRoot(ID);
        if (!SealedRoot || SealedRoot->getCanonicalDecl() == ID->getCanonicalDecl()) {
            continue;
        }
        if (!RootHasAnyMethod.lookup(SealedRoot->getCanonicalDecl())) {
            continue;
        }

        SourceLocation SubLoc  = SM.getExpansionLoc(ID->getLocation());
        SourceLocation RootLoc = SM.getExpansionLoc(SealedRoot->getLocation());
        if (SubLoc.isInvalid() || RootLoc.isInvalid()) continue;

        FileID SubFID  = SM.getFileID(SubLoc);
        FileID RootFID = SM.getFileID(RootLoc);
        if (SubFID == RootFID) continue;

        llvm::StringRef SubFile  = llvm::sys::path::filename(SM.getFilename(SubLoc));
        llvm::StringRef RootFile = llvm::sys::path::filename(SM.getFilename(RootLoc));
        unsigned SubLine  = SM.getSpellingLineNumber(SubLoc);
        unsigned SubCol   = SM.getSpellingColumnNumber(SubLoc);
        unsigned RootLine = SM.getSpellingLineNumber(RootLoc);
        unsigned RootCol  = SM.getSpellingColumnNumber(RootLoc);

        VERIOBJC_REPORT_CHECK(
            "VOBJC-META-017",
            SubLoc,
            "VeriObjC Violation: Out-of-file @sealed subclass '%0' in '%1' at %2:%3 extends @sealed root '%4' declared in '%5' at %6:%7; declare every @interface in a @sealed hierarchy within the same FileID as its @sealed root so all translation units emit ODR-identical static dispatch tables."
        ) << ID->getName() << SubFile << SubLine << SubCol
          << SealedRoot->getName() << RootFile << RootLine << RootCol;
    }
}

void VeriObjCVisitor::verifyAllObjCMethodOverrideContracts() {
    static constexpr std::pair<llvm::StringRef, llvm::StringRef> kRequiredRestateTags[] = {
        {"objc_nolatency", "veriObjC(nolatency)"},
        {"objc_pure",      "veriObjC(pure)"},
        {"objc_cold",      "veriObjC(cold)"},
        {"objc_hw_kernel", "veriObjC(hw_kernel)"}
    };
    static constexpr std::pair<llvm::StringRef, llvm::StringRef> kNoWidenTags[] = {
        {"objc_cold",                 "veriObjC(cold)"},
        {"objc_effect_alloc",         "veriObjC(effect_alloc)"},
        {"objc_effect_io",            "veriObjC(effect_io)"},
        {"objc_effect_blocking",      "veriObjC(effect_blocking)"},
        {"objc_effect_fence",         "veriObjC(effect_fence)"},
        {"objc_effect_shared_retain", "veriObjC(effect_shared_retain)"}
    };

    const SourceManager &SM = Context->getSourceManager();

    for (const ObjCInterfaceDecl *RawID : KnownInterfaces) {
        const ObjCInterfaceDecl *ID = RawID->getDefinition() ? RawID->getDefinition() : RawID;
        if (!ID || isInRuntimeHeader(ID->getLocation()) || SM.isInSystemHeader(ID->getLocation())) {
            continue;
        }
        const ObjCImplementationDecl *ImplD = KnownImplementations.lookup(ID->getCanonicalDecl());

        // Collect all (Selector, IsInstance) pairs declared or defined directly on `ID`
        std::vector<std::pair<Selector, bool>> OwnSelectors;
        std::set<std::pair<std::string, bool>> SeenSels;
        auto recordSel = [&](const ObjCMethodDecl *M) {
            if (!M || M->isImplicit()) return;
            if (SeenSels.insert({M->getSelector().getAsString(), M->isInstanceMethod()}).second) {
                OwnSelectors.push_back({M->getSelector(), M->isInstanceMethod()});
            }
        };
        for (const ObjCMethodDecl *M : ID->methods()) recordSel(M);
        if (ID->hasDefinition()) {
            for (const ObjCCategoryDecl *Ext : ID->known_extensions()) {
                for (const ObjCMethodDecl *M : Ext->methods()) recordSel(M);
            }
        }
        if (ImplD) {
            for (const ObjCMethodDecl *M : ImplD->methods()) recordSel(M);
        }

        llvm::SmallVector<const ObjCProtocolDecl *, 8> AllProtos;
        llvm::DenseSet<const ObjCProtocolDecl *> SeenProtos;
        for (const ObjCProtocolDecl *P : ID->all_referenced_protocols()) {
            collectReferencedProtocolsRecursive(P, AllProtos, SeenProtos);
        }

        for (const auto &[Sel, IsInst] : OwnSelectors) {
            const ObjCMethodDecl *OwnIfaceMD = findDeclaredMethodOnClassOrExtension(ID, Sel, IsInst);
            const ObjCMethodDecl *OwnImplMD  = ImplD ? ImplD->getMethod(Sel, IsInst) : nullptr;
            const ObjCMethodDecl *PrimarySubMD = OwnIfaceMD ? OwnIfaceMD : OwnImplMD;
            if (!PrimarySubMD) continue;

            llvm::StringRef Sign = IsInst ? "-" : "+";
            std::string SelStr = Sel.getAsString();

            // 1. Same-class @implementation cannot add hidden @cold or @effect_* absent on @interface
            if (OwnIfaceMD && OwnImplMD) {
                for (const auto &[Tag, Canon] : kNoWidenTags) {
                    if (hasExplicitVeriObjCAnnotation(OwnImplMD, Tag) &&
                        !hasExplicitVeriObjCAnnotation(OwnIfaceMD, Tag)) {
                        SourceLocation Loc = OwnImplMD->getLocation();
                        unsigned Line = SM.getSpellingLineNumber(Loc);
                        unsigned Col  = SM.getSpellingColumnNumber(Loc);
                        VERIOBJC_REPORT_CHECK(
                            "VOBJC-DYN-019",
                            Loc,
                            "VeriObjC Violation: Method override contract mismatch: '%0[%1 %2]' at %3:%4 adds '%5' not declared on '@interface %6'; @implementation definitions cannot widen effects or @cold quarantine."
                        ) << Sign << ID->getName() << SelStr << Line << Col << Canon << ID->getName();
                    }
                }
            }

            auto checkAgainstContract = [&](const ObjCMethodDecl *BaseMD, llvm::StringRef BaseOwnerName) {
                for (const auto &[Tag, Canon] : kRequiredRestateTags) {
                    if (hasEffectiveCallableAnnotation(BaseMD, Tag) &&
                        !hasExplicitVeriObjCAnnotation(PrimarySubMD, Tag)) {
                        SourceLocation Loc = PrimarySubMD->getLocation();
                        unsigned Line = SM.getSpellingLineNumber(Loc);
                        unsigned Col  = SM.getSpellingColumnNumber(Loc);
                        VERIOBJC_REPORT_CHECK(
                            "VOBJC-DYN-019",
                            Loc,
                            "VeriObjC Violation: Method override contract mismatch: '%0[%1 %2]' at %3:%4 omits required '%5' from '%0[%6 %2]'; overrides must explicitly restate base/protocol annotations."
                        ) << Sign << ID->getName() << SelStr << Line << Col << Canon << BaseOwnerName;
                    }
                }
                for (const auto &[Tag, Canon] : kNoWidenTags) {
                    bool SubHasOnIface = hasExplicitVeriObjCAnnotation(OwnIfaceMD, Tag);
                    bool SubHasOnImpl  = hasExplicitVeriObjCAnnotation(OwnImplMD, Tag);
                    if ((SubHasOnIface || SubHasOnImpl) &&
                        !hasEffectiveCallableAnnotation(BaseMD, Tag)) {
                        const ObjCMethodDecl *BlameMD = SubHasOnIface ? OwnIfaceMD : OwnImplMD;
                        SourceLocation Loc = BlameMD->getLocation();
                        unsigned Line = SM.getSpellingLineNumber(Loc);
                        unsigned Col  = SM.getSpellingColumnNumber(Loc);
                        VERIOBJC_REPORT_CHECK(
                            "VOBJC-DYN-019",
                            Loc,
                            "VeriObjC Violation: Method override contract mismatch: '%0[%1 %2]' at %3:%4 adds '%5' not declared on '%0[%6 %2]'; overrides cannot widen effects or @cold quarantine."
                        ) << Sign << ID->getName() << SelStr << Line << Col << Canon << BaseOwnerName;
                    }
                }
            };

            // 2. Check against nearest ancestor @interface / @implementation defining (Sel, IsInst)
            for (const ObjCInterfaceDecl *Sup = ID->getSuperClass(); Sup; Sup = Sup->getSuperClass()) {
                const ObjCInterfaceDecl *SupDef = Sup->getDefinition() ? Sup->getDefinition() : Sup;
                const ObjCImplementationDecl *SupImpl = KnownImplementations.lookup(SupDef->getCanonicalDecl());
                const ObjCMethodDecl *SupIfaceMD = SupDef->getMethod(Sel, IsInst);
                const ObjCMethodDecl *SupImplMD  = SupImpl ? SupImpl->getMethod(Sel, IsInst) : nullptr;
                const ObjCMethodDecl *BaseMD = SupIfaceMD ? SupIfaceMD : SupImplMD;
                if (BaseMD) {
                    checkAgainstContract(BaseMD, SupDef->getName());
                    break;
                }
            }

            // 3. Check against all conformed @protocols (including inherited parent protocols)
            for (const ObjCProtocolDecl *Proto : AllProtos) {
                if (const ObjCMethodDecl *ProtoMD = Proto->getMethod(Sel, IsInst)) {
                    checkAgainstContract(ProtoMD, Proto->getName());
                }
            }
        }
    }
}

void VeriObjCVisitor::verifyAllCallableEffectsAndReport() {
    for (const Decl *Callable : AuditedCallables) {
        auditCallableEffectsAndReport(Callable);
    }
}

bool VeriObjCVisitor::isAllowedFFIBoundaryType(QualType T) const {
    if (T.isNull() || T->isVoidType()) return true;
    if (T->isPointerType() || T->isObjCObjectPointerType() || T->isBlockPointerType() || T->isReferenceType()) {
        return false;
    }
    return findNonFlatField(T) == nullptr;
}

void VeriObjCVisitor::verifyExportFunctionAndEmitHeader(const FunctionDecl *D) {
    if (!D || !VerifiedExportDecls.insert(D->getCanonicalDecl()).second) {
        return;
    }
    if (!isAllowedFFIBoundaryType(D->getReturnType())) {
        VERIOBJC_REPORT_CHECK(
            "VOBJC-MEM-008",
            D->getLocation(),
            "VeriObjC Violation: Banned cross-boundary ownership: @export function '%0' cannot return non-flat type across FFI boundary."
        ) << D->getName();
        return;
    }
    for (const ParmVarDecl *PVD : D->parameters()) {
        if (!isAllowedFFIBoundaryType(PVD->getType())) {
            VERIOBJC_REPORT_CHECK(
                "VOBJC-MEM-008",
                PVD->getLocation(),
                "VeriObjC Violation: Banned cross-boundary ownership: @export function '%0' parameter '%1' is non-flat across FFI boundary."
            ) << D->getName() << PVD->getName();
            return;
        }
    }
    for (const FunctionDecl *Redecl : D->redecls()) {
        for (const auto *A : Redecl->specific_attrs<AnnotateAttr>()) {
            if (A->isInherited()) continue;
            llvm::StringRef Ann = A->getAnnotation();
            if (Ann.starts_with("objc_pre:")) {
                if (Opts.EmitExportHeader) llvm::errs() << "// @pre(" << Ann.drop_front(9) << ")\n";
            } else if (Ann.starts_with("objc_post:")) {
                if (Opts.EmitExportHeader) llvm::errs() << "// @post(" << Ann.drop_front(10) << ")\n";
            }
        }
    }
    if (!Opts.EmitExportHeader) return;
    llvm::errs() << "extern " << D->getReturnType().getAsString() << " " << D->getName() << "(";
    for (unsigned i = 0; i < D->getNumParams(); ++i) {
        if (i > 0) llvm::errs() << ", ";
        llvm::errs() << D->getParamDecl(i)->getType().getAsString() << " " << D->getParamDecl(i)->getName();
    }
    llvm::errs() << ");\n";
}

const EnumDecl *VeriObjCVisitor::extractVVariantTagEnum(const Expr *Cond, std::string &OutVariantName) const {
    if (!Cond) return nullptr;
    Cond = Cond->IgnoreParenCasts();
    if (const auto *CE = dyn_cast<CallExpr>(Cond)) {
        const FunctionDecl *Callee = CE->getDirectCallee();
        if (Callee && Callee->getName() == "__vvariant_tag_id" && CE->getNumArgs() >= 1) {
            Cond = CE->getArg(0)->IgnoreParenCasts();
        }
    }
    const auto *ME = dyn_cast<MemberExpr>(Cond);
    if (!ME) return nullptr;
    QualType BaseTy = ME->getBase()->IgnoreParenImpCasts()->getType();
    const auto *RT = BaseTy->getAs<RecordType>();
    const RecordDecl *RD = RT ? RT->getDecl()->getDefinition() : nullptr;
    if (!RD || (!hasVeriObjCAnnotation(RD, "objc_vvariant") && !hasVeriObjCAnnotation(RD, "objc_variant"))) {
        return nullptr;
    }

    const auto *ET = ME->getType()->getAs<EnumType>();
    if (!ET) return nullptr;
    OutVariantName = !RD->getName().empty() ? RD->getName().str() : BaseTy.getAsString();
    return ET->getDecl();
}

void VeriObjCVisitor::handleMonoInstantiateCall(CallExpr *E) {
    if (E->getNumArgs() < 4) return;
    const auto *PkgSL = dyn_cast<StringLiteral>(E->getArg(0)->IgnoreParenImpCasts());
    const auto *GenSL = dyn_cast<StringLiteral>(E->getArg(1)->IgnoreParenImpCasts());
    int64_t Bytes = 0, Budget = 0;
    if (!PkgSL || !GenSL || !evalConstPair(E->getArg(2), E->getArg(3), Bytes, Budget)) return;

    llvm::StringRef Pkg = PkgSL->getString();
    llvm::StringRef Gen = GenSL->getString();
    std::string Key = (Pkg + "::" + Gen).str();
    MonoGenericEntry &Entry = MonoGenericStats[Key];
    Entry.Package = Pkg.str();
    Entry.GenericName = Gen.str();

    bool IsSpecializedKey = Gen.contains('<');
    if (IsSpecializedKey && Entry.UniqueCount > 0) {
        Entry.DedupedCount++;
        return;
    }
    Entry.UniqueCount++;
    Entry.CodeBytes += static_cast<uint32_t>(Bytes);
    if (Entry.UniqueCount > static_cast<unsigned>(Budget)) {
        VERIOBJC_REPORT_CHECK(
            "VOBJC-META-010",
            E->getExprLoc(),
            "VeriObjC Violation: Monomorphization budget exceeded in package '%0' for generic '%1' (%2 instantiations exceeds limit %3)."
        ) << Pkg << Gen << Entry.UniqueCount << static_cast<unsigned>(Budget);
    }
}

void VeriObjCVisitor::recordDAGEdgeCall(CallExpr *E) {
    if (E->getNumArgs() < 3) return;
    const auto *FromSL = dyn_cast<StringLiteral>(E->getArg(0)->IgnoreParenImpCasts());
    const auto *ToSL = dyn_cast<StringLiteral>(E->getArg(1)->IgnoreParenImpCasts());
    int64_t WCET = 0, Dummy = 0;
    if (!FromSL || !ToSL || !evalConstPair(E->getArg(2), E->getArg(2), WCET, Dummy)) return;
    DAGEdges.push_back({FromSL->getString().str(), ToSL->getString().str(), static_cast<uint32_t>(WCET), E->getExprLoc()});
}

bool VeriObjCVisitor::verifyTaskDAGAndComputeWCET(SourceLocation DefaultLoc, uint32_t &OutWCET) {
    OutWCET = 0;
    if (DAGEdges.empty()) return true;

    llvm::StringMap<llvm::SmallVector<std::pair<std::string, uint32_t>, 4>> Adj;
    std::set<std::string> Nodes;
    for (const auto &E : DAGEdges) {
        Adj[E.From].push_back({E.To, E.WCET});
        Nodes.insert(E.From);
        Nodes.insert(E.To);
    }

    llvm::StringMap<int> Color; // 0 = unvisited, 1 = visiting, 2 = done
    llvm::StringMap<uint32_t> LongestFrom;
    std::string CycleNode;

    auto dfs = [&](auto &self, const std::string &U) -> bool {
        Color[U] = 1;
        uint32_t Best = 0;
        for (const auto &[V, W] : Adj[U]) {
            if (Color[V] == 1) {
                CycleNode = V;
                return false;
            }
            if (Color[V] == 0 && !self(self, V)) return false;
            Best = std::max(Best, W + LongestFrom[V]);
        }
        Color[U] = 2;
        LongestFrom[U] = Best;
        return true;
    };

    for (const std::string &N : Nodes) {
        if (Color[N] == 0 && !dfs(dfs, N)) {
            SourceLocation Loc = DAGEdges.back().Loc.isValid() ? DAGEdges.back().Loc : DefaultLoc;
            VERIOBJC_REPORT_CHECK(
                "VOBJC-MEM-013",
                Loc,
                "VeriObjC Violation: Cycle detected in static task DAG involving node '%0' — deadlock-freedom proof failed."
            ) << CycleNode;
            return false;
        }
        OutWCET = std::max(OutWCET, LongestFrom[N]);
    }
    return true;
}

bool VeriObjCVisitor::VisitVarDecl(VarDecl *D) {
    QualType T = D->getType();
    if (T->isObjCIdType()) reportBannedId(D->getLocation());
    checkLightweightGenerics(T, D->getLocation());
    if (T->isBlockPointerType() && D->hasGlobalStorage()) reportEscapingBlock(D->getLocation());

    if (const auto *AT = T->getAs<AutoType>()) {
        const auto *ICE = dyn_cast_or_null<ImplicitCastExpr>(D->getInit());
        if (ICE && ICE->getCastKind() == CK_ArrayToPointerDecay) {
            VERIOBJC_REPORT_CHECK(
                "VOBJC-META-006",
                D->getLocation(),
                "VeriObjC Violation: Implicit array-to-pointer decay is banned under 'auto' local type inference."
            );
        }
        if (QualType Deduced = AT->getDeducedType(); !Deduced.isNull()) {
            D->setType(Deduced);
            T = Deduced;
        }
    }
    if (const auto *RT = T->getAs<RecordType>()) {
        const RecordDecl *RD = RT->getDecl()->getDefinition();
        if (RD && hasVeriObjCAnnotation(RD, "objc_inplace_only") && D->getInit()) {
            if (isa<DeclRefExpr>(D->getInit()->IgnoreParenImpCasts())) {
                VERIOBJC_REPORT_CHECK(
                    "VOBJC-MEM-012",
                    D->getLocation(),
                    "VeriObjC Violation: Intermediate copy of built-in-place type '%0' is banned; thread destination slot via veriobjc_push_inplace."
                ) << RD->getName();
            }
        }
    }
    if (hasVeriObjCAnnotation(D, "objc_flat")) checkFlatPayloadType(T, D->getName(), D->getLocation());
    return true;
}

bool VeriObjCVisitor::VisitSwitchStmt(SwitchStmt *SS) {
    std::string VariantName;
    const EnumDecl *ED = extractVVariantTagEnum(SS->getCond(), VariantName);
    if (!ED) return true;

    llvm::DenseSet<int64_t> HandledValues;
    for (const SwitchCase *SC = SS->getSwitchCaseList(); SC; SC = SC->getNextSwitchCase()) {
        if (const auto *CS = dyn_cast<CaseStmt>(SC)) {
            Expr::EvalResult Res;
            if (CS->getLHS() && CS->getLHS()->EvaluateAsInt(Res, *Context)) {
                HandledValues.insert(Res.Val.getInt().getSExtValue());
            }
        }
    }
    for (const EnumConstantDecl *ECD : ED->enumerators()) {
        if (!HandledValues.contains(ECD->getInitVal().getSExtValue())) {
            VERIOBJC_REPORT_CHECK(
                "VOBJC-META-009",
                SS->getSwitchLoc(),
                "VeriObjC Violation: Non-exhaustive vmatch on vvariant '%0': missing case '%1'."
            ) << VariantName << ECD->getName();
        }
    }
    return true;
}

bool VeriObjCVisitor::VisitParmVarDecl(ParmVarDecl *D) {
    QualType T = D->getType();
    if (T->isObjCIdType()) reportBannedId(D->getLocation());
    checkLightweightGenerics(T, D->getLocation());
    if (isInferredSignatureType(T)) {
        VERIOBJC_REPORT_CHECK(
            "VOBJC-META-006",
            D->getLocation(),
            "VeriObjC Violation: Banned inference in signature position: 'auto' is not permitted in function or method parameters."
        );
    }
    return true;
}

bool VeriObjCVisitor::VisitFunctionDecl(FunctionDecl *D) {
    if (hasVeriObjCAnnotation(D, "objc_specialize")) {
        VERIOBJC_REPORT_CHECK(
            "VOBJC-META-003",
            D->getLocation(),
            "VeriObjC Violation: Banned specialization/probing: ad-hoc generic specialization or SFINAE probing is forbidden; use explicit 'where' constraints."
        );
    }
    if (hasVeriObjCAnnotation(D, "objc_export")) {
        if (isInferredSignatureType(D->getReturnType())) {
            VERIOBJC_REPORT_CHECK(
                "VOBJC-META-006",
                D->getLocation(),
                "VeriObjC Violation: Banned inference in signature position: 'auto' return type is not permitted on @export functions."
            );
        } else {
            verifyExportFunctionAndEmitHeader(D);
        }
    }
    return true;
}

bool VeriObjCVisitor::isAbstractSealedClass(const ObjCInterfaceDecl *RawID) const {
    if (!RawID) return false;
    llvm::SmallVector<const ObjCInterfaceDecl *, 8> Chain;
    for (const ObjCInterfaceDecl *Cur = RawID; Cur; Cur = Cur->getSuperClass()) {
        const ObjCInterfaceDecl *Def = Cur->getDefinition() ? Cur->getDefinition() : Cur;
        Chain.push_back(Def);
    }
    std::reverse(Chain.begin(), Chain.end());

    std::set<std::pair<std::string, bool>> ActiveAbstractSels;
    for (const ObjCInterfaceDecl *Cur : Chain) {
        const ObjCImplementationDecl *ImplD = KnownImplementations.lookup(Cur->getCanonicalDecl());
        for (auto It = ActiveAbstractSels.begin(); It != ActiveAbstractSels.end(); ) {
            bool Satisfied = false;
            if (Cur->hasDefinition()) {
                for (const ObjCMethodDecl *M : Cur->methods()) {
                    if (!M || M->isImplicit()) continue;
                    if (M->isInstanceMethod() == It->second &&
                        M->getSelector().getAsString() == It->first &&
                        !isAbstractMethod(M)) {
                        Satisfied = true;
                        break;
                    }
                }
            }
            if (!Satisfied && ImplD) {
                for (const ObjCMethodDecl *M : ImplD->methods()) {
                    if (!M || M->isImplicit() || !M->hasBody()) continue;
                    if (M->isInstanceMethod() == It->second &&
                        M->getSelector().getAsString() == It->first) {
                        Satisfied = true;
                        break;
                    }
                }
            }
            if (Satisfied) {
                It = ActiveAbstractSels.erase(It);
            } else {
                ++It;
            }
        }

        if (Cur->hasDefinition()) {
            for (const ObjCMethodDecl *M : Cur->methods()) {
                if (M && !M->isImplicit() && isAbstractMethod(M)) {
                    ActiveAbstractSels.insert({M->getSelector().getAsString(), M->isInstanceMethod()});
                }
            }
        }
    }
    return !ActiveAbstractSels.empty();
}

void VeriObjCVisitor::verifyAllAbstractSealedContracts() {
    const SourceManager &SM = Context->getSourceManager();

    struct InheritedAbstractObligation {
        const ObjCInterfaceDecl *Owner = nullptr;
        const ObjCMethodDecl *Method = nullptr;
    };

    auto collectAncestralAbstractObligations = [&](
        const ObjCInterfaceDecl *TargetID,
        std::map<std::pair<std::string, bool>, InheritedAbstractObligation> &Out
    ) {
        llvm::SmallVector<const ObjCInterfaceDecl *, 8> Ancestors;
        for (const ObjCInterfaceDecl *Sup = TargetID->getSuperClass(); Sup; Sup = Sup->getSuperClass()) {
            const ObjCInterfaceDecl *Def = Sup->getDefinition() ? Sup->getDefinition() : Sup;
            Ancestors.push_back(Def);
        }
        std::reverse(Ancestors.begin(), Ancestors.end());

        for (const ObjCInterfaceDecl *Cur : Ancestors) {
            const ObjCImplementationDecl *ImplD = KnownImplementations.lookup(Cur->getCanonicalDecl());
            for (auto It = Out.begin(); It != Out.end(); ) {
                Selector Sel = It->second.Method->getSelector();
                bool IsInst = It->second.Method->isInstanceMethod();
                bool Satisfied = false;
                if (Cur->hasDefinition()) {
                    if (const ObjCMethodDecl *IfaceMD = Cur->getMethod(Sel, IsInst);
                        IfaceMD && !isAbstractMethod(IfaceMD)) {
                        Satisfied = true;
                    }
                }
                if (!Satisfied && ImplD) {
                    if (const ObjCMethodDecl *ImplMD = ImplD->getMethod(Sel, IsInst);
                        ImplMD && ImplMD->hasBody()) {
                        Satisfied = true;
                    }
                }
                if (Satisfied) {
                    It = Out.erase(It);
                } else {
                    ++It;
                }
            }
            if (Cur->hasDefinition() && isSealedClass(Cur) && !isFinalClass(Cur)) {
                for (const ObjCMethodDecl *M : Cur->methods()) {
                    if (M && !M->isImplicit() && isAbstractMethod(M)) {
                        Out[{M->getSelector().getAsString(), M->isInstanceMethod()}] = {Cur, M};
                    }
                }
            }
        }
    };

    for (const ObjCInterfaceDecl *RawID : KnownInterfaces) {
        const ObjCInterfaceDecl *ID = RawID->getDefinition() ? RawID->getDefinition() : RawID;
        if (!ID || isInRuntimeHeader(ID->getLocation()) || SM.isInSystemHeader(ID->getLocation())) {
            continue;
        }
        const ObjCImplementationDecl *ImplD = KnownImplementations.lookup(ID->getCanonicalDecl());

        // 1. Base @implementation must not define a body for any own veriObjC(abstract) method
        if (ImplD && ID->hasDefinition()) {
            for (const ObjCMethodDecl *M : ID->methods()) {
                if (!M || M->isImplicit() || !isAbstractMethod(M)) continue;
                const ObjCMethodDecl *ImplMD = ImplD->getMethod(M->getSelector(), M->isInstanceMethod());
                if (ImplMD && ImplMD->hasBody()) {
                    SourceLocation Loc = ImplMD->getLocation();
                    unsigned Line = SM.getSpellingLineNumber(Loc);
                    unsigned Col  = SM.getSpellingColumnNumber(Loc);
                    llvm::StringRef Sign = M->isInstanceMethod() ? "-" : "+";
                    VERIOBJC_REPORT_CHECK(
                        "VOBJC-DYN-021",
                        Loc,
                        "VeriObjC Violation: Abstract @sealed contract violated: '@implementation %0' defines a body for 'veriObjC(abstract)' method '%1[%0 %2]' at %3:%4; remove the base method body or drop 'veriObjC(abstract)'."
                    ) << ID->getName() << Sign << M->getSelector().getAsString() << Line << Col;
                }
            }
        }

        if (!ID->getSuperClass()) continue;

        std::map<std::pair<std::string, bool>, InheritedAbstractObligation> Obligations;
        collectAncestralAbstractObligations(ID, Obligations);
        if (Obligations.empty()) continue;

        for (const auto &[Key, Ob] : Obligations) {
            Selector Sel = Ob.Method->getSelector();
            bool IsInst = Ob.Method->isInstanceMethod();
            llvm::StringRef Sign = IsInst ? "-" : "+";
            std::string SelStr = Sel.getAsString();

            const ObjCMethodDecl *OwnIfaceMD = ID->hasDefinition() ? ID->getMethod(Sel, IsInst) : nullptr;
            const ObjCMethodDecl *OwnImplMD  = ImplD ? ImplD->getMethod(Sel, IsInst) : nullptr;
            bool HasConcreteIfaceDecl = OwnIfaceMD && !isAbstractMethod(OwnIfaceMD);
            bool HasImplBody = OwnImplMD && OwnImplMD->hasBody();

            if (isFinalClass(ID) && !HasConcreteIfaceDecl && !HasImplBody) {
                SourceLocation Loc = SM.getExpansionLoc(ID->getLocation());
                unsigned Line = SM.getSpellingLineNumber(Loc);
                unsigned Col  = SM.getSpellingColumnNumber(Loc);
                VERIOBJC_REPORT_CHECK(
                    "VOBJC-DYN-021",
                    Loc,
                    "VeriObjC Violation: Abstract @sealed contract violated: concrete final class '%0' at %1:%2 does not implement inherited 'veriObjC(abstract)' method '%3[%4 %5]'."
                ) << ID->getName() << Line << Col << Sign << Ob.Owner->getName() << SelStr;
            } else if (ImplD && HasConcreteIfaceDecl && !HasImplBody) {
                SourceLocation Loc = SM.getExpansionLoc(ImplD->getLocation());
                unsigned Line = SM.getSpellingLineNumber(Loc);
                unsigned Col  = SM.getSpellingColumnNumber(Loc);
                VERIOBJC_REPORT_CHECK(
                    "VOBJC-DYN-021",
                    Loc,
                    "VeriObjC Violation: Abstract @sealed contract violated: '@implementation %0' at %1:%2 omits the method body for inherited 'veriObjC(abstract)' method '%3[%4 %5]'."
                ) << ID->getName() << Line << Col << Sign << Ob.Owner->getName() << SelStr;
            }
        }
    }
}

void VeriObjCVisitor::verifyAllClassExtensions() {
    const SourceManager &SM = Context->getSourceManager();

    for (const ObjCCategoryDecl *Ext : KnownClassExtensions) {
        if (!Ext || !Ext->IsClassExtension()) continue;
        if (isInRuntimeHeader(Ext->getLocation()) || SM.isInSystemHeader(Ext->getLocation())) {
            continue;
        }

        const ObjCInterfaceDecl *RawID = Ext->getClassInterface();
        const ObjCInterfaceDecl *ID = (RawID && RawID->getDefinition()) ? RawID->getDefinition() : RawID;
        if (!ID) continue;

        SourceLocation ExtLoc = SM.getExpansionLoc(Ext->getLocation());
        unsigned ExtLine = SM.getSpellingLineNumber(ExtLoc);
        unsigned ExtCol  = SM.getSpellingColumnNumber(ExtLoc);
        llvm::StringRef ExtFile = llvm::sys::path::filename(SM.getFilename(ExtLoc));

        const ObjCImplementationDecl *ImplD = KnownImplementations.lookup(ID->getCanonicalDecl());
        if (!ImplD) {
            VERIOBJC_REPORT_CHECK(
                "VOBJC-DYN-020",
                ExtLoc,
                "VeriObjC Violation: Invalid anonymous class extension on '%0' in '%1' at %2:%3: '@interface %0 ()' has no matching '@implementation %0' in this translation unit."
            ) << ID->getName() << ExtFile << ExtLine << ExtCol;
            continue;
        }

        SourceLocation ImplLoc = SM.getExpansionLoc(ImplD->getLocation());
        if (SM.getFileID(ExtLoc) != SM.getFileID(ImplLoc)) {
            llvm::StringRef ImplFile = llvm::sys::path::filename(SM.getFilename(ImplLoc));
            VERIOBJC_REPORT_CHECK(
                "VOBJC-DYN-020",
                ExtLoc,
                "VeriObjC Violation: Invalid anonymous class extension on '%0' in '%1' at %2:%3: '@interface %0 ()' must reside in the same implementation file as '@implementation %0' ('%4')."
            ) << ID->getName() << ExtFile << ExtLine << ExtCol << ImplFile;
        }

        if (!Ext->ivar_empty() || (Ext->protocol_begin() != Ext->protocol_end()) || !Ext->properties().empty()) {
            VERIOBJC_REPORT_CHECK(
                "VOBJC-DYN-020",
                ExtLoc,
                "VeriObjC Violation: Invalid anonymous class extension on '%0' at %1:%2: '@interface %0 ()' may only declare private methods (ivars, properties, and protocol conformances must appear on primary '@interface %0')."
            ) << ID->getName() << ExtLine << ExtCol;
        }

        llvm::SmallVector<const ObjCProtocolDecl *, 8> AllProtos;
        llvm::DenseSet<const ObjCProtocolDecl *> SeenProtos;
        if (ID->hasDefinition()) {
            for (const ObjCProtocolDecl *P : ID->all_referenced_protocols()) {
                collectReferencedProtocolsRecursive(P, AllProtos, SeenProtos);
            }
        }

        for (const ObjCMethodDecl *M : Ext->methods()) {
            if (!M || M->isImplicit()) continue;
            Selector Sel = M->getSelector();
            bool IsInst = M->isInstanceMethod();
            llvm::StringRef Sign = IsInst ? "-" : "+";
            std::string SelStr = Sel.getAsString();
            SourceLocation MLoc = M->getLocation();
            unsigned MLine = SM.getSpellingLineNumber(MLoc);
            unsigned MCol  = SM.getSpellingColumnNumber(MLoc);

            std::string ExistingOwner;
            if (ID->hasDefinition() && ID->getMethod(Sel, IsInst)) {
                ExistingOwner = ("@interface " + ID->getName()).str();
            } else {
                for (const ObjCInterfaceDecl *Sup = ID->getSuperClass(); Sup; Sup = Sup->getSuperClass()) {
                    const ObjCInterfaceDecl *SupDef = Sup->getDefinition() ? Sup->getDefinition() : Sup;
                    if (SupDef->getMethod(Sel, IsInst)) {
                        ExistingOwner = ("@interface " + SupDef->getName()).str();
                        break;
                    }
                }
                if (ExistingOwner.empty()) {
                    for (const ObjCProtocolDecl *Proto : AllProtos) {
                        if (Proto->getMethod(Sel, IsInst)) {
                            ExistingOwner = ("@protocol " + Proto->getName()).str();
                            break;
                        }
                    }
                }
            }

            if (!ExistingOwner.empty()) {
                VERIOBJC_REPORT_CHECK(
                    "VOBJC-DYN-020",
                    MLoc,
                    "VeriObjC Violation: Invalid anonymous class extension method '%0[%1 %2]' at %3:%4: selector is already declared on '%5' and must appear on primary '@interface %1', not a private extension."
                ) << Sign << ID->getName() << SelStr << MLine << MCol << ExistingOwner;
            }

            const ObjCMethodDecl *ImplMD = ImplD->getMethod(Sel, IsInst);
            if (!ImplMD || !ImplMD->hasBody()) {
                VERIOBJC_REPORT_CHECK(
                    "VOBJC-DYN-020",
                    MLoc,
                    "VeriObjC Violation: Invalid anonymous class extension method '%0[%1 %2]' at %3:%4: missing method definition in '@implementation %1'."
                ) << Sign << ID->getName() << SelStr << MLine << MCol;
            }
        }
    }
}

bool VeriObjCVisitor::VisitObjCImplementationDecl(ObjCImplementationDecl *D) {
    if (!D) return true;
    if (ObjCInterfaceDecl *ID = D->getClassInterface()) {
        if (!ID->isImplicit() && KnownInterfaceSet.insert(ID->getCanonicalDecl()).second) {
            KnownInterfaces.push_back(ID);
        }
        KnownImplementations[ID->getCanonicalDecl()] = D;
    }
    return true;
}

bool VeriObjCVisitor::VisitObjCCategoryDecl(ObjCCategoryDecl *D) {
    if (!D) return true;
    const SourceManager &SM = Context->getSourceManager();
    if (SM.isInSystemHeader(D->getLocation()) || isInRuntimeHeader(D->getLocation())) {
        return true;
    }
    if (!D->IsClassExtension()) {
        VERIOBJC_REPORT_CHECK(
            "VOBJC-DYN-008",
            D->getLocation(),
            "VeriObjC Violation: Banned categories: Objective-C category '%0' violates closed-world dispatch."
        ) << D->getName();
        return true;
    }
    if (KnownClassExtensionSet.insert(D).second) {
        KnownClassExtensions.push_back(D);
    }
    if (const ObjCInterfaceDecl *ID = D->getClassInterface()) {
        if (!ID->isImplicit() && KnownInterfaceSet.insert(ID->getCanonicalDecl()).second) {
            KnownInterfaces.push_back(ID);
        }
    }
    return true;
}

bool VeriObjCVisitor::VisitObjCCategoryImplDecl(ObjCCategoryImplDecl *D) {
    if (!D || D->getCategoryDecl()) return true;
    const SourceManager &SM = Context->getSourceManager();
    if (SM.isInSystemHeader(D->getLocation()) || isInRuntimeHeader(D->getLocation())) {
        return true;
    }
    VERIOBJC_REPORT_CHECK(
        "VOBJC-DYN-008",
        D->getLocation(),
        "VeriObjC Violation: Banned categories: Objective-C category '%0' violates closed-world dispatch."
    ) << D->getName();
    return true;
}

bool VeriObjCVisitor::VisitObjCPropertyImplDecl(ObjCPropertyImplDecl *D) {
    if (D->getPropertyImplementation() == ObjCPropertyImplDecl::Dynamic) {
        VERIOBJC_REPORT_CHECK(
            "VOBJC-DYN-010",
            D->getLocation(),
            "VeriObjC Violation: Banned dynamic property synthesis: '@dynamic' properties are forbidden in closed-world VeriObjC."
        );
    }
    return true;
}

bool VeriObjCVisitor::VisitObjCAtTryStmt(ObjCAtTryStmt *S) {
    VERIOBJC_REPORT_CHECK(
        "VOBJC-DYN-014",
        S->getAtTryLoc(),
        "VeriObjC Violation: Banned exception unwinding: '@try/@catch/@throw' DWARF unwinding is forbidden; use 'return err from f'."
    );
    return true;
}

bool VeriObjCVisitor::VisitStmtExpr(StmtExpr *E) {
    const SourceManager &SM = Context->getSourceManager();
    SourceLocation Loc = E->getBeginLoc();
    if (!SM.isInSystemHeader(Loc) &&
        !SM.isInSystemMacro(Loc) &&
        !SM.isInSystemHeader(SM.getSpellingLoc(Loc)) &&
        !isInRuntimeHeader(Loc)) {
        VERIOBJC_REPORT_CHECK(
            "VOBJC-META-004",
            Loc,
            "VeriObjC Violation: Banned computation macro: preprocessor statement-expression codegen is forbidden; use vconstexpr."
        );
    }
    return true;
}

bool VeriObjCVisitor::VisitObjCMethodDecl(ObjCMethodDecl *D) {
    if ((isa<ObjCProtocolDecl>(D->getDeclContext()) || hasVeriObjCAnnotation(D, "objc_export")) &&
        isInferredSignatureType(D->getReturnType())) {
        VERIOBJC_REPORT_CHECK(
            "VOBJC-META-006",
            D->getLocation(),
            "VeriObjC Violation: Banned inference in signature position: 'auto' return type is not permitted on protocol or @export methods."
        );
    }
    return true;
}

bool VeriObjCVisitor::VisitFieldDecl(FieldDecl *D) {
    QualType T = D->getType();
    if (T->isObjCIdType()) reportBannedId(D->getLocation());
    if (T->isBlockPointerType()) reportEscapingBlock(D->getLocation());
    return true;
}

bool VeriObjCVisitor::VisitReturnStmt(ReturnStmt *S) {
    if (const Expr *Ret = S->getRetValue(); Ret && Ret->getType()->isBlockPointerType()) {
        reportEscapingBlock(S->getReturnLoc());
    }
    return true;
}

bool VeriObjCVisitor::VisitBinaryOperator(BinaryOperator *BO) {
    if (BO->getOpcode() == BO_Assign && BO->getLHS()->getType()->isBlockPointerType()) {
        reportEscapingBlock(BO->getOperatorLoc());
    }
    return true;
}

bool VeriObjCVisitor::VisitTypedefNameDecl(TypedefNameDecl *D) {
    if (isa<ObjCTypeParamDecl>(D)) return true;
    QualType T = D->getUnderlyingType();
    if (T->isObjCIdType()) reportBannedId(D->getLocation());
    if (hasVeriObjCAnnotation(D, "objc_flat")) checkFlatPayloadType(T, D->getName(), D->getLocation());
    return true;
}

void VeriObjCVisitor::checkPartitionedRecord(const RecordDecl *D) {
    if (!D || !D->isCompleteDefinition()) return;
    static constexpr uint64_t kCachelineBytes = 64u;
    const ASTRecordLayout &Layout = Context->getASTRecordLayout(D);
    const SourceManager &SM = Context->getSourceManager();
    std::string StructName = !D->getName().empty() ? D->getName().str() : std::string("<anonymous @partitioned struct>");

    unsigned Idx = 0u;
    for (const FieldDecl *FD : D->fields()) {
        uint64_t OffsetBytes = Layout.getFieldOffset(Idx) / 8u;
        ++Idx;
        QualType FT = FD->getType();
        if (FT->isArrayType()) {
            QualType ElemTy = FT;
            while (const auto *AT = Context->getAsArrayType(ElemTy)) {
                ElemTy = AT->getElementType();
            }
            uint64_t ElemBytes = Context->getTypeSizeInChars(ElemTy).getQuantity();
            uint64_t ElemAlign = Context->getTypeAlignInChars(ElemTy).getQuantity();
            if (ElemAlign < kCachelineBytes || ElemBytes == 0u ||
                (ElemBytes % kCachelineBytes) != 0u || (OffsetBytes % kCachelineBytes) != 0u) {
                SourceLocation Loc = FD->getLocation();
                unsigned Line = SM.getSpellingLineNumber(Loc);
                unsigned Col = SM.getSpellingColumnNumber(Loc);
                VERIOBJC_REPORT_CHECK(
                    "VOBJC-MEM-030",
                    Loc,
                    "VeriObjC Violation: Cross-thread @partitioned struct '%0' field '%1' shares cache line (element size %2B, alignment %3B < %4B at %5:%6); wrap per-worker slots in vcacheline_slot_def or valign_cacheline."
                ) << StructName << FD->getName() << static_cast<unsigned>(ElemBytes)
                  << static_cast<unsigned>(ElemAlign) << static_cast<unsigned>(kCachelineBytes)
                  << Line << Col;
            }
        } else {
            uint64_t TypeAlign = Context->getTypeAlignInChars(FT).getQuantity();
            uint64_t ExplicitAlign = FD->getMaxAlignment() / 8u;
            uint64_t EffAlign = std::max(TypeAlign, ExplicitAlign);
            uint64_t FieldBytes = Context->getTypeSizeInChars(FT).getQuantity();
            if (EffAlign < kCachelineBytes || (OffsetBytes % kCachelineBytes) != 0u) {
                SourceLocation Loc = FD->getLocation();
                unsigned Line = SM.getSpellingLineNumber(Loc);
                unsigned Col = SM.getSpellingColumnNumber(Loc);
                VERIOBJC_REPORT_CHECK(
                    "VOBJC-MEM-030",
                    Loc,
                    "VeriObjC Violation: Cross-thread @partitioned struct '%0' field '%1' shares cache line (field size %2B, alignment %3B < %4B at %5:%6); mark per-worker fields valign_cacheline or vcacheline_slot_def."
                ) << StructName << FD->getName() << static_cast<unsigned>(FieldBytes)
                  << static_cast<unsigned>(EffAlign) << static_cast<unsigned>(kCachelineBytes)
                  << Line << Col;
            }
        }
    }
}

bool VeriObjCVisitor::VisitRecordDecl(RecordDecl *D) {
    if (D->isCompleteDefinition()) {
        if (hasVeriObjCAnnotation(D, "objc_flat")) {
            checkFlatPayloadType(Context->getTypeDeclType(static_cast<const TypeDecl *>(D)), D->getName(), D->getLocation());
        }
        if (hasVeriObjCAnnotation(D, "objc_partitioned")) {
            checkPartitionedRecord(D);
        }
        checkInterfaceByValueRecord(D, D->getLocation());
    }
    return true;
}

bool VeriObjCVisitor::VisitCastExpr(CastExpr *CE) {
    if (!CE) return true;
    const SourceManager &SM = Context->getSourceManager();
    SourceLocation ExpLoc = SM.getExpansionLoc(CE->getExprLoc());
    if (isInRuntimeHeader(ExpLoc) || SM.isInSystemHeader(ExpLoc)) {
        return true;
    }

    const auto *DstOPT = CE->getType()->getAs<ObjCObjectPointerType>();
    if (!DstOPT) return true;
    const ObjCInterfaceDecl *DstID = DstOPT->getInterfaceDecl();
    if (!DstID || (!isSealedClass(DstID) && !isFinalClass(DstID))) {
        return true;
    }

    const Expr *Sub = CE->getSubExpr();
    if (!Sub) return true;
    const Expr *DirectSub = Sub->IgnoreParens();

    // Avoid duplicate diagnostics when an ImplicitCastExpr wraps an ExplicitCastExpr to ObjC ptr
    if (isa<ImplicitCastExpr>(CE) && isa<ExplicitCastExpr>(DirectSub)) {
        if (const auto *InnerOPT = DirectSub->getType()->getAs<ObjCObjectPointerType>();
            InnerOPT && InnerOPT->getInterfaceDecl()) {
            return true;
        }
    }

    // (1) Same nominal class or valid derived-to-base Objective-C upcast (Sub * -> Base *)
    if (const auto *SrcOPT = DirectSub->getType()->getAs<ObjCObjectPointerType>()) {
        if (const ObjCInterfaceDecl *SrcID = SrcOPT->getInterfaceDecl()) {
            if (DstID->getCanonicalDecl() == SrcID->getCanonicalDecl() ||
                DstID->isSuperClassOf(SrcID)) {
                return true;
            }
        }
    }

    // (2) Null pointer constants (NULL / nullptr / 0 / (void *)0)
    if (Sub->isNullPointerConstant(*Context, Expr::NPC_ValueDependentIsNull) != Expr::NPCK_NotNull) {
        return true;
    }

    // (3) Direct veriobjc_sealed_alloc(...) constructor call from veriobjc_alloc_sealed(Cls, stack_ptr):
    //     Fail-closed (Task 7f.6 #3): requires BOTH exact `sizeof(DstClass)` in Arg(1)
    //     AND matching 16-bit FNV-1a type tag for `DstClass` in Arg(2).
    if (const auto *SubCE = dyn_cast<CallExpr>(Sub->IgnoreParenImpCasts())) {
        if (const FunctionDecl *Callee = SubCE->getDirectCallee();
            Callee && Callee->getName() == "veriobjc_sealed_alloc" && SubCE->getNumArgs() >= 3) {
            bool SizeMatchesClass = false;
            if (const auto *UETT = dyn_cast<UnaryExprOrTypeTraitExpr>(SubCE->getArg(1)->IgnoreParenImpCasts());
                UETT && UETT->getKind() == UETT_SizeOf && UETT->isArgumentType()) {
                if (const auto *SizeObjTy = UETT->getArgumentType()->getAs<ObjCObjectType>()) {
                    if (const ObjCInterfaceDecl *SizeID = SizeObjTy->getInterface()) {
                        SizeMatchesClass = (SizeID->getCanonicalDecl() == DstID->getCanonicalDecl());
                    }
                }
            }

            bool TagMatchesClass = false;
            const Expr *TagArg = SubCE->getArg(2)->IgnoreParenCasts();
            uint16_t ExpectedTag = computeVeriObjCTypeTag(DstID->getName());
            llvm::StringRef AllowedTypedefName;
            if (isFinalClass(DstID) && !DstID->getSuperClass()) {
                if (const auto *ECE = dyn_cast<ExplicitCastExpr>(CE)) {
                    QualType WrittenTy = ECE->getTypeAsWritten();
                    if (const auto *WOPT = WrittenTy->getAs<ObjCObjectPointerType>()) {
                        QualType ObjQTy = WOPT->getPointeeType();
                        if (const auto *TT = ObjQTy->getAs<TypedefType>()) {
                            AllowedTypedefName = TT->getDecl()->getName();
                        }
                    } else if (const auto *WPT = WrittenTy->getAs<PointerType>()) {
                        if (const auto *TT = WPT->getPointeeType()->getAs<TypedefType>()) {
                            AllowedTypedefName = TT->getDecl()->getName();
                        }
                    }
                }
            }
            if (const auto *TagCE = dyn_cast<CallExpr>(TagArg)) {
                if (const FunctionDecl *TagCallee = TagCE->getDirectCallee();
                    TagCallee && TagCallee->getName() == "veriobjc_type_tag_from_name" &&
                    TagCE->getNumArgs() == 1) {
                    if (const auto *SL = dyn_cast<StringLiteral>(TagCE->getArg(0)->IgnoreParenImpCasts());
                        SL && SL->isOrdinary()) {
                        TagMatchesClass = (SL->getString() == DstID->getName()) ||
                                          (!AllowedTypedefName.empty() && SL->getString() == AllowedTypedefName);
                    }
                }
            } else if (!TagArg->isValueDependent()) {
                Expr::EvalResult TagEval;
                if (TagArg->EvaluateAsInt(TagEval, *Context)) {
                    uint64_t ActualTag = TagEval.Val.getInt().getZExtValue();
                    TagMatchesClass = (ActualTag == ExpectedTag) ||
                                      (!AllowedTypedefName.empty() &&
                                       ActualTag == computeVeriObjCTypeTag(AllowedTypedefName));
                }
            }

            if (SizeMatchesClass && TagMatchesClass) {
                if (isAbstractSealedClass(DstID)) {
                    unsigned Line = SM.getSpellingLineNumber(ExpLoc);
                    unsigned Col = SM.getSpellingColumnNumber(ExpLoc);
                    VERIOBJC_REPORT_CHECK(
                        "VOBJC-DYN-021",
                        ExpLoc,
                        "VeriObjC Violation: Abstract @sealed contract violated: cannot instantiate abstract class '%0' via 'veriobjc_alloc_sealed(%0, ...)' at %1:%2; allocate a concrete 'veriObjC(sealed, final)' subclass that implements all 'veriObjC(abstract)' methods."
                    ) << DstID->getName() << Line << Col;
                }
                return true;
            }
        }
    }

    unsigned Line = SM.getSpellingLineNumber(ExpLoc);
    unsigned Col = SM.getSpellingColumnNumber(ExpLoc);
    VERIOBJC_REPORT_CHECK(
        "VOBJC-DYN-018",
        ExpLoc,
        "VeriObjC Violation: Banned raw or unchecked pointer cast to @sealed/@final class '%0' from '%1' at %2:%3; allocate tagged instances via 'veriobjc_alloc_sealed(%0, stack)'."
    ) << DstID->getName() << DirectSub->getType().getAsString() << Line << Col;
    return true;
}

bool VeriObjCVisitor::VisitCallExpr(CallExpr *E) {
    const FunctionDecl *FD = E->getDirectCallee();
    if (!FD) return true;

    llvm::StringRef Name = FD->getName();
    if (Name == "NSClassFromString" || Name == "class_copyMethodList" ||
        Name == "objc_getClass" || Name == "objc_msgSend") {
        VERIOBJC_REPORT_CHECK(
            "VOBJC-DYN-006",
            E->getExprLoc(),
            "VeriObjC Violation: Banned Apple runtime reflection: Banned use of dynamic runtime reflection or swizzling function '%0'."
        ) << Name;
    } else if (Name == "method_exchangeImplementations" || Name == "class_replaceMethod") {
        VERIOBJC_REPORT_CHECK(
            "VOBJC-DYN-007",
            E->getExprLoc(),
            "VeriObjC Violation: Banned runtime method surgery: Banned use of dynamic runtime reflection or swizzling function '%0'."
        ) << Name;
    } else if (Name == "dispatch_async" || Name == "pthread_create") {
        llvm::StringRef CallFile = Context->getSourceManager().getFilename(
            Context->getSourceManager().getExpansionLoc(E->getExprLoc())
        );
        bool IsHostHarnessHelper =
            Name == "pthread_create" &&
            (CallFile.contains("/host/include/") || CallFile.starts_with("host/include/"));
        if (!IsHostHarnessHelper) {
            VERIOBJC_REPORT_CHECK(
                "VOBJC-DYN-013",
                E->getExprLoc(),
                "VeriObjC Violation: Banned runtime scheduling on constrained paths: '%0' spawns dynamic threads or queues."
            ) << Name;
        }
    } else if (Name == "free") {
        VERIOBJC_REPORT_CHECK(
            "VOBJC-MEM-009",
            E->getExprLoc(),
            "VeriObjC Violation: Banned allocator mixing: C heap 'free' cannot be mixed with VeriObjC arenas or pools."
        );
    } else if (Name == "malloc" || Name == "calloc" || Name == "realloc") {
        VERIOBJC_REPORT_CHECK(
            "VOBJC-MEM-004",
            E->getExprLoc(),
            "VeriObjC Violation: @alloc not permitted in @nolatency context: heap allocation '%0' is banned."
        ) << Name;
    } else if (Name == "veriobjc_channel_send" && E->getNumArgs() >= 2) {
        QualType ArgTy = E->getArg(1)->IgnoreParenCasts()->getType();
        if (ArgTy->isPointerType()) {
            QualType PointeeTy = ArgTy->getPointeeType();
            checkFlatPayloadType(PointeeTy, PointeeTy.getAsString(), E->getArg(1)->getExprLoc());
        }
    } else if (Name == "__veriobjc_stream_zip" && E->getNumArgs() >= 4) {
        verifyStreamZipCall(E);
    } else if (Name == "__veriobjc_check_context_cap" && E->getNumArgs() >= 2) {
        int64_t Req = 0, Cap = 0;
        if (evalConstPair(E->getArg(0), E->getArg(1), Req, Cap) && Req > Cap) {
            VERIOBJC_REPORT_CHECK(
                "VOBJC-HW-002",
                E->getExprLoc(),
                "VeriObjC Violation: Context cap exceeded — compile error: requested %0 tokens exceeds declared ContextCap of %1."
            ) << static_cast<int>(Req) << static_cast<int>(Cap);
        }
    } else if (Name == "__veriobjc_verify_reduce_latency" && E->getNumArgs() >= 2) {
        verifyReduceLatencyCall(E);
    } else if (Name == "__veriobjc_mono_instantiate") {
        handleMonoInstantiateCall(E);
    } else if (Name == "__veriobjc_dag_edge") {
        recordDAGEdgeCall(E);
    }
    return true;
}

bool VeriObjCVisitor::VisitObjCMessageExpr(ObjCMessageExpr *E) {
    if (const Expr *Recv = E->getInstanceReceiver()) {
        const Expr *Stripped = Recv->IgnoreParenImpCasts();
        if (Stripped->isNullPointerConstant(*Context, Expr::NPC_ValueDependentIsNull) != Expr::NPCK_NotNull ||
            Recv->getType()->getNullability() == NullabilityKind::Nullable) {
            VERIOBJC_REPORT_CHECK(
                "VOBJC-DYN-005",
                E->getExprLoc(),
                "VeriObjC Violation: Banned nil messaging on unproven pointer; prove non-null or use vvariant."
            );
            return true;
        }
    }

    std::string SelStr = E->getSelector().getAsString();
    llvm::StringRef SelRef(SelStr);
    if (SelRef == "setValue:forKey:" || SelRef == "valueForKey:" || SelRef.starts_with("addObserver:")) {
        VERIOBJC_REPORT_CHECK(
            "VOBJC-DYN-009",
            E->getSelectorStartLoc(),
            "VeriObjC Violation: Banned key-value coding/observation: selector '%0' requires dynamic runtime introspection."
        ) << SelStr;
        return true;
    }
    if (SelRef.starts_with("performSelector:")) {
        VERIOBJC_REPORT_CHECK(
            "VOBJC-DYN-011",
            E->getSelectorStartLoc(),
            "VeriObjC Violation: Banned deferred dynamic dispatch: '%0' cannot be statically resolved."
        ) << SelStr;
        return true;
    }
    if (SelRef.starts_with("detachNewThreadSelector:")) {
        VERIOBJC_REPORT_CHECK(
            "VOBJC-DYN-013",
            E->getSelectorStartLoc(),
            "VeriObjC Violation: Banned runtime scheduling on constrained paths: '%0' spawns dynamic threads."
        ) << SelStr;
        return true;
    }

    ObjCInterfaceDecl *ReceiverClass = E->getReceiverInterface();
    if (!ReceiverClass) {
        VERIOBJC_REPORT_CHECK(
            "VOBJC-DYN-003",
            E->getExprLoc(),
            "VeriObjC Violation: Dynamic message dispatch requires an explicitly typed receiver."
        );
        return true;
    }
    if (!E->getMethodDecl()) {
        VERIOBJC_REPORT_CHECK(
            "VOBJC-DYN-004",
            E->getSelectorStartLoc(),
            "VeriObjC Violation: Unresolved selector '%0' on class '%1'. Closed-world dispatch requires all methods to be statically declared."
        ) << SelStr << ReceiverClass->getName();
        return true;
    }

    // Enforce @implementation-private encapsulation on @interface Cls () methods (VOBJC-DYN-020)
    for (const ObjCInterfaceDecl *Cur = ReceiverClass; Cur; Cur = Cur->getSuperClass()) {
        const ObjCInterfaceDecl *Def = Cur->getDefinition() ? Cur->getDefinition() : Cur;
        if (Def->hasDefinition() && Def->getMethod(E->getSelector(), E->isInstanceMessage())) {
            break; // Public @interface method
        }
        if (findClassExtensionMethodOnClass(Def, E->getSelector(), E->isInstanceMessage())) {
            if (!ActiveImplInterface || ActiveImplInterface->getCanonicalDecl() != Def->getCanonicalDecl()) {
                const SourceManager &SM = Context->getSourceManager();
                SourceLocation SiteLoc = SM.getFileLoc(E->getExprLoc());
                unsigned Line = SM.getSpellingLineNumber(SiteLoc);
                unsigned Col  = SM.getSpellingColumnNumber(SiteLoc);
                llvm::StringRef Sign = E->isInstanceMessage() ? "-" : "+";
                VERIOBJC_REPORT_CHECK(
                    "VOBJC-DYN-020",
                    SiteLoc,
                    "VeriObjC Violation: Invalid anonymous class extension usage: private method '%0[%1 %2]' at %3:%4 declared in '@interface %1 ()' cannot be messaged outside '@implementation %1'."
                ) << Sign << Def->getName() << SelStr << Line << Col;
            }
            break;
        }
    }
    return true;
}

} // namespace veriobjc
