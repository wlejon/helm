# brosys

[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)

System-services substrate for a desktop environment: battery and power state, audio sinks and
sources, network connectivity and Wi-Fi management, Bluetooth, desktop notifications, the
system tray, processes, the systemd journal, and disks (UDisks2). A C++20 library embedded in
`helm/libs/brosys` with native platform backends for Linux, Windows, and macOS.

brosys lives in `helm/libs/brosys`, builds into `helm_desktop` (`src/desktop/CMakeLists.txt`),
and mounts its JavaScript binding (`brosys_api` in `src/api/`) onto `bro.sys`, providing the
[helm desktop runtime](../../README.md) and desktop applications with unified reactive access
to underlying hardware and OS services.

## Architecture & Model

Each service is created independently and manages its own background worker thread(s).
Backends push immutable value snapshots into a thread-safe `MessageQueue` (`event_queue.h`),
which the host drains on its own thread:

- **No callback re-entrancy:** Backend threads never execute host application code; an
  optional wake hook posts an event to the host loop.
- **Snapshot queries:** Synchronous queries return the latest known immutable state.
- **Commands & Results:** Mutating commands return a `Result` status, and real hardware or OS
  changes arrive asynchronously as events in the queue.
- **No mocks in production:** Public APIs report genuine hardware state and capabilities; mocks
  and emulators are restricted strictly to test fixtures.

```cpp
std::string err;
auto power = brosys::PowerService::create({}, &err);
power->events().set_wake([] { /* post wake to host event loop */ });

// On the host thread:
for (auto& ev : power->events().drain()) {
    if (auto* c = std::get_if<brosys::PowerChanged>(&ev)) {
        render_battery(c->state);
    }
}
```

```
include/brosys/
  brosys.h          Umbrella header
  common.h          Result, Image (RGBA8 buffer), Availability
  event_queue.h     MessageQueue<T> (thread-safe MPSC queue with wake hook)
  power.h           PowerService: battery levels, AC state, lid switch, inhibitors;
                    ScreenSaverServer: org.freedesktop.ScreenSaver export
  audio.h           AudioService: sinks/sources, default device routing, volume, mute
  network.h         NetworkService: connectivity, interfaces, IP configs, Wi-Fi scans/connect, VPN
  bluetooth.h       BluetoothService: adapters, devices, power, discovery, pairing/connect
  notifications.h   NotificationServer: notification daemon, actions, history, Do-Not-Disturb
  tray.h            TrayHost: status-notifier items, context menus, interaction
  processes.h       ProcessService: process snapshot, signals
  journal.h         JournalService: systemd journal queries (units, priority, boot, time, fields,
                    text), backward paging by cursor, live follow
  disks.h           DiskService: drives and block devices, mount/unmount, eject, power off,
                    SMART (NVMe and ATA), change events
  io_counters.h     Disk & network I/O byte/op counters across physical drives and interfaces
  api.h             Bronze JavaScript binding entry point (brosys_api)
```

## Platform Backends

Operating system integrations are implemented directly against native platform facilities:

| Service | Linux | Windows | macOS |
|---|---|---|---|
| **Power & Battery** | UPower (`IsPresent`, battery levels, AC status) & logind (idle/shutdown inhibitors, `PrepareForSleep`) via `brodbus` | `GetSystemPowerStatus`, battery IOCTLs, powrprof capabilities, power requests, shutdown block reasons | IOKit power sources (`AppleSmartBattery`), `AppleClamshellState`, `IORegisterForSystemPower` sleep/wake callbacks, IOPM assertions |
| **Audio** | PipeWire client (`libpipewire-0.3`: nodes, routes, default metadata via `BROSYS_WITH_PIPEWIRE`) | Core Audio (`IMMDeviceEnumerator`, `IMMNotificationClient`, `IAudioEndpointVolume`, `IPolicyConfig`) | CoreAudio HAL (property listener blocks, virtual main volume, `out:`/`in:` device UIDs) |
| **Network & Wi-Fi** | NetworkManager over D-Bus (`brodbus`): IP config, active connections, Wi-Fi scans, `connect_wifi`, `connect_vpn` | IP Helper API (`GetAdaptersAddresses`, routing metrics), Network List Manager (NLM), WLAN API (`WlanGetNetworkBssList`) | SystemConfiguration dynamic store + `getifaddrs`, `Network.framework` path monitor, `CoreWLAN` |
| **Network Control** | Full Wi-Fi and VPN connect/disconnect via NetworkManager | Unsupported (reports explanatory error) | Unsupported (reports explanatory error) |
| **Bluetooth** | BlueZ 5 via `brodbus` (ObjectManager, Adapter1, Device1: pairing, connect, discovery) | Unsupported (reports explanatory error) | Unsupported (reports explanatory error) |
| **Screen Saver** | Exports `org.freedesktop.ScreenSaver` mapped to logind idle inhibitors | Unsupported (reports explanatory error) | Unsupported (reports explanatory error) |
| **Notifications** | FreeDesktop `org.freedesktop.Notifications` v1.2 server with actions, hints, and replace | Shell mode: tray balloons (`NIF_INFO`); alongside Explorer: local notifications | Local notification delivery (does not duplicate UNUserNotificationCenter toasts) |
| **Notification History & DND** | Persistent history log with Do-Not-Disturb suppression across all platforms | Supported | Supported |
| **System Tray** | StatusNotifierItem (SNI) host + `StatusNotifierWatcher`, `dbusmenu` data model | Shell mode: owns `Shell_TrayWnd` (`WM_COPYDATA NIM_*`); alongside Explorer: role `None` | Role `None` (menu extras cannot be hosted by third-party processes; clients use SDL3 tray) |
| **Journal** | libsystemd `sd_journal` (the system's and the user's journal files; a fresh handle per query, a thread per follow) | Unavailable (`create` says why) | Unavailable (`create` says why) |
| **Disks** | UDisks2 over D-Bus (`brodbus`): an ObjectManager mirror of drives and blocks (`Drive`, `Block`, `Partition`, `Filesystem`, `Loop`), `Mount`/`Unmount`, `Eject`/`PowerOff` (the drive's filesystems unmounted first), `NVMe.Controller` / `Drive.Ata` `SmartGetAttributes`; polkit may prompt (interactive authorization) | Unavailable (`create` says why) | Unavailable (`create` says why) |
| **Processes** | `/proc/[pid]/stat`, `status`, `cmdline`; `kill` | Toolhelp32 + `GetProcessMemoryInfo` / `GetProcessTimes`; `WM_CLOSE` / `TerminateProcess` | `proc_listallpids` + `proc_pidinfo`; `kill` |
| **Disk & Network Counters** | `/proc/diskstats` (physical disks per `/sys/block/*/device`), `/proc/net/dev` | `IOCTL_DISK_PERFORMANCE` per `\\.\PhysicalDriveN`, `GetIfTable2` | `IOBlockStorageDriver` statistics, `NET_RT_IFLIST2` + interface MIB |
## Building & Testing

`brosys` lives in `helm/libs/brosys` and builds automatically into `helm_desktop` (`src/desktop/CMakeLists.txt`) with `BROSYS_ENABLE_API=ON`, mounting `bro.sys` into `helm` and `helm-headless`.

### Platform Dependencies

- **Linux:** `brodbus` (resolved by `helm`'s `src/desktop/CMakeLists.txt`), `libsystemd-dev` (sd-bus >= 246), `pkg-config`, and optionally `libpipewire-0.3-dev` (`BROSYS_WITH_PIPEWIRE`).
- **Windows:** MSVC 2022+; links `user32`, `gdi32`, `shell32`, `ole32`, `oleaut32`, `advapi32`, `powrprof`, `setupapi`, `iphlpapi`, `ws2_32`, `wlanapi`, `bthprops`, `uuid`.
- **macOS:** Apple Clang (macOS 13+); links `CoreFoundation`, `Foundation`, `IOKit`, `CoreAudio`, `AudioToolbox`, `CoreServices`, `SystemConfiguration`, `CoreWLAN`, `Network`, `AppKit`.

### Build & Test

`helm` embeds `brosys` with `BROSYS_ENABLE_API=ON` and `BROSYS_BUILD_TESTS=OFF`. From the `helm` repository root, run `helm`'s `bro.sys` JS integration tests (`tests/desktop/sys/`):

```bash
cmake -B build-release -G Ninja -DCMAKE_BUILD_TYPE=Release -Dbro_DIR=../bro/build-release
cmake --build build-release --parallel 4
ctest --test-dir build-release -R desktop-sys --output-on-failure
```

To build and run `brosys`'s standalone C++ backend and private-bus tests (`libs/brosys/tests/`), configure `libs/brosys` directly from the `helm` repository root:

```bash
cmake -S libs/brosys -B build-brosys -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DFETCHCONTENT_SOURCE_DIR_BRODBUS=../brodbus \
  -DFETCHCONTENT_SOURCE_DIR_BRONZE=../bronze \
  -DFETCHCONTENT_SOURCE_DIR_BRASS=../brass
cmake --build build-brosys --parallel 4
ctest --test-dir build-brosys --output-on-failure
```

Absent services or missing optional tools exit with status `77` (CTest skip) and print the reason.

### Linux Isolation & Oracles

Linux tests run against isolated private bus and daemon environments without touching the
active user session:
- **Private `dbus-daemon`:** All mutating tests run on private session/system bus instances
  managed by `tests/linux/support/private_bus.cpp` via `brodbus`.
- **UPower & umockdev:** `test_power_mock` drives real `upowerd` under `umockdev` on a private
  bus, verified against `upower -d`.
- **PipeWire & WirePlumber:** `test_audio_private` spins up an isolated PipeWire daemon with
  WirePlumber and null sinks, verified using `wpctl` and `pactl`.
- **Ayatana Indicators & Notifications:** `test_tray_ayatana` runs a real GTK application under
  `Xvfb`; `test_notify_server` validates against `notify-send` and `gdbus`.
- **UDisks2:** `test_disks_fake` serves a scripted UDisks2 on a private system bus (drives,
  partitions, mount/unmount/eject/power-off calls, SMART, change signals);
  `test_disks_system` reads the real daemon against `/sys/class/block` and mountinfo and
  reads SMART (read-only), and with `BROSYS_TEST_MUTATE=1` or as root mounts and unmounts a
  loop device over a scratch ext4 image it creates and removes.
- **Opt-in Wi-Fi Testing:** `test_network_wifi` is opt-in (`BRO_TEST_WIFI=1`, requires sudo)
  and runs against `mac80211_hwsim` with a virtual `hostapd` access point.

### Windows Private Desktop Isolation

Windows tray testing requires the host to act as the shell. Calling `Shell_NotifyIconW`
locates the tray per Windows desktop. `test_win_tray_shell` and `test_win_notify_balloons`
create an isolated private desktop (`CreateDesktopW`) and run the host and test client
(`brosys_tray_client.exe`) inside it. Notifications and `TaskbarCreated` messages never leak
to the developer's interactive Explorer taskbar.

### macOS Test Oracles

macOS tests run read-only against native system frameworks:
- **SwitchAudioSource Oracle:** `test_mac_audio` verifies CoreAudio HAL device listings and
  volume changes against the `SwitchAudioSource` CLI tool (skips cleanly if not installed).
- **IOKit Assertions:** Power management tests verify sleep/wake handshakes, clamshell state,
  and power assertions against `pmset -g` and `ioreg`.
