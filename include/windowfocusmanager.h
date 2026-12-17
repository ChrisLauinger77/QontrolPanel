#pragma once

#include <QObject>
#include <QMap>
#include <QSet>
#include <QString>
#include <Windows.h>

class WindowFocusManager : public QObject
{
    Q_OBJECT

public:
    explicit WindowFocusManager(QObject *parent = nullptr);
    ~WindowFocusManager();

    void startMonitoring();
    void stopMonitoring();

    // Rules resolve by application identity first, then by legacy executable basename.
    bool isApplicationMutedInBackground(const QString& executableId, const QString& executableName) const;
    bool setApplicationMutedInBackground(const QString& executableId, const QString& executableName, bool muted);

    bool isFocused(const QString& executableId) const
    {
        return !executableId.isEmpty() && m_currentFocusedApp == executableId;
    }

signals:
    void applicationFocusChanged(const QString& executableId, bool hasFocus);

private slots:
    void onApplicationFocusChanged(const QString& executableId, bool hasFocus);

private:
    static void CALLBACK WinEventProc(HWINEVENTHOOK hWinEventHook, DWORD event, HWND hwnd, LONG idObject, LONG idChild, DWORD dwEventThread, DWORD dwmsEventTime);
    static WindowFocusManager* s_instance;

    QString getApplicationIdFromHwnd(HWND hwnd);
    QString getApplicationIdFromPid(DWORD pid);

    void loadSettings();
    bool saveSettings(const QSet<QString>& applications);
    QString getSettingsFilePath() const;

    HWINEVENTHOOK m_winEventHook;
    // Identity or legacy basename keys. Identity keys prefixed with '!' are
    // installation-specific exceptions to a legacy basename rule.
    QSet<QString> m_backgroundMutedApps;
    QString m_currentFocusedApp;
    bool m_isMonitoring;
};
