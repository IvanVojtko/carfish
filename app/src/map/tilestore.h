#pragma once

#include "tilearea.h"

#include <QDateTime>
#include <QHash>
#include <QObject>
#include <QString>
#include <QTimer>
#include <QVariantList>
#include <QVector>

class QNetworkAccessManager;
class QNetworkReply;

// Map tiles kept on the phone for good: areas the user downloaded, so the
// map draws without a connection and without streaming every tile.
//
// Tiles are plain files, <root>/<set>/<z>/<x>/<y>.tile, one set per tile
// provider. The car map asks lookup() for each tile it draws and loads the
// file when there is one; where a tile is missing it can still draw a
// coarser stored one underneath (ancestor()). The network cache is separate:
// it holds what was seen on the way and may drop it again.
class TileStore : public QObject
{
    Q_OBJECT
    // Changes whenever stored tiles appear or go, so the map can look again.
    Q_PROPERTY(int revision READ revision NOTIFY revisionChanged)
    // Downloaded areas, newest first: [{id, name, provider, detail, tiles,
    // done, progress, size, state, error, current}]. state: "queued",
    // "downloading", "paused", "complete", "error" or "deleting"; current =
    // it belongs to the map provider in use.
    Q_PROPERTY(QVariantList regions READ regions NOTIFY regionsChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY regionsChanged)
    // "2 areas, 340 MB" for the settings page; "" when there are none.
    Q_PROPERTY(QString summary READ summary NOTIFY regionsChanged)
    // The map provider in use and whether its tiles may be downloaded.
    Q_PROPERTY(QString sourceName READ sourceName NOTIFY sourceChanged)
    Q_PROPERTY(bool downloadAllowed READ downloadAllowed NOTIFY sourceChanged)
    Q_PROPERTY(QString downloadNote READ downloadNote NOTIFY sourceChanged)
    // Area search (a country, a region, a town) for a new download.
    Q_PROPERTY(bool searching READ searching NOTIFY searchingChanged)
    Q_PROPERTY(QVariantList results READ results NOTIFY resultsChanged)
    Q_PROPERTY(QString searchError READ searchError NOTIFY resultsChanged)
public:
    explicit TileStore(QObject *parent = nullptr);
    ~TileStore() override;

    // The tile provider the map uses. set names its tiles on disk; url is the
    // {z}/{x}/{y} template; bulkLimit is the most tiles one download may
    // take (0 = downloading is not allowed, -1 = no limit), byteLimit the
    // most the provider lets one phone keep (0 = no limit); note says why.
    struct Source {
        QString set;
        QString name;
        QString url;
        int maxZoom = 19;
        qint64 bulkLimit = 0;
        qint64 byteLimit = 0;
        QString note;
        int parallel = 2;
        // How heavy this provider's tiles are next to a plain street map,
        // for size estimates until a download has shown the real figure.
        double sizeFactor = 1.0;
    };
    void setSource(const Source &source);

    int revision() const { return m_revision; }
    QVariantList regions() const;
    bool busy() const;
    QString summary() const;
    QString sourceName() const { return m_source.name; }
    bool downloadAllowed() const { return m_source.bulkLimit != 0; }
    QString downloadNote() const { return m_source.note; }
    bool searching() const { return m_searchReply != nullptr; }
    QVariantList results() const;
    QString searchError() const { return m_searchError; }

    // file:// URL of a stored tile of the current set, "" when not stored.
    Q_INVOKABLE QString lookup(int z, int x, int y) const;
    // Zoom of the nearest stored tile above (z, x, y), -1 when none: the map
    // draws it enlarged where the exact tile is missing.
    Q_INVOKABLE int ancestor(int z, int x, int y) const;

    Q_INVOKABLE void search(const QString &text);
    Q_INVOKABLE void clearSearch();
    // What downloading search result `index` would take, per level of
    // detail: [{title, hint, maxZoom, tiles, size, allowed, reason}].
    Q_INVOKABLE QVariantList estimate(int index) const;
    Q_INVOKABLE void download(int index, int maxZoom);
    Q_INVOKABLE void pause(const QString &id);
    Q_INVOKABLE void resume(const QString &id);
    Q_INVOKABLE void refresh(const QString &id);   // fetch every tile again
    Q_INVOKABLE void remove(const QString &id);

    static QString sizeText(qint64 bytes);
    static QString userAgent();

signals:
    void revisionChanged();
    void regionsChanged();
    void sourceChanged();
    void searchingChanged();
    void resultsChanged();
    void log(const QString &line);

private:
    struct Region {
        QString id;
        QString name;
        QString set;
        QString provider;
        int minZoom = 0;
        int maxZoom = 0;
        TileArea area;
        qint64 total = 0;
        qint64 done = 0;
        qint64 bytes = 0;
        QString state;
        QString error;
        qint64 refreshFrom = 0; // ms since epoch: tiles older than this are fetched again
    };
    struct Found {
        QString name;
        QString kind;
        TileArea area;
    };
    struct Tile {
        int z, x, y, tries;
    };

    Region *region(const QString &id);
    qint64 setBytes(const QString &set) const; // stored for one provider, all areas
    QString tilePath(const QString &set, int z, int x, int y) const;
    bool hasZoom(int z) const { return z >= 0 && z < 32 && (m_zoomMask & (1u << z)); }
    void scanZooms();
    void bump();
    void load();
    void save();
    void touchRegions();                 // regionsChanged, throttled

    void startNext();                    // pick the next queued region
    void pump();                         // keep the downloads flowing
    bool nextTile(Tile *tile);           // next tile the active region still needs
    void request(const Tile &tile);
    void tileFinished(QNetworkReply *reply);
    void stopActive(const QString &state, const QString &error = QString());
    void abortReplies();

    void scheduleDelete();
    void deleteStep();                   // remove a region's tiles, a slice at a time
    void pruneDirs(const QString &set);
    void searchFinished();

    QString m_root;
    Source m_source;
    quint32 m_zoomMask = 0;
    int m_revision = 0;
    QVector<Region> m_regions;
    QHash<QString, double> m_sizeRatio;  // per set: real size / typical size, learnt
    int m_sinceSpaceCheck = 0;

    QNetworkAccessManager *m_net;
    QString m_activeId;                  // region being downloaded
    TileWalker m_walker;
    QVector<Tile> m_retry;
    QHash<QNetworkReply *, Tile> m_replies;
    int m_failStreak = 0;
    bool m_pumpQueued = false;
    bool m_newTiles = false;
    qint64 m_holdUntil = 0;              // back off after errors (ms since epoch)

    QString m_deletingId;
    bool m_deleteQueued = false;
    TileWalker m_deleteWalker;

    QTimer m_saveTimer;
    QTimer m_notifyTimer;
    QTimer m_bumpTimer;

    QNetworkReply *m_searchReply = nullptr;
    QVector<Found> m_found;
    QString m_searchError;
};
