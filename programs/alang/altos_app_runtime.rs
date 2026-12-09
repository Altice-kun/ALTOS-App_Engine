#![no_std]

use core::{arch::asm, panic::PanicInfo};

// Keep these numbers and limits in sync with include/altos_user_abi.h.
const INTERRUPT: u8 = 0x82;
const EXIT: u64 = 1;
const WRITE: u64 = 2;
const SLEEP_TICKS: u64 = 8;
const WRITE_MAX: usize = 128;
const EIO: i64 = -5;

#[inline(always)]
fn syscall(number: u64, first: u64, second: u64) -> i64 {
    let result: u64;
    unsafe {
        asm!(
            "int {vector}",
            vector = const INTERRUPT,
            inlateout("rax") number => result,
            in("rdi") first,
            in("rsi") second,
            in("rdx") 0u64,
            in("r10") 0u64,
            options(nostack),
        );
    }
    result as i64
}

pub fn write(bytes: &[u8]) -> i64 {
    for chunk in bytes.chunks(WRITE_MAX) {
        let written = syscall(WRITE, chunk.as_ptr() as u64, chunk.len() as u64);
        if written != chunk.len() as i64 {
            return if written < 0 { written } else { EIO };
        }
    }
    bytes.len() as i64
}

pub fn wait(ticks: u64) -> i64 {
    syscall(SLEEP_TICKS, ticks, 0)
}

pub fn exit(code: i32) -> ! {
    syscall(EXIT, code as u32 as u64, 0);
    loop {
        core::hint::spin_loop();
    }
}

#[panic_handler]
fn panic(_: &PanicInfo<'_>) -> ! {
    exit(-1)
}

#[doc(hidden)]
pub fn run(main: fn() -> i32) -> ! {
    static mut STARTED: u8 = 0;
    unsafe { core::ptr::write_volatile(core::ptr::addr_of_mut!(STARTED), 1) };
    exit(main());
}

#[macro_export]
macro_rules! main {
    ($main:path) => {
        #[no_mangle]
        pub extern "C" fn _start() -> ! {
            $crate::run($main)
        }
    };
}
