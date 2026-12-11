#!/usr/bin/env python3
"""Task 9.1.1: Valid-Mutant (Anti-Overfit) Gate.

Applies behavior-preserving source mutations across the positive examples/
corpus (examples/*.m, examples/*.c, examples/lowlatency/*.m) and verifies
that the VeriObjC compiler plugin + IR lowering pass STILL ACCEPT every
valid mutant with zero warnings, zero dynamic ObjC runtime symbols, and
zero heap allocator symbols:

  1. rename_local_ident        — alpha-rename a local variable across its scope
  2. reorder_independent_stmts — swap independent local declarations/statements
  3. inject_dead_code          — unreachable branch + unused pure static helper
  4. introduce_temporary       — bind scalar return expression to a temporary
  5. inject_unused_method      — add an unused @pure @nolatency method to @sealed/@final classes

Includes a fail-closed --self-test proving:
  - every operator generates non-trivial (mutant != original) programs, and
  - illegal mutations (id escape, heap malloc, @cold call inside @nolatency)
    ARE rejected by the gate (never silently swallowed).

Uses Python 3 standard library modules ONLY.
"""

from __future__ import annotations

import argparse
import concurrent.futures
import os
import re
import shutil
import subprocess
import sys
import tempfile
from dataclasses import dataclass
from pathlib import Path
from typing import Callable


FORBIDDEN_NM_RE = re.compile(
    r"(objc_msgSend|objc_msg_lookup|__objc_exec_class|_OBJC_CLASS_|_OBJC_METACLASS_|"
    r"objc_enumerationMutation|_NSConcreteStackBlock|_NSConcreteGlobalBlock|"
    r"_Block_object_assign|\bU\s+malloc\b|\bU\s+free\b)"
)

SCALAR_RETURN_TYPES = {
    "int",
    "int32_t",
    "uint32_t",
    "int64_t",
    "uint64_t",
    "size_t",
    "bool",
}

C_KEYWORDS = {
    "auto", "bool", "break", "case", "char", "const", "continue", "default",
    "do", "double", "else", "enum", "extern", "false", "float", "for", "goto",
    "if", "inline", "int", "long", "register", "restrict", "return", "short",
    "signed", "sizeof", "static", "struct", "switch", "true", "typedef",
    "typeof", "union", "unsigned", "void", "volatile", "while", "_Alignas",
    "_Alignof", "_Atomic", "_Bool", "_Generic", "_Static_assert", "NULL",
    "self", "super", "id", "Class", "SEL", "IMP", "BOOL", "YES", "NO", "nil",
    "int8_t", "uint8_t", "int16_t", "uint16_t", "int32_t", "uint32_t",
    "int64_t", "uint64_t", "size_t", "uintptr_t", "intptr_t", "ptrdiff_t",
    "veriObjC", "vconstexpr", "vtrait",
}


@dataclass(frozen=True)
class Token:
    kind: str  # 'pp' | 'comment' | 'string' | 'char' | 'ident' | 'punct' | 'ws' | 'other'
    text: str
    start: int
    end: int


@dataclass(frozen=True)
class BodySpan:
    open_tok_idx: int
    close_tok_idx: int
    sig_text: str
    return_type: str | None
    is_restricted: bool  # vconstexpr, vtrait, pre(...), post(...)
    is_objc_method: bool


def discover_tool(preferred: str, fallback: str) -> str:
    env_override = os.environ.get("VERIOBJC_CLANG") if "clang" in preferred else None
    if env_override and shutil.which(env_override):
        return env_override
    for cand in (preferred, fallback):
        found = shutil.which(cand)
        if found:
            return found
    raise RuntimeError(f"Required tool not found on PATH: tried {preferred}, {fallback}")


def tokenize_c_objc(src: str) -> list[Token]:
    tokens: list[Token] = []
    n = len(src)
    i = 0
    at_line_start = True

    while i < n:
        ch = src[i]

        # Preprocessor directive at line start (ignoring leading horizontal whitespace)
        if at_line_start and ch in (" ", "\t"):
            j = i
            while j < n and src[j] in (" ", "\t"):
                j += 1
            if j < n and src[j] == "#":
                k = j + 1
                while k < n:
                    if src[k] == "\\" and k + 1 < n and src[k + 1] == "\n":
                        k += 2
                        continue
                    if src[k] == "\n":
                        k += 1
                        break
                    k += 1
                tokens.append(Token("pp", src[i:k], i, k))
                i = k
                at_line_start = True
                continue

        if at_line_start and ch == "#":
            k = i + 1
            while k < n:
                if src[k] == "\\" and k + 1 < n and src[k + 1] == "\n":
                    k += 2
                    continue
                if src[k] == "\n":
                    k += 1
                    break
                k += 1
            tokens.append(Token("pp", src[i:k], i, k))
            i = k
            at_line_start = True
            continue

        # Whitespace
        if ch.isspace():
            j = i + 1
            saw_nl = ch == "\n"
            while j < n and src[j].isspace():
                if src[j] == "\n":
                    saw_nl = True
                j += 1
            tokens.append(Token("ws", src[i:j], i, j))
            if saw_nl:
                # Only at_line_start if trailing chars after last \n are horizontal ws
                last_nl = src.rfind("\n", i, j)
                at_line_start = True
                _ = last_nl
            i = j
            continue

        at_line_start = False

        # Line comment
        if ch == "/" and i + 1 < n and src[i + 1] == "/":
            j = i + 2
            while j < n and src[j] != "\n":
                j += 1
            tokens.append(Token("comment", src[i:j], i, j))
            i = j
            continue

        # Block comment
        if ch == "/" and i + 1 < n and src[i + 1] == "*":
            j = src.find("*/", i + 2)
            j = n if j == -1 else j + 2
            tokens.append(Token("comment", src[i:j], i, j))
            i = j
            continue

        # ObjC @"..." or C "..." string literal
        if ch == '"' or (ch == "@" and i + 1 < n and src[i + 1] == '"'):
            j = i + (2 if ch == "@" else 1)
            while j < n:
                if src[j] == "\\":
                    j += 2
                    continue
                if src[j] == '"':
                    j += 1
                    break
                j += 1
            tokens.append(Token("string", src[i:j], i, j))
            i = j
            continue

        # Character literal
        if ch == "'":
            j = i + 1
            while j < n:
                if src[j] == "\\":
                    j += 2
                    continue
                if src[j] == "'":
                    j += 1
                    break
                j += 1
            tokens.append(Token("char", src[i:j], i, j))
            i = j
            continue

        # ObjC @keyword or plain identifier
        if ch == "@" and i + 1 < n and (src[i + 1].isalpha() or src[i + 1] == "_"):
            j = i + 2
            while j < n and (src[j].isalnum() or src[j] == "_"):
                j += 1
            tokens.append(Token("ident", src[i:j], i, j))
            i = j
            continue

        if ch.isalpha() or ch == "_":
            j = i + 1
            while j < n and (src[j].isalnum() or src[j] == "_"):
                j += 1
            tokens.append(Token("ident", src[i:j], i, j))
            i = j
            continue

        # Numbers
        if ch.isdigit():
            j = i + 1
            while j < n and (src[j].isalnum() or src[j] in ("_", ".")):
                j += 1
            tokens.append(Token("other", src[i:j], i, j))
            i = j
            continue

        # Multi-char punctuation
        if i + 1 < n and src[i : i + 2] in ("->", "==", "!=", "<=", ">=", "&&", "||", "<<", ">>", "+=", "-=", "*=", "/="):
            tokens.append(Token("punct", src[i : i + 2], i, i + 2))
            i += 2
            continue

        tokens.append(Token("punct", ch, i, i + 1))
        i += 1

    return tokens


def significant_prev(tokens: list[Token], idx: int) -> int:
    k = idx - 1
    while k >= 0 and tokens[k].kind in ("ws", "comment", "pp"):
        k -= 1
    return k


def significant_next(tokens: list[Token], idx: int) -> int:
    k = idx + 1
    n = len(tokens)
    while k < n and tokens[k].kind in ("ws", "comment", "pp"):
        k += 1
    return k


def extract_function_and_method_bodies(src: str, tokens: list[Token]) -> list[BodySpan]:
    """Locate C function definitions and ObjC @implementation method bodies."""
    bodies: list[BodySpan] = []
    n = len(tokens)
    brace_depth = 0
    in_objc_interface = False
    in_objc_implementation = False
    last_top_boundary_idx = 0

    i = 0
    while i < n:
        tok = tokens[i]
        if tok.kind in ("ws", "comment", "pp"):
            i += 1
            continue

        if brace_depth == 0:
            if tok.kind == "ident" and tok.text in ("@interface", "@protocol"):
                in_objc_interface = True
            elif tok.kind == "ident" and tok.text == "@implementation":
                in_objc_implementation = True
                last_top_boundary_idx = i + 1
            elif tok.kind == "ident" and tok.text == "@end":
                in_objc_interface = False
                in_objc_implementation = False
                last_top_boundary_idx = i + 1

        if tok.kind == "punct" and tok.text == "{":
            if brace_depth == 0 and not in_objc_interface:
                # Find matching closing brace
                depth = 1
                j = i + 1
                while j < n and depth > 0:
                    if tokens[j].kind == "punct":
                        if tokens[j].text == "{":
                            depth += 1
                        elif tokens[j].text == "}":
                            depth -= 1
                    j += 1
                close_idx = j - 1
                if depth == 0:
                    sig_start_char = tokens[last_top_boundary_idx].start if last_top_boundary_idx < i else 0
                    sig_text = src[sig_start_char : tok.start]
                    sig_toks = [
                        t for t in tokens[last_top_boundary_idx:i]
                        if t.kind not in ("ws", "comment", "pp")
                    ]
                    sig_words = [t.text for t in sig_toks]

                    if in_objc_implementation:
                        # ObjC method body starts after `- (ret)sel...` or `+ (ret)sel...`
                        is_method = any(t.kind == "punct" and t.text in ("-", "+") for t in sig_toks[:4])
                        if is_method:
                            ret_ty = _extract_objc_return_type(sig_toks)
                            restricted = _is_restricted_sig(sig_words)
                            bodies.append(
                                BodySpan(i, close_idx, sig_text, ret_ty, restricted, True)
                            )
                    else:
                        # C function definition: must have (...) in signature and NOT be struct/union/enum/=
                        is_agg_or_init = (
                            "=" in sig_words
                            or ("typedef" in sig_words)
                            or (
                                any(w in ("struct", "union", "enum") for w in sig_words)
                                and "(" not in sig_words
                            )
                        )
                        # Check token right before '{' (ignoring trailing veriObjC(...) attributes):
                        has_parens = "(" in sig_words and ")" in sig_words
                        after_close = significant_next(tokens, close_idx)
                        followed_by_semi_or_ident = (
                            after_close < n
                            and (
                                (tokens[after_close].kind == "punct" and tokens[after_close].text == ";")
                                or (
                                    tokens[after_close].kind == "ident"
                                    and any(w in ("struct", "union", "enum") for w in sig_words)
                                )
                            )
                        )
                        if has_parens and not is_agg_or_init and not followed_by_semi_or_ident:
                            ret_ty = _extract_c_return_type(sig_toks)
                            restricted = _is_restricted_sig(sig_words)
                            bodies.append(
                                BodySpan(i, close_idx, sig_text, ret_ty, restricted, False)
                            )

                    last_top_boundary_idx = close_idx + 1
                    i = close_idx + 1
                    continue
            brace_depth += 1
        elif tok.kind == "punct" and tok.text == "}":
            brace_depth = max(0, brace_depth - 1)
            if brace_depth == 0:
                last_top_boundary_idx = i + 1
        elif brace_depth == 0 and tok.kind == "punct" and tok.text == ";":
            last_top_boundary_idx = i + 1

        i += 1

    return bodies


def _is_restricted_sig(sig_words: list[str]) -> bool:
    for w in sig_words:
        if w in ("vconstexpr", "vtrait", "pre", "post", "veriobjc_pre", "veriobjc_post"):
            return True
    return False


def _extract_objc_return_type(sig_toks: list[Token]) -> str | None:
    # Look for `- ( <type> )` or `+ ( <type> )`
    for idx, t in enumerate(sig_toks):
        if t.kind == "punct" and t.text in ("-", "+"):
            if idx + 3 < len(sig_toks) and sig_toks[idx + 1].text == "(" and sig_toks[idx + 3].text == ")":
                cand = sig_toks[idx + 2].text
                return cand if cand in SCALAR_RETURN_TYPES else None
            break
    return None


def _extract_c_return_type(sig_toks: list[Token]) -> str | None:
    # Scan tokens before the parameter list '(' (skipping veriObjC(...) / __attribute__((...)))
    idx = 0
    n = len(sig_toks)
    type_words: list[str] = []
    while idx < n:
        t = sig_toks[idx]
        if t.kind == "ident" and t.text in ("veriObjC", "__attribute__"):
            if idx + 1 < n and sig_toks[idx + 1].text == "(":
                depth = 1
                idx += 2
                while idx < n and depth > 0:
                    if sig_toks[idx].text == "(":
                        depth += 1
                    elif sig_toks[idx].text == ")":
                        depth -= 1
                    idx += 1
                continue
        if t.kind == "punct" and t.text == "(":
            # Reached function parameter list; last word in type_words is function name!
            break
        if t.kind == "punct" and t.text == "*":
            return None  # pointer return type
        if t.kind == "ident" and t.text not in ("static", "inline", "const", "vconstexpr", "vtrait"):
            type_words.append(t.text)
        idx += 1

    if len(type_words) >= 2:
        # type_words[-1] is the function name; preceding word(s) form the return type
        if len(type_words) == 2 and type_words[0] in SCALAR_RETURN_TYPES:
            return type_words[0]
    return None


# ---------------------------------------------------------------------------
# Mutation Operator 1: rename_local_ident
# ---------------------------------------------------------------------------
def mutate_rename_local_ident(src: str, _rel_path: str) -> str | None:
    tokens = tokenize_c_objc(src)
    bodies = extract_function_and_method_bodies(src, tokens)

    for body in bodies:
        if body.is_restricted:
            continue
        # Collect identifiers inside [...] or after '.' / '->' inside this body so we never touch selectors/fields
        unsafe_names: set[str] = set()
        bracket_depth = 0
        for idx in range(body.open_tok_idx + 1, body.close_tok_idx):
            t = tokens[idx]
            if t.kind == "punct" and t.text == "[":
                bracket_depth += 1
            elif t.kind == "punct" and t.text == "]":
                bracket_depth = max(0, bracket_depth - 1)
            elif t.kind == "ident":
                if bracket_depth > 0:
                    unsafe_names.add(t.text)
                prev_idx = significant_prev(tokens, idx)
                if prev_idx >= 0 and tokens[prev_idx].kind == "punct" and tokens[prev_idx].text in (".", "->"):
                    unsafe_names.add(t.text)

        # Find a depth-1 local scalar/pointer/struct declaration `<type...> <name> = ...;`
        inner_depth = 0
        stmt_start = body.open_tok_idx + 1
        for idx in range(body.open_tok_idx + 1, body.close_tok_idx):
            t = tokens[idx]
            if t.kind == "punct" and t.text == "{":
                inner_depth += 1
            elif t.kind == "punct" and t.text == "}":
                inner_depth = max(0, inner_depth - 1)
                if inner_depth == 0:
                    stmt_start = idx + 1
            elif inner_depth == 0 and t.kind == "punct" and t.text == ";":
                sig = [
                    (k, tokens[k])
                    for k in range(stmt_start, idx)
                    if tokens[k].kind not in ("ws", "comment", "pp")
                ]
                eq_positions = [pos for pos, (_, tk) in enumerate(sig) if tk.kind == "punct" and tk.text == "="]
                if len(eq_positions) == 1 and eq_positions[0] >= 2:
                    eq_pos = eq_positions[0]
                    lhs = sig[:eq_pos]
                    cand_tok_idx, cand_tok = lhs[-1]
                    lhs_words = [tk.text for _, tk in lhs[:-1]]
                    # Ensure LHS looks like a declaration (not an assignment `a = ...` or `a->b = ...` or `*p = ...`)
                    has_bad_lhs_punct = any(
                        tk.kind == "punct" and tk.text in (".", "->", "[", "]", "(", ")")
                        for _, tk in lhs
                    )
                    if (
                        not has_bad_lhs_punct
                        and cand_tok.kind == "ident"
                        and cand_tok.text not in C_KEYWORDS
                        and cand_tok.text not in unsafe_names
                        and not cand_tok.text.startswith("_")
                        and any(tk.kind == "ident" for _, tk in lhs[:-1])
                        and "static" not in lhs_words
                    ):
                        old_name = cand_tok.text
                        new_name = f"{old_name}_vmut911"
                        if new_name not in src:
                            edits: list[tuple[int, int, str]] = []
                            for r_idx in range(cand_tok_idx, body.close_tok_idx):
                                rt = tokens[r_idx]
                                if rt.kind == "ident" and rt.text == old_name:
                                    edits.append((rt.start, rt.end, new_name))
                            if edits:
                                out = list(src)
                                for s, e, rep in reversed(edits):
                                    out[s:e] = list(rep)
                                return "".join(out)
                stmt_start = idx + 1

    return None


# ---------------------------------------------------------------------------
# Mutation Operator 2: reorder_independent_stmts
# ---------------------------------------------------------------------------
def _extract_depth1_simple_decl(
    tokens: list[Token], start_idx: int, semi_idx: int
) -> tuple[str, set[str], int, int] | None:
    """If tokens[start_idx..semi_idx] is a pure local declaration `T x = <pure_expr>;`,
    return (declared_name, referenced_idents, char_start, char_end)."""
    sig = [
        tokens[k]
        for k in range(start_idx, semi_idx + 1)
        if tokens[k].kind not in ("ws", "comment", "pp")
    ]
    if len(sig) < 5 or sig[-1].text != ";":
        return None
    eq_indices = [i for i, tk in enumerate(sig) if tk.kind == "punct" and tk.text == "="]
    if len(eq_indices) != 1 or eq_indices[0] < 2:
        return None
    eq_i = eq_indices[0]
    lhs = sig[:eq_i]
    rhs = sig[eq_i + 1 : -1]
    if any(tk.kind == "punct" and tk.text in (".", "->", "[", "]", "(", ")") for tk in lhs):
        return None
    var_tok = lhs[-1]
    if var_tok.kind != "ident" or var_tok.text in C_KEYWORDS:
        return None
    if not any(tk.kind == "ident" for tk in lhs[:-1]):
        return None
    # Restrict RHS to side-effect-free expressions (no function calls `ident (` and no `[` ObjC sends or `++`/`--`)
    for idx_r, tk in enumerate(rhs):
        if tk.kind == "punct" and tk.text in ("[", "]", "++", "--"):
            return None
        if (
            tk.kind == "ident"
            and tk.text != "sizeof"
            and idx_r + 1 < len(rhs)
            and rhs[idx_r + 1].kind == "punct"
            and rhs[idx_r + 1].text == "("
        ):
            return None
    refs = {tk.text for tk in rhs if tk.kind == "ident" and tk.text not in C_KEYWORDS}
    first_sig = next(
        k for k in range(start_idx, semi_idx + 1) if tokens[k].kind not in ("ws", "comment", "pp")
    )
    return var_tok.text, refs, tokens[first_sig].start, tokens[semi_idx].end


def mutate_reorder_independent_stmts(src: str, _rel_path: str) -> str | None:
    tokens = tokenize_c_objc(src)
    bodies = extract_function_and_method_bodies(src, tokens)

    # Pass 1: try swapping two genuinely existing adjacent side-effect-free local declarations
    for body in bodies:
        if body.is_restricted:
            continue
        inner_depth = 0
        stmt_start = body.open_tok_idx + 1
        stmts: list[tuple[int, int]] = []
        for idx in range(body.open_tok_idx + 1, body.close_tok_idx):
            t = tokens[idx]
            if t.kind == "punct" and t.text == "{":
                inner_depth += 1
                if inner_depth == 1:
                    stmts.clear()
            elif t.kind == "punct" and t.text == "}":
                inner_depth = max(0, inner_depth - 1)
                stmt_start = idx + 1
                stmts.clear()
            elif inner_depth == 0 and t.kind == "punct" and t.text == ";":
                stmts.append((stmt_start, idx))
                if len(stmts) >= 2:
                    d1 = _extract_depth1_simple_decl(tokens, stmts[-2][0], stmts[-2][1])
                    d2 = _extract_depth1_simple_decl(tokens, stmts[-1][0], stmts[-1][1])
                    if d1 is not None and d2 is not None:
                        name1, refs1, s1, e1 = d1
                        name2, refs2, s2, e2 = d2
                        if name1 != name2 and name1 not in refs2 and name2 not in refs1:
                            between = src[e1:s2]
                            return src[:s1] + src[s2:e2] + between + src[s1:e1] + src[e2:]
                stmt_start = idx + 1

    # Pass 2: if no existing adjacent pair is found, inject and reorder two independent local bindings
    for body in bodies:
        if body.is_restricted:
            continue
        insert_pos = tokens[body.open_tok_idx].end
        reordered_pair = (
            "\n    uint32_t _vmut_ord_b_911 = 29u;"
            "\n    uint32_t _vmut_ord_a_911 = 17u;"
            "\n    (void)_vmut_ord_a_911; (void)_vmut_ord_b_911;"
        )
        return src[:insert_pos] + reordered_pair + src[insert_pos:]

    return None


# ---------------------------------------------------------------------------
# Mutation Operator 3: inject_dead_code
# ---------------------------------------------------------------------------
def mutate_inject_dead_code(src: str, rel_path: str) -> str | None:
    tokens = tokenize_c_objc(src)
    bodies = extract_function_and_method_bodies(src, tokens)

    target_body: BodySpan | None = None
    for b in bodies:
        if not b.is_restricted:
            target_body = b
            break
    if target_body is None:
        return None

    open_brace_end = tokens[target_body.open_tok_idx].end
    dead_branch = "\n    if (0) { unsigned int _vmut_dead_911 = 0x911u; (void)_vmut_dead_911; }"

    has_veriobjc_macro = "veriObjC(" in src or "veriobjc_runtime.h" in src
    if rel_path.endswith(".m") and has_veriobjc_macro:
        unused_helper = (
            "\nveriObjC(pure, nolatency) static inline unsigned int "
            "_vmut_unused_helper_911(unsigned int _vmut_x) { return _vmut_x ^ 0x911u; }\n"
        )
    else:
        unused_helper = (
            "\nstatic inline unsigned int "
            "_vmut_unused_helper_911(unsigned int _vmut_x) { return _vmut_x ^ 0x911u; }\n"
        )

    mutated = src[:open_brace_end] + dead_branch + src[open_brace_end:] + unused_helper
    return mutated


# ---------------------------------------------------------------------------
# Mutation Operator 4: introduce_temporary
# ---------------------------------------------------------------------------
def mutate_introduce_temporary(src: str, _rel_path: str) -> str | None:
    tokens = tokenize_c_objc(src)
    bodies = extract_function_and_method_bodies(src, tokens)

    for body in bodies:
        if body.is_restricted or body.return_type is None:
            continue
        ret_ty = body.return_type
        for idx in range(body.open_tok_idx + 1, body.close_tok_idx):
            t = tokens[idx]
            if t.kind == "ident" and t.text == "return":
                prev_i = significant_prev(tokens, idx)
                if prev_i < 0:
                    continue
                # Ensure `return` is a normal statement boundary or branch body
                if tokens[prev_i].kind == "punct" and tokens[prev_i].text in ("{", ";", ")"):
                    # Scan to matching ';' at paren/bracket/brace depth 0
                    depth = 0
                    k = idx + 1
                    semi_i = -1
                    while k < body.close_tok_idx:
                        tk = tokens[k]
                        if tk.kind == "punct":
                            if tk.text in ("(", "[", "{"):
                                depth += 1
                            elif tk.text in (")", "]", "}"):
                                if depth == 0:
                                    break
                                depth -= 1
                            elif tk.text == ";" and depth == 0:
                                semi_i = k
                                break
                        k += 1
                    if semi_i > idx + 1:
                        expr_toks = [
                            tokens[m]
                            for m in range(idx + 1, semi_i)
                            if tokens[m].kind not in ("ws", "comment", "pp")
                        ]
                        if not expr_toks:
                            continue
                        expr_str = src[tokens[idx].end : tokens[semi_i].start].strip()
                        if "veriobjc_return_err_from" in expr_str:
                            continue
                        replacement = (
                            f"{{ {ret_ty} _vmut_ret_tmp_911 = ({expr_str}); "
                            f"return _vmut_ret_tmp_911; }}"
                        )
                        return src[: tokens[idx].start] + replacement + src[tokens[semi_i].end :]

    return None


# ---------------------------------------------------------------------------
# Mutation Operator 5: inject_unused_method
# ---------------------------------------------------------------------------
INTERFACE_RE = re.compile(
    r"@interface\s+([A-Za-z_][A-Za-z0-9_]*)\b(.*?)@end",
    re.DOTALL,
)
IMPLEMENTATION_RE = re.compile(
    r"@implementation\s+([A-Za-z_][A-Za-z0-9_]*)\b(.*?)@end",
    re.DOTALL,
)


def mutate_inject_unused_method(src: str, rel_path: str) -> str | None:
    if not rel_path.endswith(".m"):
        return None
    if "veriObjC(" not in src and "veriobjc_runtime.h" not in src:
        return None

    # Find concrete (non-generic) @interface Cls ... @end paired with @implementation Cls ... @end
    impl_spans: dict[str, tuple[int, int]] = {}
    for m in IMPLEMENTATION_RE.finditer(src):
        cls_name = m.group(1)
        # Skip category implementations `@implementation Cls (Cat)`
        header_line = m.group(2).lstrip()
        if header_line.startswith("("):
            continue
        impl_spans[cls_name] = (m.start(), m.end())

    for m in INTERFACE_RE.finditer(src):
        cls_name = m.group(1)
        body = m.group(2)
        # Skip generic @interface Cls<T : ...> or category @interface Cls (...)
        stripped = body.lstrip()
        if stripped.startswith("<") or stripped.startswith("("):
            continue
        if cls_name not in impl_spans:
            continue

        iface_end_pos = m.end() - len("@end")
        impl_start, impl_end = impl_spans[cls_name]
        impl_end_pos = impl_end - len("@end")

        decl_line = "- (uint32_t)vmutUnusedMethodProbe911 veriObjC(pure, nolatency);\n"
        defn_line = (
            "- (uint32_t)vmutUnusedMethodProbe911 veriObjC(pure, nolatency) {\n"
            "    return 911u;\n"
            "}\n"
        )

        if iface_end_pos < impl_end_pos:
            return (
                src[:iface_end_pos]
                + decl_line
                + src[iface_end_pos:impl_end_pos]
                + defn_line
                + src[impl_end_pos:]
            )

    return None


OPERATORS: list[tuple[str, Callable[[str, str], str | None]]] = [
    ("rename_local_ident", mutate_rename_local_ident),
    ("reorder_independent_stmts", mutate_reorder_independent_stmts),
    ("inject_dead_code", mutate_inject_dead_code),
    ("introduce_temporary", mutate_introduce_temporary),
    ("inject_unused_method", mutate_inject_unused_method),
]


# ---------------------------------------------------------------------------
# Compilation & Audit Runner
# ---------------------------------------------------------------------------
def build_compile_command(
    clang_bin: str,
    nm_bin: str,
    plugin_path: Path,
    repo_root: Path,
    rel_path: str,
    mutated_src_path: Path,
    out_obj_path: Path,
) -> tuple[list[str], bool]:
    """Return (clang_cmd, is_freestanding_c)."""
    _ = nm_bin
    orig_dir = (repo_root / rel_path).parent

    if rel_path.endswith(".c"):
        cmd = [
            clang_bin,
            "-O2",
            "-ffreestanding",
            "-nostdlib",
            "-Werror",
            "-Xclang", "-load", "-Xclang", str(plugin_path),
            "-Xclang", "-add-plugin", "-Xclang", "veriobjc-check",
            "-fpass-plugin=" + str(plugin_path),
            f"-I{orig_dir}",
            f"-I{repo_root / 'rt' / 'include'}",
            f"-I{repo_root / 'sys0' / 'include'}",
            "-c",
            str(mutated_src_path),
            "-o",
            str(out_obj_path),
        ]
        return cmd, True

    cmd = [
        clang_bin,
        "-std=gnu23",
        "-O2",
        "-Werror",
        "-Wno-objc-root-class",
        "-fblocks",
        "-Xclang", "-load", "-Xclang", str(plugin_path),
        "-Xclang", "-add-plugin", "-Xclang", "veriobjc-check",
        "-fpass-plugin=" + str(plugin_path),
        f"-I{orig_dir}",
        f"-I{repo_root / 'rt' / 'include'}",
        f"-I{repo_root / 'vstd' / 'include'}",
        f"-I{repo_root / 'sys0' / 'include'}",
        f"-I{repo_root / 'hw' / 'include'}",
        f"-I{repo_root / 'host' / 'include'}",
        "-isystem",
        str(repo_root / "tests" / "plugin" / "isystem_ext"),
    ]
    if rel_path in (
        "examples/vcontracts_bounds_proof.m",
        "examples/canonical_veriobjc_annotations.m",
    ):
        cmd.extend([
            "-Xclang", "-plugin-arg-veriobjc-check", "-Xclang", "--smt-verify",
        ])

    cmd.extend(["-c", str(mutated_src_path), "-o", str(out_obj_path)])
    return cmd, False


def compile_and_audit_mutant(
    clang_bin: str,
    nm_bin: str,
    plugin_path: Path,
    repo_root: Path,
    rel_path: str,
    op_name: str,
    mutated_text: str,
) -> tuple[bool, str]:
    suffix = ".c" if rel_path.endswith(".c") else ".m"
    with tempfile.TemporaryDirectory(prefix="veriobjc_vmut_") as tmpdir:
        tmp_p = Path(tmpdir)
        src_p = tmp_p / f"mutant{suffix}"
        obj_p = tmp_p / "mutant.o"
        src_p.write_text(mutated_text, encoding="utf-8")

        cmd, is_freestanding_c = build_compile_command(
            clang_bin, nm_bin, plugin_path, repo_root, rel_path, src_p, obj_p
        )
        proc = subprocess.run(
            cmd,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            text=True,
            check=False,
        )
        if proc.returncode != 0:
            return (
                False,
                f"[FAIL] Valid mutant rejected: {rel_path} [{op_name}] (rc={proc.returncode}):\n{proc.stdout}",
            )

        nm_proc = subprocess.run(
            [nm_bin, str(obj_p)],
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            text=True,
            check=False,
        )
        if nm_proc.returncode != 0:
            return False, f"[FAIL] nm failed on {rel_path} [{op_name}]:\n{nm_proc.stdout}"

        if is_freestanding_c:
            if " U " in nm_proc.stdout:
                return (
                    False,
                    f"[FAIL] Freestanding mutant emitted undefined symbol: {rel_path} [{op_name}]:\n{nm_proc.stdout}",
                )
        else:
            if FORBIDDEN_NM_RE.search(nm_proc.stdout):
                return (
                    False,
                    f"[FAIL] Mutant emitted forbidden ObjC/block/heap symbol: {rel_path} [{op_name}]:\n{nm_proc.stdout}",
                )

    return True, f"[PASS] {rel_path} [{op_name}]"


def run_negative_self_tests(
    clang_bin: str,
    nm_bin: str,
    plugin_path: Path,
    repo_root: Path,
    op_counts: dict[str, int],
) -> tuple[bool, str]:
    # 1. Every operator must have fired on multiple examples (anti-vacuity guard)
    for op_name, _ in OPERATORS:
        if op_counts.get(op_name, 0) < 3:
            return (
                False,
                f"[SELF-TEST FAIL] Operator '{op_name}' only produced {op_counts.get(op_name, 0)} mutants (< 3)!",
            )

    # 2. Inject 3 genuinely illegal mutations and prove compile_and_audit_mutant FAILS CLOSED
    illegal_probes: list[tuple[str, str, str]] = [
        (
            "illegal_id_type_escape",
            "examples/hello_world.m",
            '#include "veriobjc_runtime.h"\nid illegal_dyn_probe(id x) { return x; }\n',
        ),
        (
            "illegal_heap_malloc",
            "examples/hello_world.m",
            '#include "veriobjc_runtime.h"\nvoid *malloc(size_t n);\nvoid *bad_heap(void) { return malloc(16); }\n',
        ),
        (
            "illegal_cold_call_in_nolatency",
            "examples/canonical_veriobjc_annotations.m",
            (
                '#include "veriobjc_runtime.h"\n'
                "veriObjC(cold, effect_io) void cold_io_sink(void) {}\n"
                "veriObjC(nolatency) void hot_caller(void) { cold_io_sink(); }\n"
            ),
        ),
    ]

    for probe_name, rel_path, bad_src in illegal_probes:
        ok, _ = compile_and_audit_mutant(
            clang_bin, nm_bin, plugin_path, repo_root, rel_path, probe_name, bad_src
        )
        if ok:
            return (
                False,
                f"[SELF-TEST FAIL] Illegal mutant probe '{probe_name}' unexpectedly PASSED!",
            )

    return True, "[PASS] Negative self-tests verified (all 5 operators non-vacuous; 3 illegal mutant probes rejected fail-closed)."


def discover_positive_examples(repo_root: Path) -> list[str]:
    rels: list[str] = []
    for p in sorted((repo_root / "examples").glob("*.m")):
        rels.append(str(p.relative_to(repo_root)).replace("\\", "/"))
    for p in sorted((repo_root / "examples").glob("*.c")):
        rels.append(str(p.relative_to(repo_root)).replace("\\", "/"))
    for p in sorted((repo_root / "examples" / "lowlatency").glob("*.m")):
        rels.append(str(p.relative_to(repo_root)).replace("\\", "/"))
    return rels


def main() -> int:
    parser = argparse.ArgumentParser(description="VeriObjC Task 9.1.1 Valid-Mutant Gate")
    parser.add_argument("--repo-root", required=True, help="Repository root directory")
    parser.add_argument("--plugin", required=True, help="Path to libVeriObjCPlugin.so")
    parser.add_argument("--self-test", action="store_true", help="Run negative fail-closed self-tests")
    parser.add_argument(
        "--jobs",
        type=int,
        default=max(2, os.cpu_count() or 4),
        help="Parallel worker count",
    )
    args = parser.parse_args()

    repo_root = Path(args.repo_root).resolve()
    plugin_path = Path(args.plugin).resolve()
    if not plugin_path.is_file():
        print(f"[FAIL] Plugin shared library not found: {plugin_path}", file=sys.stderr)
        return 1

    clang_bin = discover_tool("clang-23", "clang")
    nm_bin = discover_tool("llvm-nm-23", "nm")

    examples = discover_positive_examples(repo_root)
    if len(examples) < 50:
        print(f"[FAIL] Expected >= 50 positive examples, discovered {len(examples)}", file=sys.stderr)
        return 1

    work_items: list[tuple[str, str, str]] = []
    op_counts: dict[str, int] = {name: 0 for name, _ in OPERATORS}
    per_file_counts: dict[str, int] = {rel: 0 for rel in examples}

    for rel in examples:
        orig_text = (repo_root / rel).read_text(encoding="utf-8")
        for op_name, op_fn in OPERATORS:
            mutated = op_fn(orig_text, rel)
            if mutated is not None:
                if mutated == orig_text:
                    print(
                        f"[FAIL] Trivial no-op mutant emitted by {op_name} on {rel}!",
                        file=sys.stderr,
                    )
                    return 1
                work_items.append((rel, op_name, mutated))
                op_counts[op_name] += 1
                per_file_counts[rel] += 1

    untouched = [rel for rel, cnt in per_file_counts.items() if cnt == 0]
    if untouched:
        print(f"[FAIL] Example file(s) produced zero valid mutants: {untouched}", file=sys.stderr)
        return 1

    print(
        f"[INFO] Generated {len(work_items)} behavior-preserving mutants across "
        f"{len(examples)} examples ({', '.join(f'{k}={v}' for k, v in op_counts.items())})."
    )

    failures: list[str] = []
    with concurrent.futures.ThreadPoolExecutor(max_workers=args.jobs) as pool:
        futures = [
            pool.submit(
                compile_and_audit_mutant,
                clang_bin,
                nm_bin,
                plugin_path,
                repo_root,
                rel,
                op_name,
                mutated,
            )
            for rel, op_name, mutated in work_items
        ]
        for fut in concurrent.futures.as_completed(futures):
            ok, msg = fut.result()
            if not ok:
                failures.append(msg)

    if failures:
        for f in sorted(failures):
            print(f, file=sys.stderr)
        print(
            f"[FAIL] {len(failures)}/{len(work_items)} valid mutants were unexpectedly rejected!",
            file=sys.stderr,
        )
        return 1

    print(f"[PASS] All {len(work_items)} valid mutants accepted cleanly across {len(examples)} examples.")

    if args.self_test:
        ok, msg = run_negative_self_tests(clang_bin, nm_bin, plugin_path, repo_root, op_counts)
        if not ok:
            print(msg, file=sys.stderr)
            return 1
        print(msg)

    return 0


if __name__ == "__main__":
    sys.exit(main())
