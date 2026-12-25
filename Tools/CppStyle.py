"""Project-owned text and C++ checks. Only the explicit Indent action may write sources."""
import collections
import re
import subprocess
from pathlib import Path
from ast_grep_py import SgRoot

def Kind(Node):
    return Node.kind() if Node else ""

def HasAuto(Node):
    if Node.kind() == "auto":
        return True

    return not Node.is_leaf() and any(HasAuto(Child) for Child in Node.children())

def ApplyMemberIndentation(Formatted):
    # clang-format indents every record member twice with IndentAccessModifiers.
    # Remove one tab per enclosing record until its first explicit access label.
    Tree = SgRoot(Formatted, "cpp").root()
    Lines = Formatted.splitlines(keepends=True)
    Depth = collections.Counter()

    for Body in Tree.find_all(kind="field_declaration_list"):
        Stop = next((Item.range().start.line for Item in Body.named_children()
                     if Item.kind() == "access_specifier"), Body.range().end.line)
        Depth.update(range(Body.range().start.line + 1, Stop))

    if not Depth:
        return Formatted

    # Never change the contents of multi-line literals or macro continuations.
    for KindName in ("raw_string_literal", "string_literal", "char_literal", "preproc_def", "preproc_function_def"):
        for Token in Tree.find_all(kind=KindName):
            Span = Token.range()

            Stop = Span.end.line + (1 if Span.end.column else 0)

            for Index in range(Span.start.line + 1, Stop):
                Depth.pop(Index, None)

    for Index, Tabs in Depth.items():
        if Lines[Index].startswith("\t" * Tabs):
            Lines[Index] = Lines[Index][Tabs:]

    return "".join(Lines)

def CanRestoreIndentation(Text, Formatted, Expected):
    if Text == Formatted:
        return True

    Original = Text.splitlines(keepends=True)
    Baseline = Formatted.splitlines(keepends=True)
    Adjusted = Expected.splitlines(keepends=True)
    return len(Original) == len(Baseline) == len(Adjusted) and all(
        Current in (Before, After) for Current, Before, After in zip(Original, Baseline, Adjusted))

def CaseBlock(Case):
    Value = Case.field("value")
    Items = [Item for Item in Case.named_children() if Item != Value and Kind(Item) != "comment"]

    if len(Items) == 1 and Kind(Items[0]) == "compound_statement":
        return Items[0]

    return None

def ExitsCase(Node):
    if Kind(Node) in ("break_statement", "return_statement", "throw_statement", "continue_statement",
                      "co_return_statement"):
        return True

    if Kind(Node) in ("compound_statement", "else_clause"):
        Items = [Item for Item in Node.named_children() if Kind(Item) != "comment"]
        return bool(Items) and ExitsCase(Items[-1])

    if Kind(Node) == "if_statement":
        return ExitsCase(Node.field("consequence")) and ExitsCase(Node.field("alternative"))

    if Kind(Node) == "switch_statement":
        # Even a conditional break targeting this nested switch can reach the next outer case.
        Body = Node.field("body")

        if Kind(Body) != "compound_statement":
            return False

        Targets = {"switch_statement", "for_statement", "for_range_loop", "while_statement", "do_statement"}

        for Jump in Body.find_all(kind="break_statement"):
            if next((Parent for Parent in Jump.ancestors() if Kind(Parent) in Targets), None) == Node:
                return False

        Cases = [Item for Item in Body.named_children() if Kind(Item) == "case_statement"]
        return any(Case.field("value") is None for Case in Cases) and all(ExitsCase(CaseBlock(Case)) for Case in Cases)

    return False

def InspectCpp(Name, Source, Errors, Review):
    Tree = SgRoot(Source, "cpp").root()
    Lines = Source.splitlines()

    def Flag(Node, Rule, Manual=False):
        Target = Review if Manual else Errors
        Target.append({"file": Name, "line": Node.range().start.line + 1, "rule": Rule})

    if HasAuto(Tree):
        Flag(Tree, "explicit-type")

    for Node in Tree.find_all(kind="lambda_expression"):
        Flag(Node, "named-callback")

    for Node in Tree.find_all(kind="ERROR"):
        Flag(Node, "parser-recovery", True)

    for Node in Tree.find_all(kind="namespace_definition"):
        Flag(Node, "framework-or-linkage", True)

    for Switch in Tree.find_all(kind="switch_statement"):
        if Kind(Switch.field("body")) != "compound_statement":
            Flag(Switch, "switch-braces")

    for Case in Tree.find_all(kind="case_statement"):
        Block = CaseBlock(Case)

        if not Block:
            Flag(Case, "case-braces")
        elif not ExitsCase(Block):
            Flag(Case, "case-exit")

    for Control in ("if_statement", "for_statement", "for_range_loop"):
        for Node in Tree.find_all(kind=Control):
            Body = Node.field("consequence" if Control == "if_statement" else "body")

            if Body and Kind(Body) != "compound_statement":
                Flag(Node, "braces")

            Alternative = Node.field("alternative")

            if Alternative:
                Items = [Item for Item in Alternative.named_children() if Item.kind() != "comment"]

                if Items and Kind(Items[-1]) not in ("if_statement", "compound_statement"):
                    Flag(Alternative, "else-braces")

    for Block in Tree.find_all(kind="compound_statement"):
        Children = [Node for Node in Block.named_children() if Node.kind() != "comment"]

        for Left, Right in zip(Children, Children[1:]):
            if Kind(Left) == Kind(Right) == "case_statement":
                if Right.range().start.line > Left.range().end.line + 1 and not Lines[Left.range().end.line + 1].strip():
                    Flag(Right, "case-gap")

            if {Kind(Left), Kind(Right)} & {"if_statement", "for_statement", "for_range_loop"}:
                if Left.range().end.line + 1 == Right.range().start.line and not Kind(Right).startswith("preproc"):
                    Flag(Right, "control-gap")

    for Body in Tree.find_all(kind="field_declaration_list"):
        IsClass = Kind(Body.parent()) == "class_specifier"
        Access = None
        LastName = None
        Level = len(Lines[Body.range().start.line]) - len(Lines[Body.range().start.line].lstrip("\t"))

        for Member in Body.named_children():
            if Member.kind() == "access_specifier":
                Access = Member.text().strip().rstrip(":")
                LastName = None

                if not Lines[Member.range().start.line].startswith("\t" * (Level + 1) + Access):
                    Flag(Member, "access-indent")

                continue

            if Member.kind() in ("template_declaration", "field_declaration", "function_definition", "declaration",
                                 "alias_declaration", "type_definition", "using_declaration", "friend_declaration"):
                Start = Member.range().start
                Expected = Level + (2 if Access else 1)

                if Lines[Start.line][:Start.column] != "\t" * Expected:
                    Flag(Member, "member-indent")

            if not IsClass:
                continue

            if Member.kind() == "template_declaration":
                Member = next((Item for Item in Member.named_children() if Item.kind() in
                              ("function_definition", "declaration", "field_declaration")), Member)

            if Member.kind() not in ("field_declaration", "function_definition", "declaration"):
                continue

            Decl = Member.field("declarator")
            Function = Member.kind() == "function_definition" or (Decl and
                       (Kind(Decl) == "function_declarator" or Decl.find(kind="function_declarator") is not None))

            if Function and re.search(r"\(\s*\*\s*\w+\s*\)\s*\(", Member.text()):
                Function = False

            if Function and Access in (None, "private"):
                Flag(Member, "private-method")
            elif not Function and Decl and Access == "public":
                Flag(Member, "public-field")

            if Kind(Decl) == "function_declarator" and Kind(Decl.field("declarator")) == "field_identifier":
                Current = Decl.field("declarator").text().casefold()

                if LastName and PreviousLine + 1 == Member.range().start.line and Current < LastName:
                    Flag(Member, "review-group-order", True)

                LastName = Current
                PreviousLine = Member.range().end.line
            else:
                LastName = None

def InspectSources(Root, Profile, Files, Formatter, FixIndent=False):
    Changed = []
    Errors = []
    Review = []
    Count = 0
    TextCount = 0
    Extensions = {".cpp", ".h", ".hh", ".hpp", ".cc", ".inl", ".cxx", ".ixx"}
    Skip = {Item.casefold() for Item in Profile["ExcludeRoots"]}
    Extras = [Path(File) for File in ["Notice.md"] if (Root / File).is_file()]
    Extras.extend(Item.relative_to(Root) for Item in (Root / "docs").rglob("*") if Item.is_file())

    for Item in sorted(set(Files + Extras)):
        if Item.parts[0].casefold() in Skip or Item.suffix.lower() in {".ico", ".png", ".jpg", ".zip", ".woff", ".woff2", ".ttf", ".bmp"}:
            continue

        File = Root / Item
        Name = Item.as_posix()
        Data = File.read_bytes()

        if b"\x00" in Data and Item.suffix.lower() not in Extensions | {".md", ".json", ".yaml", ".xml", ".txt", ".bat", ".py"}:
            continue

        TextCount += 1

        try:
            Text = Data.decode("utf-8")
            Residue = Data.replace(b"\r\n", b"")
            Valid = not Text.startswith("\ufeff") and b"\n" not in Residue and b"\r" not in Residue
            Valid = Valid and (not Data or Data.endswith(b"\r\n")) and "\x00" not in Text
        except UnicodeError:
            Valid = False

        if not Valid:
            Errors.append({"file": Name, "rule": "utf8-no-bom-crlf"})
            continue

        if Item.suffix.lower() not in Extensions:
            continue

        Count += 1
        Result = subprocess.run([Formatter, "--Werror", File], capture_output=True)

        if Result.returncode:
            Errors.append({"file": Name, "rule": "clang-format", "message": Result.stderr.decode("utf-8", "replace")[:230]})
        else:
            Formatted = Result.stdout.decode("utf-8")
            Expected = ApplyMemberIndentation(Formatted)

            if Text != Expected:
                # Only restore implicit member indentation. Leave unrelated formatting to the editor.
                if FixIndent and CanRestoreIndentation(Text, Formatted, Expected) and File.read_bytes() == Data:
                    File.write_bytes(Expected.encode("utf-8"))
                    Text = Expected
                    Changed.append(Name)
                else:
                    Errors.append({"file": Name, "rule": "member-indent" if Text == Formatted else "clang-format"})

        InspectCpp(Name, Text.replace("\r\n", "\n"), Errors, Review)

    if not Count:
        Errors.append({"rule": "missing-cpp"})

    return {"files": TextCount, "cpp": Count, "indented": Changed, "errors": Errors, "review": Review,
            "reviewCounts": dict(collections.Counter(Item["rule"] for Item in Review))}
