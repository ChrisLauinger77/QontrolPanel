#pragma once
#include <QObject>
#include <QQmlEngine>
#include <QAbstractNativeEventFilter>
#include <QMap>
#include <QJsonArray>
#include <QJsonObject>
#include <Windows.h>

struct AppVolumeHotkey {
    // Application identity key, or a legacy executable basename that applies to
    // every installation without its own hotkey. Persisted as "executableName".
    QString executableName;
    QString ruleKey; // Normalized once on load or edit. Never serialized.
    QString displayName;
    int volumeUpKey = 0;
    int volumeUpModifiers = 0;
    int volumeDownKey = 0;
    int volumeDownModifiers = 0;
    int volumeStepSize = 0;
    int volumeUpHotkeyId = 0;
    int volumeDownHotkeyId = 0;
};

class KeyboardShortcutManager : public QObject, public QAbstractNativeEventFilter
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    Q_PROPERTY(bool globalShortcutsSuspended READ globalShortcutsSuspended WRITE setGlobalShortcutsSuspended NOTIFY globalShortcutsSuspendedChanged)
    Q_PROPERTY(QString lastError READ lastError NOTIFY lastErrorChanged)
    Q_PROPERTY(QJsonArray appVolumeHotkeys READ appVolumeHotkeysJson NOTIFY appVolumeHotkeysChanged)

public:
    static KeyboardShortcutManager* instance();
    static KeyboardShortcutManager* create(QQmlEngine *qmlEngine, QJSEngine *jsEngine);
    ~KeyboardShortcutManager() override;

    QString lastError() const;
    bool globalShortcutsSuspended() const;
    void setGlobalShortcutsSuspended(bool suspended);

    // Per-app volume hotkeys
    Q_INVOKABLE bool addAppVolumeHotkey(const QString &executableName, int volUpKey, int volUpMods, int volDownKey, int volDownMods, int volumeStepSize = 0, const QString &displayName = {});
    Q_INVOKABLE bool removeAppVolumeHotkey(const QString &executableName);
    bool hasAppVolumeHotkey(const QString &executableName) const;
    // Show a live executable path when available, otherwise the stored path key.
    Q_INVOKABLE QString appVolumeHotkeyPath(const QString &executableName, const QVariantMap &livePaths = {}) const;
    QJsonArray appVolumeHotkeysJson() const;

    // Native event filter to handle WM_HOTKEY messages
    bool nativeEventFilter(const QByteArray &eventType, void *message, qintptr *result) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

signals:
    void lastErrorChanged();
    void registrationFailed(const QString& message);
    void saveFailed(const QString& message);
    void panelToggleRequested();
    void globalShortcutsSuspendedChanged();
    void chatMixEnabledChanged(bool enabled);
    void chatMixNotificationRequested(QString message);
    void chatMixToggleRequested();
    void micMuteToggleRequested();
    void appVolumeHotkeyPressed(const QString& executableName, bool volumeUp, int volumeStepSize);
    void appVolumeHotkeysChanged();

private:
    explicit KeyboardShortcutManager(QObject *parent = nullptr);
    static KeyboardShortcutManager* m_instance;

    enum HotkeyId {
        HOTKEY_PANEL_TOGGLE = 1,
        HOTKEY_CHATMIX_TOGGLE = 2,
        HOTKEY_MIC_MUTE = 3
    };

    static const int APP_HOTKEY_BASE_ID = 100;

    int qtKeyToVirtualKey(int qtKey);
    UINT convertQtModifiers(int qtMods);
    bool m_globalShortcutsSuspended = false;

    HWND m_hwnd = nullptr;
    QMap<int, bool> m_registeredHotkeys;
    QMap<int, QPair<UINT, UINT>> m_bindings;
    // Keep the cause so an existing error follows the selected language.
    struct ErrorState {
        enum Kind { None, Registration, Save };
        Kind kind = None;
        DWORD code = ERROR_SUCCESS;
    };
    ErrorState m_lastError;
    bool m_registering = false;
    bool m_registrationQueued = false;
    QMap<int, QPair<int, int>> m_acceptedGlobalBindings;
    bool registerBinding(int id, UINT modifiers, UINT key);

    // Per-app volume hotkeys
    QList<AppVolumeHotkey> m_appVolumeHotkeys;
    int m_nextAppHotkeyId = APP_HOTKEY_BASE_ID;

    void syncGlobalShortcuts();
    void registerHotkeys();
    void unregisterHotkeys();

    void registerAppVolumeHotkeys();
    void unregisterAppVolumeHotkeys();
    void loadAppVolumeHotkeys();
    bool saveAppVolumeHotkeys(const QList<AppVolumeHotkey>& hotkeys);
    void reportAppVolumeHotkeysSaveFailure();
    QString getAppVolumeHotkeysFilePath() const;
};
