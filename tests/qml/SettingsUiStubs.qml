pragma Singleton
import QtQuick
import ChrisLauinger77.QontrolPanel

// Native services are replaced by value-only fixtures; tests use the real UserSettings.
QtObject {
    property color cardColor: "#202020"
    property color cardBorderColor: "#404040"
    property color footerColor: "#202020"
    property color footerBorderColor: "#404040"
    property bool darkMode: true
    property string lastError: ""
    property var commAppsList: []
    // Two installations sharing a display name must remain distinguishable.
    property var groupedApplications: [{displayName: "Test app", executableName: "test-app",
                                        executableId: "c:/test/test-app.exe", executablePath: "C:\\Test\\test-app.exe"},
                                       {displayName: "Test app", executableName: "test-app",
                                        executableId: "c:/portable/test-app.exe", executablePath: "C:\\Portable\\test-app.exe"}]
    property int applyCount: 0
    property int restoreCount: 0
    property int appliedVolume: -1
    property int clearRememberedVolumesCount: 0
    function applyChatMixToApplications(value) { applyCount++; appliedVolume = value }
    function restoreOriginalVolumes() { restoreCount++ }
    function clearRememberedApplicationVolumes() { clearRememberedVolumesCount++; return true }
    readonly property var executablePaths: {
        const paths = {}
        for (const app of groupedApplications)
            if (app.executablePath)
                paths[app.executableId] = app.executablePath
        return paths
    }
    function getShortcutState() { return false }
    function setStartupShortcut(value) {}
    function setStyle(value) {}
    function getHeadsetControlVersion() { return "test" }

    property bool anyDeviceFound: true
    property string deviceName: "Test headset"
    property string displayName: "HeadsetControl Test device"
    property int batteryLevel: 50
    property int timeToFullMinutes: -1
    property int timeToEmptyMinutes: -1
    property string batteryStatus: "BATTERY_AVAILABLE"
    property string batteryIcon: ""
    property int chatMix: 50
    property int micMuted: -1
    property int micAttached: -1
    property bool hasHeadsetVolumeCapability: true
    property bool canReadHeadsetVolume: true
    property int headsetVolumeLevel: -1
    property int pendingHeadsetVolumeLevel: -1
    property int headsetVolumeWriteCount: 0
    property bool deferHeadsetVolumeWrites: false
    function setHeadsetVolume(value) {
        UserSettings.headsetcontrolHeadsetVolume = value
        if (UserSettings.headsetcontrolHeadsetVolume === value && value >= 0) {
            headsetVolumeWriteCount++
            pendingHeadsetVolumeLevel = value
            if (!deferHeadsetVolumeWrites) {
                if (canReadHeadsetVolume)
                    headsetVolumeLevel = value
                pendingHeadsetVolumeLevel = -1
            }
        }
    }
    property int settingWriteCount: 0
    property bool canReadMicVolume: false
    property int micVolumeLevel: -1
    readonly property int micVolume: micVolumeLevel >= 0 ? micVolumeLevel : UserSettings.headsetcontrolMicVolume
    function setMicVolume(value) {
        UserSettings.headsetcontrolMicVolume = value
        if (UserSettings.headsetcontrolMicVolume === value && value >= 0) {
            settingWriteCount++
            if (canReadMicVolume)
                micVolumeLevel = value
        }
    }
    property bool canReadVolumeLimiter: false
    property int volumeLimiterLevel: -1
    readonly property int volumeLimiter: volumeLimiterLevel >= 0 ? volumeLimiterLevel : UserSettings.headsetcontrolVolumeLimiter
    function setVolumeLimiter(value) {
        UserSettings.headsetcontrolVolumeLimiter = value
        if (UserSettings.headsetcontrolVolumeLimiter === value && value >= 0) {
            settingWriteCount++
            if (canReadVolumeLimiter)
                volumeLimiterLevel = value
        }
    }
    property bool canReadInactiveTime: false
    property int inactiveTimeLevel: -1
    readonly property int inactiveTime: inactiveTimeLevel >= 0 ? inactiveTimeLevel : UserSettings.headsetcontrolInactiveTime
    function setInactiveTime(value) {
        UserSettings.headsetcontrolInactiveTime = value
        if (UserSettings.headsetcontrolInactiveTime === value && value >= 0) {
            settingWriteCount++
            if (canReadInactiveTime)
                inactiveTimeLevel = value
        }
    }
    property bool canReadMicMuteLedBrightness: false
    property int micMuteLedBrightnessLevel: -1
    readonly property int micMuteLedBrightness: micMuteLedBrightnessLevel >= 0 ? micMuteLedBrightnessLevel : UserSettings.headsetcontrolMicMuteLedBrightness
    function setMicMuteLedBrightness(value) {
        UserSettings.headsetcontrolMicMuteLedBrightness = value
        if (UserSettings.headsetcontrolMicMuteLedBrightness === value && value >= 0) {
            settingWriteCount++
            if (canReadMicMuteLedBrightness)
                micMuteLedBrightnessLevel = value
        }
    }
    property string sidetoneMode: "Levels"
    property int sidetoneGeneration: 1
    property int sidetoneLevel: -1
    property int sidetoneWriteCount: 0
    property int pendingSidetoneLevel: -1
    property bool deferSidetoneWrites: false
    function setSidetone(value) {
        if (sidetoneMode === "OnOff") {
            let entries = Object.assign({}, UserSettings.headsetcontrolSidetoneSwitches)
            entries[activeDeviceKey] = value > 0
            UserSettings.headsetcontrolSidetoneSwitches = entries
            if (UserSettings.headsetcontrolSidetoneSwitches[activeDeviceKey] !== (value > 0))
                return
        } else {
            UserSettings.headsetcontrolSidetone = value
            if (UserSettings.headsetcontrolSidetone !== value)
                return
        }
        sidetoneWriteCount++
        pendingSidetoneLevel = value
        if (!deferSidetoneWrites) {
            if (sidetoneLevel >= 0)
                sidetoneLevel = value
            pendingSidetoneLevel = -1
        }
    }
    property bool testModeEnabled: true
    property int testProfile: 1
    property string activeDeviceKey: "f00b:a00c:Test headset"
    property bool hasEqualizerCapability: false
    property int equalizerBandCount: 10
    property real equalizerMinimum: -12
    property real equalizerMaximum: 12
    property real equalizerStep: 0.5
    property bool hasEqualizerPresetCurves: true
    property bool canReadEqualizerPreset: false
    property bool customEqualizerReported: false
    property int equalizerPreset: UserSettings.headsetcontrolEqualizerPreset
    property bool customEqualizerEnabled: (UserSettings.headsetcontrolEqualizers[activeDeviceKey] || {}).custom || false
    property int equalizerWriteCount: 0
    property var equalizerBands: ListModel {
        ListElement { bandValue: 0 }
        ListElement { bandValue: 0 }
        ListElement { bandValue: 0 }
        ListElement { bandValue: 0 }
        ListElement { bandValue: 0 }
        ListElement { bandValue: 0 }
        ListElement { bandValue: 0 }
        ListElement { bandValue: 0 }
        ListElement { bandValue: 0 }
        ListElement { bandValue: 0 }
    }
    function setEqualizerPreset(preset) { UserSettings.headsetcontrolEqualizerPreset = preset }
    function setCustomEqualizerEnabled(enabled) {
        // Detach QML map references so only the explicit assignment attempts a save.
        let entries = JSON.parse(JSON.stringify(UserSettings.headsetcontrolEqualizers))
        entries[activeDeviceKey] = {custom: enabled, preset: 0, bands: [0,0,0,0,0,0,0,0,0,0]}
        UserSettings.headsetcontrolEqualizers = entries
    }
    function startEqualizerFromPreset(preset) { setCustomEqualizerEnabled(true) }
    function setEqualizerBand(key, band, value) {
        if (key !== activeDeviceKey) return
        // Detach QML map references so only the explicit assignment attempts a save.
        let entries = JSON.parse(JSON.stringify(UserSettings.headsetcontrolEqualizers))
        let entry = entries[key]
        if (!entry) return
        entry.bands[band] = value
        entries[key] = entry
        UserSettings.headsetcontrolEqualizers = entries
        let accepted = UserSettings.headsetcontrolEqualizers[key].bands[band]
        if (accepted === value) equalizerWriteCount++
        equalizerBands.setProperty(band, "bandValue", accepted)
    }
    property var equalizerPresetNames: ["Flat", "Music", "Voice"]
    property bool hasChatMixCapability: true
    property bool hasEqualizerPresetsCapability: true
    property bool hasInactiveTimeCapability: true
    property bool hasBluetoothCallVolumeCapability: true
    property bool hasBluetoothWhenPoweredOnCapability: true
    property bool hasMicMuteLedBrightnessCapability: true
    property bool hasVolumeLimiterCapability: true
    property bool hasNoiseFilterCapability: true
    property bool hasMicVolumeCapability: true
    property bool hasAncCapability: true
    property bool hasAncStartupModeCapability: true
    property bool hasAncButtonModesCapability: true
    property bool hasLightsCapability: true
    property bool hasLightColorCapability: true
    property bool hasRotateToMuteCapability: true
    property bool hasSidetoneCapability: true
    property bool hasVoicePromptsCapability: true
    function setTestModeEnabled(value) { testModeEnabled = value }
    function setTestProfile(value) { testProfile = value }
    function refreshNow() {}

    property string mediaTitle: "Test title"
    property string mediaArtist: "Test artist"
    property bool isMediaPlaying: false
    property string mediaArt: ""
    property string sourceName: "Test player"
    property string sourceIcon: ""
    property int sourceCount: 1
    property bool canPreviousTrack: false
    property bool hasMediaTimeline: false
    property bool canSeek: false
    property real mediaPositionMs: 0
    property real mediaDurationMs: 0
    property real mediaMinimumSeekMs: 0
    property real mediaMaximumSeekMs: 0
    property real mediaPlaybackRate: 1
    property int previousTrackCount: 0
    property int seekCount: 0
    property real lastSeekPositionMs: -1
    signal mediaInfoChanged()
    function previousTrack() { previousTrackCount++ }
    function playPause() {}
    function nextTrack() {}
    function nextSource() {}
    function seekTo(positionMs) { seekCount++; lastSeekPositionMs = positionMs }
}
