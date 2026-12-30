#pragma once
#include <QObject>
#include <QHash>
#include <QStringList>
#include <QtQml/qqmlregistration.h>
#include <QQmlEngine>

#include "headsetcontrolmonitor.h"
#include <QThread>
class AudioWorker;

class HeadsetControlBridge : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    Q_PROPERTY(bool hasSidetoneCapability READ hasSidetoneCapability NOTIFY capabilitiesChanged)
    Q_PROPERTY(bool hasHeadsetVolumeCapability READ hasHeadsetVolumeCapability NOTIFY capabilitiesChanged)
    Q_PROPERTY(bool canReadHeadsetVolume READ canReadHeadsetVolume NOTIFY capabilitiesChanged)
    Q_PROPERTY(bool hasLightsCapability READ hasLightsCapability NOTIFY capabilitiesChanged)
    Q_PROPERTY(bool hasLightColorCapability READ hasLightColorCapability NOTIFY capabilitiesChanged)
    Q_PROPERTY(bool hasRotateToMuteCapability READ hasRotateToMuteCapability NOTIFY capabilitiesChanged)
    Q_PROPERTY(bool hasChatMixCapability READ hasChatMixCapability NOTIFY capabilitiesChanged)
    Q_PROPERTY(bool hasVoicePromptsCapability READ hasVoicePromptsCapability NOTIFY capabilitiesChanged)
    Q_PROPERTY(bool hasEqualizerPresetsCapability READ hasEqualizerPresetsCapability NOTIFY capabilitiesChanged)
    Q_PROPERTY(bool hasInactiveTimeCapability READ hasInactiveTimeCapability NOTIFY capabilitiesChanged)
    Q_PROPERTY(bool hasBluetoothCallVolumeCapability READ hasBluetoothCallVolumeCapability NOTIFY capabilitiesChanged)
    Q_PROPERTY(bool hasBluetoothWhenPoweredOnCapability READ hasBluetoothWhenPoweredOnCapability NOTIFY capabilitiesChanged)
    Q_PROPERTY(bool hasMicMuteLedBrightnessCapability READ hasMicMuteLedBrightnessCapability NOTIFY capabilitiesChanged)
    Q_PROPERTY(bool hasVolumeLimiterCapability READ hasVolumeLimiterCapability NOTIFY capabilitiesChanged)
    Q_PROPERTY(bool hasNoiseFilterCapability READ hasNoiseFilterCapability NOTIFY capabilitiesChanged)
    Q_PROPERTY(bool hasMicVolumeCapability READ hasMicVolumeCapability NOTIFY capabilitiesChanged)
    Q_PROPERTY(bool hasAncButtonModesCapability READ hasAncButtonModesCapability NOTIFY capabilitiesChanged)
    Q_PROPERTY(bool hasAncStartupModeCapability READ hasAncStartupModeCapability NOTIFY capabilitiesChanged)
    Q_PROPERTY(bool hasAncCapability READ hasAncCapability NOTIFY capabilitiesChanged)
    Q_PROPERTY(QString deviceName READ deviceName NOTIFY deviceNameChanged)
    Q_PROPERTY(QString displayName READ displayName NOTIFY displayNameChanged)
    Q_PROPERTY(QString batteryStatus READ batteryStatus NOTIFY batteryStatusChanged)
    Q_PROPERTY(int batteryLevel READ batteryLevel NOTIFY batteryLevelChanged)
    Q_PROPERTY(int timeToFullMinutes READ timeToFullMinutes NOTIFY timeToFullMinutesChanged)
    Q_PROPERTY(int timeToEmptyMinutes READ timeToEmptyMinutes NOTIFY timeToEmptyMinutesChanged)
    Q_PROPERTY(QString batteryIcon READ batteryIcon NOTIFY batteryIconChanged)
    Q_PROPERTY(int chatMix READ chatMix NOTIFY chatMixChanged)
    Q_PROPERTY(int micMuted READ micMuted NOTIFY micMutedChanged)
    Q_PROPERTY(int micAttached READ micAttached NOTIFY micAttachedChanged)
    Q_PROPERTY(QString sidetoneMode READ sidetoneMode NOTIFY capabilitiesChanged)
    Q_PROPERTY(quint64 sidetoneGeneration READ sidetoneGeneration NOTIFY capabilitiesChanged)
    Q_PROPERTY(int sidetoneLevel READ sidetoneLevel NOTIFY sidetoneLevelChanged)
    Q_PROPERTY(int pendingSidetoneLevel READ pendingSidetoneLevel NOTIFY pendingSidetoneLevelChanged)
    Q_PROPERTY(int headsetVolumeLevel READ headsetVolumeLevel NOTIFY headsetVolumeLevelChanged)
    Q_PROPERTY(int pendingHeadsetVolumeLevel READ pendingHeadsetVolumeLevel NOTIFY pendingHeadsetVolumeLevelChanged)
    // Pending edit, then the last hardware reading, then the saved choice. The *Level
    // properties hold only the reading: -1 when unknown or not readable.
    Q_PROPERTY(int micVolume READ micVolume NOTIFY settingReadbacksChanged)
    Q_PROPERTY(int micVolumeLevel READ micVolumeLevel NOTIFY settingReadbacksChanged)
    Q_PROPERTY(bool canReadMicVolume READ canReadMicVolume NOTIFY settingReadbacksChanged)
    Q_PROPERTY(int volumeLimiter READ volumeLimiter NOTIFY settingReadbacksChanged)
    Q_PROPERTY(int volumeLimiterLevel READ volumeLimiterLevel NOTIFY settingReadbacksChanged)
    Q_PROPERTY(bool canReadVolumeLimiter READ canReadVolumeLimiter NOTIFY settingReadbacksChanged)
    Q_PROPERTY(int inactiveTime READ inactiveTime NOTIFY settingReadbacksChanged)
    Q_PROPERTY(int inactiveTimeLevel READ inactiveTimeLevel NOTIFY settingReadbacksChanged)
    Q_PROPERTY(bool canReadInactiveTime READ canReadInactiveTime NOTIFY settingReadbacksChanged)
    Q_PROPERTY(int micMuteLedBrightness READ micMuteLedBrightness NOTIFY settingReadbacksChanged)
    Q_PROPERTY(int micMuteLedBrightnessLevel READ micMuteLedBrightnessLevel NOTIFY settingReadbacksChanged)
    Q_PROPERTY(bool canReadMicMuteLedBrightness READ canReadMicMuteLedBrightness NOTIFY settingReadbacksChanged)
    Q_PROPERTY(bool hasEqualizerCapability READ hasEqualizerCapability NOTIFY equalizerChanged)
    Q_PROPERTY(QString activeDeviceKey READ activeDeviceKey NOTIFY equalizerChanged)
    Q_PROPERTY(int equalizerBandCount READ equalizerBandCount NOTIFY equalizerChanged)
    Q_PROPERTY(double equalizerMinimum READ equalizerMinimum NOTIFY equalizerChanged)
    Q_PROPERTY(double equalizerMaximum READ equalizerMaximum NOTIFY equalizerChanged)
    Q_PROPERTY(double equalizerStep READ equalizerStep NOTIFY equalizerChanged)
    Q_PROPERTY(bool hasEqualizerPresetCurves READ hasEqualizerPresetCurves NOTIFY equalizerChanged)
    Q_PROPERTY(bool customEqualizerEnabled READ customEqualizerEnabled NOTIFY equalizerChanged)
    // The active preset on headsets that report it, otherwise the saved selection.
    // -1 when the headset reports a custom curve or has not reported a preset yet.
    Q_PROPERTY(int equalizerPreset READ equalizerPreset NOTIFY equalizerChanged)
    Q_PROPERTY(bool canReadEqualizerPreset READ canReadEqualizerPreset NOTIFY equalizerChanged)
    Q_PROPERTY(bool customEqualizerReported READ customEqualizerReported NOTIFY equalizerChanged)
    Q_PROPERTY(QAbstractItemModel* equalizerBands READ equalizerBands CONSTANT)
    Q_PROPERTY(QStringList equalizerPresetNames READ equalizerPresetNames NOTIFY equalizerPresetNamesChanged)
    Q_PROPERTY(bool anyDeviceFound READ anyDeviceFound NOTIFY anyDeviceFoundChanged)
    Q_PROPERTY(bool testModeEnabled READ testModeEnabled NOTIFY testModeEnabledChanged)
    Q_PROPERTY(QString lastError READ lastError NOTIFY lastErrorChanged)
    Q_PROPERTY(int testProfile READ testProfile NOTIFY testProfileChanged)

private:
    explicit HeadsetControlBridge(QObject* parent = nullptr);

public:
    ~HeadsetControlBridge();

    static HeadsetControlBridge* instance();
    static HeadsetControlBridge* create(QQmlEngine* qmlEngine, QJSEngine* jsEngine);

    void attachAudioWorker(AudioWorker* worker);
    void shutdown();
    Q_INVOKABLE void setMonitoringEnabled(bool enabled);
    Q_INVOKABLE void setLights(bool enabled);
    Q_INVOKABLE void setRotateToMute(bool enabled);
    Q_INVOKABLE void setVoicePrompts(bool enabled);
    Q_INVOKABLE void setEqualizerPreset(int preset);
    Q_INVOKABLE void setCustomEqualizerEnabled(bool enabled);
    Q_INVOKABLE void startEqualizerFromPreset(int preset);
    Q_INVOKABLE void setEqualizerBand(const QString& deviceKey, int band, double value);
    Q_INVOKABLE void setSidetone(int value);
    Q_INVOKABLE void setHeadsetVolume(int value);
    Q_INVOKABLE void setInactiveTime(int value);
    Q_INVOKABLE void setBluetoothCallVolume(int value);
    Q_INVOKABLE void setBluetoothWhenPoweredOn(int value);
    Q_INVOKABLE void setMicMuteLedBrightness(int value);
    Q_INVOKABLE void setVolumeLimiter(int value);
    Q_INVOKABLE void setNoiseFilter(int value);
    Q_INVOKABLE void setMicVolume(int value);
    Q_INVOKABLE void setAncButtonModes(int value);
    Q_INVOKABLE void setAncStartupMode(int value);
    Q_INVOKABLE void setAnc(int value);
    Q_INVOKABLE void refreshNow();
    Q_INVOKABLE void setFetchRate(int seconds);
    Q_INVOKABLE void setTestModeEnabled(bool enabled);
    Q_INVOKABLE void setTestProfile(int profile);

    bool hasSidetoneCapability() const;
    bool hasHeadsetVolumeCapability() const;
    bool canReadHeadsetVolume() const;
    bool hasLightsCapability() const;
    bool hasLightColorCapability() const;
    bool hasRotateToMuteCapability() const;
    bool hasChatMixCapability() const;
    bool hasVoicePromptsCapability() const;
    bool hasEqualizerPresetsCapability() const;
    bool hasInactiveTimeCapability() const;
    bool hasBluetoothCallVolumeCapability() const;
    bool hasBluetoothWhenPoweredOnCapability() const;
    bool hasMicMuteLedBrightnessCapability() const;
    bool hasVolumeLimiterCapability() const;
    bool hasNoiseFilterCapability() const;
    bool hasMicVolumeCapability() const;
    bool hasAncButtonModesCapability() const;
    bool hasAncStartupModeCapability() const;
    bool hasAncCapability() const;
    QString deviceName() const;
    QString displayName() const;
    QString batteryStatus() const;
    int batteryLevel() const;
    int timeToFullMinutes() const;
    int timeToEmptyMinutes() const;
    QString batteryIcon() const;
    int chatMix() const;
    int micMuted() const;
    int micAttached() const;
    QString sidetoneMode() const;
    quint64 sidetoneGeneration() const { return m_cachedState.sidetoneGeneration; }
    int sidetoneLevel() const;
    int pendingSidetoneLevel() const { return m_pendingSidetoneLevel; }
    int headsetVolumeLevel() const;
    int pendingHeadsetVolumeLevel() const { return m_pendingHeadsetVolumeLevel; }
    int micVolume() const { return settingValue("micVolume"); }
    int micVolumeLevel() const { return readback("micVolume").level; }
    bool canReadMicVolume() const { return readback("micVolume").readable; }
    int volumeLimiter() const { return settingValue("volumeLimiter"); }
    int volumeLimiterLevel() const { return readback("volumeLimiter").level; }
    bool canReadVolumeLimiter() const { return readback("volumeLimiter").readable; }
    int inactiveTime() const { return settingValue("inactiveTime"); }
    int inactiveTimeLevel() const { return readback("inactiveTime").level; }
    bool canReadInactiveTime() const { return readback("inactiveTime").readable; }
    int micMuteLedBrightness() const { return settingValue("micMuteLedBrightness"); }
    int micMuteLedBrightnessLevel() const { return readback("micMuteLedBrightness").level; }
    bool canReadMicMuteLedBrightness() const { return readback("micMuteLedBrightness").readable; }
    bool hasEqualizerCapability() const { return m_cachedState.hasEqualizerCapability; }
    QString activeDeviceKey() const { return m_cachedState.activeDeviceKey; }
    int equalizerBandCount() const { return m_cachedState.equalizerLayout.count; }
    double equalizerMinimum() const { return m_cachedState.equalizerLayout.minimum; }
    double equalizerMaximum() const { return m_cachedState.equalizerLayout.maximum; }
    double equalizerStep() const { return m_cachedState.equalizerLayout.step; }
    bool hasEqualizerPresetCurves() const;
    bool customEqualizerEnabled() const;
    int equalizerPreset() const;
    bool canReadEqualizerPreset() const { return m_cachedState.canReadEqualizerPreset; }
    bool customEqualizerReported() const;
    QAbstractItemModel* equalizerBands() { return &m_equalizerBands; }
    QStringList equalizerPresetNames() const;
    bool anyDeviceFound() const;
    bool testModeEnabled() const;
    int testProfile() const;
    QString lastError() const { return m_lastError; }

signals:
    void capabilitiesChanged();
    void deviceNameChanged();
    void displayNameChanged();
    void batteryStatusChanged();
    void batteryLevelChanged();
    void timeToFullMinutesChanged();
    void timeToEmptyMinutesChanged();
    void batteryIconChanged();
    void chatMixChanged();
    void micMutedChanged();
    void micAttachedChanged();
    void sidetoneLevelChanged();
    void pendingSidetoneLevelChanged();
    void headsetVolumeLevelChanged();
    void pendingHeadsetVolumeLevelChanged();
    void settingReadbacksChanged();
    void equalizerPresetNamesChanged();
    void equalizerChanged();
    void anyDeviceFoundChanged();
    void testModeEnabledChanged();
    void testProfileChanged();
    void lowHeadsetBattery();
    void lastErrorChanged();
    void headsetDataUpdated(const QList<HeadsetControlDevice>& devices);

private slots:
    void applyState(const HeadsetControlState& state);
    void adoptSidetone(int value, quint64 revision, const QString& switchKey);
    void adoptSetting(const QString& key, int value, quint64 revision);

private:
    static HeadsetControlBridge* m_instance;
    HeadsetControlMonitor* findMonitor() const;
    void connectToMonitor();
    void syncDesiredSettings();
    QVariantMap equalizerEntry() const;
    QVariantList equalizerCurve() const;
    void saveEqualizerEntry(const QVariantMap& entry);
    void updateEqualizerModel(bool deviceChanged = false);
    HeadsetEqualizerModel m_equalizerBands;
    void requestSidetone(int value);
    void requestHeadsetVolume(int value);
    HeadsetSettingReadback readback(const QString& key) const { return m_cachedState.settingReadbacks.value(key); }
    int settingValue(const QString& key) const;
    void editSetting(const QString& key, int value);
    void requestSetting(const QString& key, int value);
    QThread* m_thread = nullptr;
    HeadsetControlMonitor* m_monitor = nullptr;
    void updateLowBatteryNotificationState();

    bool m_lowBatteryNotificationSent = false;
    bool m_adoptingSidetone = false;
    quint64 m_sidetoneRequestRevision = 0;
    QHash<QString, quint64> m_sidetoneEditRevisions; // Empty key for the shared slider.
    int m_pendingSidetoneLevel = -1;
    bool m_adoptingHeadsetVolume = false;
    quint64 m_headsetVolumeRequestRevision = 0;
    int m_pendingHeadsetVolumeLevel = -1;
    bool m_adoptingSetting = false;
    QHash<QString, quint64> m_settingRequestRevisions;
    QHash<QString, int> m_pendingSettings; // Requested values until the monitor has processed them
    bool m_equalizerEditPending = false;
    quint64 m_equalizerRequestRevision = 0;
    HeadsetControlState m_cachedState;
    QString m_lastError;
};
