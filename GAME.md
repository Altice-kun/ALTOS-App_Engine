# ALTOS 2D / software 3D / physics previews

The standalone SDK retains the sample sources and headers; these are not a game engine or a substitute for the ALTOS kernel. Use a current ALTOS release with the matching game canvas ABI.

~~~sh
python tools/app_engine.py new paddle --language c --id PADDLE
python -c "import shutil; shutil.copyfile('programs/alang/examples/game.c','paddle/main.c')"
python tools/app_engine.py export-source paddle PADDLE
~~~

Copy PADDLE to the ALTOS host-side System Apps directory and start ALTOS with python build.py run. Approve the new app's hash with ALTOSecurity if needed, then launch it from Start. A/D, left/right, or clicks move the paddle; Q exits. The same workflow with game3d.c provides the cube and physics demo. The earlier game/game3d template names are not used; these are ordinary C projects.

- 2D: altos_game.h provides a bounded 160×120 software canvas, monotonic ticks, and foreground keyboard/pointer events. The kernel must grant canvas access; the hardware framebuffer is not exposed.
- Software 3D: altos_3d.h provides a fixed-point perspective renderer, clipping, opaque triangles and a caller-owned depth buffer. No GPU acceleration.
- Physics: altos_physics.h implements a fixed-step Q16.16 AABB enclosure with restitution, not general rigid-body, mesh, or constraint simulation.

In addition to ALTOS app builds, the SDK provides host-only C regressions for the 3D renderer and primitive physics. The SDK does not include the kernel, its historical patches, or the ALTOS GUI QEMU harness.

~~~sh
clang tests/test_3d_engine.c -o 3d-test
clang tests/test_physics_engine.c -o physics-test
~~~

Run the resulting host test programs. Direct app builds remain optional and produce APP.ELF; the historical .ALT wrapper is not supported.
