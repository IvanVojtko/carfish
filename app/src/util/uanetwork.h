#pragma once

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QNetworkAccessManager>
#include <QNetworkDiskCache>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QMutex>
#include <QRegularExpression>
#include <QQmlNetworkAccessManagerFactory>
#include <QStandardPaths>
#include <QThread>
#include <atomic>
#include <functional>

#include "util/useragent.h"

// OpenStreetMap's tile usage policy requires a valid, identifying User-Agent;
// requests without one are served a "418 / access blocked" placeholder tile
// (seen as a blank/garbage map). QtQuick's Image element gives no way to set
// request headers, so we install this factory on the QML engine to stamp a
// User-Agent on every QML network request (tiles, album art, geocoding, ...).
//
// It also gives each manager a disk cache, and map tiles are served from it
// before the network (PreferCache): the map is drawn at once from the last
// drive instead of re-downloading every tile on each start. A cached tile is
// refetched once it is more than kTileMaxAgeDays past its expiry (at once
// for providers whose terms cap caching at what their HTTP headers say). Live layers
// (traffic) and everything else follow normal HTTP caching.
class UaNetworkAccessManager : public QNetworkAccessManager
{
public:
    static constexpr qint64 kCacheBytes = 300LL * 1024 * 1024;
    // The image loader's cache holds the map tiles: room for long trips.
    static constexpr qint64 kTileCacheBytes = 1024LL * 1024 * 1024;
    static constexpr int kTileMaxAgeDays = 30;

    explicit UaNetworkAccessManager(const QString &cacheDir, qint64 cacheBytes, QObject *parent = nullptr)
        : QNetworkAccessManager(parent)
    {
        auto *cache = new QNetworkDiskCache(this);
        cache->setCacheDirectory(cacheDir);
        cache->setMaximumCacheSize(cacheBytes);
        setCache(cache);
    }

    // The base-map tile URL templates in use ({z}/{x}/{y}, optional {s} and
    // other {...} fields), so tiles from any provider are recognised.
    // graceDays: how long past its expiry a cached tile is still shown
    // without asking the server (0 for providers whose terms cap caching at
    // what their HTTP headers say).
    // One template per variant the provider has: day, night, and both in
    // double resolution.
    static void setTileTemplates(const QStringList &tmpls, int graceDays = kTileMaxAgeDays)
    {
        tileGrace().store(graceDays);
        QStringList res;
        for (const QString &t : tmpls)
            if (!t.isEmpty())
                res << templateRegex(t);
        QMutexLocker lock(&tileMutex());
        tileRegex() = QRegularExpression(QStringLiteral("^(?:") + res.join(QLatin1Char('|')) + QStringLiteral(")$"));
        tileSourceCount().fetch_add(1);
    }

    // How map requests were answered: QtQuick's Image only says "error". Called
    // on the thread that loads them, for each base-map tile of the provider in
    // use and each traffic tile that did not come from the cache. source: which
    // setTileTemplates() call the answer belongs to (tileSource() is the
    // current one). status: the HTTP status, 0 when there was no answer.
    using TileObserver = std::function<void(int source, const QString &host, bool traffic, int status, int error)>;
    static void setTileObserver(const TileObserver &observer)
    {
        QMutexLocker lock(&observerMutex());
        tileObserver() = observer;
    }
    static int tileSource() { return tileSourceCount().load(); }

    // Base-map tiles: the configured template, or ".../z/x/y.png" from a host
    // named like a tile server; never the traffic overlay.
    static bool isMapTile(const QUrl &url)
    {
        if (matchesTemplate(url))
            return true;
        const QString host = url.host();
        return url.path().endsWith(QLatin1String(".png"))
            && host.contains(QLatin1String("tile"))
            && !host.contains(QLatin1String("tomtom"));
    }

private:
    static bool matchesTemplate(const QUrl &url)
    {
        QMutexLocker lock(&tileMutex());
        return tileRegex().isValid() && !tileRegex().pattern().isEmpty()
            && tileRegex().match(url.toString()).hasMatch();
    }
    static void reportAnswer(QNetworkReply *reply, bool traffic, int source)
    {
        // Dropped by the map (it moved on), or never sent.
        if (reply->error() == QNetworkReply::OperationCanceledError
                || reply->attribute(QNetworkRequest::SourceIsFromCacheAttribute).toBool())
            return;
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        QMutexLocker lock(&observerMutex());
        if (tileObserver())
            tileObserver()(source, reply->url().host(), traffic, status, int(reply->error()));
    }
    static QString templateRegex(const QString &tmpl)
    {
        QString re = QRegularExpression::escape(tmpl);
        re.replace(QLatin1String("\\{z\\}"), QLatin1String("\\d+"));
        re.replace(QLatin1String("\\{x\\}"), QLatin1String("\\d+"));
        re.replace(QLatin1String("\\{y\\}"), QLatin1String("\\d+"));
        re.replace(QLatin1String("\\{s\\}"), QLatin1String("[a-z0-9]+"));
        re.replace(QRegularExpression(QStringLiteral("\\\\\\{[a-z0-9_-]*\\\\\\}")), QLatin1String("[^/?&]*"));
        return re;
    }
    static QMutex &tileMutex() { static QMutex m; return m; }
    static QRegularExpression &tileRegex() { static QRegularExpression r; return r; }
    static QMutex &observerMutex() { static QMutex m; return m; }
    static TileObserver &tileObserver() { static TileObserver o; return o; }
    static std::atomic_int &tileSourceCount() { static std::atomic_int n{0}; return n; }
    static std::atomic_int &tileGrace() { static std::atomic_int d{kTileMaxAgeDays}; return d; }

protected:
    QNetworkReply *createRequest(Operation op, const QNetworkRequest &request,
                                 QIODevice *outgoingData = nullptr) override
    {
        QNetworkRequest req(request);
        if (req.header(QNetworkRequest::UserAgentHeader).toString().isEmpty())
            req.setHeader(QNetworkRequest::UserAgentHeader, carfishUserAgent());
        if (op == GetOperation && isMapTile(req.url())) {
            req.setAttribute(QNetworkRequest::CacheSaveControlAttribute, true);
            const QNetworkCacheMetaData meta = cache()->metaData(req.url());
            const bool stale = meta.isValid() && meta.expirationDate().isValid()
                && meta.expirationDate().addDays(tileGrace().load()) < QDateTime::currentDateTimeUtc();
            req.setAttribute(QNetworkRequest::CacheLoadControlAttribute,
                             stale ? QNetworkRequest::PreferNetwork : QNetworkRequest::PreferCache);
        }
        const int source = tileSource();
        const bool traffic = req.url().path().startsWith(QLatin1String("/traffic/map/"));
        const bool watched = op == GetOperation && (traffic || matchesTemplate(req.url()));
        QNetworkReply *reply = QNetworkAccessManager::createRequest(op, req, outgoingData);
        if (watched)
            connect(reply, &QNetworkReply::finished, reply, [reply, traffic, source] {
                reportAnswer(reply, traffic, source);
            });
        return reply;
    }
};

class UaNetworkAccessManagerFactory : public QQmlNetworkAccessManagerFactory
{
public:
    // Called once per thread that loads network resources (the GUI thread for
    // XMLHttpRequest, QtQuick's image reader thread for tiles). A disk cache
    // directory must not be shared between managers, so each gets its own.
    QNetworkAccessManager *create(QObject *parent) override
    {
        QString base = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
        if (base.isEmpty())
            base = QDir::homePath() + QStringLiteral("/.cache/carfish");
        const bool gui = QThread::currentThread() == QCoreApplication::instance()->thread();
        const int n = (gui ? m_gui : m_workers).fetch_add(1);
        QString sub = gui ? QStringLiteral("net-main") : QStringLiteral("net-images");
        if (n > 0)
            sub += QLatin1Char('-') + QString::number(n);
        return new UaNetworkAccessManager(base + QLatin1Char('/') + sub,
                                          gui ? UaNetworkAccessManager::kCacheBytes
                                              : UaNetworkAccessManager::kTileCacheBytes,
                                          parent);
    }

private:
    std::atomic_int m_gui{0};
    std::atomic_int m_workers{0};
};
