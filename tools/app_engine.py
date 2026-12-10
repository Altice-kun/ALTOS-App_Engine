"""ALTOS App Engine: create, build, inspect and export native ELF applications."""
import argparse
import json
from pathlib import Path
import re
import shutil
import stat
import struct
import subprocess
import tempfile
import sys
import tomllib
import zipfile

if __package__:
    from .build_alt_app import MAX_ELF_BYTES, ROOT, build_application, validate_elf
    from .alang_native import NATIVE_SUFFIXES
else:
    from build_alt_app import MAX_ELF_BYTES, ROOT, build_application, validate_elf
    from alang_native import NATIVE_SUFFIXES

APP_FILENAME = "APP.ELF"
APP_ID = re.compile(r"[A-Z][A-Z0-9_]{0,7}\Z")
DOS_RESERVED = re.compile(r"CON|PRN|AUX|NUL|COM[1-9]|LPT[1-9]\Z")
LANGUAGES = {
    "c": "main.c",
    "cpp": "main.cpp",
    "rust": "main.rs",
    "go": "main.go",
    "python": "main.py",
}
TEMPLATES = {
    "c": '''#include <stdio.h>

int main(void) {
    puts("Hello from C on ALTOS");
    return 0;
}
''',
    "cpp": '''#include <stdio.h>

template <typename T> constexpr T double_it(T value) { return value + value; }

int main() {
    static_assert(double_it(21) == 42);
    puts("Hello from C++ on ALTOS");
    return 0;
}
''',
    "rust": '''#![no_std]

fn main() -> i32 {
    altos_app_runtime::write(b"Hello from Rust on ALTOS\\n");
    0
}

altos_app_runtime::main!(main);
''',
    "go": '''package main

func main() {
    println("Hello from Go on ALTOS")
}
''',
    "python": '''print("Hello from MicroPython on ALTOS")
''',
}


PYTHON_BACKEND = ROOT / "ports" / "python" / "build_native.py"


def has_python_backend():
    try:
        text = PYTHON_BACKEND.read_text(encoding="utf-8")
    except (OSError, UnicodeError):
        return False
    return all(f'add_argument("{option}"' in text for option in ("--source", "--elf"))


def available_languages():
    return {key: entry for key, entry in LANGUAGES.items()
            if (key != "go" or (ROOT / "ports" / "go" / "build_app.py").is_file())
            and (key != "python" or has_python_backend())}


def app_id(value):
    if not isinstance(value, str) or not APP_ID.fullmatch(value) or DOS_RESERVED.fullmatch(value):
        raise ValueError("App ID must be 1-8 uppercase ASCII letters/digits/underscore, starting with a letter")
    return value


def project_source(project, name):
    if not isinstance(name, str) or not name or Path(name).is_absolute():
        raise ValueError("Source paths must be relative to the project")
    path = (project / name).resolve()
    if not path.is_relative_to(project) or not path.is_file():
        raise ValueError(f"Source not found inside project: {name}")
    if path.suffix.lower() not in NATIVE_SUFFIXES | {".go", ".py"}:
        raise ValueError(f"Use a supported native source, not {path.suffix}: {name}")
    return path


def read_manifest(project):
    project = Path(project).resolve()
    manifest = (project / "app.toml").resolve()
    if not manifest.is_relative_to(project):
        raise ValueError("app.toml must stay inside the project")
    with manifest.open("rb") as stream:
        values = tomllib.load(stream)["app"]
    ident = app_id(values["id"])
    return project, values, ident


def init_project(project, language, ident):
    project = Path(project)
    ident = app_id(ident)
    entry = available_languages()[language]
    project.mkdir(parents=True, exist_ok=False)
    (project / entry).write_text(TEMPLATES[language], encoding="utf-8", newline="\n")
    (project / "app.toml").write_text(f'[app]\nid = "{ident}"\nentry = "{entry}"\nlinks = []\n',
                                    encoding="utf-8", newline="\n")
    return project


def app_output(project, ident):
    output = project / "dist" / ident / APP_FILENAME
    if not output.resolve().is_relative_to(project) or not output.parent.resolve().is_relative_to(project):
        raise ValueError("Output must stay inside the project")
    return output


def build_project(project):
    project, manifest, ident = read_manifest(project)
    entry = project_source(project, manifest["entry"])
    links = manifest.get("links", [])
    if not isinstance(links, list):
        raise ValueError("links must be a list of project-relative files")
    sources = [project_source(project, name) for name in links]
    if len(set([entry, *sources])) != 1+len(sources):
        raise ValueError("Source files must not be linked twice")
    output = app_output(project, ident)
    language = entry.suffix.lower()
    if any(source.suffix.lower() not in NATIVE_SUFFIXES for source in sources):
        raise ValueError("Only native C, C++ or Rust source may appear in links")
    if language != ".py":
        return build_application(entry, output, links=sources)
    if sources or not has_python_backend():
        raise ValueError("MicroPython requires the offline --source/--elf backend and one entry, with no links")
    validate_python_source(entry)
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix=".python-build-", dir=output.parent) as scratch:
        staged = Path(scratch) / APP_FILENAME
        subprocess.run([sys.executable, "-X", "utf8", str(PYTHON_BACKEND),
                        "--source", str(entry), "--elf", str(staged)], check=True)
        read_elf(staged)
        staged.replace(output)
    return output


def validate_python_source(source):
    with source.open("rb") as stream:
        data = stream.read(8193)
    if not data or len(data) > 8192 or b"\0" in data:
        raise ValueError("MicroPython source must be 1 to 8192 UTF-8 bytes without NUL")
    if not data.decode("utf-8-sig"):
        raise ValueError("MicroPython source must not consist only of a UTF-8 BOM")


SOURCE_PART = re.compile(r"[A-Za-z0-9_][A-Za-z0-9_.-]{0,63}\Z")
SOURCE_HEADERS = {".h", ".hh", ".hpp", ".hxx", ".inc"}
SOURCE_SKIP = {"build", "dist", "target", "__pycache__", "node_modules"}


def require_source_path(project, relative):
    if not isinstance(relative, str):
        raise ValueError("Source path must be text")
    parts = relative.split("/")
    if len(parts) > 6 or any(
        not SOURCE_PART.fullmatch(part) or part.endswith(".")
        or part.lower() in SOURCE_SKIP or DOS_RESERVED.fullmatch(part.split(".")[0].upper())
        for part in parts
    ):
        raise ValueError(f"Unsupported source path: {relative}")
    current = project
    for part in parts:
        current /= part
        info = current.lstat()
        if stat.S_ISLNK(info.st_mode) or getattr(info, "st_file_attributes", 0) & 0x400:
            raise ValueError(f"Symbolic links and junctions are not exported: {relative}")
    if not stat.S_ISREG(info.st_mode):
        raise ValueError(f"Not a regular source file: {relative}")
    return current


def export_source(project, destination):
    """Copy declared sources, headers and a normalized manifest into a new folder."""
    project, values, ident = read_manifest(project)
    require_source_path(project, "app.toml")
    entry = values["entry"]
    links = values.get("links", [])
    if set(values) - {"id", "entry", "links"} or not isinstance(links, list):
        raise ValueError("Source manifest accepts only id, entry, and links")
    for item in [entry, *links]:
        require_source_path(project, item)
        project_source(project, item)
    if len({path.lower() for path in [entry, *links]}) != 1 + len(links):
        raise ValueError("Source files must not be linked twice")
    language = Path(entry).suffix.lower()
    if language in {".go", ".py"} and links:
        raise ValueError("Go/MicroPython use one entry with no links")
    if any(Path(name).suffix.lower() not in NATIVE_SUFFIXES for name in links):
        raise ValueError("Only native C, C++ or Rust source may appear in links")
    if language == ".py":
        if not has_python_backend():
            raise ValueError("This App Engine SDK has no MicroPython source backend")
        validate_python_source(project / entry)
    files = {name: project / name for name in [entry, *links]}
    # Quoted headers may live next to source files or in a separate include tree.
    def headers(folder, depth):
        for item in folder.iterdir():
            if not SOURCE_PART.fullmatch(item.name) or item.name.lower() in SOURCE_SKIP:
                continue
            info = item.lstat()
            if stat.S_ISLNK(info.st_mode) or getattr(info, "st_file_attributes", 0) & 0x400:
                continue
            if stat.S_ISDIR(info.st_mode) and depth < 6:
                headers(item, depth + 1)
            elif stat.S_ISREG(info.st_mode) and item.suffix.lower() in SOURCE_HEADERS:
                name = item.relative_to(project).as_posix()
                require_source_path(project, name)
                files[name] = item
                if len(files) >= 128:
                    raise ValueError("Source folder is limited to 128 files including app.toml")
    if language not in {".go", ".py"}:
        headers(project, 1)
    manifest = (f'[app]\nid = "{ident}"\nentry = {json.dumps(entry)}\n'
                f'links = {json.dumps(links)}\n').encode("ascii")
    if len(files) >= 128 or len({name.lower() for name in files}) != len(files):
        raise ValueError("Too many source files or case-insensitive name collision")
    remaining = 1024 * 1024 - len(manifest)
    destination = Path(destination)
    if destination.resolve() == project:
        raise ValueError("Choose a new folder separate from the original project")
    destination.mkdir(parents=False, exist_ok=False)
    try:
        (destination / "app.toml").write_bytes(manifest)
        for name, source in files.items():
            with source.open("rb") as stream:
                content = stream.read(remaining + 1)
            remaining -= len(content)
            if remaining < 0:
                raise ValueError("Source folder is limited to 1 MiB")
            target = destination / name
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(content)
    except Exception:
        shutil.rmtree(destination)
        raise
    return destination


def read_elf(file):
    if file.suffix.lower() != ".elf":
        raise ValueError("Only raw .ELF is supported; .ALT compatibility was removed")
    with file.open("rb") as stream:
        data = stream.read(MAX_ELF_BYTES + 1)
    validate_elf(data)
    return data


def inspect_elf(file):
    data = read_elf(Path(file))
    return {"format": "ELF", "architecture": "x86_64", "linkage": "static",
            "bytes": len(data), "entry": f"{struct.unpack_from('<Q', data, 24)[0]:#x}"}


def export_project(project, archive):
    project, _, ident = read_manifest(project)
    output = app_output(project, ident)
    archive = Path(archive)
    if archive.suffix.lower() != ".zip" or archive.resolve() == output.resolve():
        raise ValueError("Choose a separate .zip archive")
    image = read_elf(output)
    archive.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix=".elf-export-", dir=archive.parent) as scratch:
        staged = Path(scratch) / "app.zip"
        with zipfile.ZipFile(staged, "w", zipfile.ZIP_DEFLATED) as bundle:
            member = zipfile.ZipInfo(f"{ident}/{APP_FILENAME}")
            member.external_attr = 0o100644 << 16
            bundle.writestr(member, image, compress_type=zipfile.ZIP_DEFLATED)
        staged.replace(archive)
    return archive


def main(argv=None):
    cli = argparse.ArgumentParser(description=__doc__)
    commands = cli.add_subparsers(dest="command", required=True)
    new = commands.add_parser("new")
    new.add_argument("project", type=Path)
    new.add_argument("--language", choices=available_languages(), default="c")
    new.add_argument("--id", required=True)
    build = commands.add_parser("build")
    build.add_argument("project", type=Path)
    inspect = commands.add_parser("inspect")
    inspect.add_argument("file", type=Path)
    export = commands.add_parser("export")
    export.add_argument("project", type=Path)
    export.add_argument("archive", type=Path)
    source_export = commands.add_parser("export-source")
    source_export.add_argument("project", type=Path)
    source_export.add_argument("directory", type=Path)
    commands.add_parser("capabilities")
    args = cli.parse_args(argv)
    try:
        if args.command == "new":
            result = init_project(args.project, args.language, args.id)
        elif args.command == "build":
            result = build_project(args.project)
        elif args.command == "inspect":
            result = inspect_elf(args.file)
        elif args.command == "export":
            result = export_project(args.project, args.archive)
        elif args.command == "export-source":
            result = export_source(args.project, args.directory)
        else:
            result = {"format": "ELF", "file": APP_FILENAME, "languages": list(available_languages())}
        print(json.dumps(result) if isinstance(result, dict) else result)
        return 0
    except (OSError, ValueError, KeyError, TypeError, subprocess.CalledProcessError) as exc:
        cli.exit(1, f"ALTOS App Engine: {exc}\n")


if __name__ == "__main__":
    raise SystemExit(main())
