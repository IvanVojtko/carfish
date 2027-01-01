#pragma once

#include <QImage>
#include <QSharedPointer>
#include <QString>
#include <QStringList>
#include <QVector>

#include "map/vectortile.h"

// Draws map tiles (as pictures) from vector tiles, in Carfish's own day and
// night style. Everything here may run on any thread.
namespace VectorPainter {

// Which tile of the map, by zoom level, column and row.
struct TileId
{
    int z = 0, x = 0, y = 0;
    bool operator==(const TileId &o) const { return z == o.z && x == o.x && y == o.y; }
    // The coarser tile that holds this one.
    TileId parent(int zoom) const { return zoom >= z ? *this : TileId{ zoom, x >> (z - zoom), y >> (z - zoom) }; }
};

// The finest level vector tiles come in; finer pictures are drawn from it.
constexpr int kDataZoom = 14;

// One piece of text, road sign or symbol, and where it wants to be.
struct Label
{
    enum Kind : quint8 { Text, Road, Shield, Symbol };
    Kind kind = Text;
    VectorTile::PoiKind poi = VectorTile::PoiKind::None;
    quint8 tone = 0;            // which colour, see vectorpainter.cpp
    int priority = 0;           // lower goes first
    int rank = 0;
    double x = 0, y = 0;        // the centre, in pixels from its data tile's corner
    double angle = 0;           // degrees, along the road
    double textDy = 0;          // a symbol's text sits this far below it
    double width = 0, height = 0;   // of the text
    int pixelSize = 0;
    QStringList lines;
};

// The labels a data tile has to offer on zoom level z, with `tilePx` pixels
// per map tile. The same for day and night, and for every picture cut from
// the data tile, so it is worth keeping.
QVector<Label> labels(const VectorTile::Tile &tile, const TileId &dataId, int z, int tilePx);

// A data tile's labels, and for which part of the map to use them: where a
// fine tile is missing, a coarser one stands in for just that spot.
struct LabelSource
{
    TileId dataId;
    TileId area;
    QSharedPointer<const QVector<Label>> labels;
};

// The picture of map tile `id`, tilePx pixels wide, from the data tile that
// holds it (or a coarser one) and the labels of the tiles around it. Two
// neighbouring pictures agree on every label that crosses their edge.
QImage render(const TileId &id, int tilePx, bool night, const VectorTile::Tile &tile,
              const TileId &dataId, const QVector<LabelSource> &around);

// Just the ground, for where there is no map at all.
QColor groundColor(bool night);

// Lines cut to a rectangle (x0, y0)-(x1, y1); exposed for the test.
struct PointD { double x, y; };
QVector<QVector<PointD>> clipLine(const QVector<PointD> &line, double x0, double y0, double x1, double y1);
QVector<PointD> clipRing(const QVector<PointD> &ring, double x0, double y0, double x1, double y1);

}
