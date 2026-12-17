#include "jsonstore.h"
#include "applicationidentity.h"
#include "windowfocusmanager.h"
#include <QStandardPaths>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QDebug>
#include <QFileInfo>
#include <QMetaObject>
#include <psapi.h>
#include "logmanager.h"

WindowFocusManager* WindowFocusManager::s_instance = nullptr;

WindowFocusManager::WindowFocusManager(QObject *parent)
    : QObject(parent)
    , m_winEventHook(nullptr)
    , m_isMonitoring(false)
{
    s_instance = this;
    loadSettings();
}

WindowFocusManager::~WindowFocusManager()
{
    stopMonitoring();
    s_instance = nullptr;
}

void WindowFocusManager::startMonitoring()
{
    if (m_isMonitoring) {
        return;
    }

    m_winEventHook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, NULL, WinEventProc, 0, 0,
                                     WINEVENT_OUTOFCONTEXT);

    if (m_winEventHook) {
        m_isMonitoring = true;
        QMetaObject::invokeMethod(
            this, [this] { onApplicationFocusChanged(getApplicationIdFromHwnd(GetForegroundWindow()), true); },
            Qt::QueuedConnection);
    } else {
        LOG_CRITICAL("WindowFocusManager",
                     "Failed to start window focus monitoring");
    }
}

void WindowFocusManager::stopMonitoring()
{
    if (m_winEventHook) {
        UnhookWinEvent(m_winEventHook);
        m_winEventHook = nullptr;
    }
    m_isMonitoring = false;
}

void CALLBACK WindowFocusManager::WinEventProc(HWINEVENTHOOK hWinEventHook, DWORD event, HWND hwnd, LONG idObject, LONG idChild, DWORD dwEventThread, DWORD dwmsEventTime)
{
    Q_UNUSED(hWinEventHook)
    Q_UNUSED(idObject)
    Q_UNUSED(idChild)
    Q_UNUSED(dwEventThread)
    Q_UNUSED(dwmsEventTime)

    if (!s_instance || event != EVENT_SYSTEM_FOREGROUND || !hwnd) {
        return;
    }

    QString executableId = s_instance->getApplicationIdFromHwnd(hwnd);

    // Emit signal asynchronously to main thread
    QMetaObject::invokeMethod(s_instance, "onApplicationFocusChanged", Qt::QueuedConnection,
                              Q_ARG(QString, executableId), Q_ARG(bool, true));
}

QString WindowFocusManager::getApplicationIdFromHwnd(HWND hwnd)
{
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    return getApplicationIdFromPid(pid);
}

QString WindowFocusManager::getApplicationIdFromPid(DWORD pid)
{
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process)
        return {};
    wchar_t path[32768]{};
    DWORD length = 32768;
    const bool success = QueryFullProcessImageNameW(process, 0, path, &length);
    CloseHandle(process);
    return success ? ApplicationIdentity::normalizePath(QString::fromWCharArray(path, length)) : QString{};
}

void WindowFocusManager::onApplicationFocusChanged(const QString& executableId, bool hasFocus)
{
    if (!hasFocus)
        return;
    const QString key = executableId;
    if (m_currentFocusedApp == key)
        return;
    const QString previous = m_currentFocusedApp;
    m_currentFocusedApp = key;
    if (!previous.isEmpty())
        emit applicationFocusChanged(previous, false);
    emit applicationFocusChanged(key, true);
}

bool WindowFocusManager::isApplicationMutedInBackground(const QString& executableId, const QString& executableName) const
{
    // Focus is tracked by executable path. Without one, a muted session could never
    // be restored by focusing it, so the rule does not apply.
    if (!ApplicationIdentity::isPath(executableId) || m_backgroundMutedApps.contains("!" + executableId))
        return false;
    return !ApplicationIdentity::resolveRuleKey(executableId, executableName, [this](const QString& key) {
        return m_backgroundMutedApps.contains(key);
    }).isEmpty();
}

bool WindowFocusManager::setApplicationMutedInBackground(const QString& executableId, const QString& executableName,
                                                         bool muted)
{
    if (!ApplicationIdentity::isPath(executableId))
        return false;
    if (isApplicationMutedInBackground(executableId, executableName) == muted)
        return true;
    // Only this installation changes. A legacy basename rule keeps applying to
    // other installations, so disabling it here records an exception instead.
    auto candidate = m_backgroundMutedApps;
    candidate.remove(executableId);
    candidate.remove("!" + executableId);
    const QString legacy = ApplicationIdentity::legacyKey(executableName);
    const bool legacyMuted = !ApplicationIdentity::isIdentity(legacy) && candidate.contains(legacy);
    if (muted && !legacyMuted)
        candidate.insert(executableId);
    else if (!muted && legacyMuted)
        candidate.insert("!" + executableId);
    if (!saveSettings(candidate))
        return false;
    m_backgroundMutedApps = candidate;
    return true;
}

void WindowFocusManager::loadSettings()
{
    QString filePath = getSettingsFilePath();
    const QJsonDocument doc = JsonStore::load(filePath, "backgroundMutedApps");
    if (doc.isNull())
        return;

    QJsonObject root = doc.object();
    QJsonArray mutedAppsArray = root["backgroundMutedApps"].toArray();

    m_backgroundMutedApps.clear();
    for (const QJsonValue& value : mutedAppsArray) {
        const QString entry = value.toString().trimmed();
        const bool exception = entry.startsWith('!');
        const QString key = ApplicationIdentity::storedKey(exception ? entry.mid(1) : entry);
        m_backgroundMutedApps.remove(exception ? key : "!" + key);
        m_backgroundMutedApps.insert(exception ? "!" + key : key);
    }
}

bool WindowFocusManager::saveSettings(const QSet<QString>& applications)
{
    QString filePath = getSettingsFilePath();

    QJsonArray mutedAppsArray;
    for (const QString& app : applications) {
        mutedAppsArray.append(app);
    }

    QJsonObject root;
    root["backgroundMutedApps"] = mutedAppsArray;

    QJsonDocument doc(root);
    return JsonStore::save(filePath, doc);
}

QString WindowFocusManager::getSettingsFilePath() const
{
    QString appDataPath = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(appDataPath);
    return appDataPath + "/backgroundmute.json";
}
