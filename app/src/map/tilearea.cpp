#include "tilearea.h"

#include <QtMath>

#include <algorithm>
#include <cmath>

double TileArea::mercX(double lon)
{
    return (lon + 180.0) / 360.0;
}

double TileArea::mercY(double lat)
{
    const double l = qBound(-85.0511, lat, 85.0511) * M_PI / 180.0;
    return (1.0 - std::log(std::tan(l) + 1.0 / std::cos(l)) / M_PI) / 2.0;
}

void TileArea::addRing(const QVector<QPointF> &lonLat)
{
    if (lonLat.size() < 3)
        return;
    m_rings.append(lonLat);
    const int n = lonLat.size();
    for (int i = 0; i < n; ++i) {
        const QPointF &a = lonLat.at(i);
        const QPointF &b = lonLat.at((i + 1) % n);
        const Edge e { mercX(a.x()), mercY(a.y()), mercX(b.x()), mercY(b.y()) };
        if (e.x0 == e.x1 && e.y0 == e.y1)
            continue;
        m_edges.append(e);
        const double left = qMin(e.x0, e.x1), right = qMax(e.x0, e.x1);
        const double top = qMin(e.y0, e.y1), bottom = qMax(e.y0, e.y1);
        if (m_edges.size() == 1) {
            m_left = left; m_top = top; m_right = right; m_bottom = bottom;
        } else {
            m_left = qMin(m_left, left); m_top = qMin(m_top, top);
            m_right = qMax(m_right, right); m_bottom = qMax(m_bottom, bottom);
        }
    }
}

void TileArea::addBox(double south, double west, double north, double east)
{
    addRing({ QPointF(west, south), QPointF(east, south), QPointF(east, north), QPointF(west, north) });
}

double TileArea::areaKm2() const
{
    if (isEmpty())
        return 0;
    // Mercator stretches by 1/cos(lat); undo it at the box's middle latitude.
    const double yMid = (m_top + m_bottom) / 2;
    const double lat = std::atan(std::sinh(M_PI * (1.0 - 2.0 * yMid)));
    const double world = 40075.0 * std::cos(lat);
    return (m_right - m_left) * world * (m_bottom - m_top) * world;
}

QVector<int> TileArea::allEdges() const
{
    QVector<int> all(m_edges.size());
    for (int i = 0; i < all.size(); ++i)
        all[i] = i;
    return all;
}

// Does the segment touch the axis-aligned rectangle (Liang-Barsky clip)?
static bool segmentTouchesRect(double x0, double y0, double x1, double y1,
                               double left, double top, double right, double bottom)
{
    double t0 = 0.0, t1 = 1.0;
    const double dx = x1 - x0, dy = y1 - y0;
    const double p[4] = { -dx, dx, -dy, dy };
    const double q[4] = { x0 - left, right - x0, y0 - top, bottom - y0 };
    for (int i = 0; i < 4; ++i) {
        if (p[i] == 0.0) {
            if (q[i] < 0.0)
                return false;
        } else {
            const double t = q[i] / p[i];
            if (p[i] < 0.0) {
                if (t > t1)
                    return false;
                t0 = qMax(t0, t);
            } else {
                if (t < t0)
                    return false;
                t1 = qMin(t1, t);
            }
        }
    }
    return true;
}

bool TileArea::contains(double px, double py) const
{
    bool in = false;
    for (const Edge &e : m_edges) {
        if ((e.y0 > py) != (e.y1 > py)) {
            const double x = e.x0 + (py - e.y0) / (e.y1 - e.y0) * (e.x1 - e.x0);
            if (px < x)
                in = !in;
        }
    }
    return in;
}

// How a tile lies against the area. Only the edges that crossed the parent
// tile can cross this one, so each level tests a shrinking list.
TileArea::Cover TileArea::classify(int z, int x, int y, const QVector<int> &candidates,
                                   QVector<int> *hit) const
{
    const double s = std::ldexp(1.0, -z);
    const double left = x * s, top = y * s, right = left + s, bottom = top + s;
    if (right < m_left || left > m_right || bottom < m_top || top > m_bottom)
        return Outside;
    hit->clear();
    for (int i : candidates) {
        const Edge &e = m_edges.at(i);
        if (segmentTouchesRect(e.x0, e.y0, e.x1, e.y1, left, top, right, bottom))
            hit->append(i);
    }
    if (!hit->isEmpty())
        return Partial;
    return contains(left + s / 2, top + s / 2) ? Inside : Outside;
}

void TileArea::walkCount(int z, int x, int y, const QVector<int> &cand, int minZoom, int maxZoom,
                         QVector<qint64> &out) const
{
    QVector<int> hit;
    const Cover c = classify(z, x, y, cand, &hit);
    if (c == Outside)
        return;
    if (z >= minZoom)
        ++out[z];
    if (z >= maxZoom)
        return;
    if (c == Inside) {
        for (int l = z + 1; l <= maxZoom; ++l) {
            if (l >= minZoom)
                out[l] += qint64(1) << (2 * (l - z));
        }
        return;
    }
    for (int i = 0; i < 4; ++i)
        walkCount(z + 1, x * 2 + (i & 1), y * 2 + (i >> 1), hit, minZoom, maxZoom, out);
}

QVector<qint64> TileArea::countByZoom(int minZoom, int maxZoom) const
{
    QVector<qint64> out(qMax(0, maxZoom) + 1, 0);
    if (!isEmpty() && maxZoom >= minZoom)
        walkCount(0, 0, 0, allEdges(), qMax(0, minZoom), maxZoom, out);
    return out;
}

qint64 TileArea::countTiles(int minZoom, int maxZoom) const
{
    qint64 n = 0;
    for (qint64 c : countByZoom(minZoom, maxZoom))
        n += c;
    return n;
}

bool TileArea::touches(int z, int x, int y) const
{
    if (isEmpty())
        return false;
    const double s = std::ldexp(1.0, -z);
    const double left = x * s, top = y * s, right = left + s, bottom = top + s;
    if (right < m_left || left > m_right || bottom < m_top || top > m_bottom)
        return false;
    for (const Edge &e : m_edges) {
        if (segmentTouchesRect(e.x0, e.y0, e.x1, e.y1, left, top, right, bottom))
            return true;
    }
    return contains(left + s / 2, top + s / 2);
}

void TileArea::walkBlocks(int z, int x, int y, const QVector<int> &cand, int zoom,
                          QVector<Block> &out) const
{
    QVector<int> hit;
    const Cover c = classify(z, x, y, cand, &hit);
    if (c == Outside)
        return;
    if (z == zoom || c == Inside) {
        const int shift = zoom - z;
        out.append({ x << shift, y << shift, ((x + 1) << shift) - 1, ((y + 1) << shift) - 1 });
        return;
    }
    for (int i = 0; i < 4; ++i)
        walkBlocks(z + 1, x * 2 + (i & 1), y * 2 + (i >> 1), hit, zoom, out);
}

QVector<TileArea::Block> TileArea::blocks(int zoom) const
{
    QVector<Block> out;
    if (!isEmpty() && zoom >= 0)
        walkBlocks(0, 0, 0, allEdges(), zoom, out);
    return out;
}

TileWalker::TileWalker(const TileArea &area, int minZoom, int maxZoom)
    : m_area(area)
    , m_zoom(qMax(0, minZoom))
    , m_maxZoom(maxZoom)
{
}

void TileWalker::loadLevel()
{
    m_blocks = m_area.blocks(m_zoom);
    m_block = 0;
    m_loaded = true;
    if (!m_blocks.isEmpty()) {
        m_x = m_blocks.first().x0;
        m_y = m_blocks.first().y0;
    }
}

bool TileWalker::next(int *z, int *x, int *y)
{
    while (m_zoom <= m_maxZoom) {
        if (!m_loaded)
            loadLevel();
        if (m_block < m_blocks.size()) {
            const TileArea::Block &b = m_blocks.at(m_block);
            *z = m_zoom;
            *x = m_x;
            *y = m_y;
            if (++m_x > b.x1) {
                m_x = b.x0;
                if (++m_y > b.y1) {
                    if (++m_block < m_blocks.size()) {
                        m_x = m_blocks.at(m_block).x0;
                        m_y = m_blocks.at(m_block).y0;
                    }
                }
            }
            return true;
        }
        ++m_zoom;
        m_loaded = false;
        m_blocks.clear();
    }
    return false;
}
