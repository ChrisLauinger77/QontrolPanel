# HeadsetControl Integration

QontrolPanel integrates HeadsetControl as an in-tree CMake dependency. This lets the app show headset battery state and expose vendor-specific controls without shelling out to the HeadsetControl CLI.

## Build Integration

The root `CMakeLists.txt` expects HeadsetControl at:

```text
dependencies/headsetcontrol
```

Upstream writes `lib/version.h` into its source directory. QontrolPanel copies the pinned source into the build directory first, preserving the submodule unchanged, and adds the copy with:

```cmake
add_subdirectory("${HEADSETCONTROL_BUILD_SOURCE}" "${CMAKE_CURRENT_BINARY_DIR}/headsetcontrol" EXCLUDE_FROM_ALL)
```

The app links:

```cmake
headsetcontrol_lib
hidapi::hidapi
```

On MSVC, the project aligns the HeadsetControl runtime library with the main app:

```cmake
MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL"
```

This avoids mixing incompatible CRT settings between the application and vendored dependency.

## App-Side Classes

### `HeadsetControlMonitor`

`HeadsetControlMonitor` is the operational layer. It:

- owns the polling timer;
- discovers headsets through the HeadsetControl library;
- caches device state in `HeadsetControlDevice`;
- converts native battery status into app strings;
- computes capability booleans;
- exposes headset write operations;
- supports test profiles for UI development.

Important state includes:

- `m_cachedDevices`
- `m_headsets`
- `m_fetchTimer`
- `m_fetchIntervalMs`
- `m_hasSidetoneCapability`
- `m_hasHeadsetVolumeCapability`
- `m_hasLightsCapability`
- `m_hasLightColorCapability`
- `m_hasRotateToMuteCapability`
- `m_hasChatMixCapability`
- `m_hasVoicePromptsCapability`
- `m_hasEqualizerPresetsCapability`
- `m_hasEqualizerCapability`
- `m_hasInactiveTimeCapability`
- `m_hasBluetoothCallVolumeCapability`
- `m_hasBluetoothWhenPoweredOnCapability`
- `m_hasMicMuteLedBrightnessCapability`
- `m_hasVolumeLimiterCapability`
- `m_hasNoiseFilterCapability`
- `m_hasMicVolumeCapability`
- `m_hasAncCapability`
- `m_hasAncStartupModeCapability`
- `m_hasAncButtonModesCapability`

### `HeadsetControlBridge`

`HeadsetControlBridge` is the QML singleton. It:

- owns the dedicated monitor thread independently of AudioWorker;
- exposes copied `HeadsetControlState` snapshots to QML;
- exposes `Q_INVOKABLE` commands for UI controls;
- connects monitor signals to QML notifications;
- tracks low-battery notification state;
- provides `batteryIcon` for presentation.

QML should use the bridge rather than holding a monitor pointer directly.

### `HeadsetControlDevice`

`HeadsetControlDevice` is a Qt metatype struct used for cached device data:

- `deviceName`
- `vendor`
- `product`
- `vendorId`
- `productId`
- `batteryStatus`
- `batteryLevel`
- `timeToFullMinutes`
- `timeToEmptyMinutes`
- `chatMix`
- `micMuted`
- `micAttached`
- `sidetoneLevel`
- `headsetVolumeLevel`
- `settingLevels` (last readings of the shared settings listed under [Setting read-back](#setting-read-back); unknown values are absent)
- `equalizerPreset` (last reading: `-1` unknown, `EQUALIZER_PRESET_CUSTOM`, or a preset index)
- `capabilities`

It represents app-facing data and should not grow protocol-specific behavior.

`vendor` and `product` use HeadsetControl's UTF-8 vendor and product names, falling back to the hexadecimal USB IDs when unavailable. Read the product name after device queries such as `getBattery()`: opening a dongle can refine it to the paired headset's name.

The state snapshot and bridge expose `displayName` for the tray tooltip, panel footer tooltip, and settings heading. It uses the product name, falling back to the generic driver `deviceName`. The driver name and VID/PID-based matching and settings identity remain unchanged. In test mode, the display name is `HeadsetControl Test device`.

## Settings

Relevant settings live in `UserSettings`:

- `headsetcontrolMonitoring`
- `headsetcontrolLights`
- `headsetcontrolLightColor` (global RGB color, `#rrggbb`, default `#ffffff`)
- `headsetcontrolRotateToMute`
- `headsetcontrolVoicePrompts`
- `headsetcontrolEqualizerPreset` (legacy fallback for a headset without a saved selection)
- `headsetcontrolEqualizers` (per VID/PID/driver-name custom/preset selection and custom band values)
- `headsetcontrolInactiveTime`
- `headsetcontrolSidetone`
- `headsetcontrolSidetoneSwitches` (per VID/PID/driver-name boolean)
- `headsetcontrolHeadsetVolume` (-1: not set; otherwise 0–128 hardware volume)
- `headsetcontrolBluetoothCallVolume` (-1: not set; 0–100)
- `headsetcontrolBluetoothWhenPoweredOn` (-1: not set; 0–1)
- `headsetcontrolMicMuteLedBrightness` (-1: not set; 0–3)
- `headsetcontrolVolumeLimiter` (-1: not set; 0–1)
- `headsetcontrolNoiseFilter` (-1: not set; 0–2)
- `headsetcontrolMicVolume` (-1: not set; 0–128)
- `headsetcontrolAnc` (-1: not set; 0 off, 1 noise cancelling, 2 ambient sound)
- `headsetcontrolAncStartupMode` (-1: not set; 0 off, 1 noise cancelling, 2 ambient sound, 3 last mode at power-off)
- `headsetcontrolAncButtonModes` (-1: not set; nonempty bitmask: 1 off, 2 noise cancelling, 4 ambient sound)
- `headsetcontrolFetchRate`
- `headsetcontrolLowBatteryThreshold`
- `enableNotifications`

Microphone noise filter, Bluetooth at power-on, and Bluetooth call volume are write-only preferences. Microphone volume, volume limiter, inactive time, and mic mute LED brightness are readable on some headsets and write-only on the rest; see [Setting read-back](#setting-read-back). Except for inactive time, which defaults to 30 minutes, they default to `-1` ("Not set") and are omitted from hardware writes until the user chooses a value. On/off preferences use `0` for off and `1` for on; the first tray toggle from "Not set" explicitly selects on. Choosing "Not set" again stops future restoration without changing the headset's current value. Where a preference cannot be read back, the UI displays the saved desired value.

Light color uses the set-only `CAP_LIGHT_COLOR` capability and applies to every LED zone. The swatch shows the saved desired color, not a hardware reading. Loading or setting it accepts only `#` followed by six hex digits and normalizes to lowercase; malformed persisted values fall back to white. Black (`#000000`) is valid and some devices may treat it as off.

Sending a color turns the lights on, so the monitor sends it only when the desired lights toggle is on or the headset has no `CAP_LIGHTS` toggle. Writes always apply lights before color. Turning lights off and on invalidates the color acknowledgement so the saved color is restored after plain on; reconnects replay both in the same order. The Lights card supports color-only headsets and disables its swatch while the lights toggle is off. Color is available only in settings, with no tray action.

The pinned HeadsetControl revision `7b760dd` advertises light color only on the synthetic test device, in all supported profiles except 10. Profile 3 shows the color control; profile 10 hides it. Its Corsair Virtuoso XT/SE support includes the lights toggle but not light color, and no app-side device list enables this control.

When adding a headset preference, keep persisted settings, bridge state, monitor behavior, and QML controls in sync.

ANC mode, startup mode, and button cycle are also write-only preferences, using `CAP_ANC`, `CAP_ANC_STARTUP_MODE`, and `CAP_ANC_BUTTON_MODES`. The pinned library supports these on Sony InZone H9 II and the synthetic test device. All three default to `-1`, so opening the settings pane or starting monitoring does not write an ANC preference. Selectors and tray checkmarks show the saved desired mode, which can differ from the mode chosen on the headset itself. Selecting "Not set" stops restoration without changing the current hardware state.

The button-cycle checkboxes store one bitmask so changes cross threads and reach `setAncButtonModes()` as one operation. Settings reject empty or invalid masks; invalid persisted masks load as unset. The worker also rejects empty or invalid masks before calling the library. Once a cycle is chosen, the last checked box is disabled until another mode is added; "Not set" relinquishes the preference explicitly. Test profile 3 accepts all three ANC writes; profile 1 fails them and exercises unset guards, acknowledgement deduplication, bounded retries, and manual-refresh recovery.

## QML Integration

The HeadsetControl settings UI lives in:

```text
qml/SettingsPane/HeadsetControlPane.qml
```

UI controls should bind to capability properties so unsupported headset functions do not appear as broken controls. Prefer this pattern:

1. Read support from `HeadsetControlBridge.has...Capability`.
2. Read the saved value from `UserSettings`, or the bridge's effective value for a setting with read-back.
3. On user interaction, call the bridge setter, which persists the desired value. The bridge also observes settings changes made elsewhere.
4. Let bridge signals refresh UI state after polling.

## Custom graphic equalizer

`HeadsetControlPane.qml` places the custom editor immediately after the preset selector. Devices advertising `CAP_EQUALIZER` get a custom-curve switch and a horizontal row of vertical band sliders. Band count, baseline, range and step come from `getEqualizerInfo()`; no frequencies are invented because this metadata does not provide them. Sliders write on release; keyboard and wheel changes write one completed edit. Controls are disabled until the band layout is available.

`UserSettings.headsetcontrolEqualizers` stores a bounded map keyed by the monitor's existing `VID:PID:driver name` identity, for example `f00b:a00c:HeadsetControl Test device`. Each entry contains `custom` (the selected mode), `preset` (the preset index), and `bands` (the retained custom curve). Devices without an entry use the existing `headsetcontrolEqualizerPreset` fallback. This preserves old preferences without migrating model identities. Identical physical headsets still share a key under the upstream discovery limitation.

Turning custom mode on restores the saved curve, or starts from the selected preset's curve when available, or the reported baseline. **Start from preset** copies a supplied preset curve and activates custom mode in one saved change. Selecting a normal preset deactivates custom mode while retaining its curve. Per-device mode, preset and curve changes persist atomically through one settings value; rejected saves retain the accepted UI state and do not enqueue hardware writes.

The bridge exposes band values as a Qt list model and sends the entire copied settings map to the monitor. The monitor selects the entry for its own active device, clamps finite values to the layout's range and step, rejects a mismatched band count, and uses the existing desired-settings acknowledgement and bounded retry path. Presets and custom curves are mutually exclusive; an acknowledged curve is not replayed by polling or unrelated setting changes. On a headset without preset read-back, reconnecting restores the active selection once. No headset reports its current band values: the editor shows saved desired values.

### Active preset read-back

`canRead(CAP_EQUALIZER_PRESET)` gates one `getEqualizerPreset()` call per poll on reachable headsets. The monitor publishes the result as `activeEqualizerPreset`, separate from the saved entries: `-1` is unknown, `EQUALIZER_PRESET_CUSTOM` (`0xFF`) is a successful reading of a curve that matches no selectable preset, and other values are preset indexes. A reading is never adopted into `headsetcontrolEqualizers` or `headsetcontrolEqualizerPreset`, and never supplies band values.

These headsets keep whatever is active. Connecting, polling, and settings snapshots do not restore a saved preset or curve, and do not run the layout bootstrap. Only an explicit edit writes: the bridge saves the entry and then sends `editEqualizer()` with a copy of the entry, the device key, and a revision. Selecting the already saved entry again still writes, because the hardware may differ. Edits for another headset are discarded, an edit made just before a disconnect waits for the same headset, and three failed writes drop the edit so that polling cannot replay it. Releasing an unmoved band slider is not an edit.

The bridge's `equalizerPreset` is the reported index on these headsets, or `-1` for a custom curve or an unknown preset; it remains the saved selection elsewhere. `customEqualizerReported` distinguishes the two `-1` cases, shown as "Custom" and "Unknown" in the preset selector. A reported index without a known preset also counts as custom. The custom-curve switch is on when the saved entry selects the curve and the headset does not report a different preset. A saved curve equal to a preset reads back as that preset, so the switch stays on in that case. The app cannot tell whether a reported custom curve is still the one it wrote, so the pane states that the bands show the saved curve.

Metadata getters run on the monitor thread and perform no HID reads. After a preset command, the monitor immediately refreshes `getEqualizerInfo()` on that same `Headset` instance. This exposes the PRO X 2 layout as soon as its equalizer backend has been initialized. A saved custom curve with an initially unknown layout first uses its saved preset to initialize that backend, then applies the validated curve. Validated layout metadata is retained across same-device rediscovery so preset mode keeps the editor available. A replacement handle is initialized only when a pending curve needs writing; ordinary polls issue no extra EQ commands. A successful bootstrap invalidates the previous curve acknowledgement and restores the pending custom curve. The synthetic test device reports ten bands from -12 to 12 in steps of 0.5; reliability tests cover the layout, storage, clamping, mode changes, single-write acknowledgement, retry exhaustion and reconnect restoration.

Parametric EQ is deferred. A follow-up needs a per-device band schema containing frequency, gain, Q factor and filter type; validation against `getParametricEqualizerInfo()` ranges and gain step; filter choices gated by `1 << EqualizerFilterType`; a model/editor for those fields; and mutually exclusive graphic/parametric selection through the same desired-settings path before calling `setParametricEqualizer()`.

## Polling Lifecycle

The monitor starts only when enabled. On start it:

1. Applies test-device configuration if test mode is enabled.
2. Immediately fetches headset information.
3. Schedules the single-shot timer after polling completes, with a minimum 60-second interval.
4. Emits monitoring-state and data-change signals.

On stop it:

1. Stops the timer.
2. Clears cached devices and headset handles.
3. Resets capability flags and device state.
4. Emits state-change signals so QML clears stale UI.

## Battery and ChatMix

Battery state is normalized for QML as:

- `BATTERY_AVAILABLE`
- `BATTERY_CHARGING`
- `BATTERY_UNAVAILABLE`

Battery level uses `-1` when unavailable. The cache, snapshot, and bridge also carry `timeToFullMinutes` and `timeToEmptyMinutes`, copied from the optional fields in the same `getBattery()` result. Missing or negative estimates become `-1`; subsequent reports without estimates, failed polls, device changes, and shutdown clear earlier values. Reading estimates does not issue extra HID requests.

`HeadsetBattery.formatTime()` is shared by the tray tooltip and settings battery label. Charging uses only time to full; available/discharging uses only time to empty. Unknown estimates and other battery states produce no text. Values below 60 minutes use minutes, and longer values round to the nearest whole hour, for example "about 1 h to full" or "about 5 h left". These are the last device estimates, refreshed at the existing fetch rate.

The pinned test device's profile 2 reports 50% charging with 60 minutes to full. Selectable profiles 6 and 7 report 720 and 72 minutes to empty. Upstream profile 0 additionally reports 302 minutes to empty, but QontrolPanel's profile selector supports 1–8 and 10–12 (default 3). Profile 8 reports charging with level `-1` and no estimates, as some HyperX and Sony headsets do while charging. Profile 10 exposes only sidetone, lights and battery, with no read-back; profile 9 remains reserved and unavailable. Profile 11 reports a custom equalizer curve and profile 12 reports an inactive time of 0 (never). Profile 3 omits both estimates; profiles 1, 4, and 5 fail the battery query.

`HeadsetBattery.formatLevel()` formats the level for the tray tooltip and settings battery label. An unknown level is never shown as `-1%`: charging shows "Charging" and other states show "Battery level unknown". The bridge's `batteryIcon` shows only the charging symbol while charging without a level.

ChatMix uses `-1` when unavailable and otherwise follows the HeadsetControl value range. Application-side ChatMix behavior is coordinated with `AudioBridge`, which applies volume changes to configured communication apps and restores original volumes when needed.

## Microphone status readings

The device cache, state snapshot, and bridge expose `micMuted` and `micAttached` as `-1` (unknown), `0` (unmuted/detached), or `1` (muted/attached). `updateDeviceCache()` reads each supported status once per poll on the monitor thread, after the headset passes the battery reachability check. Failed, unsupported, or skipped reads remain unknown; a later poll or disconnect clears an earlier reading. Bridge getters and UI bindings only read copied snapshots and never query HID.

Mute status uses `CAP_MICROPHONE_MUTE_STATUS` and `getMicMuteStatus()`. On the supported Corsair Void and Wireless V2 families, muted means the boom is flipped up; the same API also covers Audeze Maxwell/Maxwell 2, HyperX Cloud Alpha S, and Sony InZone H9 II. Attachment uses `CAP_MICROPHONE_ATTACHMENT_STATUS` and `getMicAttachmentStatus()`, currently supported by Sony InZone H9 II. Capability detection comes from the pinned library rather than an app-side device list.

These queries can issue additional battery requests, wake handshakes, or key reads, including a roughly 3.75-second timeout on an offline Maxwell. They run at the existing fetch rate (at least 60 seconds), without a separate timer or write retry. The tray mute text and both settings status lines say "last reading"; unknown values are hidden. Test mode reports unmuted (`0`) and attached (`1`). The synthetic error profile remains selectable for write-retry testing, but its failed battery query skips microphone reads.

## Sidetone mode and read-back

HeadsetControl revision `782193815ca38f89730a11e256786e85599ab1d7` provides `Headset::getSidetoneMode()`. The monitor checks `CAP_SIDETONE` for control support and reads mode metadata without opening HID. The pane hides unsupported controls, shows a switch for `OnOff`, and uses the 0–128 slider for `Levels` and `Unknown`. A connection or mode change cancels an unfinished press or drag.

Switch edits save a boolean in `headsetcontrolSidetoneSwitches` under the same VID/PID/driver-name key as equalizers. Without an entry, zero in `headsetcontrolSidetone` means Off and any positive level means On. Binary reads and edits leave the slider preference intact. A write-only headset restores a saved preference once per connection, using 0 or 128 for the switch. A missing slider setting retains the original default of zero. Older releases restored Off on write-only devices even when the unchanged default had never been saved.

The bridge saves a completed edit before queuing it with the original device key and advertised mode. A reconnect with the same key and mode still accepts that explicit edit, including on readable devices. A late edit can correct a write-only device that restored an older copy of the same preference. Slider levels are shared across level devices, while switch edits apply only to the matching key. If a different headset or mode is active when the command arrives and restoration does not apply, the monitor reports the error and discards the command. A returning readable headset supplies its current value. Write-only headsets still restore saved preferences.

The device cache, state snapshot, and bridge expose `sidetoneLevel` on the normalised 0–128 scale, or `-1` when unknown. Reachable devices advertising `CAP_SIDETONE_STATUS` are queried during polling, before pending settings are applied. Both controls use pending edits first, then the reported level, then the saved preference.

The monitor keeps one pending sidetone edit with its device key, mode, normalized value and revision. A successful write, a matching reading or an already acknowledged value completes the edit. Matching values require no setter. A newer edit replaces it and stopping monitoring clears it. Empty polls and transient write failures preserve the edit for the same device and mode. After three failed writes to a readable headset, the monitor reports the limit once and adopts the next valid reading, even if it equals the level before the edit. Refresh cannot replay an exhausted edit. A new explicit edit starts a fresh retry budget.

Only the target device and mode defer adoption while the edit is pending. A valid reading from a different slider supersedes the pending slider edit and becomes the shared preference for future restores. Independent switch preferences remain separate. A different write-only device may restore its saved preference without acknowledging the original edit. On monitoring restart a readable headset supplies the initial level, while a write-only headset restores the saved preference.

Without a pending edit for the preference, the monitor adopts the first successful reading or a change from the last applied level as both its desired value and its new baseline. It clears sidetone retries and signals the bridge to update `UserSettings`. The bridge suppresses write feedback during adoption; unrelated settings snapshots omit sidetone. The bridge tracks the last edit revision separately for the shared slider and each switch key. A reading older than the last edit to that preference cannot overwrite it. Failed initial reads leave the level unknown and do not restore the default zero; explicit user edits can still write.

Only readable devices update the displayed level from a successful acknowledgement. For write-only devices the reported level stays at `-1`. While a command is pending, the bridge exposes its requested level separately so consecutive wheel edits accumulate. Snapshots carry the processed request revision; only completion of the latest request releases that optimistic value, including on failure. Subsequent polls adopt changes made on the headset or in another application. The baseline resets when monitoring stops or the active headset changes. Devices without read-back retain saved-level restoration and bounded write retries.

The upstream test device reads back a fixed level of `85`. Slider edits still call `setSidetone`; the next fetch returns to `85`, simulating an external change. Reliability tests filter discovery to this synthetic device before any queries or writes, and cover first-read adoption, explicit writes, external changes, reset, and unrelated settings updates. Policy tests additionally cover failed reads, retries, and write-only headsets.

## Hardware headset volume

The "Headset volume" slider controls the headset's own hardware level, independently of the Windows endpoint volume. `CAP_HEADSET_VOLUME` gates the control; `canRead(CAP_HEADSET_VOLUME)` separately gates polling and the `canReadHeadsetVolume` bridge property. With the pinned library, Logitech ASTRO A50 Gen 5 and the synthetic device support both reads and writes; test profile 6 is write-only. Future devices can advertise read support without an app-side model list.

`headsetcontrolHeadsetVolume` defaults to `-1` ("Not set"). The bridge copies the saved level to the worker at startup and observes subsequent changes without requiring the settings pane to be open. Unrelated settings snapshots omit this value, just as they omit sidetone, so they cannot reintroduce a stale level after adoption. Explicit commands are clamped to 0–128 before calling `setHeadsetVolume()`; unset never becomes a hardware write.

Readable, reachable devices are queried once per existing poll, before pending writes. The cache, snapshot, and bridge expose the normalized `headsetVolumeLevel`, or `-1` when unknown. Hardware volume uses `HeadsetLevelPolicy`. A first successful read or an observed change establishes the desired level and baseline, clears retries, and updates saved settings without echoing a write. Failed initial reads do not restore a saved level over an unknown device state. Explicit slider edits still work, with bounded retries, same-value manual retry, revision-guarded adoption, and a pending level that keeps rapid wheel edits stable until the latest acknowledgement. Disconnect and shutdown clear the reading and baseline.

Write-only devices restore only a saved explicit level. Successful write acknowledgements do not populate read-back state; the slider shows the saved choice and labels read-back as unavailable. "Not set" stops restoration without changing hardware. Readable devices can subsequently adopt their actual level again. The slider uses the result's normalized `volume`, not its native `device_volume` steps; readable acknowledgements honor the normalized level returned by the library.

The pinned test device reads back normalized level `77` (native step `15` in the `0–21` range). A slider write succeeds, and the next fetch returns to `77`, simulating a hardware wheel change. Profile 6 accepts writes while reporting no read-back; profile 1 exercises failed writes, retry limits, and recovery. Tests filter discovery to the synthetic device before querying or writing. Real ASTRO hardware and installed-app interaction still require manual validation.

## Setting read-back

Microphone volume (0–128), volume limiter (0–1), inactive time (0–255 minutes, 0 = never), and mic mute LED brightness (0–3) use one shared path. `readableSettings()` in `headsetcontrolmonitor.cpp` maps each desired-setting key to its capability, and `canRead()` alone decides whether a headset is queried. With the pinned library that is the SteelSeries Arctis Nova 5 for all four, the Nova 5X for microphone volume and limiter, and the synthetic device except in profiles 6 and 10.

Each reachable, readable headset is queried once per poll, before pending edits are applied. A failed read or a value outside the range returned by the library is unknown (`-1`), never zero, and causes no write. The first successful reading and later external changes become the desired value and baseline, and the bridge stores them in `UserSettings` without sending them back.

A readable headset is written only by `editSetting()`, which carries the value, a per-setting revision, and the device key the user was looking at. As with sidetone, an edit survives a disconnect of its own headset, is discarded if another headset has taken over, and is superseded by a reading from another headset. After three failed writes the edit is dropped and the next reading wins. Unrelated settings snapshots omit these four values. Write-only headsets still restore the saved value once per connection, and an acknowledgement never counts as a reading.

The bridge exposes the effective value (`micVolume`, `volumeLimiter`, `inactiveTime`, `micMuteLedBrightness`: pending edit, then reading, then saved choice), the bare reading (`...Level`), and `canRead...`. The pane says so while a readable setting has no reading and shows the saved choice instead. "Not set" cancels an edit; the next reading then replaces it on a readable headset. The tray limiter toggles the effective value.

The inactive-time slider normally goes up to 90 minutes. It expands to show a longer hardware reading, pending edit or saved fallback without shortening the timeout. Individual devices can have narrower limits.

The app reads the noise filter on no headset, although the library can: it stays a write-only preference.

Reliability tests inject readings, failures, and device keys into the synthetic device, and count successful writes. The readings, writes, and saved state on real Nova 5/5X, Audeze Maxwell 2, and ATK Neptune hardware require manual validation.

## Error Handling

HeadsetControl API calls return result objects. App code should:

- validate capability before writing;
- validate that a headset is connected;
- clamp user-provided values to supported ranges;
- log failure details from `result.error().fullMessage()`;
- avoid throwing exceptions through QML.

The monitor never reads GUI-owned UserSettings. The bridge sends copied desired values, and the monitor records applied values only after successful writes. Failed settings are retried at most three times per desired value and active headset; a manual refresh resets the retry budget. An explicit sidetone edit also resets its budget, including a same-value retry. Exceptions and result errors become a visible bridge error. Duplicate setters with unchanged values do not duplicate successful HID writes.

In test mode, the synthetic device stays selectable in profile 1 despite its failed battery query, so the settings controls and retry errors remain visible. The pinned library's noise-filter setter fails in that profile; its microphone-volume, LED, limiter, and Bluetooth setters still succeed. Tests use the synthetic device only, covering successful writes, unset guards, capability changes, retry exhaustion, and recovery through refresh. No HeadsetControl source changes are needed.

The active device key uses VID/PID/name rather than enumeration index. Battery matching to audio endpoints remains model-based (VID/PID). The pinned upstream library deduplicates identical VID/PID devices and resolves HID paths by model, so this app cannot reliably select two physically distinct identical headsets. That requires a HeadsetControl fork/upstream change; it must not be patched in this submodule.

## Updating the Vendored Dependency

The release candidate build uses the recorded submodule revision. The scheduled updater proposes a pin change and dispatches `ci.yml` for validation without artifact uploads. Release candidates are built manually after merging the update. For intentional local dependency evaluation:

```pwsh
git submodule update --init --recursive --remote --checkout dependencies/headsetcontrol
```

After updating:

1. Build QontrolPanel in Release.
2. Check that `headsetcontrol_lib` still exports the API used by `HeadsetControlMonitor`.
3. With the [project triplet](BUILD.md#install-dependencies), run `./tools/check_hidapi.ps1` after installation to confirm the package neither contains nor imports `hidapi.dll`.
4. Exercise the HeadsetControl settings pane.
5. Test at least one real supported headset when changing protocol behavior.

## Where Changes Should Go

| Change type | Preferred location |
| --- | --- |
| New headset protocol or vendor quirk | A HeadsetControl fork and upstream pull request; then a reviewed submodule pin update |
| New HeadsetControl capability mapping | `HeadsetControlMonitor` |
| New QML property or command | `HeadsetControlBridge` and `HeadsetControlMonitor` |
| New user setting | `UserSettings` and `HeadsetControlPane.qml` |
| UI-only layout or labels | `qml/SettingsPane/HeadsetControlPane.qml` and translations |
| Packaging/runtime dependency fix | Root `CMakeLists.txt` |

Keep app-side code focused on orchestration and presentation; keep device protocol details in HeadsetControl.
