#include "audiomodels.h"
#include <algorithm>

namespace
{
    template <class Items, class Key> bool sameRows(const Items& previous, const Items& next, Key key)
    {
        return previous.size() == next.size() &&
               std::equal(previous.cbegin(), previous.cend(), next.cbegin(),
                          [&](const auto& a, const auto& b) { return key(a) == key(b); });
    }
} // namespace

// ============================================================================
// ApplicationModel Implementation
// ============================================================================

ApplicationModel::ApplicationModel(QObject *parent)
    : QAbstractListModel(parent)
{
}

int ApplicationModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : m_applications.count();
}

QVariant ApplicationModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.model() != this || index.column() != 0 || index.row() < 0 ||
        index.row() >= m_applications.count())
        return QVariant();

    const AudioApplication& app = m_applications.at(index.row());

    switch (role) {
    case IdRole:
        return app.id;
    case NameRole:
        return app.name;
    case ExecutableNameRole:
        return app.executableName;
    case IconPathRole:
        return app.iconPath;
    case VolumeRole:
        return app.volume;
    case IsMutedRole:
        return app.isMuted;
    case StreamIndexRole:
        return app.streamIndex;
    case IsSystemSoundsRole:
        return app.isSystemSounds;
    case ExecutableIdRole:
        return app.executableId;
    case ExecutablePathRole:
        return app.executablePath;
    default:
        return QVariant();
    }
}

QHash<int, QByteArray> ApplicationModel::roleNames() const
{
    QHash<int, QByteArray> roles;
    roles[IdRole] = "appId";
    roles[NameRole] = "name";
    roles[ExecutableNameRole] = "executableName";
    roles[IconPathRole] = "iconPath";
    roles[VolumeRole] = "volume";
    roles[IsMutedRole] = "isMuted";
    roles[StreamIndexRole] = "streamIndex";
    roles[IsSystemSoundsRole] = "isSystemSounds";
    roles[ExecutableIdRole] = "executableId";
    roles[ExecutablePathRole] = "executablePath";
    return roles;
}

void ApplicationModel::setApplications(const QList<AudioApplication>& applications)
{

    QList<AudioApplication> sortedApplications;
    AudioApplication systemSounds;
    bool hasSystemSounds = false;

    for (const AudioApplication& app : applications) {
        if (app.isSystemSounds || app.id == "system_sounds") {
            systemSounds = app;
            hasSystemSounds = true;
        } else {
            sortedApplications.append(app);
        }
    }

    // Sort by name, stream index, identity, then session. The total order keeps rows
    // stable when separate installations share a display name.
    std::sort(sortedApplications.begin(), sortedApplications.end(),
              [](const AudioApplication& a, const AudioApplication& b) {
                  const QString aName = a.name.toLower();
                  const QString bName = b.name.toLower();
                  if (aName != bName)
                      return aName < bName;
                  if (a.streamIndex != b.streamIndex)
                      return a.streamIndex < b.streamIndex;
                  if (a.executableId != b.executableId)
                      return a.executableId < b.executableId;
                  return a.id < b.id;
              });

    if (hasSystemSounds) {
        sortedApplications.append(systemSounds);
    }

    const bool stable = sameRows(m_applications, sortedApplications, [](const auto& item) { return item.id; });
    if (!stable)
        beginResetModel();
    m_applications = sortedApplications;
    if (!stable)
    endResetModel();
    else if (!m_applications.isEmpty())
        emit dataChanged(index(0, 0), index(m_applications.size() - 1, 0));
}

void ApplicationModel::updateApplicationVolume(const QString& appId, int volume)
{
    int index = findApplicationIndex(appId);
    if (index >= 0) {
        m_applications[index].volume = volume;
        QModelIndex modelIndex = createIndex(index, 0);
        emit dataChanged(modelIndex, modelIndex, {VolumeRole});
    }
}

void ApplicationModel::updateApplicationMute(const QString& appId, bool muted)
{
    int index = findApplicationIndex(appId);
    if (index >= 0) {
        m_applications[index].isMuted = muted;
        QModelIndex modelIndex = createIndex(index, 0);
        emit dataChanged(modelIndex, modelIndex, {IsMutedRole});
    }
}


int ApplicationModel::findApplicationIndex(const QString& appId) const
{
    for (int i = 0; i < m_applications.count(); ++i) {
        if (m_applications[i].id == appId) {
            return i;
        }
    }
    return -1;
}

// ============================================================================
// FilteredDeviceModel Implementation
// ============================================================================

FilteredDeviceModel::FilteredDeviceModel(bool isInputFilter, QObject *parent)
    : QAbstractListModel(parent), m_isInputFilter(isInputFilter), m_currentDefaultIndex(-1)
{
    // QML bindings need a notification for value changes as well as new rows.
    // This includes AudioBridge's dataChanged after a custom name/icon edit.
    connect(this, &QAbstractItemModel::modelReset, this, &FilteredDeviceModel::devicesChanged);
    connect(this, &QAbstractItemModel::rowsInserted, this, &FilteredDeviceModel::devicesChanged);
    connect(this, &QAbstractItemModel::rowsRemoved, this, &FilteredDeviceModel::devicesChanged);
    connect(this, &QAbstractItemModel::dataChanged, this, &FilteredDeviceModel::devicesChanged);
}

QVariantList FilteredDeviceModel::devices() const
{
    QVariantList result;
    result.reserve(m_devices.size());
    for (const auto& device : m_devices) {
        result.append(QVariantMap{{"deviceId", device.id}, {"name", device.name},
                                  {"isDefault", device.isDefault}});
    }
    return result;
}

int FilteredDeviceModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : m_devices.count();
}

QVariant FilteredDeviceModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.model() != this || index.column() != 0 || index.row() < 0 ||
        index.row() >= m_devices.count())
        return QVariant();

    const AudioDevice& device = m_devices.at(index.row());

    switch (role) {
    case IdRole:
        return device.id;
    case NameRole:
        return device.name;
    case DescriptionRole:
        return device.description;
    case IsDefaultRole:
        return device.isDefault;
    case IsDefaultCommunicationRole:
        return device.isDefaultCommunication;
    case StateRole:
        return device.state;
    case VendorIdRole:
        return device.vendorId;
    case ProductIdRole:
        return device.productId;
    case BatteryPercentageRole:
        return device.batteryPercentage;
    case BatteryStatusRole:
        return device.batteryStatus;
    default:
        return QVariant();
    }
}

QHash<int, QByteArray> FilteredDeviceModel::roleNames() const
{
    QHash<int, QByteArray> roles;
    roles[IdRole] = "deviceId";
    roles[NameRole] = "name";
    roles[DescriptionRole] = "description";
    roles[IsDefaultRole] = "isDefault";
    roles[IsDefaultCommunicationRole] = "isDefaultCommunication";
    roles[StateRole] = "state";
    roles[VendorIdRole] = "vendorId";
    roles[ProductIdRole] = "productId";
    roles[BatteryPercentageRole] = "batteryPercentage";
    roles[BatteryStatusRole] = "batteryStatus";
    return roles;
}

QString FilteredDeviceModel::getDeviceName(int index) const
{
    if (index >= 0 && index < m_devices.count()) {
        return m_devices[index].name;
    }
    return QString();
}

void FilteredDeviceModel::setDevices(const QList<AudioDevice>& devices)
{
    QList<AudioDevice> filtered;
    for (const auto& device : devices)
    {
        if (device.isInput == m_isInputFilter)
            filtered.append(device);
    }
    const int oldCount = m_devices.size();
    const bool stable = sameRows(m_devices, filtered, [](const auto& item) { return item.id; });
    if (!stable)
    beginResetModel();
    m_devices = filtered;
    if (!stable)
    endResetModel();
    else if (!m_devices.isEmpty())
        emit dataChanged(index(0, 0), index(m_devices.size() - 1, 0));
    updateCurrentDefaultIndex();
    if (oldCount != m_devices.size())
        emit countChanged();
}

int FilteredDeviceModel::getCurrentDefaultIndex() const
{
    return m_currentDefaultIndex;
}

void FilteredDeviceModel::updateCurrentDefaultIndex()
{
    int newDefaultIndex = -1;
    for (int i = 0; i < m_devices.count(); ++i) {
        if (m_devices[i].isDefault) {
            newDefaultIndex = i;
            break;
        }
    }

    if (m_currentDefaultIndex != newDefaultIndex) {
        m_currentDefaultIndex = newDefaultIndex;
        emit currentDefaultIndexChanged();
    }
}

int FilteredDeviceModel::findDeviceIndex(const QString& deviceId) const
{
    for (int i = 0; i < m_devices.count(); ++i) {
        if (m_devices[i].id == deviceId) {
            return i;
        }
    }
    return -1;
}

// ============================================================================
// GroupedApplicationModel Implementation
// ============================================================================

GroupedApplicationModel::GroupedApplicationModel(QObject *parent)
    : QAbstractListModel(parent)
{
}

int GroupedApplicationModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : m_groups.count();
}

QVariant GroupedApplicationModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.model() != this || index.column() != 0 || index.row() < 0 ||
        index.row() >= m_groups.count())
        return QVariant();

    const ApplicationGroup& group = m_groups.at(index.row());

    switch (role) {
    case ExecutableNameRole:
        return group.executableName;
    case DisplayNameRole:
        return group.displayName;
    case IconPathRole:
        return group.iconPath;
    case AverageVolumeRole:
        return group.averageVolume;
    case AnyMutedRole:
        return group.anyMuted;
    case AllMutedRole:
        return group.allMuted;
    case SessionCountRole:
        return group.sessionCount;
    case AverageAudioLevelRole:
        return group.averageAudioLevel;
    case IsSystemSoundsRole:
        return group.isSystemSounds;
    case ExecutableIdRole:
        return group.executableId;
    case ExecutablePathRole:
        return group.executablePath;
    default:
        return QVariant();
    }
}

QHash<int, QByteArray> GroupedApplicationModel::roleNames() const
{
    QHash<int, QByteArray> roles;
    roles[ExecutableNameRole] = "executableName";
    roles[DisplayNameRole] = "displayName";
    roles[IconPathRole] = "iconPath";
    roles[AverageVolumeRole] = "averageVolume";
    roles[AnyMutedRole] = "anyMuted";
    roles[AllMutedRole] = "allMuted";
    roles[SessionCountRole] = "sessionCount";
    roles[AverageAudioLevelRole] = "averageAudioLevel";
    roles[IsSystemSoundsRole] = "isSystemSounds";
    roles[ExecutableIdRole] = "executableId";
    roles[ExecutablePathRole] = "executablePath";
    return roles;
}

void GroupedApplicationModel::setGroups(const QList<ApplicationGroup>& groups)
{
    const bool stable = sameRows(m_groups, groups, [](const auto& item) { return item.executableId; });
    if (!stable)
    beginResetModel();
    m_groups = groups;
    if (!stable)
    endResetModel();
    else if (!m_groups.isEmpty())
        emit dataChanged(index(0, 0), index(m_groups.size() - 1, 0));
}

void GroupedApplicationModel::updateGroupVolume(const QString& executableId, int averageVolume)
{
    for (int i = 0; i < m_groups.count(); ++i) {
        if (m_groups[i].executableId == executableId) {
            m_groups[i].averageVolume = averageVolume;
            QModelIndex modelIndex = createIndex(i, 0);
            emit dataChanged(modelIndex, modelIndex, {AverageVolumeRole});
            break;
        }
    }
}

void GroupedApplicationModel::updateGroupMute(const QString& executableId, bool anyMuted, bool allMuted)
{
    for (int i = 0; i < m_groups.count(); ++i) {
        if (m_groups[i].executableId == executableId) {
            m_groups[i].anyMuted = anyMuted;
            m_groups[i].allMuted = allMuted;
            QModelIndex modelIndex = createIndex(i, 0);
            emit dataChanged(modelIndex, modelIndex, {AnyMutedRole, AllMutedRole});
            break;
        }
    }
}

void GroupedApplicationModel::updateGroupAudioLevel(const QString& executableId, int averageAudioLevel)
{
    for (int i = 0; i < m_groups.count(); ++i) {
        if (m_groups[i].executableId == executableId) {
            if (m_groups[i].averageAudioLevel != averageAudioLevel) {
                m_groups[i].averageAudioLevel = averageAudioLevel;
                QModelIndex modelIndex = createIndex(i, 0);
                emit dataChanged(modelIndex, modelIndex, {AverageAudioLevelRole});
            }
            break;
        }
    }
}

// ============================================================================
// ExecutableSessionModel Implementation
// ============================================================================

ExecutableSessionModel::ExecutableSessionModel(QObject *parent)
    : QAbstractListModel(parent)
{
}

int ExecutableSessionModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : m_sessions.count();
}

QVariant ExecutableSessionModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.model() != this || index.column() != 0 || index.row() < 0 ||
        index.row() >= m_sessions.count())
        return QVariant();

    const AudioApplication& session = m_sessions.at(index.row());

    switch (role) {
    case IdRole:
        return session.id;
    case NameRole:
        return session.name;
    case ExecutableNameRole:
        return session.executableName;
    case IconPathRole:
        return session.iconPath;
    case VolumeRole:
        return session.volume;
    case IsMutedRole:
        return session.isMuted;
    case StreamIndexRole:
        return session.streamIndex;
    case IsSystemSoundsRole:
        return session.isSystemSounds;
    case ExecutableIdRole:
        return session.executableId;
    case ExecutablePathRole:
        return session.executablePath;
    default:
        return QVariant();
    }
}

QHash<int, QByteArray> ExecutableSessionModel::roleNames() const
{
    QHash<int, QByteArray> roles;
    roles[IdRole] = "appId";
    roles[NameRole] = "name";
    roles[ExecutableNameRole] = "executableName";
    roles[IconPathRole] = "iconPath";
    roles[VolumeRole] = "volume";
    roles[IsMutedRole] = "isMuted";
    roles[StreamIndexRole] = "streamIndex";
    roles[IsSystemSoundsRole] = "isSystemSounds";
    roles[ExecutableIdRole] = "executableId";
    roles[ExecutablePathRole] = "executablePath";
    return roles;
}

void ExecutableSessionModel::setSessions(const QList<AudioApplication>& sessions)
{
    const bool stable = sameRows(m_sessions, sessions, [](const auto& item) { return item.id; });
    if (!stable)
    beginResetModel();
    m_sessions = sessions;
    if (!stable)
    endResetModel();
    else if (!m_sessions.isEmpty())
        emit dataChanged(index(0, 0), index(m_sessions.size() - 1, 0));
}

void ExecutableSessionModel::updateSessionVolume(const QString& appId, int volume)
{
    for (int i = 0; i < m_sessions.count(); ++i) {
        if (m_sessions[i].id == appId) {
            m_sessions[i].volume = volume;
            QModelIndex modelIndex = createIndex(i, 0);
            emit dataChanged(modelIndex, modelIndex, {VolumeRole});
            break;
        }
    }
}

void ExecutableSessionModel::updateSessionMute(const QString& appId, bool muted)
{
    for (int i = 0; i < m_sessions.count(); ++i) {
        if (m_sessions[i].id == appId) {
            m_sessions[i].isMuted = muted;
            QModelIndex modelIndex = createIndex(i, 0);
            emit dataChanged(modelIndex, modelIndex, {IsMutedRole});
            break;
        }
    }
}
