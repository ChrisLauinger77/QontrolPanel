# QontrolPanel Architecture

QontrolPanel is a Windows desktop utility built with Qt 6, C++20, QML, Windows system APIs, and a vendored HeadsetControl library. The application runs primarily as a tray-resident audio panel: a single process owns the QML user interface, exposes native Windows functionality through QML singleton bridges, and keeps long-running system watchers behind C++ managers.

## Repository Layout

| Path | Purpose |
| --- | --- |
| `CMakeLists.txt` | Main Qt/CMake build, QML module registration, translation generation, install/deploy rules. |
| `src/` | C++ implementation files for application startup, bridge objects, Windows integrations, audio, monitor, media, power, updater, and settings behavior. |
| `include/` | Public headers for the C++ classes used by the application. Most QML-facing classes are declared here. |
| `qml/` | Main QML windows, panels, settings panes, common controls, and singleton QML helpers. |
| `resources/` | Qt resource collections for icons, sounds, and Windows resources. |
| `i18n/` | Qt Linguist `.ts` translation source files. |
| `i18n_compiled/` | Compiled translation metadata and generated outputs used by release workflows. |
| `cmake/` | Supporting CMake scripts: language metadata, the recorded vcpkg baseline, and the vcpkg triplet. |
| `dependencies/headsetcontrol/` | Vendored HeadsetControl source used as a CMake subdirectory. |
| `tools/` | Installer, release provenance, and translation progress support files. |
| `tests/` | Portable and Qt reliability, tray menu, and settings UI tests. |
| `docs/` | Architecture, build, HID, HeadsetControl, reliability, and website documentation. |
| `site/` | Static project homepage published through GitHub Pages. |
| `.github/workflows/` | CI, translation, release (including WinGet publication and the Scoop update request), HeadsetControl update, website, and Claude workflows. |

## Runtime Shape

`src/main.cpp` creates a `QApplication`, configures application metadata, and enforces a single-instance behavior through a `QLocalSocket` named `QontrolPanel`. If another instance already exists, the new process sends `show_panel` to the existing process and exits.

The first process creates `PanelEngine`, which:

- initializes persistent user settings;
- prepares the media service; its bridge controls monitoring from saved preferences;
- creates the `QQmlApplicationEngine`;
- loads the `ChrisLauinger77.QontrolPanel` QML module and `Main.qml`;
- registers a tray icon image provider;
- listens for single-instance messages through `QLocalServer`;
- installs a Windows foreground-window event hook while the panel is visible so the panel can hide when focus moves outside its grouped native surfaces.

The UI is QML-first. Native behavior enters QML through C++ classes marked with `QML_ELEMENT` and, for app-wide state, `QML_SINGLETON`.

## Main Native Components

### Panel and Application Lifecycle

- `PanelEngine` owns the QML engine and coordinates the main controls and media panel windows as one focus group.
- `SystemTray.qml` and related tray icon support expose the app as a tray utility.
- `TrayMenu` renders the tray context menu with a scoped Qt Widgets Fusion style and the app's effective color scheme. QML supplies the labels, capability flags, checked states, icons, and action IDs; the native tray icon requests this independent popup on a context activation. Output and input sections independently list devices at the top level when multiple devices are available, with the current default marked by a separate checkmark and a semibold name; otherwise they retain their disabled status labels. `FilteredDeviceModel.devices` supplies reactive value snapshots for device/default changes and custom name/icon edits. Actions use device IDs, and `AudioBridge` validates them against the matching model before asynchronously switching both default and communications roles through `AudioManager`. A scoped Fusion proxy style reserves a separate checkmark column when a menu contains both checkable actions and icons, keeping device icons visible and hover highlighting independent of the active-device marker. Icon masks are tinted for normal, selected, and disabled states, with a bounded cache keyed by source, tint colors, size, and display scaling. Data-only updates preserve menu actions and keyboard selection; added or removed devices may close the menu.
- `StartupShortcutBridge` manages startup shortcut behavior.
- `LanguageBridge` applies the selected Qt translation and asks the QML engine to retranslate.
- `LogManager` keeps a mutex-protected 500-entry history and coalesces UI snapshots, including before the debug pane has been opened.

### Settings

`UserSettings` is a QML singleton backed by Qt settings-style persistence. It exposes configuration for panel layout, visible components, language, global shortcuts, ChatMix, HeadsetControl polling, monitor controls, notifications, media overlay, power menu behavior, and slider sensitivity.

When adding a setting, update all relevant layers:

1. Add the property, getter, setter, signal, member, default, load, and save behavior in `UserSettings`.
2. Bind the setting in QML.
3. Wire any bridge or manager behavior that should react to the setting.
4. Add translation strings if the UI exposes labels or help text.

### Audio

`AudioManager` contains the low-level Windows audio session and endpoint work. `AudioBridge` is the QML-facing singleton that exposes:

- output and input volume/mute;
- default input/output device selection;
- application/session volume and mute control;
- grouped application mixer models;
- communication app lists for ChatMix behavior;
- custom names, icons, locks, and background mute state;
- input/output/application audio level monitoring.

Audio runs in a COM MTA. Native callback targets are invalidated before callback unregistration. Session IDs come from Core Audio's session instance identifier. `audiotypes.h` contains portable values; `audiomodels.*` exposes them to QML and preserves model indexes when row identity is unchanged. `nativeimage.*` provides shared QImage conversion for audio and media workers.

`AudioBridge` still owns grouping and ChatMix policy, while `JsonStore` handles bounded, schema-checked reads and atomic JSON writes. Only mute changes owned by background mute are restored.

#### Application identity

Each session carries a display name (`name`), executable basename (`executableName`), real path (`executablePath`) and application identity (`executableId`). `applicationidentity.h` derives the identity from the executable path the `AudioWorker` already queries: separators are normalized to `/`, extended-length and NT prefixes are removed, repeated and trailing separators are collapsed, and the result is case-folded. If the process denies the usual path query (for example an elevated application) or the `MAX_PATH` result may be truncated, the worker asks for the full image name with limited query rights and derives the basename from it; a session-provided display name is kept, and a missing one comes from the file's version information or basename. A possibly truncated path that cannot be confirmed is never used as an identity; such sessions use the path-less fallback. Without any path, the identity falls back to `session:` plus the case-folded session display name. System sounds always use `system:sounds`, independent of the UI language.

After case folding, Squirrel version folders such as `app-1.0.9180` and `app-1.0.0-beta1` become `app-*`. The version must contain at least two dotted numeric components. Directly under `WindowsApps` on any drive, MSIX package folders become `name_*_arch_resourceId_publisherId`. Only the four-part version changes. Numeric folders such as Chrome's `Application/131.0.6778.86` stay intact.

Identities are lookup keys. The literal `*` cannot occur in a Windows file name. Icon and version queries use the real executable path, and the UI shows that path while a session is available. When two versions have sessions at once, the group uses the path and icon of the highest numeric version, preferring a release over its prerelease. If that version has no icon, the group uses an available icon from another live session. The hotkey list falls back to the stored key when the application is absent.

The application mixer groups by identity. Installations that share a basename, such as Google Chrome, Chromium and Slimjet (`chrome.exe`), are separate top-level entries; sessions of one installation stay grouped. Session models, group volume/mute, audio-level aggregation and targeted model updates are keyed by identity. Rows with equal display names are ordered by identity so data-only snapshots never reset the model. The mixer tooltip, renaming pane, hotkey picker and hotkey list show the executable path to tell such installations apart.

Stream indexes remain scoped to the executable basename, exactly as before. Per-stream renames and locks are keyed by display name and stream index, so installations sharing a basename must never receive the same index; within one group the indexes may therefore have gaps.

#### Application rules

Executable renames, background mute, remembered volumes and app volume hotkeys resolve rules in this order:

1. a rule for the exact identity;
2. otherwise a legacy rule for the executable basename.

When multiple entries in one policy file normalize to the same key, the last entry in file order wins, including background mute exceptions. Loading resolves duplicates in memory before hotkey registration. The file stays untouched until the next successful save of that policy.

New and edited rules are always stored for the identity. Legacy basename rules from earlier versions are never rewritten implicitly and keep applying to every installation that has no rule of its own; an ambiguous legacy rule therefore applies to all matching installations rather than one chosen arbitrarily. When a user turns a legacy-derived setting off for one installation, an installation-specific override records that: an empty custom name in `executablenames.json`, or a `!`-prefixed identity entry in `backgroundmute.json`. A legacy hotkey controls every installation with that basename that has no hotkey of its own. The policy files keep their existing schemas; identities are stored in the existing key fields and are distinguishable because Windows file names cannot contain `/` or `:`.

Per-stream renames and locks keep their name and stream-index keys. ChatMix communication applications remain name-based by design: they match session or group display names that the user types.

Optional application-volume memory is also owned by `AudioBridge`. It stores one volume rule per application identity, falls back to a legacy basename rule, and applies it only when a new Core Audio session appears. Policy-generated writes carry a dedicated Core Audio event context so temporary ChatMix and restoration changes update the UI without replacing the remembered normal volume.

`WindowFocusManager` reports the foreground process's identity from the image path it already queries, so background mute distinguishes installations that share a basename. Background mute requires a path identity: path-less sessions and system sounds cannot report focus, so the rule is not offered or applied for them. When a surviving session stops matching a rule, for example because its identity falls back to a path-less one, the bridge restores the mute state it changed.

The audio worker performs background-mute changes. Before muting, it reads the session's native mute state, so it also re-mutes a session it owns that was unmuted manually. It keeps a set of the sessions it muted and unmutes only those sessions. Each request reports its result in order: whether it succeeded and whether the worker owns the session's mute afterwards. `BackgroundMuteTracker` (`include/backgroundmutetracker.h`) keeps the newest unanswered request for each session, and otherwise the ownership the worker last reported. The bridge uses that state to decide whether to send another request. A pending request is never overridden by a mute callback or snapshot, because those can be older than the request. Without a pending request, the bridge restores only owned sessions. It requests a mute for every unowned session, and for an owned session that the mixer reports as unmuted. A manual unmute in the background therefore lasts until the next session snapshot or focus change, as before. An unnecessary request only makes the worker check the native state again. A failed request leaves no state that blocks later requests. The bridge retries it up to three times, 500 ms apart, and after that waits for the next focus or session change. Switching between muting and restoring starts a new retry budget. Each timed retry belongs to the failed request that scheduled it. The retry is skipped if a newer request has been sent since, so an earlier attempt's timer cannot spend the retries of a newer attempt. When the worker stops, it restores the sessions it muted. Background-mute diagnostics omit session instance IDs, which can contain local paths and user names.

### Media Sessions

`MediaSessionManager` handles Windows media session monitoring and transport control. `MediaSessionBridge` exposes title, artist, art, playback state, source-reported transport capabilities, timeline state, and play/pause/next/previous/seek commands to QML. Timeline positions are normalized to the start of the current media item; seeking is limited to the source-reported seek range. Media monitoring is gated by user settings because it uses Windows media-session APIs and may not be needed by every user.

### Display and Brightness

`MonitorManager` is the QML-facing singleton. It delegates work to `MonitorWorker` running in a dedicated `QThread`. `MonitorManagerImpl` contains the Windows-specific implementation for:

- enumerating displays;
- using DDC/CI VCP code `0x10` for external monitor brightness;
- using WMI for laptop/internal display brightness;
- checking and toggling Windows Night Light;
- managing COM and WMI lifetime on the worker thread.

Display work should stay off the UI thread. New display operations should follow the existing async worker pattern.

### Power Actions

`PowerBridge` exposes shutdown, restart, sleep, hibernate, lock, sign out, switch account, and restart-to-UEFI actions. It also checks support state for sleep, hibernate, UEFI, and multiple-user switching. `PowerWorker` performs capability queries and actions off the GUI thread. Capability properties are cached and notify QML when ready. Failed operations are reported through the bridge and tray. When the power menu component is enabled, the panel footer's `PowerMenu` and the tray menu's Power submenu expose the same actions, capability states, and busy state; both route confirmed actions through the shared `PowerConfirmationWindow` countdown. Shutdown and restart allow Windows to negotiate application shutdown rather than forcing applications closed; existing confirmation preferences still apply.

### Global Shortcuts

`KeyboardShortcutManager` is both a QObject and a native event filter. It registers Windows hotkeys for panel toggling, ChatMix, microphone mute, and per-application volume controls. Hotkey IDs are stable for built-in shortcuts and allocated from `APP_HOTKEY_BASE_ID` for application-specific shortcuts.

## HeadsetControl Integration

The project builds a disposable copy of the pinned HeadsetControl submodule with `add_subdirectory`; this confines upstream source-directory generation to the build directory. QontrolPanel links to `headsetcontrol_lib` and `hidapi::hidapi`.

The integration has two app-side layers:

- `HeadsetControlMonitor` owns polling, capability detection, cached headset state, and write operations such as sidetone, lights, equalizer preset, inactive time, voice prompts, and rotate-to-mute.
- `HeadsetControlBridge` owns the headset thread independently of audio, sends copied desired settings, receives value snapshots, and handles low-battery notifications. Disabling audio does not stop headset controls.

See `docs/HEADSETCONTROL_INTEGRATION.md` for details.

## QML Module

The executable registers a Qt QML module:

```cmake
qt_add_qml_module(QontrolPanel
    URI ChrisLauinger77.QontrolPanel
    VERSION 1.0
    QML_FILES ...
)
```

Most UI is organized as:

- top-level surfaces: `Main.qml`, `MainMediaWindow.qml`, `SettingsWindow.qml`, `MediaOverlay.qml`, `PowerMenu.qml`;
- settings panes under `qml/SettingsPane/`;
- shared controls under `qml/Common/`;
- QML singletons under `qml/Singletons/`.

QML should call C++ through bridge methods and properties rather than duplicating native logic.

### Windows Backdrop Materials and Settings Chrome

`WindowsBackdrop` owns the native material lifecycle for the main controls panel, its separate media card, `MediaOverlay`, and `ChatMixNotification`. It dynamically enables Windows' acrylic window accent policy on each exact-size Qt window, with a theme-aware translucent luminosity color that keeps the live desktop hue visible behind these non-activating tray surfaces. The material is reapplied when a window becomes visible or the system color scheme changes.

The acrylic path is dispatcher-free and does not require the Windows App Runtime. This avoids coupling Qt's window lifecycle to CoreMessaging. If the compatibility API is unavailable, `WindowsBackdrop` uses the documented DWM transient system backdrop instead.

The settings window is a transparent Qt window whose native caption is removed by `WindowChrome` after HWND creation. On Windows 11 22H2 and newer, Qt Quick uses its OpenGL renderer and requests an alpha buffer before the first window is created; the default Direct3D swapchain is opaque to the DWM backdrop. Older Windows versions retain Qt's default renderer. Deployments include Qt's software OpenGL implementation so systems without a sufficient accelerated OpenGL driver can still render the application. Settings also deliberately avoids Qt's `FramelessWindowHint`, which would otherwise turn that surface into a layered window that cannot expose the DWM material correctly. The window requests the documented DWM main-window system backdrop (Mica) and extends the DWM frame through the client area, matching the material intended for long-lived Windows settings surfaces. `WindowChrome` owns its Windows native event handling and restores the expected move, resize, system-menu, minimize, maximize, title-bar double-click, and Snap Layout behavior. Closing the settings window, including through Alt+F4, hides the persistent QML window instead of destroying its HWND so this native chrome registration remains valid when the window is reopened.

Mica is exposed through the transparent Qt client area when Windows accepts the backdrop request. DWM owns the active-to-inactive material transition; QML does not observe focus to swap colors or reapply the backdrop. High Contrast, DWM composition, the Windows transparency-effects setting, and the native result are checked when the material is enabled; unavailable effects retain the standard opaque `Constants.panelColor` fallback. DWM does not reliably retheme a visible Mica surface after a Qt application color-scheme change, so the settings window uses the correctly themed opaque fallback for the remainder of that visible session and retries Mica after the window is hidden and reopened. Its setting cards use a single translucent layer fill so they remain distinct against either surface.

## Build and Deployment

The app targets Windows with Qt 6 and the MSVC `v143` toolset. CI hosts that toolset on Visual Studio 2026. The CMake build:

- requires CMake 3.30 or newer;
- defaults to the vcpkg toolchain at `c:/vcpkg/scripts/buildsystems/vcpkg.cmake`;
- uses C++20;
- requires Qt Core, Gui, Qml, Quick, Widgets, LinguistTools, and Network;
- requires `hidapi` through vcpkg;
- builds HeadsetControl from the vendored source tree;
- generates version, language, and Windows resource metadata;
- compiles Qt resources and translations;
- installs QML runtime dependencies with `qt_generate_deploy_qml_app_script`.

See `docs/BUILD.md` for local build instructions.

## Data Flow

Typical UI-to-native flow:

1. QML reads a bridge singleton property or calls a `Q_INVOKABLE`.
2. The bridge validates or normalizes input.
3. The bridge calls a manager or worker object.
4. Native code updates cached state.
5. Native code emits Qt signals.
6. QML bindings update automatically.

For slow or blocking Windows APIs, use the existing worker-thread pattern instead of calling directly from QML-triggered UI code.

## Design Principles

- Keep Windows API details in C++ managers and bridges, not in QML.
- Keep QML responsive by using async managers for polling or slow native operations.
- Prefer Qt models for list-like UI data.
- Keep user settings centralized in `UserSettings`.
- Do not edit the HeadsetControl submodule. Protocol changes belong in a fork and an upstream pull request; app orchestration belongs here.
- Update translations when changing user-visible strings.

## Ownership and shutdown

QML singletons use explicit factories. Most bridge objects are engine-owned; settings and logging are intentionally process-owned so workers and bridge destructors can still use them. The headset bridge is application-owned and explicitly shut down by `PanelEngine`. Windows attached surfaces remain tracked through guarded pointers.

Component preferences are observed in C++ so services do not depend on a particular QML settings page being instantiated. Workers receive copied inputs and publish values through queued connections. Audio and display callbacks include generation checks so retired workers cannot overwrite a restarted service's state.

`workerthreads.*` retires workers asynchronously: queued restoration requests run first, cleanup runs on the worker's own thread, then the thread exits and destroys its worker. No running QThread is deleted or force-terminated. `PanelEngine` destroys the QML engine synchronously and allows a combined ten-second deadline for retired workers. If a native driver remains blocked, the process exits without C++ static destruction, preventing global HID/COM teardown racing that driver. This is a failure path, not successful resource cleanup.

See [Reliability changes and validation](RELIABILITY.md) for remaining limitations and the hardware validation matrix.
