"""ALTOS App Engine project scaffolding, packaging and inspection."""
from pathlib import Path
import argparse
import re
import shutil
import struct
import subprocess
import sys
import tomllib

if __package__:
    from .build_alt_app import MAX_ELF_BYTES, build_application, validate_elf
else:
    from build_alt_app import MAX_ELF_BYTES, build_application, validate_elf

ROOT = Path(__file__).resolve().parents[1]
LANGUAGES = {"game3d": ("game3d.c", []), "game": ("game.c", []), "alang": ("mixed.alang", ["times_two.c"]), "c": ("hello.c", []),
             "cpp": ("hello.cpp", ["twice.alang"]), "rust": ("hello.rs", ["twice.alang"]),
             "csharp": ("hello.cs", []), "python": ("hello.py", []),
             "ruby": ("hello.rb", []), "javascript": ("hello.js", [])}
APP_ID = re.compile(r"[A-Z][A-Z0-9_]{0,7}\Z")


def identifier(value):
    if not isinstance(value, str) or not APP_ID.fullmatch(value):
        raise ValueError("id must be 1-8 uppercase ASCII letters/digits/underscore, starting with a letter")
    return value


def source_path(project, name):
    if not isinstance(name, str) or not name or Path(name).is_absolute():
        raise ValueError("source path must be relative to the project")
    path = (project / name).resolve()
    if not path.is_relative_to(project.resolve()) or not path.is_file():
        raise ValueError(f"Source not found inside project: {name}")
    return path


def init_project(project, language, app_id):
    app_id = identifier(app_id)
    if project.exists():
        raise FileExistsError(f"Project already exists: {project}")
    entry, links = LANGUAGES[language]
    project.mkdir(parents=True)
    examples = ROOT / "programs/alang/examples"
    for name in [entry, *links]:
        shutil.copyfile(examples / name, project / name)
    link_config = ", ".join(f'"{name}"' for name in links)
    (project / "app.toml").write_text(
        f'[app]\nid = "{app_id}"\ntitle = "{app_id}"\nentry = "{entry}"\nlinks = [{link_config}]\n',
        encoding="utf-8")
    return project


def build_project(project):
    project = project.resolve()
    with (project / "app.toml").open("rb") as config:
        app = tomllib.load(config)["app"]
    app_id = identifier(app["id"])
    title = app["title"]
    if not isinstance(title, str):
        raise ValueError("title must be a string")
    entry = source_path(project, app["entry"])
    links = app.get("links", [])
    if not isinstance(links, list):
        raise ValueError("links must be a list of relative source paths")
    linked = [source_path(project, name) for name in links]
    install = project / "dist" / app_id
    # Refuse symlink/junction escapes before writing into the install tree.
    if not install.resolve().is_relative_to(project):
        raise ValueError("dist must remain inside project")
    install.mkdir(parents=True, exist_ok=True)
    output = install / "APP.ALT"
    build_application(entry, output, title, linked)
    return output


def inspect_package(path):
    with path.open("rb") as file:
        data = file.read(MAX_ELF_BYTES + 49)
    if len(data) > MAX_ELF_BYTES + 48:
        raise ValueError("Application exceeds the ALTOS size limit")
    if data.startswith(b"\x7fELF"):
        validate_elf(data)
        return {"format": "ELF", "bytes": len(data)}
    if len(data) < 48:
        raise ValueError("Package is shorter than the ALT header")
    magic, version, flags, size, raw_title = struct.unpack_from("<8sHHI32s", data)
    title, sep, padding = raw_title.partition(b"\0")
    if (magic != b"ALTOSAPP" or version != 1 or flags or size != len(data)-48
            or not title or not sep or any(padding) or any(c < 32 or c > 126 for c in title)):
        raise ValueError("Invalid ALT package header")
    validate_elf(data[48:])
    return {"format": "ALT", "title": title.decode("ascii"), "elf_bytes": size}


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    new = commands.add_parser("new")
    new.add_argument("project", type=Path)
    new.add_argument("--language", choices=LANGUAGES, default="c")
    new.add_argument("--id", required=True)
    build = commands.add_parser("build")
    build.add_argument("project", type=Path)
    inspect = commands.add_parser("inspect")
    inspect.add_argument("file", type=Path)
    args = parser.parse_args(argv)
    try:
        if args.command == "new":
            result = init_project(args.project, args.language, args.id)
        elif args.command == "build":
            result = build_project(args.project)
        else:
            result = inspect_package(args.file)
        print(result)
        return 0
    except (OSError, ValueError, KeyError, TypeError, subprocess.CalledProcessError) as exc:
        parser.exit(1, f"ALTOS-App Engine: {exc}\n")


if __name__ == "__main__":
    sys.exit(main())
