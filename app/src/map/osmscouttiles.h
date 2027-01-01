#pragma once

#include <QQuickAsyncImageProvider>
#include <QSharedPointer>
#include <functional>

class OsmScoutLoader;

// The map from OSM Scout Server, as tile pictures for the car map:
//   image://osmscout/<day|night>/<1|2>/<z>/<x>/<y>      (2: 512 pixels)
//
// Version 4 of the server no longer draws tiles; it only hands out vector
// tiles. They are fetched from it and drawn here, on threads of their own.
// An older server whose profile has picture tiles only is asked for those.
//
// A tile asked for while the server doesn't answer (it is still starting, or
// was closed) waits for it instead of failing, so the map fills by itself.
class OsmScoutTiles : public QQuickAsyncImageProvider
{
public:
    enum Event {
        NoServer,               // nothing answers; comes again every 10 s
        Serving,                // the first tile since the start, or since NoServer
        PicturesOnly,           // vector tiles are off there: using its pictures
        NoTiles,                // neither: the server's profile has no map
        NoMapHere               // nothing downloaded for the place, once per start
    };
    // Called from the loading threads.
    using Observer = std::function<void(Event)>;

    explicit OsmScoutTiles(const QString &server = QStringLiteral("http://127.0.0.1:8553"),
                           const Observer &observer = Observer());
    ~OsmScoutTiles() override;

    QQuickImageResponse *requestImageResponse(const QString &id, const QSize &requestedSize) override;

    static const char *const kName;     // "osmscout"

private:
    QSharedPointer<OsmScoutLoader> m_loader;
};
