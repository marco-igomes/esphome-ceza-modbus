"""Fails when a table in a header is not one object for the whole program.

Run with `python3 check-header-tables.py`. It reads every `.h` file of the component and of tests/, but tests/build/.
A table is a constant or a `static` variable that is not one number, one pointer or one reference: an array, a
`std::array`, a struct. At namespace scope, outside every class and function, it must be `inline constexpr`. Without
`inline`, with `static`, or in an unnamed namespace, each source file gets a table of its own, and an address taken in
one file is not in the table of another.
A type the check does not know, such as an enum or `auto`, counts as a table.
These forms are not checked, and the review must catch them: a table after the first name of a declaration
(`constexpr int A = 1, B[] = {2};`), one with its values in round brackets or with `__attribute__`, one a macro
writes, and one after a raw string that holds a quote.
"""

# Keeps the type hints as text, so `str | None` also runs on Python 3.9
from __future__ import annotations

import re
import sys
from collections.abc import Iterator
from pathlib import Path

FOLDER = Path(__file__).resolve().parent.parent
HEADER_FOLDERS = (Path("components") / "ceza_modbus", Path("tests"))
BUILD = Path("tests") / "build"

# Text that declares nothing: comments, preprocessor lines, strings, characters and `[[...]]` attributes
NOT_CODE = re.compile(r"//[^\n]*|/\*[\s\S]*?\*/|^[ \t]*#(?:\\\n|[^\n])*|\"(?:\\.|[^\"\\\n])*\""
                      r"|(?<!\w)'(?:\\.|[^'\\\n])+'|\[\[[^\]]*\]\]", re.MULTILINE)
NAMESPACE = re.compile(r"\bnamespace\b(?P<name>[\w:\s]*)$")
# `extern "C"`, its string left out
EXTERN_BLOCK = re.compile(r"\bextern\s*$")
TEMPLATE_ARGUMENTS = re.compile(r"<[^<>]*>")
ARRAY_BOUND = re.compile(r"\[[^\]]*\]")
ALIGNAS_OR_DECLTYPE = re.compile(r"\b(?:alignas|decltype)\s*\((?:[^()]|\([^()]*\))*\)")
# A name with its `(`; the `(` of a function pointer, `(*`, is not one
FUNCTION = re.compile(r"\boperator\b|[^\s()]\s*\((?!\s*\*)")
POINTER_OR_REFERENCE = re.compile(r"[*&]\s*(?:const\s+)?\w+\s*(?:\)|$)")
CONSTANT_OR_STATIC = frozenset({"const", "constexpr", "static"})
SPECIFIERS = CONSTANT_OR_STATIC | {"inline"}
# A declaration with one of these words defines no table of the file: `extern` names one, a template's is shared
OTHER_DECLARATIONS = frozenset({"extern", "template", "typedef"})
NUMBER_TYPES = frozenset({
    "bool", "char", "double", "float", "int", "long", "short", "signed", "unsigned", "size_t",
    "int8_t", "int16_t", "int32_t", "int64_t", "uint8_t", "uint16_t", "uint32_t", "uint64_t",
})


def code_only(text: str) -> str:
    """`text` with spaces in place of what NOT_CODE finds; every line keeps its number."""
    return NOT_CODE.sub(lambda match: re.sub(r"[^\n]", " ", match[0]), text)


def declarations(code: str) -> Iterator[tuple[int, str, bool]]:
    """Each declaration at namespace scope up to its first `{` or `;`: where it starts, its text, and whether an
    unnamed namespace holds it. Raises ValueError when the braces do not pair."""
    open_braces, start = [], 0
    for mark in re.finditer(r"[{};]", code):
        text = code[start:mark.start()]
        is_at_namespace_scope = "other" not in open_braces
        # The rest of a declaration, after its first `{}`, starts with a sign such as `,` or `)`
        first_word = re.match(r"\s*(?=\w)", text)
        if is_at_namespace_scope and first_word is not None:
            yield start + first_word.end(), text.strip(), "unnamed namespace" in open_braces
        if mark[0] == "{":
            namespace = NAMESPACE.search(text)
            if namespace is not None:
                open_braces.append("namespace" if namespace["name"].strip() else "unnamed namespace")
            else:
                open_braces.append("namespace" if EXTERN_BLOCK.search(text) else "other")
        elif mark[0] == "}":
            if not open_braces:
                raise ValueError("a } without its {")
            open_braces.pop()
        start = mark.end()
    if open_braces:
        raise ValueError("a { without its }")


def own_table(declaration: str, is_in_unnamed_namespace: bool) -> str | None:
    """The name of the table `declaration` gives each source file its own copy of; None when it gives none."""
    head = ALIGNAS_OR_DECLTYPE.sub(" ", ARRAY_BOUND.sub("[]", declaration.split("=", 1)[0]))
    while TEMPLATE_ARGUMENTS.search(head):
        head = TEMPLATE_ARGUMENTS.sub(" ", head)
    words = re.findall(r"[\w:]+", head)
    if FUNCTION.search(head) or not CONSTANT_OR_STATIC.intersection(words) or OTHER_DECLARATIONS.intersection(words):
        return None
    is_shared = "inline" in words and "static" not in words and not is_in_unnamed_namespace
    names = [word for word in re.findall(r"[\w:]+", head.split("[", 1)[0]) if word not in SPECIFIERS]
    type_words = [word.removeprefix("std::") for word in names[:-1]]
    is_number = bool(type_words) and NUMBER_TYPES.issuperset(type_words)
    is_one_value = "[" not in head and (is_number or POINTER_OR_REFERENCE.search(head) is not None)
    return None if is_shared or is_one_value else names[-1]


def problems(folder: Path = FOLDER) -> list[str]:
    found = []
    for header_folder in HEADER_FOLDERS:
        headers = [path for path in sorted((folder / header_folder).rglob("*.h"))
                   if folder / BUILD not in path.parents]
        if not headers:
            sys.exit(f"no header found in {header_folder}/: the check cannot run")
        for path in headers:
            relative = path.relative_to(folder)
            code = code_only(path.read_text(encoding="utf-8-sig"))
            try:
                for start, declaration, is_in_unnamed_namespace in declarations(code):
                    name = own_table(declaration, is_in_unnamed_namespace)
                    if name is not None:
                        line = code.count("\n", 0, start) + 1
                        found.append(f"{relative}:{line}: {name}: each source file gets its own copy of this table: "
                                     "write it `inline constexpr`, in a named namespace")
            except ValueError as error:
                sys.exit(f"{relative}: {error}: the check cannot run")
    return found


if __name__ == "__main__":
    found = problems()
    for problem in found:
        print(problem)
    print(f"header tables: {'each is one object for the whole program' if not found else f'{len(found)} to fix'}")
    sys.exit(1 if found else 0)
