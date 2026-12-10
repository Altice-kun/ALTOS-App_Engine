"""Build raw freestanding ALTOS static x86-64 ELF applications."""
import argparse
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

if __package__:
    from .alang import compile_source
    from .alang_csharp import translate as translate_csharp
    from .alang_native import NATIVE_SUFFIXES, compile_object, link_objects
    from .alang_scripts import translate as translate_script
else:
    from alang import compile_source
    from alang_csharp import translate as translate_csharp
    from alang_native import NATIVE_SUFFIXES, compile_object, link_objects
    from alang_scripts import translate as translate_script

ROOT = Path(__file__).resolve().parents[1]
SCRIPT_SUFFIXES = {".py", ".rb", ".js"}
SOURCE_SUFFIXES = NATIVE_SUFFIXES | SCRIPT_SUFFIXES | {".alang", ".cs", ".go"}
MAX_ELF_BYTES = 512 * 1024


def compile_input(source, output, *, entry):
    suffix = source.suffix.lower()
    if suffix in NATIVE_SUFFIXES:
        compile_object(source, output)
        return
    if suffix != ".alang" and (not entry or suffix not in SCRIPT_SUFFIXES | {".cs"}):
        raise ValueError(f"{source}: unsupported {'entry' if entry else 'linked'} source type {suffix!r}")

    text = source.read_text(encoding="utf-8-sig")
    if suffix in SCRIPT_SUFFIXES:
        text = translate_script(text, suffix, str(source))
    elif suffix == ".cs":
        text = translate_csharp(text, str(source))
    generated = output.with_suffix(".c")
    generated.write_text(compile_source(text, str(source), entry=entry), encoding="ascii")
    compile_object(generated, output)


def validate_elf(elf):
    """Reject files that the normal ALTOS user loader cannot map."""
    if not 64 <= len(elf) <= MAX_ELF_BYTES or elf[:7] != b"\x7fELF\x02\x01\x01":
        raise ValueError("Expected a bounded little-endian ELF64 application")
    kind, architecture, version = struct.unpack_from("<HHI", elf, 16)
    if (kind, architecture, version) != (2, 62, 1):
        raise ValueError("Applications require a static x86-64 ELF executable")
    entry, headers = struct.unpack_from("<QQ", elf, 24)
    header_size, row_size, count = struct.unpack_from("<HHH", elf, 52)
    if (header_size, row_size) != (64, 56) or not 1 <= count <= 16 or not 64 <= headers <= len(elf)-count*56:
        raise ValueError("Invalid ELF program header table")
    mapped = set()
    executable_entry = False
    user_start = 0x8000000000
    user_guard = user_start + 0x40000000 - 9*4096
    for index in range(count):
        kind, flags, offset, address, _, files, mem, align = struct.unpack_from(
            "<IIQQQQQQ", elf, headers + index*56)
        if kind in (2, 3):
            raise ValueError("ALTOS does not support a dynamic ELF interpreter")
        if kind != 1 or not mem:
            continue
        if (files > mem or offset > len(elf) or files > len(elf)-offset or
                address < user_start or address >= user_guard or mem > user_guard-address or
                flags & ~7 or not flags & 4 or flags & 3 == 3 or
                (align > 1 and (align & (align-1) or (address-offset) & (align-1)))):
            raise ValueError("Invalid ALTOS ELF segment range, alignment or permissions")
        first, last = address // 4096, (address+mem-1) // 4096
        if last-first+1 + len(mapped) > 120:
            raise ValueError("ALTOS ELF exceeds the app memory page limit")
        for page in range(first, last+1):
            if page in mapped:
                raise ValueError("ELF segments overlap on a memory page")
            mapped.add(page)
        if flags & 1 and address <= entry < address+mem:
            executable_entry = True
    if not executable_entry:
        raise ValueError("ELF entry is outside executable segments")


def build_application(source, output, title=None, links=(), *, elf_output=False):
    """Atomically build a raw ELF. ALT wrapper output is unsupported."""
    source, output = Path(source), Path(output)
    if source.suffix.lower() == ".alt" or output.suffix.lower() == ".alt":
        raise ValueError(".ALT compatibility has been removed; rebuild from source to .ELF")
    if not (output.suffix.lower() == ".elf" or elf_output):
        raise ValueError("Specify an .ELF output")
    if title is not None:
        raise ValueError("Raw ELF has no package title; name the application folder instead")
    inputs = [source, *map(Path, links)]
    if any(path.suffix.lower() == ".alt" for path in inputs):
        raise ValueError(".ALT inputs cannot be linked")
    if output.resolve() in {path.resolve() for path in inputs}:
        raise ValueError("Output must differ from all input files")
    suffix = source.suffix.lower()
    if suffix not in SOURCE_SUFFIXES and suffix != ".elf":
        raise ValueError(f"{source}: unsupported source type {suffix!r}")
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix=".elf-build-", dir=output.parent) as directory:
        work = Path(directory)
        elf = source
        if suffix == ".go":
            if len(inputs) > 1:
                raise ValueError("The Go backend takes one package-main source and does not support --link")
            backend = ROOT / "ports" / "go" / "build_app.py"
            if not backend.is_file():
                raise FileNotFoundError("The ALTOS Go backend is not installed in this SDK")
            elf = work / "application.elf"
            subprocess.run([sys.executable, str(backend), str(source.resolve()), str(elf.resolve())], check=True)
        elif suffix in SOURCE_SUFFIXES:
            objects = []
            for index, path in enumerate(inputs):
                obj = work / f"module_{index}.o"
                compile_input(path, obj, entry=index == 0)
                objects.append(obj)
            elf = work / "application.elf"
            link_objects(objects, elf)
        elif len(inputs) > 1:
            raise ValueError("--link is available only when building from source")
        with elf.open("rb") as file:
            image = file.read(MAX_ELF_BYTES + 1)
        validate_elf(image)
        staged = work / "application.out"
        staged.write_bytes(image)
        staged.replace(output)
    return output


def build(output_dir):
    """Build the stock safe-mode application without a wrapper."""
    output = Path(output_dir)
    result = build_application(ROOT / "programs" / "hello/hello.c", output / "HELLO.ELF")
    image = result.read_bytes()
    lines = ["/* Generated by tools/build_alt_app.py. */", "static const uint8_t builtin_elf[] = {"]
    for at in range(0, len(image), 16):
        lines.append("    " + ",".join(f"0x{byte:02x}" for byte in image[at:at + 16]) + ",")
    lines.extend(("};", ""))
    (output / "hello_elf.generated.h").write_text("\n".join(lines), encoding="ascii")
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path, help="an ALTOS native source or .ELF")
    parser.add_argument("output", type=Path, help="raw .ELF executable (never an .ALT wrapper)")
    parser.add_argument("--elf", action="store_true", help=argparse.SUPPRESS)
    parser.add_argument("--link", type=Path, action="append", default=[],
                        help="include another native source module; repeat as needed")
    args = parser.parse_args()
    try:
        print(build_application(args.source, args.output, links=args.link, elf_output=args.elf))
    except (OSError, ValueError, subprocess.CalledProcessError) as exc:
        parser.exit(1, f"ALTOS build: {exc}\n")
