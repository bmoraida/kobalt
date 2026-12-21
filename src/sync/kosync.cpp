#include "kosync.h"
#include "storyteller.h"
#include "storage/reader_storage.h"
#include "storage/record_writer.h"
#include "support/diagnostics.h"
#include "support/main_thread.h"
#include "support/qt_compat.h"
#include "support/strings.h"
#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QUuid>
#include <QUrlQuery>
#include <algorithm>
#include <atomic>
#include <utility>
#ifdef Q_OS_ANDROID
#  include "platform/api/background_sync.h"
#endif

namespace kobalt::kosync {
namespace {
std::atomic_bool paused{ false };

QJsonObject &accountOverride()
{
    static QJsonObject account;
    return account;
}
} // namespace

void overrideAccount(const QJsonObject &account)
{
    accountOverride() = account;
}

int readingIntervalMilliseconds(const Schedule &schedule)
{
    const int interval = accountOverride().value("interval_ms").toInt();
    return interval > 0 ? interval : scheduleIntervalMilliseconds(schedule);
}

void pauseAutomatic(bool value)
{
    paused = value;
}

bool automaticPaused()
{
    return paused;
}

namespace {
QString message(const char *key)
{
    return strings::get(key);
}

// Every client writes the account through this one writer, so a client that
// opens later reads the account only after earlier writes finished. Never
// destroyed: a queued write can outlive its client.
storage::RecordWriter &accountWriter()
{
    // Label and timestamp updates own different fields. Keep both pending writes.
    static auto *writer = new storage::RecordWriter(storage::RecordWriter::Delivery::All);
    return *writer;
}

bool validDeviceName(const QString &name)
{
    if (name.size() > 128)
        return false;
    for (const auto ch : name)
        if (ch.category() == QChar::Other_Control)
            return false;
    return true;
}

bool validMatching(const QJsonObject &object)
{
    if (!object.contains("match_method"))
        return true;
    const auto method = object.value("match_method").toString();
    return method == "binary" || method == "filename";
}
} // namespace

QUrl serverUrl(const QString &text)
{
    QUrl url(text.trimmed(), QUrl::StrictMode);
    if (!url.isValid() || (url.scheme() != "https" && url.scheme() != "http")
        || url.host().isEmpty() || !url.userInfo().isEmpty() || url.hasQuery() || url.hasFragment())
        return {};
    auto path = url.path();
    while (path.endsWith('/'))
        path.chop(1);
    url.setPath(path);
    return url;
}

namespace {
bool officialServer(const QUrl &url)
{
    return url.scheme() == "https" && url.host() == "sync.koreader.rocks" && url.port(443) == 443
            && url.path().isEmpty();
}

QString systemLabel(const QString &system)
{
    if (system == "koreader")
        return strings::get("kosync.system_koreader");
    if (system == "cwa")
        return strings::get("kosync.system_cwa");
    if (system == "cwng")
        return strings::get("kosync.system_cwng");
    if (system == "grimmory")
        return strings::get("kosync.system_grimmory");
    if (system == "bookorbit")
        return strings::get("kosync.system_bookorbit");
    if (system == "storyteller" || system == "storyteller_v2")
        return strings::get("kosync.system_storyteller");
    return {};
}

bool basicSystem(const QString &system)
{
    return system == "cwa" || system == "cwng";
}

int accountSchema(const QByteArray &key)
{
    if (key.startsWith("Bearer "))
        return storage::bearerSyncAccountSchema;
    return key.startsWith("Basic ") ? storage::basicSyncAccountSchema : 1;
}

bool validBearerKey(const QUrl &url, const QByteArray &key)
{
    // Existing Kindle installations can use a Storyteller server on their LAN.
    return !url.isEmpty() && key.startsWith("Bearer ") && key.size() > 7 && key.size() <= 8192
            && std::all_of(key.constBegin() + 7, key.constEnd(),
                           [](unsigned char ch) { return ch > 0x20 && ch < 0x7f; });
}

QUrl serviceUrl(QUrl server, const QString &path, const QUrlQuery &query = {})
{
    server.setPath(server.path() + path);
    server.setQuery(query);
    return server;
}

bool validBasicKey(const QUrl &url, const QString &username, const QByteArray &key)
{
    if (url.scheme() != "https" || username.contains(':') || key.size() > 8192)
        return false;
    const auto encoded = key.mid(6);
    const auto decoded = QByteArray::fromBase64(encoded);
    const auto user = username.toUtf8() + ':';
    return decoded.toBase64() == encoded && decoded.startsWith(user) && decoded.size() > user.size()
            && !decoded.contains('\r') && !decoded.contains('\n') && !decoded.contains('\0');
}

bool validAccount(const QJsonObject &object, const QUrl &url, const QByteArray &key)
{
    if (object.value("schema").toDouble() != accountSchema(key)
        || (!object.value("server").toString().isEmpty() && url.isEmpty())
        || !object.value("server").isString() || !object.value("username").isString()
        || !object.value("key").isString()
        || (!key.isEmpty()
            && (!(key.startsWith("Basic ")
                          ? validBasicKey(url, object.value("username").toString(), key)
                          : key.startsWith("Bearer ") ? validBearerKey(url, key)
                                                      : detail::hexDigest(key))
                || url.isEmpty() || object.value("username").toString().trimmed().isEmpty()))
        || object.value("device_id").toString().isEmpty() || !object.value("automatic").isBool()
        || (object.contains("device_name")
            && (!object.value("device_name").isString()
                || !validDeviceName(object.value("device_name").toString())))
        || !validMatching(object))
        return false;
    return true;
}
} // namespace

StorytellerCatalog readStorytellerCatalog(const QString &accountPath)
{
    const auto read = storage::readJsonFile(accountPath);
    const auto &object = read.object;
    const auto url = serverUrl(object.value("server").toString());
    const auto key = object.value("key").toString().toLatin1();
    if (read.status != storage::ReadStatus::Ok || !key.startsWith("Bearer ")
        || !validAccount(object, url, key))
        return {};
    return { serviceUrl(url, QStringLiteral("/opds/v1")), key };
}

QString Client::progressDeviceId() const
{
    return key_.startsWith("Bearer ") ? storyteller::deviceUri(deviceId_) : deviceId_;
}

QString Client::serverSystemLabel() const
{
    if (key_.startsWith("Bearer "))
        return systemLabel(QStringLiteral("storyteller"));
    const auto label =
            systemLabel(officialServer(server_) ? QStringLiteral("koreader") : serverSystem_);
    return label.isEmpty() && signedIn() ? strings::get("kosync.system_compatible") : label;
}

QDateTime Client::lastSync() const
{
#ifdef Q_OS_ANDROID
    const QString identity =
            server() + QChar(0) + username_ + QChar(0) + deviceId_ + QChar(0)
            + QString::fromLatin1(
                    QCryptographicHash::hash(key_, QCryptographicHash::Sha256).toHex());
    const auto stamp = platform::backgroundSyncTimestamp(identity);
    if (stamp > 0 && (!lastSync_.isValid() || stamp > lastSync_.toMSecsSinceEpoch()))
        return QDateTime::fromMSecsSinceEpoch(stamp).toUTC();
#endif
    return lastSync_;
}

QJsonObject Client::deferredAccount() const
{
    // Informational last_sync writes do not revoke queued progress. Account
    // identity and policy edits do. Never copy the authentication key to jobs.
    const auto account = qt::object(
            { { "server", server() },
              { "username", username_ },
              { "device_id", deviceId_ },
              { "device_name", deviceName_ },
              { "key_sha256",
                QString::fromLatin1(
                        QCryptographicHash::hash(key_, QCryptographicHash::Sha256).toHex()) },
              { "automatic", automatic_ },
              { "match_method", filenameMatching_ ? "filename" : "binary" },
              { "send_metadata", sendMetadata_ } });
    return qt::object({ { "account_path", accountPath_ }, { "account", account } });
}

Client::Client(QString accountPath, QObject *parent, QNetworkAccessManager *network,
               HostLookup *lookup)
    : QObject(parent), accountPath_(std::move(accountPath)), transport_(*this, network, lookup)
{
    devicePoll_.setSingleShot(true);
    deviceId_ = QUuid::createUuid().toString();
    // Read after any account write that another client queued.
    accountWriter().flush();
    const bool overridden = !accountOverride().isEmpty();
    const auto read = overridden ? storage::JsonRead{ accountOverride(), storage::ReadStatus::Ok }
                                 : storage::readJsonFile(accountPath_);
    if (read.status == storage::ReadStatus::Missing)
        return;
    // A scenario account lives in memory only.
    if (overridden)
        writable_ = false;
    const auto &object = read.object;
    const auto url = serverUrl(object.value("server").toString());
    const auto key = object.value("key").toString().toLatin1();
    if (read.status != storage::ReadStatus::Ok || !validAccount(object, url, key)) {
        writable_ = false;
        storageError_ = message("kosync.storage_error");
        return;
    }
    server_ = url;
    username_ = object.value("username").toString();
    key_ = key;
    serverSystem_ = object.value("server_system").toString();
    deviceId_ = object.value("device_id").toString();
    automatic_ = object.value("automatic").toBool();
    manualExplanation_ = object.value("manual_explanation").toBool(true);
    lastSync_ = QDateTime::fromString(object.value("last_sync").toString(), Qt::ISODate);
    deviceName_ = object.value("device_name").toString().trimmed();
    filenameMatching_ = object.value("match_method").toString() == "filename";
    // Optional, and off when missing or invalid. It does not block writes.
    sendMetadata_ = object.value("send_metadata").toBool(false);
    // The schedule fields are optional. Invalid values use the defaults and
    // do not block writes, because they only tune background syncs.
    const auto minutes = object.value("sync_interval_minutes");
    if (minutes.isDouble() && minutes.toDouble() == double(minutes.toInt())
        && validScheduleMinutes(minutes.toInt()))
        schedule_.minutes = minutes.toInt();
    schedule_.wakeWifi = object.value("wake_wifi").toBool(false);
    schedule_.onOpen = object.value("sync_on_open").toBool(true);
    schedule_.quietOpen = object.value("sync_on_open_quietly").toBool(false);
    schedule_.onSleepWake = object.value("sync_on_sleep_wake").toBool(true);
    schedule_.onClose = object.value("sync_on_close").toBool(true);
    schedule_.autoApplyForward = object.value("auto_apply_forward").toBool(false);
}

Client::~Client() = default;

void Client::cancel()
    devicePoll_.stop();
    devicePoll_.disconnect(this);
{
    transport_.cancel();
}

namespace {
bool writeAccountFile(const QString &path, const QByteArray &bytes)
{
    // Kobo profiles live on FAT, which cannot enforce Unix owner permissions.
    // Private desktop and Android profiles apply them when supported.
    return storage::writeFileAtomically(path, bytes, "kosync-account-write",
                                        QFile::ReadOwner | QFile::WriteOwner);
}

struct Account
{
    QUrl server;
    QString username, deviceId, deviceName;
    QByteArray key;
    bool automatic, filenameMatching, sendMetadata, manualExplanation;
    QDateTime lastSync;
    Schedule schedule;
    QString system;
};

// Runs on the writer thread. Fields the client does not know are kept.
bool writeAccount(const QString &path, const Account &account)
{
    const auto previous = storage::readJsonFile(path);
    if (previous.status != storage::ReadStatus::Missing
        && (previous.status != storage::ReadStatus::Ok
            || previous.object.value("schema").toDouble()
                    != accountSchema(previous.object.value("key").toString().toLatin1())
            || !validMatching(previous.object)))
        return false;
    auto object = previous.object;
    object["schema"] = accountSchema(account.key);
    object["server"] = account.server.toString();
    object["username"] = account.username;
    object["key"] = QString::fromLatin1(account.key);
    if (account.system.isEmpty())
        object.remove("server_system");
    else
        object["server_system"] = account.system;
    object["device_id"] = account.deviceId;
    object["automatic"] = account.automatic;
    object["manual_explanation"] = account.manualExplanation;
    object["match_method"] =
            account.filenameMatching ? QStringLiteral("filename") : QStringLiteral("binary");
    object["send_metadata"] = account.sendMetadata;
    if (account.deviceName.isEmpty())
        object.remove("device_name");
    else
        object["device_name"] = account.deviceName;
    object["sync_interval_minutes"] = account.schedule.minutes;
    object["wake_wifi"] = account.schedule.wakeWifi;
    object["sync_on_open"] = account.schedule.onOpen;
    object["sync_on_open_quietly"] = account.schedule.quietOpen;
    object["sync_on_sleep_wake"] = account.schedule.onSleepWake;
    object["sync_on_close"] = account.schedule.onClose;
    object["auto_apply_forward"] = account.schedule.autoApplyForward;
    if (account.lastSync.isValid())
        object["last_sync"] = account.lastSync.toUTC().toString(Qt::ISODate);
    else
        object.remove("last_sync");
    return writeAccountFile(path, QJsonDocument(object).toJson(QJsonDocument::Compact));
}
} // namespace

bool Client::save(const QUrl &server, const QString &username, const QByteArray &key,
                  bool automatic, const QDateTime &lastSync, const QString &deviceName,
                  bool filenameMatching, bool sendMetadata, bool manualExplanation,
                  const Schedule &schedule, const QString &system)
{
    if (!writable_)
        return false;
    // Known exception: sign-in and account settings wait for their write, so
    // the page can show a storage error and keep the previous values.
    mainthread::AllowBlocking allow("kosync account settings");
    const Account account{ server,           username,     deviceId_,
                           deviceName,       key,          automatic,
                           filenameMatching, sendMetadata, manualExplanation,
                           lastSync,         schedule,     system };
    if (!accountWriter().writeNow(
                [path = accountPath_, account] { return writeAccount(path, account); })) {
        storageError_ = message("kosync.storage_error");
        return false;
    }
    if (server_ != server || key_ != key)
        matchedBook_.clear();
    server_ = server;
    username_ = username;
    key_ = key;
    serverSystem_ = system;
    automatic_ = automatic;
    manualExplanation_ = manualExplanation;
    lastSync_ = lastSync;
    syncTimeDirty_ = false;
    deviceName_ = deviceName;
    filenameMatching_ = filenameMatching;
    sendMetadata_ = sendMetadata;
    schedule_ = schedule;
    storageError_.clear();
    return true;
}

void Client::setDefaultDeviceName(const QString &name)
{
    defaultDeviceName_ = validDeviceName(name) && !name.trimmed().isEmpty()
            ? name.trimmed()
            : QStringLiteral("Kobalt");
}

bool Client::setDeviceName(const QString &name)
{
    if (!validDeviceName(name))
        return false;
    return save(server_, username_, key_, automatic_, lastSync_, name.trimmed(), filenameMatching_,
                sendMetadata_, manualExplanation_, schedule_, serverSystem_);
}

bool Client::setFilenameMatching(bool enabled)
{
    if (busy())
        return false;
    if (enabled == filenameMatching_)
        return true;
    return save(server_, username_, key_, automatic_, {}, deviceName_, enabled, sendMetadata_,
                manualExplanation_, schedule_, serverSystem_);
}

bool Client::setSendMetadata(bool enabled)
{
    if (enabled == sendMetadata_)
        return true;
    return save(server_, username_, key_, automatic_, lastSync_, deviceName_, filenameMatching_,
                enabled, manualExplanation_, schedule_, serverSystem_);
}

bool Client::setAutomatic(bool enabled)
{
    return save(server_, username_, key_, enabled, lastSync_, deviceName_, filenameMatching_,
                sendMetadata_, manualExplanation_, schedule_, serverSystem_);
}

bool Client::setSchedule(const Schedule &schedule)
{
    if (!validScheduleMinutes(schedule.minutes))
        return false;
    return save(server_, username_, key_, automatic_, lastSync_, deviceName_, filenameMatching_,
                sendMetadata_, manualExplanation_, schedule, serverSystem_);
}

bool Client::setManualExplanation(bool enabled)
{
    return save(server_, username_, key_, automatic_, lastSync_, deviceName_, filenameMatching_,
                sendMetadata_, enabled, schedule_, serverSystem_);
}

bool Client::logout()
{
    cancel();
    return save(server_, username_, {}, false, lastSync_, deviceName_, filenameMatching_,
                sendMetadata_, manualExplanation_, schedule_, serverSystem_);
}

bool Client::recordSyncSuccess()
{
    if (!signedIn() || !writable_)
        return false;
    lastSync_ = QDateTime::currentDateTimeUtc();
    syncTimeDirty_ = true;
    return true;
}

std::function<bool()> Client::syncTimeWrite() const
{
    return [path = accountPath_, server = server_, username = username_, key = key_,
            device = deviceId_, stamp = lastSync_, filenameMatching = filenameMatching_] {
        const auto read = storage::readJsonFile(path);
        if (read.status != storage::ReadStatus::Ok)
            return false;
        auto object = read.object;
        // Another client may have changed or removed the account. Never
        // restore old credentials or overwrite its settings just for a date.
        if (object.value("schema").toDouble() != accountSchema(key)
            || object.value("server").toString() != server.toString()
            || object.value("username").toString() != username
            || object.value("key").toString().toLatin1() != key
            || object.value("device_id").toString() != device
            || object.value("match_method").toString("binary")
                    != (filenameMatching ? "filename" : "binary"))
            return false;
        const auto existing =
                QDateTime::fromString(object.value("last_sync").toString(), Qt::ISODate);
        if (existing.isValid() && existing >= stamp)
            return true;
        object["last_sync"] = stamp.toUTC().toString(Qt::ISODate);
        return writeAccountFile(path, QJsonDocument(object).toJson());
    };
}

bool Client::persistSyncTime()
{
    if (!syncTimeDirty_)
        return true;
    const bool saved = accountWriter().writeNow(syncTimeWrite());
    if (saved)
        syncTimeDirty_ = false;
    else
        diagnostic("kosync-sync-time-unsaved", {}, DiagnosticSeverity::Warning);
    return saved;
}

void Client::queueSyncTime()
{
    if (!syncTimeDirty_)
        return;
    accountWriter().post(syncTimeWrite(), [](bool saved) {
        if (!saved)
            diagnostic("kosync-sync-time-unsaved", {}, DiagnosticSeverity::Warning);
    });
}

QString loginError(const QString &server, const QString &username, const QString &password)
{
    if (serverUrl(server).isEmpty())
        return message("kosync.invalid_server");
    if (username.trimmed().isEmpty() || username.contains('\r') || username.contains('\n')
        || username.contains(QChar::Null) || username.size() > 256)
        return message("kosync.invalid_username");
    if (password.isEmpty())
        return message("kosync.missing_password");
    return {};
}

void Client::login(const QString &server, const QString &username, const QString &password,
                   Done done, ServerDetected detected)
{
    const auto error = loginError(server, username, password);
    if (!error.isEmpty()) {
        done(error);
        return;
    }
    if (busy()) {
        done(message("kosync.busy"));
        return;
    }
    transport_.cancelProbe();
    const auto url = serverUrl(server);
    if (officialServer(url) || !detected) {
        const auto system = officialServer(url) ? QStringLiteral("koreader") : QString();
        if (detected)
            detected(systemLabel(system));
        loginAt(url, system, username, password, std::move(done));
        return;
    }

    transport_.discoverServer(url,
                              [this, username, password, done, detected](const QUrl &resolved,
                                                                         const QString &system) {
                                  detected(systemLabel(system));
                                  loginAt(resolved, system, username, password, done);
                              });
struct Client::DeviceLogin
{
    QUrl url;
    QByteArray body;
    QElapsedTimer elapsed;
    int expiresMs = 0;
    int intervalMs = 0;
    Done done;
};

void Client::loginWithDevice(const QString &server, DeviceChallenge challenge, Done done)
{
    const auto url = serverUrl(server);
    if (url.isEmpty() || officialServer(url)) {
        done(message("storyteller.qr_server_required"));
        return;
    }
    if (busy()) {
        done(message("kosync.busy"));
        return;
    }
    transport_.cancelProbe();
    transport_.discoverServer(
            url, [this, challenge, done](const QUrl &base, const QString &system) {
                if (system != "storyteller") {
                    done(message(system == "storyteller_v2" ? "storyteller.v3_required"
                                                            : "storyteller.qr_server_required"));
                    return;
                }
                const auto origin =
                        base.toEncoded(QUrl::RemovePath | QUrl::RemoveQuery | QUrl::RemoveFragment);
                transport_.requestStoryteller(
                        serviceUrl(base, "/api/v2/device/start"), {}, "{}", "application/json",
                        storyteller::maxPublicInfoBytes,
                        [this, base, origin, challenge, done](int status, const QByteArray &bytes,
                                                              const QString &error) {
                            const auto object = QJsonDocument::fromJson(bytes).object();
                            const auto device = object.value("device_code").toString();
                            const auto code = object.value("user_code").toString();
                            const QUrl verification(object.value("verification_uri").toString());
                            static const QRegularExpression deviceCode(
                                    QStringLiteral("\\A[A-Za-z0-9_-]{1,256}\\z"));
                            static const QRegularExpression userCode(
                                    QStringLiteral("\\A[A-Za-z0-9 -]{1,32}\\z"));
                            const int seconds = object.value("expires_in").toInt(600);
                            if (!error.isEmpty() || status != 200
                                || !deviceCode.match(device).hasMatch()
                                || !userCode.match(code).hasMatch()
                                || !verification.path().startsWith('/') || seconds < 1
                                || seconds > 1800) {
                                done(!error.isEmpty() ? error : message("kosync.invalid_response"));
                                return;
                            }
                            auto login = std::make_shared<DeviceLogin>();
                            login->url = base;
                            login->body = QJsonDocument(qt::object({ { "device_code", device } }))
                                                  .toJson(QJsonDocument::Compact);
                            login->intervalMs =
                                    1000 * qBound(1, object.value("interval").toInt(5), 1800);
                            login->expiresMs = seconds * 1000;
                            login->elapsed.start();
                            login->done = done;
                            // The server can report an internal hostname behind a proxy. Keep the
                            // request on the selected server and retain its configured path prefix.
                            const auto path = verification.path();
                            auto manual = base;
                            manual.setPath(path.startsWith(base.path() + '/') ? path
                                                                              : base.path() + path);
                            manual.setQuery(verification.query(QUrl::FullyEncoded),
                                            QUrl::StrictMode);
                            const auto qr = serviceUrl(base, "/api/v2/device/qr/" + device);
                            transport_.requestStoryteller(
                                    qr, {}, {}, {}, 64 * 1024,
                                    [this, login, challenge, manual, code](int qrStatus,
                                                                           const QByteArray &svg,
                                                                           const QString &qrError) {
                                        connect(&devicePoll_, &QTimer::timeout, this,
                                                [this, login] { pollDeviceLogin(login); });
                                        devicePoll_.start(qMin(
                                                login->intervalMs,
                                                qMax(0,
                                                     login->expiresMs
                                                             - int(login->elapsed.elapsed()))));
                                        challenge(manual.toString(QUrl::FullyEncoded), code,
                                                  qrStatus == 200 && qrError.isEmpty()
                                                          ? svg
                                                          : QByteArray());
                                    },
                                    origin);
                        },
                        origin);
            });
}

void Client::pollDeviceLogin(const std::shared_ptr<DeviceLogin> &login)
{
    const auto finish = [this, login](const QString &error) {
        devicePoll_.disconnect(this);
        login->done(error);
    };
    if (login->elapsed.elapsed() >= login->expiresMs) {
        finish(message("storyteller.qr_expired"));
        return;
    }
    transport_.requestStoryteller(
            serviceUrl(login->url, "/api/v2/device/token"), {}, login->body, "application/json",
            storyteller::maxPublicInfoBytes,
            [this, login, finish](int status, const QByteArray &bytes, const QString &error) {
                const auto reason =
                        QJsonDocument::fromJson(bytes).object().value("error").toString();
                if (status == 400 && (reason == "authorization_pending" || reason == "slow_down")) {
                    if (reason == "slow_down")
                        login->intervalMs += 5000;
                    devicePoll_.start(
                            qMin(login->intervalMs,
                                 qMax(0, login->expiresMs - int(login->elapsed.elapsed()))));
                    return;
                }
                if (status == 400 && reason == "expired_token") {
                    finish(message("storyteller.qr_expired"));
                    return;
                }
                if (status == 400 && reason == "access_denied") {
                    finish(message("storyteller.qr_denied"));
                    return;
                }
                const auto key = storyteller::bearerKey(storyteller::parseAccessToken(bytes));
                if (status != 200 || !error.isEmpty() || !validBearerKey(login->url, key)) {
                    finish(error.isEmpty() ? message("kosync.invalid_response") : error);
                    return;
                }
                transport_.requestStoryteller(
                        serviceUrl(login->url, "/api/v2/user"), key, {}, {},
                        storyteller::maxPublicInfoBytes,
                        [this, login, finish, key](int status, const QByteArray &bytes,
                                                   const QString &error) {
                            const auto user = QJsonDocument::fromJson(bytes).object();
                            const auto username = user.value("username").toString().trimmed();
                            if (status != 200 || !error.isEmpty() || username.isEmpty()) {
                                finish(error.isEmpty() ? message("kosync.invalid_response")
                                                       : error);
                                return;
                            }
                            const auto permissions = user.value("permissions").toObject();
                            if (!permissions.value("bookList").toBool()
                                || !permissions.value("bookRead").toBool()) {
                                finish(message("storyteller.token_missing_permission"));
                                return;
                            }
                            const auto last = login->url == server_ && username == username_
                                    ? lastSync_
                                    : QDateTime{};
                            finish(save(login->url, username, key, true, last, deviceName_, false,
                                        sendMetadata_, manualExplanation_, schedule_,
                                        QStringLiteral("storyteller"))
                                           ? QString()
                                           : message("kosync.storage_error"));
                        });
            });
}

}

void Client::detectSavedServer(ServerDetected detected)
{
    if (!signedIn() || !writable_ || officialServer(server_) || !serverSystem_.isEmpty())
        return;
    transport_.discoverSavedServer(server_, [this, detected](const QString &system) {
        if (system.isEmpty())
            return;
        serverSystem_ = system;
        queueServerSystem();
        if (detected)
            detected(serverSystemLabel());
    });
}

void Client::queueServerSystem()
{
    // The probe only adds a label. Keep concurrent preference saves and never
    // change the saved endpoint or credential based on a public page.
    accountWriter().tryPost([path = accountPath_, server = server_, username = username_,
                             key = key_, device = deviceId_, system = serverSystem_] {
        const auto read = storage::readJsonFile(path);
        auto object = read.object;
        const auto savedServer = serverUrl(object.value("server").toString());
        if (read.status != storage::ReadStatus::Ok || savedServer != server
            || !validAccount(object, savedServer, key)
            || object.value("username").toString() != username
            || object.value("key").toString().toLatin1() != key
            || object.value("device_id").toString() != device
            || !object.value("server_system").toString().isEmpty())
            return true;
        object["server_system"] = system;
        const auto bytes = QJsonDocument(object).toJson(QJsonDocument::Compact);
        return bytes.size() <= storage::maxJsonBytes && writeAccountFile(path, bytes);
    });
}

void Client::loginAt(const QUrl &url, const QString &system, const QString &username,
                     const QString &password, Done done)
{
    if (system == "storyteller_v2") {
        done(message("storyteller.v3_required"));
        return;
    }
    if (system == "storyteller") {
        const auto finish = [this, url, system, username, done](const QByteArray &key) {
            if (!validBearerKey(url, key)) {
                done(message("kosync.invalid_response"));
                return;
            }
            done(save(url, username.trimmed(), key, true,
                      url == server_ && username.trimmed() == username_ ? lastSync_ : QDateTime{},
                      deviceName_, false, sendMetadata_, manualExplanation_, schedule_, system)
                         ? QString()
                         : message("kosync.storage_error"));
        };
        if (storyteller::isApiToken(password)) {
            const auto key = storyteller::bearerKey(password);
            if (!validBearerKey(url, key)) {
                done(message("kosync.basic_invalid_credentials"));
                return;
            }
            QUrlQuery query;
            query.addQueryItem(QStringLiteral("limit"), QStringLiteral("1"));
            transport_.requestStoryteller(
                    serviceUrl(url, QStringLiteral("/api/v2/books"), query), key, {}, {},
                    storyteller::maxBookSearchBytes,
                    [done, finish, key](int status, const QByteArray &bytes, const QString &error) {
                        if (status == 403)
                            done(message("storyteller.token_missing_permission"));
                        else if (!error.isEmpty())
                            done(error);
                        else if (status != 200 || !QJsonDocument::fromJson(bytes).isArray())
                            done(message("kosync.invalid_response"));
                        else
                            finish(key);
                    });
        } else {
            transport_.requestStoryteller(
                    serviceUrl(url, QStringLiteral("/api/v2/token")), {},
                    storyteller::tokenRequestBody(username, password),
                    "application/x-www-form-urlencoded", storage::maxJsonBytes,
                    [done, finish](int status, const QByteArray &bytes, const QString &error) {
                        if (!error.isEmpty())
                            done(error);
                        else if (status != 200 && status != 201)
                            done(message("kosync.invalid_response"));
                        else
                            finish(storyteller::bearerKey(storyteller::parseAccessToken(bytes)));
                    });
        }
        return;
    }
    QByteArray key;
    if (basicSystem(system)) {
        if (url.scheme() != "https") {
            done(message("kosync.basic_https_required"));
            return;
        }
        key = "Basic " + (username.toUtf8() + ':' + password.toUtf8()).toBase64();
        if (!validBasicKey(url, username, key)) {
            done(message("kosync.basic_invalid_credentials"));
            return;
        }
    } else {
        key = QCryptographicHash::hash(password.toUtf8(), QCryptographicHash::Md5).toHex();
    }
    transport_.request(
            "GET", "/users/auth", url, username, key, {},
            [this, url, system, username, key, done](int status, QJsonObject object,
                                                     QString error) {
                // KOReader accepts HTTP 200 here. Grimmory names the user
                // instead of returning the reference server's authorized field.
                const bool authorized = object.value("authorized").toString() == "OK"
                        || (object.size() == 1 && object.value("username").isString()
                            && object.value("username").toString() == username);
                if (error.isEmpty() && (status != 200 || !authorized))
                    error = detail::failure("kosync.invalid_response", "sign-in",
                                            qt::object({ { "stage", "authorization" },
                                                         { "http_status", status } }));
                if (error.isEmpty()
                    && !save(url, username, key, true,
                             url == server_ && username == username_ ? lastSync_ : QDateTime{},
                             deviceName_, filenameMatching_, sendMetadata_, manualExplanation_,
                             schedule_, system))
                    error = message("kosync.storage_error");
                done(error);
            });
}

void Client::pull(const QByteArray &document, std::function<void(Progress, QString)> done,
                  bool retryTransient)
{
    pull(document, Metadata{}, std::move(done), retryTransient);
}

void Client::pull(const QByteArray &document, const Metadata &metadata,
                  std::function<void(Progress, QString)> done, bool retryTransient)
{
    if (!signedIn() || !detail::hexDigest(document)) {
        done({}, message("kosync.unavailable"));
        return;
    }
    if (key_.startsWith("Bearer ")) {
        findStorytellerBook(document, metadata, [this, done](const QString &error) {
            if (!error.isEmpty()) {
                done({}, error);
                return;
            }
            transport_.requestStoryteller(
                    storytellerProgressUrl(), key_, {}, {}, storage::maxJsonBytes,
                    [this, done](int status, const QByteArray &bytes, QString error) {
                        Progress progress;
                        bool missing = false;
                        if (error.isEmpty())
                            storyteller::parseProgressResponse(status, bytes, &progress, &error,
                                                               &missing);
                        if (missing)
                            matchedBook_.clear();
                        done(progress, error);
                    });
        });
        return;
    }
    transport_.request(
            "GET", "/syncs/progress/" + QString::fromLatin1(document), server_, username_, key_, {},
            [done](int, QJsonObject object, QString error) {
                Progress progress;
                if (error.isEmpty() && !parseProgress(object, &progress)) {
                    diagnostic("kosync-response-invalid", qt::object({ { "stage", "progress" } }));
                    error = detail::failure("kosync.invalid_response", "read-position",
                                            qt::object({ { "stage", "progress" } }));
                }
                done(progress, error);
            },
            retryTransient);
}

void Client::push(const QByteArray &document, const Progress &progress, const Metadata &metadata,
                  Done done)
{
    if (!signedIn() || !detail::hexDigest(document) || !detail::validUpload(progress)) {
        done(message("kosync.unavailable"));
        return;
    }
    if (key_.startsWith("Bearer ")) {
        // The coordinator must read this same book before it can upload.
        if (matchedDocument_ != document || matchedBook_.isEmpty()) {
            done(message("storyteller.book_not_found"));
            return;
        }
        const auto body = storyteller::buildProgressPayload(progress, metadata.title, deviceId_,
                                                            deviceName());
        transport_.requestStoryteller(
                storytellerProgressUrl(), key_, QJsonDocument(body).toJson(QJsonDocument::Compact),
                "application/json", storage::maxJsonBytes,
                [this, done](int status, const QByteArray &bytes, QString error) {
                    if (status == 409)
                        error = message("storyteller.conflict");
                    else if (error.isEmpty()) {
                        Progress saved;
                        bool missing = false;
                        storyteller::parseProgressResponse(status, bytes, &saved, &error, &missing);
                        if (missing)
                            matchedBook_.clear();
                        if (error.isEmpty() && !saved.found)
                            error = message("kosync.invalid_response");
                    }
                    done(error);
                });
        return;
    }
    const auto object = detail::encodeProgress(document, progress, deviceName(), deviceId_,
                                               sendMetadata_ ? &metadata : nullptr);
    transport_.request(
            "PUT", "/syncs/progress", server_, username_, key_, object,
            [done, document](int status, QJsonObject response, QString error) {
                const bool acknowledged = detail::acknowledgesProgress(response, document);
                if (error.isEmpty() && (status != 200 || !acknowledged))
                    error = detail::failure("kosync.invalid_response", "upload-position",
                                            qt::object({ { "stage", "upload-acknowledgement" },
                                                         { "http_status", status } }));
                done(error);
            });
}

QUrl Client::storytellerProgressUrl() const
{
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("format"), matchedFormat_);
    return serviceUrl(server_, QStringLiteral("/api/v3/books/%1/progress").arg(matchedBook_),
                      query);
}

void Client::findStorytellerBook(const QByteArray &document, const Metadata &metadata, Done done)
{
    if (document == matchedDocument_ && !matchedBook_.isEmpty()) {
        done({});
        return;
    }
    const storyteller::BookQuery query{ metadata.identifiers, metadata.title, metadata.authors,
                                        metadata.filename, metadata.hasMediaOverlays };
    searchStorytellerBook(document, metadata, storyteller::searchQueries(query), 0,
                          std::move(done));
}

void Client::searchStorytellerBook(const QByteArray &document, const Metadata &metadata,
                                   const QStringList &terms, int index, Done done)
{
    if (index >= terms.size()) {
        done(message("storyteller.book_not_found"));
        return;
    }
    QUrlQuery query;
    if (!terms.at(index).isEmpty())
        query.addQueryItem(QStringLiteral("search"), terms.at(index));
    query.addQueryItem(QStringLiteral("limit"), QStringLiteral("50"));
    transport_.requestStoryteller(
            serviceUrl(server_, QStringLiteral("/api/v2/books"), query), key_, {}, {},
            storyteller::maxBookSearchBytes,
            [this, document, metadata, terms, index, done](int status, const QByteArray &bytes,
                                                           QString error) {
                if (!error.isEmpty()) {
                    done(error);
                    return;
                }
                const auto result = QJsonDocument::fromJson(bytes);
                if (status != 200 || !result.isArray()) {
                    done(message("kosync.invalid_response"));
                    return;
                }
                const auto match = storyteller::matchBook(result.array(),
                                                          { metadata.identifiers, metadata.title,
                                                            metadata.authors, metadata.filename,
                                                            metadata.hasMediaOverlays });
                if (match.ambiguous) {
                    done(message("storyteller.book_ambiguous"));
                    return;
                }
                if (!match.found) {
                    searchStorytellerBook(document, metadata, terms, index + 1, done);
                    return;
                }
                matchedDocument_ = document;
                matchedBook_ = match.bookUuid;
                matchedFormat_ = match.format;
                done({});
            });
}
} // namespace kobalt::kosync
