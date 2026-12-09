# AlangとALTOS向けアプリの開発

AlangはALTOS Apps向けの整数処理とテキスト出力に使う言語です。開発PCでソースを `.ELF` 実行ファイルまたは `.ALT` パッケージへビルドすると、ALTOSのユーザーモードで実行できます。C、C++、Rust、C#、Python、Ruby、JavaScriptのソースも同じコマンドで扱います。

## ビルドと実行

開発PCにPython、`clang`、`ld.lld`を用意します。次の例はALTOSのソースフォルダーから実行します。

```powershell
python tools/build_alt_app.py programs/alang/examples/mixed.alang build/MIXED.ELF --link programs/alang/examples/times_two.c
python tools/build_alt_app.py programs/alang/examples/hello.c build/C.ELF
python tools/build_alt_app.py programs/alang/examples/hello.cpp build/CPP.ELF --link programs/alang/examples/twice.alang
python tools/build_alt_app.py programs/alang/examples/hello.rs build/RUST.ELF --link programs/alang/examples/twice.alang
python tools/build_alt_app.py programs/alang/examples/hello.cs build/CSHARP.ELF
python tools/build_alt_app.py programs/alang/examples/hello.py build/PYTHON.ELF
python tools/build_alt_app.py programs/alang/examples/hello.rb build/RUBY.ELF
python tools/build_alt_app.py programs/alang/examples/hello.js build/JS.ELF
```

出力名を `.ELF` にすると、ALTOSで直接開ける実行ファイルを生成します。`.ALT` を出力名にするとパッケージを生成します。`--title` はパッケージの表示名で、1～31文字の印字可能なASCIIを使います。複数のソースをリンクする場合は `--link` を繰り返します。ビルド済みのALTOS用静的ELFもパッケージにできます。

実行ファイルをALTOSのデータドライブに置きます。実行承認が有効な場合はALTOSecurityでハッシュを承認します。オーナーまたは管理者がエクスプローラーやデスクトップから開くか、ターミナルで `runelf /MIXED.ELF` を実行します。`.ALT` は `runalt /MIXED.ALT` でも開けます。`altstatus` で出力と終了コードを表示できます。ビルド先を更新した場合は更新後のハッシュを承認します。 [ALTOS Appsの操作](APPS.md)

直接起動の対象は、ALTOSの実行インターフェースを使う静的x86-64 ELFで、ファイルサイズは最大512 KiBです。ソースのビルドは開発PCで行います。実行ファイルの形式に動的リンカーやOS固有のAPIを必要とするソフトウェアは、対象OSに合わせた互換機能が必要です。 [ELFのプログラムヘッダー仕様](https://gabi.xinuos.com/elf/08-pheader.html)

## Alangの構文

```text
fn twice(n) {
    return n * 2;
}

fn main() {
    let n = 21;
    if (n > 0) {
        print("Hello from Alang");
        print(twice(n));
    }
    sleep(25);
    return 0;
}
```

- `fn main()` が実行の入口です。`fn` で関数を定義し、関数の引数と戻り値には符号付き64ビット整数を使います。`return` がない経路は `0` を返します。アプリの終了コードは符号付き32ビットで、`-100` と `-101` は実行エラーと時間制限のために予約されています。
- `let` で初期値付きのローカル変数を宣言します。変数は宣言したブロックの中で使えます。`if`、`else`、`while` の条件は `0` を偽、それ以外を真として扱います。
- `+`、`-`、`*`、`/`、`%`、比較、`!`、`&&`、`||` を使えます。`+`、`-`、`*` のオーバーフローは64ビットで折り返します。整数除算はゼロ方向に丸め、`INT64_MIN / -1` は `INT64_MIN` に折り返します。ゼロで割ると終了コード126になります。
- `print` は整数または文字列リテラルを改行付きで出力し、`write` は改行を足さずに出力します。現在のALTOS AppsはASCIIと改行を表示します。`sleep` と `wait` はALTOSのタイマーティック単位で待機します。1ティックは約10ミリ秒です。
- `//` と `/* … */` でコメントを書けます。ソースはUTF-8です。

## 対応する言語とライブラリ

| 言語 | ALTOSで使える範囲 |
| --- | --- |
| C | C11のフリースタンディングビルド。`altos_app_runtime.h` の `ALTOS_APP_MAIN` とABIのヘルパーを利用 |
| C++ | C++17のフリースタンディングビルド。テンプレートやローカル型を使用可能。標準ライブラリ、例外、RTTI、グローバルコンストラクターは対象外 |
| Rust | `x86_64-unknown-none`、`#![no_std]`、Rust 2021。`altos_app_runtime::main!` と出力・待機APIを使用。`std` やOSを前提とするcrateは対象外 |
| C# | トップレベルの `int`、`long`、整数式、`if`、`while`、`Console.Write`、`Console.WriteLine`、`return`。クラス、既存のDLL、.NETランタイムは対象外 |
| Python | 整数の変数、整数式、条件分岐、ループ、`print`。モジュールのインポートやCPythonの標準ライブラリは対象外 |
| Ruby | 整数の変数、整数式、条件分岐、ループ、`puts`、`print`。gemやRubyランタイムは対象外 |
| JavaScript | `let`、安全な整数の範囲の数値、条件分岐、ループ、`console.log`。配列、DOM、Node.jsのAPI、モジュールは対象外 |

C#、Python、Ruby、JavaScriptは上の範囲のソースをビルド時にAlangへ変換します。現在の整数式は加減乗算と比較を扱います。PythonとRubyの整数値・計算結果は符号付き64ビットの範囲内、JavaScriptでは `±(2^53−1)` の範囲内で使います。Python、Ruby、JavaScriptの `sleep` と `wait` はALTOSのティックを受け取ります。CとC++はALTOSの整数・ポインターABIでビルドし、`memcpy`、`memmove`、`memset`、`memcmp` をリンク時に提供します。 [Clangのクロスコンパイル](https://clang.llvm.org/docs/CrossCompilation.html) [C#のトップレベルステートメント](https://learn.microsoft.com/dotnet/csharp/fundamentals/program-structure/top-level-statements)

Rustで別の開発PCを使うときは、利用中のRustと同じバージョンの `x86_64-unknown-none` ターゲットを `rustup target add x86_64-unknown-none` で用意します。この作業環境では公式のターゲットを `build/downloads/` に展開済みで、ツールがRustのバージョンに合うものを自動検出します。展開先が異なる場合は `ALTOS_RUST_SYSROOT` を指定できます。 [Rustのフリースタンディングターゲット](https://doc.rust-lang.org/rustc/platform-support/x86_64-unknown-none.html)

## Alangとネイティブ関数をリンクする

Alangの `extern fn times_two(value);` は同名のネイティブ関数を参照します。C側で `int64_t times_two(int64_t value)` を定義し、同時にビルドします。`export fn` を使うと、逆にAlangの関数をC ABIで公開できます。C++とRustの宣言には `extern "C"` を使います。リンクする `.alang` ファイルでは `fn main()` を定義しません。 [AlangとCのサンプル](programs/alang/examples/mixed.alang) [C++からAlangを呼ぶサンプル](programs/alang/examples/hello.cpp)

## 検証

`python tests/test_qemu_shell.py --alang-elf --alang-rust` で、全8言語から `.ELF` をビルドしてALTOS上で直接起動します。出力、終了コード、言語をまたぐ関数呼び出し、未承認・変更済み・実行位置が不正なファイルの拒否を確認します。`--alang-elf` を外すと従来の `.ALT` を、`--alang-rust` を外すとRust以外の7言語を検証します。エクスプローラーとデスクトップからの起動は `python tests/test_qemu_graphics.py --elf-explorer` で検証します。
