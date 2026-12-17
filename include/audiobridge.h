#pragma once

#include <QObject>
#include <QQmlEngine>
#include <QtQml/qqmlregistration.h>
#include <QStandardPaths>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QSet>
#include <QTimer>
#include "audiomanager.h"
#include "audiomodels.h"
#include "windowfocusmanager.h"
#include "backgroundmutetracker.h"

class AudioBridge : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    Q_PROPERTY(int outputVolume READ outputVolume NOTIFY outputVolumeChanged)
    Q_PROPERTY(int inputVolume READ inputVolume NOTIFY inputVolumeChanged)
    Q_PROPERTY(bool outputMuted READ outputMuted NOTIFY outputMutedChanged)
    Q_PROPERTY(bool inputMuted READ inputMuted NOTIFY inputMutedChanged)
    Q_PROPERTY(QString lastError READ lastError NOTIFY lastErrorChanged)
    Q_PROPERTY(bool isReady READ isReady NOTIFY isReadyChanged)
    Q_PROPERTY(ApplicationModel* applications READ applications CONSTANT)
    Q_PROPERTY(GroupedApplicationModel* groupedApplications READ groupedApplications CONSTANT)
    Q_PROPERTY(QVariantMap executablePaths READ executablePaths NOTIFY executablePathsChanged)
    Q_PROPERTY(FilteredDeviceModel* outputDevices READ outputDevices CONSTANT)
    Q_PROPERTY(FilteredDeviceModel* inputDevices READ inputDevices CONSTANT)
    Q_PROPERTY(QVariantList commAppsList READ commAppsList NOTIFY commAppsListChanged)

    Q_PROPERTY(int outputAudioLevel READ outputAudioLevel NOTIFY outputAudioLevelChanged)
    Q_PROPERTY(int inputAudioLevel READ inputAudioLevel NOTIFY inputAudioLevelChanged)
    Q_PROPERTY(QVariantMap applicationAudioLevels READ applicationAudioLevels NOTIFY applicationAudioLevelsChanged)

    Q_PROPERTY(QString outputDeviceDisplayName READ outputDeviceDisplayName NOTIFY outputDeviceDisplayNameChanged)
    Q_PROPERTY(QString inputDeviceDisplayName READ inputDeviceDisplayName NOTIFY inputDeviceDisplayNameChanged)

private:
    explicit AudioBridge(QObject* parent = nullptr);

public:
    ~AudioBridge();
    static AudioBridge* instance();
    static AudioBridge* create(QQmlEngine *qmlEngine, QJSEngine *jsEngine);

    QString lastError() const { return m_lastError; }

    // Properties
    int outputVolume() const { return m_outputVolume; }
    int inputVolume() const { return m_inputVolume; }
    bool outputMuted() const { return m_outputMuted; }
    bool inputMuted() const { return m_inputMuted; }
    bool isReady() const { return m_isReady; }
    ApplicationModel* applications() { return m_applicationModel; }
    GroupedApplicationModel* groupedApplications() { return m_groupedApplicationModel; }
    FilteredDeviceModel* outputDevices() { return m_outputDeviceModel; }
    FilteredDeviceModel* inputDevices() { return m_inputDeviceModel; }
    QVariantList commAppsList() const;

    // Invokable methods - Volume Control
    Q_INVOKABLE void setOutputVolume(int volume);
    Q_INVOKABLE void setInputVolume(int volume);
    Q_INVOKABLE void setOutputMute(bool mute);
    Q_INVOKABLE void setInputMute(bool mute);
    Q_INVOKABLE void setApplicationVolume(const QString& appId, int volume);
    Q_INVOKABLE void setApplicationMute(const QString& appId, bool mute);

    // Invokable methods - Device Management
    Q_INVOKABLE void setDefaultDevice(const QString& deviceId, bool isInput, bool forCommunications = false);
    Q_INVOKABLE void setOutputDevice(int deviceIndex);
    Q_INVOKABLE void setInputDevice(int deviceIndex);
    Q_INVOKABLE void setOutputDeviceById(const QString& deviceId);
    Q_INVOKABLE void setInputDeviceById(const QString& deviceId);

    // Grouped application methods. Groups are addressed by application identity
    // (executableId); executableName is the basename used by legacy rules.
    Q_INVOKABLE ExecutableSessionModel* getSessionsForExecutable(const QString& executableId);
    Q_INVOKABLE void setExecutableVolume(const QString& executableId, int volume);
    Q_INVOKABLE void setExecutableMute(const QString& executableId, bool muted);
    // Resolves an identity rule first, then a legacy basename rule. A single
    // legacy basename argument looks up that legacy rule.
    Q_INVOKABLE int rememberedApplicationVolume(const QString& executableId, const QString& executableName = {}) const;
    Q_INVOKABLE bool clearRememberedApplicationVolumes();

    // ChatMix methods
    Q_INVOKABLE void applyChatMixToApplications(int value);
    Q_INVOKABLE void restoreOriginalVolumes();
    Q_INVOKABLE bool isCommApp(const QString& name) const;
    Q_INVOKABLE bool addCommApp(const QString& name);
    Q_INVOKABLE bool removeCommApp(const QString& name);

    int outputAudioLevel() const { return m_outputAudioLevel; }
    int inputAudioLevel() const { return m_inputAudioLevel; }

    Q_INVOKABLE void startAudioLevelMonitoring();
    Q_INVOKABLE void stopAudioLevelMonitoring();

    // Lifecycle methods
    Q_INVOKABLE void initialize();
    Q_INVOKABLE void cleanup();

    Q_INVOKABLE QString getDisplayNameForApplication(const QString& appName, int streamIndex) const;
    Q_INVOKABLE bool setCustomApplicationName(const QString& originalName, int streamIndex, const QString& customName);
    Q_INVOKABLE QString getCustomApplicationName(const QString& originalName, int streamIndex) const;

    Q_INVOKABLE QString getCustomExecutableName(const QString& executableId, const QString& executableName) const;
    Q_INVOKABLE bool setCustomExecutableName(const QString& executableId, const QString& executableName,
                                             const QString& customName);

    QVariantMap applicationAudioLevels() const { return m_applicationAudioLevels; }
    Q_INVOKABLE int getApplicationAudioLevel(const QString& appId) const;
    Q_INVOKABLE void startApplicationAudioLevelMonitoring();
    Q_INVOKABLE void stopApplicationAudioLevelMonitoring();

    Q_INVOKABLE bool isApplicationLocked(const QString& originalName, int streamIndex) const;
    Q_INVOKABLE bool setApplicationLocked(const QString& originalName, int streamIndex, bool locked);

    QString outputDeviceDisplayName() const { return m_outputDeviceDisplayName; }
    QString inputDeviceDisplayName() const { return m_inputDeviceDisplayName; }

    Q_INVOKABLE bool setCustomDeviceName(const QString& originalName, const QString& customName);
    Q_INVOKABLE QString getCustomDeviceName(const QString& originalName) const;
    Q_INVOKABLE QString getDisplayNameForDevice(const QString& deviceName) const;

    Q_INVOKABLE void refreshDeviceDisplayNames();

    Q_INVOKABLE bool setCustomDeviceIcon(const QString& originalName, const QString& iconName);
    Q_INVOKABLE QString getCustomDeviceIcon(const QString& originalName) const;
    Q_INVOKABLE QString getDisplayIconForDevice(const QString& deviceName, bool isInput) const;

    // Background mute needs an executable path to detect focus.
    Q_INVOKABLE bool canMuteInBackground(const QString& executableId) const;
    Q_INVOKABLE bool isApplicationMutedInBackground(const QString& executableId, const QString& executableName) const;
    Q_INVOKABLE bool setApplicationMutedInBackground(const QString& executableId, const QString& executableName,
                                                     bool muted);

    Q_INVOKABLE int getExecutableVolume(const QString& executableId) const;
    // Live paths can change even when the group identities and indexes stay the same.
    QVariantMap executablePaths() const { return m_executablePaths; }

signals:
    void executablePathsChanged();
    void lastErrorChanged();
    void saveFailed(const QString& message);
    void outputVolumeChanged();
    void inputVolumeChanged();
    void outputMutedChanged();
    void inputMutedChanged();
    void isReadyChanged();
    void deviceAdded(const QString& deviceId, const QString& deviceName);
    void deviceRemoved(const QString& deviceId);
    void defaultDeviceChanged(const QString& deviceId, bool isInput);
    void commAppsListChanged();
    void outputAudioLevelChanged();
    void inputAudioLevelChanged();
    void applicationAudioLevelsChanged();
    void applicationLockChanged(const QString& originalName, int streamIndex, bool isLocked);
    void outputDeviceDisplayNameChanged();
    void inputDeviceDisplayNameChanged();
    void deviceRenameUpdated();
    void deviceIconUpdated();
    void outputDeviceCountChanged();
    void inputDeviceCountChanged();

private slots:
    void onAppVolumeHotkeyPressed(const QString &executableName, bool volumeUp, int volumeStepSize);
    void onOutputVolumeChanged(int volume);
    void onInputVolumeChanged(int volume);
    void onOutputMuteChanged(bool muted);
    void onInputMuteChanged(bool muted);
    void onApplicationsChanged(const QList<AudioApplication>& applications);
    void onApplicationVolumeChanged(const QString& appId, int volume, bool policyGenerated);
    void onApplicationMuteChanged(const QString& appId, bool muted);
    void onApplicationBackgroundMuteFinished(const QString& appId, quint64 requestId, bool succeeded, bool owned);
    void onDevicesChanged(const QList<AudioDevice>& devices);
    void onDeviceAdded(const AudioDevice& device);
    void onDeviceRemoved(const QString& deviceId);
    void onDefaultDeviceChanged(const QString& deviceId, bool isInput);
    void onInitializationComplete();
    void onOutputAudioLevelChanged(int level);
    void onInputAudioLevelChanged(int level);
    void onApplicationAudioLevelChanged(const QString& appId, int level);
    void onApplicationFocusChanged(const QString& executableId, bool hasFocus);

private:
    QString m_lastError;
    bool savePolicyFile(const QString& path, const QJsonDocument& document);
    bool reportPolicySaveResult(bool saved);
    void applyBackgroundMute(const QString& executableId, bool hasFocus);
    void syncBackgroundMute(const QString& appId, bool muted, bool reportedMuted);
    void reconcileBackgroundMute(const QString& appId);
    QString executableNameForId(const QString& executableId) const;

    int m_outputVolume;
    int m_inputVolume;
    bool m_outputMuted;
    bool m_inputMuted;
    bool m_isReady;
    ApplicationModel* m_applicationModel;
    GroupedApplicationModel* m_groupedApplicationModel;
    QVariantMap m_executablePaths;
    FilteredDeviceModel* m_outputDeviceModel;
    FilteredDeviceModel* m_inputDeviceModel;

    // ChatMix - no stored values, read from UserSettings
    struct CommApp {
        QString name;
        QString icon;
    };
    QList<CommApp> m_commApps;

    // Session models cache for executables
    QMap<QString, ExecutableSessionModel*> m_sessionModels;

    // Helper methods to read from UserSettings
    void applyChatMixIfEnabled();
    QString getCommAppsFilePath() const;
    void loadCommAppsFromFile();
    bool saveCommAppsToFile(const QList<CommApp>& entries);
    void updateGroupedApplications();

    void queueVolumeRestoration();
    void setApplicationVolumeFromPolicy(const QString& appId, int volume);
    QString getApplicationVolumesFilePath() const;
    void loadRememberedApplicationVolumes();
    bool saveRememberedApplicationVolumes(const QMap<QString, int>& entries);
    void scheduleRememberedApplicationVolumesSave();
    void flushRememberedApplicationVolumes();
    void rememberApplicationVolume(const QString& executableId, int volume);
    void rememberCurrentApplicationVolumes(bool onlyMissing = false);
    void applyRememberedApplicationVolumes(const QList<AudioApplication>& applications,
                                           const QSet<QString>& previousSessionIds);

    QMap<QString, int> m_rememberedApplicationVolumes;
    QTimer m_rememberedApplicationVolumesSaveTimer;
    bool m_rememberedApplicationVolumesDirty = false;
    bool m_chatMixApplied = false;

    int m_outputAudioLevel = 0;
    int m_inputAudioLevel = 0;

    void updateGroupForApplication(const QString& appId);

    struct AppRename {
        QString originalName;
        QString customName;
        int streamIndex;
    };

    // originalName is an application identity or a legacy basename. An identity
    // rule with an empty customName restores the original name for that
    // installation while a legacy basename rule still applies to others.
    struct ExecutableRename {
        QString originalName;
        QString customName;
    };

    struct AppLock {
        QString originalName;
        int streamIndex;
        bool isLocked;
    };

    QList<AppLock> m_appLocks;
    QList<ExecutableRename> m_executableRenames;
    const ExecutableRename* findExecutableRename(const QString& executableId, const QString& executableName) const;

    void loadExecutableRenamesFromFile();
    bool saveExecutableRenamesToFile(const QList<ExecutableRename>& entries);
    QString getExecutableRenamesFilePath() const;

    QList<AppRename> m_appRenames;

    void loadAppRenamesFromFile();
    bool saveAppRenamesToFile(const QList<AppRename>& entries);
    QString getAppRenamesFilePath() const;
    void createDefaultAppRenames();
    void refreshApplicationDisplayNames(const QString& originalName, int streamIndex);
    void refreshExecutableDisplayName();
    QVariantMap m_applicationAudioLevels;
    void updateSingleGroupAudioLevel(const QString& executableId);

    void loadAppLocksFromFile();
    bool saveAppLocksToFile(const QList<AppLock>& entries);
    QString getAppLocksFilePath() const;

    QString m_outputDeviceDisplayName;
    QString m_inputDeviceDisplayName;

    struct DeviceRename {
        QString originalName;
        QString customName;
    };
    QList<DeviceRename> m_deviceRenames;

    void loadDeviceRenamesFromFile();
    bool saveDeviceRenamesToFile(const QList<DeviceRename>& entries);
    QString getDeviceRenamesFilePath() const;
    void updateDeviceDisplayNames();
    void refreshDeviceModelData(const QString& originalName);
    void setDeviceById(const QString& deviceId, bool isInput);

    struct DeviceIcon {
        QString originalName;
        QString iconName;
    };

    QList<DeviceIcon> m_deviceIcons;

    void loadDeviceIconsFromFile();
    bool saveDeviceIconsToFile(const QList<DeviceIcon>& entries);
    QString getDeviceIconsFilePath() const;

    static AudioBridge* m_instance;
    WindowFocusManager* m_windowFocusManager;
    BackgroundMuteTracker m_backgroundMutes;

    AudioDevice getCurrentOutputDevice() const;
    AudioDevice getCurrentInputDevice() const;
};
