#include "tilestore.h"

#include "util/useragent.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSaveFile>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QUrl>
#include <QUrlQuery>

#include <cmath>

// Every area starts at this zoom, so the map has something to show however
// far the driver zooms out.
static constexpr int kMinZoom = 4;
// Downloads leave this much of the phone's storage free.
static constexpr qint64 kKeepFreeBytes = 200LL * 1024 * 1024;
// How many coarser levels the map may fall back on.
static constexpr int kMaxFallback = 6;

// Typical size of one street-map tile per zoom level (bytes): detailed town
// tiles weigh more, the mostly empty tiles of high zoom levels far less.
static qint64 typicalTileBytes(int z)
{
    static const int kb10[] = { 250, 250, 250, 250, 250, 250, 250, 250, 250, 250, // 0-9
                                220, 200, 180, 140, 100, 70, 50, 35, 25, 20 };     // 10-19
    return qint64(kb10[qBound(0, z, 19)]) * 100;
}

QString TileStore::userAgent()
{
    return carfishUserAgent();
}

QString TileStore::sizeText(qint64 bytes)
{
    const double mb = bytes / (1024.0 * 1024.0);
    if (bytes <= 0)
        return tr("%1 MB").arg(0);
    if (mb < 1.0)
        return tr("%1 KB").arg(qMax<qint64>(1, bytes / 1024));
    if (mb < 1000.0)
        return tr("%1 MB").arg(qRound(mb));
    return tr("%1 GB").arg(QString::number(mb / 1024.0, 'f', 1));
}

TileStore::TileStore(QObject *parent)
    : QObject(parent)
    , m_net(new QNetworkAccessManager(this))
{
    QString base = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    if (base.isEmpty())
        base = QDir::homePath() + QStringLiteral("/.local/share");
    m_root = base + QStringLiteral("/carfish/tiles");

    m_saveTimer.setInterval(15000);
    connect(&m_saveTimer, &QTimer::timeout, this, [this] { save(); });
    m_notifyTimer.setSingleShot(true);
    m_notifyTimer.setInterval(400);
    connect(&m_notifyTimer, &QTimer::timeout, this, [this] { emit regionsChanged(); });
    // Tiles arriving during a download reach the map every few seconds.
    m_bumpTimer.setInterval(5000);
    connect(&m_bumpTimer, &QTimer::timeout, this, [this] {
        if (m_newTiles)
            bump();
    });
    load();
}

TileStore::~TileStore()
{
    if (!m_activeId.isEmpty()) {
        if (Region *r = region(m_activeId))
            r->state = QStringLiteral("paused");
        abortReplies();
        save();
    }
    if (m_searchReply) {
        m_searchReply->disconnect(this);
        m_searchReply->abort();
    }
}

TileStore::Region *TileStore::region(const QString &id)
{
    if (id.isEmpty())
        return nullptr;
    for (Region &r : m_regions) {
        if (r.id == id)
            return &r;
    }
    return nullptr;
}

qint64 TileStore::setBytes(const QString &set) const
{
    qint64 bytes = 0;
    for (const Region &r : m_regions) {
        if (r.set == set && r.state != QLatin1String("deleting"))
            bytes += r.bytes;
    }
    return bytes;
}

QString TileStore::tilePath(const QString &set, int z, int x, int y) const
{
    return m_root + QLatin1Char('/') + set + QLatin1Char('/') + QString::number(z)
         + QLatin1Char('/') + QString::number(x) + QLatin1Char('/') + QString::number(y)
         + QLatin1String(".tile");
}

void TileStore::scanZooms()
{
    m_zoomMask = 0;
    if (m_source.set.isEmpty())
        return;
    const QStringList dirs = QDir(m_root + QLatin1Char('/') + m_source.set)
                                 .entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString &d : dirs) {
        bool ok = false;
        const int z = d.toInt(&ok);
        if (ok && z >= 0 && z < 32)
            m_zoomMask |= 1u << z;
    }
}

void TileStore::bump()
{
    m_newTiles = false;
    ++m_revision;
    emit revisionChanged();
}

void TileStore::touchRegions()
{
    if (!m_notifyTimer.isActive())
        m_notifyTimer.start();
}

void TileStore::setSource(const Source &source)
{
    const bool setChanged = source.set != m_source.set;
    m_source = source;
    if (setChanged) {
        // A download can only go on from the server it started on.
        if (!m_activeId.isEmpty())
            stopActive(QStringLiteral("paused"));
        for (Region &r : m_regions) {
            if (r.state == QLatin1String("queued") && r.set != m_source.set)
                r.state = QStringLiteral("paused");
        }
        scanZooms();
        bump();
        emit regionsChanged();
    }
    emit sourceChanged();
}

QString TileStore::lookup(int z, int x, int y) const
{
    if (!hasZoom(z))
        return QString();
    const QString path = tilePath(m_source.set, z, x, y);
    return QFile::exists(path) ? QUrl::fromLocalFile(path).toString() : QString();
}

int TileStore::ancestor(int z, int x, int y) const
{
    if (m_zoomMask == 0)
        return -1;
    for (int d = 1; d <= kMaxFallback && z - d >= 0; ++d) {
        if (hasZoom(z - d) && QFile::exists(tilePath(m_source.set, z - d, x >> d, y >> d)))
            return z - d;
    }
    return -1;
}

// --- the list of areas -------------------------------------------------

static QString detailTitle(int maxZoom)
{
    if (maxZoom >= 17)
        return TileStore::tr("Full detail");
    if (maxZoom >= 16)
        return TileStore::tr("Streets");
    if (maxZoom >= 14)
        return TileStore::tr("Roads");
    return TileStore::tr("Overview");
}

QVariantList TileStore::regions() const
{
    QVariantList out;
    for (const Region &r : m_regions) {
        QVariantMap m;
        m[QStringLiteral("id")] = r.id;
        m[QStringLiteral("name")] = r.name;
        m[QStringLiteral("provider")] = r.provider;
        m[QStringLiteral("detail")] = detailTitle(r.maxZoom);
        m[QStringLiteral("tiles")] = double(r.total);
        m[QStringLiteral("done")] = double(r.done);
        m[QStringLiteral("progress")] = r.total > 0 ? qMin(1.0, double(r.done) / double(r.total)) : 0.0;
        m[QStringLiteral("size")] = sizeText(r.bytes);
        m[QStringLiteral("state")] = r.state;
        m[QStringLiteral("error")] = r.error;
        m[QStringLiteral("current")] = r.set == m_source.set;
        out.append(m);
    }
    return out;
}

bool TileStore::busy() const
{
    return !m_activeId.isEmpty() || !m_deletingId.isEmpty();
}

QString TileStore::summary() const
{
    int n = 0;
    qint64 bytes = 0;
    for (const Region &r : m_regions) {
        if (r.state == QLatin1String("deleting"))
            continue;
        ++n;
        bytes += r.bytes;
    }
    if (n == 0)
        return QString();
    return (n == 1 ? tr("1 area") : tr("%1 areas").arg(n)) + QStringLiteral(", ") + sizeText(bytes);
}

void TileStore::load()
{
    QFile f(m_root + QStringLiteral("/regions.json"));
    if (!f.open(QIODevice::ReadOnly))
        return;
    const QJsonObject doc = QJsonDocument::fromJson(f.readAll()).object();
    const QJsonObject ratios = doc.value(QStringLiteral("sizeRatios")).toObject();
    for (auto it = ratios.begin(); it != ratios.end(); ++it)
        m_sizeRatio.insert(it.key(), it.value().toDouble(1.0));
    const QJsonArray arr = doc.value(QStringLiteral("regions")).toArray();
    for (const QJsonValue &v : arr) {
        const QJsonObject o = v.toObject();
        Region r;
        r.id = o.value(QStringLiteral("id")).toString();
        r.name = o.value(QStringLiteral("name")).toString();
        r.set = o.value(QStringLiteral("set")).toString();
        r.provider = o.value(QStringLiteral("provider")).toString();
        r.minZoom = o.value(QStringLiteral("minZoom")).toInt();
        r.maxZoom = o.value(QStringLiteral("maxZoom")).toInt();
        r.total = qint64(o.value(QStringLiteral("total")).toDouble());
        r.done = qint64(o.value(QStringLiteral("done")).toDouble());
        r.bytes = qint64(o.value(QStringLiteral("bytes")).toDouble());
        r.state = o.value(QStringLiteral("state")).toString();
        r.error = o.value(QStringLiteral("error")).toString();
        r.refreshFrom = qint64(o.value(QStringLiteral("refreshFrom")).toDouble());
        const QJsonArray rings = o.value(QStringLiteral("rings")).toArray();
        for (const QJsonValue &rv : rings) {
            QVector<QPointF> ring;
            const QJsonArray pts = rv.toArray();
            ring.reserve(pts.size());
            for (const QJsonValue &pv : pts) {
                const QJsonArray p = pv.toArray();
                ring.append(QPointF(p.at(0).toDouble(), p.at(1).toDouble()));
            }
            r.area.addRing(ring);
        }
        if (r.id.isEmpty() || r.set.isEmpty() || r.area.isEmpty())
            continue;
        // Nothing downloads on its own after a restart: it may be on mobile data.
        if (r.state == QLatin1String("downloading") || r.state == QLatin1String("queued"))
            r.state = QStringLiteral("paused");
        m_regions.append(r);
        if (r.state == QLatin1String("deleting"))
            scheduleDelete();
    }
}

void TileStore::save()
{
    QJsonArray arr;
    for (const Region &r : m_regions) {
        QJsonObject o;
        o[QStringLiteral("id")] = r.id;
        o[QStringLiteral("name")] = r.name;
        o[QStringLiteral("set")] = r.set;
        o[QStringLiteral("provider")] = r.provider;
        o[QStringLiteral("minZoom")] = r.minZoom;
        o[QStringLiteral("maxZoom")] = r.maxZoom;
        o[QStringLiteral("total")] = double(r.total);
        o[QStringLiteral("done")] = double(r.done);
        o[QStringLiteral("bytes")] = double(r.bytes);
        o[QStringLiteral("state")] = r.state;
        o[QStringLiteral("error")] = r.error;
        o[QStringLiteral("refreshFrom")] = double(r.refreshFrom);
        QJsonArray rings;
        for (const QVector<QPointF> &ring : r.area.rings()) {
            QJsonArray pts;
            for (const QPointF &p : ring)
                pts.append(QJsonArray { p.x(), p.y() });
            rings.append(pts);
        }
        o[QStringLiteral("rings")] = rings;
        arr.append(o);
    }
    QJsonObject ratios;
    for (auto it = m_sizeRatio.constBegin(); it != m_sizeRatio.constEnd(); ++it)
        ratios[it.key()] = it.value();
    QJsonObject doc;
    doc[QStringLiteral("regions")] = arr;
    doc[QStringLiteral("sizeRatios")] = ratios;
    QDir().mkpath(m_root);
    QSaveFile f(m_root + QStringLiteral("/regions.json"));
    if (f.open(QIODevice::WriteOnly)) {
        f.write(QJsonDocument(doc).toJson(QJsonDocument::Compact));
        f.commit();
    }
}

// --- downloading -------------------------------------------------------

void TileStore::download(int index, int maxZoom)
{
    if (index < 0 || index >= m_found.size() || !downloadAllowed())
        return;
    const Found &f = m_found.at(index);
    Region r;
    r.id = QString::number(QDateTime::currentMSecsSinceEpoch(), 36);
    r.name = f.name;
    r.set = m_source.set;
    r.provider = m_source.name;
    r.maxZoom = qMin(maxZoom, m_source.maxZoom);
    r.minZoom = qMin(kMinZoom, r.maxZoom);
    r.area = f.area;
    r.total = r.area.countTiles(r.minZoom, r.maxZoom);
    if (r.total <= 0 || (m_source.bulkLimit > 0 && r.total > m_source.bulkLimit))
        return;
    r.state = QStringLiteral("queued");
    m_regions.prepend(r);
    emit log(QStringLiteral("offline map: %1 tiles queued from %2 (zoom %3-%4)")
                 .arg(r.total).arg(r.provider).arg(r.minZoom).arg(r.maxZoom));
    save();
    emit regionsChanged();
    startNext();
}

void TileStore::pause(const QString &id)
{
    Region *r = region(id);
    if (!r)
        return;
    if (id == m_activeId) {
        stopActive(QStringLiteral("paused"));
    } else if (r->state == QLatin1String("queued")) {
        r->state = QStringLiteral("paused");
        save();
        emit regionsChanged();
    }
}

void TileStore::resume(const QString &id)
{
    Region *r = region(id);
    if (!r || id == m_activeId || r->state == QLatin1String("deleting")
            || r->state == QLatin1String("complete"))
        return;
    if (r->set != m_source.set || !downloadAllowed()) {
        r->state = QStringLiteral("paused");
        r->error = tr("Choose %1 as the map to go on with this download.").arg(r->provider);
    } else {
        r->state = QStringLiteral("queued");
        r->error.clear();
    }
    save();
    emit regionsChanged();
    startNext();
}

void TileStore::refresh(const QString &id)
{
    if (id == m_activeId)
        stopActive(QStringLiteral("paused"));
    Region *r = region(id);
    if (!r || r->state == QLatin1String("deleting"))
        return;
    r->refreshFrom = QDateTime::currentMSecsSinceEpoch();
    r->state = QStringLiteral("paused");
    resume(id);
}

void TileStore::startNext()
{
    if (!m_activeId.isEmpty())
        return;
    for (Region &r : m_regions) {
        if (r.state != QLatin1String("queued") || r.set != m_source.set)
            continue;
        m_activeId = r.id;
        r.state = QStringLiteral("downloading");
        r.error.clear();
        // Counted afresh: tiles already on the phone are skipped as the walk
        // passes them.
        r.done = 0;
        r.bytes = 0;
        m_walker = TileWalker(r.area, r.minZoom, r.maxZoom);
        m_retry.clear();
        m_failStreak = 0;
        m_holdUntil = 0;
        m_saveTimer.start();
        m_bumpTimer.start();
        emit regionsChanged();
        pump();
        return;
    }
}

// 1 = a tile to fetch, 0 = still skipping stored tiles (call again), -1 = no more.
static constexpr int kScanBudget = 1500;

bool TileStore::nextTile(Tile *tile)
{
    if (!m_retry.isEmpty()) {
        *tile = m_retry.takeLast();
        return true;
    }
    Region *r = region(m_activeId);
    int z, x, y;
    for (int i = 0; r && i < kScanBudget; ++i) {
        if (!m_walker.next(&z, &x, &y))
            return false;
        const QFileInfo fi(tilePath(r->set, z, x, y));
        if (fi.exists() && (r->refreshFrom == 0
                            || fi.lastModified().toMSecsSinceEpoch() >= r->refreshFrom)) {
            ++r->done;
            r->bytes += fi.size();
            continue;
        }
        *tile = { z, x, y, 0 };
        return true;
    }
    return false;
}

void TileStore::pump()
{
    Region *r = region(m_activeId);
    if (!r)
        return;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (now < m_holdUntil) {
        if (!m_pumpQueued) {
            m_pumpQueued = true;
            QTimer::singleShot(int(m_holdUntil - now) + 10, this, [this] { m_pumpQueued = false; pump(); });
        }
        return;
    }
    while (m_replies.size() < qMax(1, m_source.parallel)) {
        Tile t;
        if (nextTile(&t)) {
            request(t);
            continue;
        }
        if (!m_walker.atEnd() && !m_pumpQueued) {
            // Still passing tiles that are already stored: let the UI breathe.
            m_pumpQueued = true;
            QTimer::singleShot(0, this, [this] { m_pumpQueued = false; pump(); });
        }
        break;
    }
    if (m_replies.isEmpty() && m_retry.isEmpty() && m_walker.atEnd()) {
        r->total = r->done;
        r->refreshFrom = 0;
        // Remember how heavy this provider's tiles really are, for the next estimate.
        const QVector<qint64> counts = r->area.countByZoom(r->minZoom, r->maxZoom);
        qint64 typical = 0;
        for (int z = 0; z < counts.size(); ++z)
            typical += counts.at(z) * typicalTileBytes(z);
        if (r->done >= 50 && typical > 0)
            m_sizeRatio[r->set] = qBound(0.1, double(r->bytes) / double(typical), 50.0);
        emit log(QStringLiteral("offline map: download complete, %1 tiles, %2")
                     .arg(r->done).arg(sizeText(r->bytes)));
        stopActive(QStringLiteral("complete"));
        return;
    }
    touchRegions();
}

void TileStore::request(const Tile &tile)
{
    QString url = m_source.url;
    url.replace(QLatin1String("{z}"), QString::number(tile.z));
    url.replace(QLatin1String("{x}"), QString::number(tile.x));
    url.replace(QLatin1String("{y}"), QString::number(tile.y));
    url.replace(QLatin1String("{s}"), QString(QLatin1Char("abc"[(tile.x + tile.y) % 3])));
    QNetworkRequest req((QUrl(url)));
    req.setHeader(QNetworkRequest::UserAgentHeader, userAgent());
    req.setAttribute(QNetworkRequest::FollowRedirectsAttribute, true);
    QNetworkReply *reply = m_net->get(req);
    m_replies.insert(reply, tile);
    connect(reply, &QNetworkReply::finished, this, [this, reply] { tileFinished(reply); });
}

void TileStore::tileFinished(QNetworkReply *reply)
{
    reply->deleteLater();
    if (!m_replies.contains(reply))
        return; // aborted
    Tile t = m_replies.take(reply);
    Region *r = region(m_activeId);
    if (!r)
        return;
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (reply->error() == QNetworkReply::NoError && status == 200) {
        const QByteArray data = reply->readAll();
        if (!data.isEmpty()) {
            const QString path = tilePath(r->set, t.z, t.x, t.y);
            QDir().mkpath(QFileInfo(path).path());
            QSaveFile f(path);
            if (!f.open(QIODevice::WriteOnly) || f.write(data) != data.size() || !f.commit()) {
                stopActive(QStringLiteral("error"), tr("Cannot write to the phone's storage."));
                return;
            }
            r->bytes += data.size();
            m_zoomMask |= 1u << t.z;
            m_newTiles = true;
            if (++m_sinceSpaceCheck >= 200) {
                m_sinceSpaceCheck = 0;
                const qint64 freeBytes = QStorageInfo(m_root).bytesAvailable();
                if (freeBytes >= 0 && freeBytes < kKeepFreeBytes) {
                    stopActive(QStringLiteral("error"), tr("The phone's storage is nearly full."));
                    return;
                }
            }
        }
        ++r->done;
        m_failStreak = 0;
        if (m_source.byteLimit > 0 && setBytes(r->set) >= m_source.byteLimit) {
            stopActive(QStringLiteral("error"),
                       tr("%1 allows %2 of offline maps on one phone, and that is reached.")
                           .arg(m_source.name, sizeText(m_source.byteLimit)));
            return;
        }
    } else if (status == 204 || status == 404 || status == 410) {
        // The server has no tile here (open sea, outside its coverage).
        ++r->done;
        m_failStreak = 0;
    } else if (status == 401 || status == 403) {
        stopActive(QStringLiteral("error"),
                   tr("The map server refused the download (HTTP %1). Check the API key and "
                      "that the provider allows downloads.").arg(status));
        return;
    } else {
        ++m_failStreak;
        if (++t.tries >= 4 || m_failStreak >= 12) {
            stopActive(QStringLiteral("error"),
                       status ? tr("The map server answered HTTP %1. Try again later.").arg(status)
                              : tr("No connection to the map server. Resume when online."));
            return;
        }
        m_retry.append(t);
        m_holdUntil = QDateTime::currentMSecsSinceEpoch()
                    + (status == 429 ? 30000 : qMin(2000 * m_failStreak, 20000));
    }
    pump();
}

void TileStore::abortReplies()
{
    const QList<QNetworkReply *> replies = m_replies.keys();
    m_replies.clear();
    for (QNetworkReply *reply : replies)
        reply->abort();
}

void TileStore::stopActive(const QString &state, const QString &error)
{
    Region *r = region(m_activeId);
    abortReplies();
    m_retry.clear();
    m_activeId.clear();
    m_saveTimer.stop();
    m_bumpTimer.stop();
    if (r) {
        r->state = state;
        r->error = error;
        if (!error.isEmpty())
            emit log(QStringLiteral("offline map: download stopped: %1").arg(error));
    }
    if (m_newTiles)
        bump();
    save();
    emit regionsChanged();
    startNext();
}

// --- deleting ----------------------------------------------------------

void TileStore::remove(const QString &id)
{
    if (id == m_activeId)
        stopActive(QStringLiteral("paused"));
    Region *r = region(id);
    if (!r || r->state == QLatin1String("deleting"))
        return;
    r->state = QStringLiteral("deleting");
    r->error.clear();
    save();
    emit regionsChanged();
    scheduleDelete();
}

void TileStore::scheduleDelete()
{
    if (m_deleteQueued)
        return;
    m_deleteQueued = true;
    QTimer::singleShot(0, this, [this] { m_deleteQueued = false; deleteStep(); });
}

// Tiles go a slice at a time; one that another area of the same provider
// also covers stays.
void TileStore::deleteStep()
{
    Region *r = region(m_deletingId);
    if (!r) {
        m_deletingId.clear();
        for (Region &c : m_regions) {
            if (c.state == QLatin1String("deleting")) {
                r = &c;
                break;
            }
        }
        if (!r)
            return;
        m_deletingId = r->id;
        m_deleteWalker = TileWalker(r->area, r->minZoom, r->maxZoom);
    }
    QVector<const Region *> others;
    for (const Region &o : m_regions) {
        if (o.id != r->id && o.set == r->set && o.state != QLatin1String("deleting"))
            others.append(&o);
    }
    int z, x, y;
    for (int i = 0; i < 500; ++i) {
        if (!m_deleteWalker.next(&z, &x, &y)) {
            const QString set = r->set;
            const QString id = r->id;
            for (int k = 0; k < m_regions.size(); ++k) {
                if (m_regions.at(k).id == id) {
                    m_regions.remove(k);
                    break;
                }
            }
            m_deletingId.clear();
            pruneDirs(set);
            scanZooms();
            bump();
            save();
            emit regionsChanged();
            scheduleDelete(); // the next one, if any
            return;
        }
        bool keep = false;
        for (const Region *o : others) {
            if (z >= o->minZoom && z <= o->maxZoom && o->area.touches(z, x, y)) {
                keep = true;
                break;
            }
        }
        if (!keep)
            QFile::remove(tilePath(r->set, z, x, y));
    }
    scheduleDelete();
}

// Drop the folders a deletion emptied (rmdir leaves the others alone).
void TileStore::pruneDirs(const QString &set)
{
    const QString base = m_root + QLatin1Char('/') + set;
    QDir setDir(base);
    for (const QString &z : setDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        QDir zDir(base + QLatin1Char('/') + z);
        for (const QString &x : zDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot))
            zDir.rmdir(x);
        setDir.rmdir(z);
    }
    QDir(m_root).rmdir(set);
}

// --- choosing an area --------------------------------------------------

void TileStore::clearSearch()
{
    if (m_searchReply) {
        m_searchReply->disconnect(this);
        m_searchReply->abort();
        m_searchReply->deleteLater();
        m_searchReply = nullptr;
        emit searchingChanged();
    }
    m_found.clear();
    m_searchError.clear();
    emit resultsChanged();
}

// Nominatim finds the place and returns its outline, simplified to ~300 m.
void TileStore::search(const QString &text)
{
    clearSearch();
    const QString q = text.trimmed();
    if (q.isEmpty())
        return;
    QUrl url(QStringLiteral("https://nominatim.openstreetmap.org/search"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("format"), QStringLiteral("jsonv2"));
    query.addQueryItem(QStringLiteral("limit"), QStringLiteral("8"));
    query.addQueryItem(QStringLiteral("polygon_geojson"), QStringLiteral("1"));
    query.addQueryItem(QStringLiteral("polygon_threshold"), QStringLiteral("0.003"));
    query.addQueryItem(QStringLiteral("accept-language"), QLocale::system().bcp47Name());
    query.addQueryItem(QStringLiteral("q"), QString::fromLatin1(QUrl::toPercentEncoding(q)));
    url.setQuery(query);
    QNetworkRequest req(url);
    req.setHeader(QNetworkRequest::UserAgentHeader, userAgent());
    m_searchReply = m_net->get(req);
    connect(m_searchReply, &QNetworkReply::finished, this, [this] { searchFinished(); });
    emit searchingChanged();
}

static QVector<QPointF> ringFromJson(const QJsonArray &pts)
{
    QVector<QPointF> ring;
    ring.reserve(pts.size());
    for (const QJsonValue &pv : pts) {
        const QJsonArray p = pv.toArray();
        ring.append(QPointF(p.at(0).toDouble(), p.at(1).toDouble()));
    }
    return ring;
}

void TileStore::searchFinished()
{
    QNetworkReply *reply = m_searchReply;
    m_searchReply = nullptr;
    reply->deleteLater();
    m_found.clear();
    m_searchError.clear();
    if (reply->error() != QNetworkReply::NoError) {
        m_searchError = tr("The search needs a connection.");
    } else {
        const QJsonArray arr = QJsonDocument::fromJson(reply->readAll()).array();
        for (const QJsonValue &v : arr) {
            const QJsonObject o = v.toObject();
            Found f;
            f.name = o.value(QStringLiteral("display_name")).toString();
            f.kind = o.value(QStringLiteral("addresstype")).toString();
            if (f.kind.isEmpty())
                f.kind = o.value(QStringLiteral("type")).toString();
            const QJsonObject geo = o.value(QStringLiteral("geojson")).toObject();
            const QString type = geo.value(QStringLiteral("type")).toString();
            const QJsonArray coords = geo.value(QStringLiteral("coordinates")).toArray();
            if (type == QLatin1String("Polygon")) {
                for (const QJsonValue &ring : coords)
                    f.area.addRing(ringFromJson(ring.toArray()));
            } else if (type == QLatin1String("MultiPolygon")) {
                for (const QJsonValue &poly : coords) {
                    for (const QJsonValue &ring : poly.toArray())
                        f.area.addRing(ringFromJson(ring.toArray()));
                }
            }
            if (f.area.isEmpty()) {
                // A point or a road: take its surroundings, at least ~10 km across.
                const QJsonArray bb = o.value(QStringLiteral("boundingbox")).toArray();
                if (bb.size() != 4)
                    continue;
                double south = bb.at(0).toString().toDouble(), north = bb.at(1).toString().toDouble();
                double west = bb.at(2).toString().toDouble(), east = bb.at(3).toString().toDouble();
                const double midLat = (south + north) / 2, midLon = (west + east) / 2;
                const double halfLat = qMax((north - south) / 2, 0.045);
                const double halfLon = qMax((east - west) / 2,
                                            0.045 / qMax(0.2, std::cos(midLat * M_PI / 180.0)));
                f.area.addBox(midLat - halfLat, midLon - halfLon, midLat + halfLat, midLon + halfLon);
            }
            if (!f.name.isEmpty() && !f.area.isEmpty())
                m_found.append(f);
        }
        if (m_found.isEmpty())
            m_searchError = tr("Nothing found.");
    }
    emit searchingChanged();
    emit resultsChanged();
}

QVariantList TileStore::results() const
{
    QVariantList out;
    for (const Found &f : m_found) {
        QVariantMap m;
        m[QStringLiteral("name")] = f.name;
        m[QStringLiteral("kind")] = f.kind;
        const double km2 = f.area.areaKm2();
        m[QStringLiteral("extent")] = km2 >= 10000 ? tr("%1 000 km²").arg(qRound(km2 / 1000.0))
                                                   : tr("%1 km²").arg(qMax(1, qRound(km2)));
        out.append(m);
    }
    return out;
}

QVariantList TileStore::estimate(int index) const
{
    QVariantList out;
    if (index < 0 || index >= m_found.size())
        return out;
    static const struct { int zoom; const char *title; const char *hint; } kLevels[] = {
        { 12, QT_TR_NOOP("Overview"), QT_TR_NOOP("Towns and main roads. Blurred when zoomed in.") },
        { 14, QT_TR_NOOP("Roads"), QT_TR_NOOP("Every road. Soft at driving zoom.") },
        { 16, QT_TR_NOOP("Streets"), QT_TR_NOOP("Street names and buildings.") },
        { 17, QT_TR_NOOP("Full detail"), QT_TR_NOOP("As sharp as the online map while driving.") },
    };
    const TileArea &area = m_found.at(index).area;
    const int top = qMin(17, m_source.maxZoom);
    const QVector<qint64> counts = area.countByZoom(qMin(kMinZoom, top), top);
    QDir().mkpath(m_root);
    const qint64 freeBytes = QStorageInfo(m_root).bytesAvailable();
    const double ratio = m_sizeRatio.value(m_source.set, m_source.sizeFactor);
    qint64 tiles = 0, bytes = 0;
    int z = 0;
    for (const auto &level : kLevels) {
        const int maxZoom = qMin(level.zoom, top);
        if (maxZoom < z)
            break; // the provider has nothing finer
        for (; z <= maxZoom && z < counts.size(); ++z) {
            tiles += counts.at(z);
            bytes += qint64(counts.at(z) * typicalTileBytes(z) * ratio);
        }
        QVariantMap m;
        m[QStringLiteral("title")] = tr(level.title);
        m[QStringLiteral("hint")] = tr(level.hint);
        m[QStringLiteral("maxZoom")] = maxZoom;
        m[QStringLiteral("tiles")] = double(tiles);
        m[QStringLiteral("size")] = sizeText(bytes);
        QString reason;
        if (!downloadAllowed())
            reason = m_source.note;
        else if (m_source.bulkLimit > 0 && tiles > m_source.bulkLimit)
            reason = tr("More than %1 allows in one download (%2 tiles).")
                         .arg(m_source.name).arg(m_source.bulkLimit);
        else if (m_source.byteLimit > 0 && bytes + setBytes(m_source.set) > m_source.byteLimit)
            reason = tr("%1 allows %2 of offline maps on one phone.")
                         .arg(m_source.name, sizeText(m_source.byteLimit));
        else if (freeBytes > 0 && bytes > freeBytes - kKeepFreeBytes)
            reason = tr("Not enough free storage (%1 free).").arg(sizeText(freeBytes));
        m[QStringLiteral("allowed")] = reason.isEmpty();
        m[QStringLiteral("reason")] = reason;
        out.append(m);
        if (maxZoom >= top)
            break;
    }
    return out;
}
