# HID Devices

QontrolPanel uses HID access through the vendored HeadsetControl library. The app itself does not implement vendor USB protocols directly; it links HeadsetControl and consumes its device abstraction.

## Dependency Chain

```text
QML HeadsetControlPane
        |
HeadsetControlBridge
        |
HeadsetControlMonitor
        |
headsetcontrol_lib
        |
hidapi
        |
USB HID headset
```

The [project vcpkg triplet](../cmake/triplets/x64-windows.cmake) links `hidapi::hidapi` statically into QontrolPanel. Both official package formats use the same executable. Local builds using the stock vcpkg triplet can still use shared hidapi.

## Device Support

Supported devices are defined in `dependencies/headsetcontrol/lib/devices/` and registered by the HeadsetControl library. The application currently consumes the capabilities reported by that library rather than maintaining a separate QontrolPanel support table.

Common supported capability families include:

- battery status and battery level;
- sidetone;
- lights;
- rotate-to-mute;
- ChatMix;
- voice prompts;
- equalizer presets;
- inactive time.

Not every headset supports every capability. UI controls should be hidden or disabled based on capability properties from `HeadsetControlBridge`.

## Capability Flow

`HeadsetControlMonitor` periodically refreshes headset state. It caches detected devices and exposes aggregate state for the first active headset through bridge properties:

- `deviceName`
- `batteryStatus`
- `batteryLevel`
- `batteryIcon`
- `chatMix`
- `equalizerPresetNames`
- `anyDeviceFound`
- capability booleans such as `hasSidetoneCapability` and `hasChatMixCapability`

When the monitor state changes, Qt signals notify `HeadsetControlBridge`, which forwards QML property notifications.

## Polling

Headset polling is controlled by user settings:

- `headsetcontrolMonitoring`
- `headsetcontrolFetchRate`
- `headsetcontrolLowBatteryThreshold`

The bridge applies the saved fetch rate before monitoring starts, with a minimum interval of 60 seconds. The monitor owns a dedicated worker thread independently of audio enablement.

Keep polling conservative. USB HID reads can be relatively expensive, some devices are slow to respond, and repeated writes may affect battery-powered devices.

Settings the library reports through `canRead()` are read in the same poll. Their hardware state takes precedence over saved values; see [Setting read-back](HEADSETCONTROL_INTEGRATION.md#setting-read-back).

## Write Operations

The app can request device writes through `HeadsetControlMonitor`:

- `setLights(bool enabled)`
- `setRotateToMute(bool enabled)`
- `setVoicePrompts(bool enabled)`
- `setEqualizerPreset(int preset)`
- `setSidetone(int value)`
- `editSetting(...)` for microphone volume, volume limiter, inactive time, and mic mute LED brightness
- `editEqualizer(...)` for headsets that report their active preset

The bridge sends a copied desired-settings snapshot to the monitor thread. Each write checks device presence and capability; only successful writes are acknowledged. Failed settings are retried at most three times per value and active device, and the settings pane exposes the error. Refresh resets the retry limit. Keep UI controls capability-gated.

## Adding or Updating Device Support

Device protocol support belongs in the vendored HeadsetControl source, not in QontrolPanel bridge code.

Use this path when adding a device:

1. Implement the device in a fork of HeadsetControl and register it with the library. Do not edit the submodule checkout in this repository.
2. Add or update HeadsetControl tests and submit an upstream pull request.
3. Update QontrolPanel's pinned revision when the reviewed dependency change is available, and explicitly report the pin change.
4. Rebuild QontrolPanel and verify the capability list exposed through `HeadsetControlMonitor`.
5. Update QontrolPanel UI only if a newly supported capability needs a new user-facing control.

If the device already works in HeadsetControl but not in QontrolPanel, inspect the app-side capability mapping in `HeadsetControlMonitor::getCapabilityList` and related update methods before changing lower-level device code.

## Test Mode

`HeadsetControlMonitor` and `HeadsetControlBridge` include test mode properties and invokables:

- `testModeEnabled`
- `testProfile`
- `setTestModeEnabled(bool enabled)`
- `setTestProfile(int profile)`

The selector offers profiles 1–12, with profile 3 as the default. Profile 8 reports charging without a battery level. Profile 9 reports 42% battery and offers no other capabilities. Profile 10 limits the synthetic device to sidetone, lights and battery so capability-gated controls can be tested. Profile 11 reports a custom equalizer curve, and profile 12 an inactive time of 0 (never). Profile 6 accepts writes to these settings without reporting them.

Use test mode for UI and settings work when a physical supported headset is not available. Do not treat test mode as proof that USB HID communication works; it only validates the app-side behavior.

## Troubleshooting

### No device found

- Confirm the headset is supported by the vendored HeadsetControl version.
- Check whether another vendor tool is holding exclusive access.
- Only for shared hidapi builds, verify that `hidapi.dll` is next to the installed executable.
- Enable debug logging and inspect the HeadsetControl category messages.

### Capability missing

- Confirm the device implementation advertises the capability in HeadsetControl.
- Check whether QontrolPanel maps that capability in `HeadsetControlMonitor`.
- Verify that the setting or UI control is not hidden by a separate app setting.

### Write fails

- Check the log message emitted by the specific setter.
- Confirm the headset remains connected between polling and write.
- Test the same operation with HeadsetControl directly if possible.
