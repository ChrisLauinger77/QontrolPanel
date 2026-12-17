#include "jsonstore.h"
#include "applicationidentity.h"
#include "audiobridge.h"
#include "audiomanager.h"
#include "audiomodels.h"
#include "usersettings.h"
#include "keyboardshortcutmanager.h"
#include "logmanager.h"
#include <QDebug>
#include <QQmlContext>
#include <algorithm>

AudioBridge* AudioBridge::m_instance = nullptr;

AudioBridge* AudioBridge::instance()
{
    if (!m_instance) {
        m_instance = new AudioBridge();
    }
    return m_instance;
}

AudioBridge::AudioBridge(QObject *parent)
    : QObject(parent)
    , m_outputVolume(0)
    , m_inputVolume(0)
    , m_outputMuted(false)
    , m_inputMuted(false)
    , m_isReady(false)
    , m_applicationModel(new ApplicationModel(this))
    , m_groupedApplicationModel(new GroupedApplicationModel(this))
    , m_outputDeviceModel(new FilteredDeviceModel(false, this))
    , m_inputDeviceModel(new FilteredDeviceModel(true, this))
    , m_outputDeviceDisplayName("")
    , m_inputDeviceDisplayName("")
{
    m_instance = this;
    auto* manager = AudioManager::instance();
    connect(m_inputDeviceModel, &FilteredDeviceModel::countChanged, this, &AudioBridge::inputDeviceCountChanged);
    connect(m_outputDeviceModel, &FilteredDeviceModel::countChanged, this, &AudioBridge::outputDeviceCountChanged);

    // Connect volume signals
    connect(manager, &AudioManager::outputVolumeChanged, this, &AudioBridge::onOutputVolumeChanged);
    connect(manager, &AudioManager::inputVolumeChanged, this, &AudioBridge::onInputVolumeChanged);
    connect(manager, &AudioManager::outputMuteChanged, this, &AudioBridge::onOutputMuteChanged);
    connect(manager, &AudioManager::inputMuteChanged, this, &AudioBridge::onInputMuteChanged);

    // Connect application signals
    connect(manager, &AudioManager::applicationsChanged, this, &AudioBridge::onApplicationsChanged);
    connect(manager, &AudioManager::applicationVolumeChanged, this, &AudioBridge::onApplicationVolumeChanged);
    connect(manager, &AudioManager::applicationMuteChanged, this, &AudioBridge::onApplicationMuteChanged);
    connect(manager, &AudioManager::applicationBackgroundMuteFinished, this,
            &AudioBridge::onApplicationBackgroundMuteFinished);

    // Connect device signals
    connect(manager, &AudioManager::devicesChanged, this, &AudioBridge::onDevicesChanged);
    connect(manager, &AudioManager::deviceAdded, this, &AudioBridge::onDeviceAdded);
    connect(manager, &AudioManager::deviceRemoved, this, &AudioBridge::onDeviceRemoved);
    connect(manager, &AudioManager::defaultDeviceChanged, this, &AudioBridge::onDefaultDeviceChanged);
    connect(manager, &AudioManager::initializationComplete, this, &AudioBridge::onInitializationComplete);
    connect(manager, &AudioManager::outputAudioLevelChanged, this, &AudioBridge::onOutputAudioLevelChanged);
    connect(manager, &AudioManager::inputAudioLevelChanged, this, &AudioBridge::onInputAudioLevelChanged);

    connect(manager, &AudioManager::applicationAudioLevelChanged,
            this, &AudioBridge::onApplicationAudioLevelChanged);

    m_windowFocusManager = new WindowFocusManager(this);
    connect(m_windowFocusManager, &WindowFocusManager::applicationFocusChanged,
            this, &AudioBridge::onApplicationFocusChanged);
    m_windowFocusManager->startMonitoring();

    // Connect per-app volume hotkeys
    connect(KeyboardShortcutManager::instance(), &KeyboardShortcutManager::appVolumeHotkeyPressed,
            this, &AudioBridge::onAppVolumeHotkeyPressed);

    m_rememberedApplicationVolumesSaveTimer.setSingleShot(true);
    m_rememberedApplicationVolumesSaveTimer.setInterval(300);
    connect(&m_rememberedApplicationVolumesSaveTimer, &QTimer::timeout,
            this, &AudioBridge::flushRememberedApplicationVolumes);

    auto syncAudioComponents = [this] {
        auto* settings = UserSettings::instance();
        if (settings->enableDeviceManager() || settings->enableApplicationMixer())
            initialize();
        else
            cleanup();
    };
    connect(UserSettings::instance(), &UserSettings::enableDeviceManagerChanged, this, syncAudioComponents);
    connect(UserSettings::instance(), &UserSettings::enableApplicationMixerChanged, this, syncAudioComponents);
    connect(UserSettings::instance(), &UserSettings::rememberApplicationVolumesChanged, this, [this] {
        if (UserSettings::instance()->rememberApplicationVolumes() && !m_chatMixApplied)
            rememberCurrentApplicationVolumes();
    });

    loadCommAppsFromFile();
    loadAppRenamesFromFile();
    loadExecutableRenamesFromFile();
    loadAppLocksFromFile();
    loadDeviceRenamesFromFile();
    loadDeviceIconsFromFile();
    loadRememberedApplicationVolumes();

    bool enableDeviceManager = UserSettings::instance()->enableDeviceManager();
    bool enableApplicationMixer = UserSettings::instance()->enableApplicationMixer();

    if (enableDeviceManager || enableApplicationMixer) {
        manager->initialize();
    } else {
        LOG_INFO("AudioManager", "Audio components disabled in settings, skipping initialization");
    }
}

AudioBridge::~AudioBridge() {
    flushRememberedApplicationVolumes();
    m_instance = nullptr;
    for (const QString& appId : m_backgroundMutes.sessions())
        syncBackgroundMute(appId, false, true);
    bool activateChatMix = UserSettings::instance()->activateChatmix();
    bool chatMixEnabled = UserSettings::instance()->chatMixEnabled();

    if (activateChatMix && chatMixEnabled) {
        queueVolumeRestoration();
    }

    // Clean up session models
    for (auto* model : m_sessionModels) {
        delete model;
    }
    m_sessionModels.clear();

    auto* manager = AudioManager::instance();
    manager->cleanup();
}

AudioBridge* AudioBridge::create(QQmlEngine *qmlEngine, QJSEngine *jsEngine)
{
    Q_UNUSED(qmlEngine)
    Q_UNUSED(jsEngine)
    return instance();
}

// Grouped application methods
ExecutableSessionModel* AudioBridge::getSessionsForExecutable(const QString& executableId)
{
    if (!m_sessionModels.contains(executableId)) {
        m_sessionModels[executableId] = new ExecutableSessionModel(this);
    }

    ExecutableSessionModel* model = m_sessionModels[executableId];

    // Find sessions for this application identity
    QList<AudioApplication> sessions;
    for (int i = 0; i < m_applicationModel->rowCount(); ++i) {
        QModelIndex index = m_applicationModel->index(i, 0);
        if (m_applicationModel->data(index, ApplicationModel::ExecutableIdRole).toString() == executableId) {
            AudioApplication app;
            app.id = m_applicationModel->data(index, ApplicationModel::IdRole).toString();
            app.executableName = m_applicationModel->data(index, ApplicationModel::ExecutableNameRole).toString();
            app.executableId = executableId;
            app.executablePath = m_applicationModel->data(index, ApplicationModel::ExecutablePathRole).toString();
            app.isSystemSounds = m_applicationModel->data(index, ApplicationModel::IsSystemSoundsRole).toBool();
            app.iconPath = m_applicationModel->data(index, ApplicationModel::IconPathRole).toString();
            app.volume = m_applicationModel->data(index, ApplicationModel::VolumeRole).toInt();
            app.isMuted = m_applicationModel->data(index, ApplicationModel::IsMutedRole).toBool();
            app.streamIndex = m_applicationModel->data(index, ApplicationModel::StreamIndexRole).toInt();

            // Use the original name first, then get the display name (which includes custom names)
            QString originalName = m_applicationModel->data(index, ApplicationModel::NameRole).toString();
            app.name = originalName;

            sessions.append(app);
        }
    }

    // Sort sessions by stream index to maintain consistent order
    std::sort(sessions.begin(), sessions.end(),
              [](const AudioApplication& a, const AudioApplication& b) {
                  return a.streamIndex < b.streamIndex;
              });

    model->setSessions(sessions);
    return model;
}

void AudioBridge::setExecutableVolume(const QString& executableId, int volume)
{
    // Temporarily disable individual update signals to avoid loops
    bool wasBlocked = blockSignals(true);

    // Set volume for all UNLOCKED sessions of this application identity
    for (int i = 0; i < m_applicationModel->rowCount(); ++i) {
        QModelIndex index = m_applicationModel->index(i, 0);
        if (m_applicationModel->data(index, ApplicationModel::ExecutableIdRole).toString() == executableId) {
            QString appId = m_applicationModel->data(index, ApplicationModel::IdRole).toString();
            QString originalName = m_applicationModel->data(index, ApplicationModel::NameRole).toString();
            int streamIndex = m_applicationModel->data(index, ApplicationModel::StreamIndexRole).toInt();

            // Only set volume if this stream is not locked
            if (!isApplicationLocked(originalName, streamIndex)) {
                setApplicationVolume(appId, volume);
            }
        }
    }

    blockSignals(wasBlocked);

    // Update the grouped model to show the volume we just set (for unlocked streams)
    // This way the slider shows the volume that will be applied to unlocked streams
    m_groupedApplicationModel->updateGroupVolume(executableId, volume);

    // Update session model with actual current volumes
    if (m_sessionModels.contains(executableId)) {
        for (int i = 0; i < m_applicationModel->rowCount(); ++i) {
            QModelIndex index = m_applicationModel->index(i, 0);
            if (m_applicationModel->data(index, ApplicationModel::ExecutableIdRole).toString() == executableId) {
                QString appId = m_applicationModel->data(index, ApplicationModel::IdRole).toString();
                int currentVolume = m_applicationModel->data(index, ApplicationModel::VolumeRole).toInt();
                m_sessionModels[executableId]->updateSessionVolume(appId, currentVolume);
            }
        }
    }
}

int AudioBridge::getExecutableVolume(const QString& executableId) const
{
    int totalVolume = 0;
    int count = 0;
    for (int i = 0; i < m_applicationModel->rowCount(); ++i) {
        QModelIndex index = m_applicationModel->index(i, 0);
        if (m_applicationModel->data(index, ApplicationModel::ExecutableIdRole).toString() == executableId) {
            totalVolume += m_applicationModel->data(index, ApplicationModel::VolumeRole).toInt();
            count++;
        }
    }
    return count > 0 ? totalVolume / count : -1;
}

void AudioBridge::onAppVolumeHotkeyPressed(const QString &executableName, bool volumeUp, int volumeStepSize)
{
    // An identity hotkey controls one installation. A legacy basename hotkey
    // controls every installation with that basename that has no hotkey of its own.
    const QString key = ApplicationIdentity::storedKey(executableName);
    QStringList targets;
    for (const auto& group : m_groupedApplicationModel->getGroups()) {
        if (ApplicationIdentity::isIdentity(key)) {
            if (group.executableId == key)
                targets.append(group.executableId);
        } else if (ApplicationIdentity::legacyKey(group.executableName) == key
                   && !KeyboardShortcutManager::instance()->hasAppVolumeHotkey(group.executableId)) {
            targets.append(group.executableId);
        }
    }

    const int step = (volumeStepSize > 0) ? volumeStepSize : UserSettings::instance()->sliderWheelSensivity();
    for (const QString& executableId : targets) {
        const int currentVolume = getExecutableVolume(executableId);
        if (currentVolume < 0)
            continue;
        const int newVolume = volumeUp ? qMin(100, currentVolume + step) : qMax(0, currentVolume - step);
        setExecutableVolume(executableId, newVolume);
    }
}

void AudioBridge::setExecutableMute(const QString& executableId, bool muted)
{
    // Set mute for all sessions of this application identity
    for (int i = 0; i < m_applicationModel->rowCount(); ++i) {
        QModelIndex index = m_applicationModel->index(i, 0);
        if (m_applicationModel->data(index, ApplicationModel::ExecutableIdRole).toString() == executableId) {
            QString appId = m_applicationModel->data(index, ApplicationModel::IdRole).toString();
            setApplicationMute(appId, muted);
        }
    }

    // Update grouped model in place
    m_groupedApplicationModel->updateGroupMute(executableId, muted, muted);

    // Update session model
    if (m_sessionModels.contains(executableId)) {
        for (int i = 0; i < m_applicationModel->rowCount(); ++i) {
            QModelIndex index = m_applicationModel->index(i, 0);
            if (m_applicationModel->data(index, ApplicationModel::ExecutableIdRole).toString() == executableId) {
                QString appId = m_applicationModel->data(index, ApplicationModel::IdRole).toString();
                m_sessionModels[executableId]->updateSessionMute(appId, muted);
            }
        }
    }
}

void AudioBridge::updateGroupedApplications()
{
    QMap<QString, ApplicationGroup> groups;

    for (int i = 0; i < m_applicationModel->rowCount(); ++i) {
        QModelIndex index = m_applicationModel->index(i, 0);

        QString executableName = m_applicationModel->data(index, ApplicationModel::ExecutableNameRole).toString();
        QString executableId = m_applicationModel->data(index, ApplicationModel::ExecutableIdRole).toString();
        QString executablePath = m_applicationModel->data(index, ApplicationModel::ExecutablePathRole).toString();
        QString name = m_applicationModel->data(index, ApplicationModel::NameRole).toString();
        QString iconPath = m_applicationModel->data(index, ApplicationModel::IconPathRole).toString();
        int volume = m_applicationModel->data(index, ApplicationModel::VolumeRole).toInt();
        bool muted = m_applicationModel->data(index, ApplicationModel::IsMutedRole).toBool();
        QString appId = m_applicationModel->data(index, ApplicationModel::IdRole).toString();
        int streamIndex = m_applicationModel->data(index, ApplicationModel::StreamIndexRole).toInt();
        bool isSystemSounds = m_applicationModel->data(index, ApplicationModel::IsSystemSoundsRole).toBool();

        AudioApplication app;
        app.id = appId;
        app.name = name;
        app.executableName = executableName;
        app.executableId = executableId;
        app.executablePath = executablePath;
        app.iconPath = iconPath;
        app.volume = volume;
        app.isMuted = muted;
        app.streamIndex = streamIndex;
        app.isSystemSounds = isSystemSounds;

        if (!groups.contains(executableId)) {
            ApplicationGroup group;
            group.executableId = executableId;
            group.executablePath = executablePath;
            group.executableName = executableName;

            // Use custom name if available, otherwise try to get the proper display name
            QString customName = getCustomExecutableName(executableId, executableName);
            if (customName == executableName) {
                // No custom name set, trying to get proper display name
                QString properDisplayName = getDisplayNameForApplication(name, streamIndex);
                group.displayName = properDisplayName;
            } else {
                group.displayName = customName;
            }

            group.iconPath = iconPath;
            group.isSystemSounds = isSystemSounds;
            group.sessions.append(app);
            groups[executableId] = group;
        } else {
            groups[executableId].sessions.append(app);
        }
    }

    // Calculate group statistics
    QList<ApplicationGroup> groupList;
    for (auto& group : groups) {
        int totalVolume = 0;
        int mutedCount = 0;

        for (const auto& app : group.sessions) {
            totalVolume += app.volume;
            if (app.isMuted) mutedCount++;
        }

        group.averageVolume = group.sessions.isEmpty() ? 0 : totalVolume / group.sessions.count();
        group.anyMuted = mutedCount > 0;
        group.allMuted = mutedCount == group.sessions.count();
        group.sessionCount = group.sessions.count();

        groupList.append(group);
    }

    // Sort groups (System sounds last, others alphabetically). Installations with
    // the same display name keep a stable order through their identity.
    std::sort(groupList.begin(), groupList.end(),
              [](const ApplicationGroup& a, const ApplicationGroup& b) {
                  if (a.isSystemSounds != b.isSystemSounds) return b.isSystemSounds;
                  const QString aName = a.displayName.toLower();
                  const QString bName = b.displayName.toLower();
                  if (aName != bName) return aName < bName;
                  return a.executableId < b.executableId;
              });

    m_groupedApplicationModel->setGroups(groupList);

    // Update session models for each application identity
    for (const auto& group : groupList) {
        if (m_sessionModels.contains(group.executableId)) {
            m_sessionModels[group.executableId]->setSessions(group.sessions);
        }
    }
}

// Volume control methods (unchanged)
void AudioBridge::setOutputVolume(int volume)
{
    AudioManager::instance()->setOutputVolumeAsync(volume);
}

void AudioBridge::setInputVolume(int volume)
{
    AudioManager::instance()->setInputVolumeAsync(volume);
}

void AudioBridge::setOutputMute(bool mute)
{
    AudioManager::instance()->setOutputMuteAsync(mute);
}

void AudioBridge::setInputMute(bool mute)
{
    AudioManager::instance()->setInputMuteAsync(mute);
}

void AudioBridge::setApplicationVolume(const QString& appId, int volume)
{
    AudioManager::instance()->setApplicationVolumeAsync(appId, volume);
}

void AudioBridge::setApplicationVolumeFromPolicy(const QString& appId, int volume)
{
    AudioManager::instance()->setApplicationVolumeAsync(appId, volume, true);
}

void AudioBridge::setApplicationMute(const QString& appId, bool mute)
{
    AudioManager::instance()->setApplicationMuteAsync(appId, mute);
}

// Device management methods
void AudioBridge::setDefaultDevice(const QString& deviceId, bool isInput, bool forCommunications)
{
    LOG_INFO("AudioBridge",
             QString("Request default %1 device switch id=%2 communicationsRole=%3")
                 .arg(isInput ? "input" : "output")
                 .arg(deviceId)
                 .arg(forCommunications ? "true" : "false"));
    AudioManager::instance()->setDefaultDeviceAsync(deviceId, isInput, forCommunications);
}

void AudioBridge::setOutputDevice(int deviceIndex)
{
    setOutputDeviceById(m_outputDeviceModel->data(m_outputDeviceModel->index(deviceIndex),
                                                FilteredDeviceModel::IdRole).toString());
}

void AudioBridge::setInputDevice(int deviceIndex)
{
    setInputDeviceById(m_inputDeviceModel->data(m_inputDeviceModel->index(deviceIndex),
                                              FilteredDeviceModel::IdRole).toString());
}

void AudioBridge::setOutputDeviceById(const QString& deviceId)
{
    setDeviceById(deviceId, false);
}

void AudioBridge::setInputDeviceById(const QString& deviceId)
{
    setDeviceById(deviceId, true);
}

void AudioBridge::setDeviceById(const QString& deviceId, bool isInput)
{
    if (deviceId.isEmpty())
        return;
    const auto* model = isInput ? m_inputDeviceModel : m_outputDeviceModel;
    for (int row = 0; row < model->rowCount(); ++row) {
        if (model->data(model->index(row), FilteredDeviceModel::IdRole).toString() != deviceId)
            continue;
        setDefaultDevice(deviceId, isInput, false);
        setDefaultDevice(deviceId, isInput, true);
        return;
    }
}

void AudioBridge::applyChatMixToApplications(int value)
{
    if (!m_chatMixApplied && UserSettings::instance()->rememberApplicationVolumes())
        rememberCurrentApplicationVolumes(true);
    m_chatMixApplied = true;

    for (int i = 0; i < m_applicationModel->rowCount(); ++i) {
        QModelIndex index = m_applicationModel->index(i, 0);
        QString appId = m_applicationModel->data(index, ApplicationModel::IdRole).toString();
        QString appName = m_applicationModel->data(index, ApplicationModel::NameRole).toString();
        int streamIndex = m_applicationModel->data(index, ApplicationModel::StreamIndexRole).toInt();
        bool isSystemSounds = m_applicationModel->data(index, ApplicationModel::IsSystemSoundsRole).toBool();

        if (isSystemSounds) {
            continue;
        }

        // Skip locked applications
        if (isApplicationLocked(appName, streamIndex)) {
            continue;
        }

        int targetVolume = isCommApp(appName) ? 100 : value;
        setApplicationVolumeFromPolicy(appId, targetVolume);
    }
}

void AudioBridge::restoreOriginalVolumes()
{
    int restoreVolume = UserSettings::instance()->chatmixRestoreVolume();
    const bool rememberVolumes = UserSettings::instance()->rememberApplicationVolumes();
    m_chatMixApplied = false;

    if (!m_isReady) {
        return;
    }

    for (int i = 0; i < m_applicationModel->rowCount(); ++i) {
        QModelIndex index = m_applicationModel->index(i, 0);
        QString appId = m_applicationModel->data(index, ApplicationModel::IdRole).toString();
        QString appName = m_applicationModel->data(index, ApplicationModel::NameRole).toString();
        int streamIndex = m_applicationModel->data(index, ApplicationModel::StreamIndexRole).toInt();
        bool isSystemSounds = m_applicationModel->data(index, ApplicationModel::IsSystemSoundsRole).toBool();

        if (isSystemSounds) {
            continue;
        }

        // Skip locked applications
        if (isApplicationLocked(appName, streamIndex)) {
            continue;
        }

        const QString executableName = m_applicationModel->data(index, ApplicationModel::ExecutableNameRole).toString();
        const QString executableId = m_applicationModel->data(index, ApplicationModel::ExecutableIdRole).toString();
        const int rememberedVolume = rememberVolumes ? rememberedApplicationVolume(executableId, executableName) : -1;
        setApplicationVolumeFromPolicy(appId, rememberedVolume >= 0 ? rememberedVolume : restoreVolume);
    }
}

void AudioBridge::applyChatMixIfEnabled()
{
    bool activateChatMix = UserSettings::instance()->activateChatmix();
    bool chatMixEnabled = UserSettings::instance()->chatMixEnabled();

    if (activateChatMix && chatMixEnabled) {
        applyChatMixToApplications(UserSettings::instance()->chatMixValue());
    }
}

QString AudioBridge::getApplicationVolumesFilePath() const
{
    const QString appDataPath = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(appDataPath);
    return appDataPath + "/applicationvolumes.json";
}

void AudioBridge::loadRememberedApplicationVolumes()
{
    const QJsonDocument document = JsonStore::load(getApplicationVolumesFilePath(), "applicationVolumes");
    if (document.isNull())
        return;

    m_rememberedApplicationVolumes.clear();
    const QJsonArray entries = document.object().value("applicationVolumes").toArray();
    for (const auto& value : entries) {
        const QJsonObject entry = value.toObject();
        // Keys are application identities or legacy basenames; both are retained.
        const QString key = ApplicationIdentity::storedKey(entry.value("executableName").toString());
        if (!key.isEmpty())
            m_rememberedApplicationVolumes[key] = entry.value("volume").toInt();
    }
}

bool AudioBridge::saveRememberedApplicationVolumes(const QMap<QString, int>& entries)
{
    QJsonArray volumes;
    for (auto it = entries.cbegin(); it != entries.cend(); ++it) {
        volumes.append(QJsonObject{{"executableName", it.key()}, {"volume", it.value()}});
    }
    return savePolicyFile(getApplicationVolumesFilePath(),
                          QJsonDocument(QJsonObject{{"applicationVolumes", volumes}}));
}

void AudioBridge::scheduleRememberedApplicationVolumesSave()
{
    m_rememberedApplicationVolumesDirty = true;
    m_rememberedApplicationVolumesSaveTimer.start();
}

void AudioBridge::flushRememberedApplicationVolumes()
{
    if (!m_rememberedApplicationVolumesDirty)
        return;
    m_rememberedApplicationVolumesSaveTimer.stop();
    if (saveRememberedApplicationVolumes(m_rememberedApplicationVolumes))
        m_rememberedApplicationVolumesDirty = false;
}

void AudioBridge::rememberApplicationVolume(const QString& executableId, int volume)
{
    // New values are always installation-specific. Legacy basename entries stay
    // as the fallback for installations without their own value.
    const QString key = executableId;
    if (!ApplicationIdentity::isIdentity(key) || key == ApplicationIdentity::systemSounds())
        return;
    volume = qBound(0, volume, 100);
    if (m_rememberedApplicationVolumes.value(key, -1) == volume) {
        if (m_rememberedApplicationVolumesDirty && !m_rememberedApplicationVolumesSaveTimer.isActive())
            m_rememberedApplicationVolumesSaveTimer.start();
        return;
    }
    m_rememberedApplicationVolumes[key] = volume;
    scheduleRememberedApplicationVolumesSave();
}

void AudioBridge::rememberCurrentApplicationVolumes(bool onlyMissing)
{
    QMap<QString, int> volumeSums;
    QMap<QString, int> sessionCounts;
    QMap<QString, QString> executableNames;
    for (int i = 0; i < m_applicationModel->rowCount(); ++i) {
        const QModelIndex index = m_applicationModel->index(i, 0);
        if (m_applicationModel->data(index, ApplicationModel::IsSystemSoundsRole).toBool())
            continue;
        const QString key = m_applicationModel->data(index, ApplicationModel::ExecutableIdRole).toString();
        if (!ApplicationIdentity::isIdentity(key))
            continue;
        volumeSums[key] += m_applicationModel->data(index, ApplicationModel::VolumeRole).toInt();
        ++sessionCounts[key];
        executableNames[key] = m_applicationModel->data(index, ApplicationModel::ExecutableNameRole).toString();
    }
    for (auto it = volumeSums.cbegin(); it != volumeSums.cend(); ++it) {
        if (!onlyMissing || rememberedApplicationVolume(it.key(), executableNames.value(it.key())) < 0)
            rememberApplicationVolume(it.key(), it.value() / sessionCounts.value(it.key()));
    }
}

void AudioBridge::applyRememberedApplicationVolumes(const QList<AudioApplication>& applications,
                                                    const QSet<QString>& previousSessionIds)
{
    if (!UserSettings::instance()->rememberApplicationVolumes())
        return;

    const bool chatMixActive = UserSettings::instance()->activateChatmix()
        && UserSettings::instance()->chatMixEnabled();
    for (const auto& application : applications) {
        if (application.isSystemSounds || previousSessionIds.contains(application.id))
            continue;
        const int rememberedVolume = rememberedApplicationVolume(application.executableId, application.executableName);
        if (chatMixActive) {
            if (rememberedVolume < 0)
                rememberApplicationVolume(application.executableId, application.volume);
            continue;
        }
        if (rememberedVolume >= 0 && rememberedVolume != application.volume)
            setApplicationVolumeFromPolicy(application.id, rememberedVolume);
    }
}

int AudioBridge::rememberedApplicationVolume(const QString& executableId, const QString& executableName) const
{
    const QString identity = ApplicationIdentity::storedKey(executableId);
    const QString key = ApplicationIdentity::resolveRuleKey(
        identity, executableName.isEmpty() ? executableId : executableName,
        [this](const QString& candidate) { return m_rememberedApplicationVolumes.contains(candidate); });
    return key.isEmpty() ? -1 : m_rememberedApplicationVolumes.value(key, -1);
}

bool AudioBridge::clearRememberedApplicationVolumes()
{
    const QMap<QString, int> empty;
    if (!saveRememberedApplicationVolumes(empty))
        return false;
    m_rememberedApplicationVolumesSaveTimer.stop();
    m_rememberedApplicationVolumesDirty = false;
    m_rememberedApplicationVolumes.clear();
    return true;
}

bool AudioBridge::isCommApp(const QString& name) const
{
    for (const CommApp& app : m_commApps) {
        if (app.name.compare(name, Qt::CaseInsensitive) == 0) {
            return true;
        }
    }
    return false;
}

bool AudioBridge::addCommApp(const QString& name)
{
    if (isCommApp(name))
        return true;
    CommApp newApp;
    newApp.name = name;
    for (int i = 0; i < m_applicationModel->rowCount(); ++i) {
        const QModelIndex index = m_applicationModel->index(i, 0);
        if (m_applicationModel->data(index, ApplicationModel::NameRole).toString().compare(name, Qt::CaseInsensitive) == 0) {
            newApp.icon = m_applicationModel->data(index, ApplicationModel::IconPathRole).toString();
            break;
        }
    }
    auto candidate = m_commApps;
    candidate.append(newApp);
    if (!saveCommAppsToFile(candidate))
        return false;
    m_commApps = candidate;
    emit commAppsListChanged();
    return true;
}

bool AudioBridge::removeCommApp(const QString& name)
{
    auto candidate = m_commApps;
    if (!candidate.removeIf([&](const CommApp& app) { return app.name.compare(name, Qt::CaseInsensitive) == 0; }))
        return true;
    if (!saveCommAppsToFile(candidate))
        return false;
    m_commApps = candidate;
    emit commAppsListChanged();
    return true;
}

QVariantList AudioBridge::commAppsList() const
{
    QVariantList result;
    for (const CommApp& app : m_commApps) {
        QVariantMap appMap;
        appMap["name"] = app.name;
        appMap["icon"] = app.icon;
        result.append(appMap);
    }
    return result;
}

QString AudioBridge::getCommAppsFilePath() const
{
    QString appDataPath = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(appDataPath);
    return appDataPath + "/commapps.json";
}

void AudioBridge::loadCommAppsFromFile()
{
    QString filePath = getCommAppsFilePath();
    const QJsonDocument doc = JsonStore::load(filePath, "commApps");
    if (doc.isNull())
        return;

    QJsonObject root = doc.object();
    QJsonArray commAppsArray = root["commApps"].toArray();

    m_commApps.clear();
    for (const QJsonValue& value : commAppsArray) {
        QJsonObject appObj = value.toObject();
        CommApp app;
        app.name = appObj["name"].toString();
        app.icon = appObj["icon"].toString();
        m_commApps.append(app);
    }
}

bool AudioBridge::saveCommAppsToFile(const QList<CommApp>& entries)
{
    QString filePath = getCommAppsFilePath();

    QJsonArray commAppsArray;
    for (const CommApp& app : entries) {
        QJsonObject appObj;
        appObj["name"] = app.name;
        appObj["icon"] = app.icon;
        commAppsArray.append(appObj);
    }

    QJsonObject root;
    root["commApps"] = commAppsArray;

    QJsonDocument doc(root);
    return savePolicyFile(filePath, doc);
}

// Event handlers
void AudioBridge::onOutputVolumeChanged(int volume)
{
    if (m_outputVolume != volume) {
        m_outputVolume = volume;
        emit outputVolumeChanged();
    }
}

void AudioBridge::onInputVolumeChanged(int volume)
{
    if (m_inputVolume != volume) {
        m_inputVolume = volume;
        emit inputVolumeChanged();
    }
}

void AudioBridge::onOutputMuteChanged(bool muted)
{
    if (m_outputMuted != muted) {
        m_outputMuted = muted;
        emit outputMutedChanged();
    }
}

void AudioBridge::onInputMuteChanged(bool muted)
{
    if (m_inputMuted != muted) {
        m_inputMuted = muted;
        emit inputMutedChanged();
    }
}

void AudioBridge::onApplicationVolumeChanged(const QString& appId, int volume, bool policyGenerated)
{
    QString executableId;
    bool isSystemSounds = false;
    for (int i = 0; i < m_applicationModel->rowCount(); ++i) {
        const QModelIndex index = m_applicationModel->index(i, 0);
        if (m_applicationModel->data(index, ApplicationModel::IdRole).toString() == appId) {
            executableId = m_applicationModel->data(index, ApplicationModel::ExecutableIdRole).toString();
            isSystemSounds = m_applicationModel->data(index, ApplicationModel::IsSystemSoundsRole).toBool();
            break;
        }
    }
    m_applicationModel->updateApplicationVolume(appId, volume);
    updateGroupForApplication(appId); // Use targeted update instead of full rebuild
    if (!policyGenerated && !isSystemSounds && UserSettings::instance()->rememberApplicationVolumes())
        rememberApplicationVolume(executableId, volume);
}

void AudioBridge::onApplicationMuteChanged(const QString& appId, bool muted)
{
    // Mute callbacks can predate background-mute requests, so they only update the model.
    m_applicationModel->updateApplicationMute(appId, muted);
    updateGroupForApplication(appId); // Use targeted update instead of full rebuild
}

void AudioBridge::onApplicationsChanged(const QList<AudioApplication>& applications)
{
    QSet<QString> previousSessionIds;
    for (int i = 0; i < m_applicationModel->rowCount(); ++i)
        previousSessionIds.insert(m_applicationModel->data(m_applicationModel->index(i, 0),
                                                           ApplicationModel::IdRole).toString());
    QSet<QString> liveIds;
    for (const auto& app : applications)
        liveIds.insert(app.id);
    m_backgroundMutes.retain(liveIds);
    QSet<QString> liveExecutables;
    for (const auto& app : applications)
        liveExecutables.insert(app.executableId);
    for (auto it = m_sessionModels.begin(); it != m_sessionModels.end();)
    {
        if (!liveExecutables.contains(it.key()))
        {
            it.value()->setSessions({});
            it.value()->deleteLater();
            it = m_sessionModels.erase(it);
        }
        else
            ++it;
    }
    m_applicationModel->setApplications(applications);
    updateGroupedApplications(); // Only rebuild when apps are added/removed

    // New sessions follow their rule. A surviving session can also stop matching it, for
    // example when its identity falls back to a path-less one; its owned mute is restored.
    for (const auto& app : applications)
    {
        const bool rule = m_windowFocusManager->isApplicationMutedInBackground(app.executableId, app.executableName);
        syncBackgroundMute(app.id, rule && !m_windowFocusManager->isFocused(app.executableId), app.isMuted);
    }
    applyRememberedApplicationVolumes(applications, previousSessionIds);
    QTimer::singleShot(0, this, &AudioBridge::applyChatMixIfEnabled);
}

void AudioBridge::onDevicesChanged(const QList<AudioDevice>& devices)
{
    m_outputDeviceModel->setDevices(devices);
    m_inputDeviceModel->setDevices(devices);
    updateDeviceDisplayNames();
}

void AudioBridge::onDeviceAdded(const AudioDevice& device)
{
    emit deviceAdded(device.id, device.name);
}

void AudioBridge::onDeviceRemoved(const QString& deviceId)
{
    emit deviceRemoved(deviceId);
}

void AudioBridge::onDefaultDeviceChanged(const QString& deviceId, bool isInput)
{
    emit defaultDeviceChanged(deviceId, isInput);
    updateDeviceDisplayNames();
}

void AudioBridge::onInitializationComplete()
{
    m_instance = this;
    auto* manager = AudioManager::instance();
    m_outputVolume = manager->getOutputVolume();
    m_inputVolume = manager->getInputVolume();
    m_outputMuted = manager->getOutputMute();
    m_inputMuted = manager->getInputMute();

    QList<AudioApplication> apps = manager->getApplications();
    m_applicationModel->setApplications(apps);
    updateGroupedApplications(); // Initial grouping

    QList<AudioDevice> devices = manager->getDevices();
    m_outputDeviceModel->setDevices(devices);
    m_inputDeviceModel->setDevices(devices);

    m_isReady = true;

    emit outputVolumeChanged();
    emit inputVolumeChanged();
    emit outputMutedChanged();
    emit inputMutedChanged();
    emit isReadyChanged();

    applyRememberedApplicationVolumes(apps, {});
    applyChatMixIfEnabled();
    updateDeviceDisplayNames();
}

void AudioBridge::queueVolumeRestoration()
{
    int restoreVolume = UserSettings::instance()->chatmixRestoreVolume();
    const bool rememberVolumes = UserSettings::instance()->rememberApplicationVolumes();

    if (!m_isReady) {
        return;
    }

    auto* worker = AudioManager::instance()->getWorker();
    if (!worker) return;

    for (int i = 0; i < m_applicationModel->rowCount(); ++i) {
        QModelIndex index = m_applicationModel->index(i, 0);
        QString appId = m_applicationModel->data(index, ApplicationModel::IdRole).toString();
        QString appName = m_applicationModel->data(index, ApplicationModel::NameRole).toString();
        QString executableName = m_applicationModel->data(index, ApplicationModel::ExecutableNameRole).toString();
        QString executableId = m_applicationModel->data(index, ApplicationModel::ExecutableIdRole).toString();
        int streamIndex = m_applicationModel->data(index, ApplicationModel::StreamIndexRole).toInt();
        bool isSystemSounds = m_applicationModel->data(index, ApplicationModel::IsSystemSoundsRole).toBool();

        if (isSystemSounds) {
            continue;
        }

        // Skip locked applications
        if (isApplicationLocked(appName, streamIndex)) {
            continue;
        }

        const int rememberedVolume = rememberVolumes ? rememberedApplicationVolume(executableId, executableName) : -1;
        QMetaObject::invokeMethod(worker, "setApplicationVolume", Qt::QueuedConnection, Q_ARG(QString, appId),
                                  Q_ARG(int, rememberedVolume >= 0 ? rememberedVolume : restoreVolume),
                                  Q_ARG(bool, true));
    }
}

void AudioBridge::startAudioLevelMonitoring()
{
    AudioManager::instance()->startAudioLevelMonitoring();
}

void AudioBridge::stopAudioLevelMonitoring()
{
    AudioManager::instance()->stopAudioLevelMonitoring();
}

void AudioBridge::initialize()
{
    LOG_INFO("AudioManager", "AudioBridge initialize requested");
    auto* manager = AudioManager::instance();
    manager->initialize();
}

void AudioBridge::cleanup()
{
    LOG_INFO("AudioManager", "AudioBridge cleanup requested");
    flushRememberedApplicationVolumes();
    if (UserSettings::instance()->activateChatmix() && UserSettings::instance()->chatMixEnabled())
        queueVolumeRestoration();
    m_chatMixApplied = false;
    for (const QString& appId : m_backgroundMutes.sessions())
        syncBackgroundMute(appId, false, true);
    m_backgroundMutes.clear();
    auto* manager = AudioManager::instance();
    manager->cleanup();

    // Reset cached values
    m_outputVolume = 0;
    m_inputVolume = 0;
    m_outputMuted = false;
    m_inputMuted = false;
    m_isReady = false;
    m_outputAudioLevel = 0;
    m_inputAudioLevel = 0;

    // Clear models
    m_applicationModel->setApplications(QList<AudioApplication>());
    m_groupedApplicationModel->setGroups(QList<ApplicationGroup>());
    m_outputDeviceModel->setDevices(QList<AudioDevice>());
    m_inputDeviceModel->setDevices(QList<AudioDevice>());

    // Emit signals to update QML
    emit outputVolumeChanged();
    emit inputVolumeChanged();
    emit outputMutedChanged();
    emit inputMutedChanged();
    emit isReadyChanged();
    emit outputAudioLevelChanged();
    emit inputAudioLevelChanged();
}

void AudioBridge::onOutputAudioLevelChanged(int level)
{
    if (m_outputAudioLevel != level) {
        m_outputAudioLevel = level;
        emit outputAudioLevelChanged();
    }
}

void AudioBridge::onInputAudioLevelChanged(int level)
{
    if (m_inputAudioLevel != level) {
        m_inputAudioLevel = level;
        emit inputAudioLevelChanged();
    }
}

void AudioBridge::updateGroupForApplication(const QString& appId)
{
    // Find the application identity for this appId
    QString executableId;
    for (int i = 0; i < m_applicationModel->rowCount(); ++i) {
        QModelIndex index = m_applicationModel->index(i, 0);
        if (m_applicationModel->data(index, ApplicationModel::IdRole).toString() == appId) {
            executableId = m_applicationModel->data(index, ApplicationModel::ExecutableIdRole).toString();
            break;
        }
    }

    if (executableId.isEmpty()) return;

    // Update the session model for this application identity
    if (m_sessionModels.contains(executableId)) {
        // Find the session and update it
        for (int i = 0; i < m_applicationModel->rowCount(); ++i) {
            QModelIndex index = m_applicationModel->index(i, 0);
            if (m_applicationModel->data(index, ApplicationModel::IdRole).toString() == appId) {
                int volume = m_applicationModel->data(index, ApplicationModel::VolumeRole).toInt();
                bool muted = m_applicationModel->data(index, ApplicationModel::IsMutedRole).toBool();

                m_sessionModels[executableId]->updateSessionVolume(appId, volume);
                m_sessionModels[executableId]->updateSessionMute(appId, muted);
                break;
            }
        }
    }

    // Calculate new group statistics
    int totalVolume = 0;
    int mutedCount = 0;
    int sessionCount = 0;

    for (int i = 0; i < m_applicationModel->rowCount(); ++i) {
        QModelIndex index = m_applicationModel->index(i, 0);
        if (m_applicationModel->data(index, ApplicationModel::ExecutableIdRole).toString() == executableId) {
            totalVolume += m_applicationModel->data(index, ApplicationModel::VolumeRole).toInt();
            if (m_applicationModel->data(index, ApplicationModel::IsMutedRole).toBool()) {
                mutedCount++;
            }
            sessionCount++;
        }
    }

    if (sessionCount > 0) {
        int averageVolume = totalVolume / sessionCount;
        bool anyMuted = mutedCount > 0;
        bool allMuted = mutedCount == sessionCount;

        // Update the grouped model in place
        m_groupedApplicationModel->updateGroupVolume(executableId, averageVolume);
        m_groupedApplicationModel->updateGroupMute(executableId, anyMuted, allMuted);
    }
}

QString AudioBridge::getDisplayNameForApplication(const QString& appName, int streamIndex) const
{
    for (const AppRename& rename : m_appRenames) {
        if (rename.originalName.compare(appName, Qt::CaseInsensitive) == 0 &&
            rename.streamIndex == streamIndex) {
            return rename.customName;
        }
    }

    return appName;
}

bool AudioBridge::setCustomApplicationName(const QString& originalName, int streamIndex, const QString& customName)
{
    if (getCustomApplicationName(originalName, streamIndex) == (customName.isEmpty() ? originalName : customName))
        return true;
    auto candidate = m_appRenames;
    candidate.removeIf([&](const AppRename& item) {
        return item.originalName.compare(originalName, Qt::CaseInsensitive) == 0 && item.streamIndex == streamIndex;
    });
    if (!customName.isEmpty() && customName != originalName)
        candidate.append(AppRename{originalName, customName, streamIndex});
    if (!saveAppRenamesToFile(candidate))
        return false;
    m_appRenames = candidate;
    refreshApplicationDisplayNames(originalName, streamIndex);
    return true;
}

void AudioBridge::refreshApplicationDisplayNames(const QString& originalName, int streamIndex)
{
    // Find and update the session model that contains this application
    for (auto it = m_sessionModels.begin(); it != m_sessionModels.end(); ++it) {
        ExecutableSessionModel* sessionModel = it.value();

        // Check if this session model contains the application we just renamed
        for (int i = 0; i < sessionModel->rowCount(); ++i) {
            QModelIndex index = sessionModel->index(i, 0);
            QString appName = sessionModel->data(index, ExecutableSessionModel::NameRole).toString();
            int appStreamIndex = sessionModel->data(index, ExecutableSessionModel::StreamIndexRole).toInt();

            if (appName.compare(originalName, Qt::CaseInsensitive) == 0 && appStreamIndex == streamIndex) {
                // Force the model to update this item
                emit sessionModel->dataChanged(index, index, {ExecutableSessionModel::NameRole});
            }
        }
    }
}

QString AudioBridge::getCustomApplicationName(const QString& originalName, int streamIndex) const
{
    for (const AppRename& rename : m_appRenames) {
        if (rename.originalName.compare(originalName, Qt::CaseInsensitive) == 0 &&
            rename.streamIndex == streamIndex) {
            return rename.customName;
        }
    }
    return originalName;
}

QString AudioBridge::getAppRenamesFilePath() const
{
    QString appDataPath = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(appDataPath);
    return appDataPath + "/apprenames.json";
}

void AudioBridge::createDefaultAppRenames()
{
    const QList<AppRename> defaults = {{"Discord", "Discord (VoIP)", 0}, {"Discord", "Discord (UI)", 1}};
    if (saveAppRenamesToFile(defaults))
        m_appRenames = defaults;
}

void AudioBridge::loadAppRenamesFromFile()
{
    QString filePath = getAppRenamesFilePath();
    if (!QFile::exists(filePath))
    {
        createDefaultAppRenames();
        return;
    }
    const QJsonDocument doc = JsonStore::load(filePath, "appRenames");
    if (doc.isNull())
        return;

    QJsonObject root = doc.object();
    QJsonArray renamesArray = root["appRenames"].toArray();

    m_appRenames.clear();
    for (const QJsonValue& value : renamesArray) {
        QJsonObject renameObj = value.toObject();
        AppRename rename;
        rename.originalName = renameObj["originalName"].toString();
        rename.customName = renameObj["customName"].toString();
        rename.streamIndex = renameObj["streamIndex"].toInt();
        m_appRenames.append(rename);
    }
}

bool AudioBridge::saveAppRenamesToFile(const QList<AppRename>& entries)
{
    QString filePath = getAppRenamesFilePath();

    QJsonArray renamesArray;
    for (const AppRename& rename : entries) {
        QJsonObject renameObj;
        renameObj["originalName"] = rename.originalName;
        renameObj["customName"] = rename.customName;
        renameObj["streamIndex"] = rename.streamIndex;
        renamesArray.append(renameObj);
    }

    QJsonObject root;
    root["appRenames"] = renamesArray;

    QJsonDocument doc(root);
    return savePolicyFile(filePath, doc);
}

const AudioBridge::ExecutableRename* AudioBridge::findExecutableRename(const QString& executableId,
                                                                      const QString& executableName) const
{
    const auto find = [this](const QString& key) -> const ExecutableRename* {
        for (const ExecutableRename& rename : m_executableRenames) {
            if (ApplicationIdentity::storedKey(rename.originalName) == key)
                return &rename;
        }
        return nullptr;
    };
    return find(ApplicationIdentity::resolveRuleKey(executableId, executableName,
                                                    [&](const QString& key) { return find(key) != nullptr; }));
}

QString AudioBridge::getCustomExecutableName(const QString& executableId, const QString& executableName) const
{
    const ExecutableRename* rename = findExecutableRename(executableId, executableName);
    return rename && !rename->customName.isEmpty() ? rename->customName : executableName;
}

bool AudioBridge::setCustomExecutableName(const QString& executableId, const QString& executableName,
                                          const QString& customName)
{
    if (!ApplicationIdentity::isIdentity(executableId))
        return false;
    if (getCustomExecutableName(executableId, executableName) == (customName.isEmpty() ? executableName : customName))
        return true;
    // Only this installation changes; a legacy basename rule still applies to
    // other installations. Resetting under such a rule stores an empty override.
    auto candidate = m_executableRenames;
    candidate.removeIf([&](const ExecutableRename& item) {
        return ApplicationIdentity::storedKey(item.originalName) == executableId;
    });
    const QString legacy = ApplicationIdentity::legacyKey(executableName);
    const bool legacyRenamed = !ApplicationIdentity::isIdentity(legacy)
        && std::any_of(candidate.cbegin(), candidate.cend(), [&](const ExecutableRename& item) {
               return ApplicationIdentity::storedKey(item.originalName) == legacy && !item.customName.isEmpty();
           });
    if (!customName.isEmpty() && customName != executableName)
        candidate.append(ExecutableRename{executableId, customName});
    else if (legacyRenamed)
        candidate.append(ExecutableRename{executableId, QString()});
    if (!saveExecutableRenamesToFile(candidate))
        return false;
    m_executableRenames = candidate;
    refreshExecutableDisplayName();
    return true;
}

void AudioBridge::refreshExecutableDisplayName()
{
    // Update the grouped applications model
    updateGroupedApplications();
}

QString AudioBridge::getExecutableRenamesFilePath() const
{
    QString appDataPath = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(appDataPath);
    return appDataPath + "/executablenames.json";
}

void AudioBridge::loadExecutableRenamesFromFile()
{
    QString filePath = getExecutableRenamesFilePath();
    const QJsonDocument doc = JsonStore::load(filePath, "executableRenames");
    if (doc.isNull())
        return;

    QJsonObject root = doc.object();
    QJsonArray renamesArray = root["executableRenames"].toArray();

    m_executableRenames.clear();
    for (const QJsonValue& value : renamesArray) {
        QJsonObject renameObj = value.toObject();
        ExecutableRename rename;
        rename.originalName = renameObj["originalName"].toString();
        rename.customName = renameObj["customName"].toString();
        m_executableRenames.append(rename);
    }
}

bool AudioBridge::saveExecutableRenamesToFile(const QList<ExecutableRename>& entries)
{
    QString filePath = getExecutableRenamesFilePath();

    QJsonArray renamesArray;
    for (const ExecutableRename& rename : entries) {
        QJsonObject renameObj;
        renameObj["originalName"] = rename.originalName;
        renameObj["customName"] = rename.customName;
        renamesArray.append(renameObj);
    }

    QJsonObject root;
    root["executableRenames"] = renamesArray;

    QJsonDocument doc(root);
    return savePolicyFile(filePath, doc);
}

void AudioBridge::onApplicationAudioLevelChanged(const QString& appId, int level)
{
    m_applicationAudioLevels[appId] = level;

    // Find which application identity this session belongs to
    QString executableId;
    for (int i = 0; i < m_applicationModel->rowCount(); ++i) {
        QModelIndex index = m_applicationModel->index(i, 0);
        if (m_applicationModel->data(index, ApplicationModel::IdRole).toString() == appId) {
            executableId = m_applicationModel->data(index, ApplicationModel::ExecutableIdRole).toString();
            break;
        }
    }

    if (!executableId.isEmpty()) {
        updateSingleGroupAudioLevel(executableId);
    }

    emit applicationAudioLevelsChanged();
}

int AudioBridge::getApplicationAudioLevel(const QString& appId) const
{
    return m_applicationAudioLevels.value(appId, 0).toInt();
}

void AudioBridge::startApplicationAudioLevelMonitoring()
{
    AudioManager::instance()->startApplicationAudioLevelMonitoring();
}

void AudioBridge::stopApplicationAudioLevelMonitoring()
{
    AudioManager::instance()->stopApplicationAudioLevelMonitoring();
}

void AudioBridge::updateSingleGroupAudioLevel(const QString& executableId)
{
    int maxLevel = 0;
    int sessionCount = 0;

    for (int i = 0; i < m_applicationModel->rowCount(); ++i) {
        QModelIndex index = m_applicationModel->index(i, 0);
        if (m_applicationModel->data(index, ApplicationModel::ExecutableIdRole).toString() == executableId) {
            QString appId = m_applicationModel->data(index, ApplicationModel::IdRole).toString();
            int currentLevel = getApplicationAudioLevel(appId);
            maxLevel = qMax(maxLevel, currentLevel);
            sessionCount++;
        }
    }

    m_groupedApplicationModel->updateGroupAudioLevel(executableId, maxLevel);
}

bool AudioBridge::isApplicationLocked(const QString& originalName, int streamIndex) const
{
    for (const AppLock& lock : m_appLocks) {
        if (lock.originalName.compare(originalName, Qt::CaseInsensitive) == 0 &&
            lock.streamIndex == streamIndex) {
            return lock.isLocked;
        }
    }
    return false;
}

bool AudioBridge::setApplicationLocked(const QString& originalName, int streamIndex, bool locked)
{
    if (isApplicationLocked(originalName, streamIndex) == locked)
        return true;
    auto candidate = m_appLocks;
    candidate.removeIf([&](const AppLock& item) {
        return item.originalName.compare(originalName, Qt::CaseInsensitive) == 0 && item.streamIndex == streamIndex;
    });
    if (locked)
        candidate.append(AppLock{originalName, streamIndex, true});
    if (!saveAppLocksToFile(candidate))
        return false;
    m_appLocks = candidate;
    refreshApplicationDisplayNames(originalName, streamIndex);
    emit applicationLockChanged(originalName, streamIndex, locked);
    return true;
}

QString AudioBridge::getAppLocksFilePath() const
{
    QString appDataPath = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(appDataPath);
    return appDataPath + "/applocks.json";
}

void AudioBridge::loadAppLocksFromFile()
{
    QString filePath = getAppLocksFilePath();
    const QJsonDocument doc = JsonStore::load(filePath, "appLocks");
    if (doc.isNull())
        return;

    QJsonObject root = doc.object();
    QJsonArray locksArray = root["appLocks"].toArray();

    m_appLocks.clear();
    for (const QJsonValue& value : locksArray) {
        QJsonObject lockObj = value.toObject();
        AppLock lock;
        lock.originalName = lockObj["originalName"].toString();
        lock.streamIndex = lockObj["streamIndex"].toInt();
        lock.isLocked = lockObj["isLocked"].toBool();
        m_appLocks.append(lock);
    }
}

bool AudioBridge::saveAppLocksToFile(const QList<AppLock>& entries)
{
    QString filePath = getAppLocksFilePath();

    QJsonArray locksArray;
    for (const AppLock& lock : entries) {
        QJsonObject lockObj;
        lockObj["originalName"] = lock.originalName;
        lockObj["streamIndex"] = lock.streamIndex;
        lockObj["isLocked"] = lock.isLocked;
        locksArray.append(lockObj);
    }

    QJsonObject root;
    root["appLocks"] = locksArray;

    QJsonDocument doc(root);
    return savePolicyFile(filePath, doc);
}

void AudioBridge::loadDeviceRenamesFromFile()
{
    QString filePath = getDeviceRenamesFilePath();
    const QJsonDocument doc = JsonStore::load(filePath, "deviceRenames");
    if (doc.isNull())
        return;

    QJsonObject root = doc.object();
    QJsonArray renamesArray = root["deviceRenames"].toArray();

    m_deviceRenames.clear();
    for (const QJsonValue& value : renamesArray) {
        QJsonObject renameObj = value.toObject();
        DeviceRename rename;
        rename.originalName = renameObj["originalName"].toString();
        rename.customName = renameObj["customName"].toString();
        m_deviceRenames.append(rename);
    }
}

bool AudioBridge::saveDeviceRenamesToFile(const QList<DeviceRename>& entries)
{
    QString filePath = getDeviceRenamesFilePath();

    QJsonArray renamesArray;
    for (const DeviceRename& rename : entries) {
        QJsonObject renameObj;
        renameObj["originalName"] = rename.originalName;
        renameObj["customName"] = rename.customName;
        renamesArray.append(renameObj);
    }

    QJsonObject root;
    root["deviceRenames"] = renamesArray;

    QJsonDocument doc(root);
    return savePolicyFile(filePath, doc);
}

QString AudioBridge::getDeviceRenamesFilePath() const
{
    QString appDataPath = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(appDataPath);
    return appDataPath + "/devicerenames.json";
}

QString AudioBridge::getDisplayNameForDevice(const QString& deviceName) const
{
    for (const DeviceRename& rename : m_deviceRenames) {
        if (rename.originalName.compare(deviceName, Qt::CaseInsensitive) == 0) {
            return rename.customName;
        }
    }
    return deviceName;
}

bool AudioBridge::setCustomDeviceName(const QString& originalName, const QString& customName)
{
    if (getCustomDeviceName(originalName) == (customName.isEmpty() ? originalName : customName))
        return true;
    auto candidate = m_deviceRenames;
    candidate.removeIf([&](const DeviceRename& item) {
        return item.originalName.compare(originalName, Qt::CaseInsensitive) == 0;
    });
    if (!customName.isEmpty() && customName != originalName)
        candidate.append(DeviceRename{originalName, customName});
    if (!saveDeviceRenamesToFile(candidate))
        return false;
    m_deviceRenames = candidate;
    updateDeviceDisplayNames();
    emit deviceRenameUpdated();
    refreshDeviceModelData(originalName);
    return true;
}

QString AudioBridge::getCustomDeviceName(const QString& originalName) const
{
    for (const DeviceRename& rename : m_deviceRenames) {
        if (rename.originalName.compare(originalName, Qt::CaseInsensitive) == 0) {
            return rename.customName;
        }
    }
    return originalName;
}

void AudioBridge::updateDeviceDisplayNames()
{
    // Update output device display name
    QString newOutputName = "";
    if (m_isReady) {
        int defaultIndex = m_outputDeviceModel->getCurrentDefaultIndex();
        if (defaultIndex >= 0) {
            QString originalName = m_outputDeviceModel->getDeviceName(defaultIndex);
            newOutputName = getDisplayNameForDevice(originalName);
        }
    }

    if (m_outputDeviceDisplayName != newOutputName) {
        m_outputDeviceDisplayName = newOutputName;
        emit outputDeviceDisplayNameChanged();
    }

    // Update input device display name
    QString newInputName = "";
    if (m_isReady) {
        int defaultIndex = m_inputDeviceModel->getCurrentDefaultIndex();
        if (defaultIndex >= 0) {
            QString originalName = m_inputDeviceModel->getDeviceName(defaultIndex);
            newInputName = getDisplayNameForDevice(originalName);
        }
    }

    if (m_inputDeviceDisplayName != newInputName) {
        m_inputDeviceDisplayName = newInputName;
        emit inputDeviceDisplayNameChanged();
    }
}

void AudioBridge::refreshDeviceDisplayNames()
{
    updateDeviceDisplayNames();
}

void AudioBridge::refreshDeviceModelData(const QString& originalName)
{
    // Check output devices and emit dataChanged for matching devices
    for (int i = 0; i < m_outputDeviceModel->rowCount(); ++i) {
        QModelIndex index = m_outputDeviceModel->index(i, 0);
        QString deviceName = m_outputDeviceModel->data(index, FilteredDeviceModel::NameRole).toString();
        if (deviceName == originalName) {
            emit m_outputDeviceModel->dataChanged(index, index, {FilteredDeviceModel::NameRole});
        }
    }

    // Check input devices and emit dataChanged for matching devices
    for (int i = 0; i < m_inputDeviceModel->rowCount(); ++i) {
        QModelIndex index = m_inputDeviceModel->index(i, 0);
        QString deviceName = m_inputDeviceModel->data(index, FilteredDeviceModel::NameRole).toString();
        if (deviceName == originalName) {
            emit m_inputDeviceModel->dataChanged(index, index, {FilteredDeviceModel::NameRole});
        }
    }
}

void AudioBridge::loadDeviceIconsFromFile()
{
    QString filePath = getDeviceIconsFilePath();
    const QJsonDocument doc = JsonStore::load(filePath, "deviceIcons");
    if (doc.isNull())
        return;

    QJsonObject root = doc.object();
    QJsonArray iconsArray = root["deviceIcons"].toArray();

    m_deviceIcons.clear();
    for (const QJsonValue& value : iconsArray) {
        QJsonObject iconObj = value.toObject();
        DeviceIcon icon;
        icon.originalName = iconObj["originalName"].toString();
        icon.iconName = iconObj["iconName"].toString();
        m_deviceIcons.append(icon);
    }
}

bool AudioBridge::saveDeviceIconsToFile(const QList<DeviceIcon>& entries)
{
    QString filePath = getDeviceIconsFilePath();

    QJsonArray iconsArray;
    for (const DeviceIcon& icon : entries) {
        QJsonObject iconObj;
        iconObj["originalName"] = icon.originalName;
        iconObj["iconName"] = icon.iconName;
        iconsArray.append(iconObj);
    }

    QJsonObject root;
    root["deviceIcons"] = iconsArray;

    QJsonDocument doc(root);
    return savePolicyFile(filePath, doc);
}

QString AudioBridge::getDeviceIconsFilePath() const
{
    QString appDataPath = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(appDataPath);
    return appDataPath + "/deviceicons.json";
}

bool AudioBridge::setCustomDeviceIcon(const QString& originalName, const QString& iconName)
{
    if (getCustomDeviceIcon(originalName) == iconName)
        return true;
    auto candidate = m_deviceIcons;
    candidate.removeIf([&](const DeviceIcon& item) {
        return item.originalName.compare(originalName, Qt::CaseInsensitive) == 0;
    });
    if (!iconName.isEmpty())
        candidate.append(DeviceIcon{originalName, iconName});
    if (!saveDeviceIconsToFile(candidate))
        return false;
    m_deviceIcons = candidate;
    emit deviceIconUpdated();
    refreshDeviceModelData(originalName);
    return true;
}

QString AudioBridge::getCustomDeviceIcon(const QString& originalName) const
{
    for (const DeviceIcon& icon : m_deviceIcons) {
        if (icon.originalName.compare(originalName, Qt::CaseInsensitive) == 0) {
            return icon.iconName;
        }
    }
    return QString();
}

QString AudioBridge::getDisplayIconForDevice(const QString& deviceName, bool isInput) const
{
    // Check for custom icon first
    QString customIcon = getCustomDeviceIcon(deviceName);
    if (!customIcon.isEmpty()) {
        return QString("qrc:/icons/devices/%1.png").arg(customIcon);
    }

    // Get device description for better matching
    QString deviceDescription;

    // Search in both input and output models
    for (FilteredDeviceModel* model : {m_inputDeviceModel, m_outputDeviceModel}) {
        for (int i = 0; i < model->rowCount(); ++i) {
            QModelIndex index = model->index(i, 0);
            QString modelDeviceName = model->data(index, FilteredDeviceModel::NameRole).toString();
            if (modelDeviceName.compare(deviceName, Qt::CaseInsensitive) == 0) {
                deviceDescription = model->data(index, FilteredDeviceModel::DescriptionRole).toString();
                break;
            }
        }
        if (!deviceDescription.isEmpty()) break;
    }

    // Use description for icon matching
    QString searchText = deviceDescription.toLower();

    // Return icon based on description keywords
    QString iconName;
    if (searchText.contains("headset") && searchText.contains("microphone")) {
        iconName = "headset-mic";
    } else if (searchText.contains("headset")) {
        iconName = "headset";
    } else if (searchText.contains("headset") && searchText.contains("earphone")) {
        iconName = "headset-mic";
    } else if (searchText.contains("microphone")) {
        iconName = "microphone";
    } else if (searchText.contains("speaker")) {
        iconName = "speaker";
    } else {
        // Fallback to original logic if no description match
        iconName = isInput ? "microphone" : "speaker";
    }

    return QString("qrc:/icons/devices/%1.png").arg(iconName);
}

bool AudioBridge::canMuteInBackground(const QString& executableId) const
{
    return ApplicationIdentity::isPath(executableId);
}

bool AudioBridge::isApplicationMutedInBackground(const QString& executableId, const QString& executableName) const
{
    return m_windowFocusManager->isApplicationMutedInBackground(executableId, executableName);
}

bool AudioBridge::setApplicationMutedInBackground(const QString& executableId, const QString& executableName,
                                                  bool muted)
{
    if (!canMuteInBackground(executableId))
        return false;
    if (isApplicationMutedInBackground(executableId, executableName) == muted)
        return true;
    if (!reportPolicySaveResult(
            m_windowFocusManager->setApplicationMutedInBackground(executableId, executableName, muted)))
        return false;
    // Rule removal restores owned mute changes only after the removal is durable.
    applyBackgroundMute(executableId, !muted || m_windowFocusManager->isFocused(executableId));
    return true;
}

QString AudioBridge::getExecutablePath(const QString& executableId) const
{
    for (int i = 0; i < m_applicationModel->rowCount(); ++i) {
        const QModelIndex index = m_applicationModel->index(i, 0);
        if (m_applicationModel->data(index, ApplicationModel::ExecutableIdRole).toString() == executableId)
            return m_applicationModel->data(index, ApplicationModel::ExecutablePathRole).toString();
    }
    return {};
}

void AudioBridge::syncBackgroundMute(const QString& appId, bool muted, bool reportedMuted)
{
    if (const auto request = m_backgroundMutes.want(appId, muted, reportedMuted))
        AudioManager::instance()->setApplicationBackgroundMuteAsync(request->sessionId, request->muted, request->id);
}

void AudioBridge::reconcileBackgroundMute(const QString& appId)
{
    for (int i = 0; i < m_applicationModel->rowCount(); ++i) {
        const QModelIndex index = m_applicationModel->index(i, 0);
        if (m_applicationModel->data(index, ApplicationModel::IdRole).toString() != appId)
            continue;
        const QString executableId = m_applicationModel->data(index, ApplicationModel::ExecutableIdRole).toString();
        const QString executableName =
            m_applicationModel->data(index, ApplicationModel::ExecutableNameRole).toString();
        const bool rule = m_windowFocusManager->isApplicationMutedInBackground(executableId, executableName);
        syncBackgroundMute(appId, rule && !m_windowFocusManager->isFocused(executableId),
                           m_applicationModel->data(index, ApplicationModel::IsMutedRole).toBool());
        return;
    }
}

void AudioBridge::onApplicationBackgroundMuteFinished(const QString& appId, quint64 requestId, bool succeeded,
                                                      bool owned)
{
    constexpr int maxRetries = 3;
    constexpr int retryDelayMs = 500;
    const auto result = m_backgroundMutes.finish(appId, requestId, succeeded, owned);
    // Session instance IDs can contain local paths and user names; do not log them.
    if (result.ownershipChanged)
        LOG_INFO("AudioBridge", owned ? "Background mute applied to a session" : "Background mute restored a session");
    if (!result.latest || succeeded)
        return;
    if (result.failures > maxRetries) {
        LOG_WARN("AudioBridge", "Background mute request failed for a session; waiting for the next focus or "
                                "session change");
        return;
    }
    LOG_WARN("AudioBridge", QString("Background mute request failed for a session; retrying (attempt %1 of %2)")
                                .arg(result.failures)
                                .arg(maxRetries));
    QTimer::singleShot(retryDelayMs, this, [this, appId, requestId] {
        if (!m_backgroundMutes.canRetry(appId, requestId))
            return; // A newer request owns the retry budget.
        LOG_INFO("AudioBridge", "Background mute retrying a failed request");
        reconcileBackgroundMute(appId);
    });
}

QString AudioBridge::executableNameForId(const QString& executableId) const
{
    for (int i = 0; i < m_applicationModel->rowCount(); ++i) {
        const QModelIndex index = m_applicationModel->index(i, 0);
        if (m_applicationModel->data(index, ApplicationModel::ExecutableIdRole).toString() == executableId)
            return m_applicationModel->data(index, ApplicationModel::ExecutableNameRole).toString();
    }
    return {};
}

void AudioBridge::onApplicationFocusChanged(const QString& executableId, bool hasFocus)
{
    if (!m_windowFocusManager->isApplicationMutedInBackground(executableId, executableNameForId(executableId))) {
        return;
    }

    applyBackgroundMute(executableId, hasFocus);
}

void AudioBridge::applyBackgroundMute(const QString& executableId, bool hasFocus)
{
    // Find all sessions of this application identity
    for (int i = 0; i < m_applicationModel->rowCount(); ++i) {
        QModelIndex index = m_applicationModel->index(i, 0);
        if (!executableId.isEmpty()
            && m_applicationModel->data(index, ApplicationModel::ExecutableIdRole).toString() == executableId) {
            // The worker mutes only unmuted sessions and restores only those it muted.
            syncBackgroundMute(m_applicationModel->data(index, ApplicationModel::IdRole).toString(), !hasFocus,
                               m_applicationModel->data(index, ApplicationModel::IsMutedRole).toBool());
        }
    }
}

AudioDevice AudioBridge::getCurrentOutputDevice() const
{
    if (!m_isReady || !m_outputDeviceModel) {
        return AudioDevice();
    }

    int defaultIndex = m_outputDeviceModel->getCurrentDefaultIndex();
    if (defaultIndex < 0) {
        return AudioDevice();
    }

    QModelIndex modelIndex = m_outputDeviceModel->index(defaultIndex, 0);
    AudioDevice device;
    device.id = m_outputDeviceModel->data(modelIndex, FilteredDeviceModel::IdRole).toString();
    device.name = m_outputDeviceModel->data(modelIndex, FilteredDeviceModel::NameRole).toString();
    device.vendorId = m_outputDeviceModel->data(modelIndex, FilteredDeviceModel::VendorIdRole).toString();
    device.productId = m_outputDeviceModel->data(modelIndex, FilteredDeviceModel::ProductIdRole).toString();
    device.isDefault = true;
    device.isInput = false;

    return device;
}

AudioDevice AudioBridge::getCurrentInputDevice() const
{
    if (!m_isReady || !m_inputDeviceModel) {
        return AudioDevice();
    }

    int defaultIndex = m_inputDeviceModel->getCurrentDefaultIndex();
    if (defaultIndex < 0) {
        return AudioDevice();
    }

    QModelIndex modelIndex = m_inputDeviceModel->index(defaultIndex, 0);
    AudioDevice device;
    device.id = m_inputDeviceModel->data(modelIndex, FilteredDeviceModel::IdRole).toString();
    device.name = m_inputDeviceModel->data(modelIndex, FilteredDeviceModel::NameRole).toString();
    device.vendorId = m_inputDeviceModel->data(modelIndex, FilteredDeviceModel::VendorIdRole).toString();
    device.productId = m_inputDeviceModel->data(modelIndex, FilteredDeviceModel::ProductIdRole).toString();
    device.isDefault = true;
    device.isInput = true;

    return device;
}

bool AudioBridge::savePolicyFile(const QString& path, const QJsonDocument& document)
{
    return reportPolicySaveResult(JsonStore::save(path, document));
}

bool AudioBridge::reportPolicySaveResult(bool saved)
{
    if (!saved) {
        m_lastError = tr("Could not save audio settings. Check access to your user profile and available disk space.");
        emit lastErrorChanged();
        emit saveFailed(m_lastError);
        return false;
    }
    if (!m_lastError.isEmpty()) {
        m_lastError.clear();
        emit lastErrorChanged();
    }
    return true;
}
