#pragma once
#include "feed.h"
#include <QImage>
#include <QNetworkRequest>
#include <QObject>
#include <QString>
#include <QUrl>
#include <memory>
#include <utility>

class QNetworkAccessManager;

namespace kobalt::opds {
// Fetches catalog feeds and downloads EPUB acquisitions into a folder. The
// network manager belongs to the caller and must outlive the client. Feed
// requests use it directly; downloads stream on a worker with the same proxy.
// Results are delivered on the GUI thread.
class Client final : public QObject
{
    Q_OBJECT
public:
    Client(QUrl root, QString username, QString password, QNetworkAccessManager *network,
           QObject *parent = nullptr);
    ~Client() override;

    // Configure a service-managed authorization header before starting requests.
    void setAuthorization(QByteArray header) { authorization = std::move(header); }

    // Requests a feed. The URL may be the root or a link from a feed.
    void fetch(const QUrl &url);
    // Requests a picture. One that cannot be fetched or read is dropped quietly.
    // Returns false for an address that is not requested at all. Every request
    // that was not cancelled ends with imageFinished.
    bool fetchImage(const QUrl &url);
    // Downloads the entry's EPUB into folder. The folder must already exist.
    void download(const Entry &entry, const QString &folder);
    // Cancels pending requests. Results that arrive afterwards are dropped.
    void cancel();

signals:
    void feedLoaded(kobalt::opds::Feed feed);
    void downloaded(QString path);
    void imageLoaded(QImage image);
    void imageFinished();
    void failed(QString message);

private:
    struct DownloadControl;
    QUrl root;
    QByteArray authorization;
    QNetworkAccessManager *network;
    quint64 generation = 0;
    std::shared_ptr<DownloadControl> downloadControl;
    QNetworkRequest request(const QUrl &url) const;
};
} // namespace kobalt::opds
