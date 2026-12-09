# bropulse

**bropulse** is a C++20 audio policy and stream router for Linux desktop audio, embedded in `helm/libs/bropulse`. It provides a direct PipeWire 0.3 native client with a PulseAudio introspection fallback, maintaining a thread-safe graph of nodes, ports, and links while applying desktop audio policies like application routing rules, volume limits, persistent route memory, and communication ducking. It builds into `helm_desktop` (`src/desktop/CMakeLists.txt`) and mounts `bro.pulse` into `helm` and `helm-headless`.

## Architecture

```
                       +-----------------------+
                       |      AudioRouter      |
                       +-----------+-----------+
                                   |
         +-------------------------+-------------------------+
         |                                                   |
+--------v---------+                               +---------v--------+
|  PipeWireRouter  |                               |   PulseRouter    |
|  (libpipewire)   |                               |    (libpulse)    |
+--------+---------+                               +---------+--------+
         |                                                   |
         +-------------------------+-------------------------+
                                   | updates
                       +-----------v-----------+
                       |      StreamGraph      |
                       |  (Nodes, Ports, Links)|
                       +-----------+-----------+
                                   | evaluated by
                       +-----------v-----------+
                       |     PolicyManager     |
                       | (Routes, Ducking, Vol)|
                       +-----------------------+
```

### Core Subsystems

1. **`StreamGraph`** (`include/bropulse/stream_graph.h`, `src/stream_graph.cpp`):
   - Thread-safe, in-memory topology of streams, sink nodes, ports, and links.
   - Dynamic route resolution via active graph links, target node properties, and default sink fallback.
   - Read-write locking (`std::shared_mutex`) enabling high-throughput concurrent inspection and safe mutation.

2. **`PipeWireRouter`** (`src/pipewire/pw_router.cpp`):
   - Direct PipeWire 0.3 native client without external wrappers.
   - Listens on `pw_registry` for `PW_TYPE_INTERFACE_Node`, `Port`, `Link`, and `Metadata`.
   - Binds to `pw_node` and extracts parameters (`SPA_PARAM_Props`) using SPA POD parsing for volume and mute state.
   - Sets stream/sink volume and mute using `pw_node_set_param`.
   - Dynamically re-links streams to target sinks via `link-factory` and metadata `target.node`/`target.object`.
   - Synchronous roundtrip synchronization with `pw_core_sync`.

3. **`PulseRouter`** (`src/pulse/pa_router.cpp`):
   - Native PulseAudio fallback client using `pa_threaded_mainloop` and `pa_context`.
   - Subscribes to sink and sink-input events, introspecting streams, volumes, and server defaults.
   - Manages volume, mute, stream moves, and default sink selection.

4. **`PolicyManager`** (`include/bropulse/policy.h`, `src/policy.cpp`):
   - **Route Rules**: Match streams by `app_id`, `name`, or `media_role` with regex/substring patterns and route to preferred sinks with priority ordering.
   - **Volume Rules**: Enforce maximum volume clamps and initial creation volume overrides.
   - **Persistent Route Memory**: Remembers user stream-to-sink route preferences (`app_id -> sink_name`) across restarts.
   - **Audio Ducking**: Automatically attenuates background audio (e.g. music, games) by a configurable duck factor when communication or alert streams are active, restoring original volumes when they end.

## Requirements

- C++20 compliant compiler (GCC 12+, Clang 15+, Apple Clang, or MSVC 2022+) — `StreamGraph`, `PolicyManager`, and `bropulse_api` compile cross-platform on Linux, Windows, and macOS
- CMake 3.24+
- Ninja build system (or Visual Studio on Windows)
- Linux (`BROPULSE_LINUX_BACKENDS`): `libpipewire-0.3` (>= 0.3.0) and `libpulse` (>= 15.0)

## Building & Testing

`bropulse` lives in `helm/libs/bropulse` and builds automatically into `helm_desktop` (`src/desktop/CMakeLists.txt`) with `BROPULSE_ENABLE_API=ON` and `BROPULSE_BUILD_TESTS=OFF`, mounting `bro.pulse` into `helm` and `helm-headless`.

`helm` does not include a `tests/desktop/pulse/` suite. To build and run `bropulse`'s C++ unit and Bronze API tests, configure `libs/bropulse` directly from the `helm` repository root:

```bash
cmake -S libs/bropulse -B build-bropulse -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DFETCHCONTENT_SOURCE_DIR_BRONZE=../bronze \
  -DFETCHCONTENT_SOURCE_DIR_BRASS=../brass
cmake --build build-bropulse --parallel 4
ctest --test-dir build-bropulse --output-on-failure
```

## Example Usage

```cpp
#include <bropulse/router.h>
#include <iostream>

int main() {
    auto router = bropulse::AudioRouter::create(bropulse::Backend::Auto);
    if (!router || !router->start()) {
        std::cerr << "Failed to start audio router\n";
        return 1;
    }

    std::cout << "Connected using: " << bropulse::backend_to_string(router->backend()) << "\n";

    for (const auto& sink : router->sinks()) {
        std::cout << "Sink: [" << sink.id << "] " << sink.name << " (" << sink.description << ")\n";
    }

    for (const auto& stream : router->streams()) {
        std::cout << "Stream: [" << stream.id << "] " << stream.name
                  << " (app: " << stream.app_id << ", sink: " << stream.sink_id << ")\n";
    }

    router->stop();
    return 0;
}
```

## License

MIT
