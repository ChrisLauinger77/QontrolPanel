#include <QtTest>
#include <QDir>
#include <QColor>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QKeyEvent>
#include <QQuickItem>
#include <QQuickWindow>
#include <QScopeGuard>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTranslator>
#include <memory>
#include <windows.h>
#include "usersettings.h"
#include "applicationidentity.h"

namespace {
constexpr auto Module = "ChrisLauinger77.QontrolPanel";
QUrl sourceUrl(const QString& path)
{
    return QUrl::fromLocalFile(QStringLiteral(QONTROLPANEL_SOURCE_DIR "/") + path);
}

std::unique_ptr<QQmlEngine> createEngine()
{
    auto engine = std::make_unique<QQmlEngine>();
    // Preserve Qt's runtime/environment paths, which can differ from QLibraryInfo
    // when DLLs are copied beside the test executable. Exclude the app's generated
    // module, whose resources are embedded only in QontrolPanel.exe.
    auto importPaths = engine->importPathList();
    importPaths.removeIf([](const QString& path) {
        const auto directory = path.startsWith("qrc:/") ? path.mid(3) : path;
        return QFileInfo::exists(directory + "/ChrisLauinger77/QontrolPanel/qmldir");
    });
    engine->setImportPathList(importPaths);
    return engine;
}

QObject* findObject(QObject* root, const char* property, const QVariant& value)
{
    for (auto* child : root->findChildren<QObject*>()) {
        if (child->property(property) == value)
            return child;
    }
    return nullptr;
}

QQuickItem* findVisualItem(QQuickItem* root, const QString& objectName)
{
    if (!root)
        return nullptr;
    if (root->objectName() == objectName)
        return root;
    // Repeater delegates belong to the visual parent, which can differ from
    // their QObject owner. Traverse the items shown by the actual pane.
    for (auto* child : root->childItems()) {
        if (auto* match = findVisualItem(child, objectName))
            return match;
    }
    return nullptr;
}

QObject* editor(QObject* pane, const QString& title, const char* property)
{
    auto* card = findObject(pane, "title", title);
    if (!card)
        return nullptr;
    if (card->metaObject()->indexOfProperty(property) >= 0)
        return card;
    for (auto* child : card->findChildren<QObject*>()) {
        if (qobject_cast<QQuickItem*>(child) && child->metaObject()->indexOfProperty(property) >= 0)
            return child;
    }
    return nullptr;
}

bool edit(QObject* control, const char* property, const QVariant& value, const QByteArray& signal)
{
    if (signal == "clicked") {
        auto* button = control;
        if (button->metaObject()->indexOfMethod("click()") < 0) {
            button = nullptr;
            for (auto* child : control->findChildren<QObject*>()) {
                if (child->metaObject()->indexOfMethod("click()") >= 0) {
                    button = child;
                    break;
                }
            }
        }
        return button && QMetaObject::invokeMethod(button, "click");
    }
    if (!control->setProperty(property, value))
        return false;
    if (signal == "activated")
        return QMetaObject::invokeMethod(control, signal.constData(), Q_ARG(int, value.toInt()));
    return QMetaObject::invokeMethod(control, signal.constData());
}
}

// Exercise the production path lookup without registering native shortcuts.
class ShortcutFixture : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString lastError MEMBER lastError CONSTANT)
    Q_PROPERTY(bool globalShortcutsSuspended MEMBER suspended)
    Q_PROPERTY(QVariantList appVolumeHotkeys MEMBER hotkeys NOTIFY hotkeysChanged)

public:
    Q_INVOKABLE QString appVolumeHotkeyPath(const QString& key, const QVariantMap& livePaths = {}) const
    {
        return ApplicationIdentity::displayPath(key, livePaths);
    }

signals:
    void hotkeysChanged();

private:
    QString lastError;
    bool suspended = false;
    QVariantList hotkeys;
};

class SettingsUiTests : public QObject
{
    Q_OBJECT
    QTemporaryDir m_preferences;
    QString m_preferencesPath;
    std::unique_ptr<QQmlEngine> m_engine;
    std::unique_ptr<QQuickWindow> m_window;
    std::unique_ptr<QObject> m_pane;
    int m_audioType = -1;
    int m_mediaType = -1;
    int m_headsetType = -1;

    QObject* loadPane(const QString& name)
    {
        m_window = std::make_unique<QQuickWindow>();
        m_window->resize(1100, 1000);
        m_engine = createEngine();
        QQmlComponent component(m_engine.get(), sourceUrl("qml/SettingsPane/" + name + ".qml"));
        if (component.isError())
            qWarning().noquote() << component.errorString();
        m_pane.reset(component.create());
        if (auto* item = qobject_cast<QQuickItem*>(m_pane.get())) {
            item->setParentItem(m_window->contentItem());
            item->setSize(m_window->size());
        }
        m_window->show();
        QCoreApplication::processEvents();
        return m_pane.get();
    }

    QObject* loadMediaFlyout()
    {
        m_window = std::make_unique<QQuickWindow>();
        m_window->resize(360, 220);
        m_engine = createEngine();
        QQmlComponent component(m_engine.get(), sourceUrl("qml/MediaFlyoutContent.qml"));
        if (component.isError())
            qWarning().noquote() << component.errorString();
        m_pane.reset(component.create());
        if (auto* item = qobject_cast<QQuickItem*>(m_pane.get())) {
            item->setParentItem(m_window->contentItem());
            item->setSize(m_window->size());
        }
        m_window->show();
        QCoreApplication::processEvents();
        return m_pane.get();
    }

    HANDLE lockPreferences()
    {
        return CreateFileW(reinterpret_cast<LPCWSTR>(m_preferencesPath.utf16()), GENERIC_READ,
                           FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    }

    QObject* audio() { return m_engine->singletonInstance<QObject*>(m_audioType); }
    QObject* media() { return m_engine->singletonInstance<QObject*>(m_mediaType); }

    void publishMediaInfo()
    {
        QVERIFY(QMetaObject::invokeMethod(media(), "mediaInfoChanged"));
        QCoreApplication::processEvents();
    }

private slots:
    void initTestCase()
    {
        QVERIFY(m_preferences.isValid());
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_preferences.path());
        QSettings::setPath(QSettings::IniFormat, QSettings::SystemScope, m_preferences.path());
        QSettings settings(QSettings::IniFormat, QSettings::UserScope, "ChrisLauinger77", "QontrolPanel");
        settings.setValue("chatMixEnabled", false);
        settings.setValue("mediaOverlayPosition", 8);
        settings.setValue("headsetcontrolLightColor", "#12345678");
        settings.setValue("headsetcontrolInactiveTime", 255);
        settings.sync();
        QCOMPARE(settings.status(), QSettings::NoError);
        QVERIFY(!settings.contains("panelAnimationsEnabled"));
        QVERIFY(!settings.contains("trayDoubleClickOpensSettings"));
        m_preferencesPath = settings.fileName();
        QCOMPARE(UserSettings::instance()->mediaOverlayPosition(), 7);
        QCOMPARE(UserSettings::instance()->iconStyle(), 3);
        QVERIFY(UserSettings::instance()->panelAnimationsEnabled());
        QVERIFY(UserSettings::instance()->trayDoubleClickOpensSettings());
        QCOMPARE(UserSettings::instance()->headsetcontrolBluetoothCallVolume(), -1);
        QCOMPARE(UserSettings::instance()->headsetcontrolBluetoothWhenPoweredOn(), -1);
        QCOMPARE(UserSettings::instance()->headsetcontrolMicMuteLedBrightness(), -1);
        QCOMPARE(UserSettings::instance()->headsetcontrolVolumeLimiter(), -1);
        QCOMPARE(UserSettings::instance()->headsetcontrolNoiseFilter(), -1);
        QCOMPARE(UserSettings::instance()->headsetcontrolMicVolume(), -1);
        QCOMPARE(UserSettings::instance()->headsetcontrolHeadsetVolume(), -1);
        QVERIFY(!settings.contains("headsetcontrolSidetone"));
        QCOMPARE(UserSettings::instance()->headsetcontrolSidetone(), 0);
        QCOMPARE(UserSettings::instance()->headsetcontrolAnc(), -1);
        QCOMPARE(UserSettings::instance()->headsetcontrolAncStartupMode(), -1);
        QCOMPARE(UserSettings::instance()->headsetcontrolAncButtonModes(), -1);
        QCOMPARE(UserSettings::instance()->headsetcontrolLightColor(), QString("#ffffff"));
        QCOMPARE(UserSettings::instance()->headsetcontrolInactiveTime(), 255);
        qmlRegisterSingletonType<UserSettings>(Module, 1, 0, "UserSettings", UserSettings::create);
        for (const auto* name : {"Card", "CustomScrollView", "CustomComboBox", "LabeledSwitch", "NFSlider"})
            qmlRegisterType(sourceUrl("qml/Common/" + QString::fromLatin1(name) + ".qml"), Module, 1, 0, name);
        qmlRegisterSingletonType<ShortcutFixture>(Module, 1, 0, "KeyboardShortcutManager",
            [](QQmlEngine*, QJSEngine*) -> QObject* { return new ShortcutFixture; });
        for (const auto* name : {"Constants", "Utils", "StartupShortcutBridge", "Updater"})
            qmlRegisterSingletonType(sourceUrl("tests/qml/SettingsUiStubs.qml"), Module, 1, 0, name);
        qmlRegisterSingletonType(sourceUrl("qml/Singletons/Context.qml"), Module, 1, 0, "Context");
        qmlRegisterSingletonType(sourceUrl("qml/Singletons/HeadsetBattery.qml"), Module, 1, 0, "HeadsetBattery");
        m_headsetType = qmlRegisterSingletonType(sourceUrl("tests/qml/SettingsUiStubs.qml"), Module, 1, 0, "HeadsetControlBridge");
        m_audioType = qmlRegisterSingletonType(sourceUrl("tests/qml/SettingsUiStubs.qml"), Module, 1, 0, "AudioBridge");
        m_mediaType = qmlRegisterSingletonType(sourceUrl("tests/qml/SettingsUiStubs.qml"), Module, 1, 0, "MediaSessionBridge");
    }

    void init()
    {
        auto* settings = UserSettings::instance();
        settings->setActivateChatmix(true);
        settings->setChatMixEnabled(true);
        settings->setChatMixValue(50);
        settings->setEnableMediaOverlay(true);
        settings->setRememberApplicationVolumes(false);
    }

    void cleanup()
    {
        m_pane.reset();
        m_engine.reset();
        m_window.reset();
    }

    void headsetTitleFollowsLanguageAndKeepsDeviceNames()
    {
        auto* pane = loadPane("HeadsetControlPane");
        QVERIFY(pane);
        auto* title = pane->findChild<QObject*>("headsetTitle");
        QVERIFY(title);
        QCOMPARE(title->property("text").toString(), QString("HeadsetControl Test device"));
        QTranslator translator;
        QVERIFY(translator.load(QCoreApplication::applicationDirPath() + "/i18n/QontrolPanel_ko.qm"));
        const auto removeTranslator = qScopeGuard([&] { QCoreApplication::removeTranslator(&translator); });
        QVERIFY(QCoreApplication::installTranslator(&translator));
        m_engine->retranslate();
        QCOMPARE(title->property("text").toString(), QStringLiteral("HeadsetControl \uD14C\uC2A4\uD2B8 \uC7A5\uCE58"));

        auto* headset = m_engine->singletonInstance<QObject*>(m_headsetType);
        const QString deviceName = "Real headset product name";
        QVERIFY(headset->setProperty("displayName", deviceName));
        QCOMPARE(title->property("text").toString(), deviceName);
        QVERIFY(headset->setProperty("testModeEnabled", false));
        QCOMPARE(title->property("text").toString(), deviceName);
        QVERIFY(QCoreApplication::removeTranslator(&translator));
        m_engine->retranslate();
        QCOMPARE(title->property("text").toString(), deviceName);
        QVERIFY(headset->setProperty("displayName", "HeadsetControl Test device"));
        QVERIFY(headset->setProperty("testModeEnabled", true));
        QCOMPARE(title->property("text").toString(), QString("HeadsetControl Test device"));
    }

    void testHeadsetProfileUsesExplicitIds()
    {
        auto* pane = loadPane("HeadsetControlPane");
        QVERIFY(pane);
        auto* selector = editor(pane, "Test headset profile", "currentIndex");
        QVERIFY(selector);
        auto* headset = m_engine->singletonInstance<QObject*>(m_headsetType);
        QVERIFY(headset->setProperty("testProfile", 3));
        QCOMPARE(selector->property("count").toInt(), 12);
        QCOMPARE(selector->property("currentIndex").toInt(), 2);
        QCOMPARE(selector->property("currentValue").toInt(), 3);
        QVERIFY(edit(selector, "currentIndex", 8, "activated"));
        QCOMPARE(headset->property("testProfile").toInt(), 9);
        QCOMPARE(selector->property("currentValue").toInt(), 9);
        QCOMPARE(selector->property("currentText").toString(), QString("9 - Battery only"));
        QVERIFY(edit(selector, "currentIndex", 9, "activated"));
        QCOMPARE(headset->property("testProfile").toInt(), 10);
        QCOMPARE(selector->property("currentValue").toInt(), 10);
        QCOMPARE(selector->property("currentText").toString(), QString("10 - Limited capabilities"));
        QVERIFY(edit(selector, "currentIndex", 7, "activated"));
        QCOMPARE(headset->property("testProfile").toInt(), 8);
        QCOMPARE(selector->property("currentText").toString(), QString("8 - Charging, level unknown"));
        // External bridge updates keep the selection in sync.
        QVERIFY(headset->setProperty("testProfile", 7));
        QCOMPARE(selector->property("currentIndex").toInt(), 6);
        QVERIFY(headset->setProperty("testProfile", 9));
        QCOMPARE(selector->property("currentIndex").toInt(), 8);
        QVERIFY(headset->setProperty("testProfile", 10));
        QCOMPARE(selector->property("currentIndex").toInt(), 9);
        for (int profile : {11, 12}) {
            QVERIFY(edit(selector, "currentIndex", profile - 1, "activated"));
            QCOMPARE(headset->property("testProfile").toInt(), profile);
            QCOMPARE(selector->property("currentValue").toInt(), profile);
        }
        QVERIFY(edit(selector, "currentIndex", 0, "activated"));
        QCOMPARE(headset->property("testProfile").toInt(), 1);
    }

    void equalizerSlidersUseDeviceLayoutAndCommitOnRelease()
    {
        auto* settings = UserSettings::instance();
        settings->setHeadsetcontrolEqualizers({});
        auto* pane = loadPane("HeadsetControlPane");
        QVERIFY(pane);
        auto* headset = m_engine->singletonInstance<QObject*>(m_headsetType);
        QVERIFY(headset->setProperty("hasEqualizerCapability", true));
        QVERIFY(QMetaObject::invokeMethod(headset, "setCustomEqualizerEnabled", Q_ARG(QVariant, true)));
        auto* slider = findVisualItem(qobject_cast<QQuickItem*>(pane), "equalizerBand0");
        QVERIFY(slider);
        QCOMPARE(slider->property("from").toDouble(), -12.0);
        QCOMPARE(slider->property("to").toDouble(), 12.0);
        QCOMPARE(slider->property("stepSize").toDouble(), 0.5);
        QVERIFY(findVisualItem(qobject_cast<QQuickItem*>(pane), "equalizerBand9"));
        QVERIFY(!findVisualItem(qobject_cast<QQuickItem*>(pane), "equalizerBand10"));
        QVERIFY(slider->setProperty("pressed", true));
        QVERIFY(slider->setProperty("value", 2.5));
        QVERIFY(QMetaObject::invokeMethod(slider, "moved"));
        QCOMPARE(headset->property("equalizerWriteCount").toInt(), 0);
        QVERIFY(slider->setProperty("pressed", false));
        QCOMPARE(headset->property("equalizerWriteCount").toInt(), 1);
        QCOMPARE(settings->headsetcontrolEqualizers().value(headset->property("activeDeviceKey").toString())
                     .toMap().value("bands").toList().at(0).toDouble(), 2.5);
        QSignalSpy failed(settings, &UserSettings::saveFailed);
        {
            const HANDLE lock = lockPreferences();
            QVERIFY(lock != INVALID_HANDLE_VALUE);
            const auto unlock = qScopeGuard([&] { CloseHandle(lock); });
            QVERIFY(slider->setProperty("value", 3.0));
            QVERIFY(QMetaObject::invokeMethod(slider, "moved"));
            QCOMPARE(failed.size(), 1);
            QCOMPARE(slider->property("value").toDouble(), 2.5);
            QCOMPARE(headset->property("equalizerWriteCount").toInt(), 1);
        }
    }

    void batteryTimeUsesSharedFormatter()
    {
        auto* pane = loadPane("HeadsetControlPane");
        QVERIFY(pane);
        auto* card = findObject(pane, "title", "Device battery");
        QVERIFY(card);
        QVERIFY(findObject(card, "text", "50%"));
        auto* headset = m_engine->singletonInstance<QObject*>(m_headsetType);
        QVERIFY(headset->setProperty("batteryStatus", "BATTERY_CHARGING"));
        QVERIFY(headset->setProperty("timeToFullMinutes", 60));
        QTRY_VERIFY(findObject(card, "text", "50% (about 1 h to full)"));
        QVERIFY(headset->setProperty("timeToFullMinutes", 45));
        QTRY_VERIFY(findObject(card, "text", "50% (about 45 min to full)"));
        QVERIFY(headset->setProperty("timeToEmptyMinutes", 302));
        QVERIFY(headset->setProperty("batteryStatus", "BATTERY_AVAILABLE"));
        QTRY_VERIFY(findObject(card, "text", "50% (about 5 h left)"));
        QVERIFY(headset->setProperty("timeToEmptyMinutes", -1));
        QTRY_VERIFY(findObject(card, "text", "50%")); // Do not display a charging estimate while discharging.
        QVERIFY(headset->setProperty("timeToEmptyMinutes", 720));
        QTRY_VERIFY(findObject(card, "text", "50% (about 12 h left)"));
        QVERIFY(headset->setProperty("timeToEmptyMinutes", -1));
        // Never show an unknown level as -1%.
        QVERIFY(headset->setProperty("timeToFullMinutes", -1));
        QVERIFY(headset->setProperty("batteryLevel", -1));
        QVERIFY(headset->setProperty("batteryStatus", "BATTERY_CHARGING"));
        QTRY_VERIFY(findObject(card, "text", "Charging"));
        QVERIFY(headset->setProperty("batteryStatus", "BATTERY_TIMEOUT"));
        QTRY_VERIFY(findObject(card, "text", "Battery level unknown"));
        QVERIFY(headset->setProperty("batteryLevel", 50));
        QVERIFY(headset->setProperty("batteryStatus", "BATTERY_UNAVAILABLE"));
        QTRY_VERIFY(!card->property("visible").toBool());
        QVERIFY(headset->setProperty("anyDeviceFound", false));
        QTRY_VERIFY(!card->property("visible").toBool());
    }

    void microphoneStatusShowsLastReading_data()
    {
        QTest::addColumn<QString>("title");
        QTest::addColumn<QByteArray>("property");
        QTest::addColumn<QString>("zeroText");
        QTest::addColumn<QString>("oneText");
        QTest::newRow("mute") << QString("Microphone mute (last reading)") << QByteArray("micMuted")
            << QString("Unmuted") << QString("Muted");
        QTest::newRow("attachment") << QString("Boom mic (last reading)") << QByteArray("micAttached")
            << QString("Detached") << QString("Attached");
    }

    void microphoneStatusShowsLastReading()
    {
        QFETCH(QString, title); QFETCH(QByteArray, property);
        QFETCH(QString, zeroText); QFETCH(QString, oneText);
        auto* pane = loadPane("HeadsetControlPane");
        QVERIFY(pane);
        auto* card = findObject(pane, "title", title);
        QVERIFY(card);
        QVERIFY(!card->property("visible").toBool()); // Unknown/unsupported values do not imply unmuted or detached.
        QCOMPARE(card->property("description").toString(), QString("Updates at the headset fetch rate."));
        auto* headset = m_engine->singletonInstance<QObject*>(m_headsetType);
        QVERIFY(headset->setProperty(property.constData(), 0));
        QTRY_VERIFY(card->property("visible").toBool());
        auto* zero = findObject(card, "text", zeroText);
        QVERIFY(zero && zero->property("visible").toBool());
        QVERIFY(headset->setProperty(property.constData(), 1));
        auto* one = findObject(card, "text", oneText);
        QVERIFY(one && one->property("visible").toBool());
        QVERIFY(headset->setProperty(property.constData(), -1));
        QTRY_VERIFY(!card->property("visible").toBool());
        QVERIFY(headset->setProperty(property.constData(), 1));
        QTRY_VERIFY(card->property("visible").toBool());
        QVERIFY(headset->setProperty("anyDeviceFound", false));
        QTRY_VERIFY(!card->property("visible").toBool());
    }

    void sidetoneControlsFollowDeviceWithoutWriting()
    {
        auto* settings = UserSettings::instance();
        settings->setHeadsetcontrolSidetoneSwitches({});
        settings->setHeadsetcontrolSidetone(37);
        auto* pane = loadPane("HeadsetControlPane");
        QVERIFY(pane);
        auto* slider = editor(pane, "Sidetone", "value");
        auto* toggle = editor(pane, "Sidetone", "checked");
        QVERIFY(slider && toggle);
        auto* headset = m_engine->singletonInstance<QObject*>(m_headsetType);
        QVERIFY(slider->property("visible").toBool());
        QVERIFY(!toggle->property("visible").toBool());
        QVERIFY(headset->setProperty("sidetoneMode", "OnOff"));
        QVERIFY(!slider->property("visible").toBool());
        QVERIFY(toggle->property("visible").toBool());
        QVERIFY(toggle->property("checked").toBool()); // Legacy positive level
        QVERIFY(headset->setProperty("sidetoneLevel", 0));
        QVERIFY(!toggle->property("checked").toBool());
        QVERIFY(headset->setProperty("sidetoneLevel", -1));
        QVERIFY(toggle->property("checked").toBool());
        QVERIFY(headset->setProperty("hasSidetoneCapability", false));
        QVERIFY(!toggle->property("visible").toBool());
        QVERIFY(!slider->property("visible").toBool());
        QVERIFY(headset->setProperty("hasSidetoneCapability", true));
        QCOMPARE(headset->property("sidetoneWriteCount").toInt(), 0);

        QVERIFY(headset->setProperty("deferSidetoneWrites", true));
        QVERIFY(edit(toggle, "checked", false, "clicked"));
        QCOMPARE(headset->property("pendingSidetoneLevel").toInt(), 0);
        QVERIFY(headset->setProperty("pendingSidetoneLevel", -1));
        QVERIFY(!toggle->property("checked").toBool());
        const auto key = headset->property("activeDeviceKey").toString();
        QVERIFY(headset->setProperty("activeDeviceKey", "1234:abcd:Other"));
        QVERIFY(toggle->property("checked").toBool());
        QVERIFY(headset->setProperty("activeDeviceKey", key));
        QVERIFY(!toggle->property("checked").toBool());
        QVERIFY(edit(toggle, "checked", true, "clicked"));
        QCOMPARE(headset->property("pendingSidetoneLevel").toInt(), 128);
        QCOMPARE(settings->headsetcontrolSidetone(), 37);
        QVERIFY(headset->setProperty("pendingSidetoneLevel", -1));
        QVERIFY(headset->setProperty("sidetoneMode", "Unknown"));
        QVERIFY(!toggle->property("visible").toBool());
        QVERIFY(slider->property("visible").toBool());
        QCOMPARE(slider->property("value").toInt(), 37);
        QCOMPARE(headset->property("sidetoneWriteCount").toInt(), 2);
        QVERIFY(edit(slider, "value", 57, "wheelChanged"));
        QCOMPARE(headset->property("pendingSidetoneLevel").toInt(), 57);
        QCOMPARE(settings->headsetcontrolSidetone(), 57);
    }

    void sidetoneSwitchAcceptsClickWithoutPress()
    {
        auto* settings = UserSettings::instance();
        settings->setHeadsetcontrolSidetoneSwitches({});
        settings->setHeadsetcontrolSidetone(0);
        auto* pane = loadPane("HeadsetControlPane");
        QVERIFY(pane);
        auto* toggle = editor(pane, "Sidetone", "checked");
        QVERIFY(toggle);
        auto* headset = m_engine->singletonInstance<QObject*>(m_headsetType);
        QVERIFY(headset->setProperty("sidetoneMode", "OnOff"));
        QVERIFY(headset->setProperty("deferSidetoneWrites", true));
        QVERIFY(!toggle->property("checked").toBool());
        QVERIFY(toggle->setProperty("checked", true));
        QVERIFY(QMetaObject::invokeMethod(toggle, "clicked"));
        QCOMPARE(headset->property("pendingSidetoneLevel").toInt(), 128);
        QCOMPARE(headset->property("sidetoneWriteCount").toInt(), 1);
        QVERIFY(toggle->setProperty("pressedGeneration", 1.0));
        QVERIFY(headset->setProperty("sidetoneGeneration", 2));
        QVERIFY(toggle->setProperty("checked", false));
        QVERIFY(QMetaObject::invokeMethod(toggle, "clicked"));
        QCOMPARE(headset->property("sidetoneWriteCount").toInt(), 1);
        QCOMPARE(toggle->property("pressedGeneration").toDouble(), -1.0);
        QVERIFY(toggle->setProperty("checked", false));
        QVERIFY(QMetaObject::invokeMethod(toggle, "clicked"));
        QCOMPARE(headset->property("pendingSidetoneLevel").toInt(), 0);
        QCOMPARE(headset->property("sidetoneWriteCount").toInt(), 2);
    }

    void sidetoneSliderFollowsReadbackAndAcceptsAnEdit()
    {
        auto* settings = UserSettings::instance();
        settings->setHeadsetcontrolSidetone(0);
        auto* pane = loadPane("HeadsetControlPane");
        QVERIFY(pane);
        auto* slider = editor(pane, "Sidetone", "value");
        QVERIFY(slider);
        auto* headset = m_engine->singletonInstance<QObject*>(m_headsetType);
        QVERIFY(headset->setProperty("sidetoneLevel", 85));
        QTRY_COMPARE(slider->property("value").toInt(), 85);
        QVERIFY(headset->setProperty("sidetoneLevel", 64));
        QTRY_COMPARE(slider->property("value").toInt(), 64);
        // Editing to the already-saved value still sends a command to the bridge.
        QVERIFY(edit(slider, "value", 0, "wheelChanged"));
        QCOMPARE(headset->property("sidetoneWriteCount").toInt(), 1);
        QCOMPARE(headset->property("sidetoneLevel").toInt(), 0);
        QTRY_COMPARE(slider->property("value").toInt(), 0);
        QVERIFY(headset->setProperty("sidetoneLevel", -1));
        settings->setHeadsetcontrolSidetone(40);
        QTRY_COMPARE(slider->property("value").toInt(), 40);
    }

    void sidetoneWheelEditsAccumulateWhileRepliesAreDelayed()
    {
        UserSettings::instance()->setHeadsetcontrolSidetone(64);
        auto* pane = loadPane("HeadsetControlPane");
        QVERIFY(pane);
        auto* slider = editor(pane, "Sidetone", "value");
        QVERIFY(slider);
        auto* headset = m_engine->singletonInstance<QObject*>(m_headsetType);
        QVERIFY(headset->setProperty("sidetoneLevel", 64));
        QVERIFY(headset->setProperty("deferSidetoneWrites", true));
        for (int expected = 65; expected <= 69; ++expected) {
            QVERIFY(edit(slider, "value", slider->property("value").toInt() + 1, "wheelChanged"));
            QCOMPARE(slider->property("value").toInt(), expected);
        }
        QCOMPARE(headset->property("sidetoneWriteCount").toInt(), 5);
        QCOMPARE(UserSettings::instance()->headsetcontrolSidetone(), 69);
        QVERIFY(headset->setProperty("sidetoneLevel", 65)); // An earlier reply arrives.
        QCOMPARE(slider->property("value").toInt(), 69);
        QVERIFY(headset->setProperty("sidetoneLevel", 69));
        QVERIFY(headset->setProperty("pendingSidetoneLevel", -1));
        QCOMPARE(slider->property("value").toInt(), 69);
        QVERIFY(headset->setProperty("sidetoneLevel", 85)); // Later external update.
        QCOMPARE(slider->property("value").toInt(), 85);
        QVERIFY(edit(slider, "value", 86, "wheelChanged"));
        QCOMPARE(slider->property("value").toInt(), 86);
        QVERIFY(headset->setProperty("pendingSidetoneLevel", -1)); // Failed latest write.
        QCOMPARE(slider->property("value").toInt(), 85);
    }

    void equalizerSelectorDistinguishesCustomAndUnknown()
    {
        auto* settings = UserSettings::instance();
        settings->setHeadsetcontrolEqualizers({});
        settings->setHeadsetcontrolEqualizerPreset(0);
        auto* pane = loadPane("HeadsetControlPane");
        QVERIFY(pane);
        auto* headset = m_engine->singletonInstance<QObject*>(m_headsetType);
        auto* selector = findVisualItem(qobject_cast<QQuickItem*>(pane), "equalizerPresetSelector");
        QVERIFY(selector);
        const auto shows = [&](int index, const QString& text) {
            return selector->property("currentIndex").toInt() == index && selector->property("displayText").toString() == text;
        };
        QVERIFY(shows(0, "Flat"));
        QVERIFY(headset->setProperty("canReadEqualizerPreset", true));
        QVERIFY(headset->setProperty("equalizerPreset", -1)); // No reading yet.
        QTRY_VERIFY(shows(-1, "Unknown"));
        QVERIFY(headset->setProperty("customEqualizerReported", true));
        QTRY_VERIFY(shows(-1, "Custom"));
        QVERIFY(selector->property("enabled").toBool());
        auto* card = findObject(pane, "title", "Equalizer Preset");
        QVERIFY(card);
        QVERIFY(card->property("description").toString().contains("not set here"));
        QVERIFY(headset->setProperty("customEqualizerReported", false));
        QVERIFY(headset->setProperty("equalizerPreset", 2));
        QTRY_VERIFY(shows(2, "Voice"));
        QCOMPARE(settings->headsetcontrolEqualizerPreset(), 0); // Readings are not selections.
        QVERIFY(settings->headsetcontrolEqualizers().isEmpty());
        QVERIFY(edit(selector, "currentIndex", 1, "activated"));
        QCOMPARE(settings->headsetcontrolEqualizerPreset(), 1);
    }

    void readableHeadsetControlsShowHardwareState_data()
    {
        QTest::addColumn<QString>("title");
        QTest::addColumn<QByteArray>("name");
        QTest::addColumn<QByteArray>("property");
        QTest::addColumn<QByteArray>("signal");
        QTest::addColumn<int>("offset"); // Selector index of value zero.
        QTest::addColumn<int>("saved");
        QTest::addColumn<int>("reading");
        QTest::addColumn<int>("edited");
        QTest::newRow("micVolume") << QString("Microphone volume") << QByteArray("MicVolume") << QByteArray("value")
            << QByteArray("valueModified") << 0 << 100 << 72 << 40;
        QTest::newRow("volumeLimiter") << QString("Volume limiter") << QByteArray("VolumeLimiter") << QByteArray("currentIndex")
            << QByteArray("activated") << 1 << 0 << 1 << 0;
        QTest::newRow("inactiveTime") << QString("Inactive time (minutes)") << QByteArray("InactiveTime") << QByteArray("value")
            << QByteArray("wheelChanged") << 0 << 60 << 30 << 45;
        QTest::newRow("inactiveTimeExtended") << QString("Inactive time (minutes)") << QByteArray("InactiveTime") << QByteArray("value")
            << QByteArray("wheelChanged") << 0 << 255 << 120 << 119;
        QTest::newRow("micMuteLedBrightness") << QString("Mic mute LED brightness") << QByteArray("MicMuteLedBrightness")
            << QByteArray("currentIndex") << QByteArray("activated") << 1 << 3 << 1 << 2;
    }

    void readableHeadsetControlsShowHardwareState()
    {
        QFETCH(QString, title); QFETCH(QByteArray, name); QFETCH(QByteArray, property); QFETCH(QByteArray, signal);
        QFETCH(int, offset); QFETCH(int, saved); QFETCH(int, reading); QFETCH(int, edited);
        const QByteArray level = name.left(1).toLower() + name.mid(1) + "Level";
        const QByteArray setting = "headsetcontrol" + name;
        auto* settings = UserSettings::instance();
        QVERIFY(settings->setProperty(setting.constData(), saved));
        auto* pane = loadPane("HeadsetControlPane");
        QVERIFY(pane);
        auto* card = findObject(pane, "title", title);
        auto* control = editor(pane, title, property.constData());
        QVERIFY(card && control);
        auto* headset = m_engine->singletonInstance<QObject*>(m_headsetType);
        const auto shown = [&] { return control->property(property.constData()).toInt() - offset; };
        const auto description = [&] { return card->property("description").toString(); };
        const QString unread = "No device reading yet; showing your saved choice";
        QCOMPARE(shown(), saved);
        QVERIFY(description() != unread); // Write-only headsets are unchanged.
        QVERIFY(headset->setProperty(("canRead" + name).constData(), true));
        QTRY_COMPARE(description(), unread);
        QCOMPARE(shown(), saved);
        for (int value : {reading, 0, reading}) {
            QVERIFY(headset->setProperty(level.constData(), value));
            QTRY_COMPARE(shown(), value);
            QVERIFY(description() != unread);
        }
        QCOMPARE(headset->property("settingWriteCount").toInt(), 0); // Showing readings never edits.
        QCOMPARE(settings->property(setting.constData()).toInt(), saved);
        QVERIFY(edit(control, property.constData(), edited + offset, signal));
        QCOMPARE(headset->property("settingWriteCount").toInt(), 1);
        QCOMPARE(settings->property(setting.constData()).toInt(), edited);
        QSettings persisted(m_preferencesPath, QSettings::IniFormat);
        QCOMPARE(persisted.value(setting.constData()).toInt(), edited);
        QVERIFY(headset->setProperty(level.constData(), reading)); // The binding survives an edit.
        QTRY_COMPARE(shown(), reading);
        QVERIFY(headset->setProperty(level.constData(), -1));
        QTRY_COMPARE(shown(), edited);
        QCOMPARE(headset->property("settingWriteCount").toInt(), 1);
    }

    void headsetVolumeSliderShowsReadingsAndSavedChoices()
    {
        auto* settings = UserSettings::instance();
        settings->setHeadsetcontrolHeadsetVolume(-1);
        auto* pane = loadPane("HeadsetControlPane");
        QVERIFY(pane);
        auto* slider = editor(pane, "Headset volume", "value");
        auto* card = findObject(pane, "title", "Headset volume");
        QVERIFY(slider && card);
        QVERIFY(card->property("description").toString().contains("hardware volume"));
        QCOMPARE(settings->headsetcontrolHeadsetVolume(), -1); // Opening never selects zero.
        auto* headset = m_engine->singletonInstance<QObject*>(m_headsetType);
        auto* readback = findVisualItem(qobject_cast<QQuickItem*>(pane), "headsetVolumeReadback");
        QVERIFY(readback);
        QVERIFY(headset->setProperty("headsetVolumeLevel", 77));
        QTRY_COMPARE(slider->property("value").toInt(), 77);
        QTRY_COMPARE(readback->property("text").toString(), QString("Device level (last reading): 77 / 128"));
        QVERIFY(edit(slider, "value", 64, "wheelChanged"));
        QCOMPARE(settings->headsetcontrolHeadsetVolume(), 64);
        QCOMPARE(headset->property("headsetVolumeWriteCount").toInt(), 1);
        QVERIFY(headset->setProperty("headsetVolumeLevel", 77)); // Simulate the headset wheel.
        QTRY_COMPARE(slider->property("value").toInt(), 77);
        QVERIFY(headset->setProperty("canReadHeadsetVolume", false));
        QVERIFY(headset->setProperty("headsetVolumeLevel", -1));
        QTRY_COMPARE(slider->property("value").toInt(), 64);
        QTRY_COMPARE(readback->property("text").toString(), QString("Read-back unavailable; showing your saved choice"));
        QVERIFY(edit(slider, "value", 48, "wheelChanged"));
        QCOMPARE(settings->headsetcontrolHeadsetVolume(), 48);
        QCOMPARE(headset->property("headsetVolumeLevel").toInt(), -1);
        QTRY_COMPARE(slider->property("value").toInt(), 48);
        auto* unset = findVisualItem(qobject_cast<QQuickItem*>(pane), "headsetVolumeUnset");
        QVERIFY(unset);
        QVERIFY(QMetaObject::invokeMethod(unset, "click"));
        QCOMPARE(settings->headsetcontrolHeadsetVolume(), -1);
        QVERIFY(headset->setProperty("hasHeadsetVolumeCapability", false));
        QTRY_VERIFY(!card->property("visible").toBool());
        QVERIFY(headset->setProperty("hasHeadsetVolumeCapability", true));
        QTRY_VERIFY(card->property("visible").toBool());
        QVERIFY(headset->setProperty("anyDeviceFound", false));
        QTRY_VERIFY(!card->property("visible").toBool());
    }

    void headsetVolumeWheelEditsAccumulateWhileRepliesAreDelayed()
    {
        UserSettings::instance()->setHeadsetcontrolHeadsetVolume(64);
        auto* pane = loadPane("HeadsetControlPane");
        QVERIFY(pane);
        auto* slider = editor(pane, "Headset volume", "value");
        QVERIFY(slider);
        auto* headset = m_engine->singletonInstance<QObject*>(m_headsetType);
        QVERIFY(headset->setProperty("headsetVolumeLevel", 64));
        QVERIFY(headset->setProperty("deferHeadsetVolumeWrites", true));
        for (int expected = 65; expected <= 69; ++expected) {
            QVERIFY(edit(slider, "value", slider->property("value").toInt() + 1, "wheelChanged"));
            QCOMPARE(slider->property("value").toInt(), expected);
        }
        QCOMPARE(headset->property("headsetVolumeWriteCount").toInt(), 5);
        QCOMPARE(UserSettings::instance()->headsetcontrolHeadsetVolume(), 69);
        QVERIFY(headset->setProperty("headsetVolumeLevel", 65)); // An earlier reply arrives.
        QCOMPARE(slider->property("value").toInt(), 69);
        QVERIFY(headset->setProperty("headsetVolumeLevel", 69));
        QVERIFY(headset->setProperty("pendingHeadsetVolumeLevel", -1));
        QCOMPARE(slider->property("value").toInt(), 69);
        QVERIFY(headset->setProperty("headsetVolumeLevel", 85)); // Later external update.
        QCOMPARE(slider->property("value").toInt(), 85);
        QVERIFY(edit(slider, "value", 86, "wheelChanged"));
        QCOMPARE(slider->property("value").toInt(), 86);
        QVERIFY(headset->setProperty("pendingHeadsetVolumeLevel", -1)); // Failed latest write.
        QCOMPARE(slider->property("value").toInt(), 85);
    }

    void monochromeAppIconStyleIsSupported()
    {
        auto* settings = UserSettings::instance();
        settings->setIconStyle(4);
        QCOMPARE(settings->iconStyle(), 4);
        settings->setIconStyle(3);
    }

    void qmlFixturesIgnoreApplicationModule()
    {
        QTemporaryDir imports;
        QVERIFY(imports.isValid());
        const auto appImports = imports.filePath("app");
        const auto modulePath = appImports + "/ChrisLauinger77/QontrolPanel";
        QVERIFY(QDir().mkpath(modulePath));
        QFile qmldir(modulePath + "/qmldir");
        QVERIFY(qmldir.open(QIODevice::WriteOnly));
        const QByteArray contents =
            "module ChrisLauinger77.QontrolPanel\n"
            "prefer :/qt/qml/ChrisLauinger77/QontrolPanel/\n"
            "singleton LogBridge 1.0 qml/Singletons/LogBridge.qml\n";
        QCOMPARE(qmldir.write(contents), qint64(contents.size()));
        qmldir.close();

        const auto runtimeImports = imports.filePath("runtime");
        const auto runtimeModulePath = runtimeImports + "/RuntimeImportsFixture";
        QVERIFY(QDir().mkpath(runtimeModulePath));
        QFile runtimeQmldir(runtimeModulePath + "/qmldir");
        QVERIFY(runtimeQmldir.open(QIODevice::WriteOnly));
        const QByteArray runtimeContents =
            "module RuntimeImportsFixture\n"
            "singleton RuntimeImportProbe 1.0 RuntimeImportProbe.qml\n";
        QCOMPARE(runtimeQmldir.write(runtimeContents), qint64(runtimeContents.size()));
        runtimeQmldir.close();
        QFile runtimeType(runtimeModulePath + "/RuntimeImportProbe.qml");
        QVERIFY(runtimeType.open(QIODevice::WriteOnly));
        const QByteArray runtimeSource =
            "pragma Singleton\nimport QtQml\nQtObject { readonly property int value: 42 }\n";
        QCOMPARE(runtimeType.write(runtimeSource), qint64(runtimeSource.size()));
        runtimeType.close();

        const bool hadImportPath = qEnvironmentVariableIsSet("QML_IMPORT_PATH");
        const auto oldImportPath = qgetenv("QML_IMPORT_PATH");
        const auto restore = qScopeGuard([&] {
            if (hadImportPath)
                qputenv("QML_IMPORT_PATH", oldImportPath);
            else
                qunsetenv("QML_IMPORT_PATH");
        });
        QVERIFY(qputenv("QML_IMPORT_PATH", QFile::encodeName(
            runtimeImports + QDir::listSeparator() + appImports)));

        auto engine = createEngine();
        QQmlComponent component(engine.get());
        component.setData(
            "import QtQuick\n"
            "import ChrisLauinger77.QontrolPanel\n"
            "import RuntimeImportsFixture\n"
            "CustomScrollView {\n"
            "    property string shortcut: Context.getShortcutText(Qt.ControlModifier, Qt.Key_A)\n"
            "    property int runtimeValue: RuntimeImportProbe.value\n"
            "}",
            QUrl());
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        std::unique_ptr<QObject> control(component.create());
        QVERIFY2(control != nullptr, qPrintable(component.errorString()));
        QCOMPARE(control->property("shortcut").toString(), QStringLiteral("Ctrl + A"));
        QCOMPARE(control->property("runtimeValue").toInt(), 42);
    }

    void shortcutCaptureWaitsForKey_data()
    {
        QTest::addColumn<QString>("target");
        QTest::addColumn<bool>("controlFirst");
        for (const auto* target : {"volume-up", "volume-down", "global"}) {
            QTest::newRow(qPrintable(QString(target) + "-control-first")) << QString(target) << true;
            QTest::newRow(qPrintable(QString(target) + "-shift-first")) << QString(target) << false;
        }
    }

    void shortcutCaptureWaitsForKey()
    {
        QFETCH(QString, target);
        QFETCH(bool, controlFirst);
        const bool global = target == "global";
        const bool volumeUp = target == "volume-up";
        QVERIFY(loadPane(global ? "ShortcutsPane" : "AppHotkeysPane"));
        auto* context = qmlContext(m_pane.get());
        QVERIFY(context);
        auto* dialog = context->objectForName(global ? "shortcutDialog" : "addHotkeyDialog");
        QVERIFY(dialog);
        QVERIFY(QMetaObject::invokeMethod(dialog, global ? "openForPanel" : "open"));
        QTRY_VERIFY(dialog->property("opened").toBool());
        auto* input = qobject_cast<QQuickItem*>(context->objectForName(
            global ? "inputRect" : volumeUp ? "volUpRect" : "volDownRect"));
        QVERIFY(input);
        const char* capturing = volumeUp ? "capturingUp" : "capturingDown";
        const char* keyProperty = global ? "tempKey" : volumeUp ? "volUpKey" : "volDownKey";
        const char* modsProperty = global ? "tempModifiers" : volumeUp ? "volUpMods" : "volDownMods";
        if (!global)
            QVERIFY(dialog->setProperty(capturing, true));
        input->forceActiveFocus();
        QTRY_VERIFY(input->hasActiveFocus());
        const int initialKey = dialog->property(keyProperty).toInt();
        const int initialMods = dialog->property(modsProperty).toInt();
        auto press = [&](Qt::Key key, Qt::KeyboardModifiers modifiers, bool repeat = false) {
            QKeyEvent event(QEvent::KeyPress, key, modifiers, QString{}, repeat);
            QCoreApplication::sendEvent(m_window.get(), &event);
        };
        const auto modifiers = Qt::ControlModifier | Qt::ShiftModifier;
        const QList<Qt::Key> modifierKeys = {
            controlFirst ? Qt::Key_Control : Qt::Key_Shift,
            controlFirst ? Qt::Key_Shift : Qt::Key_Control,
            Qt::Key_Alt, Qt::Key_Meta, Qt::Key_AltGr, Qt::Key_unknown};
        for (const auto key : modifierKeys) {
            press(key, modifiers);
            QCOMPARE(dialog->property(keyProperty).toInt(), initialKey);
            QCOMPARE(dialog->property(modsProperty).toInt(), initialMods);
            if (!global)
                QVERIFY(dialog->property(capturing).toBool());
        }
        press(Qt::Key_Up, modifiers, true);
        QCOMPARE(dialog->property(keyProperty).toInt(), initialKey);
        press(Qt::Key_Up, modifiers);
        QCOMPARE(dialog->property(keyProperty).toInt(), int(Qt::Key_Up));
        QCOMPARE(dialog->property(modsProperty).toInt(), int(modifiers));
        QVERIFY(findObject(dialog, "text", "Ctrl + Shift + Up"));
        if (!global)
            QVERIFY(!dialog->property(capturing).toBool());
        QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
        QTRY_VERIFY(!dialog->property("visible").toBool());
    }

    void hotkeyPickerDistinguishesInstallations()
    {
        // The fixture has two installations that share the display name "Test app".
        QVERIFY(loadPane("AppHotkeysPane"));
        auto* context = qmlContext(m_pane.get());
        QVERIFY(context);
        auto* dialog = context->objectForName("addHotkeyDialog");
        auto* comboBox = context->objectForName("appComboBox");
        QVERIFY(dialog && comboBox);
        QVERIFY(QMetaObject::invokeMethod(dialog, "open"));
        QTRY_VERIFY(dialog->property("opened").toBool());
        QCOMPARE(comboBox->property("count").toInt(), 2);
        QVERIFY(comboBox->setProperty("currentIndex", 1));
        QTRY_COMPARE(dialog->property("selectedApp").toString(), QString("c:/portable/test-app.exe"));
        QCOMPARE(dialog->property("selectedAppName").toString(), QString("Test app"));
        QVERIFY(findObject(dialog, "text", "C:\\Portable\\test-app.exe"));
        QVERIFY(comboBox->setProperty("currentIndex", 0));
        QTRY_COMPARE(dialog->property("selectedApp").toString(), QString("c:/test/test-app.exe"));
        QVERIFY(findObject(dialog, "text", "C:\\Test\\test-app.exe"));

        // The selected installation exits and another one takes its row while the dialog
        // is open. The selection must follow the shown row, never a cached identity.
        QVERIFY(comboBox->setProperty("currentIndex", 1));
        QTRY_COMPARE(dialog->property("selectedApp").toString(), QString("c:/portable/test-app.exe"));
        const auto installation = [](const QString& id, const QString& path) {
            return QVariantMap{{"displayName", "Test app"}, {"executableName", "test-app"},
                               {"executableId", id}, {"executablePath", path}};
        };
        QVERIFY(audio()->setProperty("groupedApplications", QVariantList{
            installation("c:/test/test-app.exe", "C:\\Test\\test-app.exe"),
            installation("c:/other/test-app.exe", "C:\\Other\\test-app.exe")}));
        QTRY_VERIFY(dialog->property("selectedApp").toString() != "c:/portable/test-app.exe");
        const QString selected = dialog->property("selectedApp").toString();
        QCOMPARE(selected, comboBox->property("currentValue").toString());
        QVERIFY(selected == "c:/test/test-app.exe" || selected == "c:/other/test-app.exe");
        QVERIFY(findObject(dialog, "text", selected == "c:/test/test-app.exe" ? "C:\\Test\\test-app.exe"
                                                                            : "C:\\Other\\test-app.exe"));
        QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
        QTRY_VERIFY(!dialog->property("visible").toBool());
    }

    void savedHotkeysShowNativeExecutablePaths()
    {
        QVERIFY(loadPane("AppHotkeysPane"));
        auto* shortcuts = m_engine->singletonInstance<QObject*>(Module, "KeyboardShortcutManager");
        QVERIFY(shortcuts);
        // An installation hotkey saved with Windows separators and a display name.
        QVariantMap hotkey{
            {"executableName", "C:\\Apps\\Player.exe"}, {"displayName", "Player"},
            {"volumeUpKey", int(Qt::Key_Up)}, {"volumeUpModifiers", int(Qt::ControlModifier)},
            {"volumeDownKey", int(Qt::Key_Down)}, {"volumeDownModifiers", int(Qt::ControlModifier)},
            {"volumeStepSize", 0}};
        QVERIFY(shortcuts->setProperty("appVolumeHotkeys", QVariantList{hotkey}));
        // Re-find the card on each check; replacing the list recreates delegates.
        const auto cardShows = [&](const QString& description, bool expected) {
            auto* card = findVisualItem(qobject_cast<QQuickItem*>(m_pane.get()), "appVolumeHotkeyCard");
            return card && card->property("title").toString() == "Player"
                && card->property("description").toString().endsWith(description) == expected;
        };
        QTRY_VERIFY(cardShows("\nC:\\Apps\\Player.exe", true));
        // A saved identity follows the live path even when only the version changes.
        const QString key = "c:/apps/app-*/player.exe";
        const QString saved = R"(\\?\C:\Apps\app-0.9\Player.exe)";
        hotkey["executableName"] = saved;
        QVERIFY(shortcuts->setProperty("appVolumeHotkeys", QVariantList{hotkey}));
        QTRY_VERIFY(cardShows("\n" + saved, true));
        for (const QString& version : {QString("1.0"), QString("1.1")}) {
            const QString path = "C:\\Apps\\app-" + version + "\\Player.exe";
            QVERIFY(audio()->setProperty("groupedApplications", QVariantList{QVariantMap{
                {"displayName", "Player"}, {"executableId", key}, {"executablePath", path}}}));
            QTRY_VERIFY(cardShows("\n" + path, true));
        }
        QVERIFY(audio()->setProperty("groupedApplications", QVariantList{}));
        QTRY_VERIFY(cardShows("\n" + saved, true));
        hotkey["executableName"] = "D:/WindowsApps/Player_1.2.3.4_x64__publisher/Player.exe";
        QVERIFY(shortcuts->setProperty("appVolumeHotkeys", QVariantList{hotkey}));
        const QString msixPath = R"(D:\WindowsApps\Player_2.0.0.0_x64__publisher\Player.exe)";
        QVERIFY(audio()->setProperty("groupedApplications", QVariantList{QVariantMap{
            {"displayName", "Player"}, {"executableId", "d:/windowsapps/player_*_x64__publisher/player.exe"},
            {"executablePath", msixPath}}}));
        QTRY_VERIFY(cardShows("\n" + msixPath, true));
        // Legacy basename hotkeys have no path.
        QVERIFY(shortcuts->setProperty("appVolumeHotkeys", QVariantList{QVariantMap{
            {"executableName", "Player"}, {"volumeUpKey", int(Qt::Key_Up)}, {"volumeUpModifiers", 0},
            {"volumeDownKey", int(Qt::Key_Down)}, {"volumeDownModifiers", 0}, {"volumeStepSize", 0}}}));
        QTRY_VERIFY(cardShows("\nC:\\Apps\\Player.exe", false));
        auto* legacyCard = findVisualItem(qobject_cast<QQuickItem*>(m_pane.get()), "appVolumeHotkeyCard");
        QVERIFY(legacyCard && !legacyCard->property("description").toString().contains("\n"));
    }

    void overlayPositionBounds_data()
    {
        QTest::addColumn<int>("requested");
        QTest::addColumn<int>("accepted");
        QTest::newRow("below-first") << -1 << 0;
        QTest::newRow("first") << 0 << 0;
        QTest::newRow("last") << 7 << 7;
        QTest::newRow("off-by-one") << 8 << 7;
        QTest::newRow("above-last") << 100 << 7;
    }

    void overlayPositionBounds()
    {
        QFETCH(int, requested);
        QFETCH(int, accepted);
        auto* settings = UserSettings::instance();
        settings->setMediaOverlayPosition(1);
        QSignalSpy changed(settings, &UserSettings::mediaOverlayPositionChanged);
        settings->setMediaOverlayPosition(requested);
        QCOMPARE(settings->mediaOverlayPosition(), accepted);
        QCOMPARE(changed.size(), 1);
        QSettings saved(m_preferencesPath, QSettings::IniFormat);
        QCOMPARE(saved.value("mediaOverlayPosition").toInt(), accepted);
    }

    void panelAnimationPreferenceIsIndependent()
    {
        auto* settings = UserSettings::instance();
        settings->setPanelAnimationsEnabled(true);
        settings->setSettingsAnimationsEnabled(true);
        const auto restore = qScopeGuard([&] {
            settings->setPanelAnimationsEnabled(true);
            settings->setSettingsAnimationsEnabled(true);
        });
        QSignalSpy panelChanged(settings, &UserSettings::panelAnimationsEnabledChanged);
        QSignalSpy settingsChanged(settings, &UserSettings::settingsAnimationsEnabledChanged);

        settings->setPanelAnimationsEnabled(false);

        QVERIFY(!settings->panelAnimationsEnabled());
        QVERIFY(settings->settingsAnimationsEnabled());
        QCOMPARE(panelChanged.size(), 1);
        QCOMPARE(settingsChanged.size(), 0);
        QSettings saved(m_preferencesPath, QSettings::IniFormat);
        QCOMPARE(saved.value("panelAnimationsEnabled").toBool(), false);

        settings->setSettingsAnimationsEnabled(false);

        QVERIFY(!settings->panelAnimationsEnabled());
        QVERIFY(!settings->settingsAnimationsEnabled());
        QCOMPARE(panelChanged.size(), 1);
        QCOMPARE(settingsChanged.size(), 1);
    }

    void mediaPreviousCapabilityControlsButton()
    {
        QVERIFY(loadMediaFlyout());
        auto* previousButton = m_pane->findChild<QObject*>("mediaPreviousButton");
        QVERIFY(previousButton);
        QVERIFY(!previousButton->property("enabled").toBool());

        media()->setProperty("canPreviousTrack", true);
        QTRY_VERIFY(previousButton->property("enabled").toBool());
        QVERIFY(QMetaObject::invokeMethod(previousButton, "click"));
        QCOMPARE(media()->property("previousTrackCount").toInt(), 1);
    }

    void mediaTimelinePresentation()
    {
        QVERIFY(loadMediaFlyout());
        auto* timelineRow = m_pane->findChild<QObject*>("mediaTimelineRow");
        auto* slider = m_pane->findChild<QObject*>("mediaTimelineSlider");
        auto* elapsed = m_pane->findChild<QObject*>("mediaElapsedTime");
        auto* remaining = m_pane->findChild<QObject*>("mediaRemainingTime");
        QVERIFY(timelineRow);
        QVERIFY(slider);
        QVERIFY(elapsed);
        QVERIFY(remaining);
        QVERIFY(!timelineRow->property("visible").toBool());

        media()->setProperty("hasMediaTimeline", true);
        media()->setProperty("canSeek", false);
        media()->setProperty("mediaPositionMs", 65000);
        media()->setProperty("mediaDurationMs", 200000);
        publishMediaInfo();
        QTRY_VERIFY(timelineRow->property("visible").toBool());
        QVERIFY(!slider->property("enabled").toBool());
        QCOMPARE(elapsed->property("text").toString(), QStringLiteral("1:05"));
        QCOMPARE(remaining->property("text").toString(), QStringLiteral("-2:15"));

        media()->setProperty("mediaPositionMs", 3661000);
        media()->setProperty("mediaDurationMs", 7322000);
        publishMediaInfo();
        QCOMPARE(elapsed->property("text").toString(), QStringLiteral("1:01:01"));
        QCOMPARE(remaining->property("text").toString(), QStringLiteral("-1:01:01"));

        media()->setProperty("mediaDurationMs", 0);
        publishMediaInfo();
        QTRY_VERIFY(!timelineRow->property("visible").toBool());
    }

    void mediaTimelineClockFollowsPlayback()
    {
        QVERIFY(loadMediaFlyout());
        media()->setProperty("hasMediaTimeline", true);
        media()->setProperty("mediaPositionMs", 1000);
        media()->setProperty("mediaDurationMs", 10000);
        media()->setProperty("mediaPlaybackRate", 4.0);
        media()->setProperty("isMediaPlaying", true);
        publishMediaInfo();
        QTRY_VERIFY(m_pane->property("displayedPositionMs").toDouble() > 1500);

        media()->setProperty("isMediaPlaying", false);
        publishMediaInfo();
        const double pausedPosition = m_pane->property("displayedPositionMs").toDouble();
        QTest::qWait(350);
        QVERIFY(qAbs(m_pane->property("displayedPositionMs").toDouble() - pausedPosition) < 1.0);

        media()->setProperty("mediaPositionMs", 9500);
        media()->setProperty("mediaPlaybackRate", 100.0);
        media()->setProperty("isMediaPlaying", true);
        publishMediaInfo();
        QTRY_COMPARE(m_pane->property("displayedPositionMs").toDouble(), 10000.0);
    }

    void mediaTimelineSuppressesSmallPlayingCorrections()
    {
        QVERIFY(loadMediaFlyout());
        media()->setProperty("hasMediaTimeline", true);
        media()->setProperty("mediaPositionMs", 1000);
        media()->setProperty("mediaDurationMs", 10000);
        media()->setProperty("mediaPlaybackRate", 1.0);
        media()->setProperty("isMediaPlaying", true);
        publishMediaInfo();
        QTRY_VERIFY(m_pane->property("displayedPositionMs").toDouble() >= 1200.0);

        const double beforeCorrection = m_pane->property("displayedPositionMs").toDouble();
        media()->setProperty("mediaPositionMs", beforeCorrection - 500.0);
        publishMediaInfo();
        QVERIFY(m_pane->property("displayedPositionMs").toDouble() >= beforeCorrection);

        media()->setProperty("mediaPositionMs", 7000);
        publishMediaInfo();
        QCOMPARE(m_pane->property("displayedPositionMs").toDouble(), 7000.0);

        media()->setProperty("mediaPositionMs", 4000);
        media()->setProperty("isMediaPlaying", false);
        publishMediaInfo();
        QCOMPARE(m_pane->property("displayedPositionMs").toDouble(), 4000.0);
    }

    void mediaSeekCommitsOnceOnRelease()
    {
        QVERIFY(loadMediaFlyout());
        media()->setProperty("hasMediaTimeline", true);
        media()->setProperty("canSeek", true);
        media()->setProperty("mediaPositionMs", 1000);
        media()->setProperty("mediaDurationMs", 10000);
        media()->setProperty("mediaMinimumSeekMs", 0);
        media()->setProperty("mediaMaximumSeekMs", 10000);
        publishMediaInfo();

        auto* slider = qobject_cast<QQuickItem*>(m_pane->findChild<QObject*>("mediaTimelineSlider"));
        QVERIFY(slider);
        QVERIFY(slider->width() > 0);
        QVERIFY(slider->height() > 0);
        const QPoint pressPoint = slider->mapToScene(
            QPointF(slider->width() * 0.1, slider->height() * 0.5)).toPoint();
        const QPoint movePoint = slider->mapToScene(
            QPointF(slider->width() * 0.75, slider->height() * 0.5)).toPoint();

        QTest::mousePress(m_window.get(), Qt::LeftButton, Qt::NoModifier, pressPoint);
        QTRY_VERIFY(slider->property("pressed").toBool());
        QTest::mouseMove(m_window.get(), movePoint, 50);
        QCOMPARE(media()->property("seekCount").toInt(), 0);
        QTRY_VERIFY(m_pane->property("displayedPositionMs").toDouble() > 1000);
        QTest::mouseRelease(m_window.get(), Qt::LeftButton, Qt::NoModifier, movePoint);
        QTRY_COMPARE(media()->property("seekCount").toInt(), 1);
        QVERIFY(media()->property("lastSeekPositionMs").toDouble() > 1000);
        QTest::qWait(300);
        QCOMPARE(media()->property("seekCount").toInt(), 1);
    }

    void writeOnlyHeadsetControlsFollowCapabilities_data()
    {
        QTest::addColumn<QString>("title");
        QTest::addColumn<QByteArray>("capability");
        QTest::addColumn<QByteArray>("setting");
        QTest::addColumn<QByteArray>("property");
        QTest::addColumn<int>("unsetUi");
        QTest::newRow("anc") << QString("Noise cancelling") << QByteArray("hasAncCapability")
            << QByteArray("headsetcontrolAnc") << QByteArray("currentIndex") << 0;
        QTest::newRow("ancStartupMode") << QString("Noise cancelling at power-on") << QByteArray("hasAncStartupModeCapability")
            << QByteArray("headsetcontrolAncStartupMode") << QByteArray("currentIndex") << 0;
        QTest::newRow("micVolume") << QString("Microphone volume") << QByteArray("hasMicVolumeCapability")
            << QByteArray("headsetcontrolMicVolume") << QByteArray("value") << -1;
        QTest::newRow("noiseFilter") << QString("Microphone noise filter") << QByteArray("hasNoiseFilterCapability")
            << QByteArray("headsetcontrolNoiseFilter") << QByteArray("currentIndex") << 0;
        QTest::newRow("volumeLimiter") << QString("Volume limiter") << QByteArray("hasVolumeLimiterCapability")
            << QByteArray("headsetcontrolVolumeLimiter") << QByteArray("currentIndex") << 0;
        QTest::newRow("micMuteLedBrightness") << QString("Mic mute LED brightness") << QByteArray("hasMicMuteLedBrightnessCapability")
            << QByteArray("headsetcontrolMicMuteLedBrightness") << QByteArray("currentIndex") << 0;
        QTest::newRow("bluetoothWhenPoweredOn") << QString("Bluetooth on at power-on") << QByteArray("hasBluetoothWhenPoweredOnCapability")
            << QByteArray("headsetcontrolBluetoothWhenPoweredOn") << QByteArray("currentIndex") << 0;
        QTest::newRow("bluetoothCallVolume") << QString("Bluetooth call volume") << QByteArray("hasBluetoothCallVolumeCapability")
            << QByteArray("headsetcontrolBluetoothCallVolume") << QByteArray("value") << -1;
    }

    void writeOnlyHeadsetControlsFollowCapabilities()
    {
        QFETCH(QString, title); QFETCH(QByteArray, capability); QFETCH(QByteArray, setting);
        QFETCH(QByteArray, property); QFETCH(int, unsetUi);
        auto* settings = UserSettings::instance();
        QVERIFY(settings->setProperty(setting.constData(), -1));
        auto* pane = loadPane("HeadsetControlPane");
        QVERIFY(pane);
        auto* card = findObject(pane, "title", title);
        QVERIFY(card);
        auto* control = editor(pane, title, property.constData());
        QVERIFY(control);
        QVERIFY(card->property("visible").toBool());
        QCOMPARE(control->property(property.constData()).toInt(), unsetUi);
        QCOMPARE(settings->property(setting.constData()).toInt(), -1); // Opening the pane never chooses a value.
        auto* headset = m_engine->singletonInstance<QObject*>(m_headsetType);
        QVERIFY(headset->setProperty(capability.constData(), false));
        QTRY_VERIFY(!card->property("visible").toBool());
        QVERIFY(headset->setProperty(capability.constData(), true));
        QTRY_VERIFY(card->property("visible").toBool());
        QVERIFY(headset->setProperty("anyDeviceFound", false));
        QTRY_VERIFY(!card->property("visible").toBool());
    }

    void ancButtonCycleNeverBecomesEmpty()
    {
        auto* settings = UserSettings::instance();
        settings->setHeadsetcontrolAncButtonModes(-1);
        auto* pane = loadPane("HeadsetControlPane");
        QVERIFY(pane);
        auto* card = findObject(pane, "title", "Noise cancelling button cycle");
        QVERIFY(card && card->property("visible").toBool());
        QList<QObject*> checkboxes;
        for (int bit : {1, 2, 4}) {
            auto* checkbox = findVisualItem(qobject_cast<QQuickItem*>(pane), QString("ancButtonMode%1").arg(bit));
            QVERIFY(checkbox);
            checkboxes.append(checkbox);
            QVERIFY(!checkbox->property("checked").toBool());
        }
        QCOMPARE(settings->headsetcontrolAncButtonModes(), -1);
        for (int mask = 1; mask <= 7; ++mask) {
            settings->setHeadsetcontrolAncButtonModes(mask);
            for (int index = 0; index < checkboxes.size(); ++index) {
                auto* checkbox = checkboxes.at(index);
                const int bit = 1 << index;
                QTRY_COMPARE(checkbox->property("checked").toBool(), (mask & bit) != 0);
                QTRY_COMPARE(checkbox->property("enabled").toBool(), mask != bit);
                QVERIFY(QMetaObject::invokeMethod(checkbox, "click"));
                QCOMPARE(settings->headsetcontrolAncButtonModes(), mask == bit ? mask : mask ^ bit);
                QVERIFY(settings->headsetcontrolAncButtonModes() > 0);
                settings->setHeadsetcontrolAncButtonModes(mask);
            }
        }
        settings->setHeadsetcontrolAncButtonModes(2);
        for (int invalid : {0, -2, 8, 255}) {
            settings->setHeadsetcontrolAncButtonModes(invalid);
            QCOMPARE(settings->headsetcontrolAncButtonModes(), 2);
        }
        auto* unset = findVisualItem(qobject_cast<QQuickItem*>(pane), "ancButtonModesUnset");
        QVERIFY(unset);
        QVERIFY(QMetaObject::invokeMethod(unset, "click"));
        QCOMPARE(settings->headsetcontrolAncButtonModes(), -1);
        for (auto* checkbox : checkboxes)
            QTRY_VERIFY(!checkbox->property("checked").toBool());
        auto* headset = m_engine->singletonInstance<QObject*>(m_headsetType);
        QVERIFY(headset->setProperty("hasAncButtonModesCapability", false));
        QTRY_VERIFY(!card->property("visible").toBool());
        QVERIFY(headset->setProperty("hasAncButtonModesCapability", true));
        QTRY_VERIFY(card->property("visible").toBool());
        QVERIFY(headset->setProperty("anyDeviceFound", false));
        QTRY_VERIFY(!card->property("visible").toBool());
    }

    void rejectedAncButtonCycleKeepsBindings()
    {
        auto* settings = UserSettings::instance();
        settings->setHeadsetcontrolAncButtonModes(-1);
        auto* pane = loadPane("HeadsetControlPane");
        QVERIFY(pane);
        auto* checkbox = findVisualItem(qobject_cast<QQuickItem*>(pane), "ancButtonMode2");
        QVERIFY(checkbox);
        QSignalSpy changed(settings, &UserSettings::headsetcontrolAncButtonModesChanged);
        QSignalSpy failed(settings, &UserSettings::saveFailed);
        {
            const HANDLE lock = lockPreferences();
            QVERIFY(lock != INVALID_HANDLE_VALUE);
            const auto unlock = qScopeGuard([&] { CloseHandle(lock); });
            QVERIFY(QMetaObject::invokeMethod(checkbox, "click"));
            QCOMPARE(settings->headsetcontrolAncButtonModes(), -1);
            QVERIFY(!checkbox->property("checked").toBool());
            QCOMPARE(changed.size(), 0);
            QCOMPARE(failed.size(), 1);
        }
        QTRY_VERIFY((settings->headsetcontrolAncButtonModes() == 2
                     || QMetaObject::invokeMethod(checkbox, "click"))
                    && settings->headsetcontrolAncButtonModes() == 2);
        QTRY_VERIFY(checkbox->property("checked").toBool());
        QCOMPARE(changed.size(), 1);
        QSettings persisted(QSettings::IniFormat, QSettings::UserScope, "ChrisLauinger77", "QontrolPanel");
        QCOMPARE(persisted.value("headsetcontrolAncButtonModes").toInt(), 2);
        settings->setHeadsetcontrolAncButtonModes(7);
        QTRY_VERIFY(checkbox->property("checked").toBool());
        QTRY_VERIFY(checkbox->property("enabled").toBool());
    }

    void headsetLightColorValidatesAndPersists()
    {
        auto* settings = UserSettings::instance();
        settings->setHeadsetcontrolLightColor("#123456");
        QSignalSpy changed(settings, &UserSettings::headsetcontrolLightColorChanged);
        for (const auto& invalid : {"", "white", "#fff", "123456", "#12345g", "#11223344", "#123456\n", " #123456"}) {
            settings->setHeadsetcontrolLightColor(invalid);
            QCOMPARE(settings->headsetcontrolLightColor(), QString("#123456"));
        }
        QCOMPARE(changed.size(), 0);
        settings->setHeadsetcontrolLightColor("#AB12EF");
        QCOMPARE(settings->headsetcontrolLightColor(), QString("#ab12ef"));
        QCOMPARE(changed.size(), 1);
        settings->setHeadsetcontrolLightColor("#ab12ef");
        QCOMPARE(changed.size(), 1);
        settings->setHeadsetcontrolLightColor("#000000");
        QCOMPARE(settings->headsetcontrolLightColor(), QString("#000000"));
        QSettings persisted(QSettings::IniFormat, QSettings::UserScope, "ChrisLauinger77", "QontrolPanel");
        QCOMPARE(persisted.value("headsetcontrolLightColor").toString(), QString("#000000"));
    }

    void headsetLightColorVisibility_data()
    {
        QTest::addColumn<bool>("lightsCapability");
        QTest::addColumn<bool>("colorCapability");
        QTest::addColumn<bool>("lightsOn");
        QTest::addColumn<bool>("connected");
        QTest::newRow("profile-3") << true << true << true << true;
        QTest::newRow("profile-10") << true << false << true << true;
        QTest::newRow("lights-off") << true << true << false << true;
        QTest::newRow("color-only") << false << true << false << true;
        QTest::newRow("unsupported") << false << false << true << true;
        QTest::newRow("disconnected") << true << true << true << false;
    }

    void headsetLightColorVisibility()
    {
        QFETCH(bool, lightsCapability); QFETCH(bool, colorCapability);
        QFETCH(bool, lightsOn); QFETCH(bool, connected);
        UserSettings::instance()->setHeadsetcontrolLights(lightsOn);
        auto* pane = loadPane("HeadsetControlPane");
        QVERIFY(pane);
        auto* headset = m_engine->singletonInstance<QObject*>(m_headsetType);
        QVERIFY(headset->setProperty("hasLightsCapability", lightsCapability));
        QVERIFY(headset->setProperty("hasLightColorCapability", colorCapability));
        QVERIFY(headset->setProperty("anyDeviceFound", connected));
        auto* card = findObject(pane, "title", "Lights");
        auto* swatch = findVisualItem(qobject_cast<QQuickItem*>(pane), "headsetLightColorButton");
        auto* toggle = findVisualItem(qobject_cast<QQuickItem*>(pane), "headsetLightsSwitch");
        auto* dialog = pane->findChild<QObject*>("headsetLightColorDialog");
        QVERIFY(card && swatch && toggle && dialog);
        QTRY_COMPARE(card->property("visible").toBool(), connected && (lightsCapability || colorCapability));
        QTRY_COMPARE(swatch->isVisible(), connected && colorCapability);
        QTRY_COMPARE(toggle->isVisible(), connected && lightsCapability);
        QCOMPARE(swatch->isEnabled(), !lightsCapability || lightsOn);
        QCOMPARE(dialog->property("options").toInt(), 0); // No alpha channel.
        if (swatch->isVisible() && swatch->isEnabled()) {
            QVERIFY(QMetaObject::invokeMethod(swatch, "click"));
            QTRY_VERIFY(dialog->property("visible").toBool());
            const auto savedColor = UserSettings::instance()->headsetcontrolLightColor();
            QVERIFY(dialog->setProperty("selectedColor", QColor("#fedcba")));
            QVERIFY(QMetaObject::invokeMethod(dialog, "reject"));
            QCOMPARE(UserSettings::instance()->headsetcontrolLightColor(), savedColor);
        }
    }

    void headsetRetryLimitIsVisible()
    {
        auto* pane = loadPane("HeadsetControlPane");
        QVERIFY(pane);
        auto* headset = m_engine->singletonInstance<QObject*>(m_headsetType);
        const QString error = "noiseFilter: retry limit reached; refresh to retry";
        QVERIFY(headset->setProperty("lastError", error));
        auto* warning = findObject(pane, "text",
            QString("Some headset settings could not be applied. Refresh to retry.\n") + error);
        QVERIFY(warning);
        QVERIFY(warning->property("visible").toBool());
        QVERIFY(headset->setProperty("lastError", ""));
        QTRY_VERIFY(!warning->property("visible").toBool());
    }

    void rejectedEditor_data()
    {
        QTest::addColumn<QString>("pane");
        QTest::addColumn<QString>("title");
        QTest::addColumn<QByteArray>("setting");
        QTest::addColumn<QByteArray>("property");
        QTest::addColumn<QByteArray>("signal");
        QTest::addColumn<QVariant>("before");
        QTest::addColumn<QVariant>("after");
        QTest::addColumn<QVariant>("beforeUi");
        QTest::addColumn<QVariant>("afterUi");
        auto row = [](const char* pane, const char* title, const char* setting, const char* property,
                      const char* signal, QVariant before, QVariant after, QVariant beforeUi = {}, QVariant afterUi = {}) {
            QTest::newRow(setting) << QString::fromLatin1(pane) << QString::fromLatin1(title)
                << QByteArray(setting) << QByteArray(property) << QByteArray(signal) << before << after
                << (beforeUi.isValid() ? beforeUi : before) << (afterUi.isValid() ? afterUi : after);
        };
        row("MediaOverlayPane", "Enable media overlay", "enableMediaOverlay", "checked", "clicked", true, false);
        row("MediaOverlayPane", "Overlay size", "mediaOverlaySize", "currentIndex", "activated", 1, 2);
        row("AppearancePane", "Panel position", "panelPosition", "currentIndex", "activated", 1, 2);
        row("AppearancePane", "Panel theme", "panelStyle", "currentIndex", "activated", 0, 1);
        row("AppearancePane", "Tray icon theme", "trayIconTheme", "currentIndex", "activated", 0, 1);
        row("AppearancePane", "Tray icon style", "iconStyle", "currentIndex", "activated", 0, 4);
        row("AppearancePane", "Taskbar offset", "taskbarOffset", "value", "valueModified", 0, 20);
        row("AppearancePane", "Panel X margin", "xAxisMargin", "value", "valueModified", 12, 20);
        row("AppearancePane", "Panel Y margin", "yAxisMargin", "value", "valueModified", 12, 20);
        row("AppearancePane", "Show audio level", "showAudioLevel", "checked", "clicked", true, false);
        row("ComponentsPane", "Remember application volume levels", "rememberApplicationVolumes",
            "checked", "clicked", false, true);
        row("AppearancePane", "Panel animations", "panelAnimationsEnabled", "checked", "clicked", true, false);
        row("AppearancePane", "Settings page animations", "settingsAnimationsEnabled", "checked", "clicked", true, false);
        row("GeneralPane", "Settings startup page", "settingsStartupPage", "currentIndex", "activated", 0, 2);
        row("GeneralPane", "Open settings on tray double-click", "trayDoubleClickOpensSettings", "checked", "clicked", true, false);
        row("GeneralPane", "Show power action confirmation", "showPowerDialogConfirmation", "checked", "clicked", true, false);
        row("GeneralPane", "Power action confirmation timeout (seconds)", "powerDialogTimeout", "value", "valueModified", 30, 40);
        row("GeneralPane", "Slider wheel sensivity", "sliderWheelSensivity", "value", "valueModified", 2, 3);
        row("GeneralPane", "DDC/CI brightness update rate", "ddcciQueueDelay", "currentIndex", "activated", 500, 100, 0, 2);
        row("CommAppsPane", "ChatMix volume", "chatMixValue", "value", "wheelChanged", 50, 65);
        row("CommAppsPane", "Restored volume", "chatmixRestoreVolume", "value", "wheelChanged", 80, 60);
        row("HeadsetControlPane", "Notification on low battery", "headsetcontrolLowBatteryThreshold", "value", "valueModified", 25, 20);
        row("HeadsetControlPane", "Notification on low battery", "enableNotifications", "checked", "clicked", false, true);
        row("HeadsetControlPane", "Show battery status in panel footer", "displayBatteryFooter", "checked", "clicked", true, false);
        row("HeadsetControlPane", "Equalizer Preset", "headsetcontrolEqualizerPreset", "currentIndex", "activated", 0, 1);
        row("HeadsetControlPane", "Inactive time (minutes)", "headsetcontrolInactiveTime", "value", "wheelChanged", 30, 40);
        row("HeadsetControlPane", "Lights", "headsetcontrolLights", "checked", "clicked", true, false);
        row("HeadsetControlPane", "Light color", "headsetcontrolLightColor", "selectedColor", "accepted",
            QString("#ffffff"), QString("#12abef"), QColor("#ffffff"), QColor("#12abef"));
        row("HeadsetControlPane", "Rotate-to-Mute", "headsetcontrolRotateToMute", "checked", "clicked", true, false);
        row("HeadsetControlPane", "Headset volume", "headsetcontrolHeadsetVolume", "value", "wheelChanged", -1, 40, 0, 40);
        row("HeadsetControlPane", "Sidetone", "headsetcontrolSidetone", "value", "wheelChanged", 0, 40);
        row("HeadsetControlPane", "Voice Prompts", "headsetcontrolVoicePrompts", "checked", "clicked", true, false);
        row("HeadsetControlPane", "Noise cancelling", "headsetcontrolAnc", "currentIndex", "activated", -1, 2, 0, 3);
        row("HeadsetControlPane", "Noise cancelling at power-on", "headsetcontrolAncStartupMode", "currentIndex", "activated", -1, 3, 0, 4);
        row("HeadsetControlPane", "Microphone volume", "headsetcontrolMicVolume", "value", "valueModified", -1, 0, -1, 0);
        row("HeadsetControlPane", "Microphone noise filter", "headsetcontrolNoiseFilter", "currentIndex", "activated", -1, 0, 0, 1);
        row("HeadsetControlPane", "Volume limiter", "headsetcontrolVolumeLimiter", "currentIndex", "activated", -1, 0, 0, 1);
        row("HeadsetControlPane", "Mic mute LED brightness", "headsetcontrolMicMuteLedBrightness", "currentIndex", "activated", -1, 0, 0, 1);
        row("HeadsetControlPane", "Bluetooth on at power-on", "headsetcontrolBluetoothWhenPoweredOn", "currentIndex", "activated", -1, 0, 0, 1);
        row("HeadsetControlPane", "Bluetooth call volume", "headsetcontrolBluetoothCallVolume", "value", "valueModified", -1, 0, -1, 0);
        row("HeadsetControlPane", "Fetch rate (seconds)", "headsetcontrolFetchRate", "value", "valueModified", 60, 120);
    }

    void rejectedEditor()
    {
        QFETCH(QString, pane); QFETCH(QString, title); QFETCH(QByteArray, setting);
        QFETCH(QByteArray, property); QFETCH(QByteArray, signal);
        QFETCH(QVariant, before); QFETCH(QVariant, after); QFETCH(QVariant, beforeUi); QFETCH(QVariant, afterUi);
        auto* settings = UserSettings::instance();
        if (setting == "trayIconTheme")
            settings->setIconStyle(0);
        QVERIFY(settings->setProperty(setting.constData(), before));
        QVERIFY(loadPane(pane));
        if (setting == "headsetcontrolHeadsetVolume") {
            auto* headset = m_engine->singletonInstance<QObject*>(m_headsetType);
            QVERIFY(headset->setProperty("canReadHeadsetVolume", false));
        }
        auto* control = editor(m_pane.get(), title, property.constData());
        QVERIFY2(control, qPrintable(title));
        QCOMPARE(control->property(property.constData()), beforeUi);
        const auto metaProperty = settings->metaObject()->property(settings->metaObject()->indexOfProperty(setting.constData()));
        QSignalSpy changed(settings, metaProperty.notifySignal());
        QSignalSpy failed(settings, &UserSettings::saveFailed);
        {
            const HANDLE lock = lockPreferences();
            QVERIFY(lock != INVALID_HANDLE_VALUE);
            const auto unlock = qScopeGuard([&] { CloseHandle(lock); });
            QVERIFY(edit(control, property.constData(), afterUi, signal));
            QCOMPARE(settings->property(setting.constData()), before);
            QCOMPARE(control->property(property.constData()), beforeUi);
            QCOMPARE(changed.size(), 0);
            QCOMPARE(failed.size(), 1);
            if (pane == "CommAppsPane") {
                QCOMPARE(audio()->property("applyCount").toInt(), 0);
                QCOMPARE(audio()->property("restoreCount").toInt(), 0);
            }
        }
        // Windows can briefly retain another sharing lock after our handle closes.
        QTRY_VERIFY((settings->property(setting.constData()) == after
                     || edit(control, property.constData(), afterUi, signal))
                    && settings->property(setting.constData()) == after);
        QCOMPARE(settings->property(setting.constData()), after);
        QCOMPARE(control->property(property.constData()), afterUi);
        QCOMPARE(changed.size(), 1);
        QTRY_VERIFY((settings->property(setting.constData()) == before
                     || settings->setProperty(setting.constData(), before))
                    && settings->property(setting.constData()) == before);
        QTRY_COMPARE(control->property(property.constData()), beforeUi);
    }

    void rejectedChatMixToggle_data()
    {
        QTest::addColumn<bool>("activatedToggle");
        QTest::addColumn<bool>("before");
        QTest::newRow("enable") << false << false;
        QTest::newRow("disable") << false << true;
        QTest::newRow("deactivate") << true << true;
    }

    void rememberedApplicationVolumesCanBeCleared()
    {
        auto* settings = UserSettings::instance();
        settings->setRememberApplicationVolumes(true);
        QVERIFY(loadPane("ComponentsPane"));
        auto* card = findObject(m_pane.get(), "title", "Clear remembered application volumes");
        QVERIFY(card);
        auto* button = findObject(card, "text", "Clear");
        QVERIFY(button);
        QCOMPARE(audio()->property("clearRememberedVolumesCount").toInt(), 0);
        QVERIFY(QMetaObject::invokeMethod(button, "click"));
        QCOMPARE(audio()->property("clearRememberedVolumesCount").toInt(), 1);
    }

    void rejectedOverlayPosition()
    {
        auto* settings = UserSettings::instance();
        settings->setMediaOverlayPosition(0);
        QVERIFY(loadPane("MediaOverlayPane"));
        QList<QObject*> buttons;
        for (auto* child : m_pane->findChildren<QObject*>()) {
            if (child->inherits("QQuickRadioButton"))
                buttons.append(child);
        }
        QCOMPARE(buttons.size(), 8);
        QVERIFY(buttons[0]->property("checked").toBool());
        {
            const HANDLE lock = lockPreferences();
            QVERIFY(lock != INVALID_HANDLE_VALUE);
            const auto unlock = qScopeGuard([&] { CloseHandle(lock); });
            QVERIFY(QMetaObject::invokeMethod(buttons[1], "click"));
            QCOMPARE(settings->mediaOverlayPosition(), 0);
            QVERIFY(buttons[0]->property("checked").toBool());
            QVERIFY(!buttons[1]->property("checked").toBool());
        }
        QVERIFY(QMetaObject::invokeMethod(buttons[1], "click"));
        QCOMPARE(settings->mediaOverlayPosition(), 1);
        QVERIFY(!buttons[0]->property("checked").toBool());
        QVERIFY(buttons[1]->property("checked").toBool());
        settings->setMediaOverlayPosition(2);
        QVERIFY(!buttons[1]->property("checked").toBool());
        QVERIFY(buttons[2]->property("checked").toBool());
    }

    void rejectedChatMixToggle()
    {
        QFETCH(bool, activatedToggle); QFETCH(bool, before);
        auto* settings = UserSettings::instance();
        settings->setChatMixEnabled(before);
        QVERIFY(loadPane("CommAppsPane"));
        auto* control = editor(m_pane.get(), activatedToggle ? "Activate ChatMix" : "Use ChatMix volume", "checked");
        QVERIFY(control);
        {
            const HANDLE lock = lockPreferences();
            QVERIFY(lock != INVALID_HANDLE_VALUE);
            const auto unlock = qScopeGuard([&] { CloseHandle(lock); });
            QVERIFY(edit(control, "checked", !before, "clicked"));
            QCOMPARE(control->property("checked").toBool(), before);
            QCOMPARE(settings->chatMixEnabled(), before);
            QVERIFY(settings->activateChatmix());
            QCOMPARE(audio()->property("applyCount").toInt(), 0);
            QCOMPARE(audio()->property("restoreCount").toInt(), 0);
        }
        // Allow transient sharing locks to clear, as in rejectedEditor. Stop retrying once
        // the switch accepts the edit, so a partial deactivation still fails the checks below.
        QTRY_VERIFY((control->property("checked").toBool() != before
                     || edit(control, "checked", !before, "clicked"))
                    && control->property("checked").toBool() == !before);
        QCOMPARE(settings->chatMixEnabled(), !before);
        QCOMPARE(audio()->property("applyCount").toInt(), before ? 0 : 1);
        QCOMPARE(audio()->property("restoreCount").toInt(), before ? 1 : 0);
    }

    void rejectedActivation_data()
    {
        QTest::addColumn<bool>("partial");
        QTest::newRow("first-write") << false;
        QTest::newRow("second-write") << true;
    }

    void rejectedActivation()
    {
        QFETCH(bool, partial);
        auto* settings = UserSettings::instance();
        settings->setActivateChatmix(false);
        settings->setChatMixEnabled(false);
        QVERIFY(loadPane("CommAppsPane"));
        auto* control = editor(m_pane.get(), "Activate ChatMix", "checked");
        QVERIFY(control);
        QVERIFY(edit(control, "checked", true, "clicked"));
        QCOMPARE(control->property("checked").toBool(), false);
        auto* dialog = findObject(m_pane.get(), "title", "Enable ChatMix Warning");
        QVERIFY(dialog);
        auto* button = findObject(dialog, "text", "Activate");
        QVERIFY(button);
        HANDLE lock = partial ? INVALID_HANDLE_VALUE : lockPreferences();
        if (!partial)
            QVERIFY(lock != INVALID_HANDLE_VALUE);
        const auto connection = connect(settings, &UserSettings::activateChatmixChanged, this, [&] {
            if (partial)
                lock = lockPreferences();
        });
        {
            const auto release = qScopeGuard([&] {
                disconnect(connection);
                if (lock != INVALID_HANDLE_VALUE)
                    CloseHandle(lock);
            });
            QVERIFY(QMetaObject::invokeMethod(button, "clicked"));
            QVERIFY(lock != INVALID_HANDLE_VALUE);
            QCOMPARE(settings->activateChatmix(), partial);
            QVERIFY(!settings->chatMixEnabled());
            QVERIFY(dialog->property("visible").toBool());
            QCOMPARE(audio()->property("applyCount").toInt(), 0);
            QCOMPARE(audio()->property("restoreCount").toInt(), 0);
        }
        QVERIFY(QMetaObject::invokeMethod(button, "clicked"));
        QVERIFY(settings->activateChatmix());
        QVERIFY(settings->chatMixEnabled());
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QCOMPARE(audio()->property("applyCount").toInt(), 1);
        QCOMPARE(audio()->property("appliedVolume").toInt(), settings->chatMixValue());
    }
};

int main(int argc, char** argv)
{
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QGuiApplication application(argc, argv);
    SettingsUiTests tests;
    return QTest::qExec(&tests, argc, argv);
}

#include "settings_ui_tests.moc"
