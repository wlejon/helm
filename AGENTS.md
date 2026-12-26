# AGENTS.md

Guidance for agents working in **helm**: the standalone desktop environment shell and sandboxed app runtime for the [bro ecosystem](https://github.com/wlejon/bro), hosting [helmapps](../helmapps) and other desktop apps.

## Architecture & Layout

| Path | Contents |
|---|---|
| `src/main.cpp` | Shell (`--windowed`, `--drm`, `--shell`, `--remote[=NAME]`) and sandboxed app launcher (`helm <app>`, `helm --install`, `--permissions`, etc.) |
| `src/headless_main.cpp` | `helm-headless` test runner with desktop APIs mounted |
| `src/desktop/` | `helm_desktop` static library: host hooks (`desktop_host.cpp`, `host_conf_hooks.cpp`), CMake wiring for `libs/`, and compiled Bronze JS modules in `src/desktop/js/` (`conf.js`, `decor.js`, `keys.js`, `ime.js`) |
| `libs/` | Embedded C++20 desktop substrate libraries (`broapps`, `broclip`, `brocred`, `brompris`, `broportal`, `bropulse`, `brosys`, `brothumb`, `brovfs`) and their Bronze JS bindings (`bro.<name>`) |
| `ui/` | Shell UI (HTML5, Oklch CSS, ES modules in `ui/js/`, Settings in `ui/js/settings/`) |
| `tests/` | Headless shell tests (`test_*.js`) and desktop API tests (`tests/desktop/*/test_*.js`) |
| `cmake/bro_deps.cmake` | Dependency resolution for `bro` (and `brodbus` on Linux) |
| `scripts/` | OS/VM provisioning helpers (`setup-helm-arch.sh`, `setup-helm-user.ps1`, `create-arch-vm.ps1`) and `sync-desktop-libs.sh` |

- **Permissions boundary:** `src/main.cpp` grants the shell UI (`ui/`) full host capabilities (`shell`, `compositor`, `seat`, `cred`, `portal`, `permissions`, etc.). Apps launched via `helm <app>` receive none of these; they run sandboxed under their own `bro.json` grants and prompt through `ui/js/permission_prompt.js`.
- **Desktop APIs:** `bro.{apps,vfs,thumb,cred,sys,portal,clip,mpris,pulse,conf,keys,decor,ime}` live in this repo (`libs/` and `src/desktop/js/`), not in `../bro`. Keep `libs/<lib>/{include,src,tests}` in sync with standalone sibling `../<lib>` repos using `scripts/sync-desktop-libs.sh --check` (also enforced by CTest `desktop-libs-sync-check` when sibling checkouts are present).

## Building

- **Linux / macOS (fast, links prebuilt `bro::libbro`):**
  ```bash
  cmake -B build-release -G Ninja -DCMAKE_BUILD_TYPE=Release -Dbro_DIR=../bro/build-release
  cmake --build build-release --parallel 4
  ```
  Linking `bro::libbro` lets `helm` and installed apps share one copy of the engine library.
- **Subproject build (Linux/macOS without `-Dbro_DIR`, or `-DHELM_STATIC_ENGINE=ON`):** builds `../bro` as a subproject; `-DHELM_STATIC_ENGINE=ON` links static engine libraries everywhere.
- **Windows (MSVC):** `libbro.dll` exports only C entry points, so Windows builds `../bro` as a subproject and links static engine libraries:
  ```bash
  cmake -B build -DVCPKG_TARGET_TRIPLET=x64-windows
  cmake --build build --config Release --parallel 4
  ```
- **Desktop JS PGO (`src/desktop/js/`):** pass `-DHELM_JS_HARVEST_DIR=<dir>` to collect `.tfb` feedback profiles or `-DHELM_JS_PROFILE_DIR=<dir>` to feed profiles into `bronze build` (checked-in `src/desktop/js/profiles/*.tfb` are used automatically when present).

## Runtime & AOT

- On shell startup, `helm` caches ahead-of-time compiled UI modules in `<configDir>/ui.aot` and rebuilds them via `helm-headless --no-gpu --shell-grants`. Set `HELM_NO_AOT=1` to disable AOT caching when iterating on `ui/`.
- App management commands: `helm --install <app-dir> [--link] [--system] [--exec <helm>] [--no-exe]`, `--uninstall`, `--list-apps`, `--permissions`, `--grant-app`, `--revoke-app`, `--dev-mode`.

## Testing

```bash
ctest --test-dir build-release --output-on-failure
```

CTest runs four groups:
- `ui-*`: headless shell UI tests (`tests/test_*.js`)
- `desktop-*`: desktop API and module tests (`tests/desktop/*/test_*.js`)
- `bronze-check`: static verification of `ui/js/shell.js` when `bronze` is available
- `desktop-libs-sync-check`: on Unix, verifies `libs/<lib>/{include,src,tests}` matches sibling `../<lib>` checkouts via `scripts/sync-desktop-libs.sh --check --skip-if-missing`

Tests exit `77` when an optional OS prerequisite is absent (reported as skipped by CTest). When running `helm-headless` manually outside CTest, always isolate config/state so real user settings are untouched:

```bash
HELM_CONFIG_DIR=/tmp/helm-cfg XDG_CONFIG_HOME=/tmp/helm-cfg/xdg \
  BRO_APP_HOME=/tmp/helm-cfg/home \
  ./build-release/helm-headless ui/ tests/test_shell_boot.js
```
(Also set `APPDATA` on Windows.) Tests driving Settings must call `helm.settingsUi.stubWrites()` first.

## Conventions

- **Keep all source and doc files strictly under 1,000 lines.** Split large modules by responsibility.
- **Real OS/system checks:** desktop libraries and tests use real system backends or isolated private fixtures (private `dbus-daemon`, scratch dirs); never fake production state.
- Edit engine code in `../bro` and desktop apps in `../helmapps`, never under build `_deps/`.
