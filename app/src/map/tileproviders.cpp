#include "tileproviders.h"

#include <QCoreApplication>
#include <QFile>

namespace TileProviders {

const char *const kOsm = "osm";
const char *const kCustom = "custom";
const char *const kTomTom = "tomtom";
const char *const kOsmScout = "osmscout";

static QString trp(const char *text)
{
    return QCoreApplication::translate("TileProviders", text);
}

// URLs, zoom ranges, attribution and the offline rules are from each
// provider's own documentation and terms, checked in December 2026. Nearly
// all of them forbid fetching tiles ahead of what the user looks at, so
// offline downloads are off unless the terms plainly allow them.
static QVector<TileProvider> build()
{
    const QString noOffline = trp("%1 doesn't permit downloading areas for offline use.");
    QVector<TileProvider> list;
    {
        TileProvider p;
        p.id = QString::fromLatin1(kOsm);
        p.name = QStringLiteral("OpenStreetMap");
        p.url = QStringLiteral("https://tile.openstreetmap.org/{z}/{x}/{y}.png");
        p.maxZoom = 19;
        p.attribution = QStringLiteral("© OpenStreetMap contributors");
        p.about = trp("The standard OpenStreetMap style, from the project's donated servers.");
        // operations.osmfoundation.org/policies/tiles: "Offline use is not
        // permitted on tile.openstreetmap.org."
        p.offlineNote = noOffline.arg(trp("OpenStreetMap's tile server"));
        list.append(p);
    }
    {
        TileProvider p;
        p.id = QStringLiteral("osmfr");
        p.name = QStringLiteral("OpenStreetMap France");
        p.url = QStringLiteral("https://{s}.tile.openstreetmap.fr/osmfr/{z}/{x}/{y}.png");
        p.maxZoom = 20;
        p.attribution = QStringLiteral("© OpenStreetMap contributors, OSM France");
        p.about = trp("A clear road style with large labels, hosted by OpenStreetMap France.");
        p.offlineNote = noOffline.arg(p.name);
        list.append(p);
    }
    {
        TileProvider p;
        p.id = QStringLiteral("hot");
        p.name = QStringLiteral("Humanitarian");
        p.url = QStringLiteral("https://{s}.tile.openstreetmap.fr/hot/{z}/{x}/{y}.png");
        p.maxZoom = 20;
        p.attribution = QStringLiteral("© OpenStreetMap contributors, Humanitarian OSM Team, OSM France");
        p.about = trp("A calm, light style by the Humanitarian OpenStreetMap Team.");
        p.offlineNote = noOffline.arg(QStringLiteral("OpenStreetMap France"));
        list.append(p);
    }
    {
        TileProvider p;
        p.id = QStringLiteral("opentopomap");
        p.name = QStringLiteral("OpenTopoMap");
        p.url = QStringLiteral("https://{s}.tile.opentopomap.org/{z}/{x}/{y}.png");
        p.maxZoom = 17;
        p.attribution = QStringLiteral("© OpenStreetMap contributors, SRTM | © OpenTopoMap (CC-BY-SA)");
        p.about = trp("A topographic map with contour lines. Less sharp at street level.");
        p.offlineNote = noOffline.arg(p.name);
        list.append(p);
    }
    {
        TileProvider p;
        p.id = QStringLiteral("basemapat");
        p.name = QStringLiteral("basemap.at");
        p.url = QStringLiteral("https://mapsneu.wien.gv.at/basemap/geolandbasemap/normal/google3857/{z}/{y}/{x}.png");
        p.hiUrl = QStringLiteral("https://mapsneu.wien.gv.at/basemap/bmaphidpi/normal/google3857/{z}/{y}/{x}.jpeg");
        p.maxZoom = 19;
        p.attribution = QStringLiteral("Grundkarte: basemap.at");
        p.about = trp("Austria's official map (open data). Covers Austria only.");
        // basemap.at: CC-BY 4.0 open government data, offline use offered.
        p.bulkLimit = -1;
        p.lookAhead = 90;
        p.sizeFactor = 10.0; // relief shading: 45-60 KB a tile
        p.offlineNote = trp("basemap.at is open data and may be kept offline. It covers Austria only.");
        list.append(p);
    }
    {
        TileProvider p;
        p.id = QStringLiteral("stadia");
        p.name = QStringLiteral("Stadia Maps");
        p.url = QStringLiteral("https://tiles.stadiamaps.com/tiles/osm_bright/{z}/{x}/{y}.png?api_key={key}");
        p.nightUrl = QStringLiteral("https://tiles.stadiamaps.com/tiles/alidade_smooth_dark/{z}/{x}/{y}.png?api_key={key}");
        p.hiUrl = QStringLiteral("https://tiles.stadiamaps.com/tiles/osm_bright/{z}/{x}/{y}@2x.png?api_key={key}");
        p.hiNightUrl = QStringLiteral("https://tiles.stadiamaps.com/tiles/alidade_smooth_dark/{z}/{x}/{y}@2x.png?api_key={key}");
        p.keySite = QStringLiteral("client.stadiamaps.com");
        p.cacheGraceDays = 0;
        p.maxZoom = 20;
        p.attribution = QStringLiteral("© Stadia Maps © OpenMapTiles © OpenStreetMap");
        p.about = trp("A bright street style. Free key for personal use.");
        // Terms of service: offline caching in a mobile app, "not to exceed
        // 100MB cached at a time per device".
        p.bulkLimit = -1;
        p.byteLimit = 100LL * 1024 * 1024;
        p.lookAhead = 90;
        p.offlineNote = trp("Stadia Maps allows up to 100 MB of offline maps on one phone.");
        list.append(p);
    }
    {
        TileProvider p;
        p.id = QStringLiteral("thunderforest");
        p.name = QStringLiteral("Thunderforest Transport");
        p.url = QStringLiteral("https://api.thunderforest.com/transport/{z}/{x}/{y}.png?apikey={key}");
        p.nightUrl = QStringLiteral("https://api.thunderforest.com/transport-dark/{z}/{x}/{y}.png?apikey={key}");
        p.hiUrl = QStringLiteral("https://api.thunderforest.com/transport/{z}/{x}/{y}@2x.png?apikey={key}");
        p.hiNightUrl = QStringLiteral("https://api.thunderforest.com/transport-dark/{z}/{x}/{y}@2x.png?apikey={key}");
        p.keySite = QStringLiteral("thunderforest.com");
        p.cacheGraceDays = 0;
        p.maxZoom = 19;
        p.attribution = QStringLiteral("Maps © Thunderforest, Data © OpenStreetMap contributors");
        p.about = trp("A road and transit style. Free hobby key.");
        p.offlineNote = trp("Thunderforest permits downloads only on its paid plans.");
        list.append(p);
    }
    {
        TileProvider p;
        p.id = QString::fromLatin1(kTomTom);
        p.name = QStringLiteral("TomTom");
        p.url = QStringLiteral("https://api.tomtom.com/map/1/tile/basic/main/{z}/{x}/{y}.png?key={key}&tileSize=256");
        p.nightUrl = QStringLiteral("https://api.tomtom.com/map/1/tile/basic/night/{z}/{x}/{y}.png?key={key}&tileSize=256");
        p.hiUrl = QStringLiteral("https://api.tomtom.com/map/1/tile/basic/main/{z}/{x}/{y}.png?key={key}&tileSize=512");
        p.hiNightUrl = QStringLiteral("https://api.tomtom.com/map/1/tile/basic/night/{z}/{x}/{y}.png?key={key}&tileSize=512");
        p.keySite = QStringLiteral("developer.tomtom.com");
        p.cacheGraceDays = 0;
        p.maxZoom = 19;
        p.attribution = QStringLiteral("© TomTom");
        p.about = trp("TomTom's own road map. Uses the same key as live traffic.");
        p.offlineNote = noOffline.arg(p.name);
        list.append(p);
    }
    {
        TileProvider p;
        p.id = QStringLiteral("carto");
        p.name = QStringLiteral("CARTO Voyager");
        p.url = QStringLiteral("https://{s}.basemaps.cartocdn.com/rastertiles/voyager/{z}/{x}/{y}.png?key={key}");
        p.nightUrl = QStringLiteral("https://{s}.basemaps.cartocdn.com/rastertiles/dark_all/{z}/{x}/{y}.png?key={key}");
        p.hiUrl = QStringLiteral("https://{s}.basemaps.cartocdn.com/rastertiles/voyager/{z}/{x}/{y}@2x.png?key={key}");
        p.hiNightUrl = QStringLiteral("https://{s}.basemaps.cartocdn.com/rastertiles/dark_all/{z}/{x}/{y}@2x.png?key={key}");
        p.keySite = QStringLiteral("carto.com");
        p.cacheGraceDays = 0;
        p.maxZoom = 20;
        p.attribution = QStringLiteral("© OpenStreetMap contributors © CARTO");
        p.about = trp("A soft, uncluttered style. Needs a CARTO basemaps key.");
        p.offlineNote = noOffline.arg(QStringLiteral("CARTO"));
        list.append(p);
    }
    {
        TileProvider p;
        p.id = QString::fromLatin1(kOsmScout);
        p.name = trp("OSM Scout Server (offline)");
        p.url = QStringLiteral("http://127.0.0.1:8553/v1/tile?style=default&daylight=1&shift=0&scale=1&z={z}&x={x}&y={y}");
        p.nightUrl = QStringLiteral("http://127.0.0.1:8553/v1/tile?style=default&daylight=0&shift=0&scale=1&z={z}&x={x}&y={y}");
        p.hiUrl = QStringLiteral("http://127.0.0.1:8553/v1/tile?style=default&daylight=1&shift=0&scale=2&z={z}&x={x}&y={y}");
        p.hiNightUrl = QStringLiteral("http://127.0.0.1:8553/v1/tile?style=default&daylight=0&shift=0&scale=2&z={z}&x={x}&y={y}");
        p.maxZoom = 19;
        p.attribution = QStringLiteral("© OpenStreetMap contributors");
        p.about = trp("Whole countries, drawn on the phone with no connection. Needs the OSM Scout "
                      "Server app (Chum) with its raster tiles profile and the map data downloaded "
                      "there; that data dates from 2023.");
        p.offlineNote = trp("OSM Scout Server keeps its maps on the phone already: download "
                            "countries in its own app.");
        p.lookAhead = 90;   // it draws each tile on request: ask early
        list.append(p);
    }
    {
        TileProvider p;
        p.id = QString::fromLatin1(kCustom);
        p.name = trp("Custom tile server");
        p.maxZoom = 19;
        p.attribution = QStringLiteral("© OpenStreetMap contributors");
        p.about = trp("Any tile server with {z}/{x}/{y} URLs; put the API key in the URL, and {r} "
                      "where the server takes @2x for double-resolution tiles.");
        p.bulkLimit = -1;
        p.lookAhead = 90;
        p.parallel = 4;
        p.offlineNote = trp("Downloads come from your tile server. Make sure its terms allow that.");
        list.append(p);
    }
    return list;
}

const QVector<TileProvider> &all()
{
    static const QVector<TileProvider> list = build();
    return list;
}

const TileProvider &find(const QString &id)
{
    const QVector<TileProvider> &list = all();
    for (const TileProvider &p : list) {
        if (p.id == id)
            return p;
    }
    return list.first();
}

bool osmScoutInstalled()
{
    return QFile::exists(QStringLiteral("/usr/bin/harbour-osmscout-server"))
        || QFile::exists(QStringLiteral("/usr/bin/osmscout-server"));
}

}
