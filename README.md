# ALTOS-App Engine

ALTOS用のサードパーティーアプリケーション／ソフトウェア開発・実行基盤。Windows・Linuxの開発者が使い慣れた言語からALTOS向けの静的x86-64プログラムを作れるようにすることを目指します。

**初期開発版 (0.1)** — ALTOSの実際のアプリ実行ABI、パッケージ形式、既存の言語フロントエンド、サンプルに基づくSDKです。OS本体とは別にビルドできます。アプリ実行そのものはALTOS上で行います。

## クイックスタート

準備: Python 3.11以上、Clang/LLVM (`clang` と `ld.lld` をPATHに追加)。Rustを使う場合はRustと `rustup target add x86_64-unknown-none` も準備してください。

```sh
git clone https://github.com/Altice-kun/ALTOS-App_Engine.git
cd ALTOS-App_Engine
python tools/app_engine.py new myapp --language c --id MYAPP
python tools/app_engine.py build myapp
python tools/app_engine.py inspect myapp/dist/MYAPP/APP.ALT
```

生成した `myapp/dist/MYAPP/` フォルダをALTOS上の `/System Apps/` にコピーします。次にスタートを開くとアプリが登録されます。ALTOSecurityのハッシュ承認が必要な場合は管理者が承認します。ファイルの変更時は新しいハッシュの承認が必要です。プログラムの登録では自動実行しません。

C / C++ / Rust / C# / Python / Ruby / JavaScript / Alang 用のプロジェクトを生成できます。言語指定は `c, cpp, rust, csharp, python, ruby, javascript, alang`。プロジェクトの `app.toml` でタイトル・エントリ・リンクするソースを設定します。IDはFAT12のフォルダ名に対応する8文字以内の英数字（先頭は大文字英字）またはアンダースコアです。

## 現時点の対応範囲

| Language | Implementation |
| --- | --- |
| C | Freestanding C11, ALTOS SDK and ABI |
| C++ | Freestanding C++17; no general libc++, exceptions or RTTI |
| Rust | Rust 2021, `no_std`, ALTOS runtime macro |
| C# | Limited top-level source translation, not .NET/CLR |
| Python | Limited integer/control-flow/print source translation, not CPython |
| Ruby | Limited integer/control-flow/puts source translation, not Ruby VM |
| JavaScript | Limited integer/control-flow/console.log source translation, not Node.js or browser JS |
| Alang | ALTOS-native source language, C ABI linking |

Windows EXE/DLL、一般的なLinux ELF、既存の.NET/Python/Ruby/Node.jsアプリをそのまま動かす互換層ではありません。アプリにはALTOS向けの再ビルド・移植が必要です。GUI、動的リンク、完全な標準ライブラリ、パッケージ依存関係管理は今後の課題です。詳細は [ALANG.md](ALANG.md) を参照してください。

## ソース構成

- `tools/`: ソース変換、LLVM/Rustによるクロスコンパイル、静的リンク、ALTパッケージ生成、プロジェクト支援。
- `include/`, `programs/native/`, `programs/alang/`: ALTOS ABI v1、システムコール、ランタイム、リンカスクリプト、サンプル。
- `kernel/`: ALTOS側の実際のプロセスローダー、ユーザーモード実行、IPC、アプリ登録・起動の統合ソース。ALTOSのカーネル内の依存関係を持つため、このSDK単体でOSをビルドするファイルではありません。
- `tests/`: 変換器・パッケージ・プロジェクトの検証。OS実行の検証はALTOS本体のQEMUテストで実施します。

## テスト

```sh
python tests/test_alang_scripts.py
python tests/test_alang.py
python tests/test_project.py
python tests/smoke.py
```

最後のテストはデフォルトで8言語のパッケージを実際にビルドします。Rust SDK未導入の場合は `--skip-rust` で残りを検証できます。Windowsでは `python tests/test_alt_app_package.py` でCパーサーも検証できます（LLVMのCOFFリンカー `lld-link` または `ld.lld -flavor link` が必要）。

ALTOS guest: 静的x86-64 ELF、最大実行ファイル512 KiB、ユーザーモードで既存セキュリティポリシーを適用。最初から任意の外部コードを管理者権限で自動実行する機能ではありません。

## Dynamic apps / 2D games

See [GAME.md](GAME.md) for the C game template and ALTOS canvas ABI. The game template supports a software framebuffer, timed updates and focused keyboard/mouse input. It requires an ALTOS kernel with the game ABI; it is not a 3D or host binary compatibility engine.

## English

This is an early source-available development SDK and ALTOS kernel integration snapshot for third-party applications. It cross-compiles native sources and deliberately bounded scripting-language subsets into the same ALTOS static x86-64 ABI. It is not a Windows/Linux binary compatibility layer. The project tooling prepares an installable directory; ALTOS itself handles execution and approval.

No third-party compiler binaries, operating system disk images, account data, build caches, or credentials are included.
