#pragma once
#include "kosync.h"
#include <QByteArray>
#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <QStringList>

namespace kobalt::kosync::storyteller {

inline constexpr const char *systemId = "storyteller";
inline constexpr qint64 maxPublicInfoBytes = 64 * 1024;
inline constexpr qint64 maxBookSearchBytes = 4 * 1024 * 1024;

struct ServerInfo
{
    bool progressSync = false;
    bool progressSyncV3 = false;
};

struct BookQuery
{
    QStringList identifiers;
    QString title;
    QString authors;
    QString filename;
    bool hasMediaOverlays = false;
};

struct BookMatch
{
    bool found = false;
    bool ambiguous = false;
    QString bookUuid;
    QString format;
};

ServerInfo parseServerPublicInfo(const QByteArray &bytes);

bool isApiToken(const QString &password);
QByteArray tokenRequestBody(const QString &usernameOrEmail, const QString &password);
QString parseAccessToken(const QByteArray &bytes);
QByteArray bearerKey(const QString &token);

// Storyteller's v3 ProgressionDocument schema validates device.id with z.url().
QString deviceUri(const QString &deviceId);

QStringList searchQueries(const BookQuery &query);
BookMatch matchBook(const QJsonArray &books, const BookQuery &query);

QString extractCrengineXPointer(const QJsonArray &references);
bool sameXPointer(const QString &left, const QString &right);

QJsonObject buildProgressPayload(const Progress &progress, const QString &title,
                                 const QString &deviceId, const QString &deviceName);

// Returns true when the server replied cleanly with progress or "No progression found".
// Sets *missingBook when the server reports 404 because the book UUID does not exist.
bool parseProgressResponse(int status, const QByteArray &bytes, Progress *progress, QString *error,
                           bool *missingBook = nullptr);

} // namespace kobalt::kosync::storyteller
