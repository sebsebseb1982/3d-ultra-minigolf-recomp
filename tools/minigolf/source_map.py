"""Map decompiled functions to source files through assertion symbols.

The decompilation is treated as read-only input.  Only the JSON report requested
through ``--output`` is written.
"""

from __future__ import annotations

import argparse
import json
from pathlib import Path
import re
import sys
from typing import Any, Iterable

ASSERTION_FUNCTION = "FUN_004317c0"
ASSERTION_PREFIX = "s_E__MiniGolf_"

_ASSERTION_SYMBOL = re.compile(
    r"s_E__MiniGolf_(?P<module>[A-Za-z0-9]+)_(?P<stem>.+)_"
    r"(?P<extension>cpp|cxx|cc|c|hpp|h)_(?P<address>[0-9A-Fa-f]{8})"
)
_ASSERTION_CALL = re.compile(r"\bFUN_004317c0\s*\(")
_INTEGER_LITERAL = re.compile(
    r"(?P<sign>[+-]?)(?P<digits>0[xX][0-9A-Fa-f]+|0[bB][01]+|[0-9]+)"
    r"(?P<suffix>[uUlL]*)"
)


def parse_assertion_symbol(symbol: str) -> dict[str, str] | None:
    """Return module/source metadata, or ``None`` for an unknown symbol.

    The first underscore after the module separates it from the filename;
    subsequent underscores are preserved (for example ``Multi/NET_DPlay.cpp``).
    """

    match = _ASSERTION_SYMBOL.fullmatch(symbol.strip())
    if match is None:
        return None
    module = match.group("module")
    stem = match.group("stem")
    extension = match.group("extension")
    return {
        "module": module,
        "source": f"{module}/{stem}.{extension}",
        "symbol_address": match.group("address"),
    }


def _mask_noncode(text: str) -> str:
    """Blank comments and literals while preserving offsets and newlines."""

    masked = list(text)

    def blank(index: int) -> None:
        if masked[index] not in "\r\n":
            masked[index] = " "

    state = "code"
    quote = ""
    index = 0
    while index < len(text):
        char = text[index]
        if state == "code":
            if text.startswith("//", index):
                blank(index)
                blank(index + 1)
                index += 2
                state = "line_comment"
            elif text.startswith("/*", index):
                blank(index)
                blank(index + 1)
                index += 2
                state = "block_comment"
            elif char in "\"'":
                blank(index)
                quote = char
                index += 1
                state = "quote"
            else:
                index += 1
        elif state == "line_comment":
            if char in "\r\n":
                state = "code"
                index += 1
            else:
                blank(index)
                index += 1
        elif state == "block_comment":
            if text.startswith("*/", index):
                blank(index)
                blank(index + 1)
                index += 2
                state = "code"
            else:
                blank(index)
                index += 1
        else:
            if char == "\\":
                blank(index)
                if index + 1 < len(text):
                    blank(index + 1)
                index += 2
            else:
                blank(index)
                index += 1
                if char == quote:
                    state = "code"
    return "".join(masked)


def _parse_call(
    masked: str, open_parenthesis: int
) -> tuple[list[tuple[int, int]], int] | None:
    """Return argument spans and the closing parenthesis of one call."""

    arguments: list[tuple[int, int]] = []
    argument_start = open_parenthesis + 1
    round_depth = 1
    square_depth = 0
    brace_depth = 0
    index = argument_start
    while index < len(masked):
        char = masked[index]
        if char == "(":
            round_depth += 1
        elif char == ")":
            round_depth -= 1
            if round_depth == 0:
                if square_depth or brace_depth or round_depth < 0:
                    return None
                arguments.append((argument_start, index))
                return arguments, index
        elif char == "[":
            square_depth += 1
        elif char == "]":
            if square_depth == 0:
                return None
            square_depth -= 1
        elif char == "{":
            brace_depth += 1
        elif char == "}":
            if brace_depth == 0:
                return None
            brace_depth -= 1
        elif (
            char == ","
            and round_depth == 1
            and square_depth == 0
            and brace_depth == 0
        ):
            arguments.append((argument_start, index))
            argument_start = index + 1
        index += 1
    return None


def _parse_integer_literal(argument: str) -> int | None:
    match = _INTEGER_LITERAL.fullmatch(argument.strip())
    if match is None:
        return None
    digits = match.group("digits")
    lowered = digits.lower()
    if lowered.startswith("0x"):
        base = 16
    elif lowered.startswith("0b"):
        base = 2
    elif len(digits) > 1 and digits.startswith("0"):
        base = 8
    else:
        base = 10
    try:
        value = int(digits, base)
    except ValueError:
        return None
    return -value if match.group("sign") == "-" else value


def _compact(argument: str) -> str:
    return " ".join(argument.split())


def extract_assertion_references(
    text: str,
) -> tuple[list[dict[str, Any]], list[str]]:
    """Extract assertion calls without altering the supplied pseudocode.

    Non-literal second arguments are retained as ``line_argument`` with a null
    ``source_line``.  Malformed assertion-like calls produce warnings rather
    than aborting the complete export.
    """

    masked = _mask_noncode(text)
    references: list[dict[str, Any]] = []
    warnings: list[str] = []
    position = 0
    while match := _ASSERTION_CALL.search(masked, position):
        position = match.end()
        pseudocode_line = text.count("\n", 0, match.start()) + 1
        open_parenthesis = masked.find("(", match.start(), match.end())
        parsed_call = _parse_call(masked, open_parenthesis)
        if parsed_call is None:
            semicolon = masked.find(";", match.end())
            fragment_end = (
                semicolon
                if semicolon >= 0
                else min(len(masked), match.start() + 512)
            )
            if ASSERTION_PREFIX in masked[match.start() : fragment_end]:
                warnings.append(
                    f"line {pseudocode_line}: could not parse assertion call"
                )
            continue

        argument_spans, close_parenthesis = parsed_call
        arguments = [text[start:end].strip() for start, end in argument_spans]
        call_text = masked[match.start() : close_parenthesis + 1]
        first_argument = arguments[0] if arguments else ""
        symbol = parse_assertion_symbol(first_argument)
        if symbol is None:
            if ASSERTION_PREFIX in call_text:
                warnings.append(
                    f"line {pseudocode_line}: unrecognized assertion symbol "
                    f"{first_argument!r}"
                )
            continue

        second_argument = arguments[1] if len(arguments) > 1 else ""
        source_line = _parse_integer_literal(second_argument)
        references.append(
            {
                "symbol": first_argument,
                "module": symbol["module"],
                "source": symbol["source"],
                "symbol_address": symbol["symbol_address"],
                "pseudocode_line": pseudocode_line,
                "line_argument": _compact(second_argument) if second_argument else None,
                "source_line": source_line,
            }
        )
        if len(arguments) < 2:
            warnings.append(
                f"line {pseudocode_line}: assertion call has no source-line argument"
            )
    return references, warnings


def _manifest_entries(decompilation: Path) -> list[Any]:
    manifest = decompilation / "functions.json"
    try:
        data = json.loads(manifest.read_text(encoding="utf-8"))
    except json.JSONDecodeError as error:
        raise ValueError(f"Invalid JSON in {manifest}: {error}") from error
    if not isinstance(data, dict) or not isinstance(data.get("functions"), list):
        raise ValueError(f"Expected a 'functions' array in {manifest}")
    return data["functions"]


def build_source_map(decompilation: Path) -> dict[str, Any]:
    """Build the complete source index, skipping absent inputs with warnings."""

    decompilation = Path(decompilation)
    entries = _manifest_entries(decompilation)
    functions: list[dict[str, Any]] = []
    warnings: list[dict[str, Any]] = []

    for index, entry in enumerate(entries):
        if not isinstance(entry, dict):
            warnings.append(
                {
                    "kind": "invalid_manifest_entry",
                    "index": index,
                    "message": "Function entry is not an object",
                }
            )
            continue
        address = entry.get("address")
        name = entry.get("name")
        file_value = entry.get("file")
        if not all(isinstance(value, str) and value for value in (address, name, file_value)):
            warnings.append(
                {
                    "kind": "invalid_manifest_entry",
                    "index": index,
                    "message": "Function entry requires address, name and file strings",
                }
            )
            continue

        relative_file = Path(file_value).as_posix()
        source_path = decompilation / file_value
        try:
            text = source_path.read_text(encoding="utf-8")
        except FileNotFoundError:
            warnings.append(
                {
                    "kind": "missing_file",
                    "address": address,
                    "name": name,
                    "file": relative_file,
                    "message": "Decompiled function file is absent",
                }
            )
            continue
        except (OSError, UnicodeError) as error:
            warnings.append(
                {
                    "kind": "read_error",
                    "address": address,
                    "name": name,
                    "file": relative_file,
                    "message": str(error),
                }
            )
            continue

        references, parse_warnings = extract_assertion_references(text)
        for message in parse_warnings:
            warnings.append(
                {
                    "kind": "parse_warning",
                    "address": address,
                    "name": name,
                    "file": relative_file,
                    "message": message,
                }
            )
        if not references:
            continue

        modules = sorted({str(reference["module"]) for reference in references})
        sources = sorted({str(reference["source"]) for reference in references})
        source_lines = sorted(
            {
                int(reference["source_line"])
                for reference in references
                if reference["source_line"] is not None
            }
        )
        literal_count = sum(
            reference["source_line"] is not None for reference in references
        )
        functions.append(
            {
                "address": address,
                "name": name,
                "file": relative_file,
                "module": modules[0] if len(modules) == 1 else None,
                "source": sources[0] if len(sources) == 1 else None,
                "modules": modules,
                "sources": sources,
                "reference_count": len(references),
                "literal_reference_count": literal_count,
                "non_literal_reference_count": len(references) - literal_count,
                "source_lines": source_lines,
                "references": references,
            }
        )

    functions.sort(key=lambda item: (item["address"], item["name"], item["file"]))
    source_groups: dict[
        str, list[tuple[dict[str, Any], list[dict[str, Any]]]]
    ] = {}
    for function in functions:
        by_source: dict[str, list[dict[str, Any]]] = {}
        for reference in function["references"]:
            by_source.setdefault(str(reference["source"]), []).append(reference)
        for source, references in by_source.items():
            source_groups.setdefault(source, []).append((function, references))

    source_summaries: list[dict[str, Any]] = []
    for source in sorted(source_groups):
        grouped_functions = source_groups[source]
        references = [
            reference
            for _function, function_references in grouped_functions
            for reference in function_references
        ]
        modules = sorted({str(reference["module"]) for reference in references})
        literal_count = sum(
            reference["source_line"] is not None for reference in references
        )
        source_summaries.append(
            {
                "module": modules[0] if len(modules) == 1 else None,
                "source": source,
                "function_count": len(grouped_functions),
                "functions": [function["name"] for function, _ in grouped_functions],
                "reference_count": len(references),
                "literal_reference_count": literal_count,
                "non_literal_reference_count": len(references) - literal_count,
                "source_lines": sorted(
                    {
                        int(reference["source_line"])
                        for reference in references
                        if reference["source_line"] is not None
                    }
                ),
                "symbols": sorted(
                    {str(reference["symbol"]) for reference in references}
                ),
            }
        )

    reference_count = sum(int(function["reference_count"]) for function in functions)
    literal_count = sum(
        int(function["literal_reference_count"]) for function in functions
    )
    return {
        "schema_version": 1,
        "decompilation": str(decompilation),
        "assertion_function": ASSERTION_FUNCTION,
        "summary": {
            "function_count": len(functions),
            "reference_count": reference_count,
            "literal_reference_count": literal_count,
            "non_literal_reference_count": reference_count - literal_count,
            "source_count": len(source_summaries),
            "sources": source_summaries,
        },
        "functions": functions,
        "warnings": warnings,
    }


def _ensure_safe_output(decompilation: Path, output: Path) -> None:
    """Refuse to overwrite the manifest or any decompiled C input."""

    root = Path(decompilation).resolve()
    destination = Path(output).resolve()
    protected = {
        (root / "functions.json").resolve(),
        (root / "decompiled-all.c").resolve(),
    }
    try:
        entries = _manifest_entries(root)
    except (OSError, ValueError):
        entries = []
    for entry in entries:
        if isinstance(entry, dict) and isinstance(entry.get("file"), str):
            protected.add((root / entry["file"]).resolve())
    under_root = destination == root or root in destination.parents
    if destination in protected or (
        under_root and destination.suffix.lower() in {".c", ".h"}
    ):
        raise ValueError(f"Refusing to overwrite decompilation input: {output}")


def main(argv: Iterable[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--decompilation",
        type=Path,
        required=True,
        help="Directory containing functions.json and functions/*.c",
    )
    parser.add_argument(
        "--output", type=Path, required=True, help="Write the JSON source index here"
    )
    args = parser.parse_args(argv)
    try:
        report = build_source_map(args.decompilation)
        _ensure_safe_output(args.decompilation, args.output)
        encoded = json.dumps(report, indent=2, ensure_ascii=False) + "\n"
        args.output.parent.mkdir(parents=True, exist_ok=True)
        args.output.write_text(encoded, encoding="utf-8", newline="\n")
    except (OSError, ValueError) as error:
        parser.exit(1, f"error: {error}\n")
    summary = report["summary"]
    print(
        f"Indexed {summary['function_count']} functions and "
        f"{summary['reference_count']} assertion references across "
        f"{summary['source_count']} sources"
    )
    print(f"Wrote {args.output}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
