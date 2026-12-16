#pragma once

#include <QPointF>
#include <QRectF>
#include <QVector>

// The outline of an area to keep offline (a country, a region, a town) and
// the map tiles that cover it.
//
// Coordinates are normalised Web-Mercator: x and y in [0,1), x east from the
// antimeridian, y south from ~85°N, so tile (z, x, y) is the square of side
// 2^-z at (x, y) * 2^-z. The rings fill by the even-odd rule, which handles
// holes and multi-part areas alike.
class TileArea
{
public:
    TileArea() = default;

    static double mercX(double lon);
    static double mercY(double lat);

    void addRing(const QVector<QPointF> &lonLat);         // (lon, lat) points
    void addBox(double south, double west, double north, double east);
    bool isEmpty() const { return m_edges.isEmpty(); }
    // Normalised Mercator. (Kept as doubles inside: qreal is float on 32-bit.)
    QRectF bounds() const { return QRectF(QPointF(m_left, m_top), QPointF(m_right, m_bottom)); }
    double areaKm2() const;                               // of the bounding box

    // The rings as (lon, lat) points, for saving.
    QVector<QVector<QPointF>> rings() const { return m_rings; }

    // Tiles of zoom levels minZoom..maxZoom that touch the area.
    qint64 countTiles(int minZoom, int maxZoom) const;
    // Per zoom level (index = zoom); levels outside the range are 0.
    QVector<qint64> countByZoom(int minZoom, int maxZoom) const;
    bool touches(int z, int x, int y) const;

    // A rectangle of tiles on one zoom level.
    struct Block { int x0, y0, x1, y1; };
    // The tiles of one zoom level as non-overlapping blocks (large blocks
    // where a whole parent tile lies inside the area).
    QVector<Block> blocks(int zoom) const;

private:
    struct Edge { double x0, y0, x1, y1; };
    enum Cover { Outside, Partial, Inside };

    Cover classify(int z, int x, int y, const QVector<int> &candidates, QVector<int> *hit) const;
    bool contains(double px, double py) const;
    void walkCount(int z, int x, int y, const QVector<int> &cand, int minZoom, int maxZoom,
                   QVector<qint64> &out) const;
    void walkBlocks(int z, int x, int y, const QVector<int> &cand, int zoom, QVector<Block> &out) const;
    QVector<int> allEdges() const;

    QVector<QVector<QPointF>> m_rings;
    QVector<Edge> m_edges;
    double m_left = 0, m_top = 0, m_right = 0, m_bottom = 0;
};

// Walks the tiles of an area level by level, coarse levels first, without
// holding the whole list (a country at street level is hundreds of thousands
// of tiles).
class TileWalker
{
public:
    TileWalker() = default;
    TileWalker(const TileArea &area, int minZoom, int maxZoom);

    bool next(int *z, int *x, int *y);
    bool atEnd() const { return m_zoom > m_maxZoom; }

private:
    void loadLevel();

    TileArea m_area;
    int m_zoom = 0;
    int m_maxZoom = -1;
    QVector<TileArea::Block> m_blocks;
    int m_block = 0;
    int m_x = 0;
    int m_y = 0;
    bool m_loaded = false;
};
