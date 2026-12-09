"""Lower a synchronous subset of C# top-level programs into alang."""

from dataclasses import dataclass
import re

if __package__:
    from .alang_scripts import OPERATORS, SCRIPT_TOKENS, TextScript, Token
else:
    from alang_scripts import OPERATORS, SCRIPT_TOKENS, TextScript, Token


TOKENS = re.compile(r"(?P<long>[0-9]+[Ll](?![A-Za-z_0-9]))|" + SCRIPT_TOKENS.pattern)
PRECEDENCE = {op: rank for op, rank in OPERATORS.items() if op not in ("===", "!==")}
INTS = {"int": (-(1 << 31), (1 << 31) - 1), "long": (-(1 << 63), (1 << 63) - 1)}
RESERVED = set(
    "abstract as base bool break byte case catch char checked class const continue decimal default delegate do "
    "double else enum event explicit extern false finally fixed float for foreach goto if implicit in int interface "
    "internal is lock long namespace new null object operator out override params private protected public readonly "
    "ref return sbyte sealed short sizeof stackalloc static string struct switch this throw true try typeof uint "
    "ulong unchecked unsafe ushort using virtual void volatile while Console System".split()
)


@dataclass(frozen=True)
class Value:
    code: str
    kind: str
    constant: int | None = None


class CSharp(TextScript):
    def __init__(self, filename: str):
        super().__init__(filename, ruby=False)
        self.narrow_ints = False
        self.declared_names: set[str] = set()

    def tokens(self, source):
        line = 1
        at = 0
        while at < len(source):
            if source.startswith("//", at):
                while at < len(source) and source[at] not in "\r\n":
                    at += 1
                continue
            if source.startswith("/*", at):
                end = source.find("*/", at + 2)
                if end < 0:
                    self.fail(line, "unclosed block comment")
                line += len(re.findall(r"\r\n|\r|\n", source[at:end]))
                at = end + 2
                continue
            match = TOKENS.match(source, at)
            if not match:
                self.fail(line, f"unsupported C# character {source[at]!r}")
            kind = match.lastgroup
            if kind == "newline":
                line += 1
            elif kind != "space":
                yield Token(match[0], kind, line)
            at = match.end()
        yield Token("", "end of file", line)

    def name(self):
        name = self.take()
        if name.kind != "name" or name.code in RESERVED:
            self.fail(name.line, "expected a C# local variable name")
        return name

    def number(self, token):
        digits = token.code[:-1] if token.kind == "long" else token.code
        if len(digits) > 19:
            self.fail(token.line, "decimal literal outside the supported range")
        number = int(digits)
        kind = "long" if token.kind == "long" else "int"
        # Unsuffixed literals of intermediate range have unsigned C# types.
        if number > INTS[kind][1]:
            self.fail(token.line, "decimal literal outside the signed range; use an L suffix for long")
        return Value(str(number), kind, number)

    def arithmetic(self, code, kind, constant, line):
        if constant is not None:
            if not INTS[kind][0] <= constant <= INTS[kind][1]:
                self.fail(line, "C# compile-time integer overflow")
        elif kind == "int":
            self.narrow_ints = True
            code = f"cs_i32({code})"
        return Value(code, kind, constant)

    def atom(self, scope):
        token = self.take()
        if token.code == "(":
            result = self.expression(scope)
            self.take(")")
            return result
        if token.code in ("+", "-", "!"):
            if token.code == "-" and self.current.code in ("2147483648", "9223372036854775808L", "9223372036854775808l"):
                # These two signed minima are special decimal forms in C#.
                kind = "long" if self.take().kind == "long" else "int"
                minimum = INTS[kind][0]
                return Value(f"({minimum + 1} - 1)", kind, minimum)
            operand = self.atom(scope)
            if token.code == "!" and operand.kind == "bool":
                return Value(f"!({operand.code})", "bool")
            if token.code in ("+", "-") and operand.kind in INTS:
                if token.code == "+":
                    return operand
                constant = -operand.constant if operand.constant is not None else None
                return self.arithmetic(f"-({operand.code})", operand.kind, constant, token.line)
            self.fail(token.line, f"unsupported argument for unary {token.code!r}")
        if token.kind in ("integer", "long"):
            return self.number(token)
        if token.kind == "string" and token.code.startswith('"'):
            return Value(self.literal(token).code, "string")
        if token.code in ("true", "false"):
            return Value(str(int(token.code == "true")), "bool")
        if token.code in scope:
            return Value("cs_" + token.code, scope[token.code])
        self.fail(token.line, f"unsupported C# expression starting with {token.code!r}")

    def expression(self, scope, precedence=1):
        left = self.atom(scope)
        while PRECEDENCE.get(self.current.code, 0) >= precedence:
            op = self.take()
            right = self.expression(scope, PRECEDENCE[op.code] + 1)
            code = f"({left.code} {op.code} {right.code})"
            numeric = left.kind in INTS and right.kind in INTS
            boolean = left.kind == right.kind == "bool"
            if op.code in ("+", "-", "*") and numeric:
                kind = "long" if "long" in (left.kind, right.kind) else "int"
                constant = None
                if left.constant is not None and right.constant is not None:
                    a, b = left.constant, right.constant
                    constant = {"+": a + b, "-": a - b, "*": a * b}[op.code]
                left = self.arithmetic(code, kind, constant, op.line)
            elif (op.code in ("<", "<=", ">", ">=") and numeric or
                  op.code in ("==", "!=") and (numeric or boolean) or
                  op.code in ("&&", "||") and boolean):
                left = Value(code, "bool")
            else:
                self.fail(op.line, f"unsupported operands for {op.code!r}")
        return left

    def block(self, scope):
        lines = []
        while self.current.code not in ("", "}"):
            token = self.current
            if token.code in ("if", "while"):
                self.take()
                condition = self.expression_call(scope, True)
                if condition.kind != "bool":
                    self.fail(token.line, "C# conditions must be boolean")
                self.take("{")
                lines.extend((f"{token.code} ({condition.code}) {{", *self.block(scope.copy())))
                self.take("}")
                if token.code == "if" and self.current.code == "else":
                    self.take("else")
                    self.take("{")
                    lines.extend(("} else {", *self.block(scope.copy())))
                    self.take("}")
                lines.append("}")
                continue
            if token.code in ("System", "Console"):
                if token.code == "System":
                    self.take("System")
                    self.take(".")
                self.take("Console")
                self.take(".")
                method = self.take()
                if method.code not in ("WriteLine", "Write"):
                    self.fail(method.line, "use Console.WriteLine(value) or Console.Write(value)")
                value = self.expression_call(scope, True)
                if value.kind not in (*INTS, "string"):
                    self.fail(method.line, "console output requires an integer or string literal")
                output = "print" if method.code == "WriteLine" else "write"
                lines.append(f"{output}({value.code});")
            elif token.code == "return":
                self.take("return")
                value = self.expression(scope)
                if value.kind != "int":
                    self.fail(token.line, "C# top-level return requires an int exit code")
                lines.append(f"return {value.code};")
            else:
                declare = token.code in INTS
                kind = self.take().code if declare else None
                name = self.name()
                if declare and name.code in self.declared_names or not declare and name.code not in scope:
                    self.fail(name.line, f"invalid declaration or assignment of '{name.code}'")
                kind = kind if declare else scope[name.code]
                self.take("=")
                value = self.expression(scope)
                if value.kind != kind and (value.kind, kind) != ("int", "long"):
                    self.fail(name.line, f"cannot assign {value.kind} to {kind}")
                if declare:
                    self.declared_names.add(name.code)
                scope[name.code] = kind
                lines.append(f"{'let ' if declare else ''}cs_{name.code} = {value.code};")
            self.take(";")
        return lines

    def parse(self, source):
        self.stream = iter(self.tokens(source))
        self.current = next(self.stream)
        if self.current.code == "using":
            self.take("using")
            self.take("System")
            self.take(";")
        lines = self.block({})
        if self.current.code:
            self.fail(self.current.line, f"unexpected {self.current.code!r}")
        if not lines:
            self.fail(self.current.line, "C# needs a top-level statement")
        return lines


def translate(source: str, filename: str) -> str:
    csharp = CSharp(filename)
    if len(source) > 65536:
        csharp.fail(1, "C# source exceeds 65536 characters")
    try:
        body = csharp.parse(source)
    except RecursionError:
        csharp.fail(1, "C# nesting is too deep")
    narrow = ()
    if csharp.narrow_ints:
        narrow = ("fn cs_i32(value) {", "let n = value % 4294967296;",
                  "if (n > 2147483647) {return n - 4294967296;}",
                  "if (n < -2147483648) {return n + 4294967296;}", "return n;", "}")
    return "\n".join((*narrow, "fn main() {", *body, "return 0;", "}", ""))
