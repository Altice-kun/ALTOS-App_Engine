"""Compile the ALTOS Alang language to freestanding C."""

import json
import re


TOKEN = re.compile(
    r'(?P<skip>\s+|//[^\n]*|/\*[\s\S]*?\*/)|'
    r'(?P<string>"(?:\\[^\r\n]|[^"\\\x00-\x1f])*")|'
    r'(?P<name>[a-zA-Z_][a-zA-Z_0-9]*)|(?P<number>0|[1-9][0-9]*)|'
    r'(?P<op>==|!=|<=|>=|&&|\|\||[{}();,=<>+*/%!-])'
)
NAME = re.compile(r'[a-zA-Z_][a-zA-Z_0-9]*\Z')
KEYWORDS = set('fn export extern let if else while return true false print write sleep wait'.split())
OPERATORS = {
    '||': 1, '&&': 2, '==': 3, '!=': 3, '<': 4, '>': 4, '<=': 4, '>=': 4,
    '+': 5, '-': 5, '*': 6, '/': 6, '%': 6,
}
MAX_INTEGER = (1 << 63) - 1


class Compiler:
    def __init__(self, source, filename):
        self.source = source
        self.filename = filename
        self.tokens = []
        self.index = 0
        self.scopes = []
        self.functions = {}
        self.calls = []
        self.helpers = set()
        offset = 0
        while offset < len(source):
            match = TOKEN.match(source, offset)
            if match is None or (source.startswith('/*', offset) and match.lastgroup != 'skip'):
                self.error('invalid token or unfinished string/comment', offset)
            if match.lastgroup != 'skip':
                self.tokens.append((match[0], offset))
            offset = match.end()
        self.tokens.append(('', len(source)))

    def error(self, message, offset=None):
        if offset is None:
            offset = self.tokens[self.index][1]
        line = self.source.count('\n', 0, offset) + 1
        column = offset - self.source.rfind('\n', 0, offset)
        raise ValueError(f'{self.filename}:{line}:{column}: {message}')

    def peek(self):
        return self.tokens[self.index][0]

    def take(self):
        value = self.peek()
        if not value:
            self.error('unexpected end of source')
        self.index += 1
        return value

    def match(self, value):
        if self.peek() != value:
            return False
        self.index += 1
        return True

    def need(self, value):
        if not self.match(value):
            self.error(f'expected {value!r}')

    def name(self):
        value = self.peek()
        if not NAME.fullmatch(value) or value in KEYWORDS:
            self.error('expected an identifier')
        return self.take()

    def items(self, parse):
        values = []
        if not self.match(')'):
            while True:
                values.append(parse())
                if self.match(')'):
                    break
                self.need(',')
        return values

    def local(self, name, offset):
        if not any(name in scope for scope in reversed(self.scopes)):
            self.error(f'undeclared variable {name!r}', offset)
        return 'v_' + name

    def scalar(self):
        value, offset = self.tokens[self.index]
        if self.match('('):
            expression = self.expression()
            self.need(')')
            return expression
        if self.match('-'):
            if self.peek() == str(MAX_INTEGER + 1):
                self.take()
                return 'INT64_MIN'
            return f'(-{self.scalar()})'
        if value in ('+', '!'):
            self.take()
            return f'({value}{self.scalar()})'
        if value in ('true', 'false'):
            self.take()
            return 'INT64_C(1)' if value == 'true' else 'INT64_C(0)'
        if value and value[0].isdigit():
            self.take()
            if len(value) > 19 or int(value) > MAX_INTEGER:
                self.error('integer literal outside the signed 64-bit range', offset)
            return f'INT64_C({value})'
        name = self.name()
        if self.match('('):
            arguments = self.items(self.expression)
            self.calls.append((name, len(arguments), offset))
            return f'f_{name}({", ".join(arguments)})'
        return self.local(name, offset)

    def expression(self, level=1):
        result = self.scalar()
        while OPERATORS.get(self.peek(), 0) >= level:
            op = self.take()
            right = self.expression(OPERATORS[op] + 1)
            if op in ('/', '%'):
                helper = 'alang_divide' if op == '/' else 'alang_remainder'
                self.helpers.add(helper)
                result = f'{helper}({result}, {right})'
            else:
                result = f'({result} {op} {right})'
        return result

    def print_value(self, newline):
        value, offset = self.tokens[self.index]
        if not value.startswith('"'):
            self.helpers.add('alang_print_integer')
            return f'alang_print_integer({self.expression()}, {int(newline)});'
        self.take()
        try:
            decoded = json.loads(value)
            data = decoded.encode('utf-8')
        except (ValueError, UnicodeError):
            self.error('invalid string escape or encoding', offset)
        if b'\0' in data:
            self.error('NUL is not allowed in output', offset)
        if newline:
            data += b'\n'
        quoted = '"' + ''.join(f'\\{b:03o}' for b in data) + '"'
        return f'(void)altos_app_write({quoted}, {len(data)});'

    def statement(self):
        value, offset = self.tokens[self.index]
        if self.match('let'):
            name = self.name()
            if any(name in scope for scope in self.scopes):
                self.error(f'duplicate variable {name!r}', offset)
            self.need('=')
            expression = self.expression()
            self.need(';')
            self.scopes[-1].add(name)
            return f'int64_t v_{name} = {expression};'
        if value in ('if', 'while'):
            self.take()
            self.need('(')
            condition = self.expression()
            self.need(')')
            statement = f'{value} ({condition} != 0) {self.block()}'
            if value == 'if' and self.match('else'):
                statement += ' else ' + (self.statement() if self.peek() == 'if' else self.block())
            return statement
        if self.match('return'):
            result = f'return {self.expression()};'
        elif value in ('print', 'write', 'sleep', 'wait'):
            self.take()
            self.need('(')
            if value in ('print', 'write'):
                result = self.print_value(value == 'print')
            else:
                result = f'(void)altos_app_wait({self.expression()});'
            self.need(')')
        elif NAME.fullmatch(value) and self.tokens[self.index + 1][0] == '=':
            self.take()
            self.need('=')
            result = f'{self.local(value, offset)} = {self.expression()};'
        else:
            result = f'(void)({self.expression()});'
        self.need(';')
        return result

    def block(self, parameters=(), fallthrough=False):
        self.need('{')
        self.scopes.append(set(parameters))
        statements = []
        while not self.match('}'):
            statements.append(self.statement())
        self.scopes.pop()
        if fallthrough:
            statements.append('return 0;')
        return '{\n' + '\n'.join(statements) + '\n}'

    def module(self, entry):
        declarations, definitions = [], []
        while self.peek():
            offset = self.tokens[self.index][1]
            external = self.match('extern')
            exported = not external and self.match('export')
            self.need('fn')
            name = self.name()
            if name in self.functions or (name == 'main' and (external or exported)):
                self.error(f'invalid or duplicate function {name!r}', offset)
            if (external or exported) and (name.startswith('_') or name.startswith('altos_app_')):
                self.error(f'reserved native symbol {name!r}', offset)
            self.need('(')
            parameters = self.items(self.name)
            if len(set(parameters)) != len(parameters):
                self.error('duplicate parameter name', offset)
            self.functions[name] = len(parameters)
            signature = f'int64_t f_{name}(' + (', '.join('int64_t v_' + n for n in parameters) or 'void') + ')'
            if external or exported:
                declarations.append(f'{signature} __asm__("{name}");')
            else:
                signature = 'static ' + signature
                declarations.append(signature + ';')
            if external:
                self.need(';')
            else:
                definitions.append(signature + ' ' + self.block(parameters, fallthrough=True))
        for name, arity, offset in self.calls:
            if name not in self.functions:
                self.error(f'unknown function {name!r}', offset)
            if self.functions[name] != arity:
                self.error(f'{name!r} expects {self.functions[name]} arguments', offset)
        if entry:
            if self.functions.get('main') != 0:
                self.error('an app requires fn main() with no parameters', 0)
            definitions.append('ALTOS_APP_MAIN { return (int32_t)f_main(); }')
        elif 'main' in self.functions:
            self.error('a linked .alang file cannot define fn main()', 0)
        runtime = [code for name, code in RUNTIME.items() if name in self.helpers]
        return '\n'.join(['#include "altos_app_runtime.h"', *runtime, *declarations, *definitions, ''])


RUNTIME = {
    'alang_print_integer': '''static void alang_print_integer(int64_t value, int newline) {
    char buffer[22];
    unsigned at = sizeof(buffer);
    uint64_t magnitude = value < 0 ? 0 - (uint64_t)value : (uint64_t)value;
    if (newline) buffer[--at] = '\\n';
    do {
        buffer[--at] = (char)('0' + magnitude % 10);
        magnitude /= 10;
    } while (magnitude);
    if (value < 0) buffer[--at] = '-';
    (void)altos_app_write(buffer + at, sizeof(buffer) - at);
}''',
    'alang_divide': '''static int64_t alang_divide(int64_t left, int64_t right) {
    if (!right) altos_app_exit(126);
    if (left == INT64_MIN && right == -1) return INT64_MIN;
    return left / right;
}''',
    'alang_remainder': '''static int64_t alang_remainder(int64_t left, int64_t right) {
    if (!right) altos_app_exit(126);
    if (left == INT64_MIN && right == -1) return 0;
    return left % right;
}''',
}


def compile_source(source, filename='<alang>', *, entry=True):
    if len(source.encode('utf-8')) > 128 * 1024:
        raise ValueError(f'{filename}: source exceeds 128 KiB')
    try:
        return Compiler(source, filename).module(entry)
    except RecursionError as exc:
        raise ValueError(f'{filename}: source nesting is too deep') from exc
