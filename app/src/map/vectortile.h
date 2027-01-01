#pragma once

#include <QByteArray>
#include <QString>
#include <QVector>

// A Mapbox vector tile in the OpenMapTiles layout, as OSM Scout Server hands
// them out, reduced to what the car map draws.
namespace VectorTile {

enum LayerId {
    Landcover, Landuse, Park, Water, Waterway, Aeroway, Building, Transportation, Boundary,
    WaterName, Place, TransportationName, Poi, AerodromeLabel, HouseNumber,
    LayerCount
};

enum class Shape : quint8 { None = 0, Points = 1, Lines = 2, Polygons = 3 };
enum class Level : quint8 { Ground, Bridge, Tunnel };

// The points of interest a driver looks for; the others are left out.
enum class PoiKind : quint8 { None, Fuel, Charging, Parking, Hospital, Station, Ferry, Police, Sight };

struct Point { qint32 x, y; };

struct Feature
{
    Shape shape = Shape::None;
    Level level = Level::Ground;
    PoiKind poi = PoiKind::None;
    qint8 stack = 0;            // "layer": which bridge lies above which
    qint8 oneway = 0;
    bool ramp = false;
    bool siding = false;        // of a railway: a yard, a spur
    bool intermittent = false;
    bool maritime = false;
    int rank = 99;
    int capital = 0;
    int adminLevel = 0;
    QByteArray cls;
    QByteArray sub;
    QString name;               // the local name; house numbers too
    QString ref;
    QVector<Point> points;      // in units of 1/extent of the tile
    QVector<int> ends;          // where each line or ring ends in points
};

struct Layer
{
    int extent = 4096;
    QVector<Feature> features;
};

struct Tile
{
    Layer layers[LayerCount];
    int bytes = 0;              // roughly what it takes in memory

    // The tile's own bytes (not compressed). False when they are not a
    // vector tile; nothing in them is trusted.
    bool decode(const QByteArray &data);
};

}
