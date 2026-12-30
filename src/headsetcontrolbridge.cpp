#include "headsetcontrolbridge.h"
#include "headsetcontrolmonitor.h"
#include "audiomanager.h"
#include "usersettings.h"
#include <QPointer>
#include <QScopedValueRollback>
#include <QTimer>
#include <QCoreApplication>
#include "workerthreads.h"

HeadsetControlBridge* HeadsetControlBridge::m_instance = nullptr;

namespace
{
    // Saved counterparts of the settings some headsets can report. The bounds
    // match UserSettings, so an out-of-range edit compares equal to its saved value.
    struct SavedSetting
    {
        QString key;
        int minimum;
        int maximum;
        int (UserSettings::*value)() const;
        void (UserSettings::*save)(int);
        void (UserSettings::*changed)();
    };

    const QList<SavedSetting>& savedSettings()
    {
        static const QList<SavedSetting> settings{
            {"micVolume", -1, 128, &UserSettings::headsetcontrolMicVolume,
             &UserSettings::setHeadsetcontrolMicVolume, &UserSettings::headsetcontrolMicVolumeChanged},
            {"volumeLimiter", -1, 1, &UserSettings::headsetcontrolVolumeLimiter,
             &UserSettings::setHeadsetcontrolVolumeLimiter, &UserSettings::headsetcontrolVolumeLimiterChanged},
            {"inactiveTime", 0, UserSettings::kMaxHeadsetcontrolInactiveTime, &UserSettings::headsetcontrolInactiveTime,
             &UserSettings::setHeadsetcontrolInactiveTime, &UserSettings::headsetcontrolInactiveTimeChanged},
            {"micMuteLedBrightness", -1, 3, &UserSettings::headsetcontrolMicMuteLedBrightness,
             &UserSettings::setHeadsetcontrolMicMuteLedBrightness, &UserSettings::headsetcontrolMicMuteLedBrightnessChanged},
        };
        return settings;
    }

    const SavedSetting* savedSetting(const QString& key)
    {
        for (const auto& setting : savedSettings()) {
            if (setting.key == key)
                return &setting;
        }
        return nullptr;
    }
}

HeadsetControlBridge::HeadsetControlBridge(QObject *parent)
    : QObject(parent)
{
    m_instance = this;
    UserSettings* settings = UserSettings::instance();

    connect(settings, &UserSettings::headsetcontrolMonitoringChanged,
            this, [this]() {
                setMonitoringEnabled(UserSettings::instance()->headsetcontrolMonitoring());
            });
    connect(settings, &UserSettings::headsetcontrolLowBatteryThresholdChanged,
            this, [this]() {
                updateLowBatteryNotificationState();
                emit batteryIconChanged();
            });
    connect(settings, &UserSettings::enableNotificationsChanged, this,
            &HeadsetControlBridge::updateLowBatteryNotificationState);
    connect(settings, &UserSettings::headsetcontrolLightsChanged, this, &HeadsetControlBridge::syncDesiredSettings);
    connect(settings, &UserSettings::headsetcontrolLightColorChanged, this, &HeadsetControlBridge::syncDesiredSettings);
    connect(settings, &UserSettings::headsetcontrolBluetoothCallVolumeChanged, this, &HeadsetControlBridge::syncDesiredSettings);
    connect(settings, &UserSettings::headsetcontrolBluetoothWhenPoweredOnChanged, this, &HeadsetControlBridge::syncDesiredSettings);
    connect(settings, &UserSettings::headsetcontrolNoiseFilterChanged, this, &HeadsetControlBridge::syncDesiredSettings);
    connect(settings, &UserSettings::headsetcontrolAncButtonModesChanged, this, &HeadsetControlBridge::syncDesiredSettings);
    connect(settings, &UserSettings::headsetcontrolAncStartupModeChanged, this, &HeadsetControlBridge::syncDesiredSettings);
    connect(settings, &UserSettings::headsetcontrolAncChanged, this, &HeadsetControlBridge::syncDesiredSettings);
    connect(settings, &UserSettings::headsetcontrolRotateToMuteChanged, this,
            &HeadsetControlBridge::syncDesiredSettings);
    connect(settings, &UserSettings::headsetcontrolVoicePromptsChanged, this,
            &HeadsetControlBridge::syncDesiredSettings);
    connect(settings, &UserSettings::headsetcontrolEqualizerPresetChanged, this, [this] {
        updateEqualizerModel();
        syncDesiredSettings();
    });
    connect(settings, &UserSettings::headsetcontrolEqualizersChanged, this, [this] {
        updateEqualizerModel();
        syncDesiredSettings();
    });
    connect(settings, &UserSettings::headsetcontrolSidetoneChanged, this, [this, settings] {
        if (m_adoptingSidetone || !m_monitor || m_cachedState.sidetoneMode == headsetcontrol::SidetoneMode::OnOff)
            return;
        requestSidetone(settings->headsetcontrolSidetone());
    });
    connect(settings, &UserSettings::headsetcontrolHeadsetVolumeChanged, this, [this, settings] {
        if (m_adoptingHeadsetVolume || !m_monitor)
            return;
        requestHeadsetVolume(settings->headsetcontrolHeadsetVolume());
    });
    for (const auto& setting : savedSettings()) {
        connect(settings, setting.changed, this, [this, settings, setting] {
            if (!m_adoptingSetting)
                requestSetting(setting.key, (settings->*setting.value)());
            emit settingReadbacksChanged(); // The saved value is the fallback.
        });
    }
    connect(settings, &UserSettings::headsetcontrolFetchRateChanged, this,
            [this] { setFetchRate(UserSettings::instance()->headsetcontrolFetchRate()); });
    connectToMonitor();
}

HeadsetControlBridge::~HeadsetControlBridge()
{
    shutdown();
    if (m_instance == this) {
        m_instance = nullptr;
    }
}

HeadsetControlBridge* HeadsetControlBridge::instance()
{
    if (!m_instance) {
        m_instance = new HeadsetControlBridge(QCoreApplication::instance());
    }
    return m_instance;
}

HeadsetControlBridge* HeadsetControlBridge::create(QQmlEngine* qmlEngine, QJSEngine* jsEngine)
{
    Q_UNUSED(qmlEngine);
    Q_UNUSED(jsEngine);
    auto* bridge = instance();
    QQmlEngine::setObjectOwnership(bridge, QQmlEngine::CppOwnership);
    return bridge;
}

void HeadsetControlBridge::connectToMonitor()
{
    if (m_monitor)
        return;
    m_thread = new QThread();
    m_monitor = new HeadsetControlMonitor();
    m_monitor->moveToThread(m_thread);
    connect(m_monitor, &HeadsetControlMonitor::snapshotReady, this, &HeadsetControlBridge::applyState);
    connect(m_monitor, &HeadsetControlMonitor::headsetDataUpdated, this, &HeadsetControlBridge::headsetDataUpdated);
    connect(m_monitor, &HeadsetControlMonitor::operationErrorChanged, this, [this](const QString& error) {
        if (m_lastError == error)
            return;
        m_lastError = error;
        emit lastErrorChanged();
                });
    connect(m_monitor, &HeadsetControlMonitor::sidetoneAdopted, this, &HeadsetControlBridge::adoptSidetone);
    connect(m_monitor, &HeadsetControlMonitor::headsetVolumeAdopted, this,
            [this](int value, quint64 revision) {
                if (revision != m_headsetVolumeRequestRevision)
                    return;
                QScopedValueRollback<bool> adopting(m_adoptingHeadsetVolume, true);
                UserSettings::instance()->setHeadsetcontrolHeadsetVolume(value);
            });
    connect(m_monitor, &HeadsetControlMonitor::settingAdopted, this, &HeadsetControlBridge::adoptSetting);
    m_thread->start();
    QMetaObject::invokeMethod(
        m_monitor, [monitor = m_monitor] { emit monitor->snapshotReady(monitor->snapshot()); }, Qt::QueuedConnection);
    const int savedSidetone = UserSettings::instance()->headsetcontrolSidetone();
    const auto switches = UserSettings::instance()->headsetcontrolSidetoneSwitches();
    const int savedHeadsetVolume = UserSettings::instance()->headsetcontrolHeadsetVolume();
    QVariantMap restored{{"sidetone", savedSidetone}, {"sidetoneSwitches", switches}, {"headsetVolume", savedHeadsetVolume}};
    for (const auto& setting : savedSettings())
        restored.insert(setting.key, (UserSettings::instance()->*setting.value)());
    QMetaObject::invokeMethod(m_monitor, [monitor = m_monitor, restored] {
        monitor->setDesiredSettings(restored);
    }, Qt::QueuedConnection);
    syncDesiredSettings();
    setFetchRate(UserSettings::instance()->headsetcontrolFetchRate());
    setMonitoringEnabled(UserSettings::instance()->headsetcontrolMonitoring());
        }

void HeadsetControlBridge::shutdown()
{
    if (!m_thread)
        return;
    disconnect(m_monitor, nullptr, this, nullptr);
    retireWorkerThread(m_thread, m_monitor, "stopMonitoring");
    m_thread = nullptr;
    m_monitor = nullptr;
    }

void HeadsetControlBridge::attachAudioWorker(AudioWorker* worker)
{
    connect(this, &HeadsetControlBridge::headsetDataUpdated, worker, &AudioWorker::onHeadsetDataUpdated,
            Qt::QueuedConnection);
    // Snapshot is produced on the monitor thread and delivered through this bridge.
    if (m_monitor)
        QMetaObject::invokeMethod(
            m_monitor, [monitor = m_monitor] { emit monitor->headsetDataUpdated(monitor->getCachedDevices()); },
            Qt::QueuedConnection);
}

void HeadsetControlBridge::syncDesiredSettings()
{
    if (!m_monitor)
        return;
    auto* settings = UserSettings::instance();
    // Omits settings with their own edit and adoption path, so an unrelated change
    // cannot reintroduce a stale value.
    const QVariantMap desired{{"lights", settings->headsetcontrolLights()},
                              {"lightColor", settings->headsetcontrolLightColor()},
                              {"rotateToMute", settings->headsetcontrolRotateToMute()},
                              {"voicePrompts", settings->headsetcontrolVoicePrompts()},
                              {"equalizerPreset", settings->headsetcontrolEqualizerPreset()},
                              {"equalizers", settings->headsetcontrolEqualizers()},
                              {"ancButtonModes", settings->headsetcontrolAncButtonModes()},
                              {"ancStartupMode", settings->headsetcontrolAncStartupMode()},
                              {"anc", settings->headsetcontrolAnc()},
                              {"noiseFilter", settings->headsetcontrolNoiseFilter()},
                              {"bluetoothWhenPoweredOn", settings->headsetcontrolBluetoothWhenPoweredOn()},
                              {"bluetoothCallVolume", settings->headsetcontrolBluetoothCallVolume()}};
    QMetaObject::invokeMethod(
        m_monitor, [monitor = m_monitor, desired] { monitor->setDesiredSettings(desired); }, Qt::QueuedConnection);
}

HeadsetControlMonitor* HeadsetControlBridge::findMonitor() const
{
    return m_monitor;
}

void HeadsetControlBridge::setMonitoringEnabled(bool enabled)
{
    HeadsetControlMonitor* monitor = findMonitor();
    if (monitor) {
        if (enabled) {
            QMetaObject::invokeMethod(monitor, "startMonitoring", Qt::QueuedConnection);
        } else {
            QMetaObject::invokeMethod(monitor, "stopMonitoring", Qt::QueuedConnection);
        }
    }
}

void HeadsetControlBridge::setLights(bool enabled)
{
    UserSettings::instance()->setHeadsetcontrolLights(enabled);
}

void HeadsetControlBridge::setRotateToMute(bool enabled)
{
    UserSettings::instance()->setHeadsetcontrolRotateToMute(enabled);
}

void HeadsetControlBridge::setVoicePrompts(bool enabled)
{
    UserSettings::instance()->setHeadsetcontrolVoicePrompts(enabled);
}

void HeadsetControlBridge::setEqualizerPreset(int preset)
{
    if (!m_cachedState.anyDeviceFound || preset < 0 || preset >= equalizerPresetNames().size())
        return;
    auto entry = equalizerEntry();
    entry["custom"] = false;
    entry["preset"] = preset;
    saveEqualizerEntry(entry);
}

QVariantMap HeadsetControlBridge::equalizerEntry() const
{
    const auto* settings = UserSettings::instance();
    const auto saved = settings->headsetcontrolEqualizers().value(activeDeviceKey()).toMap();
    return saved.isEmpty() ? QVariantMap{{"custom", false}, {"preset", qBound(0, settings->headsetcontrolEqualizerPreset(),
                                            qMax(0, int(equalizerPresetNames().size()) - 1))},
                                        {"bands", QVariantList{}}} : saved;
}

bool HeadsetControlBridge::hasEqualizerPresetCurves() const
{
    for (const auto& curve : m_cachedState.equalizerPresetCurves) {
        if (!HeadsetEqualizer::clamp(curve.toList(), m_cachedState.equalizerLayout).isEmpty())
            return true;
    }
    return false;
}

bool HeadsetControlBridge::customEqualizerEnabled() const
{
    const auto entry = equalizerEntry();
    if (!entry.value("custom").toBool())
        return false;
    if (!canReadEqualizerPreset() || m_equalizerEditPending)
        return true;
    const int reported = equalizerPreset();
    if (reported < 0)
        return true;
    // The headset reports a preset instead of the saved curve, unless that curve
    // equals the preset: an edited curve can pass through one, such as Flat.
    const auto& layout = m_cachedState.equalizerLayout;
    const auto curve = HeadsetEqualizer::clamp(entry.value("bands").toList(), layout);
    return !curve.isEmpty()
        && curve == HeadsetEqualizer::clamp(m_cachedState.equalizerPresetCurves.value(reported).toList(), layout);
}

bool HeadsetControlBridge::customEqualizerReported() const
{
    return canReadEqualizerPreset() && !m_equalizerEditPending
        && m_cachedState.activeEqualizerPreset >= 0 && equalizerPreset() < 0;
}

int HeadsetControlBridge::equalizerPreset() const
{
    if (!canReadEqualizerPreset() || m_equalizerEditPending)
        return equalizerEntry().value("preset").toInt();
    const int reported = m_cachedState.activeEqualizerPreset;
    return reported != headsetcontrol::EQUALIZER_PRESET_CUSTOM && reported < equalizerPresetNames().size() ? reported : -1;
}

QVariantList HeadsetControlBridge::equalizerCurve() const
{
    const auto& layout = m_cachedState.equalizerLayout;
    auto curve = HeadsetEqualizer::clamp(equalizerEntry().value("bands").toList(), layout);
    if (!curve.isEmpty())
        return curve;
    const auto presets = m_cachedState.equalizerPresetCurves;
    const int preset = equalizerPreset();
    if (preset >= 0 && preset < presets.size())
        curve = HeadsetEqualizer::clamp(presets.at(preset).toList(), layout);
    if (curve.isEmpty() && layout.valid()) {
        for (int i = 0; i < layout.count; ++i)
            curve.append(layout.baseline);
    }
    return curve;
}

void HeadsetControlBridge::saveEqualizerEntry(const QVariantMap& entry)
{
    if (!m_cachedState.anyDeviceFound || activeDeviceKey().isEmpty())
        return;
    auto* settings = UserSettings::instance();
    auto entries = settings->headsetcontrolEqualizers();
    entries[activeDeviceKey()] = entry;
    settings->setHeadsetcontrolEqualizers(entries);
    if (!m_monitor || !canReadEqualizerPreset())
        return; // Write-only headsets follow the saved entry.
    // Selecting the saved entry again is still an edit when the hardware differs.
    const auto accepted = HeadsetEqualizer::stored(entries);
    if (!accepted || settings->headsetcontrolEqualizers() != *accepted)
        return;
    const quint64 revision = ++m_equalizerRequestRevision;
    m_equalizerEditPending = true;
    updateEqualizerModel();
    QMetaObject::invokeMethod(m_monitor, [monitor = m_monitor, entry, revision, key = activeDeviceKey()] {
        monitor->editEqualizer(entry, revision, key);
    }, Qt::QueuedConnection);
}

void HeadsetControlBridge::setCustomEqualizerEnabled(bool enabled)
{
    if (!hasEqualizerCapability())
        return;
    auto entry = equalizerEntry();
    if (enabled) {
        const auto curve = equalizerCurve();
        if (curve.isEmpty())
            return;
        entry["bands"] = curve;
        // Turning the curve off again returns to the preset it replaced.
        if (equalizerPreset() >= 0)
            entry["preset"] = equalizerPreset();
    }
    entry["custom"] = enabled;
    saveEqualizerEntry(entry);
}

void HeadsetControlBridge::startEqualizerFromPreset(int preset)
{
    const auto presets = m_cachedState.equalizerPresetCurves;
    if (!hasEqualizerCapability() || preset < 0 || preset >= presets.size())
        return;
    const auto curve = HeadsetEqualizer::clamp(presets.at(preset).toList(), m_cachedState.equalizerLayout);
    if (curve.isEmpty())
        return;
    saveEqualizerEntry({{"custom", true}, {"preset", preset}, {"bands", curve}});
}

void HeadsetControlBridge::setEqualizerBand(const QString& deviceKey, int band, double value)
{
    if (deviceKey != activeDeviceKey() || !hasEqualizerCapability() || !std::isfinite(value))
        return;
    const auto current = equalizerCurve();
    auto curve = current;
    if (band < 0 || band >= curve.size())
        return;
    curve[band] = value;
    curve = HeadsetEqualizer::clamp(curve, m_cachedState.equalizerLayout);
    // Releasing an unmoved slider must not replace a curve set outside the app.
    if (curve.isEmpty() || (customEqualizerEnabled() && curve == current))
        return;
    auto entry = equalizerEntry();
    entry["custom"] = true;
    entry["bands"] = curve;
    saveEqualizerEntry(entry);
}

void HeadsetControlBridge::updateEqualizerModel(bool deviceChanged)
{
    m_equalizerBands.setBands(equalizerCurve(), deviceChanged);
    emit equalizerChanged();
}

void HeadsetControlBridge::setHeadsetVolume(int value)
{
    auto* settings = UserSettings::instance();
    value = qBound(-1, value, 128);
    const int previous = settings->headsetcontrolHeadsetVolume();
    settings->setHeadsetcontrolHeadsetVolume(value);
    // A deliberate same-value edit still retries after an adoption or failed write.
    if (previous == value)
        requestHeadsetVolume(value);
}

void HeadsetControlBridge::requestHeadsetVolume(int value)
{
    if (!m_monitor)
        return;
    const quint64 revision = ++m_headsetVolumeRequestRevision;
    m_pendingHeadsetVolumeLevel = value;
    emit pendingHeadsetVolumeLevelChanged();
    QMetaObject::invokeMethod(m_monitor, [monitor = m_monitor, value, revision] {
        monitor->setHeadsetVolume(value, revision);
    }, Qt::QueuedConnection);
}

int HeadsetControlBridge::settingValue(const QString& key) const
{
    if (const auto pending = m_pendingSettings.constFind(key); pending != m_pendingSettings.cend())
        return *pending;
    if (const int level = readback(key).level; level >= 0)
        return level;
    const auto* setting = savedSetting(key);
    return setting ? (UserSettings::instance()->*setting->value)() : -1;
}

void HeadsetControlBridge::editSetting(const QString& key, int value)
{
    const auto* setting = savedSetting(key);
    if (!setting)
        return;
    auto* settings = UserSettings::instance();
    value = qBound(setting->minimum, value, setting->maximum);
    const int previous = (settings->*setting->value)();
    (settings->*setting->save)(value);
    // A deliberate same-value edit still retries after an adoption or failed write.
    if (previous == value)
        requestSetting(key, value);
}

void HeadsetControlBridge::requestSetting(const QString& key, int value)
{
    if (!m_monitor)
        return;
    const quint64 revision = ++m_settingRequestRevisions[key];
    m_pendingSettings.insert(key, value);
    emit settingReadbacksChanged();
    QMetaObject::invokeMethod(m_monitor, [monitor = m_monitor, key, value, revision, device = activeDeviceKey()] {
        monitor->editSetting(key, value, revision, device);
    }, Qt::QueuedConnection);
}

void HeadsetControlBridge::adoptSetting(const QString& key, int value, quint64 revision)
{
    const auto* setting = savedSetting(key);
    if (!setting || revision < m_settingRequestRevisions.value(key))
        return;
    QScopedValueRollback<bool> adopting(m_adoptingSetting, true);
    (UserSettings::instance()->*setting->save)(value);
}

void HeadsetControlBridge::adoptSidetone(int value, quint64 revision, const QString& switchKey)
{
    // A later edit to another preference must not hide this one's revision.
    if (revision < m_sidetoneEditRevisions.value(switchKey))
        return;
    auto* settings = UserSettings::instance();
    if (!switchKey.isEmpty()) {
        auto switches = settings->headsetcontrolSidetoneSwitches();
        switches[switchKey] = value > 0;
        settings->setHeadsetcontrolSidetoneSwitches(switches);
        return;
    }
    QScopedValueRollback<bool> adopting(m_adoptingSidetone, true);
    settings->setHeadsetcontrolSidetone(value);
}

void HeadsetControlBridge::setSidetone(int value)
{
    auto* settings = UserSettings::instance();
    if (!hasSidetoneCapability() || activeDeviceKey().isEmpty())
        return;
    if (m_cachedState.sidetoneMode == headsetcontrol::SidetoneMode::OnOff) {
        auto switches = settings->headsetcontrolSidetoneSwitches();
        switches[activeDeviceKey()] = value > 0;
        settings->setHeadsetcontrolSidetoneSwitches(switches);
        if (settings->headsetcontrolSidetoneSwitches() == switches)
            requestSidetone(value > 0 ? 128 : 0);
        return;
    }
    value = qBound(0, value, 128);
    const int previous = settings->headsetcontrolSidetone();
    settings->setHeadsetcontrolSidetone(value);
    // An adopted level may not have been saved. A deliberate edit to the saved
    // value still needs a command, even when UserSettings emits no change signal.
    if (previous == value)
        requestSidetone(value);
}

void HeadsetControlBridge::requestSidetone(int value)
{
    if (!m_monitor)
        return;
    const quint64 revision = ++m_sidetoneRequestRevision;
    const auto target = m_cachedState.sidetoneTarget();
    m_sidetoneEditRevisions.insert(target.switchKey(), revision);
    m_pendingSidetoneLevel = value;
    emit pendingSidetoneLevelChanged();
    QMetaObject::invokeMethod(m_monitor, [monitor = m_monitor, value, revision, target] {
        monitor->setSidetone(value, revision, target);
    }, Qt::QueuedConnection);
}

void HeadsetControlBridge::setAnc(int value)
{
    UserSettings::instance()->setHeadsetcontrolAnc(value);
}

void HeadsetControlBridge::setAncStartupMode(int value)
{
    UserSettings::instance()->setHeadsetcontrolAncStartupMode(value);
}

void HeadsetControlBridge::setAncButtonModes(int value)
{
    UserSettings::instance()->setHeadsetcontrolAncButtonModes(value);
}

void HeadsetControlBridge::setMicVolume(int value)
{
    editSetting("micVolume", value);
}

void HeadsetControlBridge::setNoiseFilter(int value)
{
    UserSettings::instance()->setHeadsetcontrolNoiseFilter(value);
}

void HeadsetControlBridge::setVolumeLimiter(int value)
{
    editSetting("volumeLimiter", value);
}

void HeadsetControlBridge::setMicMuteLedBrightness(int value)
{
    editSetting("micMuteLedBrightness", value);
}

void HeadsetControlBridge::setBluetoothWhenPoweredOn(int value)
{
    UserSettings::instance()->setHeadsetcontrolBluetoothWhenPoweredOn(value);
}

void HeadsetControlBridge::setBluetoothCallVolume(int value)
{
    UserSettings::instance()->setHeadsetcontrolBluetoothCallVolume(value);
}

void HeadsetControlBridge::setInactiveTime(int value)
{
    editSetting("inactiveTime", value);
}

void HeadsetControlBridge::refreshNow()
{
    HeadsetControlMonitor* monitor = findMonitor();
    if (monitor) {
        QMetaObject::invokeMethod(monitor, "requestRefresh", Qt::QueuedConnection);
    }
}

bool HeadsetControlBridge::hasHeadsetVolumeCapability() const
{
    return m_cachedState.hasHeadsetVolumeCapability;
}

bool HeadsetControlBridge::canReadHeadsetVolume() const
{
    return m_cachedState.canReadHeadsetVolume;
}

int HeadsetControlBridge::headsetVolumeLevel() const
{
    return m_cachedState.headsetVolumeLevel;
}

bool HeadsetControlBridge::hasSidetoneCapability() const
{
    return m_cachedState.hasSidetoneCapability;
}

bool HeadsetControlBridge::hasLightsCapability() const
{
    return m_cachedState.hasLightsCapability;
}

bool HeadsetControlBridge::hasLightColorCapability() const
{
    return m_cachedState.hasLightColorCapability;
}

bool HeadsetControlBridge::hasRotateToMuteCapability() const
{
    return m_cachedState.hasRotateToMuteCapability;
}

bool HeadsetControlBridge::hasChatMixCapability() const
{
    return m_cachedState.hasChatMixCapability;
}

bool HeadsetControlBridge::hasVoicePromptsCapability() const
{
    return m_cachedState.hasVoicePromptsCapability;
}

bool HeadsetControlBridge::hasEqualizerPresetsCapability() const
{
    return m_cachedState.hasEqualizerPresetsCapability;
}

bool HeadsetControlBridge::hasInactiveTimeCapability() const
{
    return m_cachedState.hasInactiveTimeCapability;
}

bool HeadsetControlBridge::hasAncCapability() const
{
    return m_cachedState.hasAncCapability;
}

bool HeadsetControlBridge::hasAncStartupModeCapability() const
{
    return m_cachedState.hasAncStartupModeCapability;
}

bool HeadsetControlBridge::hasAncButtonModesCapability() const
{
    return m_cachedState.hasAncButtonModesCapability;
}

bool HeadsetControlBridge::hasMicVolumeCapability() const
{
    return m_cachedState.hasMicVolumeCapability;
}

bool HeadsetControlBridge::hasNoiseFilterCapability() const
{
    return m_cachedState.hasNoiseFilterCapability;
}

bool HeadsetControlBridge::hasVolumeLimiterCapability() const
{
    return m_cachedState.hasVolumeLimiterCapability;
}

bool HeadsetControlBridge::hasMicMuteLedBrightnessCapability() const
{
    return m_cachedState.hasMicMuteLedBrightnessCapability;
}

bool HeadsetControlBridge::hasBluetoothWhenPoweredOnCapability() const
{
    return m_cachedState.hasBluetoothWhenPoweredOnCapability;
}

bool HeadsetControlBridge::hasBluetoothCallVolumeCapability() const
{
    return m_cachedState.hasBluetoothCallVolumeCapability;
}

QString HeadsetControlBridge::deviceName() const
{
    return m_cachedState.deviceName;
}

QString HeadsetControlBridge::displayName() const
{
    return m_cachedState.displayName;
}

QString HeadsetControlBridge::batteryStatus() const
{
    return m_cachedState.batteryStatus;
}

int HeadsetControlBridge::batteryLevel() const
{
    return m_cachedState.batteryLevel;
}

int HeadsetControlBridge::timeToFullMinutes() const
{
    return m_cachedState.timeToFullMinutes;
}

int HeadsetControlBridge::timeToEmptyMinutes() const
{
    return m_cachedState.timeToEmptyMinutes;
}

QString HeadsetControlBridge::batteryIcon() const
{
    const int level = batteryLevel();
    const QString status = batteryStatus();
    const int lowBatteryThreshold = UserSettings::instance()->headsetcontrolLowBatteryThreshold();

    const bool charging = status == "BATTERY_CHARGING";
    if (status == "BATTERY_UNAVAILABLE" || (level < 0 && !charging)) {
        return QString::fromUtf8("❌");
    }

    QString icon;
    if (charging) {
        icon += QString::fromUtf8("⚡︎");
    }

    // Charging headsets may not report a level yet.
    if (level >= 0) {
        icon += level <= lowBatteryThreshold ? QString::fromUtf8("🪫") : QString::fromUtf8("🔋");
    }
    return icon;
}

int HeadsetControlBridge::chatMix() const
{
    return m_cachedState.chatMix;
}

int HeadsetControlBridge::micMuted() const
{
    return m_cachedState.micMuted;
}

int HeadsetControlBridge::micAttached() const
{
    return m_cachedState.micAttached;
}

QString HeadsetControlBridge::sidetoneMode() const
{
    switch (m_cachedState.sidetoneMode) {
    case headsetcontrol::SidetoneMode::OnOff: return QStringLiteral("OnOff");
    case headsetcontrol::SidetoneMode::Levels: return QStringLiteral("Levels");
    default: return QStringLiteral("Unknown");
    }
}

int HeadsetControlBridge::sidetoneLevel() const
{
    return m_cachedState.sidetoneLevel;
}

QStringList HeadsetControlBridge::equalizerPresetNames() const
{
    return m_cachedState.equalizerPresetNames;
}

bool HeadsetControlBridge::anyDeviceFound() const
{
    return m_cachedState.anyDeviceFound;
}

bool HeadsetControlBridge::testModeEnabled() const
{
    return m_cachedState.testModeEnabled;
}

int HeadsetControlBridge::testProfile() const
{
    return m_cachedState.testProfile;
}

void HeadsetControlBridge::updateLowBatteryNotificationState()
{
    const int level = batteryLevel();
    const int lowBatteryThreshold = UserSettings::instance()->headsetcontrolLowBatteryThreshold();

    if (batteryStatus() != "BATTERY_AVAILABLE" || level < 0 || level > lowBatteryThreshold ||
        !UserSettings::instance()->enableNotifications())
    {
        m_lowBatteryNotificationSent = false;
        return;
    }

    if (!m_lowBatteryNotificationSent) {
        emit lowHeadsetBattery();
        m_lowBatteryNotificationSent = true;
    }
}

void HeadsetControlBridge::applyState(const HeadsetControlState& state)
{
    const HeadsetControlState previous = m_cachedState;
    m_cachedState = state;
    const bool equalizerSettled = m_equalizerEditPending
        && state.equalizerRequestRevision >= m_equalizerRequestRevision;
    if (equalizerSettled)
        m_equalizerEditPending = false;
    if (equalizerSettled || previous.activeDeviceKey != state.activeDeviceKey
        || previous.canReadEqualizerPreset != state.canReadEqualizerPreset
        || previous.activeEqualizerPreset != state.activeEqualizerPreset
        || previous.equalizerPresetNames != state.equalizerPresetNames
        || previous.hasEqualizerCapability != state.hasEqualizerCapability
        || previous.equalizerLayout != state.equalizerLayout
        || previous.equalizerPresetCurves != state.equalizerPresetCurves)
        updateEqualizerModel(previous.activeDeviceKey != state.activeDeviceKey);
    // Earlier command acknowledgements must not reset a newer wheel/drag target.
    const bool sidetoneChanged = previous.sidetoneGeneration != state.sidetoneGeneration
        || previous.activeDeviceKey != state.activeDeviceKey || previous.sidetoneMode != state.sidetoneMode
        || previous.hasSidetoneCapability != state.hasSidetoneCapability;
    if (m_pendingSidetoneLevel >= 0 && (sidetoneChanged || state.sidetoneRequestRevision >= m_sidetoneRequestRevision))
    {
        m_pendingSidetoneLevel = -1;
        emit pendingSidetoneLevelChanged();
    }

    if (m_pendingHeadsetVolumeLevel >= 0 && state.headsetVolumeRequestRevision >= m_headsetVolumeRequestRevision)
    {
        m_pendingHeadsetVolumeLevel = -1;
        emit pendingHeadsetVolumeLevelChanged();
    }

    const auto settledSettings = m_pendingSettings.removeIf([&](const auto& pending) {
        return state.settingReadbacks.value(pending.key()).requestRevision
            >= m_settingRequestRevisions.value(pending.key());
    });
    if (settledSettings > 0 || previous.settingReadbacks != state.settingReadbacks)
        emit settingReadbacksChanged();

    const bool capabilitiesChangedNow =
        sidetoneChanged ||
        previous.hasHeadsetVolumeCapability != m_cachedState.hasHeadsetVolumeCapability ||
        previous.canReadHeadsetVolume != m_cachedState.canReadHeadsetVolume ||
        previous.hasLightsCapability != m_cachedState.hasLightsCapability ||
        previous.hasLightColorCapability != m_cachedState.hasLightColorCapability ||
        previous.hasRotateToMuteCapability != m_cachedState.hasRotateToMuteCapability ||
        previous.hasChatMixCapability != m_cachedState.hasChatMixCapability ||
        previous.hasVoicePromptsCapability != m_cachedState.hasVoicePromptsCapability ||
        previous.hasEqualizerPresetsCapability != m_cachedState.hasEqualizerPresetsCapability ||
        previous.hasMicVolumeCapability != m_cachedState.hasMicVolumeCapability ||
        previous.hasAncButtonModesCapability != m_cachedState.hasAncButtonModesCapability ||
        previous.hasAncStartupModeCapability != m_cachedState.hasAncStartupModeCapability ||
        previous.hasAncCapability != m_cachedState.hasAncCapability ||
        previous.hasNoiseFilterCapability != m_cachedState.hasNoiseFilterCapability ||
        previous.hasVolumeLimiterCapability != m_cachedState.hasVolumeLimiterCapability ||
        previous.hasMicMuteLedBrightnessCapability != m_cachedState.hasMicMuteLedBrightnessCapability ||
        previous.hasBluetoothWhenPoweredOnCapability != m_cachedState.hasBluetoothWhenPoweredOnCapability ||
        previous.hasBluetoothCallVolumeCapability != m_cachedState.hasBluetoothCallVolumeCapability ||
        previous.hasInactiveTimeCapability != m_cachedState.hasInactiveTimeCapability;

    if (capabilitiesChangedNow)
    {
        emit capabilitiesChanged();
    }
    if (previous.deviceName != m_cachedState.deviceName)
    {
        emit deviceNameChanged();
    }
    if (previous.displayName != m_cachedState.displayName)
    {
        emit displayNameChanged();
    }
    if (previous.batteryStatus != m_cachedState.batteryStatus)
    {
        emit batteryStatusChanged();
        emit batteryIconChanged();
    }
    if (previous.batteryLevel != m_cachedState.batteryLevel)
    {
        emit batteryLevelChanged();
        emit batteryIconChanged();
    }
    if (previous.timeToFullMinutes != m_cachedState.timeToFullMinutes)
        emit timeToFullMinutesChanged();
    if (previous.timeToEmptyMinutes != m_cachedState.timeToEmptyMinutes)
        emit timeToEmptyMinutesChanged();
    if (previous.chatMix != m_cachedState.chatMix)
    {
        emit chatMixChanged();
    }
    if (previous.micMuted != m_cachedState.micMuted)
        emit micMutedChanged();
    if (previous.micAttached != m_cachedState.micAttached)
        emit micAttachedChanged();
    if (previous.headsetVolumeLevel != m_cachedState.headsetVolumeLevel)
        emit headsetVolumeLevelChanged();
    if (previous.sidetoneLevel != m_cachedState.sidetoneLevel)
        emit sidetoneLevelChanged();
    if (previous.equalizerPresetNames != m_cachedState.equalizerPresetNames)
    {
        emit equalizerPresetNamesChanged();
    }
    if (previous.anyDeviceFound != m_cachedState.anyDeviceFound)
    {
        if (!m_cachedState.anyDeviceFound)
        {
            m_lowBatteryNotificationSent = false;
        }
        emit anyDeviceFoundChanged();
    }
    if (previous.testModeEnabled != m_cachedState.testModeEnabled)
    {
        emit testModeEnabledChanged();
    }
    if (previous.testProfile != m_cachedState.testProfile)
    {
        emit testProfileChanged();
    }
    if (previous.deviceName != state.deviceName)
        m_lowBatteryNotificationSent = false;
    updateLowBatteryNotificationState();
}

void HeadsetControlBridge::setFetchRate(int seconds)
{
    HeadsetControlMonitor* monitor = findMonitor();
    if (monitor) {
        int intervalMs = qBound(60, seconds, 86400) * 1000;
        QMetaObject::invokeMethod(monitor, "setFetchInterval", Qt::QueuedConnection,
                                  Q_ARG(int, intervalMs));
    }
}

void HeadsetControlBridge::setTestModeEnabled(bool enabled)
{
    HeadsetControlMonitor* monitor = findMonitor();
    if (monitor) {
        QMetaObject::invokeMethod(monitor, "setTestModeEnabled", Qt::QueuedConnection,
                                  Q_ARG(bool, enabled));
    }
}

void HeadsetControlBridge::setTestProfile(int profile)
{
    HeadsetControlMonitor* monitor = findMonitor();
    if (monitor) {
        QMetaObject::invokeMethod(monitor, "setTestProfile", Qt::QueuedConnection,
                                  Q_ARG(int, profile));
    }
}
