#pragma once

#include <QObject>
#include <QQmlEngine>
#include <QVariantList>
#include <QVariantMap>

class UserSettings : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    Q_PROPERTY(QString lastError READ lastError NOTIFY lastErrorChanged)

    Q_PROPERTY(bool enableDeviceManager READ enableDeviceManager WRITE setEnableDeviceManager NOTIFY enableDeviceManagerChanged)
    Q_PROPERTY(bool enableApplicationMixer READ enableApplicationMixer WRITE setEnableApplicationMixer NOTIFY enableApplicationMixerChanged)
    Q_PROPERTY(bool rememberApplicationVolumes READ rememberApplicationVolumes WRITE setRememberApplicationVolumes NOTIFY rememberApplicationVolumesChanged)
    Q_PROPERTY(bool enableMediaSessionManager READ enableMediaSessionManager WRITE setEnableMediaSessionManager NOTIFY enableMediaSessionManagerChanged)
    Q_PROPERTY(int panelPosition READ panelPosition WRITE setPanelPosition NOTIFY panelPositionChanged)
    Q_PROPERTY(int taskbarOffset READ taskbarOffset WRITE setTaskbarOffset NOTIFY taskbarOffsetChanged)
    Q_PROPERTY(int xAxisMargin READ xAxisMargin WRITE setXAxisMargin NOTIFY xAxisMarginChanged)
    Q_PROPERTY(int yAxisMargin READ yAxisMargin WRITE setYAxisMargin NOTIFY yAxisMarginChanged)
    Q_PROPERTY(int languageIndex READ languageIndex WRITE setLanguageIndex NOTIFY languageIndexChanged)

    Q_PROPERTY(int chatMixValue READ chatMixValue WRITE setChatMixValue NOTIFY chatMixValueChanged)
    Q_PROPERTY(bool chatMixEnabled READ chatMixEnabled WRITE setChatMixEnabled NOTIFY chatMixEnabledChanged)
    Q_PROPERTY(bool activateChatmix READ activateChatmix WRITE setActivateChatmix NOTIFY activateChatmixChanged)
    Q_PROPERTY(bool showAudioLevel READ showAudioLevel WRITE setShowAudioLevel NOTIFY showAudioLevelChanged)
    Q_PROPERTY(int chatmixRestoreVolume READ chatmixRestoreVolume WRITE setChatmixRestoreVolume NOTIFY chatmixRestoreVolumeChanged)

    Q_PROPERTY(bool globalShortcutsEnabled READ globalShortcutsEnabled WRITE setGlobalShortcutsEnabled NOTIFY globalShortcutsEnabledChanged)
    Q_PROPERTY(int panelShortcutKey READ panelShortcutKey WRITE setPanelShortcutKey NOTIFY panelShortcutKeyChanged)
    Q_PROPERTY(int panelShortcutModifiers READ panelShortcutModifiers WRITE setPanelShortcutModifiers NOTIFY panelShortcutModifiersChanged)
    Q_PROPERTY(int chatMixShortcutKey READ chatMixShortcutKey WRITE setChatMixShortcutKey NOTIFY chatMixShortcutKeyChanged)
    Q_PROPERTY(int chatMixShortcutModifiers READ chatMixShortcutModifiers WRITE setChatMixShortcutModifiers NOTIFY chatMixShortcutModifiersChanged)
    Q_PROPERTY(bool chatMixShortcutNotification READ chatMixShortcutNotification WRITE setChatMixShortcutNotification NOTIFY chatMixShortcutNotificationChanged)
    Q_PROPERTY(int micMuteShortcutKey READ micMuteShortcutKey WRITE setMicMuteShortcutKey NOTIFY micMuteShortcutKeyChanged)
    Q_PROPERTY(int micMuteShortcutModifiers READ micMuteShortcutModifiers WRITE setMicMuteShortcutModifiers NOTIFY micMuteShortcutModifiersChanged)
    Q_PROPERTY(bool autoUpdateTranslations READ autoUpdateTranslations WRITE setAutoUpdateTranslations NOTIFY autoUpdateTranslationsChanged)
    Q_PROPERTY(bool firstRun READ firstRun WRITE setFirstRun NOTIFY firstRunChanged)
    Q_PROPERTY(int settingsStartupPage READ settingsStartupPage WRITE setSettingsStartupPage NOTIFY settingsStartupPageChanged)
    Q_PROPERTY(bool panelAnimationsEnabled READ panelAnimationsEnabled WRITE setPanelAnimationsEnabled NOTIFY panelAnimationsEnabledChanged)
    Q_PROPERTY(bool settingsAnimationsEnabled READ settingsAnimationsEnabled WRITE setSettingsAnimationsEnabled NOTIFY settingsAnimationsEnabledChanged)
    Q_PROPERTY(bool trayDoubleClickOpensSettings READ trayDoubleClickOpensSettings WRITE setTrayDoubleClickOpensSettings NOTIFY trayDoubleClickOpensSettingsChanged)

    Q_PROPERTY(int trayIconTheme READ trayIconTheme WRITE setTrayIconTheme NOTIFY trayIconThemeChanged)
    Q_PROPERTY(int iconStyle READ iconStyle WRITE setIconStyle NOTIFY iconStyleChanged)

    Q_PROPERTY(bool autoFetchForAppUpdates READ autoFetchForAppUpdates WRITE setAutoFetchForAppUpdates NOTIFY autoFetchForAppUpdatesChanged)
    Q_PROPERTY(bool headsetcontrolMonitoring READ headsetcontrolMonitoring WRITE setHeadsetcontrolMonitoring NOTIFY headsetcontrolMonitoringChanged)
    Q_PROPERTY(bool headsetcontrolLights READ headsetcontrolLights WRITE setHeadsetcontrolLights NOTIFY headsetcontrolLightsChanged)
    Q_PROPERTY(QString headsetcontrolLightColor READ headsetcontrolLightColor WRITE setHeadsetcontrolLightColor NOTIFY headsetcontrolLightColorChanged)
    Q_PROPERTY(bool headsetcontrolRotateToMute READ headsetcontrolRotateToMute WRITE setHeadsetcontrolRotateToMute NOTIFY headsetcontrolRotateToMuteChanged)
    Q_PROPERTY(bool headsetcontrolVoicePrompts READ headsetcontrolVoicePrompts WRITE setHeadsetcontrolVoicePrompts NOTIFY headsetcontrolVoicePromptsChanged)
    Q_PROPERTY(QVariantMap headsetcontrolEqualizers READ headsetcontrolEqualizers WRITE setHeadsetcontrolEqualizers NOTIFY headsetcontrolEqualizersChanged)
    Q_PROPERTY(QVariantMap headsetcontrolSidetoneSwitches READ headsetcontrolSidetoneSwitches WRITE setHeadsetcontrolSidetoneSwitches NOTIFY headsetcontrolSidetoneSwitchesChanged)
    Q_PROPERTY(int headsetcontrolEqualizerPreset READ headsetcontrolEqualizerPreset WRITE setHeadsetcontrolEqualizerPreset NOTIFY headsetcontrolEqualizerPresetChanged)
    Q_PROPERTY(int headsetcontrolInactiveTime READ headsetcontrolInactiveTime WRITE setHeadsetcontrolInactiveTime NOTIFY headsetcontrolInactiveTimeChanged)
    Q_PROPERTY(int headsetcontrolSidetone READ headsetcontrolSidetone WRITE setHeadsetcontrolSidetone NOTIFY headsetcontrolSidetoneChanged)
    Q_PROPERTY(int headsetcontrolHeadsetVolume READ headsetcontrolHeadsetVolume WRITE setHeadsetcontrolHeadsetVolume NOTIFY headsetcontrolHeadsetVolumeChanged)
    Q_PROPERTY(int headsetcontrolBluetoothCallVolume READ headsetcontrolBluetoothCallVolume WRITE setHeadsetcontrolBluetoothCallVolume NOTIFY headsetcontrolBluetoothCallVolumeChanged)
    Q_PROPERTY(int headsetcontrolBluetoothWhenPoweredOn READ headsetcontrolBluetoothWhenPoweredOn WRITE setHeadsetcontrolBluetoothWhenPoweredOn NOTIFY headsetcontrolBluetoothWhenPoweredOnChanged)
    Q_PROPERTY(int headsetcontrolMicMuteLedBrightness READ headsetcontrolMicMuteLedBrightness WRITE setHeadsetcontrolMicMuteLedBrightness NOTIFY headsetcontrolMicMuteLedBrightnessChanged)
    Q_PROPERTY(int headsetcontrolVolumeLimiter READ headsetcontrolVolumeLimiter WRITE setHeadsetcontrolVolumeLimiter NOTIFY headsetcontrolVolumeLimiterChanged)
    Q_PROPERTY(int headsetcontrolNoiseFilter READ headsetcontrolNoiseFilter WRITE setHeadsetcontrolNoiseFilter NOTIFY headsetcontrolNoiseFilterChanged)
    Q_PROPERTY(int headsetcontrolMicVolume READ headsetcontrolMicVolume WRITE setHeadsetcontrolMicVolume NOTIFY headsetcontrolMicVolumeChanged)
    Q_PROPERTY(int headsetcontrolAncButtonModes READ headsetcontrolAncButtonModes WRITE setHeadsetcontrolAncButtonModes NOTIFY headsetcontrolAncButtonModesChanged)
    Q_PROPERTY(int headsetcontrolAncStartupMode READ headsetcontrolAncStartupMode WRITE setHeadsetcontrolAncStartupMode NOTIFY headsetcontrolAncStartupModeChanged)
    Q_PROPERTY(int headsetcontrolAnc READ headsetcontrolAnc WRITE setHeadsetcontrolAnc NOTIFY headsetcontrolAncChanged)
    Q_PROPERTY(bool allowBrightnessControl READ allowBrightnessControl WRITE setAllowBrightnessControl NOTIFY allowBrightnessControlChanged)
    Q_PROPERTY(bool avoidApplicationsOverflow READ avoidApplicationsOverflow WRITE setAvoidApplicationsOverflow NOTIFY avoidApplicationsOverflowChanged)
    Q_PROPERTY(int ddcciQueueDelay READ ddcciQueueDelay WRITE setDdcciQueueDelay NOTIFY ddcciQueueDelayChanged)

    Q_PROPERTY(bool enablePowerMenu READ enablePowerMenu WRITE setEnablePowerMenu NOTIFY enablePowerMenuChanged)
    Q_PROPERTY(bool showPowerDialogConfirmation READ showPowerDialogConfirmation WRITE setShowPowerDialogConfirmation NOTIFY showPowerDialogConfirmationChanged)
    Q_PROPERTY(int powerDialogTimeout READ powerDialogTimeout WRITE setPowerDialogTimeout NOTIFY powerDialogTimeoutChanged)

    Q_PROPERTY(int ddcciBrightness READ ddcciBrightness WRITE setDdcciBrightness NOTIFY ddcciBrightnessChanged)
    Q_PROPERTY(bool displayBatteryFooter READ displayBatteryFooter WRITE setDisplayBatteryFooter NOTIFY displayBatteryFooterChanged)
    Q_PROPERTY(int panelStyle READ panelStyle WRITE setPanelStyle NOTIFY panelStyleChanged)
    Q_PROPERTY(int headsetcontrolFetchRate READ headsetcontrolFetchRate WRITE setHeadsetcontrolFetchRate NOTIFY headsetcontrolFetchRateChanged)
    Q_PROPERTY(bool enableNotifications READ enableNotifications WRITE setEnableNotifications NOTIFY enableNotificationsChanged)
    Q_PROPERTY(int headsetcontrolLowBatteryThreshold READ headsetcontrolLowBatteryThreshold WRITE setHeadsetcontrolLowBatteryThreshold NOTIFY headsetcontrolLowBatteryThresholdChanged)

    Q_PROPERTY(bool enableMediaOverlay READ enableMediaOverlay WRITE setEnableMediaOverlay NOTIFY enableMediaOverlayChanged)
    Q_PROPERTY(int mediaOverlayPosition READ mediaOverlayPosition WRITE setMediaOverlayPosition NOTIFY mediaOverlayPositionChanged)
    Q_PROPERTY(int mediaOverlaySize READ mediaOverlaySize WRITE setMediaOverlaySize NOTIFY mediaOverlaySizeChanged)

    Q_PROPERTY(int sliderWheelSensivity READ sliderWheelSensivity WRITE setSliderWheelSensivity NOTIFY sliderWheelSensivityChanged)

public:
    static UserSettings* create(QQmlEngine *qmlEngine, QJSEngine *jsEngine);
    QString lastError() const { return m_lastError; }
    static UserSettings* instance();

    static constexpr int kMaxHeadsetcontrolInactiveTime = 255; // HeadsetControl uses uint8_t minutes.

    // Getters
    bool enableDeviceManager() const { return m_enableDeviceManager; }
    bool enableApplicationMixer() const { return m_enableApplicationMixer; }
    bool rememberApplicationVolumes() const { return m_rememberApplicationVolumes; }
    bool enableMediaSessionManager() const { return m_enableMediaSessionManager; }
    int panelPosition() const { return m_panelPosition; }
    int taskbarOffset() const { return m_taskbarOffset; }
    int xAxisMargin() const { return m_xAxisMargin; }
    int yAxisMargin() const { return m_yAxisMargin; }
    int languageIndex() const { return m_languageIndex; }

    int chatMixValue() const { return m_chatMixValue; }
    bool chatMixEnabled() const { return m_chatMixEnabled; }
    bool activateChatmix() const { return m_activateChatmix; }
    bool showAudioLevel() const { return m_showAudioLevel; }
    int chatmixRestoreVolume() const { return m_chatmixRestoreVolume; }

    bool globalShortcutsEnabled() const { return m_globalShortcutsEnabled; }
    int panelShortcutKey() const { return m_panelShortcutKey; }
    int panelShortcutModifiers() const { return m_panelShortcutModifiers; }
    int chatMixShortcutKey() const { return m_chatMixShortcutKey; }
    int chatMixShortcutModifiers() const { return m_chatMixShortcutModifiers; }
    bool chatMixShortcutNotification() const { return m_chatMixShortcutNotification; }
    int micMuteShortcutKey() const { return m_micMuteShortcutKey; }
    int micMuteShortcutModifiers() const { return m_micMuteShortcutModifiers; }
    bool autoUpdateTranslations() const { return m_autoUpdateTranslations; }
    bool firstRun() const { return m_firstRun; }
    int settingsStartupPage() const { return m_settingsStartupPage; }
    bool panelAnimationsEnabled() const { return m_panelAnimationsEnabled; }
    bool settingsAnimationsEnabled() const { return m_settingsAnimationsEnabled; }
    bool trayDoubleClickOpensSettings() const { return m_trayDoubleClickOpensSettings; }

    int trayIconTheme() const { return m_trayIconTheme; }
    int iconStyle() const { return m_iconStyle; }

    bool autoFetchForAppUpdates() const { return m_autoFetchForAppUpdates; }
    bool headsetcontrolMonitoring() const { return m_headsetcontrolMonitoring; }
    bool headsetcontrolLights() const { return m_headsetcontrolLights; }
    QString headsetcontrolLightColor() const { return m_headsetcontrolLightColor; }
    bool headsetcontrolRotateToMute() const { return m_headsetcontrolRotateToMute; }
    bool headsetcontrolVoicePrompts() const { return m_headsetcontrolVoicePrompts; }
    QVariantMap headsetcontrolEqualizers() const { return m_headsetcontrolEqualizers; }
    QVariantMap headsetcontrolSidetoneSwitches() const { return m_headsetcontrolSidetoneSwitches; }
    int headsetcontrolEqualizerPreset() const { return m_headsetcontrolEqualizerPreset; }
    int headsetcontrolInactiveTime() const { return m_headsetcontrolInactiveTime; }
    int headsetcontrolSidetone() const { return m_headsetcontrolSidetone; }
    int headsetcontrolHeadsetVolume() const { return m_headsetcontrolHeadsetVolume; }
    int headsetcontrolBluetoothCallVolume() const { return m_headsetcontrolBluetoothCallVolume; }
    int headsetcontrolBluetoothWhenPoweredOn() const { return m_headsetcontrolBluetoothWhenPoweredOn; }
    int headsetcontrolMicMuteLedBrightness() const { return m_headsetcontrolMicMuteLedBrightness; }
    int headsetcontrolVolumeLimiter() const { return m_headsetcontrolVolumeLimiter; }
    int headsetcontrolNoiseFilter() const { return m_headsetcontrolNoiseFilter; }
    int headsetcontrolMicVolume() const { return m_headsetcontrolMicVolume; }
    int headsetcontrolAncButtonModes() const { return m_headsetcontrolAncButtonModes; }
    int headsetcontrolAncStartupMode() const { return m_headsetcontrolAncStartupMode; }
    int headsetcontrolAnc() const { return m_headsetcontrolAnc; }
    bool allowBrightnessControl() const { return m_allowBrightnessControl; }
    bool avoidApplicationsOverflow() const { return m_avoidApplicationsOverflow; }
    int ddcciQueueDelay() const { return m_ddcciQueueDelay; }

    bool enablePowerMenu() const { return m_enablePowerMenu; }
    bool showPowerDialogConfirmation() const { return m_showPowerDialogConfirmation; }
    int powerDialogTimeout() const { return m_powerDialogTimeout; }

    int ddcciBrightness() const { return m_ddcciBrightness; }
    bool displayBatteryFooter() const { return m_displayBatteryFooter; }
    int panelStyle() const { return m_panelStyle; }
    int headsetcontrolFetchRate() const { return m_headsetcontrolFetchRate; }
    bool enableNotifications() const { return m_enableNotifications; }
    int headsetcontrolLowBatteryThreshold() const { return m_headsetcontrolLowBatteryThreshold; }

    bool enableMediaOverlay() const { return m_enableMediaOverlay; }
    int mediaOverlayPosition() const { return m_mediaOverlayPosition; }
    int mediaOverlaySize() const { return m_mediaOverlaySize; }

    int sliderWheelSensivity() const { return m_sliderWheelSensivity; }

    // Setters
    void setEnableDeviceManager(bool value);
    void setEnableApplicationMixer(bool value);
    void setRememberApplicationVolumes(bool value);
    void setEnableMediaSessionManager(bool value);
    void setPanelPosition(int value);
    void setTaskbarOffset(int value);
    void setXAxisMargin(int value);
    void setYAxisMargin(int value);
    void setLanguageIndex(int value);

    void setChatMixValue(int value);
    void setChatMixEnabled(bool value);
    void setActivateChatmix(bool value);
    void setShowAudioLevel(bool value);
    void setChatmixRestoreVolume(int value);

    void setGlobalShortcutsEnabled(bool value);
    void setPanelShortcutKey(int value);
    void setPanelShortcutModifiers(int value);
    void setChatMixShortcutKey(int value);
    void setChatMixShortcutModifiers(int value);
    void setChatMixShortcutNotification(bool value);
    void setMicMuteShortcutKey(int value);
    void setMicMuteShortcutModifiers(int value);
    void setAutoUpdateTranslations(bool value);
    void setFirstRun(bool value);
    void setSettingsStartupPage(int value);
    void setPanelAnimationsEnabled(bool value);
    void setSettingsAnimationsEnabled(bool value);
    void setTrayDoubleClickOpensSettings(bool value);

    void setTrayIconTheme(int value);
    void setIconStyle(int value);

    void setAutoFetchForAppUpdates(bool value);
    void setHeadsetcontrolMonitoring(bool value);
    void setHeadsetcontrolLights(bool value);
    void setHeadsetcontrolLightColor(const QString& value);
    void setHeadsetcontrolRotateToMute(bool value);
    void setHeadsetcontrolVoicePrompts(bool value);
    void setHeadsetcontrolEqualizers(const QVariantMap& value);
    void setHeadsetcontrolSidetoneSwitches(const QVariantMap& value);
    void setHeadsetcontrolEqualizerPreset(int value);
    void setHeadsetcontrolInactiveTime(int value);
    void setHeadsetcontrolSidetone(int value);
    void setHeadsetcontrolHeadsetVolume(int value);
    void setHeadsetcontrolBluetoothCallVolume(int value);
    void setHeadsetcontrolBluetoothWhenPoweredOn(int value);
    void setHeadsetcontrolMicMuteLedBrightness(int value);
    void setHeadsetcontrolVolumeLimiter(int value);
    void setHeadsetcontrolNoiseFilter(int value);
    void setHeadsetcontrolMicVolume(int value);
    void setHeadsetcontrolAncButtonModes(int value);
    void setHeadsetcontrolAncStartupMode(int value);
    void setHeadsetcontrolAnc(int value);
    void setAllowBrightnessControl(bool value);
    void setAvoidApplicationsOverflow(bool value);
    void setDdcciQueueDelay(int value);

    void setEnablePowerMenu(bool value);
    void setShowPowerDialogConfirmation(bool value);
    void setPowerDialogTimeout(int value);

    void setDdcciBrightness(int value);
    void setDisplayBatteryFooter(bool value);
    void setPanelStyle(int value);
    void setHeadsetcontrolFetchRate(int value);
    void setEnableNotifications(bool value);
    void setHeadsetcontrolLowBatteryThreshold(int value);

    void setEnableMediaOverlay(bool value);
    void setMediaOverlayPosition(int value);
    void setMediaOverlaySize(int value);

    void setSliderWheelSensivity(int value);

signals:
    void lastErrorChanged();
    void saveFailed(const QString& error);
    void enableDeviceManagerChanged();
    void enableApplicationMixerChanged();
    void rememberApplicationVolumesChanged();
    void enableMediaSessionManagerChanged();
    void panelPositionChanged();
    void taskbarOffsetChanged();
    void xAxisMarginChanged();
    void yAxisMarginChanged();
    void languageIndexChanged();

    void chatMixValueChanged();
    void chatMixEnabledChanged();
    void activateChatmixChanged();
    void showAudioLevelChanged();
    void chatmixRestoreVolumeChanged();

    void globalShortcutsEnabledChanged();
    void panelShortcutKeyChanged();
    void panelShortcutModifiersChanged();
    void chatMixShortcutKeyChanged();
    void chatMixShortcutModifiersChanged();
    void chatMixShortcutNotificationChanged();
    void micMuteShortcutKeyChanged();
    void micMuteShortcutModifiersChanged();
    void autoUpdateTranslationsChanged();
    void firstRunChanged();
    void settingsStartupPageChanged();
    void panelAnimationsEnabledChanged();
    void settingsAnimationsEnabledChanged();
    void trayDoubleClickOpensSettingsChanged();

    void trayIconThemeChanged();
    void iconStyleChanged();

    void autoFetchForAppUpdatesChanged();
    void headsetcontrolMonitoringChanged();
    void headsetcontrolLightsChanged();
    void headsetcontrolLightColorChanged();
    void headsetcontrolRotateToMuteChanged();
    void headsetcontrolVoicePromptsChanged();
    void headsetcontrolEqualizersChanged();
    void headsetcontrolSidetoneSwitchesChanged();
    void headsetcontrolEqualizerPresetChanged();
    void headsetcontrolInactiveTimeChanged();
    void headsetcontrolSidetoneChanged();
    void headsetcontrolHeadsetVolumeChanged();
    void headsetcontrolBluetoothCallVolumeChanged();
    void headsetcontrolBluetoothWhenPoweredOnChanged();
    void headsetcontrolMicMuteLedBrightnessChanged();
    void headsetcontrolVolumeLimiterChanged();
    void headsetcontrolNoiseFilterChanged();
    void headsetcontrolMicVolumeChanged();
    void headsetcontrolAncButtonModesChanged();
    void headsetcontrolAncStartupModeChanged();
    void headsetcontrolAncChanged();
    void allowBrightnessControlChanged();
    void avoidApplicationsOverflowChanged();
    void ddcciQueueDelayChanged();

    void enablePowerMenuChanged();
    void showPowerDialogConfirmationChanged();
    void powerDialogTimeoutChanged();

    void ddcciBrightnessChanged();
    void displayBatteryFooterChanged();
    void panelStyleChanged();
    void headsetcontrolFetchRateChanged();
    void enableNotificationsChanged();
    void headsetcontrolLowBatteryThresholdChanged();

    void enableMediaOverlayChanged();
    void mediaOverlayPositionChanged();
    void mediaOverlaySizeChanged();

    void sliderWheelSensivityChanged();

private:
    explicit UserSettings(QObject *parent = nullptr);
    static UserSettings* m_instance;
    QString m_lastError;

    void initProperties();
    void reportSaveFailure(const QString& key);
    bool saveValue(const QString& key, const QVariant& value);

    bool m_enableDeviceManager;
    bool m_enableApplicationMixer;
    bool m_rememberApplicationVolumes;
    bool m_enableMediaSessionManager;
    int m_panelPosition;
    int m_taskbarOffset;
    int m_xAxisMargin;
    int m_yAxisMargin;
    int m_languageIndex;

    int m_chatMixValue;
    bool m_chatMixEnabled;
    bool m_activateChatmix;
    bool m_showAudioLevel;
    int m_chatmixRestoreVolume;

    bool m_globalShortcutsEnabled;
    int m_panelShortcutKey;
    int m_panelShortcutModifiers;
    int m_chatMixShortcutKey;
    int m_chatMixShortcutModifiers;
    bool m_chatMixShortcutNotification;
    int m_micMuteShortcutKey;
    int m_micMuteShortcutModifiers;
    bool m_autoUpdateTranslations;
    bool m_firstRun;
    int m_settingsStartupPage;
    bool m_panelAnimationsEnabled;
    bool m_settingsAnimationsEnabled;
    bool m_trayDoubleClickOpensSettings;

    int m_trayIconTheme;
    int m_iconStyle;

    bool m_autoFetchForAppUpdates;
    bool m_headsetcontrolMonitoring;
    bool m_headsetcontrolLights;
    QString m_headsetcontrolLightColor;
    bool m_headsetcontrolRotateToMute;
    bool m_headsetcontrolVoicePrompts;
    QVariantMap m_headsetcontrolEqualizers; // VID:PID:driver name -> custom, preset, bands
    QVariantMap m_headsetcontrolSidetoneSwitches; // VID:PID:driver name -> sidetone enabled
    int m_headsetcontrolEqualizerPreset;
    int m_headsetcontrolInactiveTime;
    int m_headsetcontrolSidetone;
    int m_headsetcontrolHeadsetVolume; // -1: not set; otherwise hardware volume 0–128
    int m_headsetcontrolBluetoothCallVolume; // -1: not set; only explicit user choices are written
    int m_headsetcontrolBluetoothWhenPoweredOn; // -1: not set; only explicit user choices are written
    int m_headsetcontrolMicMuteLedBrightness; // -1: not set; only explicit user choices are written
    int m_headsetcontrolVolumeLimiter; // -1: not set; only explicit user choices are written
    int m_headsetcontrolNoiseFilter; // -1: not set; only explicit user choices are written
    int m_headsetcontrolMicVolume; // -1: not set; only explicit user choices are written
    int m_headsetcontrolAncButtonModes; // -1: not set; bits 1/2/4: off/ANC/ambient, nonempty
    int m_headsetcontrolAncStartupMode; // -1: not set; 0–3: explicit mode
    int m_headsetcontrolAnc; // -1: not set; 0–2: explicit mode
    bool m_allowBrightnessControl;
    bool m_avoidApplicationsOverflow;
    int m_ddcciQueueDelay;

    bool m_enablePowerMenu;
    bool m_showPowerDialogConfirmation;
    int m_powerDialogTimeout;

    int m_ddcciBrightness;
    bool m_displayBatteryFooter;
    int m_panelStyle;
    int m_headsetcontrolFetchRate;
    bool m_enableNotifications;
    int m_headsetcontrolLowBatteryThreshold;

    bool m_enableMediaOverlay;
    int m_mediaOverlayPosition;
    int m_mediaOverlaySize;

    int m_sliderWheelSensivity;
};
