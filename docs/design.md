# Helm Design & Shell Surfaces

Helm keeps one slim bar (`44 px`) along the bottom edge, leaving the rest of the screen for windows.

## The Bar and Its Three Islands

Each island in the bottom bar morphs directly into its own panel:

- **Left island (Spaces):** Launcher mark, workspaces, and the focused app. Morphs into **Spaces**, showing a miniature of every workspace and the windows on the current one.
- **Center island (Clock & Notifications):** Clock, unread notification count, and any active **live activity** (media playback or a recording with its running time). Morphs into the calendar and notification center; toasts rise directly out of the clock island.
- **Right island (Status & Quick Settings):** System tray and status indicators. Morphs into Quick Settings (volume and outputs, brightness, network and Wi-Fi, Bluetooth, night light, Focus / Do Not Disturb, now playing, and power actions with confirmation), and stretches into the volume and brightness OSD.

### Additional Shell Overlays

- **Launcher:** App grid, search (covering apps, files via `FileCatalogIndex`, and every Settings entry), arithmetic calculator, actions, and clipboard history. Morphs out of whatever opened it.
- **Window Switcher:** `Alt+Tab` / `Super+Tab` switcher across open windows.
- **Lock Screen:** Credential verification backed by `bro.cred`.

## Windows and Borderless Maximize

Server-side decorated windows receive a slim frame (`ui/js/frames.js`, `ui/css/frames.css`): a `28 px` title bar and a `1 px` rim, with `6 px` resize grips reaching past the rim.

A **maximized window is borderless**: its top-left pixel sits at the screen origin, it fills everything above the bar, and it has no title bar or rim. Its controls (title, minimize, restore, close) open in a compact pill when the pointer reaches the window's top-right corner, or from the keyboard with `Super+.`.

The corner pill is a `data-window-overlay` inside the window's frame, which `bro` paints over the client surface and hit-tests first. Any window assigned a zero border band gets the same corner controls.

## Atelier Design System

Defined in `ui/css/tokens.css` and `ui/css/base.css` (shared with `helmapps/lib/css/` so the shell and desktop apps use the same tokens):

- **Surfaces:** Layered obsidian-slate tiers tinted toward `--accent-h` (`--surface-bar`, `--surface-panel`, `--surface-modal`, plus opaque `--surface-solid`, `--surface-raised`, `--surface-float`), with `blur(28px) saturate(1.55)` glass blur, specular top rim (`--rim-top`), and multi-stop elevation shadows (`--depth-1` to `--depth-3`).
- **Accent:** A single hue token (`--accent-h`, default `255`) drives `--accent`, `--accent-hover`, `--accent-soft`, `--accent-line`, and `--accent-text` for active toggles, the current workspace, sliders, today's date, and focus rings.
- **Motion:** `ui/js/morph.js` animates the island's own box (`left`, `top`, `width`, `height`, `radius`) into the panel using `--spring` (sampled damped spring with ~2% overshoot; `--spring-pop` overshoots ~8% for switch knobs). Closing runs faster on a non-bouncing curve (`--d-unmorph: 240ms` vs `--d-morph: 380ms`).
- **Typography:** Bundled **Inter** (`ui/fonts/Inter-*.ttf`, `--font-ui`) throughout, with `font-variant-numeric: tabular-nums` (`.num`) for figures that tick or align (clock, percentages, timers, calculator); `JetBrains Mono` (`--font-mono`) is for code only.
- **Interaction states:** Hover lifts the control well, press sinks it, `:focus-visible` draws `--focus-ring`, and disabled controls drop to 40% opacity.

## Settings

Settings opens as a single window over a dimmed desk, morphing out of whatever invoked it (the Quick Settings gear, the launcher, or `Super+,`) and folding back into it on close.

A sidebar displays user identity, a search box, and the settings pages. Search covers every setting across every page (and is surfaced in the launcher); selecting a result opens its page and highlights the matching setting. Every page drives real system state through `bro`, and any page or control whose backing API is unavailable on the current machine is hidden rather than faked.

### Pages

| Page | Controls & Backing API |
|---|---|
| **Appearance** | Wallpaper (gradient presets, Pictures folder, system wallpapers), accent hue, theme, and 24-hour clock (`bro.conf` under `helm.shell`) |
| **Sound** | Output volume/mute, input level/mute, default output/input devices, per-app volume/mute (`bro.sys.audio`, `bro.pulse`) |
| **Network** | Connection status, wired link addresses, DNS and link speed, Wi-Fi scan, join with password, disconnect (`bro.sys.network`) |
| **Bluetooth** | Adapter power, discovery, pair, connect, disconnect, forget (`bro.sys.bluetooth`) |
| **Displays** | Output arrangement, mode, scale, size, identity, available modes (`bro.displays`); mode changes, night light, and brightness appear only where `bro` can apply them (read-only under DRM) |
| **Notifications** | Do Not Disturb and per-app banner toggles; critical notifications always show (`ui/js/notify.js`) |
| **Power** | Battery/mains status, lock, sleep, hibernate, restart, shut down with double confirmation (`bro.sys.power`), active `logind` sleep inhibitors and idle timeout (`bro.seat`) |
| **Keyboard** | Shortcut list generated directly from `ui/js/hotkeys.js` |
| **Default Apps** | Handlers for links, mail, folders, text, pictures, video, music, and PDFs written to `mimeapps.list` (`bro.apps`) |
| **App Permissions** | Per-app capability grants and dev-mode status (`bro.permissions`, `ui/js/settings/pages/permissions.js`) |
| **About** | Hostname, model, processor, memory, graphics, displays, OS, and kernel read from `/proc`, `/sys`, and `os-release` |

### Integration Hooks

```js
// Open built-in or registered Settings from another surface
helm.openSettings(page, { origin });

// Replace the built-in Settings window with an external app
helm.registerSettingsApp({ open(page), close(), isOpen });
```

## Live Activities and Screen Edges

Any surface can display a live activity inside the clock island:

```js
helm.activities.start({ id, kind: 'recording' | 'media', title, since });
helm.activities.update(id, { title });
helm.activities.end(id);
```

Screen edges are reserved in one place, `Shell.reserveEdges()`, which calls `bro.compositor.reserveEdge` once the compositor provides it.
