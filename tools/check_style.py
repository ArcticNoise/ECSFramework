#!/usr/bin/env python3
"""Check C++ style rules that clang-format 18 does not fully enforce.

1. An anonymous namespace is at file scope, never nested in a named namespace.
2. No blank line immediately after '{' or immediately before '}', and no two
   consecutive blank lines.
3. A blank line before and after each control block (if/else chain, for,
   while, do, switch). No blank before when the block directly follows '{',
   and no blank after when it is directly followed by '}'. else and else if
   stay in the same block.

Comment-only lines immediately above a control stay with it, so the blank
goes before that comment and a '{' with only comments between it and the
block still counts as directly preceding. Comment-only lines immediately
below stay with the following statement. Strings, character literals, and
comments are not treated as code braces. Preprocessor lines are not control
statements (#if is not an if).

Python stdlib only. Exit 0 when clean, 1 when a file violates a rule.
"""

from __future__ import annotations

import argparse
import sys
from dataclasses import dataclass, field

CONTROL_KEYWORDS = frozenset({"if", "for", "while", "switch", "do"})
MULTICHAR = (
    "...",
    "<<=",
    ">>=",
    "<=>",
    "->*",
    "<<",
    ">>",
    "<=",
    ">=",
    "==",
    "!=",
    "&&",
    "||",
    "++",
    "--",
    "+=",
    "-=",
    "*=",
    "/=",
    "%=",
    "&=",
    "|=",
    "^=",
    "->",
    "::",
    ".*",
    "##",
)


@dataclass
class Tok:
    text: str
    line: int  # 1-based


@dataclass
class LineInfo:
    whitespace: bool = False
    style_blank: bool = False
    first: str | None = None
    last: str | None = None
    comment_only: bool = False
    pp: bool = False


@dataclass
class Violation:
    line: int  # 1-based
    kind: str
    message: str


@dataclass
class Lex:
    tokens: list[Tok] = field(default_factory=list)
    lines: list[LineInfo] = field(default_factory=list)
    raw: list[str] = field(default_factory=list)


def physical_lines(text: str) -> list[str]:
    """Return text.splitlines().

    The empty string is []. Line breaks are dropped. A final newline does not
    add an empty entry ("a\\n" is ["a"]); a blank line before that newline is
    kept ("a\\n\\n" is ["a", ""]).
    """
    if text == "":
        return []
    return text.splitlines()


def lex(text: str) -> Lex:
    raw = physical_lines(text)
    result = Lex(raw=raw)
    if not raw:
        return result
    infos = [LineInfo(whitespace=(line.strip() == "")) for line in raw]
    result.lines = infos

    n = len(text)
    i = 0
    line = 1
    line_pp = False
    force_pp = False
    pending_pp = True
    has_code = False
    has_comment = False
    has_string = False
    code_toks: list[str] = []
    finished = [False] * (len(raw) + 1)

    def finish(line_no: int) -> None:
        if line_no < 1 or line_no > len(raw) or finished[line_no]:
            return
        finished[line_no] = True
        info = infos[line_no - 1]
        info.pp = line_pp
        if code_toks:
            info.first = code_toks[0]
            info.last = code_toks[-1]
        # A whitespace line inside a raw string is data, not a style blank.
        in_raw = has_string and info.whitespace
        info.style_blank = info.whitespace and not in_raw
        info.comment_only = (
            (not has_code) and has_comment and (not has_string) and (not info.style_blank)
        )

    def emit(tok: str) -> None:
        nonlocal has_code
        has_code = True
        code_toks.append(tok)
        if not line_pp:
            result.tokens.append(Tok(tok, line))

    def bump_line() -> None:
        nonlocal line, line_pp, pending_pp, has_code, has_comment, has_string, force_pp
        nonlocal code_toks
        finish(line)
        if line < len(raw):
            line += 1
        code_toks = []
        has_code = False
        has_comment = False
        has_string = False
        line_pp = force_pp
        force_pp = False
        pending_pp = not line_pp

    def continue_string() -> None:
        nonlocal has_string
        bump_line()
        has_string = True

    while i < n:
        ch = text[i]
        if ch == "\r":
            i += 1
            continue
        if ch == "\n":
            if line_pp and raw[line - 1].rstrip().endswith("\\"):
                force_pp = True
            i += 1
            bump_line()
            continue

        if pending_pp and ch not in " \t\f\v":
            pending_pp = False
            if ch == "#":
                line_pp = True

        if ch == "/" and i + 1 < n and text[i + 1] == "/" and not line_pp:
            has_comment = True
            i += 2
            while i < n and text[i] != "\n":
                i += 1
            continue
        if ch == "/" and i + 1 < n and text[i + 1] == "*" and not line_pp:
            has_comment = True
            i += 2
            while i < n and not (text[i] == "*" and i + 1 < n and text[i + 1] == "/"):
                if text[i] == "\n":
                    i += 1
                    bump_line()
                    has_comment = True
                    continue
                if text[i] == "\r":
                    i += 1
                    continue
                i += 1
            if i < n:
                i += 2
            continue

        if ch in " \t\f\v":
            i += 1
            continue

        # String / char prefixes, including raw strings (R"delim(...)delim").
        prefix = _string_prefix(text, i)
        if prefix is not None:
            kind, nxt = prefix
            has_string = True
            i = nxt
            if kind == "raw":
                i = _scan_raw(text, i, continue_string)
            elif kind == "string":
                i = _scan_quoted(text, i, '"', continue_string)
            else:
                i = _scan_quoted(text, i, "'", continue_string)
            continue

        if ch == '"':
            has_string = True
            i = _scan_quoted(text, i + 1, '"', continue_string)
            continue
        if ch == "'":
            has_string = True
            i = _scan_quoted(text, i + 1, "'", continue_string)
            continue

        if ch.isalpha() or ch == "_":
            j = i + 1
            while j < n and (text[j].isalnum() or text[j] == "_"):
                j += 1
            emit(text[i:j])
            i = j
            continue

        if ch.isdigit():
            j = i + 1
            while j < n and (text[j].isalnum() or text[j] in "._'"):
                j += 1
            emit(text[i:j])
            i = j
            continue

        matched = False
        for op in MULTICHAR:
            if text.startswith(op, i):
                emit(op)
                i += len(op)
                matched = True
                break
        if matched:
            continue
        emit(ch)
        i += 1

    finish(line)
    return result


def _string_prefix(text: str, i: int) -> tuple[str, int] | None:
    prefixes = ("u8R", "u8", "uR", "UR", "LR", "u", "U", "L", "R")
    for pre in prefixes:
        if not text.startswith(pre, i):
            continue
        nxt = i + len(pre)
        if nxt >= len(text):
            return None
        if pre.endswith("R") and text[nxt] == '"':
            return ("raw", nxt + 1)
        if text[nxt] == '"':
            return ("string", nxt + 1)
        if text[nxt] == "'":
            return ("char", nxt + 1)
        return None
    return None


def _scan_quoted(text: str, i: int, quote: str, bump_line) -> int:
    n = len(text)
    while i < n:
        ch = text[i]
        if ch == "\\":
            i += 2
            if i - 1 < n and text[i - 1] == "\n":
                bump_line()
            continue
        if ch == "\n":
            return i
        if ch == quote:
            return i + 1
        i += 1
    return i


def _scan_raw(text: str, i: int, bump_line) -> int:
    """i points just after the opening quote of R\"delim(... )delim\"."""
    n = len(text)
    delim_start = i
    while i < n and text[i] != "(":
        if text[i] == "\n":
            return i
        i += 1
    if i >= n:
        return i
    delim = text[delim_start:i]
    closer = ")" + delim + '"'
    i += 1
    while i < n:
        if text.startswith(closer, i):
            return i + len(closer)
        if text[i] == "\n":
            i += 1
            bump_line()
            continue
        i += 1
    return i


def _ends_open(info: LineInfo) -> bool:
    return info.last == "{"


def _starts_close(info: LineInfo) -> bool:
    return info.first == "}"


def check_anonymous_namespaces(lexed: Lex) -> list[Violation]:
    tokens = lexed.tokens
    violations: list[Violation] = []
    stack: list[str] = []
    pending: str | None = None
    i = 0
    n = len(tokens)
    while i < n:
        tok = tokens[i]
        if tok.text == "namespace" and not (i > 0 and tokens[i - 1].text == "using"):
            j = i + 1
            anon = j < n and tokens[j].text == "{"
            if anon:
                named = any(frame == "named" for frame in stack)
                nested = bool(stack)
                if named or nested:
                    if named:
                        message = (
                            "anonymous namespace is nested inside a named namespace; "
                            "move it to file scope"
                        )
                    else:
                        message = "anonymous namespace must be at file scope"
                    violations.append(Violation(tok.line, "anon_nested", message))
                pending = "anon"
            else:
                pending = "named"
            i += 1
            continue
        if tok.text == "{":
            # Every brace is a frame. Popping only namespace frames lets a
            # class, function, or lambda '}' drop the enclosing namespace, so
            # a later anonymous namespace looks like it is at file scope.
            if pending in {"anon", "named"}:
                stack.append(pending)
            else:
                stack.append("brace")
            pending = None
            i += 1
            continue
        if tok.text in {";", "="} and pending is not None:
            # Namespace alias (`namespace foo = bar;`) has no body.
            pending = None
        if tok.text == "}":
            if stack:
                stack.pop()
            pending = None
        i += 1
    return violations


def check_blank_lines(lexed: Lex) -> list[Violation]:
    infos = lexed.lines
    violations: list[Violation] = []
    blank_run = 0
    for idx, info in enumerate(infos):
        line_no = idx + 1
        if info.style_blank:
            blank_run += 1
            if blank_run >= 2:
                violations.append(
                    Violation(line_no, "double_blank", "consecutive blank lines")
                )
        else:
            blank_run = 0
        if info.last == "{" and idx + 1 < len(infos) and infos[idx + 1].style_blank:
            violations.append(
                Violation(line_no, "after_open", "blank line immediately after '{'")
            )
        if info.first == "}" and idx > 0 and infos[idx - 1].style_blank:
            violations.append(
                Violation(line_no, "before_close", "blank line immediately before '}'")
            )
    return violations


def _is_control_start(tokens: list[Tok], i: int) -> bool:
    if tokens[i].text not in CONTROL_KEYWORDS:
        return False
    if i == 0:
        return True
    return tokens[i - 1].text in {"{", "}", ";", ":"}


class _Parser:
    def __init__(self, tokens: list[Tok]):
        self.tokens = tokens
        self.n = len(tokens)
        self.blocks: list[tuple[int, int]] = []
        self.else_lines: list[int] = []

    def parse_control_at(self, i: int) -> int:
        keyword = self.tokens[i].text
        if keyword == "if":
            return self._parse_if(i)
        if keyword == "do":
            return self._parse_do(i)
        return self._parse_header_body(i)

    def _parse_if(self, i: int) -> int:
        start = self.tokens[i].line
        i = self._parse_if_header_body(i)
        while i < self.n and self.tokens[i].text == "else":
            self.else_lines.append(self.tokens[i].line)
            i += 1
            if i < self.n and self.tokens[i].text == "if":
                i = self._parse_if_header_body(i)
            else:
                i = self._skip_attributes(i)
                i = self.parse_statement(i)
        if i > 0:
            self.blocks.append((start, self.tokens[i - 1].line))
        return i

    def _parse_if_header_body(self, i: int) -> int:
        i += 1  # if
        if i < self.n and self.tokens[i].text in {"constexpr", "consteval"}:
            i += 1
        if i < self.n and self.tokens[i].text == "(":
            i = self.skip_parens(i)
        i = self._skip_attributes(i)
        return self.parse_statement(i)

    def _parse_header_body(self, i: int) -> int:
        start = self.tokens[i].line
        i += 1
        if i < self.n and self.tokens[i].text == "(":
            i = self.skip_parens(i)
        i = self._skip_attributes(i)
        i = self.parse_statement(i)
        if i > 0:
            self.blocks.append((start, self.tokens[i - 1].line))
        return i

    def _parse_do(self, i: int) -> int:
        start = self.tokens[i].line
        i += 1
        i = self.parse_statement(i)
        if i < self.n and self.tokens[i].text == "while":
            i += 1
            if i < self.n and self.tokens[i].text == "(":
                i = self.skip_parens(i)
            if i < self.n and self.tokens[i].text == ";":
                i += 1
        if i > 0:
            self.blocks.append((start, self.tokens[i - 1].line))
        return i

    def parse_statement(self, i: int) -> int:
        if i >= self.n:
            return i
        i = self._skip_attributes(i)
        if i >= self.n:
            return i
        text = self.tokens[i].text
        if text == ";":
            return i + 1
        if text == "{":
            return self.parse_compound(i)
        if text == "}":
            return i
        if text == "case":
            return self._skip_case(i)
        if text == "default" and i + 1 < self.n and self.tokens[i + 1].text == ":":
            return i + 2
        if (
            text not in CONTROL_KEYWORDS
            and text.isidentifier()
            and i + 1 < self.n
            and self.tokens[i + 1].text == ":"
        ):
            return i + 2
        if text in CONTROL_KEYWORDS:
            return self.parse_control_at(i)
        return self.skip_simple(i)

    def parse_compound(self, i: int) -> int:
        i += 1
        while i < self.n and self.tokens[i].text != "}":
            nxt = self.parse_statement(i)
            if nxt <= i:
                i += 1
            else:
                i = nxt
        if i < self.n and self.tokens[i].text == "}":
            i += 1
        return i

    def skip_parens(self, i: int) -> int:
        depth = 0
        while i < self.n:
            text = self.tokens[i].text
            if text == "(":
                depth += 1
                i += 1
            elif text == ")":
                depth -= 1
                i += 1
                if depth == 0:
                    return i
            elif text == "{":
                i = self.parse_compound(i)
            elif text == "}":
                return i
            else:
                i += 1
        return i

    def skip_simple(self, i: int) -> int:
        paren = 0
        brack = 0
        while i < self.n:
            text = self.tokens[i].text
            if text == "(":
                paren += 1
                i += 1
            elif text == ")":
                if paren == 0:
                    return i
                paren -= 1
                i += 1
            elif text == "[":
                brack += 1
                i += 1
            elif text == "]":
                if brack == 0:
                    return i
                brack -= 1
                i += 1
            elif text == "{":
                i = self.parse_compound(i)
            elif text == "}":
                return i
            elif text == ";" and paren == 0 and brack == 0:
                return i + 1
            else:
                i += 1
        return i

    def _skip_case(self, i: int) -> int:
        i += 1
        paren = brack = brace = 0
        while i < self.n:
            text = self.tokens[i].text
            if text == "(":
                paren += 1
            elif text == ")":
                paren -= 1
            elif text == "[":
                brack += 1
            elif text == "]":
                brack -= 1
            elif text == "{":
                brace += 1
            elif text == "}":
                if brace == 0 and paren == 0 and brack == 0:
                    return i
                brace -= 1
            elif text == ":" and paren == 0 and brack == 0 and brace == 0:
                return i + 1
            i += 1
        return i

    def _skip_attributes(self, i: int) -> int:
        while (
            i + 1 < self.n
            and self.tokens[i].text == "["
            and self.tokens[i + 1].text == "["
        ):
            depth = 0
            while i < self.n:
                if self.tokens[i].text == "[":
                    depth += 1
                elif self.tokens[i].text == "]":
                    depth -= 1
                    if depth == 0:
                        i += 1
                        break
                i += 1
        return i


def _group_start(infos: list[LineInfo], control_index: int) -> int:
    j = control_index
    while j > 0 and infos[j - 1].comment_only:
        j -= 1
    return j


def check_control_blocks(lexed: Lex) -> list[Violation]:
    parser = _Parser(lexed.tokens)
    i = 0
    n = len(lexed.tokens)
    while i < n:
        if _is_control_start(lexed.tokens, i):
            nxt = parser.parse_control_at(i)
            if nxt <= i:
                i += 1
            else:
                i = nxt
        else:
            i += 1

    infos = lexed.lines
    nlines = len(infos)
    violations: list[Violation] = []
    seen: set[tuple[int, int]] = set()
    for start_line, end_line in parser.blocks:
        key = (start_line, end_line)
        if key in seen or start_line < 1 or end_line < start_line or end_line > nlines:
            continue
        seen.add(key)
        start_idx = start_line - 1
        end_idx = end_line - 1
        group = _group_start(infos, start_idx)
        if group > 0:
            prev = infos[group - 1]
            if not prev.style_blank and not _ends_open(prev):
                violations.append(
                    Violation(
                        start_line,
                        "need_before",
                        "missing blank line before control block",
                    )
                )
        if end_idx + 1 < nlines and not infos[end_idx + 1].style_blank:
            k = end_idx + 1
            while k < nlines and infos[k].comment_only:
                k += 1
            followed_by_close = k < nlines and _starts_close(infos[k])
            at_eof = k >= nlines
            if not followed_by_close and not at_eof:
                violations.append(
                    Violation(
                        end_line,
                        "need_after",
                        "missing blank line after control block",
                    )
                )

    for else_line in parser.else_lines:
        idx = else_line - 1
        if idx > 0 and infos[idx - 1].style_blank:
            violations.append(
                Violation(
                    else_line,
                    "else_blank",
                    "blank line separates else from its if",
                )
            )
    return violations


def analyze(text: str) -> list[Violation]:
    lexed = lex(text)
    found = []
    found.extend(check_anonymous_namespaces(lexed))
    found.extend(check_blank_lines(lexed))
    found.extend(check_control_blocks(lexed))
    found.sort(key=lambda item: (item.line, item.kind, item.message))
    # One report per line and kind.
    unique: list[Violation] = []
    seen: set[tuple[int, str]] = set()
    for item in found:
        key = (item.line, item.kind)
        if key in seen:
            continue
        seen.add(key)
        unique.append(item)
    return unique


def apply_fixes(text: str, violations: list[Violation]) -> str:
    lines = physical_lines(text)
    if not lines and not violations:
        return text
    insert_before: set[int] = set()
    delete: set[int] = set()
    # Re-lex so a blank line inside a raw string is not deleted as style whitespace.
    lexed = lex(text)
    style_blank = [info.style_blank for info in lexed.lines]
    for item in violations:
        idx = item.line - 1
        if item.kind == "need_before":
            group = _group_start(lexed.lines, idx)
            insert_before.add(group)
        elif item.kind == "need_after":
            insert_before.add(idx + 1)
        elif item.kind == "after_open":
            if idx + 1 < len(lines) and style_blank[idx + 1]:
                delete.add(idx + 1)
        elif item.kind == "before_close":
            if idx - 1 >= 0 and style_blank[idx - 1]:
                delete.add(idx - 1)
        elif item.kind == "double_blank":
            if idx < len(lines) and style_blank[idx]:
                delete.add(idx)
        elif item.kind == "else_blank":
            if idx - 1 >= 0 and style_blank[idx - 1]:
                delete.add(idx - 1)
    if not insert_before and not delete:
        return text
    out: list[str] = []
    for idx, line in enumerate(lines):
        if idx in insert_before:
            out.append("")
        if idx not in delete:
            out.append(line)
    if len(lines) in insert_before:
        out.append("")
    body = "\n".join(out)
    if text.endswith("\n"):
        return body + "\n"
    return body


def fix_text(text: str) -> str:
    current = text
    for _ in range(12):
        violations = [item for item in analyze(current) if item.kind != "anon_nested"]
        if not violations:
            return current
        updated = apply_fixes(current, violations)
        if updated == current:
            return current
        current = updated
    return current


def fix_text_keep_newline(text: str) -> str:
    had_nl = text.endswith("\n")
    current = text if had_nl else text + "\n"
    current = fix_text(current)
    if not had_nl and current.endswith("\n"):
        current = current[:-1]
    return current


def format_violation(filename: str, item: Violation) -> str:
    return f"{filename}:{item.line}: {item.message}"


def check_text(filename: str, text: str) -> list[str]:
    return [format_violation(filename, item) for item in analyze(text)]


def _self_test() -> int:
    failures: list[str] = []

    def expect(name: str, source: str, kinds: set[str]) -> None:
        got = {item.kind for item in analyze(source)}
        if got != kinds:
            failures.append(f"{name}: got {sorted(got)} expected {sorted(kinds)}")

    def expect_clean(name: str, source: str) -> None:
        expect(name, source, set())

    expect(
        "nested anon",
        "namespace ecs::detail\n{\n    namespace\n    {\n        void f();\n    }\n}\n",
        {"anon_nested"},
    )
    expect(
        "anon after class in namespace",
        "namespace ecs { struct A { }; namespace { void f(); } }\n",
        {"anon_nested"},
    )
    expect(
        "anon after function in namespace",
        "namespace ecs { void helper() { } namespace { void f(); } }\n",
        {"anon_nested"},
    )
    expect(
        "anon after lambda in namespace",
        "namespace ecs { auto g = []() { }; namespace { void f(); } }\n",
        {"anon_nested"},
    )
    expect(
        "anon inside function",
        "void helper() { namespace { void f(); } }\n",
        {"anon_nested"},
    )
    expect_clean(
        "file scope anon",
        "namespace\n{\n    void f();\n}\n\nnamespace ecs\n{\n    void g();\n}\n",
    )
    expect_clean(
        "file scope anon after class",
        "struct A { };\n\nnamespace { void f(); }\n",
    )
    expect_clean("using namespace", "using namespace ecs;\n")
    expect_clean("namespace alias", "namespace foo = ecs;\n")
    expect(
        "blank after brace",
        "void f()\n{\n\n    int x;\n}\n",
        {"after_open"},
    )
    expect(
        "blank before brace",
        "void f()\n{\n    int x;\n\n}\n",
        {"before_close"},
    )
    expect(
        "double blank",
        "void f()\n{\n    int x;\n\n\n    int y;\n}\n",
        {"double_blank"},
    )
    expect_clean(
        "braces in literals",
        'const char* s = "{";\n\nchar c = \'{\';\n// {\n\nvoid f()\n{\n    int x;\n}\n',
    )
    expect_clean(
        "raw string",
        'const char* s = R"(\n{\n\nif (x) { }\n)";\nvoid f()\n{\n    if (x)\n    {\n        return;\n    }\n}\n',
    )
    expect(
        "if needs blanks",
        "void f()\n{\n    int x = 1;\n    if (x)\n    {\n        foo();\n    }\n    bar();\n}\n",
        {"need_before", "need_after"},
    )
    expect_clean(
        "if directly in scope",
        "void f()\n{\n    if (x)\n    {\n        foo();\n    }\n}\n",
    )
    expect_clean(
        "if else chain",
        "void f()\n{\n    int x = 1;\n\n    if (x)\n    {\n        a();\n    }\n    else if (y)\n    {\n        b();\n    }\n    else\n    {\n        c();\n    }\n\n    bar();\n}\n",
    )
    expect(
        "blank before else",
        "void f()\n{\n    if (x)\n    {\n        a();\n    }\n\n    else\n    {\n        b();\n    }\n}\n",
        {"else_blank"},
    )
    expect_clean(
        "nested for",
        "void f()\n{\n    for (int i = 0; i < n; ++i)\n    {\n        for (int j = 0; j < n; ++j)\n        {\n            foo();\n        }\n    }\n}\n",
    )
    expect_clean(
        "switch case if",
        "void f()\n{\n    switch (x)\n    {\n    case 1:\n\n        if (y)\n        {\n            foo();\n        }\n\n        break;\n    default:\n        break;\n    }\n}\n",
    )
    expect(
        "switch case if tight",
        "void f()\n{\n    switch (x)\n    {\n    case 1:\n        if (y)\n        {\n            foo();\n        }\n        break;\n    default:\n        break;\n    }\n}\n",
        {"need_before", "need_after"},
    )
    expect_clean(
        "if constexpr chain",
        "template <typename T>\nconstexpr int phase()\n{\n    if constexpr (requires { T::phase; })\n    {\n        return T::phase;\n    }\n    else\n    {\n        return 0;\n    }\n}\n",
    )
    expect_clean(
        "plan fragment",
        "struct SystemTraits {\n"
        "    static constexpr EPhase phase() {\n"
        "        if constexpr (requires { T::phase; }) return T::phase;\n"
        "        else return EPhase::Update;\n"
        "    }\n"
        "};\n",
    )
    expect_clean(
        "preprocessor is not if",
        "void f()\n{\n#if defined(X)\n    int x = 1;\n#endif\n\n    if (x)\n    {\n        return;\n    }\n}\n",
    )
    expect_clean(
        "raw string blanks",
        'const char* s = R"(\n\n\n)";\nvoid f()\n{\n    int x;\n}\n',
    )
    expect_clean(
        "comment stays with if after brace",
        "void f()\n{\n    // note\n    if (x)\n    {\n        return;\n    }\n}\n",
    )
    expect(
        "comment between statement and if",
        "void f()\n{\n    int x = 1;\n    // note\n    if (x)\n    {\n        return;\n    }\n}\n",
        {"need_before"},
    )
    expect_clean(
        "lambda if",
        "void f()\n{\n    auto g = [&]()\n    {\n        if (x)\n        {\n            return;\n        }\n    };\n\n    if (y)\n    {\n        foo();\n    }\n}\n",
    )
    fixed = fix_text_keep_newline(
        "void f()\n{\n    int x = 1;\n    if (x)\n    {\n        foo();\n    }\n    else\n    {\n        bar();\n    }\n    baz();\n}\n"
    )
    if analyze(fixed):
        failures.append("fix if/else left " + ", ".join(item.kind for item in analyze(fixed)))
    again = fix_text_keep_newline(fixed)
    if again != fixed:
        failures.append("fix is not idempotent")
    if "\n\n    if (x)\n" not in fixed or "\n\n    baz();\n" not in fixed:
        failures.append("fix did not insert both blanks:\n" + fixed)
    if "\n\n    else\n" in fixed:
        failures.append("fix inserted a blank before else")
    commented = fix_text_keep_newline(
        "void f()\n{\n    int x = 1;\n    // note\n    if (x)\n    {\n        return;\n    }\n}\n"
    )
    if commented != "void f()\n{\n    int x = 1;\n\n    // note\n    if (x)\n    {\n        return;\n    }\n}\n":
        failures.append("comment did not stay with if:\n" + commented)

    ns = fix_text_keep_newline("namespace ecs\n{\n\n    void f();\n\n}\n")
    if analyze(ns):
        failures.append("namespace blanks remain: " + ns)
    if ns != "namespace ecs\n{\n    void f();\n}\n":
        failures.append("namespace fix mismatch:\n" + ns)

    if failures:
        for item in failures:
            print("SELF-TEST " + item, file=sys.stderr)
        return 1
    print("self-test passed")
    return 0


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("files", nargs="*")
    parser.add_argument("--stdin", action="store_true", help="read source from stdin")
    parser.add_argument("--filename", default="<stdin>", help="name used with --stdin")
    parser.add_argument("--fix", action="store_true", help="rewrite files for rules 2 and 3")
    parser.add_argument("--self-test", action="store_true", help="run built-in checker cases")
    args = parser.parse_args(argv)
    if args.self_test:
        return _self_test()
    if args.stdin:
        text = sys.stdin.buffer.read().decode("utf-8")
        messages = check_text(args.filename, text)
        for message in messages:
            print(message, file=sys.stderr)
        return 1 if messages else 0
    if not args.files:
        parser.error("pass files, --stdin, or --self-test")
    status = 0
    for path in args.files:
        with open(path, encoding="utf-8") as handle:
            text = handle.read()
        if args.fix:
            updated = fix_text_keep_newline(text)
            if updated != text:
                with open(path, "w", encoding="utf-8", newline="\n") as handle:
                    handle.write(updated)
                text = updated
        messages = check_text(path, text)
        for message in messages:
            print(message, file=sys.stderr)
        if messages:
            status = 1
    return status


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
