# Helm Architecture, Runtime & Reference

Helm is a standalone executable linking `libbro` (`bro_engine`, `bro_bronze_host`, `bronze`) with its shell UI authored in HTML5, CSS (Level 5 Cascade, Oklch tokens, Flexbox/Grid via htmlayout), and JavaScript (Bronze runtime). It owns the desktop substrate APIs (`bro.{apps,vfs,thumb,cred,sys,portal,clip,mpris,pulse,conf,keys,decor,ime}`) and launches both the desktop shell and `helmapps`.

## Repository Layout

```text
helm/
├── AGENTS.md               # Developer and agent guide
├── CMakeLists.txt          # Build configuration (prebuilt bro::libbro or subproject build)
├── README.md               # Quick overview and getting started
├── cmake/
│   └── bro_deps.cmake      # bro_dependency() resolution for bro and brodbus
├── docs/                   # Design, architecture, and reference documentation
├── scripts/                # Provisioning helpers (setup-helm-arch.sh, setup-helm-user.ps1,
│                           # create-arch-vm.ps1) and sync-desktop-libs.sh
├── src/
│   ├── main.cpp            # Shell & desktop app runtime entry point, CLI parser, ui.aot caching
│   ├── headless_main.cpp   # Headless desktop shell & app test runner driver
│   ├── desktop/            # Desktop host layer (helm_desktop: libs/ + 4 Bronze JS modules + host hooks)
│   ├── paths.h             # Filesystem & config path resolution
│   └── paths.cpp
├── libs/                   # Embedded desktop C++ libraries (brovfs, brosys, broapps,
│                           # brothumb, brocred, broportal, broclip, brompris, bropulse)
├── ui/
│   ├── bro.json            # The UI's manifest (its grants come from the helm executable)
│   ├── index.html          # Shell DOM: wallpaper, window frames, the bar, panels, overlays
│   ├── css/
│   │   ├── tokens.css      # Atelier glass tokens: accent, surfaces, type, space, motion
│   │   ├── base.css        # Reset and shared controls: buttons, sliders, switches, rows, menus
│   │   ├── islands.css     # The bottom bar and its islands, live activity, hint pill, wallpaper layer
│   │   ├── panels.css      # Morphing panels: quick settings, clock panel, spaces, now playing
│   │   ├── notify.css      # Toasts, notification cards, OSD
│   │   ├── launcher.css    # Launcher
│   │   ├── switcher.css    # Alt+Tab window switcher
│   │   ├── frames.css      # Window frames, borderless corner controls, snap preview
│   │   ├── prompt.css      # The permission prompt
│   │   ├── lock.css        # Lock screen
│   │   ├── settings.css    # Settings window, sidebar, search and shared rows/widgets
│   │   └── settings-pages.css # Settings: the parts one page draws
│   ├── fonts/              # Bundled Inter font weights (Regular, Medium, SemiBold, Bold)
│   └── js/
│       ├── shell.js        # Builds every surface, hotkeys, Settings hook, edges, window.helm
│       ├── hotkeys.js      # The one hotkey table: shell keys, native grabs, Keyboard page
│       ├── morph.js        # Shared-element morphs and the one-open-panel manager
│       ├── islands.js      # The bar's three islands
│       ├── activities.js   # Live activities shown in the clock island
│       ├── agents.js       # Agent inbox traffic surface (bro.inbox / bro-ctl ask)
│       ├── spaces.js       # Workspaces overview (left island's panel)
│       ├── quicksettings.js# Quick settings (right island's panel)
│       ├── calendar.js     # Calendar and notification center (center island's panel)
│       ├── notify.js       # Notification server, toasts, history (bro.sys.notifications)
│       ├── osd.js          # Volume / brightness OSD, stretched out of the status island
│       ├── launcher.js     # Launcher: grid, search, calculator, actions, clipboard
│       ├── file_catalog.js # Spotlight FileCatalogIndex for launcher (bro.table)
│       ├── frames.js       # Window frames, borderless corner controls (Super+.), snap preview
│       ├── switcher.js     # Alt+Tab window switcher
│       ├── lock.js         # Lock screen and password auth (bro.cred)
│       ├── permission_prompt.js # The system prompt for an app asking for a permission
│       ├── permissions.js  # Shared bro.permissions grant-store subscription fan-out
│       ├── portal.js       # XDG Desktop Portal backend (bro.portal)
│       ├── remote.js       # Remote screen hosting lifecycle (bro.remote, HELM_REMOTE)
│       ├── util.js         # DOM builder, app icons, time formatting
│       ├── icons.js        # Inline SVG icon set
│       ├── settings.js     # Shell preferences (bro.conf, helm.shell.*)
│       ├── wallpaper.js    # Gradient presets or an image
│       ├── controls.js     # Slider and switch widgets
│       ├── system.js       # Audio, network, Bluetooth, power, display (bro.sys / pulse)
│       ├── windows.js      # Windows and workspaces (bro.compositor)
│       ├── appdb.js        # App catalog, window-to-app matching, launching (bro.apps)
│       ├── media.js        # MPRIS controller and the now-playing card
│       ├── menus.js        # Context menus and tray DBusMenu menus
│       ├── calc.js         # Arithmetic evaluator for the launcher
│       └── settings/       # The Settings app
│           ├── app.js      # Window, morphs, sidebar, navigation, search UI
│           ├── backend.js  # Every system read and write the pages make, and stubWrites() for tests
│           ├── search.js   # Matching and ranking across pages
│           ├── widgets.js  # Sections, rows, toggles, sliders, confirm buttons, empty states
│           └── pages/      # appearance, sound, network, bluetooth, displays,
│                           # notifications, power, keyboard, apps, permissions, about
└── tests/
    ├── test_agents.js            # Agent inbox UI traffic
    ├── test_shell_boot.js        # Boot, islands, panels, launcher, Settings hook, hotkeys, live activities, lock fails closed
    ├── test_notifications.js     # Toasts, history, actions, Do Not Disturb, center panel
    ├── test_bar.js               # The bar's islands, spaces, Alt+Tab over stand-in windows
    ├── test_file_catalog.js      # Launcher FileCatalogIndex queries
    ├── test_frames.js            # Frames, borderless maximize and its corner controls, snapping, over real Wayland clients
    ├── test_settings.js          # Settings: open/close, navigation, search, launcher, missing APIs (writes stubbed)
    ├── test_permission_prompt.js # The permission prompt: allow, deny, queueing, an asker quitting, Escape
    ├── test_permissions.js       # Live grant-store changes and dev-mode indicator
    ├── test_portal.js            # XDG Desktop Portal integration
    ├── test_remote.js            # Remote screen hosting toggle and status
    ├── test_shell_role.js        # Overlays reach bro.compositor.setShellOverlay
    └── desktop/                  # Desktop API & module tests (apps, conf, cred, decor, ime, keys, portal, sys, thumb, vfs)
```

## Permissions and the Session Prompt

Helm is the desktop shell, and the `helm` executable is its host. `src/main.cpp` grants the shell UI every capability in bro's catalogue (see [Permissions in bro's docs/apps.md](https://github.com/wlejon/bro/blob/main/docs/apps.md)), including the host-only shell capabilities (`shell`, `compositor`, `seat`, `cred`, `portal`, `permissions`). `helm-headless` grants the same set so tests drive the UI as it actually runs. Where the UI is installed, its `bro.json`, and the environment decide nothing.

Key capabilities granted to the shell UI include:

- `bro.compositor`: Foreign toplevel management, window manipulation, and workspace policy.
- `bro.sys`: Power management, audio, network, Bluetooth, notification server, system tray, and process table.
- `bro.displays`: Output topology, resolution, refresh rate, and night light.
- `bro.cred`: Lock screen authentication and password verification.
- `bro.permissions`: Every app's grants for Settings > App Permissions (`ui/js/settings/pages/permissions.js`), plus dev mode status (shown in the bar while active).
- Files, network, and processes: Launching apps, reading the app catalog, and running the terminal.

Apps launched by `helm` receive none of these privileges: each runs under its own grants and prompts for what its `bro.json` declares.

### The Permission Prompt

When an app uses a capability the user has not decided, helm asks (`ui/js/permission_prompt.js`). Helm subscribes to `bro.permissions.on('request')`, registering itself as the session's prompt (see "The shell's prompts" in [bro's docs/apps.md](https://github.com/wlejon/bro/blob/main/docs/apps.md)) so apps ask helm instead of a native dialog (a Wayland-only session has none).

The prompt is a modal card over a dimmed desk, above everything except the lock screen. It shows the app's name, what it wants to do, what it was trying to do, its id and folder, and **Deny** / **Allow**:

- Focus starts on **Deny**. `Tab` and `Shift+Tab` move between buttons, `Enter` or `Space` activates one, and `Escape` denies.
- **Allow** is stored for that app and appears in Settings > App Permissions. **Deny** stores nothing: the app asks again when the user next tries. Settings > App Permissions can deny for good.
- Concurrent requests from multiple apps queue behind the active card (which displays the waiting count), and any request whose app quits or crashes is dismissed automatically.
- Helm only answers allow or deny; it never writes a grant for an app on that app's say-so.

## Platform Modes

### Build Modes, Dependency Resolution & AOT

- **Prebuilt `bro::libbro` (Linux / macOS, recommended):** Pass `-Dbro_DIR=../bro/build-release` to link `bro::libbro` from an existing `bro` build tree so `helm` and installed apps share one engine library.
- **Subproject build:** Without `-Dbro_DIR`, `bro` is declared via `bro_dependency()` (`cmake/bro_deps.cmake`), using a sibling `../bro` checkout or fetching `bro` at configure time (override with `-DFETCHCONTENT_SOURCE_DIR_BRO=<path>`).
- **Static engine / Windows:** On Windows (where `libbro.dll` exports only C entry points) or anywhere `-DHELM_STATIC_ENGINE=ON` is set, `helm` builds `bro` as a subproject and links `bro_engine`, `bro_bronze_host`, `bro_bronze_js`, and `bronze::runtime_shared`.
- **Desktop JS PGO (`src/desktop/js/`):** Pass `-DHELM_JS_HARVEST_DIR=<dir>` to emit `.tfb` profile files during build/test, or `-DHELM_JS_PROFILE_DIR=<dir>` to feed `.tfb` profiles into `bronze build` (checked-in `src/desktop/js/profiles/*.tfb` are used automatically when present).
- **Shell UI AOT cache (`ui.aot`):** At startup, `helm` loads AOT-compiled UI modules from `<configDir>/ui.aot` and rebuilds them via `helm-headless --no-gpu --shell-grants`. Set `HELM_NO_AOT=1` to disable AOT caching while developing `ui/`.
- **App installation (`helm --install`):** `helm --install <app-dir> [--link] [--system] [--exec <helm>] [--no-exe]` installs a desktop app bound to `helm`'s desktop runtime (alongside `--uninstall`, `--list-apps`, `--permissions`, `--grant-app`, `--revoke-app`, and `--dev-mode`).

### Windows Shell Mode

When running as the Windows shell (as an account's Winlogon shell in place of Explorer, via `--shell` or any start with no `Shell_TrayWnd` present), helm only sets bro's `EngineConfig::desktopShell`. Everything native is handled by `bro` and `brocompositor` through `bro.compositor`, just as on Linux:

- `bro` registers helm's window as the session's shell window and keeps it beneath application windows, raising it over them while a panel, the launcher, or Settings is open (`bro.compositor.setShellOverlay`).
- The bar's `reserveEdge` reserves the OS work area so maximized windows stop above it.
- `bro.sys` owns `Shell_TrayWnd` (the system tray).
- Global hotkeys see every key first through a low-level keyboard hook (`bro.window.hotkeyRouting === 'keyboard'`), so the Super tap and Win chords work. `Win+L` is the sole exception: Windows' secure desktop intercepts it before any hook and locks Windows directly.

### Remote Screen Hosting

Helm can host the screen for a remote viewer (helmapps' `remote` app in [helmapps](https://github.com/wlejon/helmapps); the host side is [broremote](https://github.com/wlejon/broremote), built into helm through bro's dependency). Use `--remote=NAME` to choose the socket name, or enable `helm.shell.remoteHost` to host without the flag:

```bash
./build-release/helm --drm --remote
# from another machine: open helmapps' remote app with Host = HOST, or probe headless:
broremote probe --ssh HOST --stats
```

## Headless Testing

Run all headless UI (`ui-*`), desktop API (`desktop-*`), `bronze-check`, and (on Unix) `desktop-libs-sync-check` tests through CTest, or execute an individual test script directly:

```bash
ctest --test-dir build-release --output-on-failure
./build-release/helm-headless ui/ tests/test_shell_boot.js
```

When running `helm-headless` by hand, point `XDG_CONFIG_HOME`, `HELM_CONFIG_DIR`, and `BRO_APP_HOME` at scratch directories so the run does not modify your real settings (`ctest` sets them automatically). On Windows, `bro.conf` lives under `%APPDATA%\bro`, so point `APPDATA` at a scratch directory as well to avoid writing `[helm.shell]` into your real `settings.ini`.

Tests that drive Settings call `helm.settingsUi.stubWrites()` first so they never alter real volume, network, Bluetooth, power state, or default apps.

## Agent Control and IPC (`bro-ctl`)

`helm --drm` serves bro's agent control socket at `$XDG_RUNTIME_DIR/bro-control/display.sock` (owner-only, never exposed on the network). Build the CLI client from `../bro` with `cmake --build ../bro/build-release --target bro-ctl`. Everything works remotely over SSH as the session user; see [bro's docs/agent-control.md](https://github.com/wlejon/bro/blob/main/docs/agent-control.md) for the full command reference.

```bash
ssh HOST bro-ctl -o - screenshot --scale=0.5 > shot.png    # capture what is on screen
ssh HOST bro-ctl click '#island-center'                     # input by selector or x,y
ssh HOST bro-ctl key super+s                                # hotkeys via the real input path
ssh HOST bro-ctl eval 'helm.windows.windows().length'       # JS in the shell's realm
ssh HOST bro-ctl dom '#bar' 3                               # layout tree (also rect, style, inspect)
ssh HOST bro-ctl trace 5                                    # frame pacing over the last 5 s
printf 'click #island-center\nsleep 1\nkey escape\n' > steps
ssh HOST 'bro-ctl record 3 /tmp/rec & sleep 0.2; bro-ctl batch' < steps
ssh HOST cat /tmp/rec/summary.txt                           # every frame, vblank-stamped
```

- `record` keeps every presented frame with the vblank it landed on (`contact.png` renders a contact sheet marking stalls and missed vblanks).
- `trace` breaks each frame into input, JS, layout, raster, GPU, and flip time so stutters can be diagnosed without watching the screen.
- `bro-ctl profile 2` captures a `perf` profile (requires `perf`, e.g. `pacman -S perf`).

## Keyboard Shortcuts

The single source of truth lives in `ui/js/hotkeys.js`, which also populates Settings > Keyboard:

| Shortcut | Action |
|----------|--------|
| `Super` / `Ctrl+Space` / `Alt+Space` | Toggle the launcher |
| `Super+V` / `Ctrl+Alt+V` | Clipboard history |
| `Super+L` / `Ctrl+Alt+L` | Lock |
| `Super+N` / `Ctrl+Shift+N` | Calendar and notification center |
| `Super+S` | Quick settings |
| `Super+W` | Spaces (workspaces overview) |
| `Super+,` / `Ctrl+,` | Settings |
| `Super+1`..`9` | Switch workspace |
| `Super+Q` | Close the focused window |
| `Super+.` | Focused window controls (minimize, restore, close) |
| `Super+Arrows` | Snap left / right, maximize, restore, or minimize |
| `Alt+Tab` / `Super+Tab` | Window switcher (release to switch) |
| Volume, media, and brightness keys | Adjust with on-screen display |
| `Escape` | Close the open menu, Settings, launcher, or panel |

Under DRM and as the Windows shell, the entire table is registered with the host's global hotkeys, seeing every key first: chords helm binds never reach the focused window, while unbound `Super` combinations pass through. In a windowed session, only the `Ctrl` and `Alt` chords register globally and the rest work while helm holds keyboard focus.
