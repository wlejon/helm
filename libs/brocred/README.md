# brocred

[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)

Cross-platform credential management, secure secret storage, lock-screen password verification,
and biometric capability detection. A C++20 library embedded in `helm/libs/brocred` providing
native operating system integrations for Linux, Windows, and macOS.

brocred lives in `helm/libs/brocred`, builds into `helm_desktop` (`src/desktop/CMakeLists.txt`),
and mounts its JavaScript binding (`brocred_api` in `src/api/`) onto `bro.cred`, providing the
[helm desktop runtime](../../README.md) and desktop applications with secure credential access
and authentication primitives through Bronze.

## Architecture & API Overview

`brocred` uses the same asynchronous, non-blocking patterns as `brosys`:
- **Asynchronous Event Delivery:** Long-running calls and notifications push events into a
  thread-safe `MessageQueue<T>` (`event_queue.h`), drained by the host thread via an optional
  wake hook.
- **Honest Capability Reporting:** Public APIs query underlying system capabilities directly
  without synthetic mocks. Feature availability is reported by `compiled_features()`
  (`features.h`) and runtime status queries.
- **Decomposed Architecture:** Clean separation of concerns with all source files strictly
  under 1,000 lines of code.

```
include/brocred/
  brocred.h         Umbrella header
  common.h          Result, Availability, BiometricAvailability, BiometricType
  credential.h      Credential value type, CredentialMetadata
  event_queue.h     MessageQueue<T> (thread-safe MPSC queue with wake hook)
  events.h          CredentialChangedEvent, AuthPromptEvent, BiometricStatusEvent
  features.h        compiled_features(): compile-time feature query
  storage.h         CredentialStore interface, default_store(), memory/file keystores
  verifier.h        verify_password, verify_password_async (lock-screen verification)
  biometrics.h      get_biometric_capabilities, check_biometrics_async
  polkit_agent.h    PolkitAgent: PolicyKit authentication agent for desktop shells (Linux)
  secret_service.h  SecretServiceProvider: exports org.freedesktop.secrets over D-Bus (Linux)
  api.h             Bronze JavaScript binding entry point (brocred_api)
```

## Backend Implementation Matrix

| Capability | Linux | Windows | macOS |
|---|---|---|---|
| **Secret Storage** | FreeDesktop Secret Service (`org.freedesktop.secrets` via `brodbus` + `sd-bus`), with fallback to `FileKeystore` (`0600` permissions) | Windows Credential Manager (`CredWriteW`, `CredReadW`, `CredDeleteW`, `CredEnumerateW`) | Apple Keychain Services (`SecItemAdd`, `SecItemCopyMatching`, `SecItemDelete`, `SecItemUpdate`) |
| **Password Verification** | Linux PAM (`pam_start`, `pam_authenticate` via `/etc/pam.d/login`) | Win32 `LogonUserW` (`LOGON32_LOGON_NETWORK` / `LOGON32_LOGON_INTERACTIVE`) | OpenDirectory framework (`ODSession`, `ODNode`, `ODRecordVerifyPassword`) |
| **Biometrics Detection** | `fprintd` over system D-Bus (`net.reactivated.Fprint.Manager` via `brodbus`) | Windows Hello (`UserConsentVerifier`) & Windows Biometric Framework (`WinBioEnumBiometricUnits`) | LocalAuthentication framework (`LAContext canEvaluatePolicy:`) |
| **Desktop Shell Agents** | `PolkitAgent` (PolicyKit1 agent) & `SecretServiceProvider` (D-Bus secrets provider) | Unsupported (returns explanatory error) | Unsupported (returns explanatory error) |

### Secret Storage Details

- **Windows Credential Manager:** Stored with format `service:account` or custom target names.
  Handles UTF-16LE and UTF-8 conversion transparently for interoperability with `cmdkey.exe`
  and third-party Windows software. Custom attributes use `CREDENTIAL_ATTRIBUTEW`.
- **macOS Keychain:** Stores generic passwords (`kSecClassGenericPassword`). Custom attributes
  and metadata serialize to structured JSON in `kSecAttrGeneric`. Non-interactive testing
  supports isolated keychain search lists (`SecKeychainCopySearchList`).
- **Linux Secret Service & Keystores:** Connects to the D-Bus session bus via `brodbus` and
  `sd-bus` to communicate with GNOME Keyring or KWallet. Enforces strict 2-second timeouts to
  prevent hangs in headless environments. When no daemon is available, falls back to
  `FileKeystore` (`~/.local/share/brocred/credentials.store` with POSIX `0600` mode and atomic
  temp staging) or `MemoryKeystore`.

### Linux Desktop Shell Agents

For desktop shells acting as their own session, brocred provides standard Linux session
services:
- **`PolkitAgent`:** Registers as `org.freedesktop.PolicyKit1.AuthenticationAgent`, routing
  authentication requests to the shell's prompt handler and completing them with PolicyKit.
- **`SecretServiceProvider`:** Serves `org.freedesktop.secrets` (collections, items, `plain`
  and `dh-ietf1024-sha256-aes128-cbc-pkcs7` sessions backed by OpenSSL libcrypto), allowing
  browsers and `secret-tool` to store credentials in any `CredentialStore`.

## Building & Testing

`brocred` lives in `helm/libs/brocred` and builds automatically into `helm_desktop` (`src/desktop/CMakeLists.txt`) with `BROCRED_ENABLE_API=ON`, mounting `bro.cred` into `helm` and `helm-headless`.

### Platform Dependencies

- **Linux:** `brodbus` (resolved by `helm`'s `src/desktop/CMakeLists.txt`), `libsystemd-dev` (sd-bus >= 246), `libssl-dev` (OpenSSL libcrypto), and `libpam0g-dev` (`BROCRED_WITH_PAM`).
- **Windows:** MSVC 2022+; links `advapi32`, `winbio`, `windowsapp`.
- **macOS:** Apple Clang (macOS 13+); links `Security`, `OpenDirectory`, `LocalAuthentication`, `Foundation`.

### Build & Test

`helm` embeds `brocred` with `BROCRED_ENABLE_API=ON` and `BROCRED_BUILD_TESTS=OFF`. From the `helm` repository root, run `helm`'s `bro.cred` JS binding test (`tests/desktop/cred/`):

```bash
cmake -B build-release -G Ninja -DCMAKE_BUILD_TYPE=Release -Dbro_DIR=../bro/build-release
cmake --build build-release --parallel 4
ctest --test-dir build-release -R desktop-cred --output-on-failure
```

To build and run `brocred`'s standalone C++ backend tests and `brocred_test_api` suite, configure `libs/brocred` directly from the `helm` repository root:

```bash
cmake -S libs/brocred -B build-brocred -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DFETCHCONTENT_SOURCE_DIR_BRODBUS=../brodbus \
  -DFETCHCONTENT_SOURCE_DIR_BRONZE=../bronze \
  -DFETCHCONTENT_SOURCE_DIR_BRASS=../brass
cmake --build build-brocred --parallel 4
ctest --test-dir build-brocred --output-on-failure
```

When an optional OS service or prerequisite tool is absent, tests exit with status `77` (CTest skip). Tests storing credentials in real OS stores isolate items with unique prefixes and clean up via RAII.

### Opt-In Tests

To protect developer workstations against unintended side-effects, sensitive authentication
tests require explicit environment variable opt-in:

| Environment Variable | Target Platform | Description & Safety Precautions |
|---|---|---|
| `BROCRED_TEST_AUTH=1` | Linux, Windows | Enables wrong-password verification attempts against the currently logged-in account in `test_*_verifier`. Because repeated wrong attempts trigger OS account lockout policies (Windows locks after 10 failed attempts; Linux `pam_faillock` after 3), this test is disabled by default. When omitted, verifier tests run only against accounts known not to exist. |
| `BROCRED_TEST_TEMP_KEYCHAIN=1` | macOS | Executes keychain tests against an unlocked temporary keychain made the default for the duration of the test. Necessary for headless or SSH CI sessions where the default login keychain is locked. It temporarily modifies the user's keychain search list and restores it upon completion. |

Enable `BROCRED_TEST_AUTH=1` or `BROCRED_TEST_TEMP_KEYCHAIN=1` only on disposable test machines
or VMs when running the standalone `build-brocred` CTest suite.
