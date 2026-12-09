# Verification (2026-12-09)

Standalone SDK tested on Windows with Python 3.14, LLVM-MinGW/Clang and Rust 1.100.1 targeting x86_64-unknown-none.

- Language translation tests: 5 passed.
- Alang/build tests: 4 passed.
- Project workflow tests: 2 passed.
- C ALT package parser tests: 4 passed.
- Eight actual packages built and inspected: Alang (856-byte ELF), C (664), C++ (664), Rust (728), C# (728), Python (728), Ruby (728), JavaScript (728).
- ALTOS OS integration: one actual native .ALT package copied into System Apps in QEMU, automatically registered, blocked before ALTOSecurity approval, executed after approval, rediscovered after reboot, and unregistered after deletion.

These are build and bounded integration tests, not a claim of full Windows/Linux software compatibility, full language standard libraries, or a new QEMU run of every independent SDK sample.
