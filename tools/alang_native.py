"""Compile freestanding C, C++, and Rust for the ALTOS static ELF ABI."""

import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
RUST_TARGET = "x86_64-unknown-none"
APP_SDK = ROOT / "tools" / "app-sdk"
CXX_SUFFIXES = {".cc", ".cpp", ".cxx"}
NATIVE_SUFFIXES = CXX_SUFFIXES | {".c", ".rs"}


def _tool(name: str) -> str:
    path = shutil.which(name)
    if not path:
        raise FileNotFoundError(f"{name} was not found in PATH")
    return path


def _has_rust_core(command: list[str]) -> bool:
    target_libdir = subprocess.run(
        [*command, "--print", "target-libdir"], check=True, capture_output=True, text=True,
    ).stdout.strip()
    return bool(target_libdir) and any(Path(target_libdir).glob("libcore-*.rlib"))


def _rust_command() -> list[str]:
    rustc = _tool("rustc")
    command = [rustc, "--target", RUST_TARGET]
    if sysroot := os.environ.get("ALTOS_RUST_SYSROOT"):
        command += ["--sysroot", sysroot]
        if not _has_rust_core(command):
            raise FileNotFoundError(f"ALTOS_RUST_SYSROOT has no Rust core for {RUST_TARGET}: {sysroot}")
        return command
    if _has_rust_core(command):
        return command

    version = subprocess.run([rustc, "--version"], check=True, capture_output=True, text=True).stdout
    release = re.match(r"rustc (\d+\.\d+\.\d+)\s", version)
    if release:
        dist = ROOT / "build" / "downloads" / f"rust-std-{release[1]}-{RUST_TARGET}" / f"rust-std-{RUST_TARGET}"
        cached = [*command, "--sysroot", str(dist)]
        if dist.is_dir() and _has_rust_core(cached):
            return cached
    raise FileNotFoundError(f"Rust target {RUST_TARGET} is missing. Install it with: rustup target add {RUST_TARGET}")


def _compile_rust(source: Path, output: Path) -> None:
    command = _rust_command()
    command += ["--edition=2021", "-C", "opt-level=z", "-C", "panic=abort",
                "-C", "relocation-model=static", "-C", "code-model=large", "-C", "no-redzone=yes"]
    runtime = output.with_name(f"libaltos_app_runtime-{output.stem}.rlib")
    subprocess.run([*command, "--crate-type", "rlib", "--crate-name", "altos_app_runtime",
                    str(ROOT / "programs" / "alang" / "altos_app_runtime.rs"), "-o", str(runtime)], check=True)
    subprocess.run([*command, "--crate-type", "staticlib", "--crate-name", "altos_application",
                    "--extern", f"altos_app_runtime={runtime}", str(source), "-o", str(output)], check=True)


def compile_object(source: Path, output: Path) -> None:
    """Compile a single C/C++ translation unit or one Rust crate into linker input."""
    suffix = source.suffix.lower()
    if suffix not in NATIVE_SUFFIXES:
        raise ValueError(f"Unsupported native source extension: {suffix}")
    if suffix == ".rs":
        _compile_rust(source, output)
        return

    # Use Clang hosted main semantics for C++ without supplying a hosted library.
    if suffix in CXX_SUFFIXES:
        language = ["-x", "c++", "-std=c++17", "-fno-builtin", "-nostdinc++", "-fno-exceptions", "-fno-rtti",
                    "-fno-threadsafe-statics", "-Werror=global-constructors",
                    "-Werror=exit-time-destructors"]
    else:
        language = ["-x", "c", "-std=c11", "-ffreestanding"]
    subprocess.run([_tool("clang"), "-target", "x86_64-unknown-none-elf", "-Oz",
                    "-fno-stack-protector", "-fno-pic", "-mcmodel=large", "-mno-red-zone",
                    "-mgeneral-regs-only", "-fwrapv", *language, "-I", str(ROOT / "include"),
                    "-I", str(APP_SDK / "include"),
                    "-c", str(source), "-o", str(output)], check=True)


def link_objects(objects: list[Path], output: Path) -> None:
    """Link to the same user ELF layout and permissions as the built-in sample."""
    with tempfile.TemporaryDirectory(prefix=".alt-memory-", dir=output.parent) as directory:
        memory = Path(directory) / "memory.o"
        compile_object(ROOT / "programs" / "alang" / "memory.c", memory)
        startup = Path(directory) / "startup.o"
        stdio = Path(directory) / "stdio.o"
        compile_object(APP_SDK / "main.c", startup)
        compile_object(APP_SDK / "stdio.c", stdio)
        subprocess.run([_tool("ld.lld"), "--fatal-warnings", "--strip-all", "-z", "max-page-size=64", "--undefined=_start",
                        "--gc-sections", "-T", str(ROOT / "programs" / "native" / "user.ld"),
                        "-o", str(output), *map(str, objects), "--start-lib", *map(str, (memory, startup, stdio)), "--end-lib"], check=True)
