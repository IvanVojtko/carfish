#include "osmscouttiles.h"

#include <QElapsedTimer>
#include <QEventLoop>
#include <QHash>
#include <QMutex>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QThread>
#include <QTimer>
#include <QUrl>
#include <QWaitCondition>
#include <algorithm>

#ifdef Q_OS_LINUX
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

#include "map/vectorpainter.h"

using VectorPainter::Label;
using VectorPainter::LabelSource;
using VectorPainter::TileId;

const char *const OsmScoutTiles::kName = "osmscout";

namespace {

constexpr int kThreads = 2;
constexpr int kRequestTimeoutMs = 15000;
constexpr int kRetryMs = 700;               // while the server doesn't answer
constexpr int kTileBytes = 48 * 1024 * 1024;    // decoded tiles kept
constexpr int kLabelSets = 64;
constexpr int kMissingForMs = 60000;        // a map may be downloaded meanwhile

class Response;

// One picture on order. The response belongs to QtQuick, which may drop it
// at any time; the loader only reaches it through here.
struct Job
{
    TileId id;
    int size = 256;
    bool night = false;
    QMutex mutex;
    Response *response = nullptr;

    bool wanted()
    {
        QMutexLocker lock(&mutex);
        return response != nullptr;
    }
    void finish(const QImage &image, const QString &error);
};

class Response : public QQuickImageResponse
{
    Q_OBJECT
public:
    QQuickTextureFactory *textureFactory() const override
    {
        return m_image.isNull() ? nullptr : QQuickTextureFactory::textureFactoryForImage(m_image);
    }
    QString errorString() const override { return m_error; }

    void attach(const QSharedPointer<Job> &job)
    {
        m_job = job;
        job->response = this;
    }
    ~Response() override { detach(); }

    // QtQuick still waits for finished() after this.
    void cancel() override
    {
        if (detach())
            QMetaObject::invokeMethod(this, "deliver", Qt::QueuedConnection, Q_ARG(QImage, QImage()),
                                      Q_ARG(QString, QStringLiteral("cancelled")));
    }

public slots:
    void deliver(const QImage &image, const QString &error)
    {
        m_image = image;
        m_error = error;
        emit finished();
    }

private:
    // True when nothing had been delivered yet.
    bool detach()
    {
        if (!m_job)
            return false;
        QMutexLocker lock(&m_job->mutex);
        const bool waiting = m_job->response != nullptr;
        m_job->response = nullptr;
        return waiting;
    }

    QSharedPointer<Job> m_job;
    QImage m_image;
    QString m_error;
};

void Job::finish(const QImage &image, const QString &error)
{
    // Posted, so the response is never touched once QtQuick may delete it.
    QMutexLocker lock(&mutex);
    if (!response)
        return;
    QMetaObject::invokeMethod(response, "deliver", Qt::QueuedConnection, Q_ARG(QImage, image), Q_ARG(QString, error));
    response = nullptr;
}

quint64 keyOf(const TileId &id) { return quint64(id.z) << 58 | quint64(id.x) << 29 | quint64(id.y); }

} // namespace

class OsmScoutLoader
{
public:
    OsmScoutLoader(const QString &server, const OsmScoutTiles::Observer &observer)
        : m_server(server), m_observer(observer)
    {
        m_clock.start();
    }
    ~OsmScoutLoader() { stop(); }

    void add(const QSharedPointer<Job> &job);
    void stop();

private:
    using TilePtr = QSharedPointer<const VectorTile::Tile>;
    using LabelsPtr = QSharedPointer<const QVector<Label>>;
    enum Answer { Ok, Missing, Off, Broken, Down };
    struct Entry { TilePtr tile; qint64 used = 0, until = 0; };
    struct Found { Answer answer = Missing; TileId id; TilePtr tile; };
    struct LabelEntry { LabelsPtr labels; qint64 used = 0; };

    class Worker : public QThread
    {
    public:
        explicit Worker(OsmScoutLoader *loader) : m_loader(loader) {}
        void run() override { m_loader->work(); }
    private:
        OsmScoutLoader *m_loader;
    };

    void work();
    // False: the server doesn't answer, try this one again.
    bool draw(QNetworkAccessManager &net, Job &job);
    Answer get(QNetworkAccessManager &net, const QString &path, QByteArray *data);
    Found find(QNetworkAccessManager &net, const TileId &id);
    LabelsPtr labelsOf(const Found &found, int z, int size);
    void report(OsmScoutTiles::Event event);

    const QString m_server;
    const OsmScoutTiles::Observer m_observer;
    QElapsedTimer m_clock;

    QMutex m_mutex;                     // everything below
    QWaitCondition m_wake;              // a job came, or the end
    QWaitCondition m_loaded;            // a data tile arrived
    QVector<QSharedPointer<Job>> m_jobs;
    QVector<Worker *> m_workers;
    bool m_stop = false;
    QHash<quint64, Entry> m_tiles;
    QVector<quint64> m_loading;
    int m_bytes = 0;
    QHash<QPair<quint64, int>, LabelEntry> m_labels;   // by data tile, and zoom and size
    bool m_pictures = false;            // an older server, without vector tiles
    bool m_serving = false;
    bool m_saidMissing = false, m_saidOff = false;
    qint64 m_saidDown = -1;
};

void OsmScoutLoader::add(const QSharedPointer<Job> &job)
{
    QMutexLocker lock(&m_mutex);
    if (m_workers.isEmpty()) {
        for (int i = 0; i < kThreads; ++i) {
            m_workers.append(new Worker(this));
            m_workers.last()->start();
        }
    }
    m_jobs.append(job);
    m_wake.wakeOne();
}

void OsmScoutLoader::stop()
{
    {
        QMutexLocker lock(&m_mutex);
        m_stop = true;
        m_wake.wakeAll();
        m_loaded.wakeAll();
    }
    for (Worker *w : std::as_const(m_workers)) {
        w->quit();                      // out of a request
        w->wait();
        delete w;
    }
    m_workers.clear();
}

void OsmScoutLoader::report(OsmScoutTiles::Event event)
{
    {
        QMutexLocker lock(&m_mutex);
        if (m_stop)
            return;
        const qint64 now = m_clock.elapsed();
        switch (event) {
        case OsmScoutTiles::NoServer:
            m_serving = false;
            if (m_saidDown >= 0 && now - m_saidDown < 10000)
                return;
            m_saidDown = now;
            break;
        case OsmScoutTiles::Serving:
            if (m_serving)
                return;
            m_serving = true;
            m_saidDown = -1;
            break;
        case OsmScoutTiles::NoMapHere:
            if (m_saidMissing)
                return;
            m_saidMissing = true;
            break;
        case OsmScoutTiles::PicturesOnly:
        case OsmScoutTiles::NoTiles:
            if (m_saidOff)
                return;
            m_saidOff = true;
            break;
        }
    }
    if (m_observer)
        m_observer(event);
}

void OsmScoutLoader::work()
{
#ifdef Q_OS_LINUX
    // Behind the car's video and sound.
    setpriority(PRIO_PROCESS, id_t(syscall(SYS_gettid)), 10);
#endif
    QNetworkAccessManager net;
    for (;;) {
        QSharedPointer<Job> job;
        {
            QMutexLocker lock(&m_mutex);
            while (!m_stop && m_jobs.isEmpty())
                m_wake.wait(&m_mutex);
            if (m_stop)
                return;
            // The newest first, like QtQuick's own loader: the car map asks
            // for what matters most last.
            job = m_jobs.takeLast();
        }
        if (!job->wanted() || draw(net, *job))
            continue;
        report(OsmScoutTiles::NoServer);
        QMutexLocker lock(&m_mutex);
        m_jobs.append(job);
        // The map moves on while the server is away: only keep what it still shows.
        m_jobs.erase(std::remove_if(m_jobs.begin(), m_jobs.end(),
                                    [](const QSharedPointer<Job> &j) { return !j->wanted(); }), m_jobs.end());
        if (!m_stop)
            m_wake.wait(&m_mutex, kRetryMs);
    }
}

OsmScoutLoader::Answer OsmScoutLoader::get(QNetworkAccessManager &net, const QString &path, QByteArray *data)
{
    {
        QMutexLocker lock(&m_mutex);
        if (m_stop)
            return Down;
    }
    QNetworkRequest request{ QUrl(m_server + path) };
    QScopedPointer<QNetworkReply> reply(net.get(request));
    QEventLoop loop;
    QTimer timeout;
    timeout.setSingleShot(true);
    QObject::connect(&timeout, &QTimer::timeout, reply.data(), &QNetworkReply::abort);
    QObject::connect(reply.data(), &QNetworkReply::finished, &loop, &QEventLoop::quit);
    timeout.start(kRequestTimeoutMs);
    if (!reply->isFinished())
        loop.exec();
    if (!reply->isFinished()) {         // the thread was told to end
        reply->abort();
        return Down;
    }
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (status == 200 && reply->error() == QNetworkReply::NoError) {
        *data = reply->readAll();
        return Ok;
    }
    if (status == 0)
        return Down;
    // 418: no such tile. 500: vector tiles are switched off in its profile.
    return status == 418 || status == 404 || status == 204 ? Missing : status == 500 ? Off : Broken;
}

// The data tile for a place, or the finest coarser one there is.
OsmScoutLoader::Found OsmScoutLoader::find(QNetworkAccessManager &net, const TileId &wanted)
{
    for (int z = wanted.z; z >= 0; --z) {
        const TileId id = wanted.parent(z);
        const quint64 key = keyOf(id);
        {
            QMutexLocker lock(&m_mutex);
            while (!m_stop && m_loading.contains(key))
                m_loaded.wait(&m_mutex);
            if (m_stop)
                return { Down, id, TilePtr() };
            auto it = m_tiles.find(key);
            if (it != m_tiles.end() && (it->tile || it->until > m_clock.elapsed())) {
                it->used = m_clock.elapsed();
                if (it->tile)
                    return { Ok, id, it->tile };
                continue;
            }
            m_loading.append(key);
        }
        QByteArray data;
        Answer answer = get(net, QStringLiteral("/v1/mbgl/tile?z=%1&x=%2&y=%3").arg(id.z).arg(id.x).arg(id.y), &data);
        TilePtr tile;
        if (answer == Ok) {
            QSharedPointer<VectorTile::Tile> t(new VectorTile::Tile);
            if (t->decode(data))
                tile = t;
            else
                answer = Broken;
        }
        QMutexLocker lock(&m_mutex);
        m_loading.removeOne(key);
        m_loaded.wakeAll();
        if (answer == Ok || answer == Missing || answer == Broken) {
            Entry &e = m_tiles[key];
            if (e.tile)
                m_bytes -= e.tile->bytes;
            e.tile = tile;
            e.used = m_clock.elapsed();
            e.until = e.used + kMissingForMs;
            if (tile)
                m_bytes += tile->bytes;
            while ((m_bytes > kTileBytes || m_tiles.size() > 4000) && m_tiles.size() > 1) {
                auto oldest = m_tiles.end();
                for (auto it = m_tiles.begin(); it != m_tiles.end(); ++it)
                    if (it.key() != key && (oldest == m_tiles.end() || it->used < oldest->used))
                        oldest = it;
                if (oldest->tile)
                    m_bytes -= oldest->tile->bytes;
                m_tiles.erase(oldest);
            }
        }
        if (answer == Ok)
            return { Ok, id, tile };
        if (answer == Down || answer == Off)
            return { answer, id, TilePtr() };
    }
    return { Missing, TileId(), TilePtr() };
}

OsmScoutLoader::LabelsPtr OsmScoutLoader::labelsOf(const Found &found, int z, int size)
{
    const QPair<quint64, int> key(keyOf(found.id), z * 1024 + size);
    {
        QMutexLocker lock(&m_mutex);
        auto it = m_labels.find(key);
        if (it != m_labels.end()) {
            it->used = m_clock.elapsed();
            return it->labels;
        }
    }
    const LabelsPtr labels(new QVector<Label>(VectorPainter::labels(*found.tile, found.id, z, size)));
    QMutexLocker lock(&m_mutex);
    if (m_labels.size() >= kLabelSets) {
        auto oldest = m_labels.begin();
        for (auto it = m_labels.begin(); it != m_labels.end(); ++it)
            if (it->used < oldest->used)
                oldest = it;
        m_labels.erase(oldest);
    }
    m_labels.insert(key, { labels, m_clock.elapsed() });
    return labels;
}

bool OsmScoutLoader::draw(QNetworkAccessManager &net, Job &job)
{
    bool pictures;
    {
        QMutexLocker lock(&m_mutex);
        pictures = m_pictures;
    }
    const TileId id = job.id;
    Found base;
    if (!pictures) {
        base = find(net, id.parent(VectorPainter::kDataZoom));
        if (base.answer == Down)
            return false;
        if (base.answer == Off)
            pictures = true;
    }
    if (pictures) {
        QByteArray data;
        const Answer a = get(net, QStringLiteral("/v1/tile?style=default&daylight=%1&shift=0&scale=%2&z=%3&x=%4&y=%5")
                                      .arg(job.night ? 0 : 1).arg(job.size / 256).arg(id.z).arg(id.x).arg(id.y), &data);
        if (a == Down)
            return false;
        const QImage image = a == Ok ? QImage::fromData(data) : QImage();
        {
            // Asked anew next time when it had none: the profile may change.
            QMutexLocker lock(&m_mutex);
            m_pictures = !image.isNull();
        }
        report(image.isNull() ? OsmScoutTiles::NoTiles : OsmScoutTiles::PicturesOnly);
        job.finish(image, image.isNull() ? QStringLiteral("OSM Scout Server has no map tiles") : QString());
        return true;
    }
    report(OsmScoutTiles::Serving);
    if (base.answer != Ok) {
        report(OsmScoutTiles::NoMapHere);
        QImage blank(job.size, job.size, QImage::Format_RGB32);
        blank.fill(VectorPainter::groundColor(job.night));
        job.finish(blank, QString());
        return true;
    }
    if (base.id.z < 7 && id.z >= 9)     // only the world map covers this
        report(OsmScoutTiles::NoMapHere);

    // The labels of the tiles around it as well: see VectorPainter::render().
    QVector<TileId> areas;
    const int n = 1 << id.z;
    for (int y = std::max(0, id.y - 1); y <= std::min(n - 1, id.y + 1); ++y) {
        for (int x = std::max(0, id.x - 1); x <= std::min(n - 1, id.x + 1); ++x) {
            const TileId area = TileId{ id.z, x, y }.parent(VectorPainter::kDataZoom);
            if (!areas.contains(area))
                areas.append(area);
        }
    }
    QVector<LabelSource> around;
    for (const TileId &area : std::as_const(areas)) {
        if (!job.wanted())
            return true;
        const Found f = find(net, area);
        if (f.answer == Down)
            return false;
        if (f.answer == Ok)
            around.append({ f.id, area, labelsOf(f, id.z, job.size) });
    }
    job.finish(VectorPainter::render(id, job.size, job.night, *base.tile, base.id, around), QString());
    return true;
}

OsmScoutTiles::OsmScoutTiles(const QString &server, const Observer &observer)
    : m_loader(new OsmScoutLoader(server, observer))
{
}

// Ends the threads; what was on order stays unanswered, like everything else
// of an engine that is going away.
OsmScoutTiles::~OsmScoutTiles() = default;

QQuickImageResponse *OsmScoutTiles::requestImageResponse(const QString &id, const QSize &)
{
    auto *response = new Response;
    const QStringList p = id.split(QLatin1Char('/'));
    bool okZ = false, okX = false, okY = false;
    QSharedPointer<Job> job(new Job);
    response->attach(job);
    if (p.size() == 5) {
        job->night = p.at(0) == QLatin1String("night");
        job->size = p.at(1) == QLatin1String("2") ? 512 : 256;
        job->id = { p.at(2).toInt(&okZ), p.at(3).toInt(&okX), p.at(4).toInt(&okY) };
    }
    const TileId t = job->id;
    if (!okZ || !okX || !okY || t.z < 0 || t.z > 20 || t.x < 0 || t.y < 0 || t.x >= 1 << t.z || t.y >= 1 << t.z)
        job->finish(QImage(), QStringLiteral("no such tile"));
    else
        m_loader->add(job);
    return response;
}

#include "osmscouttiles.moc"
