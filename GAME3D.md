# Lightweight software 3D and physics (0.3 preview)

The optional header-only C libraries extend the existing ALTOS game canvas.
No external runtime, floating-point operations, or heap allocation inside
the renderer or physics solver. Developers supply their own buffers/state.

    python tools/app_engine.py new cube --language game3d --id CUBE
    python tools/app_engine.py build cube

Copy cube/dist/CUBE into /System Apps and approve its file hash in
ALTOSecurity if necessary. Launch CUBE. A/D changes horizontal motion,
Space/W or mouse click gives the moving cube upward velocity; Q exits.

## 3D renderer (altos_3d.h)

Fixed-point Q8 camera coordinates, positive Z forward, Y up.
Perspective projection, reciprocal depth buffer, near-plane and viewport
clipping, opaque colored triangles, indexed meshes and cube rotation.
Use altos_3d_init with two uint32_t arrays, altos_3d_clear, then
altos_3d_triangle, altos_3d_mesh or altos_3d_cube and altos_game_present.
At 160 x 120 pixels, color + depth buffers use 153,600 bytes. Caller
can use this library on a CPU, no GPU required.

## Physics (altos_physics.h)

Q16.16 positions, half extents, velocity in units/tick, gravity in
units/tick squared. altos_physics_step advances exactly 1/60 second,
checks an AABB enclosure, resolves wall/floor collisions with restitution,
and returns the axis hit bits; invalid input returns -1 without mutation.
The example accumulates 100 Hz monotonic clock ticks for 60 Hz stepping.
It is an enclosure primitive, not a general body-vs-body engine.
No rigid-body angular dynamics, mesh collision, constraints or joints.

## Kernel optimization

The old two static 76,800-byte frame arrays have been replaced by lazy
buffers allocated on first present and freed on exit. Idle frame storage
is now zero, saving 153,600 bytes of permanently reserved buffer memory.
Successful changed frames swap buffer pointers, unchanged frames do not
increment the redraw revision; failed copy never alters displayed pixels.
Game-only redraws recompose only the 19,200-pixel canvas rather than the
whole app content. Actual FPS and physical hardware are not benchmarked.
Apply desktop_game.patch for the initial integration and
game_optimization.patch for this revision's desktop changes.

## Verification

Host graphics regression: 18 tests. Separate renderer tests verify depth,
near-plane and viewport clipping, opaque triangle rasterization and cube
rotation. Physics tests include 10,000 deterministic steps, bounds and
extreme integer inputs. Kernel adapter unit tests cover ownership, lazy
allocation/release, rate limit, identical frames, and atomic failed copies.

ALTOS QEMU integration scenario, on the full ALTOS checkout:

    python tests/test_qemu_graphics.py --system-apps --game3d

Uses a prebuilt GAME3D.ALT package from the game3d.c example.
GPU acceleration, general 3D game middleware, Vulkan/OpenGL/DirectX,
existing Windows/Linux game binaries and general physics are not yet
supported.
