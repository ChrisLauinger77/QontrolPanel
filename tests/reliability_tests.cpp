#include <QtTest>
#include <QSignalSpy>
#include <QAbstractItemModelTester>
#include "audiomodels.h"
#include "applicationidentity.h"
#include "sessionindices.h"
#include "backgroundmutetracker.h"
#include "headsetlevelpolicy.h"
#include "headsetequalizer.h"
#include <limits>
#include <QTemporaryDir>
#include <QFile>
#include <QJsonObject>
#include <QJsonArray>
#include <atomic>
#include <thread>
#include <vector>
#include "jsonstore.h"
#include "logmanager.h"
#include "workerthreads.h"
#include "replybatch.h"
#include "updatestaging.h"
#ifdef Q_OS_WIN
#include "keyboardshortcutmanager.h"
#include "usersettings.h"
#ifdef QONTROLPANEL_AUDIO_POLICY_TESTS
#include "audiobridge.h"
#include "headsetcontrolmonitor.h"
#include "headsetcontrolbridge.h"
#endif
#ifdef QONTROLPANEL_LANGUAGE_TESTS
#include "languagebridge.h"
#include "updater.h"
#endif
#include <QScopeGuard>
#include <QTranslator>
#include <future>
#include <QStandardPaths>
#include <QUuid>
#include <QSettings>
#include <memory>
#endif

namespace
{
    // Installations that share chrome.exe but must remain independent mixer entries.
    const QString chromePath = "C:\\Program Files\\Google\\Chrome\\Application\\chrome.exe";
    const QString chromiumPath = "C:\\Users\\Test\\AppData\\Local\\Chromium\\Application\\chrome.exe";
    const QString slimjetPath = "C:\\Program Files\\Slimjet\\chrome.exe";

    AudioApplication testSession(const QString& id, const QString& name, const QString& path, int volume = 50,
                                 int streamIndex = 0)
    {
        AudioApplication app;
        app.id = id;
        app.name = name;
        app.executablePath = path;
        app.executableName = ApplicationIdentity::executableName(path);
        app.executableId = ApplicationIdentity::forSession(path, name);
        app.volume = volume;
        app.streamIndex = streamIndex;
        return app;
    }

    [[maybe_unused]] AudioApplication testSystemSounds()
    {
        AudioApplication app;
        app.id = "system_sounds";
        app.name = "System sounds";
        app.executableName = "System sounds";
        app.executableId = ApplicationIdentity::systemSounds();
        app.volume = 80;
        app.isSystemSounds = true;
        return app;
    }

    QModelIndex groupIndex(const QAbstractItemModel* model, const QString& executableId)
    {
        for (int row = 0; row < model->rowCount(); ++row) {
            const QModelIndex index = model->index(row, 0);
            if (index.data(GroupedApplicationModel::ExecutableIdRole).toString() == executableId)
                return index;
        }
        return {};
    }
} // namespace

class FakeWorker : public QObject
{
    Q_OBJECT
public:
    std::atomic<int>* operations;
    std::atomic<bool>* cleaned;
    std::atomic<bool>* destroyed;
    ~FakeWorker() override { destroyed->store(QThread::currentThread() == thread()); }
public slots:
    void cleanup() { cleaned->store(QThread::currentThread() == thread() && operations->load() == 20); }
};

class SynchronousReply : public QNetworkReply
{
public:
    int* aborted;
    void abort() override
    {
        ++*aborted;
        emit finished();
    }
    qint64 readData(char*, qint64) override { return -1; }
};

class ReliabilityTests : public QObject
{
    Q_OBJECT
#ifdef Q_OS_WIN
    std::unique_ptr<KeyboardShortcutManager> m_shortcuts;
#ifdef QONTROLPANEL_AUDIO_POLICY_TESTS
    std::unique_ptr<AudioBridge> m_audio;
#endif
    QString m_originalApplicationName;
    QString m_shortcutDataDirectory;
    bool m_originalTestMode = false;
    QTemporaryDir m_preferencesDirectory;
    QSettings::Format m_originalSettingsFormat = QSettings::NativeFormat;
    QString m_preferencesPath;

    static bool shortcutIsAvailable(UINT key)
    {
        bool available = false;
        std::thread([&] {
            constexpr int probeId = 0x3fff;
            available = RegisterHotKey(nullptr, probeId, MOD_CONTROL | MOD_ALT | MOD_SHIFT, key) != 0;
            if (available)
                UnregisterHotKey(nullptr, probeId);
        }).join();
        return available;
    }
#endif
private slots:
    void equalizerCurveClampingAndValidation()
    {
        const HeadsetEqualizer::Layout layout{10, 0, 0.5, -12, 12};
        const QVariantList input{-100, -11.8, -1.24, -0.25, 0, 0.24, 0.26, 1.25, 11.9, 100};
        const QVariantList expected{-12.0, -12.0, -1.0, 0.0, 0.0, 0.0, 0.5, 1.5, 12.0, 12.0};
        QCOMPARE(HeadsetEqualizer::clamp(input, layout), expected);
        QVERIFY(HeadsetEqualizer::clamp({0, 0}, layout).isEmpty());
        auto invalid = input;
        for (const auto& value : {QVariant(std::numeric_limits<double>::quiet_NaN()),
                                 QVariant(std::numeric_limits<double>::infinity()), QVariant("1"), QVariant(true)}) {
            invalid[0] = value;
            QVERIFY(HeadsetEqualizer::clamp(invalid, layout).isEmpty());
        }
        auto badLayout = layout;
        badLayout.step = 0;
        QVERIFY(HeadsetEqualizer::clamp(input, badLayout).isEmpty());
        badLayout = layout;
        badLayout.count = 65;
        QVERIFY(!badLayout.valid());
        badLayout = layout;
        badLayout.baseline = 13;
        QVERIFY(!badLayout.valid());
        const HeadsetEqualizer::Layout offset{2, 5, 0.5, 2, 8};
        QCOMPARE(HeadsetEqualizer::clamp({1, 5.3}, offset), QVariantList({2.0, 5.5}));
    }

    void equalizerStorageSchemaAndModel()
    {
        const QVariantMap entry{{"custom", true}, {"preset", 1}, {"bands", QVariantList{0.5, -2.0}}};
        const QVariantMap entries{{"1234:5678:Headset A", entry}, {"1234:5679:Headset B", entry}};
        QCOMPARE(HeadsetEqualizer::stored(entries).value(), entries);
        auto invalidEntry = entry;
        invalidEntry["bands"] = QVariantList{};
        QVERIFY(!HeadsetEqualizer::stored(QVariantMap{{"device", invalidEntry}}));
        invalidEntry = entry;
        invalidEntry["bands"] = QVariantList{std::numeric_limits<double>::infinity()};
        QVERIFY(!HeadsetEqualizer::stored(QVariantMap{{"device", invalidEntry}}));
        invalidEntry = entry;
        invalidEntry["preset"] = -1;
        QVERIFY(!HeadsetEqualizer::stored(QVariantMap{{"device", invalidEntry}}));
        QVERIFY(!HeadsetEqualizer::stored(QVariantList{}));
        QVERIFY(!HeadsetEqualizer::stored(QVariantMap{{"", entry}}));
        HeadsetEqualizerModel model;
        QAbstractItemModelTester tester(&model, QAbstractItemModelTester::FailureReportingMode::QtTest);
        model.setBands({0.0, 1.0});
        const QPersistentModelIndex band = model.index(0);
        QSignalSpy reset(&model, &QAbstractItemModel::modelReset);
        QSignalSpy changed(&model, &QAbstractItemModel::dataChanged);
        model.setBands({0.5, 1.0});
        QCOMPARE(reset.size(), 0);
        QCOMPARE(changed.size(), 1);
        QVERIFY(band.isValid());
        QCOMPARE(band.data(Qt::UserRole).toDouble(), 0.5);
        model.setBands({0.5, 1.0});
        QCOMPARE(changed.size(), 1);
        model.setBands({0.0, 0.0}, true);
        QCOMPARE(reset.size(), 1);
        QVERIFY(!band.isValid());
    }

    void headsetLevelAdoptVersusApply_data()
    {
        QTest::addColumn<bool>("readable");
        QTest::addColumn<int>("observed");
        QTest::addColumn<int>("lastApplied");
        QTest::addColumn<int>("desired");
        QTest::addColumn<bool>("userRequested");
        QTest::addColumn<int>("action");
        using A = HeadsetLevelPolicy::Action;
        QTest::newRow("first-read-keeps-device-level") << true << 85 << -1 << 0 << false << int(A::Adopt);
        QTest::newRow("external-change-wins") << true << 32 << 85 << 85 << false << int(A::Adopt);
        QTest::newRow("external-change-cancels-pending-retry") << true << 32 << 85 << 64 << true << int(A::Adopt);
        QTest::newRow("matching-read-allows-user-edit") << true << 85 << 85 << 64 << true << int(A::Apply);
        QTest::newRow("matching-level-needs-no-write") << true << 85 << 85 << 85 << false << int(A::None);
        QTest::newRow("failed-initial-read-does-not-restore-zero") << true << -1 << -1 << 0 << false << int(A::None);
        QTest::newRow("invalid-read-does-not-restore-zero") << true << 129 << -1 << 0 << false << int(A::None);
        QTest::newRow("explicit-edit-without-read") << true << -1 << -1 << 64 << true << int(A::Apply);
        QTest::newRow("write-only-retains-restoration") << false << -1 << -1 << 0 << false << int(A::Apply);
        QTest::newRow("write-only-skips-duplicate") << false << -1 << 64 << 64 << false << int(A::None);
        QTest::newRow("device-muted-to-zero") << true << 0 << 85 << 85 << false << int(A::Adopt);
        QTest::newRow("readable-unset-adopts") << true << 77 << -1 << -1 << false << int(A::Adopt);
        QTest::newRow("write-only-unset-skips") << false << -1 << -1 << -1 << false << int(A::None);
        QTest::newRow("unset-cancels-pending-write") << true << -1 << 77 << -1 << true << int(A::None);
        QTest::newRow("write-only-unset-with-baseline") << false << -1 << 77 << -1 << false << int(A::None);
    }

    void headsetLevelAdoptVersusApply()
    {
        QFETCH(bool, readable);
        QFETCH(int, observed);
        QFETCH(int, lastApplied);
        QFETCH(int, desired);
        QFETCH(bool, userRequested);
        QFETCH(int, action);
        QCOMPARE(int(HeadsetLevelPolicy::decide(readable, observed, lastApplied, desired, userRequested)), action);
    }
#ifdef Q_OS_WIN
    void initTestCase()
    {
        // Keep native hotkey tests completely separate from the user's preferences.
        QVERIFY(m_preferencesDirectory.isValid());
        m_originalSettingsFormat = QSettings::defaultFormat();
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_preferencesDirectory.path());
        QSettings::setPath(QSettings::IniFormat, QSettings::SystemScope, m_preferencesDirectory.path());
        QSettings preferences(QSettings::IniFormat, QSettings::UserScope, "ChrisLauinger77", "QontrolPanel");
        preferences.setValue("enableDeviceManager", false);
        preferences.setValue("enableApplicationMixer", false);
        preferences.setValue("headsetcontrolMonitoring", false);
        preferences.setValue("globalShortcutsEnabled", true);
        preferences.setValue("autoUpdateTranslations", false);
        preferences.setValue("autoFetchForAppUpdates", false);
        preferences.sync();
        QCOMPARE(preferences.status(), QSettings::NoError);
        m_preferencesPath = preferences.fileName();
        m_originalApplicationName = QCoreApplication::applicationName();
        m_originalTestMode = QStandardPaths::isTestModeEnabled();
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setApplicationName("QontrolPanelShortcutTests-" + QUuid::createUuid().toString(QUuid::WithoutBraces));
        m_shortcutDataDirectory = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
        QVERIFY(!QDir(m_shortcutDataDirectory).exists());
    }
    void init()
    {
        // The singleton survives individual tests, including failed assertions. Reset it before
        // creating a manager, using keys separate from both the app defaults and F20-F23 below.
        auto* settings = UserSettings::instance();
        QSignalSpy failed(settings, &UserSettings::saveFailed);
        constexpr int modifiers = Qt::ControlModifier | Qt::AltModifier | Qt::ShiftModifier;
        settings->setPanelShortcutKey(Qt::Key_F17);
        settings->setPanelShortcutModifiers(modifiers);
        settings->setChatMixShortcutKey(Qt::Key_F18);
        settings->setChatMixShortcutModifiers(modifiers);
        settings->setMicMuteShortcutKey(Qt::Key_F19);
        settings->setMicMuteShortcutModifiers(modifiers);
        settings->setGlobalShortcutsEnabled(true);
        settings->setLanguageIndex(0);
        settings->setRememberApplicationVolumes(false);
        QCOMPARE(failed.size(), 0);
    }
    void cleanup()
    {
#ifdef QONTROLPANEL_AUDIO_POLICY_TESTS
        m_audio.reset();
#endif
        m_shortcuts.reset();
        if (QDir(m_shortcutDataDirectory).exists())
            QVERIFY(QDir(m_shortcutDataDirectory).removeRecursively());
    }
    void cleanupTestCase()
    {
        QSettings::setDefaultFormat(m_originalSettingsFormat);
        QCoreApplication::setApplicationName(m_originalApplicationName);
        QStandardPaths::setTestModeEnabled(m_originalTestMode);
    }
#ifdef QONTROLPANEL_AUDIO_POLICY_TESTS
    void deviceSwitchByIdRejectsStaleOrWrongKind_data()
    {
        QTest::addColumn<bool>("isInput");
        QTest::newRow("outputs") << false;
        QTest::newRow("inputs") << true;
    }
    void deviceSwitchByIdRejectsStaleOrWrongKind()
    {
        QFETCH(bool, isInput);
        m_shortcuts.reset(KeyboardShortcutManager::instance());
        m_audio.reset(AudioBridge::instance());
        QVERIFY(!m_audio->isReady()); // Audio workers remain disabled; no real devices are touched.
        AudioDevice output;
        output.id = "test:output";
        AudioDevice input;
        input.id = "test:input";
        input.isInput = true;
        m_audio->outputDevices()->setDevices({output, input});
        m_audio->inputDevices()->setDevices({output, input});
        const auto select = [&](const QString& id) {
            if (isInput)
                m_audio->setInputDeviceById(id);
            else
                m_audio->setOutputDeviceById(id);
        };
        auto* logger = LogManager::instance();
        logger->clearLogs();
        const auto before = logger->snapshot();
        select({});
        select("unknown");
        select(isInput ? output.id : input.id);
        QCOMPARE(logger->snapshot(), before); // Rejected IDs never reach the switch request path.
        select(isInput ? input.id : output.id);
        QCOMPARE(logger->snapshot().size(), before.size() + 2); // Both roles are requested.
        const auto after = logger->snapshot();
        for (int role = 0; role < 2; ++role) {
            const auto message = after[role].toMap().value("message").toString();
            QVERIFY(message.contains(isInput ? "input device switch id=test:input" : "output device switch id=test:output"));
            QVERIFY(message.endsWith(role == 0 ? "communicationsRole=false" : "communicationsRole=true"));
        }
        (isInput ? m_audio->inputDevices() : m_audio->outputDevices())->setDevices({});
        select(isInput ? input.id : output.id);
        QCOMPARE(logger->snapshot(), after); // A removed device cannot be selected by a stale action.
    }
    void equalizerSettingsPersistPerDeviceAndKeepCustomCurve()
    {
        auto* settings = UserSettings::instance();
        settings->setHeadsetcontrolMonitoring(false);
        settings->setHeadsetcontrolEqualizers({});
        auto* bridge = HeadsetControlBridge::instance();
        const auto cleanup = qScopeGuard([&] {
            delete bridge;
            drainRetiredWorkerThreads();
        });
        HeadsetControlState state;
        state.anyDeviceFound = true;
        state.hasEqualizerCapability = true;
        state.hasEqualizerPresetsCapability = true;
        state.activeDeviceKey = "1234:5678:Headset A";
        state.equalizerLayout = {10, 0, 0.5, -12, 12};
        state.equalizerPresetNames = {"Flat", "Bass"};
        const QVariantList flat{0., 0., 0., 0., 0., 0., 0., 0., 0., 0.};
        const QVariantList bass{6., 4., 2., 0., 0., 0., 0., 0., 0., 0.};
        state.equalizerPresetCurves = {QVariant(flat), QVariant(bass)};
        const auto applyState = [&] {
            return QMetaObject::invokeMethod(bridge, "applyState", Qt::DirectConnection,
                                             Q_ARG(HeadsetControlState, state));
        };
        QVERIFY(applyState());
        QCOMPARE(bridge->equalizerBands()->rowCount(), 10);
        QVERIFY(settings->headsetcontrolEqualizers().isEmpty()); // Merely opening writes nothing.
        bridge->startEqualizerFromPreset(1);
        QVERIFY(bridge->customEqualizerEnabled());
        QCOMPARE(bridge->equalizerBands()->index(0, 0).data(Qt::UserRole).toDouble(), 6.0);
        bridge->setEqualizerBand(state.activeDeviceKey, 0, 50);
        QCOMPARE(bridge->equalizerBands()->index(0, 0).data(Qt::UserRole).toDouble(), 12.0);
        bridge->setEqualizerBand(state.activeDeviceKey, 1, 0.26);
        auto a = settings->headsetcontrolEqualizers().value(state.activeDeviceKey).toMap();
        QCOMPARE(a.value("bands").toList().at(1).toDouble(), 0.5);
        QSettings persisted(QSettings::IniFormat, QSettings::UserScope, "ChrisLauinger77", "QontrolPanel");
        const auto reloaded = HeadsetEqualizer::stored(persisted.value("headsetcontrolEqualizers"));
        QVERIFY(reloaded);
        QCOMPARE(*reloaded, settings->headsetcontrolEqualizers());
        QSignalSpy changes(settings, &UserSettings::headsetcontrolEqualizersChanged);
        bridge->setEqualizerBand(state.activeDeviceKey, 1, 0.3); // Same snapped curve.
        bridge->setEqualizerBand("old-device", 0, 1);
        bridge->setEqualizerBand(state.activeDeviceKey, 10, 1);
        bridge->setEqualizerBand(state.activeDeviceKey, 0, std::numeric_limits<double>::quiet_NaN());
        QCOMPARE(changes.size(), 0);
        bridge->setEqualizerPreset(0);
        QVERIFY(!bridge->customEqualizerEnabled());
        QCOMPARE(settings->headsetcontrolEqualizers().value(state.activeDeviceKey).toMap().value("bands"), a.value("bands"));
        bridge->setCustomEqualizerEnabled(true);
        QVERIFY(bridge->customEqualizerEnabled());
        state.activeDeviceKey = "1234:5679:Headset B";
        QVERIFY(applyState());
        QVERIFY(!bridge->customEqualizerEnabled());
        bridge->setEqualizerBand(state.activeDeviceKey, 0, -4);
        QCOMPARE(settings->headsetcontrolEqualizers().size(), 2);
        state.activeDeviceKey = "1234:5678:Headset A";
        QVERIFY(applyState());
        QCOMPARE(bridge->equalizerBands()->index(0, 0).data(Qt::UserRole).toDouble(), 12.0);
        QVERIFY(bridge->customEqualizerEnabled());
        state = {};
        QVERIFY(applyState());
        QCOMPARE(bridge->equalizerBands()->rowCount(), 0);
        QVERIFY(!bridge->hasEqualizerCapability());
    }

    void equalizerLayoutIsRefreshedOnSameDeviceAfterPreset_data()
    {
        QTest::addColumn<bool>("custom");
        QTest::newRow("preset-reveals-layout") << false;
        QTest::newRow("saved-curve-bootstraps-layout") << true;
    }

    void equalizerLayoutIsRefreshedOnSameDeviceAfterPreset()
    {
        QFETCH(bool, custom);
        const bool wasEnabled = headsetcontrol::isTestDeviceEnabled();
        const int previousProfile = headsetcontrol::getTestProfile();
        bool presetApplied = false;
        const headsetcontrol::Headset* firstDevice = nullptr;
        bool sameDevice = true;
        HeadsetControlMonitor monitor(nullptr, [&] {
            // Simulate metadata learned only on the current discovered handle.
            presetApplied = false;
            firstDevice = nullptr;
            auto devices = headsetcontrol::discover();
            std::erase_if(devices, [](const auto& headset) {
                return headset.vendorId() != 0xF00B || headset.productId() != 0xA00C;
            });
            return devices;
        }, [&](const headsetcontrol::Headset& headset) -> std::optional<EqualizerInfo> {
            if (!firstDevice) firstDevice = &headset;
            sameDevice = sameDevice && firstDevice == &headset;
            return presetApplied ? headset.getEqualizerInfo() : std::nullopt;
        });
        const auto cleanup = qScopeGuard([&] {
            monitor.stopMonitoring();
            headsetcontrol::enableTestDevice(wasEnabled);
            headsetcontrol::setTestProfile(previousProfile);
        });
        connect(&monitor, &HeadsetControlMonitor::equalizerApplied, &monitor,
                [&](bool curve) { if (!curve) presetApplied = true; });
        QSignalSpy writes(&monitor, &HeadsetControlMonitor::equalizerApplied);
        monitor.setTestProfile(6); // Write-only preset: saved selections are restored.
        monitor.setTestModeEnabled(true);
        monitor.startMonitoring();
        const auto key = monitor.snapshot().activeDeviceKey;
        QCOMPARE(monitor.snapshot().equalizerLayout.count, 0);
        QVariantList bands{0., 0., 0., 0., 0., 0., 0., 0., 0., 0.};
        monitor.setDesiredSettings({{"equalizers", QVariantMap{{key, QVariantMap{
            {"custom", custom}, {"preset", 1}, {"bands", bands}}}}}});
        QVERIFY(sameDevice);
        QCOMPARE(monitor.snapshot().equalizerLayout.count, 10);
        QCOMPARE(writes.size(), custom ? 2 : 1);
        QCOMPARE(writes.first().at(0).toBool(), false);
        if (custom) QCOMPARE(writes.last().at(0).toBool(), true);
        else {
            monitor.requestRefresh();
            QCOMPARE(monitor.snapshot().equalizerLayout.count, 10); // Preset mode retains editor access.
            monitor.setDesiredSettings({{"equalizers", QVariantMap{{key, QVariantMap{
                {"custom", false}, {"preset", 1}, {"bands", bands}}}}}});
            QCOMPARE(monitor.snapshot().equalizerLayout.count, 10); // Reselecting the preset is harmless.
            QCOMPARE(writes.size(), 1);
            // Also cover choosing a preset first, then switching to custom mode
            // on a replacement handle that has not learned its layout yet.
            monitor.setDesiredSettings({{"equalizers", QVariantMap{{key, QVariantMap{
                {"custom", true}, {"preset", 1}, {"bands", bands}}}}}});
            QCOMPARE(writes.size(), 3);
            QCOMPARE(writes.last().at(0).toBool(), true);
        }
        for (int poll = 0; poll < 2; ++poll) {
            const int previousWrites = writes.size();
            monitor.requestRefresh();
            QVERIFY(sameDevice);
            QCOMPARE(monitor.snapshot().equalizerLayout.count, 10);
            QCOMPARE(writes.size(), previousWrites); // Metadata retention requires no polling writes.
            bands[0] = 0.5 * (poll + 1);
            monitor.setDesiredSettings({{"equalizers", QVariantMap{{key, QVariantMap{
                {"custom", true}, {"preset", 1}, {"bands", bands}}}}}});
            QCOMPARE(writes.size(), previousWrites + 2);
            QCOMPARE(writes.at(previousWrites).at(0).toBool(), false);
            QCOMPARE(writes.last().at(0).toBool(), true); // Bootstrap always restores the pending curve.
            monitor.setDesiredSettings({});
            QCOMPARE(writes.size(), previousWrites + 2); // Same-handle echoes remain deduplicated.
        }
    }

    void equalizerMonitorWritesChangedCurveOnceAndRetriesFailures()
    {
        const bool wasEnabled = headsetcontrol::isTestDeviceEnabled();
        const int previousProfile = headsetcontrol::getTestProfile();
        bool connected = true;
        HeadsetControlMonitor monitor(nullptr, [&] {
            auto devices = headsetcontrol::discover();
            std::erase_if(devices, [](const auto& headset) {
                return headset.vendorId() != 0xF00B || headset.productId() != 0xA00C;
            });
            return connected ? std::move(devices) : std::vector<headsetcontrol::Headset>{};
        });
        const auto cleanup = qScopeGuard([&] {
            monitor.stopMonitoring();
            headsetcontrol::enableTestDevice(wasEnabled);
            headsetcontrol::setTestProfile(previousProfile);
        });
        monitor.setTestProfile(6); // Write-only preset: saved selections are restored.
        monitor.setTestModeEnabled(true);
        QSignalSpy writes(&monitor, &HeadsetControlMonitor::equalizerApplied);
        QSignalSpy errors(&monitor, &HeadsetControlMonitor::operationErrorChanged);
        monitor.startMonitoring();
        const auto state = monitor.snapshot();
        QVERIFY(state.hasEqualizerCapability);
        QCOMPARE(state.equalizerLayout.count, 10);
        QCOMPARE(state.equalizerLayout.minimum, -12.0);
        QCOMPARE(state.equalizerLayout.maximum, 12.0);
        QCOMPARE(state.equalizerLayout.step, 0.5);
        QCOMPARE(writes.size(), 0);
        QVariantList curve{99., -99., 0.26, 0., 0., 0., 0., 0., 0., 0.};
        QVariantMap entry{{"custom", true}, {"preset", 0}, {"bands", curve}};
        auto send = [&] {
            monitor.setDesiredSettings({{"equalizers", QVariantMap{{state.activeDeviceKey, entry}}}});
        };
        send();
        QCOMPARE(writes.size(), 1);
        QCOMPARE(writes.last().at(0).toBool(), true);
        send();
        monitor.requestRefresh();
        QCOMPARE(writes.size(), 1); // Polling/settings echoes never replay an acknowledged curve.
        curve[0] = 12.0; curve[1] = -12.0; curve[2] = 0.5;
        entry["bands"] = curve;
        send();
        QCOMPARE(writes.size(), 1); // Clamping happens before acknowledgement comparison.
        curve[3] = 2.0; entry["bands"] = curve;
        send();
        QCOMPARE(writes.size(), 2);
        entry["custom"] = false;
        send();
        QCOMPARE(writes.size(), 3);
        QCOMPARE(writes.last().at(0).toBool(), false);
        entry["custom"] = true;
        send();
        QCOMPARE(writes.size(), 4); // Returning to the retained curve reapplies it.
        const auto workingEntry = entry;
        entry["bands"] = QVariantList{0.};
        send();
        QCOMPARE(writes.size(), 4);
        QVERIFY(errors.last().at(0).toString().contains("equalizerCurve"));
        entry = workingEntry;
        headsetcontrol::setTestProfile(1);
        curve[4] = -2.0; entry["bands"] = curve;
        for (int i = 0; i < 5; ++i) send();
        QCOMPARE(writes.size(), 4);
        QVERIFY(errors.last().at(0).toString().contains("retry limit"));
        headsetcontrol::setTestProfile(6);
        monitor.requestRefresh();
        QCOMPARE(writes.size(), 5);
        QVERIFY(errors.last().at(0).toString().isEmpty());
        connected = false;
        monitor.requestRefresh();
        QVERIFY(monitor.snapshot().activeDeviceKey.isEmpty());
        QCOMPARE(monitor.snapshot().equalizerLayout.count, 0);
        connected = true;
        monitor.requestRefresh();
        QCOMPARE(writes.size(), 6); // Restore once when the active device returns.
    }

    void sidetoneSwitchesPersistBeyond128Devices()
    {
        auto* settings = UserSettings::instance();
        const auto previous = settings->headsetcontrolSidetoneSwitches();
        const auto cleanup = qScopeGuard([&] { settings->setHeadsetcontrolSidetoneSwitches(previous); });
        QVariantMap switches;
        for (int i = 0; i < 128; ++i)
            switches.insert(QString("1234:%1:Test").arg(i, 4, 16, QChar('0')), true);
        settings->setHeadsetcontrolSidetoneSwitches(switches);
        QSignalSpy failures(settings, &UserSettings::saveFailed);
        switches.insert("1234:0080:Test", false);
        settings->setHeadsetcontrolSidetoneSwitches(switches);
        QCOMPARE(failures.size(), 0);
        QCOMPARE(settings->headsetcontrolSidetoneSwitches(), switches);
        QSettings persisted(QSettings::IniFormat, QSettings::UserScope, "ChrisLauinger77", "QontrolPanel");
        QCOMPARE(persisted.value("headsetcontrolSidetoneSwitches").toMap(), switches);
        settings->setHeadsetcontrolSidetoneSwitches({{"", true}});
        QCOMPARE(failures.size(), 1);
        QVERIFY(!settings->lastError().isEmpty());
        QCOMPARE(settings->headsetcontrolSidetoneSwitches(), switches);
    }

    void sidetoneBridgeRetainsLatestRequestUntilAcknowledged()
    {
        auto* settings = UserSettings::instance();
        settings->setHeadsetcontrolMonitoring(false);
        settings->setHeadsetcontrolSidetone(64);
        auto* bridge = HeadsetControlBridge::instance();
        const auto cleanup = qScopeGuard([&] {
            delete bridge;
            drainRetiredWorkerThreads();
        });
        HeadsetControlState state;
        state.anyDeviceFound = true;
        state.hasSidetoneCapability = true;
        state.activeDeviceKey = "1234:abcd:Levels";
        state.sidetoneMode = headsetcontrol::SidetoneMode::Levels;
        QVERIFY(QMetaObject::invokeMethod(bridge, "applyState", Qt::DirectConnection,
                                         Q_ARG(HeadsetControlState, state)));
        // Keep queued worker replies pending while simulating a burst of user input.
        for (int level = 65; level <= 69; ++level)
            bridge->setSidetone(level);
        QCOMPARE(bridge->pendingSidetoneLevel(), 69);
        state.sidetoneLevel = 65;
        state.sidetoneRequestRevision = 1;
        QVERIFY(QMetaObject::invokeMethod(bridge, "applyState", Qt::DirectConnection,
                                         Q_ARG(HeadsetControlState, state)));
        QCOMPARE(bridge->pendingSidetoneLevel(), 69);
        state.sidetoneLevel = 69;
        state.sidetoneRequestRevision = 5;
        QVERIFY(QMetaObject::invokeMethod(bridge, "applyState", Qt::DirectConnection,
                                         Q_ARG(HeadsetControlState, state)));
        QCOMPARE(bridge->pendingSidetoneLevel(), -1);
        QCOMPARE(bridge->sidetoneLevel(), 69);
        bridge->setSidetone(70);
        state.sidetoneRequestRevision = 6; // Latest command failed; reported level stays at 69.
        QVERIFY(QMetaObject::invokeMethod(bridge, "applyState", Qt::DirectConnection,
                                         Q_ARG(HeadsetControlState, state)));
        QCOMPARE(bridge->pendingSidetoneLevel(), -1);
        QCOMPARE(bridge->sidetoneLevel(), 69);
        bridge->setSidetone(71);
        state.sidetoneRequestRevision = 7;
        state.sidetoneLevel = 72; // Device quantisation wins once the command completes.
        QVERIFY(QMetaObject::invokeMethod(bridge, "applyState", Qt::DirectConnection,
                                         Q_ARG(HeadsetControlState, state)));
        QCOMPARE(bridge->pendingSidetoneLevel(), -1);
        QCOMPARE(bridge->sidetoneLevel(), 72);

        bridge->setSidetone(36);
        state.activeDeviceKey = "1234:abcd:Binary";
        state.sidetoneMode = headsetcontrol::SidetoneMode::OnOff;
        state.sidetoneLevel = -1;
        QVERIFY(QMetaObject::invokeMethod(bridge, "applyState", Qt::DirectConnection,
                                         Q_ARG(HeadsetControlState, state)));
        QCOMPARE(bridge->pendingSidetoneLevel(), -1);
        QCOMPARE(bridge->sidetoneMode(), QString("OnOff"));
        bridge->setSidetone(0);
        QCOMPARE(bridge->pendingSidetoneLevel(), 0);
        QCOMPARE(settings->headsetcontrolSidetoneSwitches().value(state.activeDeviceKey), QVariant(false));
        bridge->setSidetone(1);
        QCOMPARE(bridge->pendingSidetoneLevel(), 128);
        QCOMPARE(settings->headsetcontrolSidetoneSwitches().value(state.activeDeviceKey), QVariant(true));
        QCOMPARE(settings->headsetcontrolSidetone(), 36);
        QSettings persisted(QSettings::IniFormat, QSettings::UserScope, "ChrisLauinger77", "QontrolPanel");
        QCOMPARE(persisted.value("headsetcontrolSidetoneSwitches").toMap(), settings->headsetcontrolSidetoneSwitches());
        QCOMPARE(persisted.value("headsetcontrolSidetone").toInt(), 36);
        state.sidetoneRequestRevision = 9;
        QVERIFY(QMetaObject::invokeMethod(bridge, "applyState", Qt::DirectConnection,
                                         Q_ARG(HeadsetControlState, state)));
        QCOMPARE(bridge->pendingSidetoneLevel(), 128);
        state.sidetoneRequestRevision = 10;
        QVERIFY(QMetaObject::invokeMethod(bridge, "applyState", Qt::DirectConnection,
                                         Q_ARG(HeadsetControlState, state)));
        QCOMPARE(bridge->pendingSidetoneLevel(), -1);
        QCOMPARE(bridge->sidetoneLevel(), -1);
    }

    void sidetoneBridgeAdoptsReadingsByPreferenceRevision()
    {
        auto* settings = UserSettings::instance();
        settings->setHeadsetcontrolMonitoring(false);
        settings->setHeadsetcontrolSidetone(41);
        settings->setHeadsetcontrolSidetoneSwitches({});
        auto* bridge = HeadsetControlBridge::instance();
        const auto cleanup = qScopeGuard([&] {
            delete bridge;
            drainRetiredWorkerThreads();
        });
        // Use the production adoption slot with synchronous fixture signals so
        // earlier readings can arrive while the real worker replies are pending.
        HeadsetControlMonitor source;
        QVERIFY(connect(&source, SIGNAL(sidetoneAdopted(int,quint64,QString)),
                        bridge, SLOT(adoptSidetone(int,quint64,QString))));
        const QString first = "1234:0001:A";
        const QString second = "1234:0002:B";
        HeadsetControlState state;
        state.anyDeviceFound = true;
        state.hasSidetoneCapability = true;
        state.activeDeviceKey = second;
        state.sidetoneMode = headsetcontrol::SidetoneMode::Levels;
        auto publish = [&] {
            return QMetaObject::invokeMethod(bridge, "applyState", Qt::DirectConnection,
                                             Q_ARG(HeadsetControlState, state));
        };
        QVERIFY(publish());
        bridge->setSidetone(73); // Revision 1, shared slider.
        state.activeDeviceKey = first;
        state.sidetoneMode = headsetcontrol::SidetoneMode::OnOff;
        QVERIFY(publish());
        bridge->setSidetone(0); // Revision 2, switch A.
        QSignalSpy switches(settings, &UserSettings::headsetcontrolSidetoneSwitchesChanged);
        QSignalSpy levels(settings, &UserSettings::headsetcontrolSidetoneChanged);
        emit source.sidetoneAdopted(128, 1, first);
        emit source.sidetoneAdopted(22, 0, {});
        QCOMPARE(switches.size(), 0);
        QCOMPARE(levels.size(), 0);
        QCOMPARE(settings->headsetcontrolSidetone(), 73);
        QCOMPARE(settings->headsetcontrolSidetoneSwitches().value(first), QVariant(false));

        emit source.sidetoneAdopted(128, 0, second); // No pending edit for B.
        QCOMPARE(switches.size(), 1);
        QCOMPARE(settings->headsetcontrolSidetoneSwitches().value(second), QVariant(true));
        emit source.sidetoneAdopted(39, 1, {}); // Current for the slider, older than A.
        QCOMPARE(levels.size(), 1);
        QCOMPARE(settings->headsetcontrolSidetone(), 39);
        QCOMPARE(bridge->pendingSidetoneLevel(), 0);
        state.activeDeviceKey = second;
        QVERIFY(publish());
        bridge->setSidetone(0); // Revision 3, switch B.
        emit source.sidetoneAdopted(128, 1, first); // A is still protected.
        QCOMPARE(settings->headsetcontrolSidetoneSwitches().value(first), QVariant(false));
        emit source.sidetoneAdopted(128, 2, first);
        QCOMPARE(settings->headsetcontrolSidetoneSwitches().value(first), QVariant(true));
        QCOMPARE(settings->headsetcontrolSidetoneSwitches().value(second), QVariant(false));
        QSettings persisted(QSettings::IniFormat, QSettings::UserScope, "ChrisLauinger77", "QontrolPanel");
        QCOMPARE(persisted.value("headsetcontrolSidetoneSwitches").toMap(), settings->headsetcontrolSidetoneSwitches());
        QCOMPARE(persisted.value("headsetcontrolSidetone").toInt(), 39);
    }

    void headsetVolumeBridgeRetainsLatestRequestUntilAcknowledged()
    {
        auto* settings = UserSettings::instance();
        settings->setHeadsetcontrolMonitoring(false);
        settings->setHeadsetcontrolHeadsetVolume(64);
        auto* bridge = HeadsetControlBridge::instance();
        const auto cleanup = qScopeGuard([&] {
            delete bridge;
            drainRetiredWorkerThreads();
        });
        // Keep queued worker replies pending while simulating a burst of user input.
        for (int level = 65; level <= 69; ++level)
            bridge->setHeadsetVolume(level);
        QCOMPARE(bridge->pendingHeadsetVolumeLevel(), 69);
        HeadsetControlState state;
        state.anyDeviceFound = true;
        state.headsetVolumeLevel = 65;
        state.headsetVolumeRequestRevision = 1;
        QVERIFY(QMetaObject::invokeMethod(bridge, "applyState", Qt::DirectConnection,
                                         Q_ARG(HeadsetControlState, state)));
        QCOMPARE(bridge->pendingHeadsetVolumeLevel(), 69);
        state.headsetVolumeLevel = 69;
        state.headsetVolumeRequestRevision = 5;
        QVERIFY(QMetaObject::invokeMethod(bridge, "applyState", Qt::DirectConnection,
                                         Q_ARG(HeadsetControlState, state)));
        QCOMPARE(bridge->pendingHeadsetVolumeLevel(), -1);
        QCOMPARE(bridge->headsetVolumeLevel(), 69);
        bridge->setHeadsetVolume(70);
        state.headsetVolumeRequestRevision = 6; // Latest command failed; reported level stays at 69.
        QVERIFY(QMetaObject::invokeMethod(bridge, "applyState", Qt::DirectConnection,
                                         Q_ARG(HeadsetControlState, state)));
        QCOMPARE(bridge->pendingHeadsetVolumeLevel(), -1);
        QCOMPARE(bridge->headsetVolumeLevel(), 69);
        bridge->setHeadsetVolume(71);
        state.headsetVolumeRequestRevision = 7;
        state.headsetVolumeLevel = 72; // Device quantisation wins once the command completes.
        QVERIFY(QMetaObject::invokeMethod(bridge, "applyState", Qt::DirectConnection,
                                         Q_ARG(HeadsetControlState, state)));
        QCOMPARE(bridge->pendingHeadsetVolumeLevel(), -1);
        QCOMPARE(bridge->headsetVolumeLevel(), 72);
    }

    void batteryTimeSnapshotsNotifyOnChanges()
    {
        HeadsetControlDevice device;
        HeadsetControlState state;
        QCOMPARE(device.timeToFullMinutes, -1);
        QCOMPARE(device.timeToEmptyMinutes, -1);
        QCOMPARE(state.timeToFullMinutes, -1);
        QCOMPARE(state.timeToEmptyMinutes, -1);
        auto* bridge = HeadsetControlBridge::instance();
        const auto cleanup = qScopeGuard([&] {
            bridge->shutdown();
            delete bridge;
            drainRetiredWorkerThreads();
        });
        QCOMPARE(bridge->timeToFullMinutes(), -1);
        QCOMPARE(bridge->timeToEmptyMinutes(), -1);
        QSignalSpy full(bridge, &HeadsetControlBridge::timeToFullMinutesChanged);
        QSignalSpy empty(bridge, &HeadsetControlBridge::timeToEmptyMinutesChanged);
        auto publish = [&] {
            return QMetaObject::invokeMethod(bridge, "applyState", Qt::DirectConnection,
                                             Q_ARG(HeadsetControlState, state));
        };
        state.timeToFullMinutes = 60;
        QVERIFY(publish());
        QCOMPARE(bridge->property("timeToFullMinutes").toInt(), 60);
        QCOMPARE(full.size(), 1);
        QCOMPARE(empty.size(), 0);
        QVERIFY(publish());
        QCOMPARE(full.size(), 1);
        state.timeToEmptyMinutes = 302;
        QVERIFY(publish());
        QCOMPARE(bridge->property("timeToEmptyMinutes").toInt(), 302);
        QCOMPARE(full.size(), 1);
        QCOMPARE(empty.size(), 1);
        state = HeadsetControlState{};
        QVERIFY(publish());
        QCOMPARE(bridge->timeToFullMinutes(), -1);
        QCOMPARE(bridge->timeToEmptyMinutes(), -1);
        QCOMPARE(full.size(), 2);
        QCOMPARE(empty.size(), 2);
    }

    void batteryIconHandlesChargingWithoutLevel()
    {
        auto* bridge = HeadsetControlBridge::instance();
        const auto cleanup = qScopeGuard([&] {
            bridge->shutdown();
            delete bridge;
            drainRetiredWorkerThreads();
        });
        HeadsetControlState state;
        auto publish = [&](const QString& status, int level) {
            state.batteryStatus = status;
            state.batteryLevel = level;
            return QMetaObject::invokeMethod(bridge, "applyState", Qt::DirectConnection,
                                             Q_ARG(HeadsetControlState, state));
        };
        const auto charging = QStringLiteral("⚡︎");
        const auto battery = QStringLiteral("\U0001F50B");
        const auto unknown = QStringLiteral("❌");
        // The upper threshold limit is 30%, so 50% never shows the low-battery icon.
        QVERIFY(publish("BATTERY_CHARGING", 50));
        QCOMPARE(bridge->batteryIcon(), charging + battery);
        QVERIFY(publish("BATTERY_CHARGING", -1));
        QCOMPARE(bridge->batteryIcon(), charging);
        QVERIFY(publish("BATTERY_AVAILABLE", 50));
        QCOMPARE(bridge->batteryIcon(), battery);
        QVERIFY(publish("BATTERY_AVAILABLE", -1));
        QCOMPARE(bridge->batteryIcon(), unknown);
        QVERIFY(publish("BATTERY_TIMEOUT", -1));
        QCOMPARE(bridge->batteryIcon(), unknown);
        QVERIFY(publish("BATTERY_UNAVAILABLE", 50));
        QCOMPARE(bridge->batteryIcon(), unknown);
    }

    void lightColorWritesFollowLightsAndReplayOnReconnect()
    {
        const bool wasEnabled = headsetcontrol::isTestDeviceEnabled();
        const int previousProfile = headsetcontrol::getTestProfile();
        bool connected = true;
        HeadsetControlMonitor monitor(nullptr, [&] {
            auto devices = connected ? headsetcontrol::discover() : std::vector<headsetcontrol::Headset>{};
            std::erase_if(devices, [](const auto& headset) {
                return headset.vendorId() != 0xF00B || headset.productId() != 0xA00C;
            });
            return devices;
        });
        const auto cleanup = qScopeGuard([&] {
            monitor.stopMonitoring();
            headsetcontrol::enableTestDevice(wasEnabled);
            headsetcontrol::setTestProfile(previousProfile);
        });
        monitor.setTestProfile(3);
        monitor.setTestModeEnabled(true);
        QSignalSpy writes(&monitor, &HeadsetControlMonitor::settingApplied);
        QSignalSpy errors(&monitor, &HeadsetControlMonitor::operationErrorChanged);
        monitor.setDesiredSettings({{"lights", false}, {"lightColor", "#12abef"}});
        monitor.startMonitoring();
        QVERIFY(monitor.snapshot().hasLightColorCapability);
        QCOMPARE(writes.size(), 1);
        QCOMPARE(writes.at(0).at(0).toString(), QString("lights"));
        QCOMPARE(writes.at(0).at(1).toBool(), false);
        monitor.setDesiredSettings({{"lightColor", "#000000"}});
        monitor.requestRefresh();
        QCOMPARE(writes.size(), 1); // Color edits and polls cannot turn the lights back on.

        writes.clear();
        monitor.setDesiredSettings({{"lights", true}});
        QCOMPARE(writes.size(), 2);
        QCOMPARE(writes.at(0).at(0).toString(), QString("lights"));
        QCOMPARE(writes.at(0).at(1).toBool(), true);
        QCOMPARE(writes.at(1).at(0).toString(), QString("lightColor"));
        QCOMPARE(writes.at(1).at(1).toString(), QString("#000000")); // Black is a valid color.
        writes.clear();
        monitor.setDesiredSettings({{"lights", true}, {"lightColor", "#000000"}});
        monitor.requestRefresh();
        QCOMPARE(writes.size(), 0); // Acknowledged settings are not repeated by snapshots or polling.

        monitor.setDesiredSettings({{"lights", false}});
        writes.clear();
        monitor.setDesiredSettings({{"lights", true}});
        QCOMPARE(writes.size(), 2); // Even an unchanged color must follow plain on again.
        QCOMPARE(writes.at(0).at(0).toString(), QString("lights"));
        QCOMPARE(writes.at(1).at(0).toString(), QString("lightColor"));

        connected = false;
        monitor.requestRefresh();
        QVERIFY(!monitor.snapshot().anyDeviceFound);
        QVERIFY(!monitor.snapshot().hasLightColorCapability);
        writes.clear();
        connected = true;
        monitor.requestRefresh();
        QVERIFY(monitor.snapshot().hasLightColorCapability);
        QCOMPARE(writes.size(), 2);
        QCOMPARE(writes.at(0).at(0).toString(), QString("lights"));
        QCOMPARE(writes.at(1).at(0).toString(), QString("lightColor"));
        QCOMPARE(writes.at(1).at(1).toString(), QString("#000000"));

        writes.clear();
        for (const auto& invalid : {"#fff", "#aabbccdd", "#gg0000", "aabbcc", "#123456\n"})
            monitor.setDesiredSettings({{"lightColor", invalid}});
        QCOMPARE(writes.size(), 0);
        for (const auto& error : errors)
            QVERIFY2(error.at(0).toString().isEmpty(), qPrintable(error.at(0).toString()));
    }

    void lightColorAppliesAfterLightsAndRequiresCapability()
    {
        const bool wasEnabled = headsetcontrol::isTestDeviceEnabled();
        const int previousProfile = headsetcontrol::getTestProfile();
        HeadsetControlMonitor monitor(nullptr, [] {
            auto devices = headsetcontrol::discover();
            std::erase_if(devices, [](const auto& headset) {
                return headset.vendorId() != 0xF00B || headset.productId() != 0xA00C;
            });
            return devices;
        });
        const auto cleanup = qScopeGuard([&] {
            monitor.stopMonitoring();
            headsetcontrol::enableTestDevice(wasEnabled);
            headsetcontrol::setTestProfile(previousProfile);
        });
        monitor.setTestProfile(10);
        monitor.setTestModeEnabled(true);
        QSignalSpy writes(&monitor, &HeadsetControlMonitor::settingApplied);
        QSignalSpy errors(&monitor, &HeadsetControlMonitor::operationErrorChanged);
        monitor.setDesiredSettings({{"lights", true}, {"lightColor", "#12abef"}});
        monitor.startMonitoring();
        QVERIFY(!monitor.snapshot().hasLightColorCapability);
        QCOMPARE(writes.size(), 1);
        QCOMPARE(writes.at(0).at(0).toString(), QString("lights"));
        monitor.setDesiredSettings({{"lightColor", "#000000"}});
        monitor.requestRefresh();
        QCOMPARE(writes.size(), 1);
        for (const auto& error : errors)
            QVERIFY2(error.at(0).toString().isEmpty(), qPrintable(error.at(0).toString()));
        // An unsupported library call would also produce an error, even without an acknowledgement.
        monitor.stopMonitoring();
        monitor.setTestProfile(3);
        writes.clear();
        monitor.startMonitoring();
        QCOMPARE(writes.size(), 2); // Both settings staged before one apply pass.
        QCOMPARE(writes.at(0).at(0).toString(), QString("lights"));
        QCOMPARE(writes.at(1).at(0).toString(), QString("lightColor"));
        QCOMPARE(writes.at(1).at(1).toString(), QString("#000000"));

        auto* bridge = HeadsetControlBridge::instance();
        const auto bridgeCleanup = qScopeGuard([&] {
            bridge->shutdown();
            delete bridge;
            drainRetiredWorkerThreads();
        });
        QSignalSpy capabilities(bridge, &HeadsetControlBridge::capabilitiesChanged);
        QVERIFY(QMetaObject::invokeMethod(bridge, "applyState", Qt::DirectConnection,
                                         Q_ARG(HeadsetControlState, monitor.snapshot())));
        QVERIFY(bridge->hasLightColorCapability());
        const int before = capabilities.size();
        auto state = monitor.snapshot();
        state.hasLightColorCapability = false; // This flag alone must notify QML.
        QVERIFY(QMetaObject::invokeMethod(bridge, "applyState", Qt::DirectConnection,
                                         Q_ARG(HeadsetControlState, state)));
        QVERIFY(!bridge->hasLightColorCapability());
        QCOMPARE(capabilities.size(), before + 1);
    }

    void limitedHeadsetTestProfile()
    {
        const bool wasEnabled = headsetcontrol::isTestDeviceEnabled();
        const int previousProfile = headsetcontrol::getTestProfile();
        int discoveries = 0;
        HeadsetControlMonitor monitor(nullptr, [&] {
            ++discoveries;
            auto devices = headsetcontrol::discover();
            std::erase_if(devices, [](const auto& headset) {
                return headset.vendorId() != 0xF00B || headset.productId() != 0xA00C;
            });
            return devices;
        });
        const auto cleanup = qScopeGuard([&] {
            monitor.stopMonitoring();
            headsetcontrol::enableTestDevice(wasEnabled);
            headsetcontrol::setTestProfile(previousProfile);
        });
        QCOMPARE(monitor.snapshot().testProfile, 3);
        monitor.setTestModeEnabled(true);
        monitor.startMonitoring();
        QVERIFY(monitor.snapshot().hasEqualizerCapability);
        QVERIFY(monitor.snapshot().hasHeadsetVolumeCapability);
        QVERIFY(monitor.snapshot().hasLightColorCapability);
        QCOMPARE(monitor.snapshot().equalizerLayout.count, 10);
        QSignalSpy profileChanged(&monitor, &HeadsetControlMonitor::testProfileChanged);
        monitor.setTestProfile(10);
        const auto state = monitor.snapshot();
        QCOMPARE(state.testProfile, 10);
        QCOMPARE(headsetcontrol::getTestProfile(), 10);
        QCOMPARE(profileChanged.size(), 1);
        QVERIFY(state.anyDeviceFound);
        QVERIFY(state.hasSidetoneCapability);
        QVERIFY(state.hasLightsCapability);
        QVERIFY(!state.hasLightColorCapability);
        QCOMPARE(state.batteryLevel, 42);
        QCOMPARE(state.batteryStatus, QString("BATTERY_AVAILABLE"));
        const auto devices = monitor.getCachedDevices();
        QCOMPARE(devices.size(), 1);
        QCOMPARE(devices.first().capabilities.size(), 3);
        QVERIFY(devices.first().capabilities.contains("CAP_SIDETONE"));
        QVERIFY(devices.first().capabilities.contains("CAP_LIGHTS"));
        QVERIFY(devices.first().capabilities.contains("CAP_BATTERY_STATUS"));
        QVERIFY(!state.hasEqualizerCapability);
        QVERIFY(!state.hasEqualizerPresetsCapability);
        QVERIFY(!state.hasHeadsetVolumeCapability);
        QVERIFY(!state.canReadHeadsetVolume);
        QVERIFY(!state.hasAncCapability);
        QVERIFY(!state.hasChatMixCapability);
        QVERIFY(!state.hasVoicePromptsCapability);
        QVERIFY(!state.hasInactiveTimeCapability);
        QCOMPARE(state.equalizerLayout.count, 0);
        QVERIFY(state.equalizerPresetNames.isEmpty());
        QCOMPARE(state.sidetoneLevel, -1);
        QCOMPARE(state.headsetVolumeLevel, -1);
        QCOMPARE(state.micMuted, -1);
        QCOMPARE(state.micAttached, -1);
        QCOMPARE(state.chatMix, -1);
        const int previousDiscoveries = discoveries;
        monitor.setTestProfile(10);
        QCOMPARE(discoveries, previousDiscoveries);
        QCOMPARE(profileChanged.size(), 1);
        monitor.setTestProfile(3);
        QVERIFY(monitor.snapshot().hasEqualizerCapability);
        QVERIFY(monitor.snapshot().hasHeadsetVolumeCapability);
        QCOMPARE(monitor.snapshot().equalizerLayout.count, 10);
        QCOMPARE(profileChanged.size(), 2);
        monitor.stopMonitoring();
        monitor.setTestProfile(8);
        QCOMPARE(monitor.snapshot().testProfile, 8);
        monitor.setTestProfile(13);
        QCOMPARE(monitor.snapshot().testProfile, 8);
        monitor.setTestProfile(0);
        QCOMPARE(monitor.snapshot().testProfile, 1);
    }

    void batteryTimeTestProfilesAndReset()
    {
        const bool wasEnabled = headsetcontrol::isTestDeviceEnabled();
        const int previousProfile = headsetcontrol::getTestProfile();
        bool connected = true;
        HeadsetControlMonitor monitor(nullptr, [&] {
            auto devices = connected ? headsetcontrol::discover() : std::vector<headsetcontrol::Headset>{};
            // Never query or write a real device in this test.
            std::erase_if(devices, [](const auto& headset) {
                return headset.vendorId() != 0xF00B || headset.productId() != 0xA00C;
            });
            return devices;
        });
        const auto cleanup = qScopeGuard([&] {
            monitor.stopMonitoring();
            headsetcontrol::enableTestDevice(wasEnabled);
            headsetcontrol::setTestProfile(previousProfile);
        });
        QCOMPARE(monitor.snapshot().timeToFullMinutes, -1);
        QCOMPARE(monitor.snapshot().timeToEmptyMinutes, -1);
        monitor.setTestProfile(2);
        monitor.setTestModeEnabled(true);
        monitor.startMonitoring();
        QCOMPARE(monitor.snapshot().batteryLevel, 50);
        QCOMPARE(monitor.snapshot().batteryStatus, QString("BATTERY_CHARGING"));
        auto check = [&](int full, int empty) {
            const auto state = monitor.snapshot();
            const auto devices = monitor.getCachedDevices();
            return devices.size() == 1 && devices.first().timeToFullMinutes == full
                && devices.first().timeToEmptyMinutes == empty
                && state.timeToFullMinutes == full && state.timeToEmptyMinutes == empty;
        };
        QVERIFY(check(60, -1));
        monitor.setTestProfile(3); // Successful report without optional estimates must clear the old value.
        QVERIFY(check(-1, -1));
        monitor.setTestProfile(6);
        QVERIFY(check(-1, 720));
        monitor.setTestProfile(7);
        QVERIFY(check(-1, 72));
        monitor.setTestProfile(4); // Offline report clears the discharge estimate.
        QVERIFY(check(-1, -1));
        monitor.setTestProfile(2);
        QVERIFY(check(60, -1));
        monitor.setTestProfile(5); // Timeout clears the charging estimate.
        QVERIFY(check(-1, -1));
        monitor.setTestProfile(7);
        QVERIFY(check(-1, 72));
        monitor.setTestProfile(1); // Synthetic error profile remains selectable, with unknown estimates.
        QVERIFY(check(-1, -1));
        monitor.setTestProfile(2);
        QVERIFY(check(60, -1));
        monitor.setTestProfile(8); // Charging before the headset reports a level.
        QVERIFY(check(-1, -1));
        QCOMPARE(monitor.snapshot().batteryLevel, -1);
        QCOMPARE(monitor.snapshot().batteryStatus, QString("BATTERY_CHARGING"));
        QCOMPARE(monitor.getCachedDevices().first().batteryLevel, -1);
        monitor.setTestProfile(2);
        QVERIFY(check(60, -1));
        connected = false;
        monitor.requestRefresh();
        QVERIFY(monitor.getCachedDevices().isEmpty());
        QCOMPARE(monitor.snapshot().timeToFullMinutes, -1);
        QCOMPARE(monitor.snapshot().timeToEmptyMinutes, -1);
        connected = true;
        monitor.requestRefresh();
        QVERIFY(check(60, -1));
        monitor.stopMonitoring();
        QCOMPARE(monitor.snapshot().timeToFullMinutes, -1);
        QCOMPARE(monitor.snapshot().timeToEmptyMinutes, -1);
    }

    void microphoneSnapshotsNotifyOnChanges()
    {
        HeadsetControlDevice device;
        HeadsetControlState state;
        QCOMPARE(device.micMuted, -1);
        QCOMPARE(device.micAttached, -1);
        QCOMPARE(state.micMuted, -1);
        QCOMPARE(state.micAttached, -1);
        auto* bridge = HeadsetControlBridge::instance();
        const auto cleanup = qScopeGuard([&] {
            bridge->shutdown();
            delete bridge;
            drainRetiredWorkerThreads();
        });
        QCOMPARE(bridge->micMuted(), -1);
        QCOMPARE(bridge->micAttached(), -1);
        QSignalSpy muted(bridge, &HeadsetControlBridge::micMutedChanged);
        QSignalSpy attached(bridge, &HeadsetControlBridge::micAttachedChanged);
        auto publish = [&] {
            return QMetaObject::invokeMethod(bridge, "applyState", Qt::DirectConnection,
                                             Q_ARG(HeadsetControlState, state));
        };
        state.anyDeviceFound = true;
        state.micMuted = 0;
        state.micAttached = 1;
        QVERIFY(publish());
        QCOMPARE(bridge->property("micMuted").toInt(), 0);
        QCOMPARE(bridge->property("micAttached").toInt(), 1);
        QCOMPARE(muted.size(), 1);
        QCOMPARE(attached.size(), 1);
        QVERIFY(publish());
        QCOMPARE(muted.size(), 1);
        QCOMPARE(attached.size(), 1);
        state.micMuted = 1;
        QVERIFY(publish());
        QCOMPARE(bridge->micMuted(), 1);
        QCOMPARE(muted.size(), 2);
        QCOMPARE(attached.size(), 1);
        state.micAttached = 0;
        QVERIFY(publish());
        QCOMPARE(bridge->micAttached(), 0);
        QCOMPARE(muted.size(), 2);
        QCOMPARE(attached.size(), 2);
        state = HeadsetControlState{};
        QVERIFY(publish());
        QCOMPARE(bridge->micMuted(), -1);
        QCOMPARE(bridge->micAttached(), -1);
        QCOMPARE(muted.size(), 3);
        QCOMPARE(attached.size(), 3);
    }

    void microphoneTestDeviceReadsOnlyOnReachablePolls()
    {
        const bool wasEnabled = headsetcontrol::isTestDeviceEnabled();
        const int previousProfile = headsetcontrol::getTestProfile();
        bool connected = true;
        int discoveries = 0;
        HeadsetControlMonitor monitor(nullptr, [&] {
            ++discoveries;
            auto devices = connected ? headsetcontrol::discover() : std::vector<headsetcontrol::Headset>{};
            // Never query or write a real device in this test.
            std::erase_if(devices, [](const auto& headset) {
                return headset.vendorId() != 0xF00B || headset.productId() != 0xA00C;
            });
            return devices;
        });
        const auto cleanup = qScopeGuard([&] {
            monitor.stopMonitoring();
            headsetcontrol::enableTestDevice(wasEnabled);
            headsetcontrol::setTestProfile(previousProfile);
        });
        QCOMPARE(monitor.snapshot().micMuted, -1);
        QCOMPARE(monitor.snapshot().micAttached, -1);
        monitor.setTestProfile(3);
        monitor.setTestModeEnabled(true);
        QSignalSpy muted(&monitor, &HeadsetControlMonitor::micMutedChanged);
        QSignalSpy attached(&monitor, &HeadsetControlMonitor::micAttachedChanged);
        monitor.startMonitoring();
        QCOMPARE(monitor.snapshot().micMuted, 0);
        QCOMPARE(monitor.snapshot().micAttached, 1);
        QCOMPARE(monitor.getCachedDevices().size(), 1);
        QCOMPARE(monitor.getCachedDevices().first().micMuted, 0);
        QCOMPARE(monitor.getCachedDevices().first().micAttached, 1);
        QCOMPARE(muted.size(), 1);
        QCOMPARE(attached.size(), 1);
        // Making further reads fail must not affect cached getters or desired-setting changes.
        headsetcontrol::setTestProfile(1);
        monitor.setDesiredSettings({{"inactiveTime", -1}});
        QCOMPARE(monitor.micMuted(), 0);
        QCOMPARE(monitor.micAttached(), 1);
        QCOMPARE(monitor.snapshot().micMuted, 0);
        QCOMPARE(monitor.getCachedDevices().first().micAttached, 1);
        QCOMPARE(discoveries, 1);
        QCOMPARE(muted.size(), 1);
        QCOMPARE(attached.size(), 1);
        auto* logger = LogManager::instance();
        logger->clearLogs();
        monitor.setTestProfile(1); // Battery read now fails; microphone requests must be skipped.
        QVERIFY(monitor.snapshot().anyDeviceFound); // Synthetic write-retry profile stays selectable.
        QCOMPARE(monitor.snapshot().micMuted, -1);
        QCOMPARE(monitor.snapshot().micAttached, -1);
        QCOMPARE(monitor.getCachedDevices().first().micMuted, -1);
        QCOMPARE(monitor.getCachedDevices().first().micAttached, -1);
        QCOMPARE(muted.size(), 2);
        QCOMPARE(attached.size(), 2);
        bool batteryFailed = false;
        for (const auto& log : logger->snapshot()) {
            const auto message = log.toMap().value("message").toString();
            batteryFailed |= message.contains("Failed to read battery");
            QVERIFY(!message.contains("Failed to read microphone mute status"));
            QVERIFY(!message.contains("Failed to read microphone attachment status"));
        }
        QVERIFY(batteryFailed);
        monitor.setTestProfile(3);
        QCOMPARE(monitor.snapshot().micMuted, 0);
        QCOMPARE(monitor.snapshot().micAttached, 1);
        connected = false;
        monitor.requestRefresh();
        QVERIFY(!monitor.snapshot().anyDeviceFound);
        QVERIFY(monitor.getCachedDevices().isEmpty());
        QCOMPARE(monitor.snapshot().micMuted, -1);
        QCOMPARE(monitor.snapshot().micAttached, -1);
        connected = true;
        monitor.requestRefresh();
        QCOMPARE(monitor.snapshot().micMuted, 0);
        QCOMPARE(monitor.snapshot().micAttached, 1);
        monitor.stopMonitoring();
        QCOMPARE(monitor.snapshot().micMuted, -1);
        QCOMPARE(monitor.snapshot().micAttached, -1);
    }

    void writeOnlyHeadsetSettings_data()
    {
        QTest::addColumn<QString>("key");
        QTest::addColumn<int>("maximum");
        QTest::addColumn<QByteArray>("capability");
        QTest::addColumn<QByteArray>("setter");
        QTest::addColumn<QByteArray>("setting");
        QTest::newRow("anc") << QString("anc") << 2 << QByteArray("hasAncCapability")
            << QByteArray("setAnc") << QByteArray("headsetcontrolAnc");
        QTest::newRow("ancStartupMode") << QString("ancStartupMode") << 3 << QByteArray("hasAncStartupModeCapability")
            << QByteArray("setAncStartupMode") << QByteArray("headsetcontrolAncStartupMode");
        QTest::newRow("micVolume") << QString("micVolume") << 128 << QByteArray("hasMicVolumeCapability")
            << QByteArray("setMicVolume") << QByteArray("headsetcontrolMicVolume");
        QTest::newRow("noiseFilter") << QString("noiseFilter") << 2 << QByteArray("hasNoiseFilterCapability")
            << QByteArray("setNoiseFilter") << QByteArray("headsetcontrolNoiseFilter");
        QTest::newRow("volumeLimiter") << QString("volumeLimiter") << 1 << QByteArray("hasVolumeLimiterCapability")
            << QByteArray("setVolumeLimiter") << QByteArray("headsetcontrolVolumeLimiter");
        QTest::newRow("micMuteLedBrightness") << QString("micMuteLedBrightness") << 3 << QByteArray("hasMicMuteLedBrightnessCapability")
            << QByteArray("setMicMuteLedBrightness") << QByteArray("headsetcontrolMicMuteLedBrightness");
        QTest::newRow("bluetoothWhenPoweredOn") << QString("bluetoothWhenPoweredOn") << 1 << QByteArray("hasBluetoothWhenPoweredOnCapability")
            << QByteArray("setBluetoothWhenPoweredOn") << QByteArray("headsetcontrolBluetoothWhenPoweredOn");
        QTest::newRow("bluetoothCallVolume") << QString("bluetoothCallVolume") << 100 << QByteArray("hasBluetoothCallVolumeCapability")
            << QByteArray("setBluetoothCallVolume") << QByteArray("headsetcontrolBluetoothCallVolume");
    }

    void writeOnlyHeadsetSettings()
    {
        QFETCH(QString, key); QFETCH(int, maximum); QFETCH(QByteArray, capability);
        QFETCH(QByteArray, setter); QFETCH(QByteArray, setting);
        auto* settings = UserSettings::instance();
        QVERIFY(settings->setProperty(setting.constData(), -1));
        auto* bridge = HeadsetControlBridge::instance();
        const auto bridgeCleanup = qScopeGuard([&] {
            bridge->shutdown();
            delete bridge;
            drainRetiredWorkerThreads();
        });
        QSignalSpy capabilities(bridge, &HeadsetControlBridge::capabilitiesChanged);
        // Deliver capability snapshots without starting native monitoring.
        HeadsetControlState state;
        state.hasMicVolumeCapability = key == "micVolume";
        state.hasAncCapability = key == "anc";
        state.hasAncStartupModeCapability = key == "ancStartupMode";
        state.hasNoiseFilterCapability = key == "noiseFilter";
        state.hasVolumeLimiterCapability = key == "volumeLimiter";
        state.hasMicMuteLedBrightnessCapability = key == "micMuteLedBrightness";
        state.hasBluetoothWhenPoweredOnCapability = key == "bluetoothWhenPoweredOn";
        state.hasBluetoothCallVolumeCapability = key == "bluetoothCallVolume";
        QVERIFY(QMetaObject::invokeMethod(bridge, "applyState", Qt::DirectConnection,
                                         Q_ARG(HeadsetControlState, state)));
        QVERIFY(bridge->property(capability.constData()).toBool());
        QCOMPARE(capabilities.size(), 1);
        QVERIFY(QMetaObject::invokeMethod(bridge, setter.constData(), Q_ARG(int, maximum + 1)));
        QCOMPARE(settings->property(setting.constData()).toInt(), maximum);
        QSettings persisted(QSettings::IniFormat, QSettings::UserScope, "ChrisLauinger77", "QontrolPanel");
        QCOMPARE(persisted.value(setting.constData()).toInt(), maximum);
        QVERIFY(settings->setProperty(setting.constData(), -2));
        QCOMPARE(settings->property(setting.constData()).toInt(), -1);
        persisted.sync();
        QCOMPARE(persisted.value(setting.constData()).toInt(), -1);

        const bool wasEnabled = headsetcontrol::isTestDeviceEnabled();
        const int previousProfile = headsetcontrol::getTestProfile();
        HeadsetControlMonitor monitor(nullptr, [] {
            auto devices = headsetcontrol::discover();
            std::erase_if(devices, [](const auto& headset) {
                return headset.vendorId() != 0xF00B || headset.productId() != 0xA00C;
            });
            return devices;
        });
        const auto cleanup = qScopeGuard([&] {
            monitor.stopMonitoring();
            headsetcontrol::enableTestDevice(wasEnabled);
            headsetcontrol::setTestProfile(previousProfile);
        });
        monitor.setTestProfile(6); // None of these settings is readable here.
        monitor.setTestModeEnabled(true);
        QSignalSpy errors(&monitor, &HeadsetControlMonitor::operationErrorChanged);
        monitor.setDesiredSettings({{key, -1}});
        monitor.startMonitoring();
        QVERIFY(monitor.snapshot().anyDeviceFound);
        QVERIFY(errors.last().at(0).toString().isEmpty());
        const auto snapshot = monitor.snapshot();
        if (key == "micVolume") QVERIFY(snapshot.hasMicVolumeCapability);
        if (key == "anc") QVERIFY(snapshot.hasAncCapability);
        if (key == "ancStartupMode") QVERIFY(snapshot.hasAncStartupModeCapability);
        if (key == "noiseFilter") QVERIFY(snapshot.hasNoiseFilterCapability);
        if (key == "volumeLimiter") QVERIFY(snapshot.hasVolumeLimiterCapability);
        if (key == "micMuteLedBrightness") QVERIFY(snapshot.hasMicMuteLedBrightnessCapability);
        if (key == "bluetoothWhenPoweredOn") QVERIFY(snapshot.hasBluetoothWhenPoweredOnCapability);
        if (key == "bluetoothCallVolume") QVERIFY(snapshot.hasBluetoothCallVolumeCapability);
        monitor.setDesiredSettings({{key, 0}}); // Explicit zero/off is a valid choice.
        QVERIFY(errors.last().at(0).toString().isEmpty());
        monitor.setDesiredSettings({{key, maximum}});
        QVERIFY(errors.last().at(0).toString().isEmpty());
        monitor.setDesiredSettings({{key, maximum + 1000}}); // Clamp before uint8 conversion/library validation.
        QVERIFY(errors.last().at(0).toString().isEmpty());
        monitor.setDesiredSettings({{key, -1}});
        QVERIFY(errors.last().at(0).toString().isEmpty());
        monitor.stopMonitoring();
        if (key == "micVolume") QVERIFY(!monitor.snapshot().hasMicVolumeCapability);
        if (key == "anc") QVERIFY(!monitor.snapshot().hasAncCapability);
        if (key == "ancStartupMode") QVERIFY(!monitor.snapshot().hasAncStartupModeCapability);
        if (key == "noiseFilter") QVERIFY(!monitor.snapshot().hasNoiseFilterCapability);
        if (key == "volumeLimiter") QVERIFY(!monitor.snapshot().hasVolumeLimiterCapability);
        if (key == "micMuteLedBrightness") QVERIFY(!monitor.snapshot().hasMicMuteLedBrightnessCapability);
        if (key == "bluetoothWhenPoweredOn") QVERIFY(!monitor.snapshot().hasBluetoothWhenPoweredOnCapability);
        if (key == "bluetoothCallVolume") QVERIFY(!monitor.snapshot().hasBluetoothCallVolumeCapability);
        QVERIFY(QMetaObject::invokeMethod(bridge, "applyState", Qt::DirectConnection,
                                         Q_ARG(HeadsetControlState, monitor.snapshot())));
        QVERIFY(!bridge->property(capability.constData()).toBool());
        QCOMPARE(capabilities.size(), 2);
    }

    void ancButtonModesWriteAllNonemptyCycles()
    {
        auto* settings = UserSettings::instance();
        settings->setHeadsetcontrolAncButtonModes(-1);
        auto* bridge = HeadsetControlBridge::instance();
        const auto bridgeCleanup = qScopeGuard([&] {
            bridge->shutdown();
            delete bridge;
            drainRetiredWorkerThreads();
        });
        HeadsetControlState state;
        state.hasAncButtonModesCapability = true;
        QSignalSpy capabilities(bridge, &HeadsetControlBridge::capabilitiesChanged);
        QVERIFY(QMetaObject::invokeMethod(bridge, "applyState", Qt::DirectConnection,
                                         Q_ARG(HeadsetControlState, state)));
        QVERIFY(bridge->hasAncButtonModesCapability());
        QCOMPARE(capabilities.size(), 1);
        const bool wasEnabled = headsetcontrol::isTestDeviceEnabled();
        const int previousProfile = headsetcontrol::getTestProfile();
        HeadsetControlMonitor monitor(nullptr, [] {
            auto devices = headsetcontrol::discover();
            std::erase_if(devices, [](const auto& headset) {
                return headset.vendorId() != 0xF00B || headset.productId() != 0xA00C;
            });
            return devices;
        });
        const auto cleanup = qScopeGuard([&] {
            monitor.stopMonitoring();
            headsetcontrol::enableTestDevice(wasEnabled);
            headsetcontrol::setTestProfile(previousProfile);
        });
        monitor.setTestProfile(3);
        monitor.setTestModeEnabled(true);
        monitor.setDesiredSettings({{"ancButtonModes", -1}});
        monitor.startMonitoring();
        QVERIFY(monitor.snapshot().hasAncButtonModesCapability);
        QSignalSpy errors(&monitor, &HeadsetControlMonitor::operationErrorChanged);
        for (int mask = 1; mask <= 7; ++mask) {
            bridge->setAncButtonModes(mask);
            QCOMPARE(settings->headsetcontrolAncButtonModes(), mask);
            QSettings persisted(QSettings::IniFormat, QSettings::UserScope, "ChrisLauinger77", "QontrolPanel");
            QCOMPARE(persisted.value("headsetcontrolAncButtonModes").toInt(), mask);
            monitor.setDesiredSettings({{"ancButtonModes", mask}});
            QVERIFY(errors.last().at(0).toString().isEmpty());
        }
        for (int invalid : {0, -2, 8, 255}) {
            bridge->setAncButtonModes(invalid);
            QCOMPARE(settings->headsetcontrolAncButtonModes(), 7);
        }
        monitor.stopMonitoring();
        QVERIFY(!monitor.snapshot().hasAncButtonModesCapability);
        QVERIFY(QMetaObject::invokeMethod(bridge, "applyState", Qt::DirectConnection,
                                         Q_ARG(HeadsetControlState, monitor.snapshot())));
        QVERIFY(!bridge->hasAncButtonModesCapability());
        QCOMPARE(capabilities.size(), 2);
        bridge->setAncButtonModes(-1);
        QCOMPARE(settings->headsetcontrolAncButtonModes(), -1);
    }

    void writeOnlyHeadsetSkipsUnsetAndBoundsRetries_data()
    {
        QTest::addColumn<QString>("key");
        QTest::newRow("noiseFilter") << QString("noiseFilter");
        QTest::newRow("anc") << QString("anc");
        QTest::newRow("ancStartupMode") << QString("ancStartupMode");
        QTest::newRow("ancButtonModes") << QString("ancButtonModes");
    }

    void writeOnlyHeadsetSkipsUnsetAndBoundsRetries()
    {
        QFETCH(QString, key);
        const auto supported = [&](const HeadsetControlState& state) {
            if (key == "anc") return state.hasAncCapability;
            if (key == "ancStartupMode") return state.hasAncStartupModeCapability;
            if (key == "ancButtonModes") return state.hasAncButtonModesCapability;
            return state.hasNoiseFilterCapability;
        };
        const bool wasEnabled = headsetcontrol::isTestDeviceEnabled();
        const int previousProfile = headsetcontrol::getTestProfile();
        HeadsetControlMonitor monitor(nullptr, [] {
            auto devices = headsetcontrol::discover();
            std::erase_if(devices, [](const auto& headset) {
                return headset.vendorId() != 0xF00B || headset.productId() != 0xA00C;
            });
            return devices;
        });
        const auto cleanup = qScopeGuard([&] {
            monitor.stopMonitoring();
            headsetcontrol::enableTestDevice(wasEnabled);
            headsetcontrol::setTestProfile(previousProfile);
        });
        monitor.setTestProfile(3);
        monitor.setTestModeEnabled(true);
        monitor.startMonitoring();
        QVERIFY(supported(monitor.snapshot()));
        QSignalSpy errors(&monitor, &HeadsetControlMonitor::operationErrorChanged);
        monitor.setDesiredSettings({{key, 2}});
        QVERIFY(errors.last().at(0).toString().isEmpty());
        // Profile 1 must keep the test controls usable even though its battery read fails.
        monitor.setTestProfile(1);
        QVERIFY(monitor.snapshot().anyDeviceFound);
        QVERIFY(supported(monitor.snapshot()));
        QCOMPARE(monitor.snapshot().testProfile, 1);
        monitor.setDesiredSettings({{key, 2}});
        QVERIFY(errors.last().at(0).toString().isEmpty()); // Acknowledged values are not written twice.
        monitor.setDesiredSettings({{key, -1}});
        QVERIFY(errors.last().at(0).toString().isEmpty()); // Unset must not become off or uint8(255).
        monitor.setDesiredSettings({{key, 2}}); // Selecting the former value after unset must write again.
        QVERIFY(errors.last().at(0).toString().contains("Test error condition"));
        monitor.setDesiredSettings({{key, -1}});
        QVERIFY(errors.last().at(0).toString().isEmpty());
        if (key == "ancButtonModes") {
            for (int invalid : {0, 8, 255}) {
                monitor.setDesiredSettings({{key, invalid}});
                QVERIFY(errors.last().at(0).toString().isEmpty()); // Invalid/empty cycles never reach the library.
            }
        }
        const int retryValue = key == "ancButtonModes" ? 7 : 0;
        for (int attempt = 0; attempt < 3; ++attempt) {
            // Full desired snapshots and unrelated edits must not reset this value's budget.
            monitor.setDesiredSettings({{key, retryValue}, {"inactiveTime", -1}});
            QVERIFY(errors.last().at(0).toString().contains("Test error condition"));
            QVERIFY(!errors.last().at(0).toString().contains("retry limit reached"));
        }
        monitor.setDesiredSettings({{key, retryValue}});
        QVERIFY(errors.last().at(0).toString().contains(key + ": retry limit reached"));
        monitor.setTestProfile(3);
        monitor.setDesiredSettings({{key, retryValue}});
        QVERIFY(errors.last().at(0).toString().contains(key + ": retry limit reached")); // No fourth write.
        monitor.requestRefresh(); // Manual refresh resets the budget and succeeds with profile 3.
        QVERIFY(errors.last().at(0).toString().isEmpty());
        monitor.setTestProfile(1);
        monitor.setDesiredSettings({{key, retryValue}});
        QVERIFY(errors.last().at(0).toString().isEmpty());
        monitor.setDesiredSettings({{key, 1}}); // A changed value receives a new budget.
        QVERIFY(errors.last().at(0).toString().contains("Test error condition"));
        monitor.setDesiredSettings({{key, -1}});
        QVERIFY(errors.last().at(0).toString().isEmpty());
    }

    void sidetoneModeAndRestoration()
    {
        using Mode = headsetcontrol::SidetoneMode;
        const bool wasEnabled = headsetcontrol::isTestDeviceEnabled();
        const int previousProfile = headsetcontrol::getTestProfile();
        Mode mode = Mode::OnOff;
        HeadsetControlMonitor monitor(nullptr, [] {
            auto devices = headsetcontrol::discover();
            std::erase_if(devices, [](const auto& headset) {
                return headset.vendorId() != 0xF00B || headset.productId() != 0xA00C;
            });
            return devices;
        }, [](const auto& headset) { return headset.getEqualizerInfo(); },
           [&](const auto&) { return mode; });
        const auto cleanup = qScopeGuard([&] {
            monitor.stopMonitoring();
            headsetcontrol::enableTestDevice(wasEnabled);
            headsetcontrol::setTestProfile(previousProfile);
        });
        monitor.setTestProfile(10);
        monitor.setTestModeEnabled(true);
        QSignalSpy writes(&monitor, &HeadsetControlMonitor::settingApplied);
        monitor.startMonitoring();
        QCOMPARE(monitor.snapshot().sidetoneMode, Mode::OnOff);
        monitor.requestRefresh();
        QCOMPARE(writes.size(), 0); // No saved value, no probing a write-only device.
        monitor.setDesiredSettings({{"sidetone", 0}});
        QCOMPARE(writes.size(), 1);
        QCOMPARE(writes.last().at(1).toInt(), 0);
        writes.clear();
        monitor.setDesiredSettings({{"sidetone", 37}});
        QCOMPARE(writes.size(), 1);
        QCOMPARE(writes.last().at(1).toInt(), 128);
        QCOMPARE(monitor.snapshot().sidetoneLevel, -1);
        const auto first = monitor.snapshot().sidetoneTarget();
        monitor.setSidetone(0, 1, first);
        QCOMPARE(writes.size(), 2);
        QCOMPARE(writes.last().at(1).toInt(), 0);
        monitor.requestRefresh();
        QCOMPARE(writes.size(), 2);
        monitor.stopMonitoring();
        QCOMPARE(monitor.snapshot().sidetoneMode, Mode::Unknown);
        monitor.startMonitoring();
        QCOMPARE(writes.size(), 3);
        QCOMPARE(writes.last().at(1).toInt(), 0);
        monitor.setSidetone(0, 2, first); // Already restored.
        QCOMPARE(writes.size(), 3);
        QCOMPARE(monitor.snapshot().sidetoneRequestRevision, quint64(2));
        mode = Mode::Unknown;
        monitor.requestRefresh();
        QCOMPARE(writes.size(), 4);
        QCOMPARE(writes.last().at(1).toInt(), 37);
        monitor.setSidetone(49, 3, monitor.snapshot().sidetoneTarget());
        QCOMPARE(writes.size(), 5);
        QCOMPARE(writes.last().at(1).toInt(), 49);
        QCOMPARE(monitor.snapshot().sidetoneLevel, -1);
        monitor.setTestProfile(9);
        const auto batteryOnly = monitor.snapshot();
        QCOMPARE(batteryOnly.testProfile, 9);
        QCOMPARE(headsetcontrol::getTestProfile(), 9);
        QVERIFY(batteryOnly.anyDeviceFound);
        QCOMPARE(batteryOnly.batteryStatus, QString("BATTERY_AVAILABLE"));
        QCOMPARE(batteryOnly.batteryLevel, 42);
        const auto devices = monitor.getCachedDevices();
        QCOMPARE(devices.size(), 1);
        QCOMPARE(devices.first().capabilities.size(), 1);
        QVERIFY(devices.first().capabilities.contains("CAP_BATTERY_STATUS"));
        QVERIFY(!batteryOnly.hasLightsCapability);
        QVERIFY(!batteryOnly.hasSidetoneCapability);
        QCOMPARE(batteryOnly.sidetoneMode, Mode::Unknown);
        monitor.setSidetone(64, 4, monitor.snapshot().sidetoneTarget());
        QCOMPARE(writes.size(), 5);
        mode = Mode::OnOff;
        monitor.setTestProfile(3);
        QCOMPARE(monitor.snapshot().sidetoneLevel, 85);
        QCOMPARE(writes.size(), 5); // Readable binary device adopts without echo.
        mode = Mode::Levels;
        monitor.setTestProfile(10);
        QCOMPARE(writes.size(), 6);
        QCOMPARE(writes.last().at(1).toInt(), 49);

        // A failed slider command survives a reconnect as a saved preference,
        // never as an explicit command that could bypass the first read.
        headsetcontrol::setTestProfile(1);
        monitor.setSidetone(61, 5, monitor.snapshot().sidetoneTarget());
        QCOMPARE(writes.size(), 6);
        monitor.stopMonitoring();
        monitor.startMonitoring();
        QCOMPARE(writes.size(), 7);
        QCOMPARE(writes.last().at(1).toInt(), 61);
        QCOMPARE(monitor.snapshot().sidetoneLevel, -1);
        monitor.requestRefresh();
        QCOMPARE(writes.size(), 7);
    }

    void sidetonePreferencesSurviveFailedAndStaleCommands()
    {
        using Mode = headsetcontrol::SidetoneMode;
        const bool wasEnabled = headsetcontrol::isTestDeviceEnabled();
        const int previousProfile = headsetcontrol::getTestProfile();
        const QString first = "1234:0001:A";
        const QString second = "1234:0002:B";
        QString key = first;
        Mode mode = Mode::Levels;
        HeadsetControlMonitor monitor(nullptr, [] {
            auto devices = headsetcontrol::discover();
            std::erase_if(devices, [](const auto& headset) {
                return headset.vendorId() != 0xF00B || headset.productId() != 0xA00C;
            });
            return devices;
        }, [](const auto& headset) { return headset.getEqualizerInfo(); },
           [&](const auto&) { return mode; }, [&](const auto&) { return key; });
        const auto cleanup = qScopeGuard([&] {
            monitor.stopMonitoring();
            headsetcontrol::enableTestDevice(wasEnabled);
            headsetcontrol::setTestProfile(previousProfile);
        });
        monitor.setTestProfile(10);
        monitor.setTestModeEnabled(true);
        monitor.setDesiredSettings({{"sidetone", 50}});
        QSignalSpy writes(&monitor, &HeadsetControlMonitor::settingApplied);
        QSignalSpy errors(&monitor, &HeadsetControlMonitor::operationErrorChanged);
        monitor.startMonitoring();
        QCOMPARE(writes.size(), 1);
        QCOMPARE(writes.last().at(1).toInt(), 50);
        const auto original = monitor.snapshot().sidetoneTarget();
        headsetcontrol::setTestProfile(1);
        monitor.setSidetone(100, 1, original);
        for (int i = 0; i < 3; ++i)
            monitor.setDesiredSettings({});
        QVERIFY(errors.last().at(0).toString().contains("sidetone: retry limit reached"));
        QCOMPARE(writes.size(), 1);
        key = second;
        monitor.requestRefresh();
        QCOMPARE(monitor.snapshot().activeDeviceKey, second);
        QCOMPARE(writes.size(), 2);
        QCOMPARE(writes.last().at(1).toInt(), 100); // Shared saved level, fresh retry budget.
        monitor.setSidetone(77, 2, original);
        QCOMPARE(writes.size(), 3); // B restores the updated shared slider preference.
        QCOMPARE(writes.last().at(1).toInt(), 77);
        monitor.requestRefresh();
        QCOMPARE(writes.size(), 3);
        writes.clear();
        key = first;
        monitor.requestRefresh();
        QCOMPARE(writes.size(), 1);
        QCOMPARE(writes.last().at(1).toInt(), 77);

        mode = Mode::OnOff;
        monitor.requestRefresh();
        QCOMPARE(writes.size(), 2);
        QCOMPARE(writes.last().at(1).toInt(), 128);
        const auto binary = monitor.snapshot().sidetoneTarget();
        monitor.stopMonitoring();
        monitor.setSidetone(0, 3, binary); // Saved Off before the disconnect.
        QCOMPARE(writes.size(), 2);
        monitor.startMonitoring();
        QCOMPARE(writes.size(), 3);
        QCOMPARE(writes.last().at(1).toInt(), 0);
        monitor.setSidetone(128, 4, binary); // Arrived after A reconnected.
        QCOMPARE(writes.size(), 4);
        QCOMPARE(writes.last().at(1).toInt(), 128);
        key = second;
        monitor.requestRefresh();
        QCOMPARE(writes.size(), 5);
        QCOMPARE(writes.last().at(1).toInt(), 128);
        monitor.setSidetone(0, 5, binary);
        monitor.requestRefresh();
        QCOMPARE(writes.size(), 5); // B retains its own fallback.
        key = first;
        monitor.requestRefresh();
        QCOMPARE(writes.size(), 6);
        QCOMPARE(writes.last().at(1).toInt(), 0);
        monitor.setTestProfile(3);
        QCOMPARE(monitor.snapshot().sidetoneLevel, 85);
        const auto beforeReconnect = monitor.snapshot();
        monitor.stopMonitoring();
        monitor.startMonitoring();
        QVERIFY(beforeReconnect.sidetoneGeneration != monitor.snapshot().sidetoneGeneration);
        QCOMPARE(monitor.snapshot().sidetoneLevel, 85);
        monitor.setSidetone(0, 6, beforeReconnect.sidetoneTarget());
        QCOMPARE(writes.size(), 7); // Same readable switch, new handle.
        QCOMPARE(writes.last().at(1).toInt(), 0);
        QCOMPARE(monitor.snapshot().sidetoneLevel, 0);
        key = second;
        monitor.requestRefresh();
        QSignalSpy adopted(&monitor, &HeadsetControlMonitor::sidetoneAdopted);
        monitor.setSidetone(0, 7, binary);
        QCOMPARE(writes.size(), 7);
        QCOMPARE(monitor.snapshot().sidetoneLevel, 85);
        QVERIFY(!errors.last().at(0).toString().isEmpty());

        key = first;
        monitor.requestRefresh();
        QCOMPARE(writes.size(), 7); // The rejected Off command cannot replay on A.
        QCOMPARE(adopted.size(), 1);
        QCOMPARE(adopted.last().at(0).toInt(), 128);
        QCOMPARE(adopted.last().at(1).toULongLong(), quint64(7));
        QCOMPARE(adopted.last().at(2).toString(), first);

        key = second;
        mode = Mode::Levels;
        monitor.requestRefresh();
        adopted.clear();
        monitor.setSidetone(62, 8, original); // Different readable level device.
        QCOMPARE(writes.size(), 7);
        QVERIFY(!errors.last().at(0).toString().isEmpty());
        monitor.requestRefresh();
        QCOMPARE(adopted.size(), 1); // B still reports 85 after the late edit.
        QCOMPARE(adopted.last().at(0).toInt(), 85);
        QCOMPARE(adopted.last().at(1).toULongLong(), quint64(8));
        key = first;
        monitor.requestRefresh();
        QCOMPARE(writes.size(), 7);
        monitor.setSidetone(62, 9, original);
        QCOMPARE(writes.size(), 8);
        QCOMPARE(writes.last().at(1).toInt(), 62);
        mode = Mode::Unknown;
        monitor.requestRefresh();
        monitor.setSidetone(37, 10, original); // Same key but changed mode.
        QCOMPARE(writes.size(), 8);
        QVERIFY(!errors.last().at(0).toString().isEmpty());
        mode = Mode::Levels;
        monitor.requestRefresh();
        QCOMPARE(writes.size(), 8); // Restoring the original mode cannot replay 37.
        QCOMPARE(monitor.snapshot().sidetoneLevel, 85);
        QCOMPARE(adopted.last().at(1).toULongLong(), quint64(10));
    }

    void sidetoneEditDuringDisconnectPrecedesReconnectReading()
    {
        using Mode = headsetcontrol::SidetoneMode;
        const bool wasEnabled = headsetcontrol::isTestDeviceEnabled();
        const int previousProfile = headsetcontrol::getTestProfile();
        bool connected = true;
        QString key = "1234:0001:A";
        Mode mode = Mode::Levels;
        HeadsetControlMonitor monitor(nullptr, [&] {
            if (!connected)
                return std::vector<headsetcontrol::Headset>{};
            auto devices = headsetcontrol::discover();
            std::erase_if(devices, [](const auto& headset) {
                return headset.vendorId() != 0xF00B || headset.productId() != 0xA00C;
            });
            return devices;
        }, [](const auto& headset) { return headset.getEqualizerInfo(); },
           [&](const auto&) { return mode; }, [&](const auto&) { return key; });
        const auto cleanup = qScopeGuard([&] {
            monitor.stopMonitoring();
            headsetcontrol::enableTestDevice(wasEnabled);
            headsetcontrol::setTestProfile(previousProfile);
        });
        monitor.setTestProfile(3); // Always reads 85, regardless of earlier writes.
        monitor.setTestModeEnabled(true);
        QSignalSpy writes(&monitor, &HeadsetControlMonitor::settingApplied);
        QSignalSpy adopted(&monitor, &HeadsetControlMonitor::sidetoneAdopted);
        monitor.startMonitoring();
        const auto slider = monitor.snapshot().sidetoneTarget();
        QCOMPARE(monitor.snapshot().sidetoneLevel, 85);
        QCOMPARE(adopted.size(), 1);
        connected = false;
        monitor.requestRefresh();
        QVERIFY(!monitor.snapshot().anyDeviceFound);
        QSignalSpy errors(&monitor, &HeadsetControlMonitor::operationErrorChanged);
        monitor.setSidetone(79, 1, slider);
        monitor.setSidetone(80, 2, slider);
        QCOMPARE(errors.size(), 0);
        monitor.requestRefresh(); // Another empty poll must not forget the edit.
        QCOMPARE(writes.size(), 0);
        connected = true;
        monitor.requestRefresh();
        QCOMPARE(adopted.size(), 1); // No stale adoption sent to UserSettings.
        QCOMPARE(writes.size(), 1);
        QCOMPARE(writes.first().at(0).toString(), QString("sidetone"));
        QCOMPARE(writes.first().at(1).toInt(), 80);
        QCOMPARE(monitor.snapshot().sidetoneLevel, 80);
        QCOMPARE(monitor.snapshot().sidetoneRequestRevision, quint64(2));
        monitor.requestRefresh(); // Subsequent external changes are adopted again.
        QCOMPARE(adopted.size(), 2);
        QCOMPARE(monitor.snapshot().sidetoneLevel, 85);
        QCOMPARE(writes.size(), 1);

        connected = false;
        monitor.requestRefresh();
        monitor.setSidetone(85, 3, slider);
        connected = true;
        monitor.requestRefresh();
        QCOMPARE(writes.size(), 1); // Already at the desired level.
        QCOMPARE(monitor.snapshot().sidetoneRequestRevision, quint64(3));
        adopted.clear();
        connected = false;
        monitor.requestRefresh();
        connected = true;
        monitor.requestRefresh();
        QCOMPARE(adopted.size(), 1); // The matching read completed the deferred edit.
        QCOMPARE(adopted.last().at(1).toULongLong(), quint64(3));

        connected = false;
        monitor.requestRefresh();
        monitor.setSidetone(30, 4, slider);
        key = "1234:0002:B";
        connected = true;
        monitor.requestRefresh();
        QCOMPARE(writes.size(), 1); // A different readable device shows its own level.
        QCOMPARE(monitor.snapshot().sidetoneLevel, 85);
        QCOMPARE(adopted.size(), 2);
        QCOMPARE(adopted.last().at(0).toInt(), 85);
        QCOMPARE(adopted.last().at(1).toULongLong(), quint64(4));
        key = "1234:0003:C";
        monitor.setTestProfile(10);
        QCOMPARE(writes.size(), 2); // A write-only slider restores B's reading.
        QCOMPARE(writes.last().at(1).toInt(), 85);
        key = slider.deviceKey;
        monitor.setTestProfile(3);
        QCOMPARE(writes.size(), 2); // B's adoption superseded A's deferred edit.
        QCOMPARE(adopted.size(), 3);

        connected = false;
        monitor.requestRefresh();
        monitor.setSidetone(0, 5, slider);
        mode = Mode::OnOff;
        connected = true;
        monitor.requestRefresh();
        QCOMPARE(writes.size(), 2); // Same key but a different mode.
        const auto binary = monitor.snapshot().sidetoneTarget();
        connected = false;
        monitor.requestRefresh();
        errors.clear();
        monitor.setSidetone(0, 6, binary);
        QCOMPARE(errors.size(), 0);
        const auto beforeSwitchReconnect = adopted.size();
        connected = true;
        monitor.requestRefresh();
        QCOMPARE(adopted.size(), beforeSwitchReconnect);
        QCOMPARE(writes.size(), 3);
        QCOMPARE(writes.last().at(1).toInt(), 0);
        QCOMPARE(monitor.snapshot().sidetoneLevel, 0);
    }

    void failedSidetoneEditSurvivesDisconnect_data()
    {
        QTest::addColumn<bool>("binary");
        QTest::newRow("level") << false;
        QTest::newRow("switch") << true;
    }

    void failedSidetoneEditSurvivesDisconnect()
    {
        QFETCH(bool, binary);
        using Mode = headsetcontrol::SidetoneMode;
        const bool wasEnabled = headsetcontrol::isTestDeviceEnabled();
        const int previousProfile = headsetcontrol::getTestProfile();
        bool connected = true;
        HeadsetControlMonitor monitor(nullptr, [&] {
            auto devices = connected ? headsetcontrol::discover() : std::vector<headsetcontrol::Headset>{};
            std::erase_if(devices, [](const auto& headset) {
                return headset.vendorId() != 0xF00B || headset.productId() != 0xA00C;
            });
            return devices;
        }, [](const auto& headset) { return headset.getEqualizerInfo(); },
           [binary](const auto&) { return binary ? Mode::OnOff : Mode::Levels; });
        const auto cleanup = qScopeGuard([&] {
            monitor.stopMonitoring();
            headsetcontrol::enableTestDevice(wasEnabled);
            headsetcontrol::setTestProfile(previousProfile);
        });
        monitor.setTestProfile(3);
        monitor.setTestModeEnabled(true);
        monitor.startMonitoring();
        QCOMPARE(monitor.snapshot().sidetoneLevel, 85);
        QSignalSpy writes(&monitor, &HeadsetControlMonitor::settingApplied);
        QSignalSpy adopted(&monitor, &HeadsetControlMonitor::sidetoneAdopted);
        QSignalSpy errors(&monitor, &HeadsetControlMonitor::operationErrorChanged);

        const int desired = binary ? 0 : 90;
        headsetcontrol::setTestProfile(1); // Fail the write on the still-present handle.
        monitor.setSidetone(desired, 7, monitor.snapshot().sidetoneTarget());
        QVERIFY(errors.last().at(0).toString().contains("Test error condition"));
        QCOMPARE(writes.size(), 0);
        connected = false;
        monitor.requestRefresh();
        QVERIFY(!monitor.snapshot().anyDeviceFound);

        connected = true;
        monitor.requestRefresh(); // Profile 3 still reports the old 85.
        QCOMPARE(adopted.size(), 0);
        QCOMPARE(writes.size(), 1);
        QCOMPARE(writes.first().at(0).toString(), QString("sidetone"));
        QCOMPARE(writes.first().at(1).toInt(), desired);
        QCOMPARE(monitor.snapshot().sidetoneLevel, desired);
        QCOMPARE(monitor.snapshot().sidetoneRequestRevision, quint64(7));
        QVERIFY(errors.last().at(0).toString().isEmpty());

        monitor.requestRefresh(); // A successful write releases the preference for adoption.
        QCOMPARE(writes.size(), 1);
        QCOMPARE(adopted.size(), 1);
        QCOMPARE(adopted.first().at(0).toInt(), binary ? 128 : 85);
        QCOMPARE(adopted.first().at(1).toULongLong(), quint64(7));
    }

    void sidetoneMonitoringRestartDiscardsDeferredEdit_data()
    {
        QTest::addColumn<bool>("stopBeforeEdit");
        QTest::newRow("pending-at-stop") << false;
        QTest::newRow("delivered-after-stop") << true;
    }

    void sidetoneMonitoringRestartDiscardsDeferredEdit()
    {
        QFETCH(bool, stopBeforeEdit);
        const bool wasEnabled = headsetcontrol::isTestDeviceEnabled();
        const int previousProfile = headsetcontrol::getTestProfile();
        bool connected = true;
        HeadsetControlMonitor monitor(nullptr, [&] {
            auto devices = connected ? headsetcontrol::discover() : std::vector<headsetcontrol::Headset>{};
            std::erase_if(devices, [](const auto& headset) {
                return headset.vendorId() != 0xF00B || headset.productId() != 0xA00C;
            });
            return devices;
        });
        const auto cleanup = qScopeGuard([&] {
            monitor.stopMonitoring();
            headsetcontrol::enableTestDevice(wasEnabled);
            headsetcontrol::setTestProfile(previousProfile);
        });
        monitor.setTestProfile(3);
        monitor.setTestModeEnabled(true);
        monitor.startMonitoring();
        const auto target = monitor.snapshot().sidetoneTarget();
        QVERIFY(!target.deviceKey.isEmpty());
        QCOMPARE(monitor.snapshot().sidetoneLevel, 85);
        QSignalSpy writes(&monitor, &HeadsetControlMonitor::settingApplied);
        QSignalSpy adopted(&monitor, &HeadsetControlMonitor::sidetoneAdopted);
        connected = false;
        monitor.requestRefresh();
        QVERIFY(!monitor.snapshot().anyDeviceFound);
        if (stopBeforeEdit)
            monitor.stopMonitoring();
        monitor.setSidetone(80, 1, target);
        if (!stopBeforeEdit)
            monitor.stopMonitoring();

        connected = true;
        monitor.startMonitoring();
        QCOMPARE(monitor.snapshot().activeDeviceKey, target.deviceKey);
        QCOMPARE(monitor.snapshot().sidetoneLevel, 85);
        QCOMPARE(adopted.size(), 1);
        QCOMPARE(adopted.first().at(0).toInt(), 85);
        QCOMPARE(adopted.first().at(1).toULongLong(), quint64(1));
        monitor.requestRefresh();
        QCOMPARE(writes.size(), 0);
    }

    void completedSidetoneEditsAllowHardwareChanges_data()
    {
        QTest::addColumn<bool>("exhaustRetries");
        QTest::addColumn<int>("initial");
        QTest::newRow("same-value") << false << 50;
        QTest::newRow("failed-changed") << true << 50;
        QTest::newRow("failed-unchanged") << true << 85;
    }

    void completedSidetoneEditsAllowHardwareChanges()
    {
        QFETCH(bool, exhaustRetries);
        QFETCH(int, initial);
        const bool wasEnabled = headsetcontrol::isTestDeviceEnabled();
        const int previousProfile = headsetcontrol::getTestProfile();
        HeadsetControlMonitor monitor(nullptr, [] {
            auto devices = headsetcontrol::discover();
            std::erase_if(devices, [](const auto& headset) {
                return headset.vendorId() != 0xF00B || headset.productId() != 0xA00C;
            });
            return devices;
        });
        const auto cleanup = qScopeGuard([&] {
            monitor.stopMonitoring();
            headsetcontrol::enableTestDevice(wasEnabled);
            headsetcontrol::setTestProfile(previousProfile);
        });
        monitor.setTestProfile(3);
        monitor.setTestModeEnabled(true);
        monitor.startMonitoring();
        const auto target = monitor.snapshot().sidetoneTarget();
        monitor.setSidetone(initial, 1, target);
        QCOMPARE(monitor.snapshot().sidetoneLevel, initial);
        QSignalSpy writes(&monitor, &HeadsetControlMonitor::settingApplied);
        QSignalSpy adopted(&monitor, &HeadsetControlMonitor::sidetoneAdopted);
        QSignalSpy errors(&monitor, &HeadsetControlMonitor::operationErrorChanged);
        if (exhaustRetries) {
            headsetcontrol::setTestProfile(1);
            monitor.setSidetone(90, 2, target);
            monitor.setDesiredSettings({});
            monitor.setDesiredSettings({});
            QCOMPARE(errors.size(), 3);
            QVERIFY(errors.last().at(0).toString().contains("sidetone: retry limit reached"));
            monitor.setDesiredSettings({});
            QVERIFY(errors.last().at(0).toString().isEmpty());
        } else {
            monitor.setSidetone(initial, 2, target);
        }
        QCOMPARE(writes.size(), 0);
        monitor.requestRefresh(); // The test headset now reports 85.
        QCOMPARE(writes.size(), 0);
        QCOMPARE(adopted.size(), 1);
        QCOMPARE(adopted.first().at(0).toInt(), 85);
        QCOMPARE(adopted.first().at(1).toULongLong(), quint64(2));
        QCOMPARE(monitor.snapshot().sidetoneLevel, 85);
        monitor.requestRefresh();
        QCOMPARE(adopted.size(), 1);
        QCOMPARE(writes.size(), 0);
    }

    void sidetoneTestDeviceAdoptsAndStillAcceptsWrites()
    {
        const bool wasEnabled = headsetcontrol::isTestDeviceEnabled();
        const int previousProfile = headsetcontrol::getTestProfile();
        // Discovery may enumerate USB IDs, but only the synthetic device is queried or written.
        HeadsetControlMonitor monitor(nullptr, [] {
            auto devices = headsetcontrol::discover();
            std::erase_if(devices, [](const auto& headset) {
                return headset.vendorId() != 0xF00B || headset.productId() != 0xA00C;
            });
            return devices;
        });
        const auto cleanup = qScopeGuard([&] {
            monitor.stopMonitoring();
            headsetcontrol::enableTestDevice(wasEnabled);
            headsetcontrol::setTestProfile(previousProfile);
        });
        monitor.setTestProfile(3);
        monitor.setTestModeEnabled(true);
        monitor.setDesiredSettings({{"sidetone", 0}});
        QSignalSpy adopted(&monitor, &HeadsetControlMonitor::sidetoneAdopted);
        monitor.startMonitoring();
        QCOMPARE(monitor.snapshot().sidetoneMode, headsetcontrol::SidetoneMode::Levels);
        QCOMPARE(monitor.snapshot().sidetoneLevel, 85);
        QCOMPARE(adopted.size(), 1);
        QCOMPARE(adopted.last().at(0).toInt(), 85);
        monitor.setDesiredSettings({{"lights", true}});
        QCOMPARE(monitor.snapshot().sidetoneLevel, 85);
        QCOMPARE(adopted.size(), 1);
        QSignalSpy errors(&monitor, &HeadsetControlMonitor::operationErrorChanged);
        // Fail only the synthetic device's writes after connection, keeping its cached reachability.
        headsetcontrol::setTestProfile(1);
        monitor.setSidetone(32, 1, monitor.snapshot().sidetoneTarget());
        for (bool lights : {false, true})
            monitor.setDesiredSettings({{"lights", lights}});
        QVERIFY(errors.last().at(0).toString().contains("sidetone: retry limit reached"));
        QCOMPARE(monitor.snapshot().sidetoneLevel, 85);
        // A new user action retries the same desired value, even after its budget is exhausted.
        monitor.setSidetone(32, 2, monitor.snapshot().sidetoneTarget());
        QVERIFY(errors.last().at(0).toString().contains("Test error condition"));
        QVERIFY(!errors.last().at(0).toString().contains("retry limit reached"));
        for (bool lights : {false, true})
            monitor.setDesiredSettings({{"lights", lights}});
        QVERIFY(errors.last().at(0).toString().contains("sidetone: retry limit reached"));
        // Recovery also succeeds without selecting a different value or doing a refresh.
        headsetcontrol::setTestProfile(3);
        monitor.setSidetone(32, 4, monitor.snapshot().sidetoneTarget());
        QVERIFY(errors.last().at(0).toString().isEmpty());
        QCOMPARE(monitor.snapshot().sidetoneLevel, 32); // Successful library write acknowledgement.
        QCOMPARE(adopted.size(), 1);
        monitor.setDesiredSettings({{"lights", false}});
        QCOMPARE(monitor.snapshot().sidetoneLevel, 32);
        monitor.requestRefresh(); // The upstream test device always reads back 85.
        QCOMPARE(monitor.snapshot().sidetoneLevel, 85);
        QCOMPARE(adopted.size(), 2);
        QCOMPARE(adopted.last().at(1).toULongLong(), quint64(4));
        monitor.stopMonitoring();
        QCOMPARE(monitor.snapshot().sidetoneLevel, -1);
        monitor.startMonitoring();
        QCOMPARE(monitor.snapshot().sidetoneLevel, 85);
        QCOMPARE(adopted.size(), 3);
    }

    void headsetVolumeReadableAdoptsWheelChanges()
    {
        const bool wasEnabled = headsetcontrol::isTestDeviceEnabled();
        const int previousProfile = headsetcontrol::getTestProfile();
        bool connected = true;
        HeadsetControlMonitor monitor(nullptr, [&] {
            auto devices = headsetcontrol::discover();
            std::erase_if(devices, [&](const auto& headset) {
                return !connected || headset.vendorId() != 0xF00B || headset.productId() != 0xA00C;
            });
            return devices;
        });
        const auto cleanup = qScopeGuard([&] {
            monitor.stopMonitoring();
            headsetcontrol::enableTestDevice(wasEnabled);
            headsetcontrol::setTestProfile(previousProfile);
        });
        monitor.setTestProfile(3);
        monitor.setTestModeEnabled(true);
        monitor.setDesiredSettings({{"headsetVolume", 0}});
        QSignalSpy adopted(&monitor, &HeadsetControlMonitor::headsetVolumeAdopted);
        QSignalSpy errors(&monitor, &HeadsetControlMonitor::operationErrorChanged);
        monitor.startMonitoring();
        QVERIFY(monitor.snapshot().hasHeadsetVolumeCapability);
        QVERIFY(monitor.snapshot().canReadHeadsetVolume);
        constexpr int reported = 77; // Pinned test device: native step 15 of 0–21.
        QCOMPARE(monitor.snapshot().headsetVolumeLevel, reported);
        QCOMPARE(monitor.getCachedDevices().first().headsetVolumeLevel, reported);
        QCOMPARE(adopted.size(), 1); // Saved zero was adopted, not restored over the device.
        monitor.setDesiredSettings({{"lights", true}});
        QCOMPARE(adopted.size(), 1);
        QCOMPARE(monitor.snapshot().headsetVolumeLevel, reported);
        // A failed command retains the last reading and is retried only three times.
        headsetcontrol::setTestProfile(1);
        monitor.setHeadsetVolume(32, 1);
        for (bool lights : {false, true})
            monitor.setDesiredSettings({{"lights", lights}});
        monitor.setDesiredSettings({{"lights", false}});
        QVERIFY(errors.last().at(0).toString().contains("headsetVolume: retry limit reached"));
        QCOMPARE(monitor.snapshot().headsetVolumeLevel, reported);
        // Manual refresh resets the retry budget before applying pending settings.
        headsetcontrol::setTestProfile(3);
        monitor.requestRefresh();
        // The reading still matches the original baseline, so the pending explicit edit applies.
        QCOMPARE(monitor.snapshot().headsetVolumeLevel, 32);
        monitor.requestRefresh();
        QCOMPARE(monitor.snapshot().headsetVolumeLevel, reported);
        QCOMPARE(adopted.size(), 2);
        QCOMPARE(adopted.last().at(1).toULongLong(), quint64(1));
        monitor.setHeadsetVolume(64, 2);
        QCOMPARE(monitor.snapshot().headsetVolumeLevel, 64);
        QVERIFY(errors.last().at(0).toString().isEmpty());
        monitor.requestRefresh();
        QCOMPARE(monitor.snapshot().headsetVolumeLevel, reported);
        QCOMPARE(adopted.size(), 3);
        // A failed poll clears the reading. A later successful poll recovers it.
        monitor.setTestProfile(1);
        QCOMPARE(monitor.snapshot().headsetVolumeLevel, -1);
        QCOMPARE(monitor.getCachedDevices().first().headsetVolumeLevel, -1);
        monitor.setTestProfile(3);
        QCOMPARE(monitor.snapshot().headsetVolumeLevel, reported);
        connected = false;
        monitor.requestRefresh();
        QVERIFY(!monitor.snapshot().hasHeadsetVolumeCapability);
        QVERIFY(!monitor.snapshot().canReadHeadsetVolume);
        QCOMPARE(monitor.snapshot().headsetVolumeLevel, -1);
        connected = true;
        monitor.requestRefresh();
        QCOMPARE(monitor.snapshot().headsetVolumeLevel, reported);
        monitor.stopMonitoring();
        QCOMPARE(monitor.snapshot().headsetVolumeLevel, -1);
        QVERIFY(!monitor.snapshot().canReadHeadsetVolume);
    }

    void headsetVolumeWriteOnlyWritesWithoutReadback()
    {
        const bool wasEnabled = headsetcontrol::isTestDeviceEnabled();
        const int previousProfile = headsetcontrol::getTestProfile();
        HeadsetControlMonitor monitor(nullptr, [] {
            auto devices = headsetcontrol::discover();
            std::erase_if(devices, [](const auto& headset) {
                return headset.vendorId() != 0xF00B || headset.productId() != 0xA00C;
            });
            return devices;
        });
        const auto cleanup = qScopeGuard([&] {
            monitor.stopMonitoring();
            headsetcontrol::enableTestDevice(wasEnabled);
            headsetcontrol::setTestProfile(previousProfile);
        });
        monitor.setTestProfile(6);
        monitor.setTestModeEnabled(true);
        monitor.setDesiredSettings({{"headsetVolume", -1}});
        QSignalSpy adopted(&monitor, &HeadsetControlMonitor::headsetVolumeAdopted);
        QSignalSpy errors(&monitor, &HeadsetControlMonitor::operationErrorChanged);
        monitor.startMonitoring();
        QVERIFY(monitor.snapshot().hasHeadsetVolumeCapability);
        QVERIFY(!monitor.snapshot().canReadHeadsetVolume);
        QCOMPARE(monitor.snapshot().headsetVolumeLevel, -1);
        for (int level : {0, 64, 128, 1000}) {
            monitor.setHeadsetVolume(level);
            QVERIFY(errors.last().at(0).toString().isEmpty());
            QCOMPARE(monitor.snapshot().headsetVolumeLevel, -1); // A write ack is not a reading.
        }
        monitor.requestRefresh();
        QCOMPARE(monitor.getCachedDevices().first().headsetVolumeLevel, -1);
        QCOMPARE(adopted.size(), 0);
        monitor.setTestProfile(1); // Failed writes make acknowledgement and unset guards observable.
        monitor.setDesiredSettings({{"headsetVolume", 128}});
        QVERIFY(errors.last().at(0).toString().isEmpty()); // Already acknowledged; no duplicate write.
        monitor.setHeadsetVolume(-1);
        QVERIFY(errors.last().at(0).toString().isEmpty());
        monitor.setHeadsetVolume(128);
        QVERIFY(errors.last().at(0).toString().contains("Test error condition"));
        monitor.setHeadsetVolume(-1);
        monitor.setTestProfile(6);
        QVERIFY(errors.last().at(0).toString().isEmpty());
        // A saved level is restored for write-only hardware without an explicit command flag.
        monitor.setDesiredSettings({{"headsetVolume", 48}});
        QVERIFY(errors.last().at(0).toString().isEmpty());
        monitor.stopMonitoring();
        monitor.startMonitoring();
        QVERIFY(errors.last().at(0).toString().isEmpty());
        QVERIFY(!monitor.snapshot().canReadHeadsetVolume);
        QCOMPARE(monitor.snapshot().headsetVolumeLevel, -1);
        monitor.setTestProfile(1);
        monitor.setDesiredSettings({{"headsetVolume", 48}});
        QVERIFY(errors.last().at(0).toString().isEmpty()); // Restoration was acknowledged.
        monitor.setHeadsetVolume(-1);
        monitor.setHeadsetVolume(48);
        QVERIFY(errors.last().at(0).toString().contains("Test error condition"));
        monitor.setHeadsetVolume(-1);
        monitor.setTestProfile(3);
        QVERIFY(monitor.snapshot().canReadHeadsetVolume);
        QCOMPARE(monitor.snapshot().headsetVolumeLevel, 77);
        QCOMPARE(adopted.size(), 1);
        monitor.setTestProfile(6);
        QVERIFY(!monitor.snapshot().canReadHeadsetVolume);
        QCOMPARE(monitor.snapshot().headsetVolumeLevel, -1);
        QCOMPARE(adopted.size(), 1);
    }

    void readableSettingsFollowHardware_data()
    {
        QTest::addColumn<QString>("key");
        QTest::addColumn<int>("capability");
        QTest::addColumn<int>("maximum");
        QTest::addColumn<int>("reported"); // Pinned test device.
        QTest::addColumn<int>("external");
        QTest::addColumn<int>("edited");
        QTest::newRow("micVolume") << QString("micVolume") << int(CAP_MICROPHONE_VOLUME) << 128 << 72 << 0 << 100;
        QTest::newRow("volumeLimiter") << QString("volumeLimiter") << int(CAP_VOLUME_LIMITER) << 1 << 1 << 0 << 1;
        QTest::newRow("inactiveTime") << QString("inactiveTime") << int(CAP_INACTIVE_TIME) << 255 << 30 << 0 << 45;
        QTest::newRow("inactiveTimeExtended") << QString("inactiveTime") << int(CAP_INACTIVE_TIME) << 255 << 30 << 120 << 119;
        QTest::newRow("micMuteLedBrightness") << QString("micMuteLedBrightness")
            << int(CAP_MICROPHONE_MUTE_LED_BRIGHTNESS) << 3 << 1 << 0 << 3;
    }

    void readableSettingsFollowHardware()
    {
        QFETCH(QString, key); QFETCH(int, capability); QFETCH(int, maximum);
        QFETCH(int, reported); QFETCH(int, external); QFETCH(int, edited);
        const bool wasEnabled = headsetcontrol::isTestDeviceEnabled();
        const int previousProfile = headsetcontrol::getTestProfile();
        bool connected = true;
        std::optional<int> hardware; // Empty: this read fails while the headset stays reachable.
        int reads = 0;
        HeadsetControlMonitor monitor(nullptr, [&] {
            auto devices = connected ? headsetcontrol::discover() : std::vector<headsetcontrol::Headset>{};
            std::erase_if(devices, [](const auto& headset) {
                return headset.vendorId() != 0xF00B || headset.productId() != 0xA00C;
            });
            return devices;
        }, [](const headsetcontrol::Headset& headset) { return headset.getEqualizerInfo(); },
        &headsetcontrol::Headset::getSidetoneMode, [](const headsetcontrol::Headset&) { return QString("device-a"); },
        [&](headsetcontrol::Headset&, capabilities requested) -> headsetcontrol::Result<int> {
            if (int(requested) != capability)
                return headsetcontrol::DeviceError::timeout("Not under test");
            ++reads;
            if (!hardware)
                return headsetcontrol::DeviceError::timeout("Simulated read failure");
            return *hardware;
        });
        const auto cleanup = qScopeGuard([&] {
            monitor.stopMonitoring();
            headsetcontrol::enableTestDevice(wasEnabled);
            headsetcontrol::setTestProfile(previousProfile);
        });
        QList<int> writes;
        connect(&monitor, &HeadsetControlMonitor::settingApplied, &monitor, [&](const QString& applied, const QVariant& value) {
            if (applied == key) {
                writes.append(value.toInt());
                hardware = value.toInt();
            }
        });
        QSignalSpy adopted(&monitor, &HeadsetControlMonitor::settingAdopted);
        QSignalSpy equalizerWrites(&monitor, &HeadsetControlMonitor::equalizerApplied);
        QSignalSpy errors(&monitor, &HeadsetControlMonitor::operationErrorChanged);
        const auto readback = [&] { return monitor.snapshot().settingReadbacks.value(key); };
        monitor.setTestProfile(3);
        monitor.setTestModeEnabled(true);
        monitor.setDesiredSettings({{key, edited}});

        // A failed first read stays unknown and restores neither the saved value nor zero.
        monitor.startMonitoring();
        QVERIFY(readback().readable);
        QCOMPARE(reads, 1);
        QCOMPARE(readback().level, -1);
        QVERIFY(!monitor.getCachedDevices().first().settingLevels.contains(key));
        monitor.setDesiredSettings({{"lights", false}});
        QCOMPARE(adopted.size(), 0);
        QVERIFY(writes.isEmpty());

        // Out-of-range values are unknown too.
        for (int invalid : {-1, maximum + 1}) {
            hardware = invalid;
            monitor.requestRefresh();
            QCOMPARE(readback().level, -1);
        }
        QCOMPARE(adopted.size(), 0);

        // Successful readings and external changes, including zero, are adopted without writing.
        for (int value : {reported, external, reported}) {
            hardware = value;
            for (int poll = 0; poll < 2; ++poll) {
                monitor.requestRefresh();
                QCOMPARE(readback().level, value);
                QCOMPARE(monitor.getCachedDevices().first().settingLevels.value(key), value);
                QCOMPARE(adopted.last().at(0).toString(), key);
                QCOMPARE(adopted.last().at(1).toInt(), value);
            }
            monitor.setDesiredSettings({{"lights", value != reported}}); // Unrelated settings snapshot.
        }
        QCOMPARE(adopted.size(), 3);
        hardware.reset();
        monitor.requestRefresh();
        QCOMPARE(readback().level, -1);
        QCOMPARE(adopted.size(), 3);
        QVERIFY(writes.isEmpty());

        // An explicit edit writes once; matching readings neither echo nor replay it.
        hardware = external;
        monitor.requestRefresh();
        QCOMPARE(adopted.size(), 4);
        monitor.editSetting(key, edited, 7, "device-a");
        QCOMPARE(writes, QList<int>{edited});
        QCOMPARE(readback().level, edited);
        QCOMPARE(readback().requestRevision, quint64(7));
        monitor.requestRefresh();
        monitor.requestRefresh();
        QCOMPARE(writes.size(), 1);
        QCOMPARE(adopted.size(), 4);
        hardware = external; // Changed on the headset after the edit.
        monitor.requestRefresh();
        QCOMPARE(readback().level, external);
        QCOMPARE(adopted.size(), 5);
        QCOMPARE(adopted.last().at(2).toULongLong(), quint64(7));

        // An edit aimed at another headset, and "Not set", never write to this one.
        monitor.editSetting(key, edited, 8, "device-b");
        monitor.requestRefresh();
        QCOMPARE(adopted.size(), 6);
        QCOMPARE(adopted.last().at(1).toInt(), external);
        monitor.editSetting(key, -1, 9, "device-a");
        monitor.requestRefresh();
        QCOMPARE(adopted.size(), 7);
        QCOMPARE(writes.size(), 1);

        // Reconnecting reads again. Only an edit made while disconnected is written.
        connected = false;
        monitor.requestRefresh();
        QVERIFY(!readback().readable);
        QCOMPARE(readback().level, -1);
        hardware = reported;
        connected = true;
        monitor.requestRefresh();
        QCOMPARE(readback().level, reported);
        QCOMPARE(writes.size(), 1);
        hardware = external;
        monitor.requestRefresh();
        connected = false;
        monitor.requestRefresh();
        monitor.editSetting(key, edited, 10, "device-a");
        QCOMPARE(writes.size(), 1);
        connected = true;
        monitor.requestRefresh();
        QCOMPARE(writes, (QList<int>{edited, edited}));
        QCOMPARE(readback().level, edited);

        // Failed writes are bounded, then the hardware value wins again.
        hardware = external;
        monitor.requestRefresh();
        const int adoptions = adopted.size();
        headsetcontrol::setTestProfile(10); // The library now rejects this setter.
        monitor.editSetting(key, edited, 11, "device-a");
        QVERIFY(errors.last().at(0).toString().startsWith(key + ": "));
        QCOMPARE(readback().level, external);
        monitor.setDesiredSettings({});
        QVERIFY(!errors.last().at(0).toString().contains("retry limit reached"));
        monitor.setDesiredSettings({});
        QVERIFY(errors.last().at(0).toString().contains(key + ": retry limit reached"));
        headsetcontrol::setTestProfile(3);
        monitor.setDesiredSettings({});
        QVERIFY(errors.last().at(0).toString().isEmpty());
        monitor.requestRefresh();
        QCOMPARE(adopted.size(), adoptions + 1); // Also when the value never changed.
        QCOMPARE(adopted.last().at(1).toInt(), external);
        QCOMPARE(writes.size(), 2);

        // Unreachable headsets are not queried.
        const int previousReads = reads;
        for (int profile : {1, 4, 5}) { // Selectable for write tests, but their battery query fails.
            monitor.setTestProfile(profile);
            QVERIFY(readback().readable);
            QCOMPARE(reads, previousReads);
            QCOMPARE(readback().level, -1);
        }

        // Write-only headsets restore the saved value once and never claim a reading.
        connected = false;
        monitor.requestRefresh();
        connected = true;
        monitor.setTestProfile(6);
        QVERIFY(!readback().readable);
        QCOMPARE(reads, previousReads);
        QCOMPARE(writes, (QList<int>{edited, edited, external}));
        monitor.editSetting(key, edited, 12, "device-a");
        QCOMPARE(writes.last(), edited);
        monitor.editSetting(key, edited, 13, "device-a"); // Already acknowledged.
        monitor.requestRefresh();
        QCOMPARE(writes.size(), 4);
        QCOMPARE(readback().level, -1);
        QCOMPARE(readback().requestRevision, quint64(13));
        monitor.stopMonitoring();
        monitor.startMonitoring();
        QCOMPARE(writes.size(), 5);
        QCOMPARE(adopted.size(), adoptions + 1);
        QCOMPARE(equalizerWrites.size(), 0); // No equalizer selection was ever saved.
    }

    void settingEditWaitsForItsOwnHeadset()
    {
        const bool wasEnabled = headsetcontrol::isTestDeviceEnabled();
        const int previousProfile = headsetcontrol::getTestProfile();
        QString deviceKey = "device-a";
        bool connected = true;
        HeadsetControlMonitor monitor(nullptr, [&] {
            auto devices = connected ? headsetcontrol::discover() : std::vector<headsetcontrol::Headset>{};
            std::erase_if(devices, [](const auto& headset) {
                return headset.vendorId() != 0xF00B || headset.productId() != 0xA00C;
            });
            return devices;
        }, [](const headsetcontrol::Headset& headset) { return headset.getEqualizerInfo(); },
        &headsetcontrol::Headset::getSidetoneMode, [&](const headsetcontrol::Headset&) { return deviceKey; });
        const auto cleanup = qScopeGuard([&] {
            monitor.stopMonitoring();
            headsetcontrol::enableTestDevice(wasEnabled);
            headsetcontrol::setTestProfile(previousProfile);
        });
        QStringList writes;
        connect(&monitor, &HeadsetControlMonitor::settingApplied, &monitor, [&](const QString& key, const QVariant& value) {
            if (key == "micVolume")
                writes.append(deviceKey + ":" + value.toString());
        });
        QSignalSpy equalizerWrites(&monitor, &HeadsetControlMonitor::equalizerApplied);
        const auto connectAs = [&](const QString& key, int profile) {
            connected = false;
            monitor.requestRefresh();
            deviceKey = key;
            connected = true;
            monitor.setTestProfile(profile); // Polls when the profile changes.
            monitor.requestRefresh();
        };
        monitor.setTestProfile(3);
        monitor.setTestModeEnabled(true);
        monitor.startMonitoring();
        connected = false;
        monitor.requestRefresh();
        const QVariantMap entry{{"custom", false}, {"preset", 1}, {"bands", QVariantList{}}};
        monitor.editSetting("micVolume", 40, 1, "device-a");
        monitor.editEqualizer(entry, 1, "device-a");
        connectAs("device-b", 6);
        QCOMPARE(writes, QStringList{"device-b:40"}); // Write-only: restores the shared preference.
        connectAs("device-a", 3);
        QCOMPARE(writes, (QStringList{"device-b:40", "device-a:40"}));
        QCOMPARE(equalizerWrites.size(), 1); // The equalizer edit also reached only its own headset.
        QCOMPARE(monitor.snapshot().activeEqualizerPreset, 2); // Fixed test-device reading from the last poll.

        connected = false;
        monitor.requestRefresh();
        monitor.editSetting("micVolume", 50, 2, "device-a");
        connectAs("device-b", 2); // Readable: its reading replaces the shared preference and the edit.
        connectAs("device-a", 3);
        QCOMPARE(writes.size(), 2);
        QCOMPARE(monitor.snapshot().settingReadbacks.value("micVolume").level, 72);

        connected = false;
        monitor.requestRefresh();
        monitor.editSetting("micVolume", 60, 3, "device-a");
        monitor.stopMonitoring(); // Discards deferred edits.
        connected = true;
        monitor.startMonitoring();
        QCOMPARE(writes.size(), 2);
        QCOMPARE(equalizerWrites.size(), 1);
    }

    void testDeviceProfilesReportHardwareState()
    {
        const bool wasEnabled = headsetcontrol::isTestDeviceEnabled();
        const int previousProfile = headsetcontrol::getTestProfile();
        HeadsetControlMonitor monitor(nullptr, [] {
            auto devices = headsetcontrol::discover();
            std::erase_if(devices, [](const auto& headset) {
                return headset.vendorId() != 0xF00B || headset.productId() != 0xA00C;
            });
            return devices;
        });
        const auto cleanup = qScopeGuard([&] {
            monitor.stopMonitoring();
            headsetcontrol::enableTestDevice(wasEnabled);
            headsetcontrol::setTestProfile(previousProfile);
        });
        QSignalSpy writes(&monitor, &HeadsetControlMonitor::settingApplied);
        const auto level = [&](const char* key) { return monitor.snapshot().settingReadbacks.value(key).level; };
        monitor.setTestProfile(3);
        monitor.setTestModeEnabled(true);
        // Saved values differ from every reading below; none may reach the hardware.
        monitor.setDesiredSettings({{"micVolume", 0}, {"volumeLimiter", 0}, {"inactiveTime", 90},
                                    {"micMuteLedBrightness", 3}, {"equalizerPreset", 0}});
        monitor.startMonitoring();
        for (int profile : {3, 11, 12, 3}) {
            monitor.setTestProfile(profile);
            QCOMPARE(monitor.snapshot().testProfile, profile);
            QCOMPARE(level("micVolume"), 72);
            QCOMPARE(level("volumeLimiter"), 1);
            QCOMPARE(level("micMuteLedBrightness"), 1);
            QCOMPARE(level("inactiveTime"), profile == 12 ? 0 : 30); // Zero means never, not unknown.
            QVERIFY(monitor.snapshot().canReadEqualizerPreset);
            QCOMPARE(monitor.snapshot().activeEqualizerPreset, profile == 11 ? int(headsetcontrol::EQUALIZER_PRESET_CUSTOM) : 2);
            monitor.requestRefresh();
        }
        QCOMPARE(writes.size(), 0);
        monitor.setTestProfile(10);
        for (const char* key : {"micVolume", "volumeLimiter", "inactiveTime", "micMuteLedBrightness"}) {
            QVERIFY(!monitor.snapshot().settingReadbacks.value(key).readable);
            QCOMPARE(level(key), -1);
        }
        QVERIFY(!monitor.snapshot().canReadEqualizerPreset);
        QCOMPARE(monitor.snapshot().activeEqualizerPreset, -1);
        for (const auto& write : writes)
            QCOMPARE(write.at(0).toString(), QString("sidetone")); // Write-only here, so it is restored.
    }

    void readableEqualizerWritesOnlyExplicitEdits()
    {
        const bool wasEnabled = headsetcontrol::isTestDeviceEnabled();
        const int previousProfile = headsetcontrol::getTestProfile();
        bool connected = true;
        bool layoutKnown = true;
        std::optional<int> hardware = headsetcontrol::EQUALIZER_PRESET_CUSTOM;
        HeadsetControlMonitor monitor(nullptr, [&] {
            auto devices = connected ? headsetcontrol::discover() : std::vector<headsetcontrol::Headset>{};
            std::erase_if(devices, [](const auto& headset) {
                return headset.vendorId() != 0xF00B || headset.productId() != 0xA00C;
            });
            return devices;
        }, [&](const headsetcontrol::Headset& headset) {
            return layoutKnown ? headset.getEqualizerInfo() : std::nullopt;
        }, &headsetcontrol::Headset::getSidetoneMode, [](const headsetcontrol::Headset&) { return QString("device-a"); },
        [&](headsetcontrol::Headset&, capabilities capability) -> headsetcontrol::Result<int> {
            if (capability != CAP_EQUALIZER_PRESET || !hardware)
                return headsetcontrol::DeviceError::timeout("Simulated read failure");
            return *hardware;
        });
        const auto cleanup = qScopeGuard([&] {
            monitor.stopMonitoring();
            headsetcontrol::enableTestDevice(wasEnabled);
            headsetcontrol::setTestProfile(previousProfile);
        });
        QSignalSpy writes(&monitor, &HeadsetControlMonitor::equalizerApplied);
        QSignalSpy errors(&monitor, &HeadsetControlMonitor::operationErrorChanged);
        const auto active = [&] { return monitor.snapshot().activeEqualizerPreset; };
        QVariantList bands{3., 0., 0., 0., 0., 0., 0., 0., 0., 0.};
        const QVariantMap curve{{"custom", true}, {"preset", 1}, {"bands", bands}};
        const QVariantMap preset{{"custom", false}, {"preset", 1}, {"bands", bands}};
        const auto saved = [](const QVariantMap& entry) {
            return QVariantMap{{"equalizerPreset", 0}, {"equalizers", QVariantMap{{"device-a", entry}}}};
        };
        monitor.setTestProfile(3);
        monitor.setTestModeEnabled(true);
        // Neither saved selection replaces what the headset reports, custom or not.
        for (const auto& entry : {curve, preset}) {
            monitor.setDesiredSettings(saved(entry));
            monitor.startMonitoring();
            for (std::optional<int> reading : {std::optional<int>(headsetcontrol::EQUALIZER_PRESET_CUSTOM), std::optional<int>(2),
                                               std::optional<int>(), std::optional<int>(headsetcontrol::EQUALIZER_PRESET_CUSTOM)}) {
                hardware = reading;
                monitor.requestRefresh();
                QCOMPARE(active(), reading.value_or(-1));
                monitor.setDesiredSettings(saved(entry));
            }
            connected = false;
            monitor.requestRefresh();
            QCOMPARE(active(), -1);
            QVERIFY(!monitor.snapshot().canReadEqualizerPreset);
            connected = true;
            monitor.requestRefresh();
            QCOMPARE(active(), int(headsetcontrol::EQUALIZER_PRESET_CUSTOM));
            monitor.stopMonitoring();
        }
        QCOMPARE(writes.size(), 0);
        QVERIFY(errors.last().at(0).toString().isEmpty());

        // Explicit edits write once each, also when they repeat the saved selection.
        monitor.startMonitoring();
        monitor.editEqualizer(preset, 1, "device-a");
        QCOMPARE(writes.size(), 1);
        QCOMPARE(active(), 1);
        QCOMPARE(monitor.snapshot().equalizerRequestRevision, quint64(1));
        hardware = headsetcontrol::EQUALIZER_PRESET_CUSTOM; // Changed outside the app.
        monitor.requestRefresh();
        QCOMPARE(active(), int(headsetcontrol::EQUALIZER_PRESET_CUSTOM));
        QCOMPARE(writes.size(), 1);
        monitor.editEqualizer(preset, 2, "device-a");
        QCOMPARE(writes.size(), 2);
        monitor.editEqualizer(curve, 3, "device-a");
        QCOMPARE(writes.size(), 3);
        QCOMPARE(writes.last().at(0).toBool(), true);
        QCOMPARE(active(), int(headsetcontrol::EQUALIZER_PRESET_CUSTOM));
        for (int reading : {int(headsetcontrol::EQUALIZER_PRESET_CUSTOM), 0, 3}) {
            hardware = reading;
            monitor.requestRefresh();
            QCOMPARE(active(), reading);
        }
        monitor.editEqualizer(curve, 4, "device-b");
        QCOMPARE(monitor.snapshot().equalizerRequestRevision, quint64(4));
        monitor.requestRefresh();
        QCOMPARE(writes.size(), 3);

        // Failures are bounded and an exhausted edit is not replayed after recovery.
        headsetcontrol::setTestProfile(1);
        monitor.editEqualizer(preset, 5, "device-a");
        QVERIFY(errors.last().at(0).toString().contains("Test error condition"));
        QCOMPARE(active(), 3); // The last reading still stands.
        monitor.setDesiredSettings({});
        QVERIFY(!errors.last().at(0).toString().contains("retry limit reached"));
        monitor.setDesiredSettings({});
        QVERIFY(errors.last().at(0).toString().contains("equalizer: retry limit reached"));
        headsetcontrol::setTestProfile(3);
        monitor.setDesiredSettings({});
        monitor.requestRefresh();
        QCOMPARE(writes.size(), 3);
        QVERIFY(errors.last().at(0).toString().isEmpty());
        // A transient failure keeps the edit for the next poll.
        headsetcontrol::setTestProfile(1);
        monitor.editEqualizer(preset, 6, "device-a");
        headsetcontrol::setTestProfile(3);
        monitor.requestRefresh();
        QCOMPARE(writes.size(), 4);

        // An unusable curve is reported once and never retried by polling.
        auto mismatched = curve;
        mismatched["bands"] = QVariantList{0.};
        monitor.editEqualizer(mismatched, 7, "device-a");
        QVERIFY(errors.last().at(0).toString().contains("equalizerCurve"));
        monitor.requestRefresh();
        QCOMPARE(writes.size(), 4);
        QVERIFY(errors.last().at(0).toString().isEmpty());

        // Bootstrapping an unknown layout happens only as part of an explicit edit.
        connected = false;
        monitor.requestRefresh();
        layoutKnown = false;
        connected = true;
        monitor.requestRefresh();
        QCOMPARE(writes.size(), 4);
        const auto revealLayout = connect(&monitor, &HeadsetControlMonitor::equalizerApplied, &monitor,
                                          [&](bool custom) { layoutKnown = layoutKnown || !custom; });
        monitor.editEqualizer(curve, 8, "device-a");
        disconnect(revealLayout);
        QCOMPARE(writes.size(), 6);
        QCOMPARE(writes.at(4).at(0).toBool(), false);
        QCOMPARE(writes.at(5).at(0).toBool(), true);
        layoutKnown = false;
        monitor.requestRefresh();
        QCOMPARE(writes.size(), 6);

        // The same saved entry is still restored once where the preset is write-only.
        layoutKnown = true;
        monitor.setDesiredSettings(saved(preset));
        QCOMPARE(writes.size(), 6);
        monitor.setTestProfile(6);
        QCOMPARE(active(), -1);
        QCOMPARE(writes.size(), 7);
        monitor.editEqualizer(preset, 9, "device-a");
        monitor.requestRefresh();
        QCOMPARE(writes.size(), 7);
        QCOMPARE(monitor.snapshot().equalizerRequestRevision, quint64(9));
    }

    void settingBridgeKeepsEditsAndAdoptsReadings_data()
    {
        QTest::addColumn<QByteArray>("name");
        QTest::addColumn<int>("reading");
        QTest::addColumn<int>("edited");
        QTest::newRow("micVolume") << QByteArray("MicVolume") << 72 << 100;
        QTest::newRow("volumeLimiter") << QByteArray("VolumeLimiter") << 1 << 0;
        QTest::newRow("inactiveTime") << QByteArray("InactiveTime") << 30 << 45;
        QTest::newRow("inactiveTimeExtended") << QByteArray("InactiveTime") << 120 << 119;
        QTest::newRow("inactiveTimeMaximum") << QByteArray("InactiveTime") << 255 << 254;
        QTest::newRow("micMuteLedBrightness") << QByteArray("MicMuteLedBrightness") << 1 << 3;
    }

    void settingBridgeKeepsEditsAndAdoptsReadings()
    {
        QFETCH(QByteArray, name); QFETCH(int, reading); QFETCH(int, edited);
        const QByteArray property = name.left(1).toLower() + name.mid(1);
        const QByteArray setting = "headsetcontrol" + name;
        const QString key = QString::fromLatin1(property);
        auto* settings = UserSettings::instance();
        settings->setHeadsetcontrolMonitoring(false);
        QVERIFY(settings->setProperty(setting.constData(), edited));
        auto* bridge = HeadsetControlBridge::instance();
        const auto cleanup = qScopeGuard([&] {
            delete bridge;
            drainRetiredWorkerThreads();
        });
        HeadsetControlState state;
        const auto applyState = [&](int level, quint64 revision, bool readable = true) {
            state.anyDeviceFound = true;
            state.activeDeviceKey = "device-a";
            state.settingReadbacks[key] = {readable, level, revision};
            return QMetaObject::invokeMethod(bridge, "applyState", Qt::DirectConnection, Q_ARG(HeadsetControlState, state));
        };
        const auto adopt = [&](int level, quint64 revision) {
            return QMetaObject::invokeMethod(bridge, "adoptSetting", Qt::DirectConnection, Q_ARG(QString, key),
                                             Q_ARG(int, level), Q_ARG(quint64, revision));
        };
        const auto shown = [&] { return bridge->property(property.constData()).toInt(); };
        const auto saved = [&] { return settings->property(setting.constData()).toInt(); };
        const auto readable = [&] { return bridge->property(("canRead" + name).constData()).toBool(); };
        QSignalSpy changes(bridge, &HeadsetControlBridge::settingReadbacksChanged);
        QVERIFY(applyState(-1, 0));
        QVERIFY(readable());
        QCOMPARE(bridge->property((property + "Level").constData()).toInt(), -1);
        QCOMPARE(shown(), edited); // Unknown readings fall back to the saved choice, not zero.
        QCOMPARE(changes.size(), 1);
        QVERIFY(applyState(-1, 0));
        QCOMPARE(changes.size(), 1);
        // The reading replaces the saved value without becoming an edit of its own.
        QVERIFY(adopt(reading, 0));
        QVERIFY(applyState(reading, 0));
        QCOMPARE(saved(), reading);
        QCOMPARE(shown(), reading);
        QVERIFY(adopt(edited, 0));
        QCOMPARE(shown(), reading); // A pending edit would show the adopted value here.
        QVERIFY(adopt(reading, 0));

        // The latest edit stays visible until its own command has been processed.
        QVERIFY(QMetaObject::invokeMethod(bridge, ("set" + name).constData(), Q_ARG(int, edited)));
        QVERIFY(QMetaObject::invokeMethod(bridge, ("set" + name).constData(), Q_ARG(int, edited))); // Same value: revision 2.
        QCOMPARE(saved(), edited);
        QCOMPARE(shown(), edited);
        QVERIFY(adopt(reading, 1)); // Reading older than the latest edit.
        QCOMPARE(saved(), edited);
        QVERIFY(applyState(reading, 1));
        QCOMPARE(shown(), edited);
        QVERIFY(applyState(edited, 2));
        QCOMPARE(shown(), edited);
        QVERIFY(adopt(reading, 2)); // Later external change.
        QVERIFY(applyState(reading, 2));
        QCOMPARE(saved(), reading);
        QCOMPARE(shown(), reading);
        QVERIFY(QMetaObject::invokeMethod(bridge, ("set" + name).constData(), Q_ARG(int, edited)));
        QVERIFY(applyState(reading, 3)); // Failed command: show the hardware value.
        QCOMPARE(shown(), reading);
        QVERIFY(applyState(-1, 3, false)); // Write-only headset: the saved choice again.
        QVERIFY(!readable());
        QCOMPARE(shown(), edited);
    }

    void equalizerBridgeSeparatesObservedStateFromSavedSelection()
    {
        auto* settings = UserSettings::instance();
        settings->setHeadsetcontrolMonitoring(false);
        settings->setHeadsetcontrolEqualizers({});
        auto* bridge = HeadsetControlBridge::instance();
        const auto cleanup = qScopeGuard([&] {
            delete bridge;
            drainRetiredWorkerThreads();
            settings->setHeadsetcontrolEqualizers({});
        });
        HeadsetControlState state;
        state.anyDeviceFound = true;
        state.hasEqualizerCapability = true;
        state.hasEqualizerPresetsCapability = true;
        state.canReadEqualizerPreset = true;
        state.activeDeviceKey = "device-a";
        state.equalizerLayout = {3, 0, 0.5, -12, 12};
        state.equalizerPresetNames = {"Flat", "Bass", "Focus"};
        const QVariantList flat{0., 0., 0.};
        const QVariantList bass{6., 2., 0.};
        state.equalizerPresetCurves = {QVariant(flat), QVariant(bass), QVariant(QVariantList{-1., 4., 0.})};
        const auto report = [&](int preset, quint64 revision) {
            state.activeEqualizerPreset = preset;
            state.equalizerRequestRevision = revision;
            return QMetaObject::invokeMethod(bridge, "applyState", Qt::DirectConnection, Q_ARG(HeadsetControlState, state));
        };
        const auto entry = [&] { return settings->headsetcontrolEqualizers().value("device-a").toMap(); };
        const auto firstBand = [&] { return bridge->equalizerBands()->index(0, 0).data(Qt::UserRole).toDouble(); };
        QSignalSpy savedChanges(settings, &UserSettings::headsetcontrolEqualizersChanged);

        QVERIFY(report(-1, 0)); // Unknown is neither preset 0 nor custom.
        QCOMPARE(bridge->equalizerPreset(), -1);
        QVERIFY(!bridge->customEqualizerReported());
        QVERIFY(report(1, 0));
        QCOMPARE(bridge->equalizerPreset(), 1);
        QCOMPARE(firstBand(), 6.0); // Known preset curve as the starting point.
        for (int unmatched : {int(headsetcontrol::EQUALIZER_PRESET_CUSTOM), 3}) {
            QVERIFY(report(unmatched, 0));
            QCOMPARE(bridge->equalizerPreset(), -1);
            QVERIFY(bridge->customEqualizerReported());
            QVERIFY(!bridge->customEqualizerEnabled()); // Not a curve saved here.
            QCOMPARE(firstBand(), 0.0); // The current bands are unknown; keep the baseline.
        }
        QCOMPARE(savedChanges.size(), 0); // Readings never touch saved preferences.

        // Choosing a preset over an external curve, twice with the same saved entry.
        bridge->setEqualizerPreset(1);
        QCOMPARE(bridge->equalizerPreset(), 1);
        QVERIFY(!bridge->customEqualizerReported());
        QVERIFY(report(1, 1));
        QVERIFY(report(headsetcontrol::EQUALIZER_PRESET_CUSTOM, 1));
        QVERIFY(bridge->customEqualizerReported());
        bridge->setEqualizerPreset(1);
        QCOMPARE(savedChanges.size(), 1);
        QCOMPARE(bridge->equalizerPreset(), 1);
        QVERIFY(report(headsetcontrol::EQUALIZER_PRESET_CUSTOM, 1)); // An older snapshot cannot settle the newer edit.
        QCOMPARE(bridge->equalizerPreset(), 1);
        QVERIFY(report(headsetcontrol::EQUALIZER_PRESET_CUSTOM, 2)); // The write failed; the external curve is still active.
        QVERIFY(bridge->customEqualizerReported());

        // Custom mode remembers the preset it replaces and survives matching a preset.
        QVERIFY(report(2, 2));
        bridge->setCustomEqualizerEnabled(true);
        QCOMPARE(entry().value("preset").toInt(), 2);
        QVERIFY(bridge->customEqualizerEnabled());
        QVERIFY(report(headsetcontrol::EQUALIZER_PRESET_CUSTOM, 3));
        QVERIFY(bridge->customEqualizerEnabled());
        bridge->startEqualizerFromPreset(0);
        QVERIFY(report(0, 4)); // Reads back as Flat because the curves are equal.
        QVERIFY(bridge->customEqualizerEnabled());
        QCOMPARE(bridge->equalizerPreset(), 0);
        bridge->setEqualizerBand("device-a", 0, 3);
        QVERIFY(report(headsetcontrol::EQUALIZER_PRESET_CUSTOM, 5));
        QCOMPARE(firstBand(), 3.0);

        // Releasing an unmoved slider is not an edit.
        const int changes = savedChanges.size();
        bridge->setEqualizerBand("device-a", 0, 3);
        QCOMPARE(savedChanges.size(), changes);
        QVERIFY(report(1, 5)); // A pending edit would hide this reading.
        QCOMPARE(bridge->equalizerPreset(), 1);
        QVERIFY(!bridge->customEqualizerEnabled()); // Preset chosen elsewhere; the saved curve is kept.
        QCOMPARE(entry().value("custom").toBool(), true);
        QCOMPARE(entry().value("bands").toList().first().toDouble(), 3.0);
        QCOMPARE(savedChanges.size(), changes);
        bridge->setCustomEqualizerEnabled(true); // Explicitly restores it.
        QVERIFY(bridge->customEqualizerEnabled());
        QCOMPARE(entry().value("bands").toList().first().toDouble(), 3.0);
    }

    void audioPolicySaveFailure_data()
    {
        QTest::addColumn<QString>("policy");
        QTest::addColumn<QString>("operation");
        for (const QString& policy : {"commApps", "appRenames", "executableRenames", "appLocks",
                                      "deviceRenames", "deviceIcons", "backgroundMutedApps"}) {
            for (const QString& operation : {"add", "replace", "remove"}) {
                if (operation == "replace" && (policy == "commApps" || policy == "appLocks" || policy == "backgroundMutedApps"))
                    continue;
                QTest::newRow(qPrintable(policy + "-" + operation)) << policy << operation;
            }
        }
    }
    void audioPolicySaveFailure()
    {
        QFETCH(QString, policy);
        QFETCH(QString, operation);
        const QMap<QString, QString> files = {{"commApps", "commapps.json"}, {"appRenames", "apprenames.json"},
            {"executableRenames", "executablenames.json"}, {"appLocks", "applocks.json"},
            {"deviceRenames", "devicerenames.json"}, {"deviceIcons", "deviceicons.json"},
            {"backgroundMutedApps", "backgroundmute.json"}};
        QVERIFY(QDir().mkpath(m_shortcutDataDirectory));
        const QString path = m_shortcutDataDirectory + "/" + files.value(policy);
        QVERIFY(JsonStore::save(path, QJsonDocument(QJsonObject{{policy, QJsonArray{}}})));
        m_shortcuts.reset(KeyboardShortcutManager::instance());
        m_audio.reset(AudioBridge::instance());
        QVERIFY(!m_audio->isReady()); // No Core Audio or HID workers are started by these tests.
        AudioApplication app;
        app.id = "session";
        app.name = "Player";
        app.executableName = "Player";
        app.executablePath = "C:\\Apps\\Player.exe";
        app.executableId = ApplicationIdentity::forSession(app.executablePath, app.name);
        app.streamIndex = 0;
        AudioManager::instance()->applicationsChanged({app});
        AudioDevice device;
        device.id = "endpoint";
        device.name = "Player";
        m_audio->outputDevices()->setDevices({device});
        auto* sessions = m_audio->getSessionsForExecutable(app.executableId);
        auto edit = [&](const QString& value) {
            if (policy == "commApps")
                return value.isEmpty() ? m_audio->removeCommApp("Player") : m_audio->addCommApp("Player");
            if (policy == "appRenames")
                return m_audio->setCustomApplicationName("Player", 0, value);
            if (policy == "executableRenames")
                return m_audio->setCustomExecutableName(app.executableId, "Player", value);
            if (policy == "appLocks")
                return m_audio->setApplicationLocked("Player", 0, !value.isEmpty());
            if (policy == "deviceRenames")
                return m_audio->setCustomDeviceName("Player", value);
            if (policy == "deviceIcons")
                return m_audio->setCustomDeviceIcon("Player", value);
            return m_audio->setApplicationMutedInBackground(app.executableId, "Player", !value.isEmpty());
        };
        auto state = [&]() -> QVariant {
            if (policy == "commApps") return m_audio->isCommApp("Player");
            if (policy == "appRenames") return m_audio->getCustomApplicationName("Player", 0);
            if (policy == "executableRenames") return m_audio->getCustomExecutableName(app.executableId, "Player");
            if (policy == "appLocks") return m_audio->isApplicationLocked("Player", 0);
            if (policy == "deviceRenames") return m_audio->getCustomDeviceName("Player");
            if (policy == "deviceIcons") return m_audio->getCustomDeviceIcon("Player");
            return m_audio->isApplicationMutedInBackground(app.executableId, "Player");
        };
        if (operation != "add")
            QVERIFY(edit("headset"));
        const auto previous = state();
        const auto saved = JsonStore::load(path, policy);
        QVERIFY(!saved.isNull());
        QSignalSpy failed(m_audio.get(), &AudioBridge::saveFailed);
        QSignalSpy commChanged(m_audio.get(), &AudioBridge::commAppsListChanged);
        QSignalSpy lockChanged(m_audio.get(), &AudioBridge::applicationLockChanged);
        QSignalSpy renameChanged(m_audio.get(), &AudioBridge::deviceRenameUpdated);
        QSignalSpy iconChanged(m_audio.get(), &AudioBridge::deviceIconUpdated);
        QSignalSpy sessionChanged(sessions, &QAbstractItemModel::dataChanged);
        QSignalSpy groupChanged(m_audio->groupedApplications(), &QAbstractItemModel::dataChanged);
        QSignalSpy deviceChanged(m_audio->outputDevices(), &QAbstractItemModel::dataChanged);
        const QString next = operation == "remove" ? QString{} : QString("speaker");
        {
            const HANDLE lock = CreateFileW(reinterpret_cast<LPCWSTR>(path.utf16()), GENERIC_READ,
                                            FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            QVERIFY(lock != INVALID_HANDLE_VALUE);
            const auto unlock = qScopeGuard([&] { CloseHandle(lock); });
            QVERIFY(!edit(next));
            QCOMPARE(state(), previous);
            QCOMPARE(JsonStore::load(path, policy), saved);
            QCOMPARE(failed.size(), 1);
            QCOMPARE(failed.first().first().toString(), m_audio->lastError());
            QVERIFY(!m_audio->lastError().isEmpty());
            QCOMPARE(commChanged.size() + lockChanged.size() + renameChanged.size() + iconChanged.size()
                     + sessionChanged.size() + groupChanged.size() + deviceChanged.size(), 0);
        }
        QVERIFY(edit(next));
        QVERIFY(m_audio->lastError().isEmpty());
        const auto accepted = state();
        QVERIFY(accepted != previous);
        const auto acceptedFile = JsonStore::load(path, policy);
        QVERIFY(acceptedFile != saved);
        QVERIFY(edit(next)); // Repeated edits must not append duplicate rules.
        QCOMPARE(JsonStore::load(path, policy), acceptedFile);
        m_audio.reset();
        m_audio.reset(AudioBridge::instance());
        QCOMPARE(state(), accepted);
    }
    void firstAudioPolicySaveFailure()
    {
        m_shortcuts.reset(KeyboardShortcutManager::instance());
        m_audio.reset(AudioBridge::instance());
        const QString path = m_shortcutDataDirectory + "/commapps.json";
        QVERIFY(QDir().mkpath(path));
        QVERIFY(!m_audio->addCommApp("Player"));
        QVERIFY(!m_audio->isCommApp("Player"));
        QVERIFY(QDir().rmdir(path));
        QVERIFY(m_audio->addCommApp("Player"));
        QVERIFY(m_audio->isCommApp("Player"));
    }
    void rememberedApplicationVolumesPersistAndIgnorePolicyWrites()
    {
        auto* settings = UserSettings::instance();
        settings->setRememberApplicationVolumes(true);
        m_shortcuts.reset(KeyboardShortcutManager::instance());
        m_audio.reset(AudioBridge::instance());
        AudioApplication player;
        player.id = "player-session";
        player.name = "Player";
        player.executableName = "Player";
        player.executablePath = "C:\\Apps\\Player.exe";
        player.executableId = ApplicationIdentity::forSession(player.executablePath, player.name);
        player.volume = 30;
        const AudioApplication systemSounds = testSystemSounds();
        AudioManager::instance()->applicationsChanged({player, systemSounds});

        AudioManager::instance()->applicationVolumeChanged(player.id, 42, false);
        AudioManager::instance()->applicationVolumeChanged(systemSounds.id, 15, false);
        const QString path = m_shortcutDataDirectory + "/applicationvolumes.json";
        QTRY_VERIFY(!JsonStore::load(path, "applicationVolumes").isNull());
        QCOMPARE(m_audio->rememberedApplicationVolume("C:/APPS/player.exe"), 42);
        QCOMPARE(m_audio->rememberedApplicationVolume(player.executableId, "Player"), 42);
        QCOMPARE(m_audio->rememberedApplicationVolume("Player"), -1); // No legacy basename rule is written.
        QCOMPARE(m_audio->rememberedApplicationVolume(systemSounds.executableId, "System sounds"), -1);
        QCOMPARE(m_audio->rememberedApplicationVolume("System sounds"), -1);

        AudioManager::instance()->applicationVolumeChanged(player.id, 10, true);
        m_audio->applyChatMixToApplications(50);
        QTest::qWait(350);
        QCOMPARE(m_audio->rememberedApplicationVolume(player.executableId), 42);
        const QJsonDocument saved = JsonStore::load(path, "applicationVolumes");
        const QJsonArray entries = saved.object().value("applicationVolumes").toArray();
        QCOMPARE(entries.size(), 1);
        QCOMPARE(entries.first().toObject().value("executableName").toString(), QString("c:/apps/player.exe"));
        QCOMPARE(entries.first().toObject().value("volume").toInt(), 42);

        m_audio.reset();
        m_audio.reset(AudioBridge::instance());
        QCOMPARE(m_audio->rememberedApplicationVolume(player.executableId, "Player"), 42);
        QVERIFY(m_audio->clearRememberedApplicationVolumes());
        QCOMPARE(m_audio->rememberedApplicationVolume(player.executableId, "Player"), -1);
        QCOMPARE(JsonStore::load(path, "applicationVolumes").object()
                     .value("applicationVolumes").toArray().size(), 0);
    }
    void rememberedApplicationVolumesClearRequiresDurableSave()
    {
        const QString path = m_shortcutDataDirectory + "/applicationvolumes.json";
        const QJsonDocument saved(QJsonObject{{"applicationVolumes", QJsonArray{
            QJsonObject{{"executableName", "player"}, {"volume", 37}}}}});
        QVERIFY(JsonStore::save(path, saved));
        m_shortcuts.reset(KeyboardShortcutManager::instance());
        m_audio.reset(AudioBridge::instance());
        QCOMPARE(m_audio->rememberedApplicationVolume("Player"), 37);
        QSignalSpy failed(m_audio.get(), &AudioBridge::saveFailed);
        {
            const HANDLE lock = CreateFileW(reinterpret_cast<LPCWSTR>(path.utf16()), GENERIC_READ,
                                            FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            QVERIFY(lock != INVALID_HANDLE_VALUE);
            const auto unlock = qScopeGuard([&] { CloseHandle(lock); });
            QVERIFY(!m_audio->clearRememberedApplicationVolumes());
            QCOMPARE(m_audio->rememberedApplicationVolume("Player"), 37);
            QCOMPARE(JsonStore::load(path, "applicationVolumes"), saved);
            QCOMPARE(failed.size(), 1);
        }
        QVERIFY(m_audio->clearRememberedApplicationVolumes());
        QCOMPARE(m_audio->rememberedApplicationVolume("Player"), -1);
    }
    void sameBasenameInstallationsAreIndependentMixerEntries()
    {
        m_shortcuts.reset(KeyboardShortcutManager::instance());
        m_audio.reset(AudioBridge::instance());
        QVERIFY(!m_audio->isReady()); // Snapshots are injected; no Core Audio worker runs.
        const auto chromeA = testSession("chrome-a", "Google Chrome", chromePath, 40, 0);
        const auto chromeB = testSession("chrome-b", "Google Chrome", chromePath, 60, 1);
        const auto chromium = testSession("chromium", "Chromium", chromiumPath, 50);
        const auto slimjet = testSession("slimjet", "Slimjet", slimjetPath, 70);
        const auto systemSounds = testSystemSounds();
        auto* groups = m_audio->groupedApplications();
        QAbstractItemModelTester tester(groups, QAbstractItemModelTester::FailureReportingMode::QtTest);
        AudioManager::instance()->applicationsChanged({chromeB, slimjet, systemSounds, chromium, chromeA});

        QCOMPARE(groups->rowCount(), 4);
        QCOMPARE(groups->index(3, 0).data(GroupedApplicationModel::IsSystemSoundsRole).toBool(), true);
        QCOMPARE(groups->index(3, 0).data(GroupedApplicationModel::ExecutableIdRole).toString(),
                 ApplicationIdentity::systemSounds());
        const QPersistentModelIndex chromeRow(groupIndex(groups, chromeA.executableId));
        const QPersistentModelIndex chromiumRow(groupIndex(groups, chromium.executableId));
        const QPersistentModelIndex slimjetRow(groupIndex(groups, slimjet.executableId));
        QVERIFY(chromeRow.isValid() && chromiumRow.isValid() && slimjetRow.isValid());
        for (const auto& row : {chromeRow, chromiumRow, slimjetRow})
            QCOMPARE(row.data(GroupedApplicationModel::ExecutableNameRole).toString(), QString("Chrome"));
        QCOMPARE(chromeRow.data(GroupedApplicationModel::SessionCountRole).toInt(), 2);
        QCOMPARE(chromeRow.data(GroupedApplicationModel::AverageVolumeRole).toInt(), 50);
        QCOMPARE(chromeRow.data(GroupedApplicationModel::DisplayNameRole).toString(), QString("Google Chrome"));
        QCOMPARE(chromeRow.data(GroupedApplicationModel::ExecutablePathRole).toString(), chromePath);
        QCOMPARE(chromiumRow.data(GroupedApplicationModel::SessionCountRole).toInt(), 1);
        QCOMPARE(chromiumRow.data(GroupedApplicationModel::DisplayNameRole).toString(), QString("Chromium"));

        // Sessions of one installation remain grouped, ordered by stream index.
        auto* chromeSessions = m_audio->getSessionsForExecutable(chromeA.executableId);
        auto* chromiumSessions = m_audio->getSessionsForExecutable(chromium.executableId);
        QCOMPARE(chromeSessions->rowCount(), 2);
        QCOMPARE(chromeSessions->index(0, 0).data(ExecutableSessionModel::IdRole).toString(), chromeA.id);
        QCOMPARE(chromeSessions->index(1, 0).data(ExecutableSessionModel::IdRole).toString(), chromeB.id);
        QCOMPARE(chromiumSessions->rowCount(), 1);
        QCOMPARE(m_audio->getSessionsForExecutable("Chrome")->rowCount(), 0);

        QSignalSpy resets(groups, &QAbstractItemModel::modelReset);
        QSignalSpy sessionResets(chromeSessions, &QAbstractItemModel::modelReset);
        // Group controls address one installation only.
        m_audio->setExecutableVolume(chromiumRow.data(GroupedApplicationModel::ExecutableIdRole).toString(), 20);
        QCOMPARE(chromiumRow.data(GroupedApplicationModel::AverageVolumeRole).toInt(), 20);
        QCOMPARE(chromeRow.data(GroupedApplicationModel::AverageVolumeRole).toInt(), 50);
        QCOMPARE(slimjetRow.data(GroupedApplicationModel::AverageVolumeRole).toInt(), 70);
        m_audio->setExecutableMute(chromeA.executableId, true);
        QVERIFY(chromeRow.data(GroupedApplicationModel::AllMutedRole).toBool());
        QVERIFY(!chromiumRow.data(GroupedApplicationModel::AnyMutedRole).toBool());
        QVERIFY(!slimjetRow.data(GroupedApplicationModel::AnyMutedRole).toBool());

        // Native volume, mute, and meter callbacks update only the owning installation.
        AudioManager::instance()->applicationVolumeChanged(chromeB.id, 80, false);
        QCOMPARE(chromeRow.data(GroupedApplicationModel::AverageVolumeRole).toInt(), 60);
        QCOMPARE(chromeSessions->index(1, 0).data(ExecutableSessionModel::VolumeRole).toInt(), 80);
        QCOMPARE(chromiumRow.data(GroupedApplicationModel::AverageVolumeRole).toInt(), 20);
        QCOMPARE(m_audio->getExecutableVolume(chromium.executableId), 50); // Worker has not confirmed 20.
        AudioManager::instance()->applicationMuteChanged(slimjet.id, true);
        QVERIFY(slimjetRow.data(GroupedApplicationModel::AllMutedRole).toBool());
        QVERIFY(!chromiumRow.data(GroupedApplicationModel::AnyMutedRole).toBool());
        AudioManager::instance()->applicationAudioLevelChanged(chromeB.id, 65);
        AudioManager::instance()->applicationAudioLevelChanged(chromium.id, 15);
        QCOMPARE(chromeRow.data(GroupedApplicationModel::AverageAudioLevelRole).toInt(), 65);
        QCOMPARE(chromiumRow.data(GroupedApplicationModel::AverageAudioLevelRole).toInt(), 15);
        QCOMPARE(slimjetRow.data(GroupedApplicationModel::AverageAudioLevelRole).toInt(), 0);
        QCOMPARE(resets.size(), 0);
        QCOMPARE(sessionResets.size(), 0);

        // A session leaving one installation keeps the other groups' rows.
        AudioManager::instance()->applicationsChanged({chromeA, chromium, slimjet, systemSounds});
        QCOMPARE(groups->rowCount(), 4);
        QCOMPARE(chromeSessions->rowCount(), 1);
        QCOMPARE(groupIndex(groups, chromeA.executableId).data(GroupedApplicationModel::SessionCountRole).toInt(), 1);
        AudioManager::instance()->applicationsChanged({chromeA, slimjet, systemSounds});
        QCOMPARE(groups->rowCount(), 3);
        QVERIFY(!groupIndex(groups, chromium.executableId).isValid());
        QVERIFY(groupIndex(groups, chromeA.executableId).isValid());
    }
    void sameNamedInstallationsKeepSeparateStreamRules()
    {
        m_shortcuts.reset(KeyboardShortcutManager::instance());
        m_audio.reset(AudioBridge::instance());
        // Both installations report the same display name. The worker indexes streams
        // per basename, so they receive different indexes (see SessionIndices tests).
        const auto stable = testSession("stable", "Browser", chromePath, 50, 0);
        const auto portable = testSession("portable", "Browser", chromiumPath, 50, 1);
        AudioManager::instance()->applicationsChanged({stable, portable});
        QCOMPARE(m_audio->groupedApplications()->rowCount(), 2);
        QCOMPARE(m_audio->getSessionsForExecutable(portable.executableId)->index(0, 0)
                     .data(ExecutableSessionModel::StreamIndexRole).toInt(), 1);
        QVERIFY(m_audio->setApplicationLocked("Browser", portable.streamIndex, true));
        QVERIFY(m_audio->setCustomApplicationName("Browser", stable.streamIndex, "Stable browser"));
        QVERIFY(m_audio->isApplicationLocked("Browser", portable.streamIndex));
        QVERIFY(!m_audio->isApplicationLocked("Browser", stable.streamIndex));
        QCOMPARE(m_audio->getDisplayNameForApplication("Browser", stable.streamIndex), QString("Stable browser"));
        QCOMPARE(m_audio->getDisplayNameForApplication("Browser", portable.streamIndex), QString("Browser"));
    }
    void executableRenameSurvivesApplicationUpdate()
    {
        m_shortcuts.reset(KeyboardShortcutManager::instance());
        m_audio.reset(AudioBridge::instance());
        const auto before = testSession("old", "Discord", R"(C:\Apps\Discord\app-1.0.9180\Discord.exe)");
        const auto after = testSession("new", "Discord", R"(C:\Apps\Discord\app-1.0.9181\Discord.exe)");
        AudioManager::instance()->applicationsChanged({before});
        QVERIFY(m_audio->setCustomExecutableName(before.executableId, before.executableName, "Chat"));
        const QPersistentModelIndex row(groupIndex(m_audio->groupedApplications(), before.executableId));
        QVERIFY(row.isValid());
        QSignalSpy pathsChanged(m_audio.get(), &AudioBridge::executablePathsChanged);
        AudioManager::instance()->applicationsChanged({after});
        QVERIFY(row.isValid());
        QCOMPARE(row.data(GroupedApplicationModel::DisplayNameRole).toString(), QString("Chat"));
        QCOMPARE(row.data(GroupedApplicationModel::ExecutablePathRole).toString(), after.executablePath);
        QCOMPARE(pathsChanged.count(), 1);
        QCOMPARE(m_shortcuts->appVolumeHotkeyPath(before.executableId, m_audio->executablePaths()), after.executablePath);
        AudioManager::instance()->applicationsChanged({});
        QCOMPARE(m_shortcuts->appVolumeHotkeyPath(before.executableId, m_audio->executablePaths()), before.executableId);
    }
    void versionedRulesUseLastEntryAndShowNewestLivePath()
    {
        auto oldApp = testSession("old", "Discord", R"(C:\Apps\app-1.9\Discord.exe)", 50, 0);
        auto newApp = testSession("new", "Discord", R"(C:\Apps\app-1.10\Discord.exe)", 50, 1);
        oldApp.iconPath = "old-icon";
        newApp.iconPath = "new-icon";
        const QString key = newApp.executableId;
        const QString oldPath = oldApp.executablePath;
        const QString newPath = newApp.executablePath;
        const QString dir = m_shortcutDataDirectory + "/";
        const QJsonArray names{QJsonObject{{"originalName", oldPath}, {"customName", "Old"}},
                               QJsonObject{{"originalName", newPath}, {"customName", "Chat"}}};
        const QJsonArray volumes{QJsonObject{{"executableName", oldPath}, {"volume", 35}},
                                 QJsonObject{{"executableName", newPath}, {"volume", 50}}};
        const auto binding = [](const QString& path, int step) {
            return QJsonObject{{"executableName", path}, {"volumeUpKey", 0}, {"volumeUpModifiers", 0},
                               {"volumeDownKey", 0}, {"volumeDownModifiers", 0}, {"volumeStepSize", step}};
        };
        const QJsonArray bindings{binding(oldPath, 2), binding(newPath, 5)};
        QVERIFY(JsonStore::save(dir + "executablenames.json", QJsonDocument(QJsonObject{{"executableRenames", names}})));
        QVERIFY(JsonStore::save(dir + "applicationvolumes.json", QJsonDocument(QJsonObject{{"applicationVolumes", volumes}})));
        QVERIFY(JsonStore::save(dir + "backgroundmute.json", QJsonDocument(QJsonObject{
            {"backgroundMutedApps", QJsonArray{"!" + oldPath, newPath}}})));
        QVERIFY(JsonStore::save(dir + "appvolumehotkeys.json", QJsonDocument(bindings)));
        UserSettings::instance()->setRememberApplicationVolumes(true);
        m_shortcuts.reset(KeyboardShortcutManager::instance());
        m_audio.reset(AudioBridge::instance());
        QCOMPARE(m_shortcuts->appVolumeHotkeysJson(), QJsonArray{bindings.last()});
        QCOMPARE(JsonStore::load(dir + "appvolumehotkeys.json").array(), bindings);
        QCOMPARE(m_audio->rememberedApplicationVolume(key, "Discord"), 50);
        QVERIFY(m_audio->isApplicationMutedInBackground(key, "Discord"));
        AudioManager::instance()->applicationsChanged({newApp, oldApp});
        const QPersistentModelIndex row(groupIndex(m_audio->groupedApplications(), key));
        QCOMPARE(row.data(GroupedApplicationModel::DisplayNameRole).toString(), QString("Chat"));
        QCOMPARE(row.data(GroupedApplicationModel::ExecutablePathRole).toString(), newPath);
        QCOMPARE(row.data(GroupedApplicationModel::IconPathRole).toString(), newApp.iconPath);
        QCOMPARE(m_shortcuts->appVolumeHotkeyPath(oldPath, m_audio->executablePaths()), newPath);

        // Equal names are sorted by stream index before grouping. Exercise both
        // traversal orders, including when only the older session has an icon.
        newApp.iconPath.clear();
        AudioManager::instance()->applicationsChanged({oldApp, newApp});
        QCOMPARE(row.data(GroupedApplicationModel::ExecutablePathRole).toString(), newPath);
        QCOMPARE(row.data(GroupedApplicationModel::IconPathRole).toString(), oldApp.iconPath);
        qSwap(oldApp.streamIndex, newApp.streamIndex);
        AudioManager::instance()->applicationsChanged({newApp, oldApp});
        QCOMPARE(row.data(GroupedApplicationModel::ExecutablePathRole).toString(), newPath);
        QCOMPARE(row.data(GroupedApplicationModel::IconPathRole).toString(), oldApp.iconPath);
        newApp.iconPath = "new-icon";
        AudioManager::instance()->applicationsChanged({oldApp, newApp});
        QCOMPARE(row.data(GroupedApplicationModel::ExecutablePathRole).toString(), newPath);
        QCOMPARE(row.data(GroupedApplicationModel::IconPathRole).toString(), newApp.iconPath);

        AudioManager::instance()->applicationsChanged({oldApp});
        QCOMPARE(row.data(GroupedApplicationModel::ExecutablePathRole).toString(), oldPath);
        QVERIFY(m_shortcuts->removeAppVolumeHotkey(newPath));
        QVERIFY(JsonStore::load(dir + "appvolumehotkeys.json").array().isEmpty());
    }
    void legacyExecutableRenamesApplyUntilInstallationOverrides()
    {
        const QString path = m_shortcutDataDirectory + "/executablenames.json";
        const QJsonObject legacy{{"originalName", "Chrome"}, {"customName", "Browser"}};
        QVERIFY(JsonStore::save(path, QJsonDocument(QJsonObject{{"executableRenames", QJsonArray{legacy}}})));
        m_shortcuts.reset(KeyboardShortcutManager::instance());
        m_audio.reset(AudioBridge::instance());
        const auto chrome = testSession("chrome", "Google Chrome", chromePath);
        const auto chromium = testSession("chromium", "Chromium", chromiumPath);
        AudioManager::instance()->applicationsChanged({chrome, chromium});
        auto* groups = m_audio->groupedApplications();
        const auto displayName = [&](const AudioApplication& app) {
            return groupIndex(groups, app.executableId).data(GroupedApplicationModel::DisplayNameRole).toString();
        };
        // The ambiguous legacy rule applies to both installations; neither is chosen arbitrarily.
        QCOMPARE(m_audio->getCustomExecutableName(chrome.executableId, "Chrome"), QString("Browser"));
        QCOMPARE(m_audio->getCustomExecutableName(chromium.executableId, "Chrome"), QString("Browser"));
        QCOMPARE(displayName(chrome), QString("Browser"));
        QCOMPARE(displayName(chromium), QString("Browser"));
        QVERIFY(!m_audio->setCustomExecutableName("Chrome", "Chrome", "Basename")); // Only identities are written.

        QVERIFY(m_audio->setCustomExecutableName(chromium.executableId, "Chrome", "Open browser"));
        QCOMPARE(displayName(chromium), QString("Open browser"));
        QCOMPARE(displayName(chrome), QString("Browser"));
        // Resetting under a legacy rule stores an installation-specific override.
        QVERIFY(m_audio->setCustomExecutableName(chrome.executableId, "Chrome", ""));
        QCOMPARE(m_audio->getCustomExecutableName(chrome.executableId, "Chrome"), QString("Chrome"));
        QCOMPARE(displayName(chrome), QString("Google Chrome"));
        QCOMPARE(displayName(chromium), QString("Open browser"));
        // A third installation without its own rule still follows the legacy rule.
        QCOMPARE(m_audio->getCustomExecutableName(ApplicationIdentity::normalizePath(slimjetPath), "Chrome"),
                 QString("Browser"));

        const QJsonArray entries = JsonStore::load(path, "executableRenames").object().value("executableRenames").toArray();
        QCOMPARE(entries.size(), 3);
        QVERIFY(entries.contains(legacy)); // The legacy rule is retained unchanged.
        QVERIFY(entries.contains(QJsonObject{{"originalName", chrome.executableId}, {"customName", ""}}));
        QVERIFY(entries.contains(QJsonObject{{"originalName", chromium.executableId}, {"customName", "Open browser"}}));

        m_audio.reset();
        m_audio.reset(AudioBridge::instance());
        QCOMPARE(m_audio->getCustomExecutableName(chrome.executableId, "Chrome"), QString("Chrome"));
        QCOMPARE(m_audio->getCustomExecutableName(chromium.executableId, "Chrome"), QString("Open browser"));
    }
    void legacyRememberedVolumesAndBackgroundMuteKeepWorking()
    {
        const QString volumes = m_shortcutDataDirectory + "/applicationvolumes.json";
        const QString backgroundMute = m_shortcutDataDirectory + "/backgroundmute.json";
        QVERIFY(JsonStore::save(volumes, QJsonDocument(QJsonObject{{"applicationVolumes", QJsonArray{
            QJsonObject{{"executableName", "chrome"}, {"volume", 35}}}}})));
        QVERIFY(JsonStore::save(backgroundMute, QJsonDocument(QJsonObject{{"backgroundMutedApps", QJsonArray{"Chrome"}}})));
        UserSettings::instance()->setRememberApplicationVolumes(true);
        m_shortcuts.reset(KeyboardShortcutManager::instance());
        m_audio.reset(AudioBridge::instance());
        const auto chrome = testSession("chrome", "Google Chrome", chromePath, 35);
        const auto chromium = testSession("chromium", "Chromium", chromiumPath, 35);
        const auto systemSounds = testSystemSounds();
        AudioManager::instance()->applicationsChanged({chrome, chromium, systemSounds});

        // Legacy volume applies to both installations until one stores its own value.
        QCOMPARE(m_audio->rememberedApplicationVolume(chrome.executableId, "Chrome"), 35);
        QCOMPARE(m_audio->rememberedApplicationVolume(chromium.executableId, "Chrome"), 35);
        AudioManager::instance()->applicationVolumeChanged(chromium.id, 60, false);
        AudioManager::instance()->applicationVolumeChanged(systemSounds.id, 10, false);
        QCOMPARE(m_audio->rememberedApplicationVolume(chromium.executableId, "Chrome"), 60);
        QCOMPARE(m_audio->rememberedApplicationVolume(chrome.executableId, "Chrome"), 35);
        QCOMPARE(m_audio->rememberedApplicationVolume(systemSounds.executableId, "System sounds"), -1);
        QTRY_COMPARE(JsonStore::load(volumes, "applicationVolumes").object()
                         .value("applicationVolumes").toArray().size(), 2);
        const QJsonArray savedVolumes = JsonStore::load(volumes, "applicationVolumes").object()
                                            .value("applicationVolumes").toArray();
        QVERIFY(savedVolumes.contains(QJsonObject{{"executableName", "chrome"}, {"volume", 35}}));
        QVERIFY(savedVolumes.contains(QJsonObject{{"executableName", chromium.executableId}, {"volume", 60}}));

        // Background mute: legacy rule for both, path-specific exception for one.
        QVERIFY(m_audio->isApplicationMutedInBackground(chrome.executableId, "Chrome"));
        QVERIFY(m_audio->isApplicationMutedInBackground(chromium.executableId, "Chrome"));
        QVERIFY(m_audio->setApplicationMutedInBackground(chromium.executableId, "Chrome", false));
        QVERIFY(!m_audio->isApplicationMutedInBackground(chromium.executableId, "Chrome"));
        QVERIFY(m_audio->isApplicationMutedInBackground(chrome.executableId, "Chrome"));
        QVERIFY(!m_audio->setApplicationMutedInBackground("", "Chrome", true));
        // Focus is tracked by path, so path-less sessions and system sounds cannot be
        // muted in the background; a legacy rule does not reach them either.
        const QString pathless = ApplicationIdentity::forSession({}, "Chrome");
        QVERIFY(m_audio->canMuteInBackground(chrome.executableId));
        QVERIFY(!m_audio->canMuteInBackground(pathless));
        QVERIFY(!m_audio->canMuteInBackground(ApplicationIdentity::systemSounds()));
        QVERIFY(!m_audio->setApplicationMutedInBackground(pathless, "Chrome", true));
        QVERIFY(!m_audio->setApplicationMutedInBackground(ApplicationIdentity::systemSounds(), "System sounds", true));
        QVERIFY(!m_audio->isApplicationMutedInBackground(pathless, "Chrome"));
        const auto slimjetId = ApplicationIdentity::normalizePath(slimjetPath);
        QVERIFY(m_audio->isApplicationMutedInBackground(slimjetId, "Chrome"));
        QJsonArray mutedApps = JsonStore::load(backgroundMute, "backgroundMutedApps").object()
                                   .value("backgroundMutedApps").toArray();
        QCOMPARE(mutedApps.size(), 2);
        QVERIFY(mutedApps.contains("chrome"));
        QVERIFY(mutedApps.contains("!" + chromium.executableId));
        // Re-enabling removes the exception; the legacy rule still provides the state.
        QVERIFY(m_audio->setApplicationMutedInBackground(chromium.executableId, "Chrome", true));
        QCOMPARE(JsonStore::load(backgroundMute, "backgroundMutedApps").object()
                     .value("backgroundMutedApps").toArray(), QJsonArray{"chrome"});
        QVERIFY(m_audio->setApplicationMutedInBackground(chromium.executableId, "Chrome", false));
        // A path rule for an unrelated installation does not leak to same-basename installations.
        QVERIFY(m_audio->setApplicationMutedInBackground("c:/tools/player.exe", "Player", true));
        QVERIFY(!m_audio->isApplicationMutedInBackground("c:/other/player.exe", "Player"));

        m_audio.reset();
        m_audio.reset(AudioBridge::instance());
        QVERIFY(m_audio->isApplicationMutedInBackground(chrome.executableId, "Chrome"));
        QVERIFY(!m_audio->isApplicationMutedInBackground(chromium.executableId, "Chrome"));
        QVERIFY(m_audio->isApplicationMutedInBackground(ApplicationIdentity::normalizePath("C:\\Tools\\Player.exe"),
                                                        "Player"));
        QCOMPARE(m_audio->rememberedApplicationVolume(chromium.executableId, "Chrome"), 60);
        UserSettings::instance()->setRememberApplicationVolumes(false);
    }
    void backgroundMuteRestoresSessionsThatStopMatching()
    {
        QVERIFY(QDir().mkpath(m_shortcutDataDirectory));
        // Core Audio instance IDs embed the process image path, including the user name.
        const auto chrome = testSession(
            "{0.0.0.00000000}.{11111111-2222-3333-4444-555555555555}|\\Device\\HarddiskVolume3\\Users\\Tester"
            "\\AppData\\Local\\Chrome\\chrome.exe%b{66666666-7777-8888-9999-000000000000}",
            "Google Chrome", chromePath, 50);
        QVERIFY(JsonStore::save(m_shortcutDataDirectory + "/backgroundmute.json",
                                QJsonDocument(QJsonObject{{"backgroundMutedApps", QJsonArray{chrome.executableId}}})));
        m_shortcuts.reset(KeyboardShortcutManager::instance());
        m_audio.reset(AudioBridge::instance());
        auto* logger = LogManager::instance();
        bool loggedSessionId = false;
        const auto count = [&](const QString& message) {
            int matches = 0;
            for (const auto& entry : logger->snapshot()) {
                const QString text = entry.toMap().value("message").toString();
                loggedSessionId |= text.contains(chrome.id); // IDs can contain paths and user names.
                if (text.contains(message))
                    ++matches;
            }
            return matches;
        };
        const QString applied = "Background mute applied to a session";
        const QString restored = "Background mute restored a session";
        const QString failed = "Background mute request failed for a session; retrying";
        const QString retried = "Background mute retrying a failed request";
        auto* manager = AudioManager::instance();
        // Request IDs start at 1 for each bridge. The worker answers every request in order.
        const auto finish = [&](quint64 requestId, bool succeeded, bool owned) {
            manager->applicationBackgroundMuteFinished(chrome.id, requestId, succeeded, owned);
        };
        logger->clearLogs();
        // The test process is not this browser, so the session is muted in the background.
        manager->applicationsChanged({chrome}); // Request 1: mute.
        finish(1, true, true);
        QCOMPARE(count(applied), 1);
        manager->applicationMuteChanged(chrome.id, true);
        // The surviving session loses its path and falls back to a path-less identity,
        // which background mute cannot track. The owned mute change is restored.
        auto muted = chrome;
        muted.isMuted = true;
        auto pathless = muted;
        pathless.executablePath.clear();
        pathless.executableId = ApplicationIdentity::forSession({}, pathless.name);
        manager->applicationsChanged({pathless}); // Request 2: unmute.
        manager->applicationsChanged({pathless}); // Already requested.
        // The path recovers in a snapshot queued before the unmute was processed, so it
        // still reports the session as muted. The pending unmute decides: mute again.
        manager->applicationsChanged({muted}); // Request 3: mute.
        manager->applicationMuteChanged(chrome.id, true); // An older callback changes nothing.
        finish(2, true, false);
        QCOMPARE(count(restored), 1);
        QCOMPARE(count(applied), 1);
        // A failed write is reported and retried instead of being treated as applied.
        finish(3, false, false);
        QCOMPARE(count(failed), 1);
        QTRY_COMPARE(count(retried), 1); // Request 4: mute.
        finish(4, true, true);
        QCOMPARE(count(applied), 2);
        // The session is unmuted manually while it stays in the background. The callback
        // only updates the mixer; the next snapshot applies the rule again.
        manager->applicationMuteChanged(chrome.id, false);
        manager->applicationsChanged({chrome}); // Request 5: mute.
        finish(5, false, true); // Failing proves request 5 is the newest one.
        QCOMPARE(count(failed), 2);
        QTRY_COMPARE(count(retried), 2); // Request 6: mute, since the mixer still shows it unmuted.
        finish(6, true, true);
        QCOMPARE(count(applied), 2); // Ownership did not change.
        manager->applicationsChanged({muted}); // Muted and owned: nothing to request.
        // Removing the rule restores the session. A failed restore keeps ownership and is
        // retried; the failure only counts when it answers the newest request.
        QVERIFY(m_audio->setApplicationMutedInBackground(chrome.executableId, "Chrome", false)); // Request 7.
        finish(7, false, true);
        QCOMPARE(count(failed), 3);
        QCOMPARE(count(restored), 1);
        QTRY_COMPARE(count(retried), 3); // Request 8: unmute.
        finish(8, true, false);
        QCOMPARE(count(restored), 2);
        QCOMPARE(count(applied), 2);
        QVERIFY(!loggedSessionId);
    }
    void backgroundMuteRetriesStartOverForNewAttempts()
    {
        QVERIFY(QDir().mkpath(m_shortcutDataDirectory));
        const auto chrome = testSession("chrome", "Google Chrome", chromePath, 50);
        QVERIFY(JsonStore::save(m_shortcutDataDirectory + "/backgroundmute.json",
                                QJsonDocument(QJsonObject{{"backgroundMutedApps", QJsonArray{chrome.executableId}}})));
        m_shortcuts.reset(KeyboardShortcutManager::instance());
        m_audio.reset(AudioBridge::instance());
        auto* logger = LogManager::instance();
        const auto count = [&](const QString& message) {
            int matches = 0;
            for (const auto& entry : logger->snapshot())
                matches += entry.toMap().value("message").toString().contains(message) ? 1 : 0;
            return matches;
        };
        const QString firstAttempt = "Background mute request failed for a session; retrying (attempt 1 of 3)";
        const QString retried = "Background mute retrying a failed request";
        const QString exhausted = "Background mute request failed for a session; waiting";
        auto* manager = AudioManager::instance();
        // Request IDs start at 1 for each bridge.
        const auto finish = [&](quint64 requestId, bool succeeded, bool owned) {
            manager->applicationBackgroundMuteFinished(chrome.id, requestId, succeeded, owned);
        };
        const auto setRule = [&](bool muted) {
            return m_audio->setApplicationMutedInBackground(chrome.executableId, "Chrome", muted);
        };
        logger->clearLogs();
        manager->applicationsChanged({chrome}); // Request 1: mute.
        finish(1, false, false);
        // Before the first retry fires, turning the rule off and on again acts like focus
        // returning and leaving: a new attempt. The timer of the earlier failure must not
        // issue requests for it; only the new attempt's timer retries.
        QVERIFY(setRule(false)); // Nothing is owned, so nothing is restored.
        QVERIFY(setRule(true)); // Request 2: mute.
        finish(2, false, false);
        QCOMPARE(count(firstAttempt), 2);
        QTRY_COMPARE(count(retried), 1); // Request 3: mute.
        QTest::qWait(700);
        QCOMPARE(count(retried), 1); // The earlier timer did nothing.
        finish(3, false, false);
        QTRY_COMPARE(count(retried), 2); // Request 4.
        finish(4, false, false);
        QTRY_COMPARE(count(retried), 3); // Request 5.
        finish(5, false, false);
        QCOMPARE(count(exhausted), 1);
        QTest::qWait(700);
        QCOMPARE(count(retried), 3); // No timed retry after the budget is exhausted.
        // Another new attempt starts with a fresh retry budget.
        QVERIFY(setRule(false));
        QVERIFY(setRule(true)); // Request 6.
        finish(6, false, false);
        QCOMPARE(count(firstAttempt), 3);
        QTRY_COMPARE(count(retried), 4); // Request 7: mute.
        finish(7, true, true);
        QCOMPARE(count("Background mute applied to a session"), 1);
        QCOMPARE(count(exhausted), 1);
    }
    void legacyAppVolumeHotkeysYieldToInstallationHotkeys()
    {
        const auto chrome = testSession("chrome", "Google Chrome", chromePath, 50);
        const auto chromium = testSession("chromium", "Chromium", chromiumPath, 50);
        const auto slimjet = testSession("slimjet", "Slimjet", slimjetPath, 50);
        // Unbound keys keep these entries out of native hotkey registration.
        const auto hotkey = [](const QString& key, const QString& displayName) {
            QJsonObject entry{{"executableName", key}, {"volumeUpKey", 0}, {"volumeUpModifiers", 0},
                              {"volumeDownKey", 0}, {"volumeDownModifiers", 0}, {"volumeStepSize", 10}};
            if (!displayName.isEmpty())
                entry["displayName"] = displayName;
            return entry;
        };
        QVERIFY(QDir().mkpath(m_shortcutDataDirectory));
        // The Slimjet entry uses a native-format path; it must still override the legacy hotkey.
        const QJsonArray stored{hotkey("Chrome", {}), hotkey(chromium.executableId, "Chromium"),
                                hotkey(slimjetPath, "Slimjet")};
        QVERIFY(JsonStore::save(m_shortcutDataDirectory + "/appvolumehotkeys.json", QJsonDocument(stored)));
        m_shortcuts.reset(KeyboardShortcutManager::instance());
        m_audio.reset(AudioBridge::instance());
        AudioManager::instance()->applicationsChanged({chrome, chromium, slimjet});
        auto* groups = m_audio->groupedApplications();
        const auto volume = [&](const AudioApplication& app) {
            return groupIndex(groups, app.executableId).data(GroupedApplicationModel::AverageVolumeRole).toInt();
        };
        // The QML list mirrors the persisted entries, including the optional display name.
        QCOMPARE(m_shortcuts->appVolumeHotkeysJson(), stored);
        // Saved keys in either separator format are shown as paths; legacy keys are not.
        QCOMPARE(m_shortcuts->appVolumeHotkeyPath(slimjetPath), slimjetPath);
        QCOMPARE(m_shortcuts->appVolumeHotkeyPath(chromium.executableId), chromium.executableId);
        QCOMPARE(m_shortcuts->appVolumeHotkeyPath("Chrome"), QString());
        QCOMPARE(m_shortcuts->appVolumeHotkeyPath("session:a\\b"), QString());
        QVERIFY(m_shortcuts->hasAppVolumeHotkey(chromium.executableId));
        QVERIFY(m_shortcuts->hasAppVolumeHotkey(slimjet.executableId));
        QVERIFY(!m_shortcuts->hasAppVolumeHotkey(chrome.executableId));

        // The legacy hotkey controls only installations without their own hotkey.
        emit m_shortcuts->appVolumeHotkeyPressed("Chrome", true, 10);
        QCOMPARE(volume(chrome), 60);
        QCOMPARE(volume(slimjet), 50);
        QCOMPARE(volume(chromium), 50);
        // Installation hotkeys control exactly that installation, in either path format.
        emit m_shortcuts->appVolumeHotkeyPressed(chromium.executableId, false, 10);
        emit m_shortcuts->appVolumeHotkeyPressed(slimjetPath, true, 10);
        QCOMPARE(volume(chromium), 40);
        QCOMPARE(volume(slimjet), 60);
        QCOMPARE(volume(chrome), 60);
    }
#endif
#ifdef QONTROLPANEL_LANGUAGE_TESTS
    void shortcutErrorsFollowLanguageChanges_data()
    {
        QTest::addColumn<bool>("registrationError");
        QTest::newRow("registration") << true;
        QTest::newRow("save") << false;
    }

    void shortcutErrorsFollowLanguageChanges()
    {
        QFETCH(bool, registrationError);
        std::promise<bool> registered;
        std::promise<void> release;
        auto released = release.get_future();
        std::thread blocker;
        const auto unblock = qScopeGuard([&] {
            if (blocker.joinable()) {
                release.set_value();
                blocker.join();
            }
        });
        if (registrationError) {
            // Reserve the startup shortcut on another thread to reproduce error 1409.
            blocker = std::thread([&] {
                constexpr int id = 0x3ffe;
                const bool held = RegisterHotKey(nullptr, id, MOD_CONTROL | MOD_ALT | MOD_SHIFT, VK_F17) != 0;
                registered.set_value(held);
                released.wait();
                if (held)
                    UnregisterHotKey(nullptr, id);
            });
            QVERIFY(registered.get_future().get());
        }
        m_shortcuts.reset(KeyboardShortcutManager::instance());
        if (!registrationError) {
            const QString path = m_shortcutDataDirectory + "/appvolumehotkeys.json";
            QVERIFY(QDir().mkpath(path));
            constexpr int modifiers = Qt::ControlModifier | Qt::AltModifier | Qt::ShiftModifier;
            QVERIFY(!m_shortcuts->addAppVolumeHotkey("player.exe", Qt::Key_F20, modifiers,
                                                    Qt::Key_F21, modifiers));
        }
        const char* source = registrationError
            ? "Windows could not register a shortcut (error %1). The previous binding was retained when possible."
            : "Could not save application shortcuts. Check access to your user profile and available disk space.";
        const auto formatted = [&](QString text) {
            return registrationError ? text.arg(ERROR_HOTKEY_ALREADY_REGISTERED) : text;
        };
        const QString english = formatted(QString::fromUtf8(source));
        QCOMPARE(m_shortcuts->lastError(), english);
        QSignalSpy changed(m_shortcuts.get(), &KeyboardShortcutManager::lastErrorChanged);
        QSignalSpy registrationFailed(m_shortcuts.get(), &KeyboardShortcutManager::registrationFailed);
        QSignalSpy saveFailed(m_shortcuts.get(), &KeyboardShortcutManager::saveFailed);
        QTranslator translator;
        QVERIFY(translator.load(QCoreApplication::applicationDirPath() + "/i18n/QontrolPanel_de.qm"));
        const auto removeTranslator = qScopeGuard([&] { QCoreApplication::removeTranslator(&translator); });
        QVERIFY(QCoreApplication::installTranslator(&translator));
        const QString german = formatted(translator.translate("KeyboardShortcutManager", source));
        QVERIFY(!german.isEmpty() && german != english);
        QCOMPARE(m_shortcuts->lastError(), german);
        QCOMPARE(changed.size(), 1);
        QVERIFY(QCoreApplication::removeTranslator(&translator));
        QCOMPARE(m_shortcuts->lastError(), english);
        QCOMPARE(changed.size(), 2);
        // Retranslation must not retry registration or persistence.
        QCOMPARE(registrationFailed.size(), 0);
        QCOMPARE(saveFailed.size(), 0);
        QVERIFY(!shortcutIsAvailable(VK_F18));
        QVERIFY(!shortcutIsAvailable(VK_F19));
    }

    void languageChangesRequireSavedSettings()
    {
        auto* settings = UserSettings::instance();
        const int originalLanguage = settings->languageIndex();
        const auto restoreLanguage = qScopeGuard([&] { settings->setLanguageIndex(originalLanguage); });
        std::unique_ptr<Updater> updater(Updater::instance());
        std::unique_ptr<LanguageBridge> language(LanguageBridge::instance());
        int german = -1;
        int english = -1;
        for (int i = 1; i <= language->getLanguageNativeNames().size(); ++i) {
            if (language->getLanguageCodeFromIndex(i) == "de") german = i;
            if (language->getLanguageCodeFromIndex(i) == "en") english = i;
        }
        QVERIFY(german > 0 && english > 0);
        settings->setLanguageIndex(german);
        language->reloadApplicationLanguage(); // The startup path also uses the accepted setting.
        QCOMPARE(QCoreApplication::translate("LanguagePane", "Language"), QString("Sprache"));
        QSignalSpy changed(language.get(), &LanguageBridge::languageChanged);
        QSignalSpy settingChanged(settings, &UserSettings::languageIndexChanged);
        QSignalSpy failed(settings, &UserSettings::saveFailed);
        QFile preferences(m_preferencesPath);
        QVERIFY(preferences.open(QIODevice::ReadOnly));
        const auto saved = preferences.readAll();
        preferences.close();
        {
            const HANDLE lock = CreateFileW(reinterpret_cast<LPCWSTR>(m_preferencesPath.utf16()), GENERIC_READ,
                                            FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            QVERIFY(lock != INVALID_HANDLE_VALUE);
            const auto unlock = qScopeGuard([&] { CloseHandle(lock); });
            settings->setLanguageIndex(english);
            QCOMPARE(settings->languageIndex(), german);
            QCOMPARE(settingChanged.size(), 0);
            QCOMPARE(changed.size(), 0);
            QCOMPARE(failed.size(), 1);
            QCOMPARE(QCoreApplication::translate("LanguagePane", "Language"), QString("Sprache"));
            QVERIFY(preferences.open(QIODevice::ReadOnly));
            QCOMPARE(preferences.readAll(), saved);
            preferences.close();

            // A completed download must reload the persisted language, even after a rejected edit.
            updater->translationDownloadFinished(true, QString{});
            QCOMPARE(changed.size(), 1);
            QCOMPARE(QCoreApplication::translate("LanguagePane", "Language"), QString("Sprache"));
        }
        settings->setLanguageIndex(english);
        QCOMPARE(settings->languageIndex(), english);
        QCOMPARE(settingChanged.size(), 1);
        QCOMPARE(changed.size(), 2);
        QCOMPARE(QCoreApplication::translate("LanguagePane", "Language"), QString("Language"));
        QVERIFY(settings->lastError().isEmpty());
        QSettings persisted(QSettings::IniFormat, QSettings::UserScope, "ChrisLauinger77", "QontrolPanel");
        QCOMPARE(persisted.value("languageIndex").toInt(), english);
    }
#endif
    void globalShortcutChangesRequireSavedSettings()
    {
        auto* settings = UserSettings::instance();
        settings->setGlobalShortcutsEnabled(true);
        constexpr int modifiers = Qt::ControlModifier | Qt::AltModifier | Qt::ShiftModifier;
        m_shortcuts.reset(KeyboardShortcutManager::instance());
        QVERIFY2(m_shortcuts->lastError().isEmpty(), qPrintable(m_shortcuts->lastError()));
        QVERIFY(!shortcutIsAvailable(VK_F17));
        QVERIFY(shortcutIsAvailable(VK_F22));
        QVERIFY(m_shortcuts->addAppVolumeHotkey("player.exe", Qt::Key_F20, modifiers, Qt::Key_F21, modifiers));
        QVERIFY(!shortcutIsAvailable(VK_F20));
        QFile preferences(m_preferencesPath);
        QVERIFY(preferences.open(QIODevice::ReadOnly));
        const auto saved = preferences.readAll();
        preferences.close();
        QSignalSpy changed(settings, &UserSettings::globalShortcutsEnabledChanged);
        QSignalSpy failed(settings, &UserSettings::saveFailed);
        {
            const HANDLE lock = CreateFileW(reinterpret_cast<LPCWSTR>(m_preferencesPath.utf16()), GENERIC_READ,
                                            FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            QVERIFY(lock != INVALID_HANDLE_VALUE);
            const auto unlock = qScopeGuard([&] { CloseHandle(lock); });
            settings->setGlobalShortcutsEnabled(false);
            QCoreApplication::processEvents();
            QVERIFY(settings->globalShortcutsEnabled());
            QCOMPARE(changed.size(), 0);
            QCOMPARE(failed.size(), 1);
            QVERIFY(!shortcutIsAvailable(VK_F20));
            QVERIFY(!shortcutIsAvailable(VK_F21));
            QVERIFY(preferences.open(QIODevice::ReadOnly));
            QCOMPARE(preferences.readAll(), saved);
            preferences.close();
        }
        settings->setGlobalShortcutsEnabled(false);
        QVERIFY(!settings->globalShortcutsEnabled());
        QCOMPARE(changed.size(), 1);
        QVERIFY(shortcutIsAvailable(VK_F20));
        QVERIFY(shortcutIsAvailable(VK_F21));
        settings->setGlobalShortcutsEnabled(true);
        QTRY_VERIFY(!shortcutIsAvailable(VK_F20));
        QVERIFY(!shortcutIsAvailable(VK_F21));
        QCOMPARE(changed.size(), 2);

        // Accepted key/modifier edits also apply without a settings pane calling the manager.
        const int oldKey = settings->panelShortcutKey();
        const int oldModifiers = settings->panelShortcutModifiers();
        settings->setPanelShortcutModifiers(modifiers);
        settings->setPanelShortcutKey(Qt::Key_F22);
        QTRY_VERIFY(!shortcutIsAvailable(VK_F22));
        settings->setPanelShortcutKey(oldKey);
        settings->setPanelShortcutModifiers(oldModifiers);
        QTRY_VERIFY(shortcutIsAvailable(VK_F22));
        QVERIFY(!shortcutIsAvailable(VK_F17));
        QCOMPARE(settings->panelShortcutKey(), oldKey);
        QCOMPARE(settings->panelShortcutModifiers(), oldModifiers);
    }
    void shortcutSaveFailure_data()
    {
        QTest::addColumn<QString>("operation");
        QTest::newRow("add") << QString("add");
        QTest::newRow("replace") << QString("replace");
        QTest::newRow("remove") << QString("remove");
    }
    void shortcutSaveFailure()
    {
        QFETCH(QString, operation);
        constexpr int modifiers = Qt::ControlModifier | Qt::AltModifier | Qt::ShiftModifier;
        QVERIFY(shortcutIsAvailable(VK_F20));
        QVERIFY(shortcutIsAvailable(VK_F21));
        QVERIFY(shortcutIsAvailable(VK_F22));
        QVERIFY(shortcutIsAvailable(VK_F23));
        m_shortcuts.reset(KeyboardShortcutManager::instance());
        QVERIFY(m_shortcuts->addAppVolumeHotkey("player.exe", Qt::Key_F20, modifiers, Qt::Key_F21, modifiers, 2));
        const auto previous = m_shortcuts->appVolumeHotkeysJson();
        const QString path = m_shortcutDataDirectory + "/appvolumehotkeys.json";
        const auto saved = JsonStore::load(path);
        QCOMPARE(saved, QJsonDocument(previous));
        const bool enabled = UserSettings::instance()->globalShortcutsEnabled();
        QCOMPARE(shortcutIsAvailable(VK_F20), !enabled);
        QCOMPARE(shortcutIsAvailable(VK_F21), !enabled);

        QSignalSpy changed(m_shortcuts.get(), &KeyboardShortcutManager::appVolumeHotkeysChanged);
        QSignalSpy failed(m_shortcuts.get(), &KeyboardShortcutManager::saveFailed);
        QSignalSpy errorChanged(m_shortcuts.get(), &KeyboardShortcutManager::lastErrorChanged);
        auto edit = [&] {
            if (operation == "remove")
                return m_shortcuts->removeAppVolumeHotkey("player.exe");
            return m_shortcuts->addAppVolumeHotkey(operation == "replace" ? "player.exe" : "other.exe",
                                                  Qt::Key_F22, modifiers, Qt::Key_F23, modifiers, 5);
        };
        {
            // Permit reads, but block the atomic replacement of the existing JSON file.
            const HANDLE lock = CreateFileW(reinterpret_cast<LPCWSTR>(path.utf16()), GENERIC_READ,
                                            FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            QVERIFY(lock != INVALID_HANDLE_VALUE);
            const auto unlock = qScopeGuard([&] { CloseHandle(lock); });
            QVERIFY(!edit());
            QCOMPARE(m_shortcuts->appVolumeHotkeysJson(), previous);
            QCOMPARE(JsonStore::load(path), saved);
            QCOMPARE(changed.size(), 0);
            QCOMPARE(failed.size(), 1);
            QVERIFY(!m_shortcuts->lastError().isEmpty());
            QCOMPARE(failed.first().first().toString(), m_shortcuts->lastError());
            QCOMPARE(errorChanged.size(), 1);
            QCOMPARE(shortcutIsAvailable(VK_F20), !enabled);
            QCOMPARE(shortcutIsAvailable(VK_F21), !enabled);
            QVERIFY(shortcutIsAvailable(VK_F22));
            QVERIFY(shortcutIsAvailable(VK_F23));
        }
        QVERIFY(edit());
        QCOMPARE(changed.size(), 1);
        QCOMPARE(failed.size(), 1);
        QVERIFY(m_shortcuts->lastError().isEmpty());
        QCOMPARE(errorChanged.size(), 2);
        const auto expected = m_shortcuts->appVolumeHotkeysJson();
        QCOMPARE(expected.size(), operation == "add" ? 2 : operation == "replace" ? 1 : 0);
        QCOMPARE(JsonStore::load(path), QJsonDocument(expected));
        QCOMPARE(shortcutIsAvailable(VK_F20), !(enabled && operation == "add"));
        QCOMPARE(shortcutIsAvailable(VK_F21), !(enabled && operation == "add"));
        QCOMPARE(shortcutIsAvailable(VK_F22), !(enabled && operation != "remove"));
        QCOMPARE(shortcutIsAvailable(VK_F23), !(enabled && operation != "remove"));
        m_shortcuts.reset();
        m_shortcuts.reset(KeyboardShortcutManager::instance());
        QCOMPARE(m_shortcuts->appVolumeHotkeysJson(), expected);
    }
    void firstShortcutSaveFailure()
    {
        m_shortcuts.reset(KeyboardShortcutManager::instance());
        const QString path = m_shortcutDataDirectory + "/appvolumehotkeys.json";
        QVERIFY(QDir().mkpath(path)); // A directory at the file path prevents initial creation.
        QSignalSpy changed(m_shortcuts.get(), &KeyboardShortcutManager::appVolumeHotkeysChanged);
        QSignalSpy failed(m_shortcuts.get(), &KeyboardShortcutManager::saveFailed);
        constexpr int modifiers = Qt::ControlModifier | Qt::AltModifier | Qt::ShiftModifier;
        QVERIFY(!m_shortcuts->addAppVolumeHotkey("player.exe", Qt::Key_F20, modifiers, Qt::Key_F21, modifiers));
        QVERIFY(m_shortcuts->appVolumeHotkeysJson().isEmpty());
        QCOMPARE(changed.size(), 0);
        QCOMPARE(failed.size(), 1);
        QVERIFY(shortcutIsAvailable(VK_F20));
        QVERIFY(shortcutIsAvailable(VK_F21));
        QVERIFY(QDir().rmdir(path));
        QVERIFY(m_shortcuts->addAppVolumeHotkey("player.exe", Qt::Key_F20, modifiers, Qt::Key_F21, modifiers));
        QCOMPARE(changed.size(), 1);
        QVERIFY(m_shortcuts->lastError().isEmpty());
    }
#endif
    void survivingStreamsKeepTheirRuleIndex()
    {
        SessionIndices indices;
        indices.update({{"player", "one"}, {"player", "two"}});
        QCOMPARE(indices.index("player", "one"), 0);
        QCOMPARE(indices.index("player", "two"), 1);
        indices.update({{"player", "two"}, {"player", "one"}});
        QCOMPARE(indices.index("player", "two"), 1);
        indices.update({{"player", "two"}});
        QCOMPARE(indices.index("player", "two"), 1);
        QCOMPARE(indices.index("player", "one"), -1);
        indices.update({{"player", "three"}, {"player", "two"}});
        QCOMPARE(indices.index("player", "three"), 0);
        QCOMPARE(indices.index("player", "two"), 1);
        indices.update({});
        QCOMPARE(indices.index("player", "two"), -1);
    }
    void applicationIdentityNormalizesPaths_data()
    {
        QTest::addColumn<QString>("path");
        QTest::addColumn<QString>("expected");
        const QString expected = "c:/program files/google/chrome/application/chrome.exe";
        QTest::newRow("native") << chromePath << expected;
        QTest::newRow("case") << QString("c:\\PROGRAM FILES\\google\\CHROME\\Application\\Chrome.EXE") << expected;
        QTest::newRow("forward-separators") << QString("C:/Program Files/Google/Chrome/Application/chrome.exe") << expected;
        QTest::newRow("mixed-repeated-separators")
            << QString("C:\\\\Program Files//Google\\/Chrome\\Application\\chrome.exe") << expected;
        QTest::newRow("extended-length") << QString("\\\\?\\") + chromePath << expected;
        QTest::newRow("nt-prefix") << QString("\\??\\") + chromePath << expected;
        QTest::newRow("whitespace") << QString("  ") + chromePath + "  " << expected;
        QTest::newRow("unc") << QString("\\\\Server\\Apps\\chrome.exe") << QString("//server/apps/chrome.exe");
        QTest::newRow("extended-unc") << QString("\\\\?\\UNC\\Server\\Apps\\chrome.exe")
                                     << QString("//server/apps/chrome.exe");

        const QString discord = "c:/users/u/appdata/local/discord/app-*/discord.exe";
        QTest::newRow("squirrel") << QString(R"(C:\Users\u\AppData\Local\Discord\app-1.0.9180\Discord.exe)") << discord;
        QTest::newRow("squirrel-updated") << QString("C:/Users/u/AppData/Local/Discord/APP-1.0.9181/Discord.exe") << discord;
        QTest::newRow("squirrel-prerelease")
            << QString(R"(\\?\C:\Users\u\AppData\Local\Discord\app-1.0.0-beta1\Discord.exe)") << discord;
        QTest::newRow("squirrel-extended-unc")
            << QString(R"(\\?\UNC\Server\Apps\Slack\app-4.41.105\bin\Slack.exe)") << QString("//server/apps/slack/app-*/bin/slack.exe");
        QTest::newRow("squirrel-two-components") << QString("C:/App-1.2/App.exe") << QString("c:/app-*/app.exe");

        const QString spotify = "c:/program files/windowsapps/spotifyab.spotifymusic_*_x64__zpdnekdrzrea0/spotify.exe";
        QTest::newRow("msix")
            << QString(R"(C:\Program Files\WindowsApps\SpotifyAB.SpotifyMusic_1.250.0.0_x64__zpdnekdrzrea0\Spotify.exe)")
            << spotify;
        QTest::newRow("msix-updated")
            << QString(R"(C:\Program Files\WindowsApps\SpotifyAB.SpotifyMusic_1.314.3042.0_x64__zpdnekdrzrea0\Spotify.exe)")
            << spotify;
        QTest::newRow("msix-teams")
            << QString(R"(C:\Program Files\WindowsApps\MSTeams_26260.1717.5229.7049_x64__8wekyb3d8bbwe\ms-teams.exe)")
            << QString("c:/program files/windowsapps/msteams_*_x64__8wekyb3d8bbwe/ms-teams.exe");
        QTest::newRow("msix-architecture")
            << QString("C:/Program Files/WindowsApps/SpotifyAB.SpotifyMusic_1.250.0.0_arm64__zpdnekdrzrea0/Spotify.exe")
            << QString("c:/program files/windowsapps/spotifyab.spotifymusic_*_arm64__zpdnekdrzrea0/spotify.exe");
        QTest::newRow("msix-publisher")
            << QString("C:/Program Files/WindowsApps/SpotifyAB.SpotifyMusic_1.250.0.0_x64__8wekyb3d8bbwe/Spotify.exe")
            << QString("c:/program files/windowsapps/spotifyab.spotifymusic_*_x64__8wekyb3d8bbwe/spotify.exe");
        QTest::newRow("msix-other-architecture")
            << QString("D:/WindowsApps/Player_1.2.3.4_riscv64__8wekyb3d8bbwe/player.exe")
            << QString("d:/windowsapps/player_*_riscv64__8wekyb3d8bbwe/player.exe");
        QTest::newRow("msix-other-drive")
            << QString("D:/WindowsApps/Player_1.2.3.4_neutral_en-US_8wekyb3d8bbwe/bin/player.exe")
            << QString("d:/windowsapps/player_*_neutral_en-us_8wekyb3d8bbwe/bin/player.exe");

        const auto unchanged = [](const char* label, const QString& path) {
            QTest::newRow(label) << path << path.toCaseFolded();
        };
        unchanged("browser-version", "C:/Chrome/Application/131.0.6778.86/chrome.dll");
        unchanged("no-version", "C:/app-beta/player.exe");
        unchanged("single-number", "C:/app-1/player.exe");
        unchanged("digits", "C:/2026/player.exe");
        unchanged("partial-version", "C:/app-1.2backup/player.exe");
        unchanged("outside-windowsapps", "C:/Apps/Player_1.2.3.4_x64__8wekyb3d8bbwe/player.exe");
        unchanged("nested-package", "C:/WindowsApps/Other/Player_1.2.3.4_x64__8wekyb3d8bbwe/player.exe");
        unchanged("short-msix-version", "C:/WindowsApps/Player_1.2.3_x64__8wekyb3d8bbwe/player.exe");
        QTest::newRow("empty") << QString() << QString();
    }
    void applicationIdentityNormalizesPaths()
    {
        QFETCH(QString, path);
        QFETCH(QString, expected);
        QCOMPARE(ApplicationIdentity::normalizePath(path), expected);
        if (!expected.isEmpty()) {
            QCOMPARE(ApplicationIdentity::forSession(path, "Google Chrome"), expected);
            QVERIFY(ApplicationIdentity::isPath(expected));
            QVERIFY(ApplicationIdentity::isIdentity(expected));
            QCOMPARE(ApplicationIdentity::storedKey(path), expected);
            QCOMPARE(ApplicationIdentity::storedKey(expected), expected);
        }
    }
    void concurrentApplicationVersionsCompareNumerically()
    {
        using namespace ApplicationIdentity;
        const QString release = "C:/Apps/app-1.10/player.exe";
        const QString key = normalizePath(release);
        QVERIFY(newerVersion(key, release, R"(\\?\C:\Apps\app-1.9\player.exe)"));
        QVERIFY(newerVersion(key, release, "C:/Apps/app-1.10-beta1/player.exe"));
        QVERIFY(!newerVersion(key, "C:/Apps/app-1.10-beta1/player.exe", release));
        const QString msix = "D:/WindowsApps/Player_2.0.0.10_x64__publisher/player.exe";
        QVERIFY(newerVersion(normalizePath(msix), msix, "D:/WindowsApps/Player_2.0.0.9_x64__publisher/player.exe"));
    }
    void applicationIdentityFallbacksAndClassification()
    {
        // Same basename, different installation directories: distinct identities.
        QVERIFY(ApplicationIdentity::forSession(chromePath, "Google Chrome")
                != ApplicationIdentity::forSession(chromiumPath, "Chromium"));
        // Without a path, the session display name is the stable fallback.
        QCOMPARE(ApplicationIdentity::forSession({}, "  Elevated Player "), QString("session:elevated player"));
        QCOMPARE(ApplicationIdentity::forSession({}, "Elevated Player"),
                 ApplicationIdentity::forSession(QString("   "), "ELEVATED PLAYER"));
        QCOMPARE(ApplicationIdentity::forSession({}, {}), QString());
        QCOMPARE(ApplicationIdentity::forSession({}, "AC/DC Player"), QString("session:ac/dc player"));
        QVERIFY(!ApplicationIdentity::isPath("session:ac/dc player"));
        QVERIFY(ApplicationIdentity::isIdentity("session:ac/dc player"));
        QCOMPARE(ApplicationIdentity::storedKey("Session:AC/DC Player"), QString("session:ac/dc player"));
        QCOMPARE(ApplicationIdentity::storedKey("session:A\\B"), ApplicationIdentity::forSession({}, "a\\b"));
        // System sounds keep a fixed identity independent of the UI language.
        QVERIFY(ApplicationIdentity::isIdentity(ApplicationIdentity::systemSounds()));
        QVERIFY(!ApplicationIdentity::isPath(ApplicationIdentity::systemSounds()));
        // Legacy rules match the basename, including one recovered from a full path.
        QCOMPARE(ApplicationIdentity::executableName(chromePath), QString("Chrome"));
        QCOMPARE(ApplicationIdentity::executableName("//server/apps/my.tool.exe"), QString("My"));
        QCOMPARE(ApplicationIdentity::executableName("C:\\Apps\\Player"), QString("Player"));
        QCOMPARE(ApplicationIdentity::executableName({}), QString());
        // Legacy basename keys are never identities.
        for (const QString& legacy : {"chrome", "Chrome", "System sounds", "my.app"}) {
            QVERIFY(!ApplicationIdentity::isIdentity(ApplicationIdentity::storedKey(legacy)));
            QCOMPARE(ApplicationIdentity::storedKey(legacy), ApplicationIdentity::legacyKey(legacy));
        }
    }
    void pathRulesTakePrecedenceOverLegacyRules()
    {
        const QString chrome = ApplicationIdentity::normalizePath(chromePath);
        const QString chromium = ApplicationIdentity::normalizePath(chromiumPath);
        QSet<QString> rules{"chrome"};
        const auto resolve = [&](const QString& identity, const QString& executableName) {
            return ApplicationIdentity::resolveRuleKey(identity, executableName,
                                                       [&](const QString& key) { return rules.contains(key); });
        };
        // An ambiguous legacy rule applies to every installation with that basename.
        QCOMPARE(resolve(chrome, "Chrome"), QString("chrome"));
        QCOMPARE(resolve(chromium, "Chrome"), QString("chrome"));
        QCOMPARE(resolve(chrome, "Firefox"), QString());
        // An exact rule wins for its installation only.
        rules.insert(chromium);
        QCOMPARE(resolve(chromium, "Chrome"), chromium);
        QCOMPARE(resolve(chrome, "Chrome"), QString("chrome"));
        // Identity-like names are not treated as legacy rules.
        rules.insert(ApplicationIdentity::systemSounds());
        QCOMPARE(resolve(QString(), ApplicationIdentity::systemSounds()), QString());
        QCOMPARE(resolve(ApplicationIdentity::systemSounds(), "System sounds"), ApplicationIdentity::systemSounds());
        rules.remove("chrome");
        QCOMPARE(resolve(chrome, "Chrome"), QString());
    }
    void backgroundMuteRequestsSurviveReorderedResults()
    {
        BackgroundMuteTracker tracker;
        const QString session = "session";
        // Focus is lost, regained and lost again before the worker answers. The newest
        // request decides; the result of the first mute cannot erase the pending unmute.
        const auto firstMute = tracker.want(session, true, false);
        QVERIFY(firstMute && firstMute->muted);
        QVERIFY(!tracker.want(session, true, false)); // Already requested.
        const auto unmute = tracker.want(session, false, false);
        QVERIFY(unmute && !unmute->muted);
        auto result = tracker.finish(session, firstMute->id, true, true);
        QVERIFY(!result.latest);
        QVERIFY(result.ownershipChanged);
        QVERIFY(!tracker.projected(session)); // The unmute is still pending.
        const auto secondMute = tracker.want(session, true, true); // A stale callback reports muted.
        QVERIFY(secondMute && secondMute->muted);
        result = tracker.finish(session, unmute->id, true, false);
        QVERIFY(!result.latest);
        QVERIFY(tracker.projected(session)); // The second mute is still pending.
        QVERIFY(!tracker.want(session, true, false));
        result = tracker.finish(session, secondMute->id, true, true);
        QVERIFY(result.latest);
        QVERIFY(result.owned);
        QVERIFY(tracker.projected(session));
        QVERIFY(!tracker.want(session, true, true));

        // The session is unmuted manually while it stays in the background. Callbacks
        // only change the reported state; the next check mutes it again and keeps ownership.
        const auto reapply = tracker.want(session, true, false);
        QVERIFY(reapply && reapply->muted);
        result = tracker.finish(session, reapply->id, true, true);
        QVERIFY(result.latest);
        QVERIFY(!result.ownershipChanged);
        QVERIFY(!tracker.want(session, true, true));

        // A failed restore keeps ownership and is requested again, never suppressed.
        const auto restore = tracker.want(session, false, true);
        QVERIFY(restore);
        result = tracker.finish(session, restore->id, false, true);
        QVERIFY(result.latest);
        QVERIFY(!result.ownershipChanged);
        QCOMPARE(result.failures, 1);
        const auto retry = tracker.want(session, false, true);
        QVERIFY(retry && retry->id > restore->id);
        result = tracker.finish(session, retry->id, false, true);
        QCOMPARE(result.failures, 2);
        const auto lastRetry = tracker.want(session, false, true);
        QVERIFY(lastRetry);
        result = tracker.finish(session, lastRetry->id, true, false);
        QVERIFY(result.ownershipChanged);
        QCOMPARE(result.failures, 0);
        QVERIFY(!tracker.want(session, false, false));

        // Unowned sessions are always requested, because a stale muted report must not
        // hide a completed restore. The worker leaves sessions muted by the user alone.
        BackgroundMuteTracker userMuted;
        const auto request = userMuted.want(session, true, true);
        QVERIFY(request);
        result = userMuted.finish(session, request->id, true, false);
        QVERIFY(result.latest);
        QVERIFY(!result.ownershipChanged);
        QVERIFY(!userMuted.want(session, false, true));

        // Retries are exhausted, focus returns without anything to restore, and focus is
        // lost again. The new mute attempt starts with a fresh retry budget.
        BackgroundMuteTracker budget;
        const QString other = "other";
        for (int failures = 1; failures <= 4; ++failures) {
            const auto mute = budget.want(other, true, false);
            QVERIFY(mute);
            QCOMPARE(budget.finish(other, mute->id, false, false).failures, failures);
        }
        QVERIFY(!budget.projected(other));
        QVERIFY(!budget.want(other, false, false)); // Nothing to restore.
        const auto freshMute = budget.want(other, true, false);
        QVERIFY(freshMute);
        QCOMPARE(budget.finish(other, freshMute->id, false, false).failures, 1);

        // A retry belongs to the failed request that scheduled it. When focus returns
        // and leaves again before the timer fires, only the new attempt may retry.
        BackgroundMuteTracker overlap;
        const auto earlier = overlap.want(other, true, false);
        overlap.finish(other, earlier->id, false, false);
        QVERIFY(overlap.canRetry(other, earlier->id));
        QVERIFY(!overlap.want(other, false, false)); // Focus returns; nothing to restore.
        const auto later = overlap.want(other, true, false); // Focus leaves again.
        QVERIFY(!overlap.canRetry(other, earlier->id));
        QVERIFY(!overlap.canRetry(other, later->id)); // Still pending.
        QCOMPARE(overlap.finish(other, later->id, false, false).failures, 1);
        QVERIFY(!overlap.canRetry(other, earlier->id));
        QVERIFY(overlap.canRetry(other, later->id));
        overlap.retain({});
        QVERIFY(!overlap.canRetry(other, later->id));

        // Departed sessions are forgotten; results of cleared requests are never newest.
        BackgroundMuteTracker lifetime;
        const auto beforeRetain = lifetime.want(session, true, false);
        const auto beforeClear = lifetime.want(other, true, false);
        lifetime.retain({other});
        QCOMPARE(lifetime.sessions(), QStringList{other});
        QVERIFY(!lifetime.finish(session, beforeRetain->id, true, false).latest);
        lifetime.clear();
        QVERIFY(lifetime.sessions().isEmpty());
        QVERIFY(!lifetime.finish(other, beforeClear->id, false, false).latest);
    }
    void sameBasenameInstallationsNeverShareStreamIndexes()
    {
        // The audio worker indexes streams per basename, as before identities existed.
        // Per-stream renames and locks use display name plus index, so two installations
        // with the same display name must never receive the same index.
        const QString basename = ApplicationIdentity::executableName(chromePath);
        SessionIndices indices;
        const auto unique = [&](const QStringList& live) {
            QSet<int> used;
            for (const auto& id : live) {
                const int index = indices.index(basename, id);
                if (index < 0 || used.contains(index))
                    return false;
                used.insert(index);
            }
            return true;
        };
        indices.update({{basename, "stable-a"}, {basename, "portable-a"}, {basename, "stable-b"}});
        QVERIFY(unique({"stable-a", "portable-a", "stable-b"}));
        QCOMPARE(indices.index(basename, "stable-a"), 0);
        QCOMPARE(indices.index(basename, "portable-a"), 1);
        // Sessions appearing or leaving keep the surviving streams' indexes.
        indices.update({{basename, "portable-b"}, {basename, "portable-a"}, {basename, "stable-b"}});
        QVERIFY(unique({"portable-b", "portable-a", "stable-b"}));
        QCOMPARE(indices.index(basename, "portable-a"), 1);
        QCOMPARE(indices.index(basename, "stable-b"), 2);
        QCOMPARE(indices.index(basename, "portable-b"), 0);
        QCOMPARE(indices.index(basename, "stable-a"), -1);
        indices.update({{basename, "stable-b"}});
        QCOMPARE(indices.index(basename, "stable-b"), 2);
        // Another basename is indexed independently.
        indices.update({{basename, "stable-b"}, {"Player", "player"}});
        QCOMPARE(indices.index("Player", "player"), 0);
    }
    void groupedModelTargetsOneInstallation()
    {
        GroupedApplicationModel groups;
        QAbstractItemModelTester tester(&groups, QAbstractItemModelTester::FailureReportingMode::QtTest);
        ApplicationGroup chrome;
        chrome.executableId = ApplicationIdentity::normalizePath(chromePath);
        chrome.executableName = "Chrome";
        chrome.displayName = "Google Chrome";
        chrome.averageVolume = 50;
        ApplicationGroup chromium = chrome;
        chromium.executableId = ApplicationIdentity::normalizePath(chromiumPath);
        chromium.displayName = "Chromium";
        groups.setGroups({chromium, chrome});
        QCOMPARE(groups.rowCount(), 2);
        QSignalSpy resets(&groups, &QAbstractItemModel::modelReset);
        QSignalSpy changed(&groups, &QAbstractItemModel::dataChanged);
        QPersistentModelIndex chromeRow(groupIndex(&groups, chrome.executableId));
        QPersistentModelIndex chromiumRow(groupIndex(&groups, chromium.executableId));
        QVERIFY(chromeRow.isValid() && chromiumRow.isValid());

        groups.updateGroupVolume(chrome.executableId, 20);
        groups.updateGroupMute(chromium.executableId, true, true);
        groups.updateGroupAudioLevel(chrome.executableId, 70);
        QCOMPARE(chromeRow.data(GroupedApplicationModel::AverageVolumeRole).toInt(), 20);
        QCOMPARE(chromiumRow.data(GroupedApplicationModel::AverageVolumeRole).toInt(), 50);
        QVERIFY(chromiumRow.data(GroupedApplicationModel::AllMutedRole).toBool());
        QVERIFY(!chromeRow.data(GroupedApplicationModel::AnyMutedRole).toBool());
        QCOMPARE(chromeRow.data(GroupedApplicationModel::AverageAudioLevelRole).toInt(), 70);
        QCOMPARE(chromiumRow.data(GroupedApplicationModel::AverageAudioLevelRole).toInt(), 0);
        QCOMPARE(changed.size(), 3);
        for (const auto& signal : changed)
            QCOMPARE(signal.at(0).toModelIndex(), signal.at(1).toModelIndex());
        // A basename is not a group key.
        groups.updateGroupVolume("Chrome", 90);
        QCOMPARE(changed.size(), 3);

        // Data-only snapshots with unchanged identities keep rows and indexes.
        chrome.averageVolume = 30;
        groups.setGroups({chromium, chrome});
        QCOMPARE(resets.size(), 0);
        QVERIFY(chromeRow.isValid());
        QCOMPARE(chromeRow.data(GroupedApplicationModel::AverageVolumeRole).toInt(), 30);

        // Equal display names sort by identity, so repeated snapshots keep row identity.
        ApplicationModel applications;
        auto first = testSession("chrome-session", "Browser", chromePath);
        auto second = testSession("chromium-session", "Browser", chromiumPath);
        applications.setApplications({first, second});
        QSignalSpy applicationResets(&applications, &QAbstractItemModel::modelReset);
        applications.setApplications({second, first});
        QCOMPARE(applicationResets.size(), 0);
        QCOMPARE(applications.data(applications.index(0, 0), ApplicationModel::ExecutableIdRole).toString(),
                 ApplicationIdentity::normalizePath(chromePath));
        QCOMPARE(applications.data(applications.index(1, 0), ApplicationModel::ExecutablePathRole).toString(),
                 chromiumPath);
    }
    void deviceSnapshotsNotifyAndFilter_data()
    {
        QTest::addColumn<bool>("isInput");
        QTest::newRow("outputs") << false;
        QTest::newRow("inputs") << true;
    }
    void deviceSnapshotsNotifyAndFilter()
    {
        QFETCH(bool, isInput);
        FilteredDeviceModel model(isInput);
        QAbstractItemModelTester tester(&model, QAbstractItemModelTester::FailureReportingMode::QtTest);
        QSignalSpy changed(&model, &FilteredDeviceModel::devicesChanged);
        QSignalSpy resets(&model, &QAbstractItemModel::modelReset);
        QVERIFY(model.devices().isEmpty());
        AudioDevice first;
        first.id = "endpoint:first";
        first.name = "First";
        first.isInput = isInput;
        first.isDefault = true;
        AudioDevice other = first;
        other.id = "other-kind";
        other.isInput = !isInput;
        AudioDevice second = first;
        second.id = "endpoint:second";
        second.name = "Second";
        second.isDefault = false;
        model.setDevices({other, first, second});
        QCOMPARE(resets.size(), 1);
        QCOMPARE(changed.size(), 1);
        const QVariantList expected{
            QVariantMap{{"deviceId", first.id}, {"name", first.name}, {"isDefault", true}},
            QVariantMap{{"deviceId", second.id}, {"name", second.name}, {"isDefault", false}}};
        QCOMPARE(model.devices(), expected);
        QCOMPARE(model.property("devices").toList(), expected);
        QPersistentModelIndex persistent(model.index(0, 0));

        first.isDefault = false;
        second.isDefault = true;
        model.setDevices({first, other, second});
        QCOMPARE(changed.size(), 2);
        QCOMPARE(resets.size(), 1);
        QVERIFY(persistent.isValid());
        QVERIFY(!model.devices()[0].toMap().value("isDefault").toBool());
        QVERIFY(model.devices()[1].toMap().value("isDefault").toBool());

        second.name = "New name";
        model.setDevices({first, second});
        QCOMPARE(changed.size(), 3);
        QCOMPARE(model.devices()[1].toMap().value("name").toString(), second.name);
        // Custom display names live in AudioBridge; its refresh emits only dataChanged.
        model.dataChanged(model.index(1, 0), model.index(1, 0), {FilteredDeviceModel::NameRole});
        QCOMPARE(changed.size(), 4);
        QCOMPARE(resets.size(), 1);
        QVERIFY(persistent.isValid());

        model.setDevices({second});
        QCOMPARE(changed.size(), 5);
        QCOMPARE(resets.size(), 2);
        QCOMPARE(model.devices().size(), 1);
        QVERIFY(!persistent.isValid());
        model.setDevices({});
        QCOMPARE(changed.size(), 6);
        QVERIFY(model.devices().isEmpty());
    }
    void modelUpdatesKeepIdentity()
    {
        ApplicationModel applications;
        ExecutableSessionModel sessions;
        FilteredDeviceModel devices(false);
        QAbstractItemModelTester applicationTester(&applications,
                                                   QAbstractItemModelTester::FailureReportingMode::QtTest);
        QAbstractItemModelTester sessionTester(&sessions, QAbstractItemModelTester::FailureReportingMode::QtTest);
        QAbstractItemModelTester deviceTester(&devices, QAbstractItemModelTester::FailureReportingMode::QtTest);
        AudioApplication app;
        app.id = "instance";
        app.name = "Player";
        app.executableName = "player";
        applications.setApplications({app});
        sessions.setSessions({app});
        QSignalSpy resets(&applications, &QAbstractItemModel::modelReset);
        QPersistentModelIndex persistent(applications.index(0, 0));
        app.volume = 42;
        applications.setApplications({app});
        sessions.setSessions({app});
        QVERIFY(persistent.isValid());
        QCOMPARE(resets.size(), 0);
        QCOMPARE(applications.data(persistent, ApplicationModel::VolumeRole).toInt(), 42);
        AudioDevice device;
        device.id = "endpoint";
        device.isDefault = true;
        devices.setDevices({device});
        QCOMPARE(devices.rowCount(), 1);
        QCOMPARE(devices.getCurrentDefaultIndex(), 0);
        applications.setApplications({});
        sessions.setSessions({});
        devices.setDevices({});
        QVERIFY(!persistent.isValid());
        QCOMPARE(devices.getCurrentDefaultIndex(), -1);
    }
    void concurrentLogsAreBounded()
    {
        auto* logger = LogManager::instance();
        logger->clearLogs();
        std::vector<std::thread> threads;
        for (int i = 0; i < 4; ++i)
            threads.emplace_back([logger, i] {
                for (int n = 0; n < 1000; ++n)
                    logger->log(QString::number(i), QString::number(n));
            });
        for (auto& thread : threads)
            thread.join();
        QCOMPARE(logger->snapshot().size(), 500);
        for (int i = 0; i < 4; ++i)
            QVERIFY(logger->getAllCategories().contains(QString::number(i)));
        QSignalSpy updates(logger, &LogManager::bufferedLogsReady);
        logger->setQmlReady();
        for (int n = 0; n < 1000; ++n)
            logger->log("0", "entry");
        QCoreApplication::processEvents();
        QCOMPARE(updates.size(), 2); // initial snapshot plus one coalesced delivery
        QCOMPARE(logger->snapshot().size(), 500);
    }
    void corruptSettingsArePreserved()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath("settings.json");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("{broken");
        file.close();
        QVERIFY(JsonStore::load(path, "commApps").isNull());
        const QJsonDocument desired(
            QJsonObject{{"commApps", QJsonArray{QJsonObject{{"name", "Discord"}, {"icon", ""}}}}});
        QVERIFY(JsonStore::save(path, desired));
        QCOMPARE(JsonStore::load(path, "commApps"), desired);
        const auto backups = QDir(dir.path()).entryList({"settings.json.corrupt-*"}, QDir::Files);
        QCOMPARE(backups.size(), 1);
        QFile backup(dir.filePath(backups.first()));
        QVERIFY(backup.open(QIODevice::ReadOnly));
        QCOMPARE(backup.readAll(), QByteArray("{broken"));
        QVERIFY(!JsonStore::save(dir.path(), desired));
        QCOMPARE(JsonStore::load(path, "commApps"), desired);
    }
    void malformedSchemaIsRejected()
    {
        QVERIFY(!JsonStore::validate(QJsonDocument(QJsonObject{{"commApps", "wrong"}}), "commApps"));
        QVERIFY(!JsonStore::validate(QJsonDocument(QJsonObject{{"backgroundMutedApps", QJsonArray{17}}}),
                                     "backgroundMutedApps"));
        QVERIFY(!JsonStore::validate(QJsonDocument(QJsonObject{{"applicationVolumes", QJsonArray{
            QJsonObject{{"executableName", "Player"}, {"volume", 101}}}}}), "applicationVolumes"));
        QVERIFY(!JsonStore::validate(QJsonDocument(QJsonObject{{"applicationVolumes", QJsonArray{
            QJsonObject{{"executableName", ""}, {"volume", 50}}}}}), "applicationVolumes"));
    }
    void expiredUpdateStagingIsRemoved()
    {
        QTemporaryDir temporaryDirectory;
        QVERIFY(temporaryDirectory.isValid());
        const QDateTime now = QDateTime::currentDateTimeUtc();
        const QDir root(temporaryDirectory.path());
        const QStringList names = {"QontrolPanel-update-ABC001", "QontrolPanel-update-ABC002",
            "QontrolPanel-update-ABC003", "QontrolPanel-update-unrelated"};
        for (const auto& name : names) {
            QVERIFY(root.mkdir(name));
            QFile installer(root.filePath(name + "/QontrolPanel_Installer.exe"));
            QVERIFY(installer.open(QIODevice::WriteOnly));
            QCOMPARE(installer.write("installer"), 9);
            QVERIFY(installer.flush());
            QVERIFY(installer.setFileTime(now.addDays(-2), QFileDevice::FileModificationTime));
        }
        QFile recent(root.filePath(names[1] + "/QontrolPanel_Installer.exe"));
        QVERIFY(recent.open(QIODevice::ReadWrite));
        QVERIFY(recent.setFileTime(now, QFileDevice::FileModificationTime));
        recent.close();
        QFile unexpected(root.filePath(names[2] + "/keep.txt"));
        QVERIFY(unexpected.open(QIODevice::WriteOnly));
        unexpected.close();

        UpdateStaging::cleanup(root.path(), now);
        QVERIFY(!root.exists(names[0]));
        for (const auto& name : names.mid(1))
            QVERIFY(root.exists(name + "/QontrolPanel_Installer.exe"));
        QVERIFY(unexpected.exists());

        // A later launch cleans up the previously recent installer.
        UpdateStaging::cleanup(root.path(), now.addDays(2));
        QVERIFY(!root.exists(names[1]));
        QVERIFY(root.exists(names[2] + "/QontrolPanel_Installer.exe"));
        QVERIFY(root.exists(names[3] + "/QontrolPanel_Installer.exe"));
    }
#ifdef Q_OS_WIN
    void runningUpdateInstallerIsRetried()
    {
        QTemporaryDir temporaryDirectory;
        QVERIFY(temporaryDirectory.isValid());
        QTemporaryDir stagingDirectory(temporaryDirectory.filePath(UpdateStaging::DirectoryTemplate));
        QVERIFY(stagingDirectory.isValid());
        const QString installerPath = stagingDirectory.filePath(UpdateStaging::InstallerName);
        QFile installer(installerPath);
        QVERIFY(installer.open(QIODevice::WriteOnly));
        QCOMPARE(installer.write("installer"), 9);
        installer.close();
        const HANDLE handle = CreateFileW(reinterpret_cast<LPCWSTR>(installerPath.utf16()), GENERIC_READ,
            FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        QVERIFY(handle != INVALID_HANDLE_VALUE);
        auto releaseHandle = qScopeGuard([handle] { CloseHandle(handle); });
        const QDateTime later = QDateTime::currentDateTimeUtc().addDays(2);
        UpdateStaging::cleanup(temporaryDirectory.path(), later);
        QVERIFY(QFile::exists(installerPath));

        CloseHandle(handle);
        releaseHandle.dismiss();
        UpdateStaging::cleanup(temporaryDirectory.path(), later);
        QVERIFY(!QFile::exists(installerPath));
        QVERIFY(!QDir(stagingDirectory.path()).exists());
    }
#endif
    void reentrantCancellation()
    {
        QObject receiver;
        QList<QNetworkReply*> replies;
        int aborted = 0, completed = 0;
        for (int i = 0; i < 10; ++i)
        {
            auto* reply = new SynchronousReply();
            reply->aborted = &aborted;
            replies.append(reply);
            connect(reply, &QNetworkReply::finished, &receiver, [&, reply] {
                ++completed;
                replies.removeAll(reply);
            });
        }
        cancelReplyBatch(replies, &receiver);
        QCOMPARE(aborted, 10);
        QCOMPARE(completed, 0);
        QVERIFY(replies.isEmpty());
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }
    void cleanupPrecedesThreadExit()
    {
        std::atomic<int> operations{0};
        std::atomic<bool> cleaned{false}, destroyed{false};
        auto* worker = new FakeWorker;
        worker->operations = &operations;
        worker->cleaned = &cleaned;
        worker->destroyed = &destroyed;
        auto* thread = new QThread;
        worker->moveToThread(thread);
        thread->start();
        for (int i = 0; i < 20; ++i)
            QMetaObject::invokeMethod(worker, [&operations] { ++operations; }, Qt::QueuedConnection);
        retireWorkerThread(thread, worker, "cleanup");
        drainRetiredWorkerThreads();
        QCOMPARE(operations.load(), 20);
        QVERIFY(cleaned.load());
        QVERIFY(destroyed.load());
    }
};

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    qInstallMessageHandler([](QtMsgType, const QMessageLogContext&, const QString&) {});
    ReliabilityTests tests;
    return QTest::qExec(&tests, argc, argv);
}
#include "reliability_tests.moc"
