#![no_std]

extern "C" {
    fn twice(value: i64) -> i64;
}

fn main() -> i32 {
    if unsafe { twice(21) } != 42 {
        return 1;
    }
    altos_app_runtime::write(b"Rust says hello\n");
    0
}

altos_app_runtime::main!(main);
