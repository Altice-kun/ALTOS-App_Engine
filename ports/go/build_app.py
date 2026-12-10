"""Compile ordinary Go using Go/TinyGo + WASI + wasm2c, then link a native ALTOS ELF."""
from argparse import ArgumentParser
import os
from functools import lru_cache
from pathlib import Path
import subprocess
import sys
import tempfile
import struct
import hashlib
from time import monotonic

HERE=Path(__file__).resolve().parent
ROOT=HERE.parents[1]
DOWNLOADS=ROOT/"build/downloads"
sys.path.insert(0,str(ROOT))
MAX_ELF_BYTES=512*1024

@lru_cache(maxsize=1)
def system_tools():
    if os.name=="nt":
        import ctypes
        buffer=ctypes.create_unicode_buffer(32768)
        length=ctypes.windll.kernel32.GetWindowsDirectoryW(buffer,len(buffer))
        if not 0<length<len(buffer):
            raise OSError("Could not identify the Windows system directory")
        return [Path(buffer.value)/"System32"]
    return [Path(x) for x in ("/usr/local/go/bin","/usr/local/bin","/usr/bin","/bin")]


def executable(name, paths):
    names=(name+".exe",) if os.name=="nt" else (name,)
    for directory in [*paths,*system_tools()]:
        for candidate in names:
            file=directory/candidate
            if file.is_file():
                return str(file.resolve(strict=True))
    raise FileNotFoundError(f"Required trusted tool not found: {name}")


def run(*args,env=None,cwd=None,deadline=None):
    timeout=200 if deadline is None else deadline-monotonic()
    if timeout<=0:
        raise TimeoutError("Go app build exceeded 200 seconds")
    subprocess.run([str(arg) for arg in args],check=True,env=env,cwd=cwd,timeout=timeout)

TOOL=DOWNLOADS/"go-1.27.4-altos/go/bin"
TINY=DOWNLOADS/"tinygo-0.45.0-altos/tinygo/bin"
BINARYEN=DOWNLOADS/"binaryen-134-altos/binaryen-version_134.a/bin"
WABT=DOWNLOADS/"wabt-1.0.42"
WASM_MAX=2*1024*1024
PAGE_CAP=4
MAX_SOURCE=256*1024


def integer32(source,at,limit):
    value=0
    for shift in (0,7,14,21,28):
        if at>=limit:
            raise ValueError("Truncated WebAssembly integer")
        byte=source[at]
        at+=1
        if shift==28 and byte>15:
            raise ValueError("WebAssembly integer overflows 32 bits")
        value|=(byte&127)<<shift
        if not byte&128:
            return value,at
    raise ValueError("Oversize WebAssembly integer")


def wasm_shape(image):
    if len(image)>WASM_MAX or image[:8]!=b"\0asm\x01\0\0\0":
        raise ValueError("Expected bounded WebAssembly 1.0 input")
    at=8
    memory=None
    while at<len(image):
        kind=image[at]
        count,begin=integer32(image,at+1,len(image))
        end=begin+count
        if end>len(image):
            raise ValueError("Truncated WebAssembly section")
        if kind==5:
            n,p=integer32(image,begin,end)
            if memory is not None or n!=1:
                raise ValueError("Expected exactly one defined 32-bit memory")
            flags,p=integer32(image,p,end)
            if flags not in (0,1):
                raise ValueError("Shared/custom/memory64 not supported")
            minimum,p=integer32(image,p,end)
            if flags:
                maximum,p=integer32(image,p,end)
                if maximum<minimum:
                    raise ValueError("Invalid WebAssembly memory range")
            if p!=end or minimum>PAGE_CAP:
                raise ValueError(f"Requires {minimum} initial Wasm pages, ALTOS limit is {PAGE_CAP}")
            memory=minimum
        at=end
    if memory is None:
        raise ValueError("Expected a defined (not imported) memory")
    return memory


def tool(name):
    fixed={"go":[TOOL],"tinygo":[TINY],"wasm2c":[WABT/"bin"],"wasm-validate":[WABT/"bin"]}
    if name in fixed:
        return executable(name,fixed[name])
    return executable(name,sorted(DOWNLOADS.glob("llvm-mingw-*/bin"),reverse=True))


def build_env(work, paths=()):
    # Do not inherit Go/TinyGo/Clang options, proxies, compiler wrappers,
    # SDK search flags, credentials, or app-local executable directories.
    clean=work/"env"
    clean.mkdir(exist_ok=True)
    home=clean/"home"
    home.mkdir(exist_ok=True)
    # TinyGo uses the OS user-cache directory on some versions rather
    # than TINYGOCACHE. Keep that cache warm across private staging dirs.
    # TinyGo's prebuilt SDK overlay resides in the Windows user's canonical
    # cache location. Do not inherit an app- or launcher-selected override.
    local_app_data=Path.home().resolve()/"AppData"/"Local" if os.name=="nt" else ROOT/"build/go-app/tool-cache"
    local_app_data.mkdir(parents=True,exist_ok=True)
    tmp=clean/"tmp"
    tmp.mkdir(exist_ok=True)
    telemetry=clean/"telemetry"
    telemetry.mkdir(exist_ok=True)
    (telemetry/"mode").write_text("off\n",encoding="ascii")
    env={
        "PATH":os.pathsep.join(str(path) for path in [*paths,*system_tools()]),
        "TEMP":str(tmp),"TMP":str(tmp),"TMPDIR":str(tmp),
        "HOME":str(home),"USERPROFILE":str(home),"LOCALAPPDATA":str(local_app_data),
        "APPDATA":str(home/"AppData"/"Roaming"),
        "GOTOOLCHAIN":"local","GOWORK":"off","GOENV":"off","GO111MODULE":"off",
        "GOPROXY":"off","GOSUMDB":"off","GOVCS":"*:off","CGO_ENABLED":"0",
        "GOPATH":str(clean/"gopath"),"GOMODCACHE":str(clean/"gomodcache"),
        "GOCACHE":str(ROOT/"build/go-app/go-cache"),"GOTELEMETRYDIR":str(telemetry),
        "XDG_CACHE_HOME":str(ROOT/"build/go-app/xdg-cache"),
    }
    if os.name=="nt":
        system=system_tools()[0].parent
        env.update(SystemRoot=str(system),WINDIR=str(system),
                   COMSPEC=str(system/"System32/cmd.exe"),PATHEXT=".EXE")
    return env


def policy_helper(go,env,work,deadline):
    source=HERE/"source_policy.go"
    stat=Path(go).stat()
    name=hashlib.sha256(source.read_bytes()+str((go,stat.st_mtime_ns,stat.st_size)).encode()).hexdigest()
    cache=ROOT/"build/go-app/policy-cache"
    cache.mkdir(parents=True,exist_ok=True)
    name+='.exe' if os.name=='nt' else ''
    helper=cache/name
    if helper.is_file() and not helper.is_symlink():
        return helper
    private=work/("policy-tool.exe" if os.name=="nt" else "policy-tool")
    run(go,"build","-trimpath","-o",private,source,env=env,cwd=work,deadline=deadline)
    # A hard link publishes complete bytes without replacing a different
    # running process's helper. Cross-volume builds can use the private copy.
    try:
        os.link(private,helper)
    except OSError:
        if not helper.is_file() or helper.is_symlink():
            return private
    return helper


def compile_go(source,compiler,wasm,deadline):
    go=tool("go")
    work=wasm.parent
    stage=work/"source"
    stage.mkdir()
    src=stage/"main.go"
    if source.is_symlink() or not source.is_file():
        raise ValueError("Expected a regular non-symlink Go source")
    with source.open("rb") as f:
        data=f.read(MAX_SOURCE+1)
    if not data or len(data)>MAX_SOURCE:
        raise ValueError("Go source must contain 1..256 KiB of data")
    src.write_bytes(data)
    cc_path=[Path(go).parent]
    tiny=None
    if compiler=="tinygo":
        tiny=tool("tinygo")
        opt=executable("wasm-opt",[BINARYEN])
        cc_path.extend([Path(tiny).parent,Path(opt).parent])
    env=build_env(work,cc_path)
    # Compile and run a checked-in AST parser, never any user application.
    validator=policy_helper(go,env,work,deadline)
    run(validator,"--",src,env=env,cwd=stage,deadline=deadline)
    if compiler=="go":
        env.update(GOOS="wasip1",GOARCH="wasm")
        run(go,"build","-trimpath","-ldflags=-s -w","-o",wasm,"main.go",env=env,cwd=stage,deadline=deadline)
    else:
        run(tiny,"build","-target=wasip1","-scheduler=none","-gc=leaking",
            "-panic=trap","-opt=0","-no-debug","-o",wasm,"main.go",env=env,cwd=stage,deadline=deadline)


def build(source,output,*,compiler="tinygo",from_wasm=False):
    deadline=monotonic()+200
    source=Path(source).absolute()
    if source.is_symlink() or not source.is_file():
        raise ValueError("Expected a regular non-symlink input file")
    source=source.resolve(strict=True)
    output=Path(output).absolute()
    if output.is_symlink():
        raise ValueError("Output may not be a symbolic link")
    output=output.resolve()
    if output==source or output.suffix.lower()!=".elf":
        raise ValueError("Output must be a distinct static .ELF executable")
    if not from_wasm and source.suffix.lower()!=".go":
        raise ValueError("Use a conventional .go source file")
    output.parent.mkdir(parents=True,exist_ok=True)
    with tempfile.TemporaryDirectory(prefix=".altos-go-",dir=output.parent) as temp:
        work=Path(temp)
        native_tools=[Path(tool("wasm2c")).parent,Path(tool("clang")).parent]
        if os.name=="nt":
            # WABT's upstream Windows build links OpenSSL 3. Git for
            # Windows provides the required DLL in a machine SDK path.
            git_ssl=Path(system_tools()[0].anchor)/"Program Files/Git/mingw64/bin"
            if (git_ssl/"libcrypto-3-x64.dll").is_file():
                native_tools.append(git_ssl)
        env=build_env(work,native_tools)
        wasm=source if from_wasm else work/"source.wasm"
        if not from_wasm:
            compile_go(source,compiler,wasm,deadline)
        with wasm.open("rb") as f:
            data=f.read(WASM_MAX+1)
        minimum=wasm_shape(data)
        print(f"WASI module: {len(data)} bytes; {minimum} initial 64 KiB page(s)",flush=True)
        binary=work/"module.wasm"
        binary.write_bytes(data)
        run(tool("wasm-validate"),"--disable-simd","--disable-memory64","--disable-multi-memory",
            "--disable-exceptions",binary,env=env,cwd=work,deadline=deadline)
        run(tool("wasm2c"),"--disable-simd","--disable-memory64","--disable-multi-memory",
            "--disable-exceptions","--no-debug-names","-n","goapp",binary,"-o",work/"goapp.c",env=env,cwd=work,deadline=deadline)

        # WABT's stock header hard-codes TLS. Keep the wasm2c stack-counter
        # guard, but give an isolated, single-task ALTOS process one BSS
        # counter instead of depending on ELF TLS or native signals.
        text=(WABT/"include/wasm-rt.h").read_text(encoding="utf-8")
        begin="#ifdef WASM_RT_C11_AVAILABLE\n#define WASM_RT_THREAD_LOCAL"
        end="#define WASM_RT_THREAD_LOCAL\n#endif"
        if text.count(begin)!=1 or text.count(end)!=1:
            raise ValueError("Unexpected WABT TLS declaration")
        text=text.replace(begin,"#ifndef WASM_RT_THREAD_LOCAL\n"+begin).replace(end,end+"\n#endif")
        (work/"wasm-rt.h").write_text(text,encoding="utf-8")
        flags=["-target","x86_64-unknown-none-elf","-std=c99","-O1","-ffreestanding",
               "-fno-builtin","-fno-stack-protector","-fno-pic","-mcmodel=large","-mno-red-zone",
               "-msse2","-mno-avx","-fno-asynchronous-unwind-tables","-fno-optimize-sibling-calls",
               "-frounding-math","-ffunction-sections","-fdata-sections",
               "-DWASM_RT_USE_MMAP=0","-DWASM_RT_MEMCHECK_BOUNDS_CHECK=1","-DWASM_RT_USE_SEGUE=0",
               "-DWASM_RT_STACK_DEPTH_COUNT=1","-DWASM_RT_MAX_CALL_STACK_DEPTH=128",
               "-DWASM_RT_THREAD_LOCAL=","-I",work,"-I",HERE/"include"]
        clang=tool("clang")
        objects=[]
        for module in [work/"goapp.c",HERE/"runtime.c",HERE/"wasi.c"]:
            obj=work/(module.stem+".o")
            run(clang,*flags,"-c",module,"-o",obj,env=env,cwd=work,deadline=deadline)
            objects.append(obj)
        entry=work/"entry.o"
        run(clang,"-target","x86_64-unknown-none-elf","-c",
            HERE/"entry.S","-o",entry,env=env,cwd=work,deadline=deadline)
        elf=work/"goapp.elf"
        run(tool("ld.lld"),"--gc-sections","--strip-all","--fatal-warnings",
            "-T",ROOT/"programs/native/user.ld","-o",elf,entry,*objects,env=env,cwd=work,deadline=deadline)
        with elf.open("rb") as f:
            machine=f.read(MAX_ELF_BYTES+1)
        if not 64<=len(machine)<=MAX_ELF_BYTES or machine[:7]!=b"\x7fELF\x02\x01\x01" or struct.unpack_from("<HH",machine,16)!=(2,62):
            raise ValueError("Expected a bounded native x86-64 ELF executable")
        offset=struct.unpack_from("<Q",machine,32)[0]
        size,count=struct.unpack_from("<HH",machine,54)
        if size!=56 or count!=2 or offset+size*count>len(machine):
            raise ValueError("Expected two ALTOS load segments")
        pages=0
        for i in range(count):
            kind,mode,off,va,pa,fsz,msz,align=struct.unpack_from("<IIQQQQQQ",machine,offset+size*i)
            if kind!=1 or mode not in (5,6) or va%4096:
                raise ValueError("Invalid ALTOS load protections or alignment")
            pages+=(msz+4095)//4096
        if pages+64+8+3>128:
            raise ValueError("Go executable leaves insufficient ALTOS memory for its bounded WASM heap")
        result=work/"result"
        result.write_bytes(machine)
        result.replace(output)
        return output


if __name__=="__main__":
    p=ArgumentParser(description=__doc__)
    p.add_argument("source",type=Path)
    p.add_argument("output",type=Path)
    p.add_argument("--compiler",choices=["tinygo","go"],default="tinygo")
    p.add_argument("--from-wasm",action="store_true",help="AOT an existing WASI file without compiling Go")
    a=p.parse_args()
    try:
        print(build(a.source,a.output,compiler=a.compiler,from_wasm=a.from_wasm))
    except (OSError,ValueError,subprocess.SubprocessError) as exc:
        p.exit(1,f"ALTOS Go: {exc}\n")
