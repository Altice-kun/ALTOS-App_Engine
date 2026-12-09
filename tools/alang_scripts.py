"""Translate restricted Python, Ruby, and JavaScript source into alang."""

import ast
from dataclasses import dataclass
import json
import re


INT64_MAX = (1 << 63) - 1
INT64_MIN_MAGNITUDE = INT64_MAX + 1
INT64_MIN_EXPR = f"(-{INT64_MAX} - 1)"


@dataclass(frozen=True)
class Expression:
    code: str
    kind: str = "integer"


class Script:
    def __init__(self, filename, integer_limit):
        self.filename = filename
        self.integer_limit = integer_limit

    def fail(self, line, message):
        raise ValueError(f"{self.filename}:{line}: {message}")

    def integer(self, value, line):
        if value > self.integer_limit:
            self.fail(line, "integer outside the supported range")
        return Expression(str(value))

    def string(self, value, line):
        if any(ord(c) < 32 and c not in "\n\r\t" or 0xD800 <= ord(c) <= 0xDFFF for c in value):
            self.fail(line, "unsupported character in string literal")
        return Expression(json.dumps(value, ensure_ascii=False), "text")

    def variable(self, name, scope, line):
        if name not in scope:
            self.fail(line, f"local '{name}' must be assigned before use")
        return Expression("script_" + name)

    def binary(self, operator, left, right, line):
        kind = "integer" if operator in ("+", "-", "*") else "boolean"
        operands = "boolean" if operator in ("&&", "||") else "integer"
        if left.kind != operands or right.kind != operands:
            self.fail(line, f"'{operator}' requires {operands} operands")
        return Expression(f"({left.code} {operator} {right.code})", kind)

    def unary(self, operator, value, line):
        kind = "boolean" if operator == "!" else "integer"
        if value.kind != kind:
            self.fail(line, f"'{operator}' requires a {kind} operand")
        if operator == "+":
            return value
        return Expression(f"({operator}({value.code}))", kind)

    def condition(self, expression, line):
        if expression.kind != "boolean":
            self.fail(line, "use a comparison or a boolean expression as the condition")
        return expression.code

    def assignment(self, name, value, scope, line, declare):
        if not re.fullmatch(r"[A-Za-z_][A-Za-z_0-9]*", name):
            self.fail(line, "local names must use ASCII letters, digits and underscores")
        if name in {"print", "puts", "sleep", "wait", "console"}:
            self.fail(line, f"'{name}' is reserved by the scripting interface")
        if value.kind != "integer":
            self.fail(line, "local variables must contain integers")
        if declare and name in scope:
            self.fail(line, f"local '{name}' is already declared")
        if not declare and name not in scope:
            self.fail(line, f"declare '{name}' before use or before entering the block")
        scope.add(name)
        return f"{'let ' if declare else ''}script_{name} = {value.code};"

    def call(self, name, value, line):
        if name == "wait":
            name = "sleep"
        kinds = ("integer",) if name == "sleep" else ("integer", "text")
        if value.kind not in kinds:
            self.fail(line, f"unsupported argument for '{name}'")
        return f"{name}({value.code});"


PYTHON_BINARY = {ast.Add: "+", ast.Sub: "-", ast.Mult: "*"}
PYTHON_COMPARE = {ast.Eq: "==", ast.NotEq: "!=", ast.Lt: "<", ast.LtE: "<=", ast.Gt: ">", ast.GtE: ">="}
PYTHON_UNARY = {ast.UAdd: "+", ast.USub: "-", ast.Not: "!"}


class PythonScript(Script):
    def expression(self, node, scope):
        line = node.lineno
        if isinstance(node, ast.Constant):
            if type(node.value) is bool:
                return Expression(str(int(node.value)), "boolean")
            if type(node.value) is int:
                return self.integer(node.value, line)
            if type(node.value) is str:
                return self.string(node.value, line)
        if isinstance(node, ast.Name):
            return self.variable(node.id, scope, line)
        if isinstance(node, ast.BinOp) and type(node.op) in PYTHON_BINARY:
            return self.binary(PYTHON_BINARY[type(node.op)], self.expression(node.left, scope),
                               self.expression(node.right, scope), line)
        if isinstance(node, ast.Compare) and len(node.ops) == 1 and type(node.ops[0]) in PYTHON_COMPARE:
            return self.binary(PYTHON_COMPARE[type(node.ops[0])], self.expression(node.left, scope),
                               self.expression(node.comparators[0], scope), line)
        if isinstance(node, ast.BoolOp):
            operator = "&&" if isinstance(node.op, ast.And) else "||"
            result = self.expression(node.values[0], scope)
            for operand in node.values[1:]:
                result = self.binary(operator, result, self.expression(operand, scope), line)
            return result
        if isinstance(node, ast.UnaryOp) and type(node.op) in PYTHON_UNARY:
            if isinstance(node.op, ast.USub) and isinstance(node.operand, ast.Constant):
                value = node.operand.value
                if type(value) is int and value == INT64_MIN_MAGNITUDE:
                    return Expression(INT64_MIN_EXPR)
            return self.unary(PYTHON_UNARY[type(node.op)], self.expression(node.operand, scope), line)
        self.fail(line, "unsupported Python expression")

    def block(self, statements, scope, top_level=False):
        lines = []
        for node in statements:
            line = node.lineno
            if isinstance(node, ast.Assign) and len(node.targets) == 1 and isinstance(node.targets[0], ast.Name):
                name = node.targets[0].id
                value = self.expression(node.value, scope)
                lines.append(self.assignment(name, value, scope, line, top_level and name not in scope))
            elif isinstance(node, ast.Expr) and isinstance(node.value, ast.Call):
                call = node.value
                if (not isinstance(call.func, ast.Name) or call.func.id not in {"print", "sleep", "wait"}
                        or len(call.args) > 1 or call.keywords or not call.args and call.func.id != "print"):
                    self.fail(line, "use print(value), print() or sleep(ticks)")
                value = self.expression(call.args[0], scope) if call.args else self.string("", line)
                lines.append(self.call(call.func.id, value, line))
            elif isinstance(node, (ast.If, ast.While)):
                is_if = isinstance(node, ast.If)
                if not is_if and node.orelse:
                    self.fail(line, "Python while/else is unsupported")
                keyword = "if" if is_if else "while"
                condition = self.condition(self.expression(node.test, scope), line)
                lines.append(f"{keyword} ({condition}) {{")
                lines.extend(self.block(node.body, scope))
                if node.orelse:
                    lines.append("} else {")
                    lines.extend(self.block(node.orelse, scope))
                lines.append("}")
            elif not isinstance(node, ast.Pass):
                self.fail(line, "unsupported Python statement")
        return lines

    def parse(self, source):
        try:
            tree = ast.parse(source, filename=self.filename)
        except SyntaxError as error:
            self.fail(error.lineno or 1, error.msg)
        return self.block(tree.body, set(), top_level=True)


@dataclass(frozen=True)
class Token:
    code: str
    kind: str
    line: int


SCRIPT_TOKENS = re.compile(
    r"(?P<space>[ \t]+)|(?P<newline>\r\n|\r|\n)"
    r"|(?P<string>\"(?:[^\"\\\r\n]|\\[^\r\n])*\"|'(?:[^'\\\r\n]|\\[^\r\n])*')"
    r"|(?P<integer>0|[1-9][0-9]*)|(?P<name>[A-Za-z_][A-Za-z_0-9]*)"
    r"|(?P<symbol>===|!==|==|!=|<=|>=|&&|\|\||\+\+|--|\*\*|[(){}.;=<>+*!-])"
)
OPERATORS = {"||": 1, "&&": 2, "==": 3, "!=": 3, "===": 3, "!==": 3,
             "<": 4, "<=": 4, ">": 4, ">=": 4, "+": 5, "-": 5, "*": 6}
JS_RESERVED = set("await break case catch class const continue debugger default delete do else enum export extends "
                  "false finally for function if implements import in instanceof interface let new null package "
                  "private protected public return static super switch this throw true try typeof var void while with yield".split())
RUBY_RESERVED = set("alias and begin break case class def defined do else elsif end ensure false for if in module "
                    "next nil not or redo rescue retry return self super then true undef unless until when while yield".split())
ESCAPES = {"n": "\n", "r": "\r", "t": "\t", "\\": "\\", '"': '"', "'": "'"}


class TextScript(Script):
    def __init__(self, filename, ruby):
        super().__init__(filename, (1 << (63 if ruby else 53)) - 1)
        self.ruby = ruby

    def tokens(self, source):
        line, at = 1, 0
        comment = "#" if self.ruby else "//"
        while at < len(source):
            if source.startswith(comment, at):
                while at < len(source) and source[at] not in "\r\n":
                    at += 1
                continue
            match = SCRIPT_TOKENS.match(source, at)
            if not match:
                self.fail(line, f"unsupported character {source[at]!r}")
            kind = match.lastgroup
            if kind == "newline":
                if self.ruby:
                    yield Token("\n", kind, line)
                line += 1
            elif kind != "space":
                yield Token(match[0], kind, line)
            at = match.end()
        yield Token("", "end of file", line)

    def take(self, code=None):
        token = self.current
        if code is not None and token.code != code:
            self.fail(token.line, f"expected {code!r}, found {token.code or token.kind!r}")
        if token.kind == "end of file":
            self.fail(token.line, "unexpected end of file")
        self.current = next(self.stream)
        return token

    def name(self):
        token = self.take()
        reserved = RUBY_RESERVED if self.ruby else JS_RESERVED
        if token.kind != "name" or token.code in reserved or self.ruby and not re.match(r"[a-z_]", token.code):
            self.fail(token.line, "expected a local variable name")
        return token

    def literal(self, token):
        quote, value = token.code[0], token.code[1:-1]
        if self.ruby and quote == '"' and re.search(r"#[{@$]", value):
            self.fail(token.line, "Ruby interpolation is unsupported")

        def escape(match):
            key = match[0][1]
            if self.ruby and quote == "'" and key not in ("'", "\\"):
                return match[0]
            if key not in ESCAPES:
                self.fail(token.line, f"unsupported escape {match[0]!r}")
            return ESCAPES[key]

        return self.string(re.sub(r"\\.", escape, value), token.line)

    def expression(self, scope, precedence=1):
        if self.current.code == "(":
            self.take("(")
            left = self.expression(scope)
            self.take(")")
        elif self.current.code in ("+", "-", "!"):
            operator = self.take()
            if self.ruby and operator.code == "-" and self.current.code == str(INT64_MIN_MAGNITUDE):
                self.take()
                left = Expression(INT64_MIN_EXPR)
            else:
                left = self.unary(operator.code, self.expression(scope, 7), operator.line)
        elif self.current.code in ("true", "false"):
            left = Expression("1" if self.take().code == "true" else "0", "boolean")
        elif self.current.kind == "integer":
            token = self.take()
            if len(token.code) > 19:
                self.fail(token.line, "integer outside the supported range")
            left = self.integer(int(token.code), token.line)
        elif self.current.kind == "string":
            left = self.literal(self.take())
        else:
            identifier = self.name()
            left = self.variable(identifier.code, scope, identifier.line)
        while OPERATORS.get(self.current.code, 0) >= precedence:
            operator = self.take()
            if self.ruby and operator.code in {"===", "!=="}:
                self.fail(operator.line, "use == or != for Ruby equality")
            right = self.expression(scope, OPERATORS[operator.code] + 1)
            code = {"===": "==", "!==": "!="}.get(operator.code, operator.code)
            left = self.binary(code, left, right, operator.line)
        return left

    def terminator(self):
        if not self.ruby:
            self.take(";")
        elif self.current.code and self.current.code not in ("\n", ";"):
            self.fail(self.current.line, "expected a newline or semicolon")

    def expression_call(self, scope, parenthesized):
        if parenthesized:
            self.take("(")
        expression = self.expression(scope)
        if parenthesized:
            self.take(")")
        return expression

    def block(self, scope, top_level=False):
        lines = []
        terminators = {"", "else", "end" if self.ruby else "}"}
        while self.current.code not in terminators:
            keyword = self.current.code
            line = self.current.line
            if self.ruby and keyword in {"\n", ";"}:
                self.take()
                continue
            if keyword in {"if", "while"}:
                self.take()
                value = self.expression_call(scope, not self.ruby)
                condition = self.condition(value, line)
                if self.ruby:
                    self.terminator()
                else:
                    self.take("{")
                lines.append(f"{keyword} ({condition}) {{")
                lines.extend(self.block(scope.copy()))
                if not self.ruby:
                    self.take("}")
                if keyword == "if" and self.current.code == "else":
                    self.take()
                    if self.ruby:
                        self.terminator()
                    else:
                        self.take("{")
                    lines.append("} else {")
                    lines.extend(self.block(scope.copy()))
                    if not self.ruby:
                        self.take("}")
                if self.ruby:
                    self.take("end")
                    self.terminator()
                lines.append("}")
                continue
            if self.ruby and keyword in {"puts", "print", "sleep", "wait"}:
                self.take()
                value = self.expression_call(scope, self.current.code == "(")
                call = {"puts": "print", "print": "write"}.get(keyword, keyword)
                if keyword == "puts" and value.kind == "text" and json.loads(value.code).endswith("\n"):
                    call = "write"
                lines.append(self.call(call, value, line))
            elif not self.ruby and keyword in {"console", "sleep", "wait"}:
                self.take()
                if keyword == "console":
                    self.take(".")
                    self.take("log")
                call = "print" if keyword == "console" else keyword
                lines.append(self.call(call, self.expression_call(scope, True), line))
            else:
                declare = not self.ruby and keyword == "let"
                if declare:
                    self.take()
                name = self.name().code
                self.take("=")
                value = self.expression(scope)
                if self.ruby:
                    declare = top_level and name not in scope
                lines.append(self.assignment(name, value, scope, line, declare))
            self.terminator()
        return lines

    def parse(self, source):
        self.stream = iter(self.tokens(source))
        self.current = next(self.stream)
        lines = self.block(set(), top_level=True)
        if self.current.code:
            self.fail(self.current.line, f"unexpected {self.current.code!r}")
        return lines


def translate(source: str, language: str, filename: str = "<script>") -> str:
    """Produce alang for one synchronous application with an implicit main."""
    suffix = language.removeprefix(".").lower()
    if suffix in {"py", "python"}:
        script = PythonScript(filename, INT64_MAX)
    elif suffix in {"rb", "ruby", "js", "javascript"}:
        script = TextScript(filename, ruby=suffix in {"rb", "ruby"})
    else:
        raise ValueError(f"{filename}: unsupported scripting language {suffix!r}")
    if len(source) > 65536:
        script.fail(1, "script exceeds 65536 characters")
    try:
        return "\n".join(("fn main() {", *script.parse(source), "return 0;", "}", ""))
    except RecursionError:
        script.fail(1, "script nesting is too deep")
