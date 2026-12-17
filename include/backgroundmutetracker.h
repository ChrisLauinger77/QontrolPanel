#pragma once
#include <QHash>
#include <QSet>
#include <QString>
#include <QStringList>
#include <optional>

// Tracks background-mute requests per audio session. The audio worker performs the
// native change: it mutes a session only when it is unmuted, restores only sessions
// it muted, and reports every request's result in order, including failures. Mute
// callbacks and snapshots can predate a request, so decisions use the newest
// unanswered request or, failing that, the ownership last reported by the worker.
class BackgroundMuteTracker
{
public:
    struct Request
    {
        QString sessionId;
        bool muted = false;
        quint64 id = 0;
    };

    struct Result
    {
        bool latest = false; // The result answers the newest request for the session.
        bool ownershipChanged = false;
        bool owned = false;
        int failures = 0; // Consecutive failed newest requests; 0 after a success.
    };

    // Returns a request unless the newest request, or the reported ownership,
    // already provides the wanted state.
    std::optional<Request> want(const QString& sessionId, bool muted)
    {
        if (projected(sessionId) == muted)
            return std::nullopt;
        const Request request{sessionId, muted, ++m_lastId};
        m_pending.insert(sessionId, request);
        return request;
    }

    Result finish(const QString& sessionId, quint64 id, bool succeeded, bool owned)
    {
        Result result;
        result.owned = owned;
        // Results arrive in request order, so each one carries the current ownership.
        result.ownershipChanged = m_owned.contains(sessionId) != owned;
        if (owned)
            m_owned.insert(sessionId);
        else
            m_owned.remove(sessionId);
        const auto pending = m_pending.constFind(sessionId);
        if (pending == m_pending.cend() || pending->id != id)
            return result;
        m_pending.erase(pending);
        result.latest = true;
        if (succeeded)
            m_failures.remove(sessionId);
        else
            result.failures = ++m_failures[sessionId];
        return result;
    }

    // The muted state this tracker expects once every request is answered.
    bool projected(const QString& sessionId) const
    {
        const auto pending = m_pending.constFind(sessionId);
        return pending != m_pending.cend() ? pending->muted : m_owned.contains(sessionId);
    }

    QStringList sessions() const
    {
        QSet<QString> sessions = m_owned;
        for (auto it = m_pending.cbegin(); it != m_pending.cend(); ++it)
            sessions.insert(it.key());
        return QStringList(sessions.cbegin(), sessions.cend());
    }

    void retain(const QSet<QString>& liveSessions)
    {
        m_owned.removeIf([&](const QString& id) { return !liveSessions.contains(id); });
        m_pending.removeIf([&](auto it) { return !liveSessions.contains(it.key()); });
        m_failures.removeIf([&](auto it) { return !liveSessions.contains(it.key()); });
    }

    // Request IDs keep increasing, so results of cleared requests are never newest.
    void clear()
    {
        m_owned.clear();
        m_pending.clear();
        m_failures.clear();
    }

private:
    quint64 m_lastId = 0;
    QSet<QString> m_owned;
    QHash<QString, Request> m_pending;
    QHash<QString, int> m_failures;
};
