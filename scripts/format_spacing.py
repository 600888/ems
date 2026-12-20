"""Add blank lines only between sibling statements in formatted C/C++ and web scripts."""

from functools import cache
import re

import tree_sitter_c
import tree_sitter_cpp
import tree_sitter_html
import tree_sitter_javascript
import tree_sitter_typescript
from tree_sitter import Language, Parser


@cache
def parser(language):
    return Parser(Language(language()))


BLOCKS = {"statement_block", "compound_statement"}
CONTAINERS = BLOCKS | {
    "translation_unit",
    "declaration_list",
    "field_declaration_list",
    "program",
    "class_body",
    "object",
}
FUNCTIONS = {
    "function_definition",
    "function_declaration",
    "generator_function_declaration",
    "method_definition",
    "class_declaration",
    "interface_declaration",
    "enum_declaration",
}
CONTROL = {
    "if_statement",
    "for_statement",
    "for_range_loop",
    "for_in_statement",
    "while_statement",
    "do_statement",
    "switch_statement",
    "try_statement",
    "compound_statement",
    "statement_block",
}


def kind(node, in_block):
    """Classify an entire statement, including an export or a function-valued variable."""
    if node.type == "export_statement":
        node = node.child_by_field_name("declaration") or node
    if node.type in FUNCTIONS:
        return "definition"
    if node.type in {
        "declaration",
        "field_declaration",
        "lexical_declaration",
        "variable_declaration",
        "pair",
    }:
        declarator = node.child_by_field_name("declarator") or node
        if node.type in {"lexical_declaration", "variable_declaration"}:
            declarator = next(
                (n for n in node.named_children if n.type == "variable_declarator"), node
            )
        # C++ direct initialization inside a block can look like a function prototype.
        if not in_block and declarator.type == "function_declarator":
            return "definition"
        value = declarator.child_by_field_name("value")
        if value and value.type in {"arrow_function", "function_expression", "lambda_expression"}:
            return "definition"
    if node.type in {"lexical_declaration", "variable_declaration", "expression_statement"} and (
        node.end_point.row - node.start_point.row >= 4
        and sum(bool(line.strip()) for line in node.text.splitlines()) >= 5
    ):
        return "long_statement"
    if node.type == "if_statement" and not node.child_by_field_name("alternative"):
        body = node.child_by_field_name("consequence")
        if body and body.type in {
            "return_statement",
            "throw_statement",
            "continue_statement",
            "break_statement",
        }:
            return "guard"
    if node.type in CONTROL and node.start_point.row != node.end_point.row:
        return "control"
    return node.type


def separate(parent, last, current):
    if "definition" in (last, current) or (last == "import_statement" and current != last):
        return True
    if parent.type == "program":
        return "long_statement" in (last, current)
    if parent.type not in BLOCKS:
        return False
    if last == "guard":
        return current not in {"guard", "if_statement"} and parent.named_child_count > 2
    if last == "control" or (current == "control" and last != "declaration"):
        return True
    return "long_statement" in (last, current) and parent.named_child_count >= 3


def boundaries(parent):
    """Keep comments with their declarations and adjacent early exits together."""
    previous = last = None
    comment = None
    for node in parent.named_children:
        if node.type == "comment":
            if previous and node.start_point.row > previous.end_point.row and not comment:
                comment = node
            continue
        current = kind(node, parent.type in BLOCKS)
        if previous and not (previous.is_error or node.is_error):
            first = comment or node
            if first.start_point.row == previous.end_point.row + 1 and not (
                previous.type == "access_specifier"
                or previous.type.startswith("preproc_")
                or node.type.startswith("preproc_")
            ):
                if separate(parent, last, current):
                    yield first.start_point.row
        previous, last, comment = node, current, None


def script_trees(suffix, data):
    if suffix == ".vue":
        # Only top-level SFC scripts. A template, including nested <script> text, stays intact.
        for element in parser(tree_sitter_html.language).parse(data).root_node.named_children:
            if element.type != "script_element":
                continue
            tag = element.named_children[0].text
            lang = re.search(rb"""\blang\s*=\s*["']?([\w-]+)""", tag)
            ext = "." + lang[1].decode() if lang else ".js"
            if ext not in {".js", ".ts", ".jsx", ".tsx"}:
                continue
            for child in element.named_children:
                if child.type == "raw_text":
                    for root, _ in script_trees(ext, child.text):
                        yield root, child.start_point.row
        return
    if suffix in {".css", ".scss", ".html"}:
        return
    if suffix in {".ts", ".cts", ".mts"}:
        language = tree_sitter_typescript.language_typescript
    elif suffix == ".tsx":
        language = tree_sitter_typescript.language_tsx
    elif suffix in {".js", ".jsx", ".mjs", ".cjs"}:
        language = tree_sitter_javascript.language
    elif suffix == ".c":
        language = tree_sitter_c.language
    else:
        language = tree_sitter_cpp.language
    yield parser(language).parse(data).root_node, 0


def spaced(path, data):
    """Return the same bytes with at most one blank line added at each selected boundary."""
    rows = set()
    for root, offset in script_trees(path.suffix, data):
        stack = [root]
        while stack:
            node = stack.pop()
            if node.type in CONTAINERS:
                rows.update(offset + row for row in boundaries(node))
            stack.extend(child for child in node.named_children if child.named_child_count)
    if not rows:
        return data
    lines = data.split(b"\n")
    off = False
    for i, line in enumerate(lines):
        if b"clang-format off" in line:
            off = True
        elif b"clang-format on" in line:
            off = False
        elif i in rows and not off and lines[i - 1].strip() and not lines[i - 1].endswith(b"\\"):
            lines[i] = b"\n" + line
    return b"\n".join(lines)
