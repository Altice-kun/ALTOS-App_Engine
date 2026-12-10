"""Build trusted source folders for System Apps without running project scripts."""
from pathlib import Path
import os
import re
import shutil
import stat
import subprocess
import sys
import tempfile
import tomllib

ROOT = Path(__file__).resolve().parents[1]
SOURCES = {".c", ".cc", ".cpp", ".cxx", ".rs", ".go", ".py"}
DEPS = SOURCES | {".h", ".hh", ".hpp", ".hxx", ".inc"}
LEAF = re.compile(r"[A-Za-z0-9_][A-Za-z0-9_.-]{0,63}\Z")
MAX_FILES = 128
MAX_BYTES = 1024 * 1024
EXCLUDED = {"build", "dist", "target", "node_modules", "__pycache__", "venv"}
INCLUDE = re.compile(r'^\s*#\s*(include|include_next|embed|import)\b\s*(.*)$')
HEADER = re.compile(r'(?:<([A-Za-z0-9_./-]+)>|"([A-Za-z0-9_./-]+)")\s*$')


def _plain(path):
    try:
        entry = path.lstat()
    except OSError:
        return False
    return not stat.S_ISLNK(entry.st_mode) and not getattr(entry, "st_file_attributes", 0) & 0x400


def _bytes(path, limit):
    if not _plain(path) or not path.is_file():
        raise ValueError(f"Not a regular source file: {path.name}")
    with path.open("rb") as stream:
        data = stream.read(limit+1)
    if len(data) > limit:
        raise ValueError("Source folder size limit reached")
    return data


def _relative(path):
    if not isinstance(path,str) or any(not LEAF.fullmatch(p) or p in {".",".."} for p in path.split("/")):
        raise ValueError("Entry and links must be project-relative paths using /")
    return path


def _desc(root, level=0):
    if level > 6:
        raise ValueError("Source folder nesting limit reached")
    with os.scandir(root) as iterator:
        children = []
        for entry in iterator:
            children.append(Path(entry.path))
            if len(children) > 256:
                raise ValueError("Too many entries in a source directory")
    for path in sorted(children, key=lambda item:item.name.casefold()):
        if not LEAF.fullmatch(path.name) or path.name.lower() in EXCLUDED or not _plain(path):
            continue
        if path.is_dir():
            yield from _desc(path,level+1)
        elif path.suffix.lower() in DEPS and path.is_file():
            yield path


def describe(folder, expected_id):
    manifest = folder / "app.toml"
    if manifest.exists() or manifest.is_symlink():
        parsed = tomllib.loads(_bytes(manifest,8192).decode("utf-8-sig"))
        app = parsed.get("app")
        if not isinstance(app,dict) or set(app)-{"id","entry","links"}:
            raise ValueError("app.toml accepts [app] id, entry, and links only")
        if app.get("id") != expected_id:
            raise ValueError(f"app.toml id must match the folder ID {expected_id}")
        links = app.get("links",[])
        if not isinstance(links,list) or len(links)>32:
            raise ValueError("links must be a list of no more than 32 source paths")
        return _relative(app.get("entry")),tuple(map(_relative,links))
    roots = [folder]
    if _plain(folder/"src") and (folder/"src").is_dir():
        roots.append(folder/"src")
    matches = [p.relative_to(folder).as_posix() for root in roots for p in root.iterdir()
               if p.stem.lower()=="main" and p.suffix.lower() in SOURCES and _plain(p) and p.is_file()]
    if not matches:
        return None
    if len(matches)!=1:
        raise ValueError("Multiple main sources: declare entry and links in app.toml")
    return _relative(matches[0]),()


def _check_local_directives(path, data):
    suffix = path.suffix.lower()
    if suffix not in DEPS-{".py",".go"}:
        return
    text = data.decode("utf-8-sig")
    if suffix == ".rs":
        # No Cargo, proc macros or arbitrary file reads in the drop-in profile.
        if re.search(r"\b(?:include|include_str|include_bytes|global_asm|asm|env|option_env)\b|#\s*\[\s*path\b", text):
            raise ValueError(f"{path.name}: external file/assembly directives not allowed")
        return
    text=re.sub(r"(?m)^[ \t]*#[ \t]*pragma[ \t]+once[ \t]*$", "", text)
    if re.search(r"\b(?:__asm__|__asm|asm|_Pragma|__pragma|__has_include_next)\b|%:|\?\?=|#\s*(?:pragma|line)\b",text):
        raise ValueError(f"{path.name}: assembly/pragma/alternate preprocessor directives not allowed")
    text=re.sub(r"\\\r?\n","",text)
    text=re.sub(r"/\*.*?\*/|//[^\n]*", " ",text, flags=re.S)
    for line in text.splitlines():
        directive = INCLUDE.match(line)
        if directive:
            header = HEADER.fullmatch(directive[2])
            name = (header[1] or header[2]) if header else ""
            if directive[1]!="include" or not name or any(p in {".","..",""} for p in name.split("/")):
                raise ValueError(f"{path.name}: use an SDK or project-relative header")


def _env():
    env = os.environ.copy()
    for name in ("CPATH","C_INCLUDE_PATH","CPLUS_INCLUDE_PATH","OBJC_INCLUDE_PATH","INCLUDE",
                 "LIB","LIBPATH","SDKROOT","CL","_CL_","PYTHONPATH","PYTHONHOME","RUSTFLAGS","RUSTC_WRAPPER","RUSTC_WORKSPACE_WRAPPER"):
        env.pop(name,None)
    env.update({"CARGO_NET_OFFLINE":"true","GOPROXY":"off","GOTOOLCHAIN":"local",
                "GOSUMDB":"off","CGO_ENABLED":"0","GOENV":"off","GOWORK":"off"})
    return env


def build_folder(folder, entry, links):
    # This is fixed toolchain invocation for user-trusted sources, not a host sandbox.
    with tempfile.TemporaryDirectory(prefix="altos-source-") as tmp:
        stage = Path(tmp)
        size = 0
        seen = set()
        for path in _desc(folder):
            relative = path.relative_to(folder).as_posix()
            if len(seen)>=MAX_FILES or relative.casefold() in seen:
                raise ValueError("Too many or duplicate source files")
            seen.add(relative.casefold())
            data = _bytes(path,MAX_BYTES-size)
            size += len(data)
            _check_local_directives(path,data)
            dest = stage / relative
            dest.parent.mkdir(parents=True, exist_ok=True)
            dest.write_bytes(data)
        paths=(entry,*links)
        if len(set(paths))!=len(paths) or any(Path(p).suffix.lower() not in SOURCES or not (stage/p).is_file() for p in paths):
            raise ValueError("Entry and links must be distinct source files within the app folder")
        output = stage / "APP.ELF"
        build_tool = ROOT / "tools/build_alt_app.py"
        runner = ("import runpy,sys; from pathlib import Path; "
                  "script=sys.argv.pop(1); sys.path.insert(0,str(Path(script).parent)); "
                  "runpy.run_path(script,run_name='__main__')")
        python = [sys.executable,"-I","-X","utf8","-c",runner]
        if Path(entry).suffix.lower()==".py":
            if links:
                raise ValueError("Python source apps currently accept a single file")
            vm = ROOT / "ports/python/build_native.py"
            command = [*python,str(vm),"--source",str(stage/entry),"--elf",str(output)]
        else:
            command=[*python,str(build_tool),str(stage/entry),str(output)]
            for link in links:
                command.extend(("--link",str(stage/link)))
        result=subprocess.run(command,cwd=stage,env=_env(),capture_output=True,encoding="utf-8",errors="replace",timeout=240)
        if result.returncode:
            lines = (result.stderr or result.stdout).strip().splitlines()
            diagnostics = [l.strip() for l in lines if l.strip() and not l.lstrip().startswith("Traceback")]
            raise ValueError("build failed: "+(" | ".join(diagnostics[:3])[-500:] if diagnostics else str(result.returncode)))
        return _bytes(output,512*1024)

