#pragma once
#include <QRegularExpression>
#include <QString>
#include <QVariantMap>
#include <QVersionNumber>

// Stable application identities for the application mixer and its policy files.
//
// Identity keys are case-folded strings in one of three forms:
//   - a normalized executable path, for example "c:/program files/app/app.exe";
//   - "system:sounds" for the Windows system sounds session;
//   - "session:<display name>" when Windows does not report an executable path.
// Policy files written before path identities existed use executable basenames
// ("chrome"). Those legacy keys never contain '/' or ':' because Windows file
// names cannot, so every stored key can be classified without a schema change.
namespace ApplicationIdentity
{
    inline QString systemSounds()
    {
        return QStringLiteral("system:sounds");
    }

    // Keep versions for comparing paths of concurrently running installations.
    inline QString normalizedSpelling(const QString& executablePath)
    {
        QString path = executablePath.trimmed();
        path.replace(QLatin1Char('\\'), QLatin1Char('/'));
        if (path.startsWith(QLatin1String("//?/unc/"), Qt::CaseInsensitive))
            path = QLatin1String("//") + path.mid(8);
        else if (path.startsWith(QLatin1String("//?/")) || path.startsWith(QLatin1String("/??/")))
            path = path.mid(4);
        const bool unc = path.startsWith(QLatin1String("//"));
        QString result;
        result.reserve(path.size());
        for (const QChar character : path)
        {
            if (character == QLatin1Char('/') && result.endsWith(QLatin1Char('/')))
                continue;
            result.append(character);
        }
        while (result.size() > 1 && result.endsWith(QLatin1Char('/')))
            result.chop(1);
        if (unc && !result.isEmpty())
            result.prepend(QLatin1Char('/'));
        return result.toCaseFolded();
    }

    // The resulting key can contain a literal * and must never be used for file I/O.
    inline QString normalizePath(const QString& executablePath)
    {
        QString result = normalizedSpelling(executablePath);
        // A wildcard can only come from an already folded identity.
        if (result.contains(QLatin1Char('*')))
            return result;

        // Match whole segments, leaving the following separator for adjacent matches.
        if (result.contains(QLatin1String("app-"))) {
            static const QRegularExpression squirrel(QStringLiteral(
                R"((^|/)app-[0-9]+(?:\.[0-9]+)+(?:-[a-z0-9-]+(?:\.[a-z0-9-]+)*)?(?=/|$))"));
            result.replace(squirrel, QStringLiteral("\\1app-*"));
        }
        if (result.contains(QLatin1String("windowsapps/"))) {
            // Keep the MSIX name, architecture, optional resource ID and publisher.
            static const QRegularExpression msix(QStringLiteral(
                R"(((?:^|/)windowsapps/[a-z0-9.-]+_)[0-9]+(?:\.[0-9]+){3})"
                R"((_[a-z0-9]+_[a-z0-9.~-]*_[a-z0-9]+)(?=/|$))"));
            result.replace(msix, QStringLiteral("\\1*\\2"));
        }
        return result;
    }

    // Versions start at the first wildcard in the common identity. Compare
    // numbers rather than path text so 1.10 sorts after 1.9, even across prefixes.
    inline bool newerVersion(const QString& identity, const QString& candidate, const QString& current)
    {
        const auto offset = identity.indexOf(QLatin1Char('*'));
        if (offset < 0 || candidate == current)
            return false;
        const QString left = normalizedSpelling(candidate).mid(offset);
        const QString right = normalizedSpelling(current).mid(offset);
        qsizetype leftEnd = 0, rightEnd = 0;
        const int order = QVersionNumber::compare(QVersionNumber::fromString(left, &leftEnd),
                                                  QVersionNumber::fromString(right, &rightEnd));
        if (order != 0)
            return order > 0;
        // A release supersedes its prerelease.
        return right.mid(rightEnd).startsWith('-') && !left.mid(leftEnd).startsWith('-');
    }

    // Executable basename as used by legacy rules: the file name up to its first dot,
    // with an upper-case first letter ("C:\\Apps\\chrome.exe" -> "Chrome").
    inline QString executableName(const QString& executablePath)
    {
        QString name = executablePath.trimmed();
        name = name.mid(qMax(name.lastIndexOf(QLatin1Char('/')), name.lastIndexOf(QLatin1Char('\\'))) + 1);
        name = name.left(name.indexOf(QLatin1Char('.')));
        if (!name.isEmpty())
            name[0] = name[0].toUpper();
        return name;
    }

    // The identity used to group sessions. Without an executable path, sessions
    // fall back to their non-empty session display name, which is stable across
    // restarts and never merges sessions whose names differ.
    inline QString forSession(const QString& executablePath, const QString& sessionDisplayName)
    {
        const QString path = normalizePath(executablePath);
        if (!path.isEmpty())
            return path;
        const QString name = sessionDisplayName.trimmed().toCaseFolded();
        return name.isEmpty() ? QString{} : QLatin1String("session:") + name;
    }

    inline bool isPath(const QString& key)
    {
        return key.contains(QLatin1Char('/')) && !key.startsWith(QLatin1String("session:"));
    }

    // Identity keys can be persisted. Legacy basename keys are still read.
    inline bool isIdentity(const QString& key)
    {
        return isPath(key) || key == systemSounds() || key.startsWith(QLatin1String("session:"));
    }

    // Normalized form of a legacy executable basename rule ("Chrome" -> "chrome").
    inline QString legacyKey(const QString& executableName)
    {
        return executableName.trimmed().toCaseFolded();
    }

    // Normalizes a stored or caller-supplied key without reinterpreting it.
    // Native paths use '\\', which legacy basenames cannot contain either.
    inline QString storedKey(const QString& key)
    {
        const QString trimmed = key.trimmed();
        if (trimmed.startsWith(QLatin1String("session:"), Qt::CaseInsensitive))
            return trimmed.toCaseFolded();
        const bool path = trimmed.contains(QLatin1Char('\\')) || trimmed.contains(QLatin1Char('/'));
        return path ? normalizePath(trimmed) : trimmed.toCaseFolded();
    }

    inline QString displayPath(const QString& stored, const QVariantMap& livePaths)
    {
        const QString key = storedKey(stored);
        return isPath(key) ? livePaths.value(key, stored.trimmed()).toString() : QString{};
    }

    // Path-specific rules take precedence over legacy basename rules. Returns the
    // matching stored key, or an empty string. `contains` receives normalized keys.
    template <class Contains>
    QString resolveRuleKey(const QString& identity, const QString& executableName, Contains contains)
    {
        if (isIdentity(identity) && contains(identity))
            return identity;
        const QString legacy = legacyKey(executableName);
        if (!isIdentity(legacy) && contains(legacy))
            return legacy;
        return {};
    }
} // namespace ApplicationIdentity
