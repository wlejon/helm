# helm

[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)

Standalone desktop environment shell and desktop app runtime for the [bro ecosystem](https://github.com/wlejon/bro).

Built on `libbro` (`bro_engine`, `bro_bronze_host`, `bronze`), `helm` owns the desktop substrate APIs (`bro.{apps,vfs,thumb,cred,sys,portal,clip,mpris,pulse,conf,keys,decor,ime}`) and launches both the desktop shell and [helmapps](https://github.com/wlejon/helmapps).

## Shell Surfaces

Helm keeps one slim bar along the bottom edge, leaving everything else between you and your windows:

- **Left island (Spaces)** — Launcher mark, workspaces, and focused app; morphs into a live miniature overview of every workspace and window.
- **Center island (Clock & Notifications)** — Clock, unread count, and live activities (`helm.activities`); morphs into the calendar and notification center with rising toasts.
- **Right island (Status & Quick Settings)** — System tray and status; morphs into Quick Settings (audio, brightness, Wi-Fi, Bluetooth, night light, DND, media, power) and the OSD.
- **Overlays & frames** — Searchable launcher (apps, settings, calculator, actions, clipboard), `Alt+Tab` switcher, `bro.cred` lock screen, and borderless maximized windows with top-right corner controls (`Super+.`).
- **Deep Glass Settings** — Searchable settings window (`Super+,`) controlling real system state across Appearance, Sound, Network, Bluetooth, Displays, Notifications, Power, Keyboard, Default Apps, App Permissions, and About.

See [docs/design.md](docs/design.md) for the full Deep Glass design system, motion rules, window behavior, and Settings reference.

## Architecture Highlights

- **Embedded desktop libs (`libs/`)** — C++ desktop modules (`brovfs`, `brosys`, `broapps`, `brothumb`, `brocred`, `broportal`, `broclip`, `brompris`, `bropulse`) bound into Bronze JS via `src/desktop/`.
- **Web-stack shell UI (`ui/`)** — HTML5, CSS Level 5 with Oklch tokens (`htmlayout`), and modular ES JavaScript running in Bronze.
- **Host-managed permissions** — `src/main.cpp` grants the shell UI full host capabilities, while launched apps run sandboxed under their own `bro.json` grants and prompt through `ui/js/permission_prompt.js`.

## Building

Requires CMake 3.24+, Ninja, and a C++20 compiler (GCC 12+, Clang 16+, or MSVC 2022). `bro` is resolved automatically from `../bro` when present, or fetched at configure time via `cmake/bro_deps.cmake`.

```bash
cmake -B build -G Ninja
ninja -C build
```

## Running

```bash
./build/helm --windowed           # run inside an existing desktop session
./build/helm --drm                # run bare-metal on Linux DRM/KMS
./build/helm --drm --remote       # host the screen over broremote
./build/helm <app-dir | app-id>   # launch a helm desktop app
```

Helm also supports running as the Windows Winlogon shell (`--shell`) and serves `bro-ctl` agent control over `$XDG_RUNTIME_DIR/bro-control/display.sock` under DRM. See [docs/architecture.md](docs/architecture.md) for platform modes, remote hosting, and `bro-ctl` commands.

## Testing

```bash
ctest --test-dir build --output-on-failure
```

Individual headless tests run via `./build/helm-headless ui/ tests/test_shell_boot.js`. Point `XDG_CONFIG_HOME` and `HELM_CONFIG_DIR` (plus `APPDATA` on Windows) at scratch directories when running outside `ctest`; see [docs/architecture.md](docs/architecture.md#headless-testing).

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

- [Design & Shell Surfaces](docs/design.md) — Bar islands, Deep Glass tokens, borderless maximize, Settings pages, and live activities.
- [Architecture & Runtime](docs/architecture.md) — Source tree, embedded desktop libs, permissions and prompt, Windows shell, remote hosting, testing, `bro-ctl`, and hotkeys.
- [bro Ecosystem Index](https://github.com/wlejon/bro/blob/main/docs/ecosystem.md) — Repositories and dependency graph.

## License

MIT License. See [LICENSE](LICENSE) for details.
