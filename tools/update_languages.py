#!/usr/bin/env python3
"""Check languages/*/port.txt against the texts of the program.

Every tr("...") of src/ and every "@" key of the English file must be in each
language. With --write, missing lines are added at the end of the files with an
empty translation (the English text is then shown), and unknown ones are listed.
"""
from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
CALL = re.compile(r'\btr\(\s*((?:"(?:[^"\\]|\\.)*"\s*)+)\)')
LITERAL = re.compile(r'"((?:[^"\\]|\\.)*)"')
CODE = re.compile(r"%.")


def program_texts(source: Path) -> list[str]:
    """The texts given to tr(), written like in the language files."""
    texts: dict[str, None] = {}
    for path in sorted(source.rglob("*.cpp")):
        for call in CALL.finditer(path.read_text(encoding="utf-8")):
            text = "".join(LITERAL.findall(call.group(1)))
            texts[text.replace('\\"', '"')] = None
    return list(texts)


def read_language(path: Path) -> dict[str, str]:
    """Keys and translations of a file; the empty ones too."""
    entries: dict[str, str] = {}
    for number, line in enumerate(path.read_text(encoding="utf-8-sig").splitlines(), 1):
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        key, separator, value = line.partition(" =")
        if not separator:
            raise ValueError(f"{path}:{number}: no \" = \"")
        key = key.strip()
        if key in entries:
            raise ValueError(f"{path}:{number}: {key!r} is there twice")
        entries[key] = value.strip()
    return entries


def problems(entries: dict[str, str], expected: list[str]) -> list[str]:
    found = []
    for key in expected:
        if not entries.get(key):
            found.append(f"not translated: {key}")
    for key, value in entries.items():
        if key != "@name" and key not in expected:
            found.append(f"unknown: {key}")
        if value and not key.startswith("@") and CODE.findall(key) != CODE.findall(value):
            found.append(f"the codes are not kept: {key}")
        if key.startswith("@named.") and value.count("%s") != 1:
            found.append(f"%s must be there once: {key}")
        try:
            value.encode("cp1252")
        except UnicodeEncodeError as error:
            found.append(f"the game has no {value[error.start]!r}: {key}")
    return found


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--write", action="store_true", help="add the missing lines")
    arguments = parser.parse_args()
    languages = ROOT / "languages"
    english = read_language(languages / "en" / "port.txt")
    expected = program_texts(ROOT / "src")
    expected += [key for key in english if key.startswith("@") and key != "@name"]
    failed = False
    for path in sorted(languages.glob("*/port.txt")):
        entries = read_language(path)
        if arguments.write:
            missing = [key for key in expected if key not in entries]
            if missing:
                with path.open("a", encoding="utf-8", newline="\n") as output:
                    output.write("".join(f"{key} =\n" for key in missing))
                print(f"{path.parent.name}: {len(missing)} lines added")
                entries = read_language(path)
        for problem in problems(entries, expected):
            print(f"{path.parent.name}: {problem}")
            failed = True
    if not failed:
        print("The languages are complete.")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
