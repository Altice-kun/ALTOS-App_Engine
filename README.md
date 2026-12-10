# ALTOS App Engine (AAE) SDK

ALTOS 向けアプリの開発キットです。C、C++、Rust、Go（TinyGo）、Python（MicroPython）のソースフォルダーを作成・書き出せます。この配布は SDK のソースのみで、ALTOS 本体や ALTOS APP IDE、コンパイラーは同梱しません。

## はじめ方

Python 3.11 以降で SDK のルートから実行します。

~~~sh
python tools/app_engine.py new example --language c --id MYAPP
python tools/app_engine.py export-source example MYAPP
~~~

生成されたフォルダー MYAPP を ALTOS のホスト側 System Apps にコピーし、ALTOS プロジェクトから python build.py run を実行します。最新のソース取り込み対応 ALTOS が必要です。ゲスト内でコンパイラーを起動するわけではありません。実行の承認が有効な環境では ALTOSecurity で新しいアプリを承認してください。信頼できるソースだけをビルドしてください。

言語指定は c、cpp、rust、go、python。capabilities はバックエンドがある言語を表示するもので、個別コンパイラーのインストール状況までは保証しません。

## 手元でビルドする場合

~~~sh
python tools/app_engine.py build example
python tools/app_engine.py inspect example/dist/MYAPP/APP.ELF
~~~

出力は ALTOS 用の静的 x86-64 ELF です。Windows/Linux アプリを動かす仕組みではありません。従来の拡張子 .ALT、パッケージ作成、読み込みは廃止しました。旧アプリはソースから作り直してください。

- C/C++: Clang と ld.lld を PATH に設定します。C11/C++17、通常の main() と最小限の puts/putchar。C/C++ の一般的な標準ライブラリを実装したものではありません。
- Rust: rustc と x86_64-unknown-none ターゲットを用意します。従来の rustup 環境なら rustup target add x86_64-unknown-none。no_std の単一クレートが対象で、Cargo ビルドスクリプトは実行しません。
- Go: TinyGo 0.45.0、Go 1.27.4、WABT 1.0.42、LLVM と必要に応じて Binaryen 134a。小規模な単一 package main が対象です。cgo、外部モジュール、一般的な Go プログラム全体には対応しません。
- Python: MicroPython v1.26.1、Clang/LLD/llvm-ar。信頼できる環境で一度 python ports/python/build_native.py を実行し、ハッシュ固定の上流アーカイブを準備します。アプリのビルドはその後オフラインで行い、ユーザーの .py をホストで実行しません。1 ファイル・UTF-8・最大 8192 バイト。CPython、pip、外部モジュールは非対応です。

Go の検証済み Windows ポータブル配置は SDK 内の build/downloads 以下です。コンパイラーは信頼できるリリース元から別途用意してください。

~~~text
go-1.27.4-altos/go/bin/
tinygo-0.45.0-altos/tinygo/bin/
wabt-1.0.42/bin/
wabt-1.0.42/include/wasm-rt.h
binaryen-134-altos/binaryen-version_134.a/bin/
llvm-mingw-20261202-ucrt-x86_64/bin/
~~~

追加情報: [SDK コマンド仕様](tools/APP_ENGINE.md)。ソース書き出しは外部のビルドフックをコピーしません。ALTOS がビルドしたアプリの実行権限は ALTOS 側で管理します。

[2D / 3D / 物理サンプル](GAME.md) も利用できます（対応カーネルが必要）。
