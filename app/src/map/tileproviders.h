#pragma once

#include <QString>
#include <QVector>

// A map tile provider the user can pick on the phone.
struct TileProvider
{
    QString id;
    QString name;
    // {z}/{x}/{y} template; {s} = a server letter, {key} = the user's API key.
    QString url;
    // The provider's own dark style, same fields as url ("" = none: the car
    // map then dims the day tiles at night).
    QString nightUrl;
    // The same two in double resolution (512-pixel tiles), where the
    // provider has them ("" = none). The car map then draws each tile twice
    // the size, one zoom level out: the same area, text and roads twice as
    // large, and sharp.
    QString hiUrl;
    QString hiNightUrl;
    // Where a key comes from ("" = none needed).
    QString keySite;
    int maxZoom = 19;
    QString attribution;
    // Offline downloads, by the provider's own terms: the most tiles one
    // download may take (0 = not allowed, -1 = no limit) and the most bytes
    // one phone may keep (0 = no limit).
    qint64 bulkLimit = 0;
    qint64 byteLimit = 0;
    // One line for the settings page, and why downloads are (not) allowed.
    QString about;
    QString offlineNote;
    int parallel = 2;
    // Days a cached tile may be shown past its HTTP expiry. 0 for commercial
    // providers, whose terms cap caching at what their headers say.
    int cacheGraceDays = 30;
    // Tile weight next to a plain street map, for download size estimates.
    double sizeFactor = 1.0;
    // Seconds of driving the car map may load ahead of the car (along the
    // route, or straight on). 0 where the terms allow no fetching beyond the
    // view and a margin: tile.openstreetmap.org says so in as many words
    // ("must not ... offer prefetch features"), and the other public servers
    // ask for the same restraint.
    int lookAhead = 0;

    bool needsKey() const { return !keySite.isEmpty(); }
};

namespace TileProviders {

const QVector<TileProvider> &all();
// Never null: an unknown id gives OpenStreetMap.
const TileProvider &find(const QString &id);

extern const char *const kOsm;        // "osm"
extern const char *const kCustom;     // "custom": the user's own tile URL
extern const char *const kTomTom;     // "tomtom": shares the traffic key
extern const char *const kOsmScout;   // "osmscout": OSM Scout Server on the phone

// OSM Scout Server is installed on this phone.
bool osmScoutInstalled();

}
