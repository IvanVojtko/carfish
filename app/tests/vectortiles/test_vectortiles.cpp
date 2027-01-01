// The vector tile reader, the painter and the loader behind the map from OSM
// Scout Server, against a stand-in server with tiles made up here.
#include <QGuiApplication>
#include <QPainter>
#include <QTcpServer>
#include <QTcpSocket>
#include <QtTest>
#include <functional>
#include <random>

#include "map/osmscouttiles.h"
#include "map/vectorpainter.h"
#include "map/vectortile.h"

using namespace VectorTile;
using VectorPainter::LabelSource;
using VectorPainter::PointD;
using VectorPainter::TileId;

namespace {

// ---- a writer for vector tiles
QByteArray varint(quint64 v)
{
    QByteArray b;
    do {
        b.append(char((v & 0x7f) | (v > 0x7f ? 0x80 : 0)));
        v >>= 7;
    } while (v);
    return b;
}
QByteArray number(int field, quint64 v) { return varint(quint64(field) << 3) + varint(v); }
QByteArray block(int field, const QByteArray &b) { return varint(quint64(field) << 3 | 2) + varint(quint64(b.size())) + b; }
quint64 zz(int v) { return quint64((quint32(v) << 1) ^ quint32(v >> 31)); }

struct F { int type; QVector<QVector<Point>> parts; QVector<QPair<QByteArray, QByteArray>> tags; };

QByteArray layer(const QByteArray &name, const QVector<F> &features, int extent = 4096)
{
    QVector<QByteArray> keys, values;
    QByteArray body = number(15, 2) + block(1, name);
    for (const F &f : features) {
        QByteArray tags, geometry;
        for (const auto &t : f.tags) {
            if (!keys.contains(t.first)) keys.append(t.first);
            if (!values.contains(t.second)) values.append(t.second);
            tags += varint(quint64(keys.indexOf(t.first))) + varint(quint64(values.indexOf(t.second)));
        }
        int x = 0, y = 0;
        for (const QVector<Point> &part : f.parts) {
            for (int i = 0; i < part.size(); ++i) {
                if (i == 0) geometry += varint(1 << 3 | 1);
                if (i == 1) geometry += varint(quint64(part.size() - 1) << 3 | 2);
                geometry += varint(zz(part.at(i).x - x)) + varint(zz(part.at(i).y - y));
                x = part.at(i).x;
                y = part.at(i).y;
            }
            if (f.type == 3) geometry += varint(1 << 3 | 7);
        }
        body += block(2, block(2, tags) + number(3, quint64(f.type)) + block(4, geometry));
    }
    for (const QByteArray &k : keys) body += block(3, k);
    for (const QByteArray &v : values) {
        bool isNumber = false;
        const int n = v.toInt(&isNumber);
        body += block(4, isNumber ? number(6, zz(n)) : block(1, v));
    }
    return block(3, body + number(5, quint64(extent)));
}

const F kSea{ 3, { { { -64, -64 }, { 4160, -64 }, { 4160, 4160 }, { -64, 4160 } } }, { { "class", "ocean" } } };

F town(const QByteArray &name, int x, int y, int rank = 5)
{
    return { 1, { { { x, y } } }, { { "class", "town" }, { "name", name }, { "rank", QByteArray::number(rank) } } };
}

// ---- OSM Scout Server's stand-in
class Server : public QTcpServer
{
public:
    struct Answer { int status; QByteArray body; };
    std::function<Answer(const QByteArray &path)> answer;
    QVector<QByteArray> asked;
    bool silent = false;        // takes the request and says nothing

    Server()
    {
        connect(this, &QTcpServer::newConnection, this, [this] {
            while (QTcpSocket *s = nextPendingConnection()) {
                connect(s, &QTcpSocket::readyRead, s, [this, s] {
                    while (s->canReadLine()) {
                        const QByteArray line = s->readLine().trimmed();
                        if (line.startsWith("GET ")) s->setProperty("path", line.split(' ').at(1));
                        if (!line.isEmpty()) continue;
                        const QByteArray path = s->property("path").toByteArray();
                        asked.append(path);
                        if (silent) continue;
                        const Answer a = answer(path);
                        s->write("HTTP/1.1 " + QByteArray::number(a.status) + " x\r\nContent-Length: "
                                 + QByteArray::number(a.body.size()) + "\r\n\r\n" + a.body);
                    }
                });
                connect(s, &QTcpSocket::disconnected, s, &QObject::deleteLater);
            }
        });
    }
    QString url(quint16 port = 0) const { return QStringLiteral("http://127.0.0.1:%1").arg(port ? port : serverPort()); }
};

TileId idOf(const QByteArray &path)
{
    TileId id;
    for (const QByteArray &part : path.mid(path.indexOf('?') + 1).split('&')) {
        const int v = part.mid(2).toInt();
        if (part.startsWith("z=")) id.z = v;
        if (part.startsWith("x=")) id.x = v;
        if (part.startsWith("y=")) id.y = v;
    }
    return id;
}

QSharedPointer<const QVector<VectorPainter::Label>> shared(const QVector<VectorPainter::Label> &labels)
{
    return QSharedPointer<const QVector<VectorPainter::Label>>(new QVector<VectorPainter::Label>(labels));
}

struct Result { bool done = false; QImage image; QString error; };

void ask(OsmScoutTiles &tiles, const QString &id, Result *r, QQuickImageResponse **out = nullptr)
{
    QQuickImageResponse *response = tiles.requestImageResponse(id, QSize());
    if (out) *out = response;
    QObject::connect(response, &QQuickImageResponse::finished, response, [response, r] {
        r->done = true;
        if (QQuickTextureFactory *f = response->textureFactory()) {
            r->image = f->image();
            delete f;
        }
        r->error = response->errorString();
        response->deleteLater();
    });
}

} // namespace

class TestVectorTiles : public QObject
{
    Q_OBJECT
private slots:
    void reads();
    void survivesDamage();
    void clips();
    void neighboursAgree();
    void drawsFromTheServer();
    void finerThanTheData();
    void coarserWhereMissing();
    void waitsForTheServer();
    void cancels();
    void olderServer();
    void noTilesAtAll();
    void badAddresses();
    void endsWhileLoading();
};

void TestVectorTiles::reads()
{
    const QByteArray data = layer("water", { kSea })
        + layer("transportation", { { 2, { { { 0, 0 }, { 100, -50 } }, { { 7, 8 }, { 9, 10 }, { 11, 12 } } },
                                      { { "class", "primary" }, { "brunnel", "bridge" }, { "layer", "-2" }, { "oneway", "-1" } } } }, 512)
        + layer("poi", { { 1, { { { 5, 5 } } }, { { "class", "fuel" }, { "subclass", "fuel" } } },
                         { 1, { { { 6, 6 } } }, { { "class", "bollard" } } } })
        + layer("nonsense", { kSea });
    Tile t;
    QVERIFY(t.decode(data));
    QCOMPARE(t.layers[Water].features.size(), 1);
    QCOMPARE(t.layers[Water].features.first().points.size(), 4);
    QCOMPARE(t.layers[Transportation].extent, 512);
    const Feature f = t.layers[Transportation].features.first();
    QCOMPARE(f.ends, (QVector<int>{ 2, 5 }));
    QCOMPARE(f.points.at(1).y, -50);
    QCOMPARE(f.points.at(4).x, 11);
    QVERIFY(f.level == Level::Bridge);
    QCOMPARE(int(f.stack), -2);
    QCOMPARE(int(f.oneway), -1);
    QCOMPARE(t.layers[Poi].features.size(), 1);     // no bollards
    QVERIFY(t.bytes > 0);
}

// Cut short anywhere, and with bytes flipped: never a crash, whatever it says.
void TestVectorTiles::survivesDamage()
{
    const QByteArray good = layer("water", { kSea }) + layer("place", { town("Somewhere", 2000, 2000) })
        + layer("transportation", { { 2, { { { 0, 0 }, { 4096, 4096 } } }, { { "class", "motorway" } } } });
    for (int n = 0; n < good.size(); ++n) {
        Tile t;
        t.decode(good.left(n));
    }
    std::mt19937 random(1);
    for (int i = 0; i < 4000; ++i) {
        QByteArray bad = good;
        for (int k = 0; k < 3; ++k)
            bad[int(random() % unsigned(bad.size()))] = char(random());
        Tile t;
        if (t.decode(bad) && i % 20 == 0) {
            const auto labels = VectorPainter::labels(t, { 14, 1, 1 }, 14, 256);
            QVERIFY(!VectorPainter::render({ 14, 1, 1 }, 256, false, t, { 14, 1, 1 },
                        { { { 14, 1, 1 }, { 14, 1, 1 }, shared(labels) } }).isNull());
        }
    }
    Tile t;
    QVERIFY(!t.decode("<html>not a tile</html>"));
}

void TestVectorTiles::clips()
{
    const auto lines = VectorPainter::clipLine({ { -10, 5 }, { 20, 5 }, { 20, 30 }, { 5, 30 }, { 5, 5 } }, 0, 0, 10, 10);
    QCOMPARE(lines.size(), 2);
    QCOMPARE(lines.first().first().x + 1, 1.);
    QCOMPARE(lines.first().last().x, 10.);
    QCOMPARE(lines.last().first().y, 10.);
    QCOMPARE(lines.last().last().y, 5.);
    const auto ring = VectorPainter::clipRing({ { -10, -10 }, { 30, -10 }, { 30, 30 }, { -10, 30 } }, 0, 0, 10, 10);
    double area = 0;
    for (int i = 0; i < ring.size(); ++i) {
        const PointD &a = ring.at(i), &b = ring.at((i + 1) % ring.size());
        area += a.x * b.y - b.x * a.y;
    }
    QCOMPARE(qAbs(area) / 2, 100.);
    QVERIFY(VectorPainter::clipRing({ { 20, 20 }, { 30, 20 }, { 30, 30 } }, 0, 0, 10, 10).isEmpty());
}

// Names across the edge of two pictures continue on the other side: drawn in
// one go over both, they look the same.
void TestVectorTiles::neighboursAgree()
{
    std::mt19937 random(7);
    QHash<int, Tile> tiles;
    const int z = 14, cx = 100, cy = 100;
    for (int dx = -3; dx <= 3; ++dx) {
        for (int dy = -3; dy <= 3; ++dy) {
            QVector<F> towns;
            for (int i = 0; i < 30; ++i)
                towns.append(town("Town " + QByteArray::number(int(random() % 100000)), int(random() % 4096),
                                  int(random() % 4096), int(random() % 9)));
            QVERIFY(tiles[(dx + 10) * 100 + dy + 10].decode(layer("place", towns)));
        }
    }
    auto picture = [&](int x, int y) {
        QVector<LabelSource> around;
        for (int ax = x - 1; ax <= x + 1; ++ax) {
            for (int ay = y - 1; ay <= y + 1; ++ay) {
                const TileId a{ z, cx + ax, cy + ay };
                around.append({ a, a, shared(VectorPainter::labels(tiles[(ax + 10) * 100 + ay + 10], a, z, 256)) });
            }
        }
        const TileId id{ z, cx + x, cy + y };
        return VectorPainter::render(id, 256, false, tiles[(x + 10) * 100 + y + 10], id, around);
    };
    // Letters have a light outline wider than a pixel: where one touches the
    // edge, the other picture has to show at least the outline.
    int crossings = 0, cut = 0;
    const QColor ground = VectorPainter::groundColor(false);
    auto letter = [](const QImage &i, int col, int row) { return QColor(i.pixel(col, row)).lightness() < 120; };
    auto empty = [&ground](const QImage &i, int col, int row) { return QColor(i.pixel(col, row)) == ground; };
    for (int x = -1; x <= 0; ++x) {
        for (int y = -1; y <= 1; ++y) {
            const QImage a = picture(x, y), b = picture(x + 1, y);
            for (int row = 0; row < 256; ++row) {
                crossings += letter(a, 255, row) || letter(b, 0, row);
                cut += (letter(a, 255, row) && empty(b, 0, row)) || (letter(b, 0, row) && empty(a, 255, row));
            }
        }
    }
    QVERIFY2(crossings > 10, qPrintable(QString::number(crossings)));
    QCOMPARE(cut, 0);
}

void TestVectorTiles::drawsFromTheServer()
{
    Server server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    server.answer = [](const QByteArray &) { return Server::Answer{ 200, layer("water", { kSea }) }; };
    QVector<int> events;
    QMutex mutex;
    OsmScoutTiles tiles(server.url(), [&](OsmScoutTiles::Event e) { QMutexLocker l(&mutex); events.append(e); });
    Result day, night;
    ask(tiles, QStringLiteral("day/1/10/500/500"), &day);
    ask(tiles, QStringLiteral("night/2/10/500/500"), &night);
    QTRY_VERIFY(day.done && night.done);
    QCOMPARE(day.image.size(), QSize(256, 256));
    QCOMPARE(night.image.size(), QSize(512, 512));
    const QColor d = day.image.pixel(128, 128), n = night.image.pixel(256, 256);
    QVERIFY(d.blue() > d.red() && n.blue() > n.red() && d.lightness() > 2 * n.lightness());
    // To the very edge, or the map shows seams.
    QCOMPARE(QColor(day.image.pixel(0, 0)), d);
    QCOMPARE(QColor(day.image.pixel(255, 255)), d);
    QCOMPARE(server.asked.size(), 9);               // the tile and its neighbours, once each
    QMutexLocker l(&mutex);
    QCOMPARE(events, QVector<int>{ OsmScoutTiles::Serving });
}

void TestVectorTiles::finerThanTheData()
{
    Server server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    // Water in the south-east sixteenth of the tile only.
    const F corner{ 3, { { { 3072, 3072 }, { 4160, 3072 }, { 4160, 4160 }, { 3072, 4160 } } }, { { "class", "lake" } } };
    server.answer = [&](const QByteArray &) { return Server::Answer{ 200, layer("water", { corner }) }; };
    OsmScoutTiles tiles(server.url());
    Result water, land;
    ask(tiles, QStringLiteral("day/1/16/4003/4003"), &water);       // z14: 1000/1000
    ask(tiles, QStringLiteral("day/1/16/4002/4003"), &land);
    QTRY_VERIFY(water.done && land.done);
    QCOMPARE(QColor(land.image.pixel(200, 128)), VectorPainter::groundColor(false));
    QVERIFY(QColor(water.image.pixel(2, 2)) != VectorPainter::groundColor(false));
    QCOMPARE(water.image.pixel(2, 2), water.image.pixel(253, 253));
    for (const QByteArray &path : std::as_const(server.asked))
        QCOMPARE(idOf(path).z, 14);
}

void TestVectorTiles::coarserWhereMissing()
{
    Server server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    server.answer = [](const QByteArray &path) {
        return idOf(path).z > 6 ? Server::Answer{ 418, "Tile not found" } : Server::Answer{ 200, layer("water", { kSea }) };
    };
    QAtomicInt missing;
    OsmScoutTiles tiles(server.url(), [&](OsmScoutTiles::Event e) { if (e == OsmScoutTiles::NoMapHere) missing.ref(); });
    Result r;
    ask(tiles, QStringLiteral("day/1/12/2000/2000"), &r);
    QTRY_VERIFY(r.done);
    QVERIFY(r.error.isEmpty());
    QVERIFY(QColor(r.image.pixel(128, 128)) != VectorPainter::groundColor(false));
    QCOMPARE(missing.loadAcquire(), 1);

    // No map at all: the plain ground, not a hole.
    server.answer = [](const QByteArray &) { return Server::Answer{ 418, "" }; };
    OsmScoutTiles empty(server.url());
    Result blank;
    ask(empty, QStringLiteral("day/1/12/2000/2000"), &blank);
    QTRY_VERIFY(blank.done);
    QCOMPARE(QColor(blank.image.pixel(128, 128)), VectorPainter::groundColor(false));
}

void TestVectorTiles::waitsForTheServer()
{
    Server server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    const quint16 port = server.serverPort();
    server.answer = [](const QByteArray &) { return Server::Answer{ 200, layer("water", { kSea }) }; };
    server.close();
    QAtomicInt down, serving;
    OsmScoutTiles tiles(server.url(port), [&](OsmScoutTiles::Event e) {
        if (e == OsmScoutTiles::NoServer) down.ref();
        if (e == OsmScoutTiles::Serving) serving.ref();
    });
    Result r[4];
    for (int i = 0; i < 4; ++i)
        ask(tiles, QStringLiteral("day/1/10/%1/500").arg(500 + i), &r[i]);
    QTest::qWait(1500);
    for (const Result &one : r)
        QVERIFY(!one.done);
    QCOMPARE(down.loadAcquire(), 1);                // said once, not for every tile
    QVERIFY(server.listen(QHostAddress::LocalHost, port));
    for (const Result &one : r)
        QTRY_VERIFY(one.done && !one.image.isNull());
    QCOMPARE(serving.loadAcquire(), 1);
}

void TestVectorTiles::cancels()
{
    Server server;                                  // never answers
    QVERIFY(server.listen(QHostAddress::LocalHost));
    server.silent = true;
    OsmScoutTiles tiles(server.url());
    Result r[6];
    QQuickImageResponse *response[6];
    for (int i = 0; i < 6; ++i)
        ask(tiles, QStringLiteral("day/1/10/%1/500").arg(10 * i), &r[i], &response[i]);
    QTRY_VERIFY(server.asked.size() >= 2);
    for (QQuickImageResponse *one : response)
        one->cancel();
    for (const Result &one : r)
        QTRY_VERIFY_WITH_TIMEOUT(one.done, 500);    // QtQuick waits for it
    for (const Result &one : r)
        QVERIFY(one.image.isNull());
}

// Version 3 with its raster profile: pictures, no vector tiles.
void TestVectorTiles::olderServer()
{
    QImage red(256, 256, QImage::Format_RGB32);
    red.fill(Qt::red);
    QByteArray png;
    QBuffer buffer(&png);
    red.save(&buffer, "PNG");
    Server server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    server.answer = [&](const QByteArray &path) {
        return path.startsWith("/v1/tile?") ? Server::Answer{ 200, png } : Server::Answer{ 500, "Mapbox GL is not supported" };
    };
    OsmScoutTiles tiles(server.url());
    Result r, again;
    ask(tiles, QStringLiteral("night/1/10/500/501"), &r);
    QTRY_VERIFY(r.done);
    QCOMPARE(QColor(r.image.pixel(1, 1)), QColor(Qt::red));
    QVERIFY(server.asked.last().contains("daylight=0") && server.asked.last().contains("z=10&x=500&y=501"));
    ask(tiles, QStringLiteral("day/1/10/500/502"), &again);
    QTRY_VERIFY(again.done);
    QCOMPARE(server.asked.size(), 3);               // no more asking for vector tiles
}

void TestVectorTiles::noTilesAtAll()
{
    Server server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    server.answer = [](const QByteArray &) { return Server::Answer{ 500, "" }; };
    QAtomicInt none;
    OsmScoutTiles tiles(server.url(), [&](OsmScoutTiles::Event e) { if (e == OsmScoutTiles::NoTiles) none.ref(); });
    Result r, later;
    ask(tiles, QStringLiteral("day/1/10/500/500"), &r);
    QTRY_VERIFY(r.done);
    QVERIFY(r.image.isNull() && !r.error.isEmpty());
    QCOMPARE(none.loadAcquire(), 1);
    // Its profile is changed: the next tile is there.
    server.answer = [](const QByteArray &) { return Server::Answer{ 200, layer("water", { kSea }) }; };
    ask(tiles, QStringLiteral("day/1/10/500/501"), &later);
    QTRY_VERIFY(later.done);
    QVERIFY(!later.image.isNull());
}

void TestVectorTiles::badAddresses()
{
    OsmScoutTiles tiles(QStringLiteral("http://127.0.0.1:1"));
    for (const char *id : { "", "day", "day/1/3/9/1", "day/1/3/-1/1", "day/1/40/1/1", "day/1/a/b/c", "day/1/3/1/1/1" }) {
        Result r;
        ask(tiles, QLatin1String(id), &r);
        QTRY_VERIFY_WITH_TIMEOUT(r.done, 500);
        QVERIFY(r.image.isNull() && !r.error.isEmpty());
    }
}

// The app is closed while the server is silent: no waiting for its timeout.
void TestVectorTiles::endsWhileLoading()
{
    Server server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    server.silent = true;
    QElapsedTimer clock;
    Result r[5];
    {
        OsmScoutTiles tiles(server.url());
        for (int i = 0; i < 5; ++i)
            ask(tiles, QStringLiteral("day/1/10/%1/500").arg(10 * i), &r[i]);
        QTRY_VERIFY(server.asked.size() >= 2);
        clock.start();
    }
    QVERIFY2(clock.elapsed() < 500, qPrintable(QString::number(clock.elapsed())));
}

int main(int argc, char **argv)
{
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "offscreen");
    QGuiApplication app(argc, argv);
    TestVectorTiles test;
    return QTest::qExec(&test, argc, argv);
}

#include "test_vectortiles.moc"
