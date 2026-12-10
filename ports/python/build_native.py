"""Build the pinned MIT-licensed MicroPython interpreter as native ALTOS ELF."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import io
import inspect
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
import urllib.request

ROOT = Path(__file__).resolve().parents[2]
PORT = ROOT / "programs" / "python"
COMMIT = "a77da3806bd4569921e615c2fffb0b76656921bd"
SHA256 = "408a9733a1b3f410839b3fef9dd72d05f81c29d6a774ba49db5ca45b219e5497"
TAG = "v1.26.1"
CACHE = ROOT / "build" / "downloads" / f"micropython-{COMMIT}.tar.gz"
URL = f"https://codeload.github.com/micropython/micropython/tar.gz/{COMMIT}"

def find_tool(name):
    local = ROOT / "build" / "downloads" / "llvm-mingw-20261202-ucrt-x86_64" / "bin"
    for path in [shutil.which(name), shutil.which(name+".exe"), str(local/(name+".exe"))]:
        if path and Path(path).is_file():
            return path
    raise SystemExit(f"{name} not found. Install LLVM or use ALTOS's portable build tools.")

def read_verified_archive(*, allow_download):
    if CACHE.exists():
        archive = CACHE.read_bytes()
    else:
        if not allow_download:
            raise SystemExit("Pinned MicroPython cache missing. Run python ports/python/build_native.py once to prepare it.")
        with urllib.request.urlopen(URL, timeout=45) as remote:
            archive = remote.read(16_000_001)
        if len(archive)>16_000_000 or hashlib.sha256(archive).hexdigest()!=SHA256:
            raise SystemExit("Unexpected MicroPython archive size or SHA-256")
        CACHE.parent.mkdir(parents=True,exist_ok=True)
        CACHE.write_bytes(archive)
    if hashlib.sha256(archive).hexdigest()!=SHA256:
        raise SystemExit("MicroPython archive SHA-256 mismatch")
    return archive

def acquire(work, archive):
    source=work/"upstream"
    with tarfile.open(fileobj=io.BytesIO(archive),mode="r:gz") as tar:
        for member in tar:
            if not member.isfile() or "/" not in member.name:
                continue
            prefix,rel=member.name.split("/",1)
            if prefix!="micropython-"+COMMIT:
                raise SystemExit("Unexpected MicroPython archive root")
            if not (rel.startswith("py/") or rel in (
                "LICENSE","extmod/modplatform.h"
            )):
                continue
            path=source.joinpath(*rel.split("/"))
            if not path.resolve().is_relative_to(source.resolve()):
                raise SystemExit("Unexpected MicroPython archive path")
            content=tar.extractfile(member).read()
            if not path.is_file() or path.read_bytes()!=content:
                path.parent.mkdir(parents=True,exist_ok=True)
                path.write_bytes(content)
    return source

def run(args, output=None, *, source=None, env=None):
    if output is None:
        return subprocess.run(args,check=True,input=source,env=env)
    output.write_bytes(subprocess.run(args,check=True,stdout=subprocess.PIPE,
                                      input=source,env=env).stdout)

def compile_flags(work,source):
    flags=["-target","x86_64-unknown-none-elf","-std=gnu11","-Os","-DNDEBUG",
           "-ffreestanding","-fno-builtin","-fno-pic","-fno-stack-protector",
           "-mno-red-zone","-mgeneral-regs-only","-mcmodel=large",
           "-ffunction-sections","-fdata-sections",
           "-I",str(PORT/"libc"),"-I",str(PORT),"-I",str(source),"-I",str(work)]
    return flags

def build_runtime(work,archive,clang,ar):
    gen=work/"genhdr"
    gen.mkdir(parents=True,exist_ok=True)
    source=acquire(work,archive)
    flags=compile_flags(work,source)
    py=source/"py"
    spec=(py/"py.mk").read_text(encoding="utf-8")
    match=re.search(r"^PY_CORE_O_BASENAME = \$\(addprefix py/,(.*?)\)", spec, re.M|re.S)
    if not match:
        raise SystemExit("MicroPython py core manifest not found")
    files=[py/(item+".c") for item in re.findall(r"([\w]+)\.o",match[1])]
    files.extend([PORT/"main.c",PORT/"compat.c"])
    env={**os.environ,"MICROPY_GIT_TAG":TAG,"MICROPY_GIT_HASH":COMMIT[:12],"SOURCE_DATE_EPOCH":"0"}
    run([sys.executable,str(py/"makeversionhdr.py"),str(gen/"mpversion.h")],env=env)
    # Reuse upstream scanners and generators. NO_QSTR is the upstream
    # preprocessing mode that leaves registration and interned names visible.
    preprocess=gen/"all.i"
    discovery=[str(item) for item in files if not item.stem.startswith("nlr")]
    run([sys.executable,str(py/"makeqstrdefs.py"),"pp",clang,"-E","output",str(preprocess),
         "cflags",*flags,"-DNO_QSTR","sources",*discovery])
    for mode in ("qstr","module","root_pointer"):
        parts=gen/mode
        parts.mkdir(exist_ok=True)
        for prior in parts.glob("*."+mode):
            prior.unlink()
        run([sys.executable,str(py/"makeqstrdefs.py"),"split",mode,str(preprocess),str(parts),"_"])
        run([sys.executable,str(py/"makeqstrdefs.py"),"cat",mode,"_",str(parts),str(gen/(mode+".collected"))])
    # Quote Q() before the C preprocessor and unquote afterwards (py/py.mk).
    qstr=(py/"qstrdefs.h").read_bytes()+b"\n"+(gen/"qstr.collected").read_bytes()
    qstr=re.sub(rb"^Q\(.*\)",lambda m:b'"'+m[0]+b'"',qstr,flags=re.M)
    preprocessed=gen/"qstr.definitions.i"
    run([clang,*flags,"-E","-x","c","-"],preprocessed,source=qstr)
    preprocessed.write_bytes(re.sub(rb'^"(Q\(.*\))"',rb'\1',preprocessed.read_bytes(),flags=re.M))
    run([sys.executable,str(py/"makeqstrdata.py"),str(preprocessed)],gen/"qstrdefs.generated.h")
    for name,input_name,out in (
        ("makemoduledefs.py","module.collected","moduledefs.h"),
        ("make_root_pointers.py","root_pointer.collected","root_pointers.h"),
    ):
        run([sys.executable,str(py/name),str(gen/input_name)],gen/out)

    objects=work/"objects"
    objects.mkdir(exist_ok=True)
    def compile_file(item):
        idx,path=item
        output=objects/f"{idx}-{path.stem}.o"
        run([clang,*flags,"-c",str(path),"-o",str(output)])
        return str(output)
    with ThreadPoolExecutor(max_workers=6) as pool:
        objs=list(pool.map(compile_file,enumerate(files)))
    compiled=work/"runtime.a"
    run([ar,"rcs",str(compiled),*objs])
    return compiled,(source/"LICENSE").read_bytes()

def cached_runtime(output,archive,clang,ar):
    revision=hashlib.sha256()
    revision.update(SHA256.encode("ascii"))
    for part in (acquire,compile_flags,build_runtime):
        revision.update(inspect.getsource(part).encode("ascii"))
    revision.update(subprocess.check_output([clang,"--version"]))
    for source in sorted(PORT.rglob("*")):
        if source.is_file() and source.suffix in (".c",".h"):
            revision.update(source.relative_to(PORT).as_posix().encode("utf-8"))
            revision.update(source.read_bytes())
    for name in ("include/altos_app_runtime.h","include/altos_user_abi.h",
                 "programs/native/syscall.h"):
        revision.update((ROOT/name).read_bytes())
    key=revision.hexdigest()
    final=output/f"runtime-{key}.a"
    with tarfile.open(fileobj=io.BytesIO(archive),mode="r:gz") as tar:
        license_text=tar.extractfile(f"micropython-{COMMIT}/LICENSE").read()
    if not final.is_file():
        # Each process builds in its own directory. Readers only ever see a
        # complete, atomically published archive for a matching config/ABI.
        with tempfile.TemporaryDirectory(prefix=".python-core-",dir=output) as tmp:
            built,_=build_runtime(Path(tmp),archive,clang,ar)
            try:
                built.replace(final)
            except OSError:
                if not final.is_file(): raise
    return final,license_text

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output",type=Path,default=ROOT/"build"/"micropython")
    parser.add_argument("--source",type=Path,help="embed one Python source file, never execute it on the host")
    parser.add_argument("--elf",type=Path,help="output path for the embedded native ELF")
    args=parser.parse_args()
    if bool(args.source)!=bool(args.elf):
        parser.error("--source and --elf must be supplied together")
    script=b""
    if args.source:
        if args.source.suffix.lower()!=".py" or args.elf.suffix.lower()!=".elf":
            parser.error("--source must be .py and --elf must be .elf")
        if args.source.resolve()==args.elf.resolve():
            parser.error("The destination must not resolve to the Python source")
        with args.source.open("rb") as f:
            script=f.read(8193)
        if not script or len(script)>8192 or b"\0" in script:
            parser.error("Python source must be 1 to 8192 bytes with no NUL")
        try:
            script=script.decode("utf-8-sig").encode("utf-8")
        except UnicodeDecodeError:
            parser.error("Python source must be valid UTF-8")
        if not script:
            parser.error("Python source must not consist only of a BOM")
    work=args.output.resolve()
    work.mkdir(parents=True,exist_ok=True)
    archive=read_verified_archive(allow_download=not args.source)
    clang,lld,ar=find_tool("clang"),find_tool("ld.lld"),find_tool("llvm-ar")
    runtime,license_text=cached_runtime(work,archive,clang,ar)
    elf=args.elf.resolve() if args.elf else work/"PYTHON.ELF"
    elf.parent.mkdir(exist_ok=True,parents=True)
    with tempfile.TemporaryDirectory(prefix=".python-link-",dir=elf.parent) as temporary:
        temp=Path(temporary)
        data=temp/"script.o"
        staged=temp/"app.elf"
        # Place source in an array of decimal bytes. No file contents can
        # become host C syntax, a Python module import, or a command argument.
        initializer=",".join(str(b) for b in script) or "0"
        c_source=(f"const unsigned char altos_python_script[]={{ {initializer} }};\n"
                  f"const __SIZE_TYPE__ altos_python_script_size={len(script)};\n")
        run([clang,"-target","x86_64-unknown-none-elf","-ffreestanding","-mno-red-zone",
            "-mgeneral-regs-only","-x","c","-c","-","-o",str(data)],source=c_source.encode("ascii"))
        run([lld,"--gc-sections","-s","-T",str(ROOT/"programs/native/user.ld"),"-o",
             str(staged),str(data),"--whole-archive",str(runtime),"--no-whole-archive"])
        sys.path.insert(0,str(ROOT))
        from tools.build_alt_app import validate_elf
        native=staged.read_bytes()
        validate_elf(native)
        staged.replace(elf)
    license_path=work/"MICROPYTHON-LICENSE.txt"
    if not license_path.exists() or license_path.read_bytes()!=license_text:
        license_path.write_bytes(license_text)
    print(f"{elf} ({len(native)} bytes; MicroPython {TAG})")

if __name__=="__main__":
    main()
