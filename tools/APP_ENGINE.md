# ALTOS App Engine: source folders

For the normal installation workflow, deliver the source folder, not an executable or build script. In ALTOS APP IDE, choose **Export source folder**, then select a destination parent directory. Copy the new folder named after the app ID into **System Apps**. With QEMU, the boot build imports the folder, compiles it on the development host and stages the resulting ALTOS executable; the ALTOS guest itself does not run Clang or Cargo.

### CLI source export

```sh
python tools/app_engine.py new my-project --language c --id MYAPP
python tools/app_engine.py export-source my-project MYAPP
```

Create a new destination directory, not an existing one. The folder contains `app.toml`, its entry file and any files in `links`, plus C/C++ headers and include fragments. Paths are slash-separated relative paths. Non-source files, generated output, executable files and build hooks are not copied. Header includes are resolved by the compiler relative to the including file, e.g. `#include "include/widget.h"` from a project-root source. Rust uses a single entry file with inline modules for this export workflow; Cargo manifests and build scripts are not supported.

### Optional local developer build

```sh
python tools/app_engine.py build my-project
python tools/app_engine.py inspect my-project/dist/MYAPP/APP.ELF
python tools/app_engine.py export my-project MYAPP-elf.zip
```

The optional binary ZIP contains only `MYAPP/APP.ELF`, a raw static x86-64 ALTOS executable. The SDK neither reads nor writes `.ALT` wrappers. This binary export is not required for source-folder installation.

Use `--language cpp` for C++, `--language rust` for Rust, or `--language go` for Go when the backend is present; see `python tools/app_engine.py capabilities`. Build requirements: Python 3.11+, Clang/LLD, and for Rust the `x86_64-unknown-none` target. C11/C++17 support ordinary `int main()` and minimal console `puts`/`putchar` via `<stdio.h>`; no hosted standard library, command-line arguments, exceptions, RTTI or dynamic global constructors. Existing explicit `ALTOS_APP_MAIN` entry programs still work. Rust is `no_std` with an ALTOS entry macro.

Go uses TinyGo/WASI AOT lowering for one `package main` source; this does not implement full Go modules or the Go standard library. Don't use `links` with Go. Install its external compiler tools before building.

MicroPython (choose `--language python`) accepts one 1–8192-byte UTF-8 `.py` with no links or user-module imports. The offline builder embeds the script into an ALTOS MicroPython program, never running the script on the development host. This is a limited MicroPython runtime, not CPython or pip package support.
