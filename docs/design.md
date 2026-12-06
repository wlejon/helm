# Helm Design & Shell Surfaces

Helm is built around one slim bar along the bottom edge, keeping everything else out of the way of your windows.

## The Bar and Its Three Islands

Each island in the bottom bar grows directly into its own panel:

- **Left island (Spaces)** — Holds the launcher mark, workspaces, and the focused app. Grows into **Spaces**, showing a miniature of every workspace and the windows on the current one.
- **Center island (Clock & Notifications)** — Holds the clock, unread notification count, and any active **live activity** (what is playing, or a recording with its running time). Grows into the calendar and notification center; toasts rise directly out of the clock island.
- **Right island (Status & Quick Settings)** — Holds the system tray and status indicators. Grows into Quick Settings (volume and outputs, brightness, network and Wi-Fi, Bluetooth, night light, Focus / Do Not Disturb, now playing, and power actions with confirmation), and stretches into the volume and brightness OSD.

### Additional Shell Overlays

- **Launcher** — App grid, search (covering apps and every Settings entry), arithmetic calculator, actions, and clipboard history. Morphs out of whatever opened it.
- **Window Switcher** — `Alt+Tab` / `Super+Tab` switcher across open windows.
- **Lock Screen** — Credential verification backed by `bro.cred`.

## Windows and Borderless Maximize

Server-side decorated windows receive a slim frame (`ui/js/frames.js`): a 28 px title bar and a 1 px rim, with resize grips reaching a few pixels past the rim.

A **maximized window is borderless**: its top-left pixel sits at the screen origin, it fills everything above the bar, and it has no title bar or rim so it reads as the desktop itself. Its controls (title, minimize, restore, close) open in a compact pill when the pointer reaches the window's top-right corner, or from the keyboard with `Super+.`.

The corner pill is a `data-window-overlay` inside the window's frame, which `bro` paints over the client surface and hit-tests first. Nothing about it is specific to maximize, so any window the compositor assigns a zero border band gets the same corner controls.

## Deep Glass Design System

- **Material** — Dark, heavily blurred glass tinted toward the accent hue in three depths: islands, panels, and modals (`ui/css/tokens.css`). Edges use a 1 px rim with a top highlight; depth comes from long soft shadows and emphasis from subtle glows.
- **Accent** — A single hue setting (`accentHue`) drives a two-stop gradient (with the second stop 48° round the color wheel) used for lit states: active toggles, the current workspace, sliders, today's date, and focus rings.
- **Motion** — Panels never pop in beside their island. `ui/js/morph.js` animates the island's own box (`left`, `top`, `width`, `height`, `radius`) into the panel along a sampled damped spring, with the body pinned to the island's edge so the glass uncovers it. Closing runs the same path back on a quicker, non-bouncing curve; exits are always faster than entrances.
- **Typography** — Adwaita Sans throughout; JetBrains Mono for figures that tick (percentages, timers, the calculator) and for small-caps section labels.
- **Interaction states** — Hover lifts the control well, press sinks and scales to `0.97`, `:focus-visible` draws the accent gradient ring, and disabled controls drop to 38% opacity. Empty states display a glyph, a short line, and a hint.

## Settings

Settings opens as a single deep-glass window over a dimmed desk, morphing out of whatever invoked it (the Quick Settings gear, the launcher, or `Super+,`) and folding back into it on close.

A sidebar displays user identity, a search box, and the settings pages. Search covers every setting across every page (and is surfaced in the launcher as well); selecting a search result opens its page and highlights the matching setting. Every page drives real system state through `bro`, and any page or control whose backing API is unavailable on the current machine is hidden rather than faked.

### Pages

- **Appearance** — Wallpaper (gradient presets, your Pictures folder, and system wallpapers), accent color, and 24-hour clock. Stored in `bro.conf` under `helm.shell`.
- **Sound** — Output volume and mute, input level and mute, default output and input devices, and per-app volume and mute (`bro.sys.audio`, `bro.pulse`).
- **Network** — Connection status, wired link addresses, DNS and link speed, Wi-Fi scan, join (with password), and disconnect (`bro.sys.network`).
- **Bluetooth** — Adapter power, discovery, pair, connect, disconnect, and forget (`bro.sys.bluetooth`).
- **Displays** — Output arrangement, current mode, scale, size, identity, and available modes (`bro.displays`). Mode changes, night light, and brightness appear only where `bro` can apply them; under DRM the display list is read-only.
- **Notifications** — Do Not Disturb and per-app banner toggles (critical notifications always show). Handled shell-side in `ui/js/notify.js`.
- **Power** — Battery or mains status, lock, and sleep, hibernate, restart, and shut down as `logind` permits (each asking twice via `bro.sys.power`), plus active `logind` sleep inhibitors via `bro.seat`. Automatic lock appears when `bro.seat` exposes an idle timeout.
- **Keyboard** — Every shortcut, generated directly from the shell's hotkey table (`ui/js/hotkeys.js`) so the page cannot drift from actual bindings.
- **Default Apps** — Handlers for links, mail, folders, text, pictures, video, music, and PDFs, written to `mimeapps.list` (`bro.apps`).
- **App Permissions** — Per-app capability grants and dev-mode status (`bro.permissions`, `ui/js/settings/pages/permissions.js`).
- **About** — Hostname, model, processor, memory, graphics, displays, OS, and kernel read from `/proc`, `/sys`, and `os-release`.

### Integration Hooks

Other surfaces open Settings via:

```js
helm.openSettings(page, { origin });
```

An external application can replace the built-in Settings window via:

```js
helm.registerSettingsApp({ open(page), close(), isOpen });
```

## Live Activities and Screen Edges

Any surface can display a live activity inside the clock island:

```js
helm.activities.start({ id, kind: 'recording' | 'media', title, since });
helm.activities.end(id);
```

Screen edges are reserved in one place, `Shell.reserveEdges()`, which calls `bro.compositor.reserveEdge` once the compositor provides it.
