# VOID Framework (`v0.1.0-beta`)

*Read in other languages: [Français](README.fr.md)*

**VOID** is a deterministic, low-level Platform Abstraction Layer (PAL) written in strict **C17** and distributed under the **LGPL-3.0** license. Built as the native foundation for the **SOUL** engine, VOID enforces a zero-allocation runtime model, an opaque C17 ABI (`extern "C"`), and strict isolation from OS specifics and third-party backends.

## 1. Philosophy & Architectural Guarantees

VOID draws a hard boundary between engine/application logic and the operating system:

* **Zero Runtime `malloc`/`free`:** All allocations come from a single OS virtual memory reservation subdivided into deterministic, spinlock-protected linear arenas (`VoidArena`).
* **Opaque C17 ABI:** Every handle (`VoidArena`, `VoidWindow`, `VoidTexture`, `VoidSound`, `VoidMusic`) is exposed behind a clean `VOID_API` boundary (`void.h`) without leaking OS or backend headers (`SDL2`, Win32, POSIX) to downstream C17/C++20 code.
* **Relocatable by Design:** Every release ships with a lightweight native launcher stub (`VOID_Launcher`) at the root that resolves its own directory, sets the working directory, supports `.ini` target/argument overrides, and forwards execution to `bin/`.

## 2. Architecture & Technical Specifics (`src/` — 16 Files)

Rather than wrapping OS/SDL calls one-to-one, each subsystem enforces specific design choices tailored for Data-Oriented Design (DOD) and real-time applications:

### Memory Arenas (`memory.c`)
* **Single OS Reservation:** Reserves one contiguous virtual memory block (`VirtualAlloc` on Windows, `mmap` on POSIX) as `ROOT_MASTER`, then carves up to 16 registered sub-arenas (`void_arena_suballoc`)—each guarded by its own atomic spinlock.
* **$O(1)$ Lifecycles:** Supports instant full resets (`void_arena_reset`) and nested scoped rollbacks (`VoidScope` via `void_arena_push` / `void_arena_pop`). Passing `NULL` automatically targets the active default arena (`void_memory_set_default_arena`).
* **Zero-Copy Stack Tricks & Telemetry:** `void_arena_realloc` grows or shrinks in place without copying when the block sits at the top of the arena; `void_arena_memmove` promotes data across arenas and rewinds the source offset if it was the top allocation. Includes arena string utilities (`strdup`, `strndup`, `sprintf`) and live IEC base-2 telemetry (`B`, `KiB`, `MiB`, `GiB`).

### Zero-Alloc Vector Geometry & 2D Rendering (`gfx.c`, `render.c`, `texture.c`)
* **Net 0 B Vector Tessellation (`gfx.c`):** Hardware-accelerated 2D shapes (circles, ellipses, rings, pie wedges, capsules, rounded rectangles, thick lines, quadratic Bézier curves, regular polygons, textured quads) allocate temporary vertex/index buffers inside a `VoidScope` and pop them immediately after submission. Adaptive tessellation scales segment counts dynamically with radius (clamped 16–256).
* **Concave Polygon Triangulation (`gfx.c`):** Automatically detects polygon convexity; convex shapes take a fast triangle-fan path, while concave shapes are triangulated on the fly via **Ear Clipping** with winding-order normalization.
* **VRAM, FBOs & Premultiplied Alpha (`texture.c`, `render.c`):** Opaque `VoidTexture` handles store cached dimensions in the arena and support disk or memory loading (`void_texture_load_from_memory`), RGBA32 streaming pixel uploads (`update` / `update_rect`), off-screen FBO render targets (`void_texture_create_target` / `void_window_set_render_target`), per-texture filtering (`NEAREST`, `LINEAR`, `BEST`), logical canvas scaling, and custom premultiplied alpha blend modes (`VOID_BLEND_PREMULTIPLIED`, `VOID_BLEND_ADD_PREMULTIPLIED`).

### Lock-Free Logging & Interactive Terminal (`log.c`)
* **Allocation-Free Ring Buffer:** 1024-entry lock-free MPSC ring buffer (`256`-byte messages) tagged with high-resolution ticks, thread IDs, and 6 severity levels (`DEET`, `INFO`, `OK`, `WARN`, `ERROR!`, `FATAL!`).
* **Session Headers & Auto-Rotation:** Writes structured session headers (app name, framework version, Git commit, build mode, C standard, compiler, OS/arch, CPU cores, PID), rotates files automatically at `1 MiB`, prunes old logs (`max_files`, default 10), and supports hidden log directories (`.logs` on POSIX, `FILE_ATTRIBUTE_HIDDEN` on Windows).
* **Prompt-Safe Non-Blocking Console:** `void_console_enable_input` / `void_console_poll_line` read terminal commands asynchronously (`termios` + `poll` on POSIX, Console Input API on Windows). `void_log_flush()` automatically clears and redraws the live `> ` prompt line so background logs never corrupt user typing.

### Relocatable Launcher Stub (`launcher.c`)
* **Self-Locating Entry Point:** Resolves its own executable path (`GetModuleFileNameA` / `/proc/self/exe`), sets the working directory to the distribution root, and launches `bin/<target>`.
* **Zero-Code Override (`.ini`):** By default, strips `_Launcher` and `.exe` from its filename to deduce the binary name in `bin/`. If `<StubName>.ini` (priority) or `launcher.ini` (fallback) exists beside the stub, it overrides the target binary and prepends default arguments before forwarding user CLI flags:
  ```ini
  # Example: DroneWarfare.ini (beside a renamed DroneWarfare launcher)
  target = SOUL
  args = --module bin/libdrone_warfare.so
  ```

### Native File I/O & Hot-Reload Foundation (`file.c`, `library.c`)
* **Direct OS Syscalls (`file.c`):** Bypasses `stdio` buffering with `CreateFileA`/`ReadFile`/`WriteFile` (Windows) and `open(O_CLOEXEC)`/`read`/`write` (POSIX). `void_file_read` allocates directly into the default arena with a trailing `'\0'` and rolls back via `VoidScope` on read failure.
* **Hot-Reload Primitives (`file.c`, `library.c`):** Combines nanosecond-resolution `void_file_get_mtime`, 16 KiB buffered `void_file_copy` (for shadow-copying unlocked binaries), and cross-platform dynamic loading (`LoadLibraryA`/`dlopen`) to support live gameplay module/shard hot-reloading.

### Windowing & Human Interface Devices (`window.c`, `input.c`)
* **HighDPI Windowing (`window.c`):** Bitmask-driven window and renderer creation, runtime setters/getters (desktop fullscreen, borderless, resizable, mouse grab, minimize/maximize, cursor visibility), and per-frame `void_window_was_resized` detection.
* **Edge-Triggered HID (`input.c`):** Unified `pressed`, `just_pressed`, and `just_released` queries for keyboard, mouse, and up to **4 hot-pluggable gamepads** with scaled deadzones (default `0.15`) and haptic rumble. Mouse coordinates are automatically mapped to logical canvas space (`SDL_RenderWindowToLogical`), alongside precise scroll wheel accumulation and a per-frame UTF-8 text input buffer.

### System, Time, Concurrency & Spatial Audio (`core.c`, `time.c`, `thread.c`, `audio.c`)
* **System & Time (`core.c`, `time.c`):** Logical CPU core detection (`void_get_core_count`), 64-bit OS kernel entropy (`BCryptGenRandom` / `/dev/urandom`), high-resolution monotonic ticks/counters, and backend delta-time.
* **Concurrency (`thread.c`):** Detached worker threads, thread IDs, sleep, hardware spinlock backoff (`void_processor_pause`), and lock-free 32-bit atomic operations (`load`, `store`, `increment`, `decrement`, `compare`).
* **32-Channel Spatial Audio (`audio.c`):** Multi-codec playback (`WAV`, `FLAC`, `MOD`, `MP3`, `OGG`) with per-channel volume, master volume, music controls, and real-time 2D spatialization (360° angle panning and distance attenuation).

## 3. Supported Platforms & Build Profiles

VOID uses a profile-based build system (`legacy` vs `enhanced`) to balance broad OS compatibility with modern runtimes from a single `Makefile`.

| Target OS | Architectures | `legacy` Profile | `enhanced` Profile | Toolchain |
| :--- | :--- | :--- | :--- | :--- |
| **Linux** | `x86_64`, `x86` | `glibc 2.17` | `glibc 2.31+` | GCC |
| **Windows** | `x86_64`, `x86` | `msvcrt` | `ucrt` | MinGW-w64 GCC |

Pre-compiled dependencies (`SDL2`, `SDL2_image`, `SDL2_mixer`) are resolved automatically from `vendor/lib/<triplet>/`.

## 4. Building, Running & Packaging

### Build Variables

| Variable | Values | Default | Description |
| :--- | :--- | :--- | :--- |
| `OS` | `linux`, `windows` | Host OS | Target operating system. |
| `ARCH` | `x86_64`, `x86` | Host Arch | Target CPU architecture. |
| `MODE` | `debug`, `release` | `debug` | Debug (`-Og -g`, console) or hardened Release (`-O2`, PIE, RELRO, stack protection, `-mwindows`). |
| `TAG` | `legacy`, `enhanced`, *(custom)* | *(none)* | Build profile suffix; selects `glibc 2.17` / `2.31` on Linux and isolates output directories. |
| `GLIBC` | e.g., `2.17`, `2.31` | *(from `TAG`)* | Explicit `glibc` vendor triplet override on Linux. |
| `RUNTIME` | `msvcrt`, `ucrt` | `msvcrt` | Windows C runtime selection (`x86_64`). |
| `ARGS` | Test flags | *(none)* | Arguments forwarded to the executable by `make run`. |

### Common Commands

```bash
# Inspect resolved toolchain, directories, and flags
make info

# Build executable, shared library (libVOID.so / VOID.dll), and stub launcher
make all

# Build only the shared library or the stub launcher
make lib
make stub

# Cross-compile for Windows x86_64 (UCRT) in release mode from Linux
make OS=windows ARCH=x86_64 RUNTIME=ucrt TAG=enhanced MODE=release all

# Build Linux x86_64 targeting the legacy profile (glibc 2.17)
make OS=linux ARCH=x86_64 TAG=legacy MODE=release all

# Run the built binary (automatically uses Wine when cross-compiling Windows on Linux)
make run
make run ARGS="all"

# Create a self-contained release folder and .zip / .tar.gz archives in dist/
make release

# Cleanup targets
make clean      # Remove objects/deps for current target & mode
make fclean     # Remove entire build tree for current target
make distclean  # Remove dist/ archives
make purge      # Remove both build/ and dist/
```

### Built-in Test Suite & Sandbox

The test executable (`src/main.c`) accepts individual subsystem test flags or launches the interactive sandbox by default:

```bash
./build/linux-x86_64/bin/VOID [system] [memory] [file] [thread] [render] [all]
```

### Distribution Layout (`make release`)

```text
dist/VOID-0.1.0-beta-<os>-<arch>[-<tag>]/
├── VOID_Launcher[.exe]   # Relocatable entry point (sets CWD, reads .ini, launches bin/)
├── bin/
│   ├── VOID[.exe]        # Main binary
│   └── *.dll             # (Windows) VOID.dll and runtime dependencies
├── lib/
│   ├── libVOID.so        # (Linux) Shared library and vendor .so files
│   └── libVOID.dll.a     # (Windows) Import library for linking
├── include/              # Public C17 headers (void.h, voiddef.h)
├── assets/               # Runtime assets (if present)
└── README.md
```

## 5. Minimal Quickstart (C17)

```c
#include "void.h"

int main(void) {
    if (!void_init()) return -1;

    VoidArena *root  = void_memory_init(64 * MiB);
    VoidArena *frame = void_arena_suballoc(root, "FRAME", 4 * MiB);

    VoidWindow *window = void_window_create(
        "VOID Quickstart",
        VOID_WINDOWPOS_CENTERED, VOID_WINDOWPOS_CENTERED,
        1280, 720,
        VOID_WINDOW_SHOWN | VOID_WINDOW_RESIZABLE,
        VOID_RENDER_ACCELERATED | VOID_RENDER_PRESENTVSYNC
    );

    void_memory_set_default_arena(frame);

    while (void_window_is_running(window)) {
        void_window_poll_events(window);
        if (void_window_should_close(window) || void_input_is_key_just_pressed(VOID_KEY_ESCAPE)) {
            void_window_close(window);
        }

        void_render_clear(window, 18, 18, 24, 255);
        void_gfx_draw_circle(window, 640.0f, 360.0f, 80.0f, 80, 200, 255, 255, true);
        void_render_present(window);

        void_log_flush();
        void_arena_reset(frame); // O(1) per-frame cleanup
    }

    void_memory_set_default_arena(NULL);
    void_window_destroy(window);
    void_exit();
    return 0;
}
```

## 6. Development Roadmap

### `v0.1.x` — PAL Consolidation & ARM64 Foundations *(Current Branch)*

* [x] Strict C17 micro-kernel, hierarchical/scoped virtual memory arenas (`VoidArena` / `VoidScope`), and lock-free ring-buffer logger with file rotation & prompt-safe non-blocking terminal input.
* [x] Windowing, 2D rendering, FBO targets, zero-allocation vector geometry (`gfx.c`), logical-resolution input, 4-player gamepads, and 32-channel spatial audio.
* [x] Native file I/O (`mtime`, copy, arena read), dynamic library hot-reloading, 64-bit hardware entropy, and relocatable `VOID_Launcher` stub with `.ini` override support.
* [x] Multi-profile GCC / MinGW-w64 build system (`legacy` / `enhanced`) for Linux & Windows (`x86_64`, `x86`) with automated release packaging.
* [ ] **Linux `arm64` support** via GCC cross-compilation integrated into the `Makefile` and profile system.
* [ ] **Windows `arm64` support** (via MinGW-w64 GCC as toolchain support matures).

### `v0.2.0` — Native OpenGL Stack, Typography & Clang Integration *(Next Major)*

* [ ] **Migration from SDL2 to a Native OpenGL Stack:** Replace `SDL2`, `SDL2_image`, and `SDL2_mixer` with a lower-level stack (**OpenGL**, **GLFW**, **GLAD**, **OpenAL**) to unlock programmable GLSL shaders, VBO/VAO batching, and full rendering control.
* [ ] **Native Typography (`FreeType`):** Introduce **FreeType** for high-quality vector font rasterization and glyph atlas generation.
* [ ] **Clang/LLVM Integration:** Add first-class Clang/LLVM support alongside GCC to broaden cross-compilation across desktop, mobile, web, and console targets.
* [ ] **Build System Evolution (`CMake`):** Introduce **CMake** (alongside or replacing the `Makefile`) for seamless downstream integration with **SOUL** and modern IDEs.

### Long-Term Horizon

* [ ] **Modular `*.void` Architecture:** Split into a minimal `void-core` kernel and hot-swappable modules (`gfx.void`, `audio.void`, `input.void`, `net.void`).
* [ ] **Binary Asset Containers (`assets.void`):** Memory-mapped, aligned asset packs for zero-overhead streaming into VRAM and audio buffers.
* [ ] **Multi-Backend RHI & Extended Targets:** Abstract the rendering layer to support **Vulkan**, **DirectX 11/12**, and **Metal**, expanding portability to **macOS / iOS**, **Android**, **WebAssembly**, and console platforms.

## 7. License

The **VOID** framework is distributed under the **GNU Lesser General Public License v3.0 (LGPL-3.0)**.