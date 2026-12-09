# brompris

A C++20 cross-platform media player interfacing library embedded in `helm/libs/brompris` for the [helm](../../README.md) desktop runtime.

`brompris` discovers running media players, monitors their playback status and metadata, tracks smooth playback position in real time, and exposes standardized transport controls (`bro.mpris` via `brompris_api`):
- **Linux**: Full MPRIS2 (`org.mpris.MediaPlayer2.*`) client and service publisher backed by [brodbus](https://github.com/wlejon/brodbus).
- **Windows**: System Media Transport Controls (`GlobalSystemMediaTransportControlsSessionManager`) client and publisher in `src/win/smtc.cpp`.
- **macOS**: Now Playing (`MPNowPlayingInfoCenter` / `MPRemoteCommandCenter`) publisher and Music/Spotify controller in `src/mac/now_playing.mm`.

---

## Where It Sits

Part of the **[bro](https://github.com/wlejon/bro)** desktop ecosystem (see [ecosystem architecture](https://github.com/wlejon/bro/blob/main/docs/ecosystem.md)).

Within the desktop stack, `brompris` sits alongside `brosys`, `broportal`, and `brodbus`:
- **[brodbus](https://github.com/wlejon/brodbus)**: Low-level D-Bus message serialization and bus lifecycle.
- **`brompris`**: High-level media player discovery, metadata parsing, position tracking, and remote transport control.

---

## Core Architecture

`brompris` is decomposed into focused modules:

```
include/brompris/
├── api.h              # Bronze JavaScript binding entry point (brompris_api)
├── brompris.h         # Umbrella header
├── metadata.h         # MediaMetadata, PlaybackStatus, LoopStatus, ShuffleStatus
├── controller.h       # PlaybackController abstract transport interface
├── observer.h         # PlayerObserver & ManagerObserver interfaces
├── player_model.h     # Normalized player state & position ticker
├── player_service.h   # PlayerService (MediaService) MPRIS2 publisher interface
└── mpris.h            # MediaPlayer & MediaManager discovery coordinators

src/
├── api/               # Bronze JavaScript bindings (bro.mpris)
├── metadata.cpp       # MediaMetadata codecs & MPRIS dictionary parser
├── player_model.cpp   # State mutations & playback position interpolator
├── media_player.cpp   # MediaPlayer instance & observer dispatch
├── media_manager.cpp  # Manager lifecycle & active player heuristics
├── player_service.cpp # PlayerService base state & callback dispatch
├── linux/
│   ├── mpris_client.h   # Linux MPRIS client definitions
│   ├── mpris_client.cpp # org.mpris.MediaPlayer2.* discovery & signals via brodbus
│   ├── mpris_service.h  # Linux MPRIS2 publisher definitions
│   └── mpris_service.cpp # org.mpris.MediaPlayer2.<name> D-Bus service export
├── win/
│   └── smtc.cpp       # Windows WinRT SMTC backend
└── mac/
    └── now_playing.mm # macOS NowPlaying backend
```

### Key Components

1. **`MediaMetadata`**:
   Normalized container for track metadata (`title`, `artist`, `artists`, `album`, `album_artist`, `album_artists`, `album_art_url`, `duration_usec`, `track_id`, `track_number`, `disc_number`, `genres`, `user_rating`, `url`). Includes bi-directional codecs for MPRIS2 `a{sv}` dictionaries.

2. **`PlayerModel` & Position Ticker**:
   Media IPC protocols (MPRIS2, SMTC) do not broadcast continuous 60Hz position ticks over IPC. Instead, `PlayerModel` calculates the exact playback position using a steady-clock linear interpolator:
   - When **Playing**: advances smoothly based on elapsed time scaled by playback `rate`.
   - When **Paused** or **Stopped**: freezes at the last recorded position.
   - When **Seeked**: updates reference position and resets the interpolator timestamp.
   - Clamped within `[0, duration_usec]`.

3. **`PlaybackController`**:
   Unified control API across backends:
   - `play()`, `pause()`, `play_pause()`, `stop()`
   - `next()`, `previous()`
   - `seek(offset_usec)`, `set_position(track_id, position_usec)`
   - `set_volume(double)`, `set_rate(double)`
   - `set_loop_status(LoopStatus)`, `set_shuffle_status(ShuffleStatus)`
   - `open_uri(uri)`, `raise()`, `quit()`

4. **`MediaManager`**:
   Discovers all active players on the system. Automatically selects the current `active_player()` based on playback status heuristics (preferring playing players, then paused players, ordered by most recent activity).

5. **`PlayerService` (`MediaService`)**:
   Publishes a media player on the session bus (`org.mpris.MediaPlayer2.<name>` at `/org/mpris/MediaPlayer2`), exporting `org.mpris.MediaPlayer2` and `org.mpris.MediaPlayer2.Player` properties, emitting `PropertiesChanged` and `Seeked(x)` signals, and dispatching incoming transport commands (`Play`, `Pause`, `PlayPause`, `Stop`, `Next`, `Previous`, `Seek`, `SetPosition`, `OpenUri`, `Raise`, `Quit`, and writable property updates) to registered callbacks and observers. Also exposed to Bronze JavaScript via `bro.mpris.createService(options)` / `bro.mpris.publish(options)`.

---

## Building & Testing

`brompris` lives in `helm/libs/brompris` and builds automatically into `helm_desktop` (`src/desktop/CMakeLists.txt`) with `BROMPRIS_ENABLE_API=ON`, mounting `bro.mpris` into `helm` and `helm-headless`.

### Prerequisites

- **CMake 3.24+** and a **C++20** compiler (GCC 12+, Clang 15+, MSVC 2022+).
- **Linux**: `libsystemd-dev` (sd-bus >= 246), `brodbus` (resolved by `helm`), and `dbus-daemon` (for private bus tests).

### Build & Test

`helm` embeds `brompris` with `BROMPRIS_BUILD_TESTS=OFF` and does not include a `tests/desktop/mpris/` suite. To build and run `brompris`'s C++ unit, private D-Bus, and Bronze API tests, configure `libs/brompris` directly from the `helm` repository root:

```bash
cmake -S libs/brompris -B build-brompris -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DFETCHCONTENT_SOURCE_DIR_BRODBUS=../brodbus \
  -DFETCHCONTENT_SOURCE_DIR_BRONZE=../bronze \
  -DFETCHCONTENT_SOURCE_DIR_BRASS=../brass
cmake --build build-brompris --parallel 4
ctest --test-dir build-brompris --output-on-failure
```

Test coverage:
- **`test_metadata`**: Validates metadata parsing, serialization, duration math, and MPRIS `a{sv}` round-trip conversion.
- **`test_player_model`**: Tests state mutations, status transitions, and position ticker interpolation/freezing/scaling/clamping.
- **`test_mpris_client`**: Integration test spinning up a private D-Bus daemon, exporting a real MPRIS2 player, connecting a `brompris` client, and verifying real signal subscriptions (`PropertiesChanged`, `Seeked`) and method calls (`Play`, `Pause`, `Seek`, etc.).
- **`test_media_manager`**: Tests multi-player discovery, dynamic player arrival/exit via `NameOwnerChanged`, and `active_player()` heuristic switching.
- **`test_player_service`**: Tests `PlayerService` (`MediaService`) state management, callback/observer dispatch, and full private D-Bus round-trip interoperability with `MediaManager` and `MediaPlayer`.
- **`test_api`**: Tests the `bro.mpris` Bronze JavaScript API (`MediaManager` controller bindings, `bro.mpris.createService` / `bro.mpris.publish` publisher bindings, and end-to-end JS service <-> controller round-trip over a private D-Bus daemon).

---

## Example Usage

```cpp
#include <brompris/brompris.h>
#include <iostream>

class PrintObserver : public brompris::PlayerObserver {
public:
    void on_metadata_changed(brompris::MediaPlayer& player,
                             const brompris::MediaMetadata& meta) override {
        std::cout << "[" << player.id() << "] Now Playing: "
                  << meta.artist << " - " << meta.title
                  << " (" << meta.duration_seconds() << "s)\n";
    }

    void on_playback_status_changed(brompris::MediaPlayer& player,
                                    brompris::PlaybackStatus status) override {
        std::cout << "[" << player.id() << "] Status: "
                  << brompris::to_string(status) << "\n";
    }
};

int main() {
    auto manager = brompris::MediaManager::create();
    if (!manager) {
        std::cerr << "MediaManager not available on this platform\n";
        return 1;
    }

    PrintObserver observer;

    for (const auto& player : manager->active_players()) {
        player->add_observer(&observer);
        std::cout << "Found player: " << player->id() << "\n";
    }

    auto active = manager->active_player();
    if (active) {
        std::cout << "Active: " << active->id() << ", status: "
                  << brompris::to_string(active->playback_status()) << "\n";
        // Toggle playback
        active->play_pause();
    }

    // Run event loop
    while (true) {
        manager->wait(100000);  // wait up to 100ms for updates
    }
    return 0;
}
```

---

## License

MIT License. Copyright (c) 2026 Jonny Brannum.
