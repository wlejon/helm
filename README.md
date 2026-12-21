# helm

[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)

Standalone desktop environment shell and desktop app runtime for the [bro ecosystem](https://github.com/wlejon/bro).

Built on `libbro` (`bro_engine`, `bro_bronze_host`, `bronze`), `helm` owns the desktop substrate APIs (`bro.{apps,vfs,thumb,cred,sys,portal,clip,mpris,pulse,conf,keys,decor,ime}`) and launches both the desktop shell and [helmapps](https://github.com/wlejon/helmapps).

## Shell Surfaces

Helm keeps one slim bar along the bottom edge, leaving everything else between you and your windows:

- **Left island (Spaces):** Launcher mark, workspaces, and focused app; morphs into a live miniature overview of every workspace and window.
- **Center island (Clock & Notifications):** Clock, unread count, and live activities (`helm.activities`); morphs into the calendar and notification center with rising toasts.
- **Right island (Status & Quick Settings):** System tray and status; morphs into Quick Settings (audio, brightness, Wi-Fi, Bluetooth, night light, DND, media, power) and the OSD.
- **Overlays & frames:** Searchable launcher (apps, settings, files, calculator, actions, clipboard), `Alt+Tab` switcher, `bro.cred` lock screen, and borderless maximized windows with top-right corner controls (`Super+.`).
- **Settings:** Searchable settings window (`Super+,`) controlling real system state across Appearance, Sound, Network, Bluetooth, Displays, Notifications, Power, Keyboard, Default Apps, App Permissions, and About.

See [docs/design.md](docs/design.md) for the Atelier design tokens, motion rules, window behavior, and Settings reference.

## Architecture Highlights

- **Embedded desktop libs (`libs/` & `src/desktop/`):** Each C++ desktop module (`brovfs`, `brosys`, `broapps`, `brothumb`, `brocred`, `broportal`, `broclip`, `brompris`, `bropulse`) owns its `<name>_api` binding in `libs/<name>/src/api/`, paired with compiled Bronze JS modules (`conf`, `decor`, `keys`, `ime` in `src/desktop/js/`) and mounted onto `bro.*` by `src/desktop/desktop_host.cpp`.
- **Web-stack shell UI (`ui/`):** HTML5, CSS Level 5 with Oklch tokens (`htmlayout`), and modular ES JavaScript running in Bronze.
- **Host-managed permissions:** `src/main.cpp` grants the shell UI full host capabilities, while launched apps run sandboxed under their own `bro.json` grants and prompt through `ui/js/permission_prompt.js`.

## Building

Requires CMake 3.24+, Ninja (or MSVC 2022 on Windows), and a C++20 compiler (GCC 12+, Clang 16+, or MSVC 2022). `bro` is resolved from `../bro` when present, or fetched at configure time via `cmake/bro_deps.cmake`.

```bash
# Linux / macOS: fast build linking a prebuilt bro::libbro (recommended)
cmake -B build-release -G Ninja -DCMAKE_BUILD_TYPE=Release -Dbro_DIR=../bro/build-release
cmake --build build-release --parallel 4

# Linux / macOS: subproject build (builds bro inline; add -DHELM_STATIC_ENGINE=ON for static linking)
cmake -B build-release -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-release --parallel 4

# Windows (MSVC: links static engine libraries via subproject build)
cmake -B build -DVCPKG_TARGET_TRIPLET=x64-windows
cmake --build build --config Release --parallel 4
```

Optional CMake cache variables for `src/desktop/js/` PGO builds: `-DHELM_JS_HARVEST_DIR=<dir>` (harvest `.tfb` profiles) and `-DHELM_JS_PROFILE_DIR=<dir>` (apply `.tfb` profiles).

## Running

```bash
./build-release/helm --windowed           # run inside an existing desktop session
./build-release/helm --drm                # run bare-metal on Linux DRM/KMS
./build-release/helm --drm --remote       # host the screen over broremote
./build-release/helm <app-dir | app-id>   # launch a sandboxed helm desktop app
./build-release/helm --install <app-dir> [--link] [--system] [--exec <helm>] [--no-exe]  # install a desktop app
./build-release/helm --uninstall <app-id> | --list-apps | --permissions [<app>] | --grant-app | --revoke-app | --reset-app | --dev-mode
```

The shell caches AOT-compiled UI modules in `<configDir>/ui.aot` (set `HELM_NO_AOT=1` to bypass). Helm also supports running as the Windows Winlogon shell (`--shell`) and serves `bro-ctl` agent control over `$XDG_RUNTIME_DIR/bro-control/display.sock` under DRM. See [docs/architecture.md](docs/architecture.md) for platform modes, remote hosting, and `bro-ctl` commands.

## Testing

```bash
ctest --test-dir build-release --output-on-failure
```

CTest runs `ui-*` shell UI tests, `desktop-*` desktop API/module tests, `bronze-check`, and (on Unix) `desktop-libs-sync-check`. Individual headless shell tests run via `./build-release/helm-headless ui/ tests/test_shell_boot.js`, and individual desktop API tests run via `./build-release/helm-headless --grant <caps> tests/desktop/test_app tests/desktop/<group>/test_<name>.js`. Point `XDG_CONFIG_HOME`, `XDG_DATA_HOME`, `HELM_CONFIG_DIR`, and `BRO_APP_HOME` (plus `APPDATA` on Windows) at scratch directories when running outside `ctest`; see [docs/architecture.md](docs/architecture.md#headless-testing).

## Common Shortcuts

| Shortcut | Action |
|----------|--------|
| `Super` / `Ctrl+Space` | Toggle launcher |
| `Super+W` / `Super+N` / `Super+S` | Spaces / Notifications / Quick Settings |
| `Super+,` / `Super+V` | Settings / Clipboard history |
| `Super+L` | Lock screen |
| `Super+Arrows` / `Super+.` | Snap or maximize / borderless window controls |
| `Alt+Tab` / `Super+Q` | Switch window / close focused window |
| `Escape` | Close the open menu, Settings, launcher, or panel |

Full shortcut table and global hotkey routing details live in [docs/architecture.md](docs/architecture.md#keyboard-shortcuts).

## Documentation

- [AGENTS.md](AGENTS.md): Developer and agent guide: builds, AOT, testing, and conventions.
- [Design & Shell Surfaces](docs/design.md): Bar islands, Atelier design tokens, borderless maximize, Settings pages, and live activities.
- [Architecture & Runtime](docs/architecture.md): Source tree, embedded desktop libs, permissions and prompt, Windows shell, remote hosting, testing, `bro-ctl`, and hotkeys.
- [bro Ecosystem Index](https://github.com/wlejon/bro/blob/main/docs/ecosystem.md): Repositories and dependency graph.

## License

MIT License. See [LICENSE](LICENSE) for details.
