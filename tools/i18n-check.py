#!/usr/bin/env python3
"""
Static i18n checks for Luciole, adapted from noctalia-shell's tools/i18n-check.py.

  1) Missing keys (always on): every i18n::tr / i18n::trp key, and every key-shaped literal
     in src/ (common.*, or 3+ segments under a top-level catalog group), must exist in
     assets/translations/en.json. i18n::trp also needs "<key>-plural". Exit 1 when any are missing.

  2) --unused: catalog entries no source literal names. Use --fail-on-unused to exit 1.

  3) --raw: English literals in src/ not yet behind i18n::tr: anything starting with an
     uppercase letter, or holding a {placeholder} beside a word. Logs, throws, stderr prints,
     comments and src/app/cli.cpp are skipped. Silence a line with // check-i18n:ignore-line.
     Informational; --fail-on-raw exits 1 on hits.

Usage:
  python3 tools/i18n-check.py                     # missing keys
  python3 tools/i18n-check.py --unused            # + unused catalog keys
  python3 tools/i18n-check.py --raw [PATH...]     # + untranslated literals, optionally under PATHs
"""

from __future__ import annotations

import argparse
import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DEFAULT_TRANSLATIONS = ROOT / "assets" / "translations" / "en.json"
SRC = ROOT / "src"
EXCLUDES = {SRC / "app" / "cli.cpp"}

TR_RE = re.compile(r'i18n::tr\s*\(\s*"([^"]+)"')
TRP_RE = re.compile(r'i18n::trp\s*\(\s*"([^"]+)"')
KEY_LITERAL_RE = re.compile(r'"([a-z][a-z0-9-]*(?:\.[a-z0-9][a-z0-9-]*)+)"')
STRING_LITERAL_RE = re.compile(r'"((?:[^"\\]|\\.)*)"')
HAS_I18N = re.compile(r"i18n::trp?\s*\(")
IGNORE_LINE_MARK = re.compile(r"//\s*check-i18n:ignore-line\b")
SKIP_LINE_HINT = re.compile(
    r"(\bassert\s*\(|static_assert\s*\(|\bkLog\w*\.|\bLogger\b|\bthrow\b|std::println?\s*\(\s*stderr)"
)
PLACEHOLDER_RE = re.compile(r"\{[^}]*\}")


def flatten(node: object, prefix: str, out: dict[str, str]) -> None:
    if isinstance(node, dict):
        for key, value in node.items():
            flatten(value, f"{prefix}.{key}" if prefix else key, out)
    elif isinstance(node, str):
        out[prefix] = node


def source_files() -> list[Path]:
    return sorted(p for p in SRC.rglob("*") if p.suffix in (".cpp", ".h") and p not in EXCLUDES)


def code_before_comment(line: str) -> str:
    """Drop a // comment that is outside string literals."""
    in_string = escaped = False
    for index, char in enumerate(line):
        if in_string:
            if escaped:
                escaped = False
            elif char == "\\":
                escaped = True
            elif char == '"':
                in_string = False
        elif char == '"':
            in_string = True
        elif line.startswith("//", index):
            return line[:index]
    return line


def is_noise(text: str) -> bool:
    low = text.lower()
    return bool(
        low.startswith(("http://", "https://"))
        or re.fullmatch(r"#[0-9a-fA-F]{3,8}", text)
        or ("/" in text and " " not in text and re.fullmatch(r"[\w./+\-]+", text))
        or (text.count(".") >= 2 and " " not in text and re.fullmatch(r"[a-zA-Z0-9_.-]+", text))
        or "::" in text
        or r"\x" in text
        or r"\u" in text
    )


def looks_like_copy(literal: str) -> bool:
    text = literal.strip()
    if not text or is_noise(text):
        return False
    if re.match(r"[A-Z]", text):
        return not re.fullmatch(r"[A-Z0-9_+./-]+", text) and sum(c.isalpha() for c in text) >= 2
    return bool(PLACEHOLDER_RE.search(text) and re.search(r"[A-Za-z]{3,}", PLACEHOLDER_RE.sub("", text)))


def raw_hits(path: Path, text: str) -> list[tuple[int, str]]:
    hits = []
    for number, line in enumerate(text.splitlines(), 1):
        stripped = line.lstrip()
        if stripped.startswith(("#", "//", "*", "/*")):
            continue
        if IGNORE_LINE_MARK.search(line) or HAS_I18N.search(line) or SKIP_LINE_HINT.search(line):
            continue
        for match in STRING_LITERAL_RE.finditer(code_before_comment(line)):
            if looks_like_copy(match.group(1)):
                hits.append((number, match.group(1)))
    return hits


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--translations", type=Path, default=DEFAULT_TRANSLATIONS)
    parser.add_argument("--unused", action="store_true", help="report catalog keys no source names")
    parser.add_argument("--fail-on-unused", action="store_true", help="exit 1 on unused keys")
    parser.add_argument("--raw", nargs="*", metavar="PATH", help="report English literals, optionally under PATHs")
    parser.add_argument("--fail-on-raw", action="store_true", help="exit 1 on raw literal hits")
    args = parser.parse_args()
    args.unused = args.unused or args.fail_on_unused

    if not args.translations.is_file():
        print(f"error: translations file not found: {args.translations}", file=sys.stderr)
        return 2
    catalog: dict[str, str] = {}
    with args.translations.open(encoding="utf-8") as handle:
        flatten(json.load(handle), "", catalog)
    groups = {key.split(".", 1)[0] for key in catalog}

    required: set[str] = set()
    literals: set[str] = set()
    raw: list[tuple[Path, int, str]] = []
    raw_roots = [(ROOT / p).resolve() for p in args.raw] if args.raw else [SRC]
    for path in source_files():
        text = path.read_text(encoding="utf-8")
        required.update(TR_RE.findall(text))
        for base in TRP_RE.findall(text):
            required.update((base, f"{base}-plural"))
        for key in KEY_LITERAL_RE.findall(text):
            literals.add(key)
            segments = key.split(".")
            if segments[0] == "common" or (len(segments) >= 3 and segments[0] in groups):
                required.add(key)
        if args.raw is not None and any(path.resolve().is_relative_to(root) for root in raw_roots):
            raw.extend((path, number, literal) for number, literal in raw_hits(path, text))

    exit_code = 0
    missing = sorted(required - catalog.keys())
    if missing:
        exit_code = 1
        print(f"Missing {len(missing)} translation key(s) in {args.translations}:")
        for key in missing:
            print(f"  - {key}")

    if args.unused:
        used = literals | required
        unused = sorted(key for key in catalog if key not in used)
        if unused:
            print(f"Unused {len(unused)} catalog key(s):")
            for key in unused:
                print(f"  - {key}")
            if args.fail_on_unused:
                exit_code = 1

    if args.raw is not None:
        for path, number, literal in raw:
            print(f"{path.relative_to(ROOT)}:{number}: {literal!r}")
        print(f"Raw literals: {len(raw)} hit(s).")
        if raw and args.fail_on_raw:
            exit_code = 1

    if not missing:
        print(f"OK: {len(required)} key(s) used, all present in the catalog ({len(catalog)} entries).")
    return exit_code


if __name__ == "__main__":
    raise SystemExit(main())
