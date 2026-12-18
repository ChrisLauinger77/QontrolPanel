#include "headsetcontrolmonitor.h"
#include "logmanager.h"
#include "headsetlevelpolicy.h"
#include <QRegularExpression>

namespace
{
    constexpr int kDisconnectedFetchIntervalMs = 60000;
    constexpr int kMinimumFetchIntervalMs = 60000;
    constexpr int kMaxSettingAttempts = 3;
}

HeadsetControlMonitor::HeadsetControlMonitor(QObject *parent, HeadsetDiscovery discover,
    EqualizerInfoReader readEqualizerInfo, SidetoneModeReader readSidetoneMode, DeviceKeyReader readDeviceKey)
    : QObject(parent), m_discoverHeadsets(std::move(discover)), m_readEqualizerInfo(std::move(readEqualizerInfo)), m_readSidetoneMode(std::move(readSidetoneMode)),
      m_readDeviceKey(std::move(readDeviceKey)), m_fetchTimer(new QTimer(this)), m_isMonitoring(false), m_fetchIntervalMs(30000), m_hasSidetoneCapability(false), m_hasLightsCapability(false), m_hasLightColorCapability(false), m_hasRotateToMuteCapability(false), m_hasChatMixCapability(false), m_hasVoicePromptsCapability(false), m_hasEqualizerPresetsCapability(false), m_hasInactiveTimeCapability(false), m_deviceName(""), m_batteryStatus("BATTERY_UNAVAILABLE"), m_batteryLevel(-1), m_chatMix(-1), m_anyDeviceFound(false), m_isFetching(false), m_activeHeadsetIndex(-1), m_activeHeadsetSettingsKey(""), m_testModeEnabled(false), m_testProfile(3)
{
    LOG_INFO("HeadsetControlManager",
             QString("HeadsetControlMonitor initialized - HeadsetControl library version: %1")
                 .arg(QString::fromStdString(std::string(headsetcontrol::version()))));

    qRegisterMetaType<HeadsetControlState>();
    qRegisterMetaType<QList<HeadsetControlDevice>>();
    m_fetchTimer->setInterval(m_fetchIntervalMs);
    m_fetchTimer->setSingleShot(true);

    connect(m_fetchTimer, &QTimer::timeout, this, &HeadsetControlMonitor::fetchHeadsetInfo);
}

HeadsetControlMonitor::~HeadsetControlMonitor()
{
    LOG_INFO("HeadsetControlManager",
             "HeadsetControlMonitor destructor called");
    stopMonitoring();
}

void HeadsetControlMonitor::startMonitoring()
{
    if (m_isMonitoring)
    {
        LOG_INFO("HeadsetControlManager",
                 "Headset monitoring already running, ignoring start request");
        return;
    }

    LOG_INFO("HeadsetControlManager",
             QString("Starting headset monitoring (fetch interval: %1ms)").arg(m_fetchIntervalMs));

    m_isMonitoring = true;
    m_lastFetchCompleted = QElapsedTimer();
    applyTestDeviceConfiguration();
    fetchHeadsetInfoInternal(true);

    emit monitoringStateChanged(true);
}

void HeadsetControlMonitor::stopMonitoring()
{
    if (!m_isMonitoring)
    {
        return;
    }

    LOG_INFO("HeadsetControlManager",
             "Stopping headset monitoring");

    m_isMonitoring = false;
    m_fetchTimer->stop();
    finishSidetoneEdit();

    clearDeviceState();
    emit operationErrorChanged({});
    emit monitoringStateChanged(false);

    LOG_INFO("HeadsetControlManager",
             "Headset monitoring stopped and data cleared");
}

bool HeadsetControlMonitor::isMonitoring() const
{
    return m_isMonitoring;
}

void HeadsetControlMonitor::setLights(bool enabled)
{
    auto desired = m_desiredSettings;
    desired["lights"] = enabled;
    setDesiredSettings(desired);
}

void HeadsetControlMonitor::setRotateToMute(bool enabled)
{
    auto desired = m_desiredSettings;
    desired["rotateToMute"] = enabled;
    setDesiredSettings(desired);
}

void HeadsetControlMonitor::setVoicePrompts(bool enabled)
{
    auto desired = m_desiredSettings;
    desired["voicePrompts"] = enabled;
    setDesiredSettings(desired);
}

void HeadsetControlMonitor::setEqualizerPreset(int preset)
{
    auto desired = m_desiredSettings;
    desired["equalizerPreset"] = preset;
    setDesiredSettings(desired);
}

void HeadsetControlMonitor::setHeadsetVolume(int value, quint64 requestRevision)
{
    value = qBound(-1, value, 128);
    m_settingAttempts.remove("headsetVolume");
    m_headsetVolumeWriteRequested = value >= 0;
    m_headsetVolumeRequestRevision = requestRevision;
    setDesiredSettings({{"headsetVolume", value}});
    emit snapshotReady(snapshot());
}

bool HeadsetControlMonitor::sidetoneEditTargetsActiveDevice() const
{
    return m_pendingSidetone && m_hasSidetoneCapability
        && m_pendingSidetone->target.deviceKey == m_activeHeadsetSettingsKey
        && m_pendingSidetone->target.mode == m_sidetoneMode;
}

quint64 HeadsetControlMonitor::sidetoneRevision() const
{
    return m_pendingSidetone ? m_pendingSidetone->revision : m_lastSidetoneRevision;
}

void HeadsetControlMonitor::finishSidetoneEdit()
{
    m_lastSidetoneRevision = sidetoneRevision();
    m_pendingSidetone.reset();
}

void HeadsetControlMonitor::setSidetone(int value, quint64 requestRevision, const SidetoneTarget& target)
{
    const QString switchKey = target.switchKey();
    const int level = switchKey.isEmpty() ? qBound(0, value, 128) : (value > 0 ? 128 : 0);
    if (!target.deviceKey.isEmpty())
        rememberSidetone(level, switchKey);
    if (!m_isMonitoring || target.deviceKey.isEmpty()) {
        // A command delivered after stop only updates the saved preference.
        m_lastSidetoneRevision = requestRevision;
        emit snapshotReady(snapshot());
        return;
    }

    m_pendingSidetone = SidetoneEdit{target, level, requestRevision};
    if (activeHeadset()) {
        // A different write-only slider can have restored an older shared level.
        const bool sharedSlider = m_hasSidetoneCapability && switchKey.isEmpty()
            && m_sidetoneMode != headsetcontrol::SidetoneMode::OnOff;
        if (sidetoneEditTargetsActiveDevice() || (sharedSlider && !m_canReadSidetone)) {
            m_settingAttempts.remove("sidetone");
            applyPendingSettings();
        } else {
            // Reject the command permanently. A readable slider can adopt its
            // next reading even if the late edit only changed the preference.
            finishSidetoneEdit();
            if (sharedSlider)
                m_appliedSettings.remove("sidetone");
            emit operationErrorChanged(tr("Sidetone was saved but could not be applied because the headset or its mode changed."));
        }
    }
    // Settle optimistic UI independently of the worker's outstanding hardware edit.
    emit snapshotReady(snapshot());
}

void HeadsetControlMonitor::setInactiveTime(int value)
{
    auto desired = m_desiredSettings;
    desired["inactiveTime"] = value;
    setDesiredSettings(desired);
}

void HeadsetControlMonitor::fetchHeadsetInfo()
{
    fetchHeadsetInfoInternal(true);
}

void HeadsetControlMonitor::fetchHeadsetInfoInternal(bool bypassRecentFetch)
{
    if (!m_isMonitoring)
    {
        return;
    }

    if (m_isFetching)
    {
        LOG_INFO("HeadsetControlManager",
                 "Headset polling already active, skipping duplicate polling request");
        return;
    }

    if (!bypassRecentFetch && m_lastFetchCompleted.isValid() && m_lastFetchCompleted.elapsed() < kMinimumFetchIntervalMs)
    {
        LOG_INFO("HeadsetControlManager",
                 "Headset polling completed during the last 60 seconds, skipping polling request");
        return;
    }

    m_isFetching = true;
    m_fetchTimer->stop();
    LOG_INFO("HeadsetControlManager",
             "Starting headset polling");

    try
    {
        applyTestDeviceConfiguration();

        // Discover headsets
        QElapsedTimer pollTimer;
        pollTimer.start();

        LOG_INFO("HeadsetControlManager", "Starting headset discovery");
        auto discoveredHeadsets = m_discoverHeadsets();
        LOG_INFO("HeadsetControlManager",
                 QString("Headset discovery returned after %1ms").arg(pollTimer.elapsed()));

        m_headsets = std::move(discoveredHeadsets);
        // Layout initialization belongs to these handles, even when the device
        // identity and its desired curve survive rediscovery. Retain failed-write
        // attempt counts so normal polling cannot bypass the bounded retry policy.
        m_appliedSettings.remove("equalizerBootstrap");
        LOG_INFO("HeadsetControlManager",
                 QString("Headset list replacement completed after %1ms").arg(pollTimer.elapsed()));

        if (m_headsets.empty())
        {
            LOG_INFO("HeadsetControlManager",
                     "No headset devices found");

            clearDeviceState();
            updateFetchTimerInterval(false);
            m_lastFetchCompleted.start();
            m_isFetching = false;
            scheduleNextFetch();
            return;
        }

        LOG_INFO("HeadsetControlManager",
                 QString("Found %1 headset device(s)").arg(m_headsets.size()));

        updateDeviceCache();
        updateFetchTimerInterval(m_anyDeviceFound);
    }
    catch (const std::exception &e)
    {
        LOG_CRITICAL("HeadsetControlManager",
                     QString("Exception during headset discovery: %1").arg(e.what()));
        clearDeviceState();
        emit operationErrorChanged(QString::fromUtf8(e.what()));
    }

    m_lastFetchCompleted.start();
    m_isFetching = false;
    scheduleNextFetch();
}

void HeadsetControlMonitor::requestRefresh()
{
    const bool retryPending = !m_settingAttempts.isEmpty();
    m_settingAttempts.clear();
    // Read before retrying writes so external level changes can be adopted.
    fetchHeadsetInfoInternal(retryPending || shouldBypassRecentFetchForManualRequest());
}

bool HeadsetControlMonitor::shouldBypassRecentFetchForManualRequest() const
{
    return m_testModeEnabled || !m_anyDeviceFound || m_batteryLevel < 0 || m_batteryStatus == "BATTERY_UNAVAILABLE" || m_batteryStatus == "BATTERY_HIDERROR" || m_batteryStatus == "BATTERY_TIMEOUT";
}

void HeadsetControlMonitor::scheduleNextFetch()
{
    if (m_isMonitoring)
    {
        m_fetchTimer->start();
    }
}

void HeadsetControlMonitor::updateDeviceCache()
{
    QList<HeadsetControlDevice> newDevices;
    int activeHeadsetIndex = -1;

    for (int headsetIndex = 0; headsetIndex < static_cast<int>(m_headsets.size()); ++headsetIndex)
    {
        headsetcontrol::Headset &headset = m_headsets[headsetIndex];
        HeadsetControlDevice device;
        bool deviceReachable = true;

        device.deviceName = QString::fromStdString(std::string(headset.name()));
        device.vendorId = QString("0x%1").arg(headset.vendorId(), 4, 16, QChar('0')).toUpper();
        device.productId = QString("0x%1").arg(headset.productId(), 4, 16, QChar('0')).toUpper();

        device.capabilities = getCapabilityList(headset);

        // Query battery if supported
        if (headset.supports(CAP_BATTERY_STATUS))
        {
            headsetcontrol::Result<headsetcontrol::BatteryResult> batteryResult = headset.getBattery();
            if (batteryResult)
            {
                device.batteryLevel = batteryResult->level_percent;
                device.timeToFullMinutes = qMax(-1, batteryResult->time_to_full_min.value_or(-1));
                device.timeToEmptyMinutes = qMax(-1, batteryResult->time_to_empty_min.value_or(-1));
                device.batteryStatus = batteryStatusToString(batteryResult->status);

                LOG_INFO("HeadsetControlManager",
                         QString("Device %1: Battery %2 at %3%")
                             .arg(device.deviceName, device.batteryStatus)
                             .arg(device.batteryLevel));
            }
            else
            {
                device.batteryLevel = -1;
                device.batteryStatus = batteryStatusFromError(batteryResult.error());
                deviceReachable = false;
                LOG_WARN("HeadsetControlManager",
                         QString("Failed to read battery: %1")
                             .arg(QString::fromStdString(batteryResult.error().fullMessage())));
            }
        }
        else
        {
            device.batteryStatus = "BATTERY_UNAVAILABLE";
            device.batteryLevel = -1;
        }

        if (deviceReachable && headset.supports(CAP_CHATMIX_STATUS))
        {
            headsetcontrol::Result<headsetcontrol::ChatmixResult> chatMixResult = headset.getChatmix();
            if (chatMixResult)
            {
                device.chatMix = chatMixResult->level;

                LOG_INFO("HeadsetControlManager",
                         QString("Device %1: ChatMix %2")
                             .arg(device.deviceName)
                             .arg(device.chatMix));
            }
            else
            {
                device.chatMix = -1;
                LOG_WARN("HeadsetControlManager",
                         QString("Failed to read ChatMix: %1")
                             .arg(QString::fromStdString(chatMixResult.error().fullMessage())));
            }
        }
        else
        {
            device.chatMix = -1;
        }

        // These reads can perform extra HID requests or time out. Query each once
        // per poll, only after the headset has responded to the reachability check.
        if (deviceReachable && headset.supports(CAP_MICROPHONE_MUTE_STATUS))
        {
            const auto mute = headset.getMicMuteStatus();
            if (mute)
                device.micMuted = mute->muted ? 1 : 0;
            else
                LOG_WARN("HeadsetControlManager",
                         QString("Failed to read microphone mute status: %1")
                             .arg(QString::fromStdString(mute.error().fullMessage())));
        }
        if (deviceReachable && headset.supports(CAP_MICROPHONE_ATTACHMENT_STATUS))
        {
            const auto attachment = headset.getMicAttachmentStatus();
            if (attachment)
                device.micAttached = attachment->attached ? 1 : 0;
            else
                LOG_WARN("HeadsetControlManager",
                         QString("Failed to read microphone attachment status: %1")
                             .arg(QString::fromStdString(attachment.error().fullMessage())));
        }

        if (deviceReachable && headset.supports(CAP_SIDETONE_STATUS))
        {
            const auto sidetone = headset.getSidetone();
            if (sidetone && sidetone->current_level <= 128)
                device.sidetoneLevel = sidetone->current_level;
            else
                LOG_WARN("HeadsetControlManager", sidetone
                    ? QString("Invalid sidetone level: %1").arg(sidetone->current_level)
                    : QString("Failed to read sidetone: %1").arg(QString::fromStdString(sidetone.error().fullMessage())));
        }

        if (deviceReachable && headset.canRead(CAP_HEADSET_VOLUME))
        {
            const auto volume = headset.getHeadsetVolume();
            if (volume && volume->volume <= 128)
                device.headsetVolumeLevel = volume->volume;
            else
                LOG_WARN("HeadsetControlManager", volume
                    ? QString("Invalid headset volume: %1").arg(volume->volume)
                    : QString("Failed to read headset volume: %1").arg(QString::fromStdString(volume.error().fullMessage())));
        }

        // Opening a device can refine its product name (e.g. a paired Jabra headset).
        // Read the names after the battery and ChatMix queries have opened it.
        const auto vendorName = headset.vendorName();
        const auto productName = headset.productName();
        device.vendor = vendorName.empty() ? device.vendorId
            : QString::fromUtf8(vendorName.data(), static_cast<qsizetype>(vendorName.size()));
        device.product = productName.empty() ? device.productId
            : QString::fromUtf8(productName.data(), static_cast<qsizetype>(productName.size()));

        LOG_INFO("HeadsetControlManager",
                 QString("Found headset device: %1 with %2 capabilities")
                     .arg(device.deviceName)
                     .arg(device.capabilities.size()));

        // Keep the synthetic error profile selectable for bounded write-retry tests,
        // without treating its failed battery query as permission for extra HID reads.
        const bool selectableTestDevice = m_testModeEnabled && headset.vendorId() == 0xF00B && headset.productId() == 0xA00C;
        if ((deviceReachable || selectableTestDevice) && activeHeadsetIndex < 0)
        {
            activeHeadsetIndex = headsetIndex;
        }
        else if (!deviceReachable && !selectableTestDevice)
        {
            LOG_INFO("HeadsetControlManager",
                     QString("Headset device %1 is not reachable; saved settings will not be applied until it responds")
                         .arg(device.deviceName));
        }

        newDevices.append(device);
    }

    m_cachedDevices = newDevices;
    m_activeHeadsetIndex = activeHeadsetIndex;
    updateCapabilities();
    updateSidetoneFromDevice();
    updateHeadsetVolumeFromDevice();
    applyPendingSettings();

    // Update bridge battery info from the first device
    const int primaryDeviceIndex = m_activeHeadsetIndex >= 0 ? m_activeHeadsetIndex : 0;
    if (primaryDeviceIndex >= 0 && primaryDeviceIndex < m_cachedDevices.size())
    {
        const HeadsetControlDevice &primaryDevice = m_cachedDevices.at(primaryDeviceIndex);
        if (primaryDevice.batteryStatus != m_batteryStatus)
        {
            m_batteryStatus = primaryDevice.batteryStatus;
            emit batteryStatusChanged();
        }
        if (primaryDevice.batteryLevel != m_batteryLevel)
        {
            m_batteryLevel = primaryDevice.batteryLevel;
            emit batteryLevelChanged();
        }
        if (primaryDevice.timeToFullMinutes != m_timeToFullMinutes)
        {
            m_timeToFullMinutes = primaryDevice.timeToFullMinutes;
            emit timeToFullMinutesChanged();
        }
        if (primaryDevice.timeToEmptyMinutes != m_timeToEmptyMinutes)
        {
            m_timeToEmptyMinutes = primaryDevice.timeToEmptyMinutes;
            emit timeToEmptyMinutesChanged();
        }
        if (primaryDevice.chatMix != m_chatMix)
        {
            m_chatMix = primaryDevice.chatMix;
            emit chatMixChanged();
        }
        if (primaryDevice.micMuted != m_micMuted)
        {
            m_micMuted = primaryDevice.micMuted;
            emit micMutedChanged();
        }
        if (primaryDevice.micAttached != m_micAttached)
        {
            m_micAttached = primaryDevice.micAttached;
            emit micAttachedChanged();
        }
    }

    emit snapshotReady(snapshot());
    emit headsetDataUpdated(m_cachedDevices);
}

headsetcontrol::Headset *HeadsetControlMonitor::activeHeadset()
{
    if (m_activeHeadsetIndex < 0 || m_activeHeadsetIndex >= static_cast<int>(m_headsets.size()))
    {
        return nullptr;
    }

    return &m_headsets[m_activeHeadsetIndex];
}

QString HeadsetControlMonitor::activeHeadsetSettingsKey(const headsetcontrol::Headset &headset)
{
    return QString("%1:%2:%3")
        .arg(headset.vendorId(), 4, 16, QChar('0'))
        .arg(headset.productId(), 4, 16, QChar('0'))
        .arg(QString::fromStdString(std::string(headset.name())));
}

void HeadsetControlMonitor::updateCapabilities()
{
    bool newSidetoneCapability = false;
    bool newCanReadSidetone = false;
    auto newSidetoneMode = headsetcontrol::SidetoneMode::Unknown;
    bool newHeadsetVolumeCapability = false;
    bool newCanReadHeadsetVolume = false;
    bool newLightsCapability = false;
    bool newLightColorCapability = false;
    bool newRotateToMuteCapability = false;
    bool newChatMixCapability = false;
    bool newVoicePromptsCapability = false;
    bool newEqualizerPresetsCapability = false;
    bool newInactivetimeCapability = false;
    bool newBluetoothCallVolumeCapability = false;
    bool newBluetoothWhenPoweredOnCapability = false;
    bool newMicMuteLedBrightnessCapability = false;
    bool newVolumeLimiterCapability = false;
    bool newNoiseFilterCapability = false;
    bool newMicVolumeCapability = false;
    bool newAncButtonModesCapability = false;
    bool newAncStartupModeCapability = false;
    bool newAncCapability = false;
    QString newDeviceName = "";
    QString newDisplayName;
    QString newActiveHeadsetSettingsKey = "";
    QStringList newEqualizerPresetNames;
    QVariantList newEqualizerPresetCurves;
    bool newAnyDeviceFound = m_activeHeadsetIndex >= 0;

    if (headsetcontrol::Headset *active = activeHeadset())
    {
        const headsetcontrol::Headset &headset = *active;
        newDeviceName = QString::fromStdString(std::string(headset.name()));
        const auto productName = headset.productName();
        newDisplayName = productName.empty() ? newDeviceName
            : QString::fromUtf8(productName.data(), static_cast<qsizetype>(productName.size()));
        newActiveHeadsetSettingsKey = m_readDeviceKey(headset);

        newSidetoneCapability = headset.supports(CAP_SIDETONE);
        newCanReadSidetone = headset.supports(CAP_SIDETONE_STATUS);
        if (newSidetoneCapability)
            newSidetoneMode = m_readSidetoneMode(headset);
        newHeadsetVolumeCapability = headset.supports(CAP_HEADSET_VOLUME);
        newCanReadHeadsetVolume = headset.canRead(CAP_HEADSET_VOLUME);
        newLightsCapability = headset.supports(CAP_LIGHTS);
        newLightColorCapability = headset.supports(CAP_LIGHT_COLOR);
        newRotateToMuteCapability = headset.supports(CAP_ROTATE_TO_MUTE);
        newChatMixCapability = headset.supports(CAP_CHATMIX_STATUS);
        newVoicePromptsCapability = headset.supports(CAP_VOICE_PROMPTS);
        newEqualizerPresetsCapability = headset.supports(CAP_EQUALIZER_PRESET);
        newInactivetimeCapability = headset.supports(CAP_INACTIVE_TIME);
        newBluetoothCallVolumeCapability = headset.supports(CAP_BT_CALL_VOLUME);
        newBluetoothWhenPoweredOnCapability = headset.supports(CAP_BT_WHEN_POWERED_ON);
        newMicMuteLedBrightnessCapability = headset.supports(CAP_MICROPHONE_MUTE_LED_BRIGHTNESS);
        newVolumeLimiterCapability = headset.supports(CAP_VOLUME_LIMITER);
        newNoiseFilterCapability = headset.supports(CAP_NOISE_FILTER);
        newMicVolumeCapability = headset.supports(CAP_MICROPHONE_VOLUME);
        newAncButtonModesCapability = headset.supports(CAP_ANC_BUTTON_MODES);
        newAncStartupModeCapability = headset.supports(CAP_ANC_STARTUP_MODE);
        newAncCapability = headset.supports(CAP_ANC);

        if (newEqualizerPresetsCapability)
        {
            if (const auto presets = headset.getEqualizerPresets())
            {
                for (const auto &preset : presets->presets)
                {
                    newEqualizerPresetNames.append(QString::fromStdString(preset.name));
                    QVariantList curve;
                    for (float value : preset.values)
                        curve.append(double(value));
                    newEqualizerPresetCurves.append(QVariant(curve));
                }
            }

            if (newEqualizerPresetNames.isEmpty())
            {
                const int presetCount = headset.getEqualizerPresetsCount();
                for (int presetIndex = 0; presetIndex < presetCount; ++presetIndex)
                {
                    newEqualizerPresetNames.append(QString("Preset %1").arg(presetIndex + 1));
                }
            }
        }

        LOG_INFO("HeadsetControlManager",
                 QString("Device capabilities: %1")
                     .arg(getCapabilityList(headset).join(", ")));
    }

    m_hasEqualizerCapability = activeHeadset() && activeHeadset()->supports(CAP_EQUALIZER);
    m_equalizerPresetCurves = newEqualizerPresetCurves;
    updateEqualizerInfo();

    const bool sidetoneChanged = newActiveHeadsetSettingsKey != m_activeHeadsetSettingsKey ||
        newSidetoneCapability != m_hasSidetoneCapability || newCanReadSidetone != m_canReadSidetone ||
        newSidetoneMode != m_sidetoneMode;
    if (sidetoneChanged) {
        ++m_sidetoneGeneration;
        m_appliedSettings.remove("sidetone");
        m_settingAttempts.remove("sidetone");
    }

    if (newSidetoneCapability != m_hasSidetoneCapability ||
        newCanReadSidetone != m_canReadSidetone ||
        newSidetoneMode != m_sidetoneMode ||
        newHeadsetVolumeCapability != m_hasHeadsetVolumeCapability ||
        newCanReadHeadsetVolume != m_canReadHeadsetVolume ||
        newLightsCapability != m_hasLightsCapability ||
        newLightColorCapability != m_hasLightColorCapability ||
        newRotateToMuteCapability != m_hasRotateToMuteCapability ||
        newChatMixCapability != m_hasChatMixCapability ||
        newVoicePromptsCapability != m_hasVoicePromptsCapability ||
        newEqualizerPresetsCapability != m_hasEqualizerPresetsCapability ||
        newMicVolumeCapability != m_hasMicVolumeCapability ||
        newAncButtonModesCapability != m_hasAncButtonModesCapability ||
        newAncStartupModeCapability != m_hasAncStartupModeCapability ||
        newAncCapability != m_hasAncCapability ||
        newNoiseFilterCapability != m_hasNoiseFilterCapability ||
        newVolumeLimiterCapability != m_hasVolumeLimiterCapability ||
        newMicMuteLedBrightnessCapability != m_hasMicMuteLedBrightnessCapability ||
        newBluetoothWhenPoweredOnCapability != m_hasBluetoothWhenPoweredOnCapability ||
        newBluetoothCallVolumeCapability != m_hasBluetoothCallVolumeCapability ||
        newInactivetimeCapability != m_hasInactiveTimeCapability)
    {
        m_hasSidetoneCapability = newSidetoneCapability;
        m_canReadSidetone = newCanReadSidetone;
        m_sidetoneMode = newSidetoneMode;
        m_hasHeadsetVolumeCapability = newHeadsetVolumeCapability;
        m_canReadHeadsetVolume = newCanReadHeadsetVolume;
        m_hasLightsCapability = newLightsCapability;
        m_hasLightColorCapability = newLightColorCapability;
        m_hasRotateToMuteCapability = newRotateToMuteCapability;
        m_hasChatMixCapability = newChatMixCapability;
        m_hasVoicePromptsCapability = newVoicePromptsCapability;
        m_hasEqualizerPresetsCapability = newEqualizerPresetsCapability;
        m_hasInactiveTimeCapability = newInactivetimeCapability;
        m_hasBluetoothCallVolumeCapability = newBluetoothCallVolumeCapability;
        m_hasBluetoothWhenPoweredOnCapability = newBluetoothWhenPoweredOnCapability;
        m_hasMicMuteLedBrightnessCapability = newMicMuteLedBrightnessCapability;
        m_hasVolumeLimiterCapability = newVolumeLimiterCapability;
        m_hasNoiseFilterCapability = newNoiseFilterCapability;
        m_hasMicVolumeCapability = newMicVolumeCapability;
        m_hasAncButtonModesCapability = newAncButtonModesCapability;
        m_hasAncStartupModeCapability = newAncStartupModeCapability;
        m_hasAncCapability = newAncCapability;
        emit capabilitiesChanged();
    }

    if (newEqualizerPresetNames != m_equalizerPresetNames)
    {
        m_equalizerPresetNames = newEqualizerPresetNames;
        emit equalizerPresetNamesChanged();
    }

    if (newDeviceName != m_deviceName)
    {
        m_deviceName = newDeviceName;
        emit deviceNameChanged();
    }

    if (newDisplayName != m_displayName)
    {
        m_displayName = newDisplayName;
        emit displayNameChanged();
    }

    if (newAnyDeviceFound != m_anyDeviceFound)
    {
        m_anyDeviceFound = newAnyDeviceFound;
        emit anyDeviceFoundChanged();
    }

    if (!newAnyDeviceFound)
    {
        m_activeHeadsetSettingsKey = "";
        m_headsetVolumeWriteRequested = false;
        m_appliedSettings.clear();
        m_settingAttempts.clear();
        return;
    }

    if (newActiveHeadsetSettingsKey != m_activeHeadsetSettingsKey)
    {
        m_activeHeadsetSettingsKey = newActiveHeadsetSettingsKey;
        m_headsetVolumeWriteRequested = false;
        m_appliedSettings.clear();
        m_settingAttempts.clear();
    }
}

void HeadsetControlMonitor::updateEqualizerInfo()
{
    auto* headset = activeHeadset();
    const QString key = headset ? m_readDeviceKey(*headset) : QString{};
    // Keep validated presentation metadata across same-device rediscovery. A new
    // handle can still need initialization before writing, tracked separately.
    if (key != m_activeHeadsetSettingsKey || !m_hasEqualizerCapability)
        m_equalizerLayout = {};
    m_currentEqualizerLayoutReady = false;
    if (headset && m_hasEqualizerCapability) {
        // Metadata only, including immediately after a command on this same handle.
        if (const auto info = m_readEqualizerInfo(*headset)) {
            const HeadsetEqualizer::Layout layout{info->bands_count, double(info->bands_baseline),
                double(info->bands_step), double(info->bands_min), double(info->bands_max)};
            if (layout.valid()) {
                m_equalizerLayout = layout;
                m_currentEqualizerLayoutReady = true;
            }
        }
    }
}

int HeadsetControlMonitor::savedSidetone() const
{
    const int legacy = m_desiredSettings.value("sidetone", -1).toInt();
    if (m_sidetoneMode != headsetcontrol::SidetoneMode::OnOff)
        return legacy;
    const auto saved = m_desiredSettings.value("sidetoneSwitches").toMap().value(m_activeHeadsetSettingsKey);
    if (saved.isValid())
        return saved.toBool() ? 128 : 0;
    return legacy > 0 ? 128 : legacy; // Keep missing (-1) distinct from saved Off.
}

void HeadsetControlMonitor::rememberSidetone(int value, const QString& switchKey)
{
    if (switchKey.isEmpty()) {
        m_desiredSettings["sidetone"] = value;
    } else {
        auto switches = m_desiredSettings.value("sidetoneSwitches").toMap();
        switches[switchKey] = value > 0;
        m_desiredSettings["sidetoneSwitches"] = switches;
    }
}

void HeadsetControlMonitor::updateSidetoneFromDevice()
{
    auto* headset = activeHeadset();
    const int observed = headset ? m_cachedDevices.at(m_activeHeadsetIndex).sidetoneLevel : -1;
    if (m_sidetoneLevel != observed)
    {
        m_sidetoneLevel = observed;
        emit sidetoneLevelChanged();
    }
    const bool binary = m_sidetoneMode == headsetcontrol::SidetoneMode::OnOff;
    const int baseline = binary && observed > 0 ? 128 : observed;
    if (!headset || !m_hasSidetoneCapability || baseline < 0)
        return;

    const QString switchKey = binary ? m_activeHeadsetSettingsKey : QString{};
    if (sidetoneEditTargetsActiveDevice()) {
        // applyPendingSettings settles a matching baseline without a write.
        m_appliedSettings["sidetone"] = baseline;
        return;
    }

    // A different readable slider takes ownership of the shared preference.
    const bool replacesEdit = m_pendingSidetone && m_pendingSidetone->target.switchKey() == switchKey;
    if (replacesEdit || baseline != m_appliedSettings.value("sidetone", -1).toInt()) {
        if (replacesEdit)
            finishSidetoneEdit();
        rememberSidetone(baseline, switchKey);
        m_appliedSettings["sidetone"] = baseline;
        m_settingAttempts.remove("sidetone");
        emit sidetoneAdopted(baseline, sidetoneRevision(), switchKey);
    }
}

void HeadsetControlMonitor::updateHeadsetVolumeFromDevice()
{
    auto* headset = activeHeadset();
    const int observed = headset ? m_cachedDevices.at(m_activeHeadsetIndex).headsetVolumeLevel : -1;
    if (m_headsetVolumeLevel != observed)
    {
        m_headsetVolumeLevel = observed;
        emit headsetVolumeLevelChanged();
    }
    if (headset && HeadsetLevelPolicy::decide(headset->canRead(CAP_HEADSET_VOLUME), observed,
            m_appliedSettings.value("headsetVolume", -1).toInt(), m_desiredSettings.value("headsetVolume", -1).toInt(),
            m_headsetVolumeWriteRequested) == HeadsetLevelPolicy::Action::Adopt)
    {
        m_desiredSettings["headsetVolume"] = observed;
        m_appliedSettings["headsetVolume"] = observed;
        m_settingAttempts.remove("headsetVolume");
        m_headsetVolumeWriteRequested = false;
        emit headsetVolumeAdopted(observed, m_headsetVolumeRequestRevision);
    }
}

void HeadsetControlMonitor::setDesiredSettings(const QVariantMap& settings)
{
    for (auto it = settings.cbegin(); it != settings.cend(); ++it)
    {
        if (it.key() == "lightColor")
        {
            static const QRegularExpression colorPattern(QStringLiteral("\\A#[0-9a-fA-F]{6}\\z"));
            if (!colorPattern.match(it.value().toString()).hasMatch())
                continue;
        }
        if (it.key() == "lights" && !m_desiredSettings.value("lights", true).toBool() && it.value().toBool())
        {
            // Plain on has a device-defined color, so restore the saved color afterwards.
            m_appliedSettings.remove("lightColor");
            m_settingAttempts.remove("lightColor");
        }
        if (m_desiredSettings.value(it.key()) != it.value())
            m_settingAttempts.remove(it.key());
        m_desiredSettings[it.key()] = it.value();
        // Relinquishing a write-only preference invalidates its old acknowledgement.
        // A later explicit selection must write again, even if it matches that old value.
        if (it.value().toInt() < 0 && it.key() != "sidetone")
            m_appliedSettings.remove(it.key());
    }
    applyPendingSettings();
}

void HeadsetControlMonitor::applyPendingSettings()
{
    auto* headset = activeHeadset();
    if (!headset || !m_isMonitoring)
        return;
    const bool targetedEdit = sidetoneEditTargetsActiveDevice();
    const int sidetone = targetedEdit ? m_pendingSidetone->level : savedSidetone();
    QStringList errors;
    auto apply = [&](const QString& key, bool supported, auto writeValue) {
        if (!supported)
            return;
        const QVariant desired = key == "sidetone" ? QVariant(sidetone) : m_desiredSettings.value(key);
        if (!desired.isValid())
            return;
        if (m_appliedSettings.value(key) == desired) {
            // A matching reading or previous acknowledgement completes a no-op edit.
            if (key == "sidetone" && targetedEdit) {
                m_settingAttempts.remove(key);
                finishSidetoneEdit();
            }
            return;
        }
        if (m_settingAttempts.value(key) >= kMaxSettingAttempts)
        {
            errors.append(key + ": retry limit reached; refresh to retry");
            return;
        }
        ++m_settingAttempts[key];
        try
        {
            const auto result = writeValue(desired);
            if (result)
            {
                m_appliedSettings[key] = desired;
                m_settingAttempts.remove(key);
                if (key == "sidetone" && targetedEdit)
                    finishSidetoneEdit();
                emit settingApplied(key, desired);
                if (key == "headsetVolume")
                {
                    m_headsetVolumeWriteRequested = false;
                    emit headsetVolumeLevelChanged();
                    emit snapshotReady(snapshot());
                }
                if (key == "sidetone")
                {
                    emit sidetoneLevelChanged();
                    emit snapshotReady(snapshot());
                }
        }
            else
        {
                errors.append(key + ": " + QString::fromStdString(result.error().fullMessage()));
            }
        }
        catch (const std::exception& error)
        {
            errors.append(key + ": " + QString::fromUtf8(error.what()));
    }
    };
    apply("lights", m_hasLightsCapability, [&](const QVariant& v) { return headset->setLights(v.toBool()); });
    apply("lightColor", m_hasLightColorCapability && (!m_hasLightsCapability || m_desiredSettings.value("lights").toBool()),
          [&](const QVariant& v) {
              const auto rgb = v.toString().mid(1).toUInt(nullptr, 16);
              return headset->setLightColor(LightColorSettings{
                  .r = static_cast<uint8_t>((rgb >> 16) & 0xff),
                  .g = static_cast<uint8_t>((rgb >> 8) & 0xff),
                  .b = static_cast<uint8_t>(rgb & 0xff)});
          });
    apply("rotateToMute", m_hasRotateToMuteCapability,
          [&](const QVariant& v) { return headset->setRotateToMute(v.toBool()); });
    apply("voicePrompts", m_hasVoicePromptsCapability,
          [&](const QVariant& v) { return headset->setVoicePrompts(v.toBool()); });
    const bool applyHeadsetVolume = HeadsetLevelPolicy::decide(headset->canRead(CAP_HEADSET_VOLUME), -1,
        m_appliedSettings.value("headsetVolume", -1).toInt(), m_desiredSettings.value("headsetVolume", -1).toInt(),
        m_headsetVolumeWriteRequested) == HeadsetLevelPolicy::Action::Apply;
    apply("headsetVolume", m_hasHeadsetVolumeCapability && applyHeadsetVolume,
          [&](const QVariant& v) {
              const auto result = headset->setHeadsetVolume(static_cast<uint8_t>(qBound(0, v.toInt(), 128)));
              // An acknowledgement is not read-back on a write-only headset.
              if (result)
                  m_headsetVolumeLevel = headset->canRead(CAP_HEADSET_VOLUME) && result->volume <= 128
                      ? result->volume : -1;
              return result;
          });
    // Restoration on another write-only headset cannot complete the original edit.
    const bool applySidetone = sidetone >= 0 && sidetone <= 128
        && (targetedEdit || !m_canReadSidetone);
    apply("sidetone", m_hasSidetoneCapability && applySidetone,
          [&](const QVariant& v) {
              const auto result = headset->setSidetone(static_cast<uint8_t>(qBound(0, v.toInt(), 128)));
              if (result)
                  m_sidetoneLevel = m_canReadSidetone && result->current_level <= 128
                      ? result->current_level : -1;
              return result;
          });
    if (targetedEdit && m_canReadSidetone
        && m_settingAttempts.value("sidetone") >= kMaxSettingAttempts) {
        // Let the next valid reading replace the failed preference, even if the
        // headset still reports the value from before the edit.
        finishSidetoneEdit();
        m_settingAttempts.remove("sidetone");
        m_appliedSettings.remove("sidetone");
        errors.append("sidetone: retry limit reached");
    }
    const auto entry = m_desiredSettings.value("equalizers").toMap().value(m_activeHeadsetSettingsKey).toMap();
    const bool custom = entry.value("custom", false).toBool() && m_hasEqualizerCapability;
    const int preset = qBound(0, entry.value("preset", m_desiredSettings.value("equalizerPreset", 0)).toInt(),
                             qMax(0, int(m_equalizerPresetNames.size()) - 1));
    const bool canSetPreset = m_hasEqualizerPresetsCapability && !m_equalizerPresetNames.isEmpty()
        && (entry.contains("preset") || m_desiredSettings.contains("equalizerPreset"));
    auto stageEqualizer = [&](const QString& key, const QVariant& value) {
        if (m_desiredSettings.value(key) != value)
            m_settingAttempts.remove(key);
        m_desiredSettings[key] = value;
    };
    auto writePreset = [&](const QVariant&) {
        const auto result = headset->setEqualizerPreset(static_cast<uint8_t>(preset));
        if (result) {
            // A preset replaces the hardware curve. In particular, a metadata
            // bootstrap must not leave an earlier custom curve acknowledged.
            m_appliedSettings.remove("equalizer");
            emit equalizerApplied(false);
        }
        // PRO X 2 learns its layout during an EQ command. Read it on the same
        // Headset, before rediscovery can replace that instance.
        updateEqualizerInfo();
        emit snapshotReady(snapshot());
        return result;
    };
    const auto knownCurve = HeadsetEqualizer::clamp(entry.value("bands").toList(), m_equalizerLayout);
    const QVariant knownSelection = QVariantMap{{"custom", true}, {"bands", knownCurve}};
    if (custom && !m_currentEqualizerLayoutReady && m_appliedSettings.value("equalizer") != knownSelection) {
        // An acknowledged curve needs no new write merely to recover metadata.
        // Initialize this handle only when a pending curve must reach hardware.
        stageEqualizer("equalizerBootstrap", preset);
        apply("equalizerBootstrap", canSetPreset, writePreset);
    }
    const auto curve = HeadsetEqualizer::clamp(entry.value("bands").toList(), m_equalizerLayout);
    // One canonical selection makes presets and curves mutually exclusive, and
    // compares snapped curves before acknowledging or retrying hardware writes.
    stageEqualizer("equalizer", custom ? QVariantMap{{"custom", true}, {"bands", curve}}
                                      : QVariantMap{{"custom", false}, {"preset", preset}});
    const bool canWriteCurve = m_currentEqualizerLayoutReady && !curve.isEmpty();
    apply("equalizer", custom ? canWriteCurve : canSetPreset,
          [&](const QVariant&) -> headsetcontrol::Result<headsetcontrol::EqualizerResult> {
        if (!custom) {
            const auto result = writePreset({});
            if (!result)
                return result.error();
            return headsetcontrol::EqualizerResult{};
        }
        std::vector<float> bands;
        for (const auto& band : curve)
            bands.push_back(static_cast<float>(band.toDouble()));
        const auto result = headset->setEqualizer(EqualizerSettings(std::move(bands)));
        if (result)
            emit equalizerApplied(true);
        return result;
    });
    if (custom && !canWriteCurve && m_appliedSettings.value("equalizer") != m_desiredSettings.value("equalizer"))
        errors.append("equalizerCurve: current headset layout is unavailable or incompatible with the saved curve");
    apply("inactiveTime", m_hasInactiveTimeCapability && m_desiredSettings.value("inactiveTime", -1).toInt() >= 0,
          [&](const QVariant& v) { return headset->setInactiveTime(static_cast<uint8_t>(qBound(0, v.toInt(), 255))); });
    apply("micVolume", m_hasMicVolumeCapability && m_desiredSettings.value("micVolume", -1).toInt() >= 0,
          [&](const QVariant& v) { return headset->setMicVolume(static_cast<uint8_t>(qBound(0, v.toInt(), 128))); });
    apply("noiseFilter", m_hasNoiseFilterCapability && m_desiredSettings.value("noiseFilter", -1).toInt() >= 0,
          [&](const QVariant& v) { return headset->setNoiseFilter(static_cast<uint8_t>(qBound(0, v.toInt(), 2))); });
    apply("volumeLimiter", m_hasVolumeLimiterCapability && m_desiredSettings.value("volumeLimiter", -1).toInt() >= 0,
          [&](const QVariant& v) { return headset->setVolumeLimiter(qBound(0, v.toInt(), 1) != 0); });
    apply("micMuteLedBrightness", m_hasMicMuteLedBrightnessCapability && m_desiredSettings.value("micMuteLedBrightness", -1).toInt() >= 0,
          [&](const QVariant& v) { return headset->setMicMuteLedBrightness(static_cast<uint8_t>(qBound(0, v.toInt(), 3))); });
    apply("bluetoothWhenPoweredOn", m_hasBluetoothWhenPoweredOnCapability && m_desiredSettings.value("bluetoothWhenPoweredOn", -1).toInt() >= 0,
          [&](const QVariant& v) { return headset->setBluetoothWhenPoweredOn(qBound(0, v.toInt(), 1) != 0); });
    apply("bluetoothCallVolume", m_hasBluetoothCallVolumeCapability && m_desiredSettings.value("bluetoothCallVolume", -1).toInt() >= 0,
          [&](const QVariant& v) { return headset->setBluetoothCallVolume(static_cast<uint8_t>(qBound(0, v.toInt(), 100))); });
    apply("anc", m_hasAncCapability && m_desiredSettings.value("anc", -1).toInt() >= 0,
          [&](const QVariant& v) { return headset->setAnc(static_cast<uint8_t>(qBound(0, v.toInt(), 2))); });
    apply("ancStartupMode", m_hasAncStartupModeCapability && m_desiredSettings.value("ancStartupMode", -1).toInt() >= 0,
          [&](const QVariant& v) { return headset->setAncStartupMode(static_cast<uint8_t>(qBound(0, v.toInt(), 3))); });
    const int buttonModes = m_desiredSettings.value("ancButtonModes", -1).toInt();
    apply("ancButtonModes", m_hasAncButtonModesCapability && buttonModes >= 1 && buttonModes <= 7,
          [&](const QVariant& v) {
              const int modes = v.toInt();
              return headset->setAncButtonModes(AncButtonModes{
                  .off = (modes & 1) != 0, .anc = (modes & 2) != 0, .ambient = (modes & 4) != 0});
          });
    const QString error = errors.join("\n");
    if (!error.isEmpty())
        LOG_WARN("HeadsetControlManager", error);
    emit operationErrorChanged(error);
}

HeadsetControlState HeadsetControlMonitor::snapshot() const
{
    HeadsetControlState state;
    state.hasSidetoneCapability = hasSidetoneCapability();
    state.sidetoneMode = m_sidetoneMode;
    state.sidetoneGeneration = m_sidetoneGeneration;
    state.hasHeadsetVolumeCapability = hasHeadsetVolumeCapability();
    state.canReadHeadsetVolume = canReadHeadsetVolume();
    state.hasLightsCapability = hasLightsCapability();
    state.hasLightColorCapability = hasLightColorCapability();
    state.hasRotateToMuteCapability = hasRotateToMuteCapability();
    state.hasChatMixCapability = hasChatMixCapability();
    state.hasVoicePromptsCapability = hasVoicePromptsCapability();
    state.hasEqualizerPresetsCapability = hasEqualizerPresetsCapability();
    state.hasInactiveTimeCapability = hasInactiveTimeCapability();
    state.hasBluetoothCallVolumeCapability = hasBluetoothCallVolumeCapability();
    state.hasBluetoothWhenPoweredOnCapability = hasBluetoothWhenPoweredOnCapability();
    state.hasMicMuteLedBrightnessCapability = hasMicMuteLedBrightnessCapability();
    state.hasVolumeLimiterCapability = hasVolumeLimiterCapability();
    state.hasNoiseFilterCapability = hasNoiseFilterCapability();
    state.hasMicVolumeCapability = hasMicVolumeCapability();
    state.hasAncButtonModesCapability = hasAncButtonModesCapability();
    state.hasAncStartupModeCapability = hasAncStartupModeCapability();
    state.hasAncCapability = hasAncCapability();
    state.deviceName = deviceName();
    state.displayName = displayName();
    state.batteryStatus = batteryStatus();
    state.batteryLevel = batteryLevel();
    state.timeToFullMinutes = timeToFullMinutes();
    state.timeToEmptyMinutes = timeToEmptyMinutes();
    state.chatMix = chatMix();
    state.micMuted = micMuted();
    state.micAttached = micAttached();
    state.sidetoneLevel = sidetoneLevel();
    state.headsetVolumeLevel = headsetVolumeLevel();
    state.headsetVolumeRequestRevision = m_headsetVolumeRequestRevision;
    state.sidetoneRequestRevision = sidetoneRevision();
    state.activeDeviceKey = m_activeHeadsetSettingsKey;
    state.hasEqualizerCapability = m_hasEqualizerCapability;
    state.equalizerLayout = m_equalizerLayout;
    state.equalizerPresetCurves = m_equalizerPresetCurves;
    state.equalizerPresetNames = equalizerPresetNames();
    state.anyDeviceFound = anyDeviceFound();
    state.testModeEnabled = testModeEnabled();
    state.testProfile = testProfile();
    return state;
}

QString HeadsetControlMonitor::batteryStatusToString(battery_status status) const
{
    switch (status)
    {
    case BATTERY_AVAILABLE:
        return "BATTERY_AVAILABLE";
    case BATTERY_CHARGING:
        return "BATTERY_CHARGING";
    case BATTERY_UNAVAILABLE:
        return "BATTERY_UNAVAILABLE";
    case BATTERY_HIDERROR:
        return "BATTERY_HIDERROR";
    case BATTERY_TIMEOUT:
        return "BATTERY_TIMEOUT";
    default:
        return "BATTERY_UNAVAILABLE";
    }
}

QString HeadsetControlMonitor::batteryStatusFromError(const headsetcontrol::DeviceError &error) const
{
    switch (error.code)
    {
    case headsetcontrol::DeviceError::Code::Timeout:
        return "BATTERY_TIMEOUT";
    case headsetcontrol::DeviceError::Code::DeviceOffline:
        return "BATTERY_UNAVAILABLE";
    case headsetcontrol::DeviceError::Code::HIDError:
    case headsetcontrol::DeviceError::Code::USBError:
        return "BATTERY_HIDERROR";
    default:
        return "BATTERY_UNAVAILABLE";
    }
}

QStringList HeadsetControlMonitor::getCapabilityList(const headsetcontrol::Headset &headset) const
{
    QStringList capabilities;

    // Check all known capabilities
    for (int cap = 0; cap < NUM_CAPABILITIES; ++cap)
    {
        if (headset.supports(static_cast<enum capabilities>(cap)))
        {
            const char *capName = capability_to_enum_string(static_cast<enum capabilities>(cap));
            capabilities << QString::fromUtf8(capName);
        }
    }

    return capabilities;
}

void HeadsetControlMonitor::setFetchInterval(int intervalMs)
{
    m_fetchIntervalMs = qMax(kMinimumFetchIntervalMs, intervalMs);
    updateFetchTimerInterval(m_anyDeviceFound);

    LOG_INFO("HeadsetControlManager",
             QString("Fetch interval updated to %1ms").arg(m_fetchIntervalMs));
}

void HeadsetControlMonitor::updateFetchTimerInterval(bool deviceFound)
{
    const int effectiveInterval = deviceFound || m_testModeEnabled
                                      ? m_fetchIntervalMs
                                      : qMax(m_fetchIntervalMs, kDisconnectedFetchIntervalMs);

    if (m_fetchTimer->interval() != effectiveInterval)
    {
        m_fetchTimer->setInterval(effectiveInterval);
    }
}

void HeadsetControlMonitor::setTestModeEnabled(bool enabled)
{
    if (m_testModeEnabled == enabled)
    {
        return;
    }

    m_testModeEnabled = enabled;
    applyTestDeviceConfiguration();
    emit testModeEnabledChanged();
    emit snapshotReady(snapshot());

    if (m_isMonitoring)
    {
        fetchHeadsetInfoInternal(true);
    }
}

void HeadsetControlMonitor::setTestProfile(int profile)
{
    const int sanitizedProfile = profile == 10 ? 10 : qBound(1, profile, 8);
    if (m_testProfile == sanitizedProfile)
    {
        return;
    }

    m_testProfile = sanitizedProfile;
    applyTestDeviceConfiguration();
    emit testProfileChanged();
    emit snapshotReady(snapshot());

    if (m_testModeEnabled && m_isMonitoring)
    {
        fetchHeadsetInfoInternal(true);
    }
}

void HeadsetControlMonitor::applyTestDeviceConfiguration()
{
    headsetcontrol::enableTestDevice(m_testModeEnabled);
    if (m_testModeEnabled)
    {
        headsetcontrol::setTestProfile(m_testProfile);
    }
}

void HeadsetControlMonitor::clearDeviceState()
{
    m_hasEqualizerCapability = false;
    m_equalizerLayout = {};
    m_currentEqualizerLayoutReady = false;
    m_equalizerPresetCurves.clear();
    m_cachedDevices.clear();
    m_headsets.clear();
    m_hasSidetoneCapability = false;
    m_canReadSidetone = false;
    m_hasHeadsetVolumeCapability = false;
    m_canReadHeadsetVolume = false;
    m_hasLightsCapability = false;
    m_hasLightColorCapability = false;
    m_hasRotateToMuteCapability = false;
    m_hasChatMixCapability = false;
    m_hasVoicePromptsCapability = false;
    m_hasEqualizerPresetsCapability = false;
    m_hasInactiveTimeCapability = false;
    m_hasBluetoothCallVolumeCapability = false;
    m_hasBluetoothWhenPoweredOnCapability = false;
    m_hasMicMuteLedBrightnessCapability = false;
    m_hasVolumeLimiterCapability = false;
    m_hasNoiseFilterCapability = false;
    m_hasMicVolumeCapability = false;
    m_hasAncButtonModesCapability = false;
    m_hasAncStartupModeCapability = false;
    m_hasAncCapability = false;
    m_deviceName = "";
    m_displayName.clear();
    m_batteryStatus = "BATTERY_UNAVAILABLE";
    m_batteryLevel = -1;
    m_timeToFullMinutes = -1;
    m_timeToEmptyMinutes = -1;
    m_chatMix = -1;
    m_micMuted = -1;
    m_micAttached = -1;
    m_sidetoneLevel = -1;
    m_headsetVolumeLevel = -1;
    m_sidetoneMode = headsetcontrol::SidetoneMode::Unknown;
    ++m_sidetoneGeneration;
    m_activeHeadsetIndex = -1;
    m_headsetVolumeWriteRequested = false;
    m_activeHeadsetSettingsKey = "";
    if (!m_equalizerPresetNames.isEmpty())
    {
        m_equalizerPresetNames.clear();
        emit equalizerPresetNamesChanged();
    }
    bool wasDeviceFound = m_anyDeviceFound;
    m_anyDeviceFound = false;

    emit capabilitiesChanged();
    emit deviceNameChanged();
    emit displayNameChanged();
    emit batteryStatusChanged();
    emit batteryLevelChanged();
    emit timeToFullMinutesChanged();
    emit timeToEmptyMinutesChanged();
    emit chatMixChanged();
    emit micMutedChanged();
    emit micAttachedChanged();
    emit sidetoneLevelChanged();
    emit headsetVolumeLevelChanged();
    if (wasDeviceFound)
    {
        emit anyDeviceFoundChanged();
    }

    emit snapshotReady(snapshot());
    emit headsetDataUpdated(m_cachedDevices);
    m_appliedSettings.clear();
    m_settingAttempts.clear();
}
