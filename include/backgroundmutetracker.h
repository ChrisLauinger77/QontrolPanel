#pragma once
#include <QHash>
#include <QSet>
#include <QString>
#include <QStringList>
#include <optional>

// Tracks background-mute requests per audio session. The audio worker performs the
// native change: it reads the current mute state, mutes unmuted sessions, restores
// only sessions it muted, and reports every request's result in order, including
// failures. Mute callbacks and snapshots can predate a request, so the newest
// unanswered request decides. Without one, the ownership last reported by the
// worker decides, together with the reported mute state where an unnecessary
// request is harmless because the worker checks the native state again.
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
        int failures = 0; // Consecutive failed newest requests in this direction; 0 after a success.
    };

    // Returns a request unless the wanted state is already requested or provided.
    // reportedMuted comes from callbacks or snapshots and can be stale.
    std::optional<Request> want(const QString& sessionId, bool muted, bool reportedMuted)
    {
        // Switching between muting and restoring starts a new attempt with a fresh retry budget.
        const auto failure = m_failures.constFind(sessionId);
        if (failure != m_failures.cend() && failure->muted != muted)
            m_failures.erase(failure);
        bool satisfied = false;
        const auto pending = m_pending.constFind(sessionId);
        if (pending != m_pending.cend())
            satisfied = pending->muted == muted;
        else if (!muted)
            satisfied = !m_owned.contains(sessionId);
        else
            // An owned session can be unmuted manually, so mute it again when it is
            // reported unmuted. Unowned sessions are always requested: a stale muted
            // report must not hide a completed restore.
            satisfied = m_owned.contains(sessionId) && reportedMuted;
        if (satisfied)
            return std::nullopt;
        const Request request{sessionId, muted, ++m_lastId};
        m_pending.insert(sessionId, request);
        m_lastRequests.insert(sessionId, request.id);
        return request;
    }

    // A timed retry belongs to the failed request that scheduled it. It may run only
    // while that request is still the session's newest; any later request, including
    // a new attempt after a focus change, has its own result and retry budget.
    bool canRetry(const QString& sessionId, quint64 failedRequestId) const
    {
        return m_lastRequests.value(sessionId) == failedRequestId && !m_pending.contains(sessionId);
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
        const bool muted = pending->muted;
        m_pending.erase(pending);
        result.latest = true;
        if (succeeded) {
            m_failures.remove(sessionId);
        } else {
            auto& failure = m_failures[sessionId];
            failure.count = failure.muted == muted ? failure.count + 1 : 1;
            failure.muted = muted;
            result.failures = failure.count;
        }
        return result;
    }

    // The muted state this tracker expects once every request is answered, unless
    // the session is changed manually.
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
        m_lastRequests.removeIf([&](auto it) { return !liveSessions.contains(it.key()); });
    }

    // Request IDs keep increasing, so results of cleared requests are never newest.
    void clear()
    {
        m_owned.clear();
        m_pending.clear();
        m_failures.clear();
        m_lastRequests.clear();
    }

private:
    quint64 m_lastId = 0;
    QSet<QString> m_owned;
    QHash<QString, Request> m_pending;
    QHash<QString, quint64> m_lastRequests;
    struct Failure
    {
        bool muted = false;
        int count = 0;
    };
    QHash<QString, Failure> m_failures;
};
