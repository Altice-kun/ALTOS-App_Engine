# Dynamic apps and 2D games (0.2 preview)

Requires the ALTOS kernel game ABI, not just the SDK. The regular application
launcher preserves existing ALTOSecurity approval and Ring 3 execution.

    python tools/app_engine.py new paddle --language game --id PADDLE
    python tools/app_engine.py build paddle

Copy paddle/dist/PADDLE into /System Apps, approve the file hash with
ALTOSecurity if needed, and launch PADDLE from Start. The C sample uses A/D,
left/right arrows, or clicks to move the paddle; Q ends the game.

## Runtime

Include altos_game.h in C/C++ (Rust can call the documented ABI directly).
- altos_game_present: copy a 160 x 120 XRGB8888 frame (76,800 bytes).
  No physical framebuffer is exposed to applications. The kernel masks the
  high byte and only displays a completely copied frame. Calls within two
  100 Hz ticks return EAGAIN (up to 50 frames/s, not a measured FPS).
- altos_game_poll: returns 1 and a queued keyboard/pointer event, or EAGAIN.
  Pointer positions are relative to the canvas and buttons are a bitmask.
  Input is routed only to the active canvas, with a bounded 32-event queue.
  Keyboard reports key actions, not full key-up or gamepad state.
- altos_game_ticks: monotonic 100 Hz ticks.
- altos_app_wait: sleep/yield without a busy polling loop.

The launcher grants the canvas to one approved native app at a time.
First successful present gives its calling task a bounded 30-minute
interactive budget; ordinary console apps retain their 30-second budget.
Stop/close terminates the app; process termination releases its canvas.
The software compositor only recomposes the game canvas during updates. Identical frames skip redraw, and the two kernel frame buffers are allocated only when needed and released on exit.
The canvas is fixed-size for now. See [GAME3D.md](GAME3D.md) for the optional software 3D and physics libraries. No hardware GPU, audio API, fullscreen,
gamepad, general UI toolkit, dynamic linker or existing Windows/Linux game
binary support is claimed. Scripting translators are not full language VMs.

Kernel sources native_game.h, native_execution.h and native_apps.h are
integration snapshots, with the desktop-facing delta in desktop_game.patch.
Apply the delta to the matching ALTOS kernel (not the standalone SDK).
The isolated QEMU test uses the ALTOS test harness, not this SDK alone:

    python tests/test_qemu_graphics.py --system-apps --game

Verified: actual QEMU framebuffer animation, keyboard movement, mouse click
movement, Q exit and approval enforcement; 18 existing graphics unit tests.
