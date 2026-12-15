#include "storyteller.h"
#include "support/qt_compat.h"
#include "support/strings.h"
#include <QDateTime>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QRegularExpression>
#include <QUrl>
#include <utility>

namespace kobalt::kosync::storyteller {
namespace {
QString normalizeText(const QString &text)
{
    static const QRegularExpression punctuation(QStringLiteral("[\\p{P}\\p{S}]+"));
    QString normalized = text.simplified().toLower();
    normalized.replace(punctuation, QStringLiteral(" "));
    return normalized.simplified();
}

QString normalizeIdentifierExact(const QString &value)
{
    return value.trimmed().toLower();
}

QString normalizeIdentifierCompact(const QString &value)
{
    auto clean = value.trimmed().toLower();
    if (clean.startsWith(QStringLiteral("urn:uuid:")))
        clean.remove(0, 9);
    else if (clean.startsWith(QStringLiteral("isbn:")))
        clean.remove(0, 5);
    else if (clean.startsWith(QStringLiteral("urn:isbn:")))
        clean.remove(0, 9);
    clean.remove(QLatin1Char('-'));
    clean.remove(QLatin1Char(' '));
    return clean;
}

void collectBookIdentifiers(const QJsonObject &book, QStringList &out)
{
    auto appendFromArray = [&](const QJsonArray &array) {
        for (const auto &entry : array) {
            if (entry.isString()) {
                const auto value = entry.toString().trimmed();
                if (!value.isEmpty())
                    out.append(value);
                continue;
            }
            if (!entry.isObject())
                continue;
            const auto value = entry.toObject().value(QStringLiteral("value")).toString().trimmed();
            if (!value.isEmpty())
                out.append(value);
        }
    };
    appendFromArray(book.value(QStringLiteral("identifiers")).toArray());
    appendFromArray(book.value(QStringLiteral("ebook"))
                            .toObject()
                            .value(QStringLiteral("identifiers"))
                            .toArray());
    appendFromArray(book.value(QStringLiteral("readaloud"))
                            .toObject()
                            .value(QStringLiteral("identifiers"))
                            .toArray());
}

QStringList collectAuthors(const QJsonObject &book)
{
    QStringList names;
    auto collect = [&](const QJsonArray &array) {
        for (const auto &entry : array) {
            if (entry.isString()) {
                const auto name = normalizeText(entry.toString());
                if (!name.isEmpty())
                    names.append(name);
                continue;
            }
            if (!entry.isObject())
                continue;
            const auto name =
                    normalizeText(entry.toObject().value(QStringLiteral("name")).toString());
            if (!name.isEmpty())
                names.append(name);
        }
    };
    collect(book.value(QStringLiteral("authors")).toArray());
    collect(book.value(QStringLiteral("creators")).toArray());
    return names;
}

bool authorMatches(const QStringList &remoteAuthors, const QString &localAuthors)
{
    const auto local = normalizeText(localAuthors);
    if (local.isEmpty() || remoteAuthors.isEmpty())
        return false;
    for (const auto &author : remoteAuthors) {
        if (author == local || local.contains(author) || author.contains(local))
            return true;
    }
    return false;
}

bool mediaUsable(const QJsonObject &media)
{
    return !media.isEmpty() && !media.value(QStringLiteral("missing")).toBool(false);
}

QString normalizeXPointer(const QString &value)
{
    auto trimmed = value.trimmed();
    // Collapse explicit [1] indices and trailing .0 offsets for comparison only.
    trimmed.replace(QStringLiteral("[1]"), QString());
    if (trimmed.endsWith(QStringLiteral(".0")))
        trimmed.chop(2);
    return trimmed;
}
} // namespace

ServerInfo parseServerPublicInfo(const QByteArray &bytes)
{
    if (bytes.isEmpty() || bytes.size() > maxPublicInfoBytes)
        return {};
    QJsonParseError parseError;
    const auto document = QJsonDocument::fromJson(bytes, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject())
        return {};
    const auto object = document.object();
    const auto id = object.value(QStringLiteral("id")).toString().trimmed();
    const auto capabilitiesValue = object.value(QStringLiteral("capabilities"));
    if (id.isEmpty() || !capabilitiesValue.isArray())
        return {};
    ServerInfo info;
    for (const auto &cap : capabilitiesValue.toArray()) {
        const auto name = cap.toString();
        if (name == QStringLiteral("progress-sync"))
            info.progressSync = true;
        else if (name == QStringLiteral("progress-sync/v3"))
            info.progressSyncV3 = true;
    }
    return info;
}

bool isApiToken(const QString &password)
{
    const auto trimmed = password.trimmed();
    return trimmed.startsWith(QStringLiteral("st_")) && trimmed.size() > 3;
}

QByteArray tokenRequestBody(const QString &usernameOrEmail, const QString &password)
{
    return QByteArray("usernameOrEmail=") + QUrl::toPercentEncoding(usernameOrEmail.trimmed())
            + QByteArray("&password=") + QUrl::toPercentEncoding(password);
}

QString parseAccessToken(const QByteArray &bytes)
{
    QJsonParseError parseError;
    const auto document = QJsonDocument::fromJson(bytes, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject())
        return {};
    const auto token = document.object().value(QStringLiteral("access_token")).toString().trimmed();
    return token;
}

QByteArray bearerKey(const QString &token)
{
    const auto trimmed = token.trimmed();
    if (trimmed.isEmpty())
        return {};
    return QByteArray("Bearer ") + trimmed.toUtf8();
}

QString deviceUri(const QString &deviceId)
{
    auto clean = deviceId.trimmed();
    clean.remove(QLatin1Char('{'));
    clean.remove(QLatin1Char('}'));
    if (clean.isEmpty())
        return QStringLiteral("urn:uuid:00000000-0000-0000-0000-000000000000");
    if (clean.contains(QStringLiteral("://")) || clean.startsWith(QStringLiteral("urn:"))) {
        const QUrl url(clean, QUrl::StrictMode);
        if (url.isValid() && !url.scheme().isEmpty())
            return clean;
    }
    return QStringLiteral("urn:uuid:") + clean;
}

QStringList searchQueries(const BookQuery &query)
{
    QStringList queries;
    auto addUnique = [&](const QString &term) {
        if (!queries.contains(term))
            queries.append(term);
    };
    const auto title = query.title.simplified();
    if (!title.isEmpty()) {
        addUnique(title);
        for (const auto *sep : { ":", " - ", " — ", " (" }) {
            const int idx = title.indexOf(QString::fromUtf8(sep));
            if (idx > 0) {
                const auto prefix = title.left(idx).simplified();
                if (prefix.size() >= 3 && prefix != title) {
                    addUnique(prefix);
                    break;
                }
            }
        }
    } else if (!query.authors.simplified().isEmpty()) {
        addUnique(query.authors.simplified());
    }
    if (!query.identifiers.isEmpty() || queries.isEmpty())
        addUnique(QString());
    return queries;
}

BookMatch matchBook(const QJsonArray &books, const BookQuery &query)
{
    static const QRegularExpression bookUuid(
            QStringLiteral("^[0-9a-f]{8}-[0-9a-f]{4}-4[0-9a-f]{3}-[89ab][0-9a-f]{3}-[0-9a-f]{12}$"),
            QRegularExpression::CaseInsensitiveOption);
    const auto localTitle = normalizeText(query.title);
    const auto localShortTitle = [&] {
        const auto raw = query.title.simplified();
        for (const auto *sep : { ":", " - ", " — ", " (" }) {
            const int idx = raw.indexOf(QString::fromUtf8(sep));
            if (idx > 0)
                return normalizeText(raw.left(idx));
        }
        return localTitle;
    }();
    const auto localStem = normalizeText(QFileInfo(query.filename).completeBaseName());

    QStringList localExactIds, localCompactIds;
    for (const auto &id : query.identifiers) {
        const auto exact = normalizeIdentifierExact(id);
        const auto compact = normalizeIdentifierCompact(id);
        if (!exact.isEmpty())
            localExactIds.append(exact);
        if (compact.size() >= 8)
            localCompactIds.append(compact);
    }

    std::pair<int, int> bestScore;
    BookMatch best;
    for (const auto &entry : books) {
        if (!entry.isObject())
            continue;
        const auto book = entry.toObject();
        const auto uuid = book.value(QStringLiteral("uuid")).toString().trimmed();
        if (!bookUuid.match(uuid).hasMatch())
            continue;

        const auto ebookObj = book.value(QStringLiteral("ebook")).toObject();
        const auto readaloudObj = book.value(QStringLiteral("readaloud")).toObject();
        const bool hasEbook = mediaUsable(ebookObj);
        const bool hasReadaloud = mediaUsable(readaloudObj);
        // Progress v3 CREngine XPointer references require a readable EPUB asset on the server.
        if (!hasEbook && !hasReadaloud)
            continue;

        int identifierScore = 0;
        QStringList remoteIds;
        collectBookIdentifiers(book, remoteIds);
        for (const auto &remoteId : remoteIds) {
            const auto exact = normalizeIdentifierExact(remoteId);
            const auto compact = normalizeIdentifierCompact(remoteId);
            if (!exact.isEmpty() && localExactIds.contains(exact)) {
                identifierScore = 2;
                break;
            }
            if (compact.size() >= 8 && localCompactIds.contains(compact))
                identifierScore = 1;
        }

        int metadataScore = 0;
        const auto remoteTitle = normalizeText(book.value(QStringLiteral("title")).toString());
        if (!localTitle.isEmpty() && !remoteTitle.isEmpty()) {
            if (remoteTitle == localTitle)
                metadataScore += 600;
            else if (!localShortTitle.isEmpty()
                     && (remoteTitle == localShortTitle || remoteTitle.startsWith(localShortTitle)
                         || localShortTitle.startsWith(remoteTitle)))
                metadataScore += 350;
        }
        const auto remoteAuthors = collectAuthors(book);
        if (authorMatches(remoteAuthors, query.authors))
            metadataScore += 300;

        if (!localStem.isEmpty()) {
            const auto ebookStem =
                    normalizeText(QFileInfo(ebookObj.value(QStringLiteral("filepath")).toString())
                                          .completeBaseName());
            const auto readaloudStem = normalizeText(
                    QFileInfo(readaloudObj.value(QStringLiteral("filepath")).toString())
                            .completeBaseName());
            if ((!ebookStem.isEmpty() && ebookStem == localStem)
                || (!readaloudStem.isEmpty() && readaloudStem == localStem))
                metadataScore += 250;
        }

        if (identifierScore == 0 && metadataScore < 600)
            continue;
        if (query.hasMediaOverlays && hasReadaloud)
            metadataScore += 20;
        else if (!query.hasMediaOverlays && hasEbook)
            metadataScore += 10;

        const auto score = std::make_pair(identifierScore, metadataScore);
        if (score == bestScore && uuid != best.bookUuid) {
            best.found = false;
            best.ambiguous = true;
        } else if (score > bestScore) {
            bestScore = score;
            best.found = true;
            best.ambiguous = false;
            best.bookUuid = uuid;
            best.format = hasReadaloud && (query.hasMediaOverlays || !hasEbook)
                    ? QStringLiteral("readaloud")
                    : QStringLiteral("ebook");
        }
    }
    return best;
}

QString extractCrengineXPointer(const QJsonArray &references)
{
    for (const auto &entry : references) {
        const auto ref = entry.toString().trimmed();
        const int idx = ref.indexOf(QStringLiteral("#crengine("));
        if (idx < 0 || !ref.endsWith(QLatin1Char(')')))
            continue;
        const int start = idx + 10;
        const int length = ref.size() - 1 - start;
        if (length > 0 && length <= 4096 && ref.at(start) == QLatin1Char('/'))
            return ref.mid(start, length);
    }
    return {};
}

bool sameXPointer(const QString &left, const QString &right)
{
    if (left == right)
        return true;
    return !left.isEmpty() && normalizeXPointer(left) == normalizeXPointer(right);
}

QJsonObject buildProgressPayload(const Progress &progress, const QString &title,
                                 const QString &deviceId, const QString &deviceName)
{
    QJsonObject object;
    const auto cleanTitle = title.trimmed();
    if (!cleanTitle.isEmpty())
        object.insert(QStringLiteral("title"), cleanTitle);
    const auto modified = progress.modifiedMilliseconds > 0
            ? QDateTime::fromMSecsSinceEpoch(progress.modifiedMilliseconds).toUTC()
            : QDateTime::currentDateTimeUtc();
    object.insert(QStringLiteral("modified"),
                  modified.toString(QStringLiteral("yyyy-MM-ddTHH:mm:ss.zzz'Z'")));
    object.insert(QStringLiteral("device"),
                  qt::object({
                          { QStringLiteral("id"), deviceUri(deviceId) },
                          { QStringLiteral("name"),
                            deviceName.trimmed().isEmpty() ? QStringLiteral("Kobalt")
                                                           : deviceName.trimmed() },
                  }));
    object.insert(QStringLiteral("progression"), qBound(0.0, progress.percentage, 1.0));
    object.insert(
            QStringLiteral("references"),
            qt::array({ QStringLiteral("/#crengine(") + progress.position + QLatin1Char(')') }));
    return object;
}

bool parseProgressResponse(int status, const QByteArray &bytes, Progress *progress, QString *error,
                           bool *missingBook)
{
    if (missingBook)
        *missingBook = false;
    QJsonParseError parseError;
    const auto document = QJsonDocument::fromJson(bytes, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        if (error)
            *error = strings::get("kosync.invalid_response");
        return false;
    }
    const auto object = document.object();
    if (status == 404) {
        const auto message = object.value(QStringLiteral("message")).toString();
        if (message == QStringLiteral("No progression found")
            || message == QStringLiteral("No position found")) {
            if (progress)
                *progress = {};
            if (error)
                error->clear();
            return true;
        }
        if (missingBook)
            *missingBook =
                    message.contains(QStringLiteral("Could not find book"), Qt::CaseInsensitive);
        if (error)
            *error = strings::get("kosync.route_error");
        return false;
    }
    if (status != 200 && status != 201) {
        if (error)
            *error = strings::get("kosync.http_error");
        return false;
    }

    const auto xpointer =
            extractCrengineXPointer(object.value(QStringLiteral("references")).toArray());
    if (xpointer.isEmpty()) {
        if (error)
            *error = strings::get("storyteller.position_unavailable");
        return false;
    }
    const auto deviceObj = object.value(QStringLiteral("device")).toObject();
    const auto modified =
            QDateTime::fromString(object.value(QStringLiteral("modified")).toString(), Qt::ISODate);

    Progress parsed;
    parsed.position = xpointer;
    parsed.percentage = qBound(0.0, object.value(QStringLiteral("progression")).toDouble(), 1.0);
    parsed.device = deviceObj.value(QStringLiteral("name")).toString();
    parsed.deviceId = deviceObj.value(QStringLiteral("id")).toString();
    parsed.modifiedMilliseconds = modified.isValid() ? modified.toMSecsSinceEpoch() : 0;
    parsed.timestamp = parsed.modifiedMilliseconds / 1000;
    parsed.found = true;
    if (progress)
        *progress = parsed;
    if (error)
        error->clear();
    return true;
}

} // namespace kobalt::kosync::storyteller
