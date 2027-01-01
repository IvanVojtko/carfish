#include "vectorpainter.h"

#include <QFont>
#include <QFontMetricsF>
#include <QGuiApplication>
#include <QHash>
#include <QPainter>
#include <QPainterPath>
#include <algorithm>
#include <cmath>

using namespace VectorTile;

namespace VectorPainter {

namespace {

// ------------------------------------------------------------------- style

enum Tone : quint8 { ToneCity, ToneTown, ToneMinor, ToneWater, ToneRoad, TonePoi, ToneCount };

struct Style
{
    QColor ground, residential, industrial, farmland, grass, wood, sand, ice, rock, wetland;
    QColor park, cemetery, hospital, school, sports;
    QColor water, building, buildingEdge;
    QColor runway;
    QColor motorway, motorwayEdge, major, majorEdge, second, secondEdge, minor, minorEdge;
    QColor service, path, rail, ferry, tunnel, pier;
    QColor border;
    QColor text[ToneCount], halo;
    QColor shieldMajor, shieldMajorText, shield, shieldText, shieldEdge;
    QColor arrow;
};

const Style &style(bool night)
{
    static const Style day = [] {
        Style s;
        s.ground = "#f4f2ee"; s.residential = "#eeebe6"; s.industrial = "#ebe7ea"; s.farmland = "#f3f0e0";
        s.grass = "#dcebc9"; s.wood = "#c6dfb4"; s.sand = "#f4ebc4"; s.ice = "#ffffff"; s.rock = "#e6e2dc";
        s.wetland = "#d6e6d8";
        s.park = "#d3e8c0"; s.cemetery = "#d5ddcd"; s.hospital = "#f8e1e3"; s.school = "#efe8dc"; s.sports = "#cfe5c6";
        s.water = "#a5cbe8"; s.building = "#e1dbd2"; s.buildingEdge = "#cfc8bd"; s.runway = "#dcd9e2";
        s.motorway = "#f6b26b"; s.motorwayEdge = "#cf8236"; s.major = "#fbd88a"; s.majorEdge = "#d0a24a";
        s.second = "#fdf0b8"; s.secondEdge = "#cdbd80"; s.minor = "#ffffff"; s.minorEdge = "#cbc5bb";
        s.service = "#ffffff"; s.path = "#cdbfae"; s.rail = "#a7a3a0"; s.ferry = "#6f93b5"; s.tunnel = "#efece6";
        s.pier = "#f4f2ee";
        s.border = "#8f7fa3";
        s.text[ToneCity] = "#1d2329"; s.text[ToneTown] = "#333b43"; s.text[ToneMinor] = "#5b646d";
        s.text[ToneWater] = "#3c6f99"; s.text[ToneRoad] = "#3f4347"; s.text[TonePoi] = "#4c5760";
        s.halo = QColor(255, 255, 255, 225);
        s.shieldMajor = "#2b66a8"; s.shieldMajorText = "#ffffff"; s.shield = "#ffffff"; s.shieldText = "#2c3238";
        s.shieldEdge = "#8a9199"; s.arrow = QColor(70, 78, 86, 150);
        return s;
    }();
    static const Style dark = [] {
        Style s;
        s.ground = "#1b2127"; s.residential = "#1f252c"; s.industrial = "#22272f"; s.farmland = "#1d2425";
        s.grass = "#1c2c27"; s.wood = "#1a2f27"; s.sand = "#2a2a25"; s.ice = "#2b343c"; s.rock = "#24292e";
        s.wetland = "#1b2b2c";
        s.park = "#1b3129"; s.cemetery = "#212c29"; s.hospital = "#2e262c"; s.school = "#25282c"; s.sports = "#1e322b";
        s.water = "#0f2c42"; s.building = "#272e36"; s.buildingEdge = "#323a43"; s.runway = "#2d323c";
        s.motorway = "#a87a3f"; s.motorwayEdge = "#15191e"; s.major = "#84704b"; s.majorEdge = "#15191e";
        s.second = "#66686a"; s.secondEdge = "#15191e"; s.minor = "#454e57"; s.minorEdge = "#171c21";
        s.service = "#39424a"; s.path = "#413f3b"; s.rail = "#59616a"; s.ferry = "#3f6485"; s.tunnel = "#2a3138";
        s.pier = "#1b2127";
        s.border = "#7d6f94";
        s.text[ToneCity] = "#f2f5f7"; s.text[ToneTown] = "#d9dfe4"; s.text[ToneMinor] = "#a7b1ba";
        s.text[ToneWater] = "#7fb0d6"; s.text[ToneRoad] = "#d3d9de"; s.text[TonePoi] = "#bac4cc";
        s.halo = QColor(16, 20, 24, 215);
        s.shieldMajor = "#2f5f93"; s.shieldMajorText = "#f2f5f7"; s.shield = "#2c343c"; s.shieldText = "#d9dfe4";
        s.shieldEdge = "#5b6670"; s.arrow = QColor(210, 218, 225, 130);
        return s;
    }();
    return night ? dark : day;
}

enum RoadClass { Motorway, Trunk, Primary, Secondary, Tertiary, Minor, Service, Track, Path, Pier, Rail, Transit,
                 FerryLine, RoadClassCount, NoRoad = -1 };

RoadClass roadClass(const Feature &f)
{
    static const struct { const char *name; RoadClass cls; } names[] = {
        { "motorway", Motorway }, { "trunk", Trunk }, { "primary", Primary }, { "secondary", Secondary },
        { "tertiary", Tertiary }, { "minor", Minor }, { "service", Service }, { "track", Track },
        { "path", Path }, { "pier", Pier }, { "rail", Rail }, { "transit", Transit }, { "ferry", FerryLine },
        { "busway", Service }, { "bus_guideway", Service }, { "raceway", Minor }, { "minor_road", Minor },
    };
    for (const auto &e : names)
        if (f.cls == e.name)
            return e.cls;
    return NoRoad;
}

struct Stop { double zoom, width; };

double interpolate(const QVector<Stop> &stops, double z)
{
    if (stops.isEmpty() || z < stops.first().zoom)
        return 0;
    for (int i = 1; i < stops.size(); ++i) {
        const Stop &a = stops.at(i - 1), &b = stops.at(i);
        if (z <= b.zoom)
            return a.width + (b.width - a.width) * (z - a.zoom) / (b.zoom - a.zoom);
    }
    return stops.last().width;
}

// Road widths on map zoom z, in pixels of a 256-pixel tile; 0 = not drawn.
double roadWidth(RoadClass c, int z)
{
    static const QVector<Stop> w[RoadClassCount] = {
        /* Motorway  */ { { 5, .8 }, { 7, 1.3 }, { 9, 2 }, { 11, 3 }, { 13, 5 }, { 14, 6.2 }, { 15, 8 }, { 16, 11 }, { 17, 16 }, { 18, 27 }, { 19, 46 } },
        /* Trunk     */ { { 6, .7 }, { 8, 1.2 }, { 10, 2 }, { 11, 2.8 }, { 13, 4.8 }, { 14, 6 }, { 15, 8 }, { 16, 11 }, { 17, 16 }, { 18, 27 }, { 19, 46 } },
        /* Primary   */ { { 7, .7 }, { 9, 1.2 }, { 11, 2.3 }, { 13, 4.3 }, { 14, 5.5 }, { 15, 7.5 }, { 16, 10 }, { 17, 15 }, { 18, 25 }, { 19, 43 } },
        /* Secondary */ { { 9, .8 }, { 11, 1.8 }, { 13, 3.6 }, { 14, 4.8 }, { 15, 6.6 }, { 16, 9 }, { 17, 13.5 }, { 18, 22 }, { 19, 39 } },
        /* Tertiary  */ { { 10, .7 }, { 12, 1.7 }, { 13, 2.8 }, { 14, 4 }, { 15, 5.8 }, { 16, 8 }, { 17, 12 }, { 18, 20 }, { 19, 36 } },
        /* Minor     */ { { 12, .7 }, { 13, 1.5 }, { 14, 2.5 }, { 15, 4.4 }, { 16, 7 }, { 17, 11 }, { 18, 18 }, { 19, 33 } },
        /* Service   */ { { 14, 1.1 }, { 15, 2.2 }, { 16, 3.6 }, { 17, 6 }, { 18, 10 }, { 19, 18 } },
        /* Track     */ { { 14, .9 }, { 15, 1.2 }, { 16, 1.8 }, { 17, 2.6 }, { 18, 4 }, { 19, 6 } },
        /* Path      */ { { 17, 1 }, { 18, 2.4 }, { 19, 4 } },
        /* Pier      */ { { 14, 1.5 }, { 16, 3 }, { 19, 12 } },
        /* Rail      */ { { 9, .6 }, { 12, .9 }, { 14, 1.3 }, { 16, 2 }, { 18, 3.2 }, { 19, 4.5 } },
        /* Transit   */ { { 14, .8 }, { 16, 1.2 }, { 19, 2.5 } },
        /* Ferry     */ { { 8, .8 }, { 14, 1.1 }, { 19, 2 } },
    };
    return c == NoRoad ? 0 : interpolate(w[c], z);
}

// The seam on each side of a road, 0 where the road is too thin for one.
double edgeWidth(double width) { return width < 1.6 ? 0 : width < 4 ? .7 : width < 12 ? 1 : 1.4; }

// ---------------------------------------------------------------- geometry

// From a data tile's units to the pixels of a picture.
struct View
{
    double span = 256;          // the data tile's width, in pixels
    double scale = 1;           // pixels per unit of the layer at hand
    double ox = 0, oy = 0;      // the picture's corner, in pixels from the data tile's
    double size = 256;          // of the picture
    double k = 1;               // pixels per pixel of a 256-pixel tile
    int z = 0;
    bool cut = false;           // the data tile reaches (much) farther than the picture

    View on(const Layer &l) const { View v = *this; v.scale = span / l.extent; return v; }
    PointD map(const Point &p) const { return { p.x * scale - ox, p.y * scale - oy }; }
};

struct Box
{
    double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
    void add(const PointD &p)
    {
        x0 = std::min(x0, p.x); y0 = std::min(y0, p.y);
        x1 = std::max(x1, p.x); y1 = std::max(y1, p.y);
    }
    bool touches(double size, double margin) const
    {
        return x1 >= -margin && y1 >= -margin && x0 <= size + margin && y0 <= size + margin;
    }
};

QPointF pointF(const PointD &p) { return QPointF(qreal(p.x), qreal(p.y)); }

// One line or ring of a feature, as far as the picture (and a margin) needs it.
bool partOf(const Feature &f, int part, const View &v, double margin, QVector<PointD> *out)
{
    const int from = part ? f.ends.at(part - 1) : 0, to = f.ends.at(part);
    out->clear();
    Box box;
    for (int i = from; i < to; ++i) {
        const PointD p = v.map(f.points.at(i));
        box.add(p);
        // Points closer than a third of a pixel add nothing but work.
        if (!out->isEmpty() && i + 1 < to) {
            const PointD &q = out->last();
            if (std::abs(q.x - p.x) + std::abs(q.y - p.y) < .33)
                continue;
        }
        out->append(p);
    }
    return out->size() > 1 && box.touches(v.size, margin);
}

void addRings(QPainterPath *path, const Feature &f, const View &v)
{
    QVector<PointD> ring;
    for (int i = 0; i < f.ends.size(); ++i) {
        if (!partOf(f, i, v, 2, &ring) || ring.size() < 3)
            continue;
        if (v.cut)
            ring = clipRing(ring, -8, -8, v.size + 8, v.size + 8);
        if (ring.size() < 3)
            continue;
        path->moveTo(pointF(ring.first()));
        for (int j = 1; j < ring.size(); ++j)
            path->lineTo(pointF(ring.at(j)));
        path->closeSubpath();
    }
}

void addLines(QPainterPath *path, const Feature &f, const View &v, double margin)
{
    QVector<PointD> line;
    const double lo = -margin, hi = v.size + margin;
    for (int i = 0; i < f.ends.size(); ++i) {
        if (!partOf(f, i, v, margin, &line))
            continue;
        const QVector<QVector<PointD>> pieces = v.cut ? clipLine(line, lo, lo, hi, hi)
                                                      : QVector<QVector<PointD>>{ line };
        for (const QVector<PointD> &p : pieces) {
            path->moveTo(pointF(p.first()));
            for (int j = 1; j < p.size(); ++j)
                path->lineTo(pointF(p.at(j)));
        }
    }
}

void stroke(QPainter &p, const QPainterPath &path, const QColor &color, double width,
            const QVector<qreal> &dash = {}, Qt::PenCapStyle cap = Qt::RoundCap)
{
    if (path.isEmpty() || width <= 0)
        return;
    QPen pen(color, qreal(width), Qt::SolidLine, dash.isEmpty() ? cap : Qt::FlatCap, Qt::RoundJoin);
    if (!dash.isEmpty())
        pen.setDashPattern(dash);
    // Line by line: Qt is several times slower with all of them in one path.
    QPainterPath line;
    const int n = path.elementCount();
    for (int i = 0; i < n; ++i) {
        const QPainterPath::Element e = path.elementAt(i);
        if (e.isMoveTo()) {
            if (line.elementCount() > 1)
                p.strokePath(line, pen);
            line = QPainterPath(e);
        } else {
            line.lineTo(e);
        }
    }
    if (line.elementCount() > 1)
        p.strokePath(line, pen);
}

// -------------------------------------------------------------- the ground

void paintAreas(QPainter &p, const Tile &t, const View &v, const Style &s)
{
    // Areas of one colour are one path: fewer, larger fills.
    struct Fill { QColor color; QPainterPath path; };
    QVector<Fill> fills;
    auto into = [&fills](const QColor &c) -> QPainterPath & {
        for (Fill &f : fills)
            if (f.color == c)
                return f.path;
        fills.append({ c, QPainterPath() });
        fills.last().path.setFillRule(Qt::WindingFill);
        return fills.last().path;
    };
    auto flush = [&] {
        for (const Fill &f : fills)
            p.fillPath(f.path, f.color);
        fills.clear();
    };

    const View lu = v.on(t.layers[Landuse]), lc = v.on(t.layers[Landcover]), pk = v.on(t.layers[Park]);
    for (const Feature &f : t.layers[Landuse].features) {
        if (f.shape != Shape::Polygons)
            continue;
        const QByteArray &c = f.cls;
        if (c == "residential" || c == "suburb" || c == "quarter" || c == "neighbourhood")
            addRings(&into(s.residential), f, lu);
        else if (c == "industrial" || c == "commercial" || c == "retail" || c == "railway" || c == "garages")
            addRings(&into(s.industrial), f, lu);
    }
    flush();
    for (const Feature &f : t.layers[Landcover].features) {
        if (f.shape != Shape::Polygons)
            continue;
        const QByteArray &c = f.cls;
        const QColor col = c == "wood" ? s.wood : c == "grass" ? s.grass : c == "farmland" ? s.farmland
                         : c == "sand" ? s.sand : c == "ice" ? s.ice : c == "rock" ? s.rock
                         : c == "wetland" ? s.wetland : QColor();
        if (col.isValid())
            addRings(&into(col), f, lc);
    }
    flush();
    for (const Feature &f : t.layers[Landuse].features) {
        if (f.shape != Shape::Polygons)
            continue;
        const QByteArray &c = f.cls;
        const QColor col = c == "cemetery" ? s.cemetery : c == "hospital" ? s.hospital
                         : c == "school" || c == "university" || c == "college" || c == "kindergarten" ? s.school
                         : c == "pitch" || c == "playground" || c == "stadium" || c == "track" ? s.sports : QColor();
        if (col.isValid() && v.z >= 12)
            addRings(&into(col), f, lu);
    }
    flush();
    // Nature reserves cover whole regions: a tint at most, and only from far.
    if (v.z <= 11) {
        QColor tint = s.park;
        tint.setAlpha(110);
        for (const Feature &f : t.layers[Park].features)
            if (f.shape == Shape::Polygons)
                addRings(&into(tint), f, pk);
        flush();
    }
}

void paintWater(QPainter &p, const Tile &t, const View &v, const Style &s)
{
    const double river = interpolate({ { 7, .6 }, { 10, 1.2 }, { 13, 2.2 }, { 15, 4 }, { 17, 8 }, { 19, 20 } }, v.z);
    const double stream = interpolate({ { 12, .5 }, { 14, 1 }, { 16, 2 }, { 19, 6 } }, v.z);
    QPainterPath rivers, streams;
    for (const Feature &f : t.layers[Waterway].features) {
        if (f.shape != Shape::Lines || f.level == Level::Tunnel)
            continue;
        addLines(f.cls == "river" ? &rivers : &streams, f, v.on(t.layers[Waterway]), 12 * v.k);
    }
    stroke(p, streams, s.water, stream * v.k);
    stroke(p, rivers, s.water, river * v.k);
    for (const Feature &f : t.layers[Water].features) {
        if (f.shape != Shape::Polygons || f.level == Level::Tunnel || f.cls == "swimming_pool")
            continue;
        QPainterPath path;              // one each: lakes lie in the sea's holes
        path.setFillRule(Qt::WindingFill);
        addRings(&path, f, v.on(t.layers[Water]));
        p.fillPath(path, s.water);
    }
}

void paintAeroways(QPainter &p, const Tile &t, const View &view, const Style &s)
{
    const View v = view.on(t.layers[Aeroway]);
    QPainterPath areas, runways, taxiways;
    areas.setFillRule(Qt::WindingFill);
    for (const Feature &f : t.layers[Aeroway].features) {
        if (f.shape == Shape::Polygons && (f.cls == "runway" || f.cls == "taxiway" || f.cls == "apron"))
            addRings(&areas, f, v);
        else if (f.shape == Shape::Lines)
            addLines(f.cls == "runway" ? &runways : &taxiways, f, v, 40 * v.k);
    }
    p.fillPath(areas, s.runway);
    stroke(p, taxiways, s.runway, interpolate({ { 11, .5 }, { 14, 2 }, { 17, 10 }, { 19, 30 } }, v.z) * v.k);
    stroke(p, runways, s.runway, interpolate({ { 9, 1 }, { 11, 2.5 }, { 14, 9 }, { 17, 50 }, { 19, 160 } }, v.z) * v.k,
           {}, Qt::FlatCap);
}

void paintBuildings(QPainter &p, const Tile &t, const View &view, const Style &s)
{
    const View v = view.on(t.layers[Building]);
    if (v.z < 14)
        return;
    for (const Feature &f : t.layers[Building].features) {
        if (f.shape != Shape::Polygons)
            continue;
        QPainterPath path;
        path.setFillRule(Qt::WindingFill);
        addRings(&path, f, v);
        if (path.isEmpty())
            continue;
        p.fillPath(path, s.building);
        if (v.z >= 15)
            p.strokePath(path, QPen(s.buildingEdge, qreal(.8 * v.k)));
    }
}

// ------------------------------------------------------------------- roads

struct RoadColors { QColor fill, edge; };

RoadColors roadColors(RoadClass c, const Style &s)
{
    switch (c) {
    case Motorway: return { s.motorway, s.motorwayEdge };
    case Trunk:
    case Primary: return { s.major, s.majorEdge };
    case Secondary: return { s.second, s.secondEdge };
    case Service: return { s.service, s.minorEdge };
    default: return { s.minor, s.minorEdge };
    }
}

void paintRoads(QPainter &p, const Tile &t, const View &view, const Style &s)
{
    const View v = view.on(t.layers[Transportation]);
    // Roads by what lies on top of what: tunnels, the ground, then the
    // bridges by their stacking; in each, all seams go below all surfaces,
    // so crossings of one level run into each other.
    struct Group { int order; RoadClass cls; bool ramp; QPainterPath path; };
    QVector<Group> groups;
    QPainterPath plazas;
    plazas.setFillRule(Qt::WindingFill);
    QPainterPath rails, sidings, transit, ferries, paths, tracks, piers;
    for (const Feature &f : t.layers[Transportation].features) {
        const RoadClass c = roadClass(f);
        if (c == NoRoad)
            continue;
        if (f.shape == Shape::Polygons) {
            if (v.z >= 14 && f.level != Level::Tunnel)
                addRings(c == Pier ? &piers : &plazas, f, v);
            continue;
        }
        if (f.shape != Shape::Lines)
            continue;
        const double w = roadWidth(c, v.z) * v.k;
        if (w <= 0)
            continue;
        const double margin = w + 4 * v.k;
        switch (c) {
        case Rail:
            if (f.level != Level::Tunnel && (!f.siding || v.z >= 15))
                addLines(f.siding ? &sidings : &rails, f, v, margin);
            continue;
        case Transit: if (f.level != Level::Tunnel) addLines(&transit, f, v, margin); continue;
        case FerryLine: addLines(&ferries, f, v, margin); continue;
        case Path: if (f.level != Level::Tunnel) addLines(&paths, f, v, margin); continue;
        case Track: if (f.level != Level::Tunnel) addLines(&tracks, f, v, margin); continue;
        case Pier: addLines(&piers, f, v, margin); continue;
        default: break;
        }
        const int order = f.level == Level::Tunnel ? -1 : f.level == Level::Bridge ? std::max(1, int(f.stack)) : 0;
        int g = 0;
        while (g < groups.size() && !(groups.at(g).order == order && groups.at(g).cls == c && groups.at(g).ramp == f.ramp))
            ++g;
        if (g == groups.size())
            groups.append({ order, c, f.ramp, QPainterPath() });
        addLines(&groups[g].path, f, v, margin);
    }

    stroke(p, ferries, s.ferry, roadWidth(FerryLine, v.z) * v.k, { 5, 4 });
    p.fillPath(piers, s.pier);
    stroke(p, piers, s.pier, roadWidth(Pier, v.z) * v.k);
    if (v.z >= 15) {
        p.fillPath(plazas, s.service);
        p.strokePath(plazas, QPen(s.minorEdge, qreal(.6 * v.k)));
    }
    stroke(p, paths, s.path, roadWidth(Path, v.z) * v.k, { 3, 1.5 });
    stroke(p, tracks, s.path, roadWidth(Track, v.z) * v.k, { 5, 1.5 });

    // Small roads first, motorways last.
    std::sort(groups.begin(), groups.end(), [](const Group &a, const Group &b) {
        if (a.order != b.order) return a.order < b.order;
        if (a.ramp != b.ramp) return a.ramp;
        return a.cls > b.cls;
    });
    auto widthOf = [&v](const Group &g) { return roadWidth(g.cls, v.z) * (g.ramp ? .6 : 1) * v.k; };
    bool railsDone = false;
    auto paintRails = [&] {
        railsDone = true;
        const double w = roadWidth(Rail, v.z) * v.k;
        stroke(p, sidings, s.rail, w * .6);
        stroke(p, rails, s.rail, w);
        if (v.z >= 14)                  // the sleepers
            stroke(p, rails, s.rail, w * 3, { qreal(.35), qreal(2.6) });
        stroke(p, transit, s.rail, roadWidth(Transit, v.z) * v.k);
    };
    for (int i = 0; i < groups.size(); ) {
        int end = i;
        while (end < groups.size() && groups.at(end).order == groups.at(i).order)
            ++end;
        const int order = groups.at(i).order;
        if (order > 0 && !railsDone)
            paintRails();
        for (int g = i; g < end; ++g) {
            const double w = widthOf(groups.at(g)), e = edgeWidth(w / v.k) * v.k;
            if (e <= 0)
                continue;
            const RoadColors c = roadColors(groups.at(g).cls, s);
            if (order < 0)
                stroke(p, groups.at(g).path, c.edge, w + 2 * e, { qreal(1.2 * 4 * v.k / (w + 2 * e)), qreal(4 * v.k / (w + 2 * e)) });
            else
                stroke(p, groups.at(g).path, c.edge, w + 2 * e, {}, order > 0 ? Qt::FlatCap : Qt::RoundCap);
        }
        for (int g = i; g < end; ++g) {
            RoadColors c = roadColors(groups.at(g).cls, s);
            if (order < 0) {            // a tunnel: the road's colour, faded
                const QColor a = c.fill, b = s.tunnel;
                c.fill = QColor((a.red() + 2 * b.red()) / 3, (a.green() + 2 * b.green()) / 3, (a.blue() + 2 * b.blue()) / 3);
            }
            stroke(p, groups.at(g).path, c.fill, widthOf(groups.at(g)));
        }
        i = end;
    }
    if (!railsDone)
        paintRails();
}

void paintArrows(QPainter &p, const Tile &t, const View &view, const Style &s)
{
    const View v = view.on(t.layers[Transportation]);
    if (v.z < 17)
        return;
    const double step = 110 * v.k, len = 9 * v.k, head = 3 * v.k;
    QPainterPath arrows;
    QVector<PointD> line;
    for (const Feature &f : t.layers[Transportation].features) {
        const RoadClass c = roadClass(f);
        if (!f.oneway || f.shape != Shape::Lines || c == NoRoad || c > Service)
            continue;
        for (int part = 0; part < f.ends.size(); ++part) {
            if (!partOf(f, part, v, len, &line))
                continue;
            double next = step / 2;
            for (int i = 1; i < line.size(); ++i) {
                const PointD a = line.at(i - 1), b = line.at(i);
                const double d = std::hypot(b.x - a.x, b.y - a.y);
                if (d <= 0)
                    continue;
                const double ux = (b.x - a.x) / d * f.oneway, uy = (b.y - a.y) / d * f.oneway;
                for (; next <= d; next += step) {
                    const double x = a.x + (b.x - a.x) * next / d, y = a.y + (b.y - a.y) * next / d;
                    if (x < -len || y < -len || x > v.size + len || y > v.size + len)
                        continue;
                    const PointD tip{ x + ux * len / 2, y + uy * len / 2 };
                    arrows.moveTo(pointF({ x - ux * len / 2, y - uy * len / 2 }));
                    arrows.lineTo(pointF(tip));
                    arrows.moveTo(pointF({ tip.x - ux * head - uy * head, tip.y - uy * head + ux * head }));
                    arrows.lineTo(pointF(tip));
                    arrows.lineTo(pointF({ tip.x - ux * head + uy * head, tip.y - uy * head - ux * head }));
                }
                next -= d;
            }
        }
    }
    stroke(p, arrows, s.arrow, 1.4 * v.k);
}

void paintBorders(QPainter &p, const Tile &t, const View &view, const Style &s)
{
    const View v = view.on(t.layers[Boundary]);
    QPainterPath countries, regions;
    for (const Feature &f : t.layers[Boundary].features) {
        if (f.shape != Shape::Lines || f.maritime)
            continue;
        if (f.adminLevel <= 2)
            addLines(&countries, f, v, 6 * v.k);
        else if (f.adminLevel <= 4 && v.z >= 5)
            addLines(&regions, f, v, 6 * v.k);
    }
    stroke(p, regions, s.border, .7 * v.k, { 4, 3 });
    stroke(p, countries, s.border, (v.z < 6 ? 1 : 1.6) * v.k);
}

// ------------------------------------------------------------------ labels

QFont labelFont(int pixelSize, bool bold = false)
{
    QFont f = QGuiApplication::font();
    f.setPixelSize(std::max(1, pixelSize));
    f.setBold(bold);
    return f;
}

double textWidth(const QFontMetricsF &fm, const QString &text)
{
#if QT_VERSION >= QT_VERSION_CHECK(5, 11, 0)
    return double(fm.horizontalAdvance(text));
#else
    return double(fm.width(text));
#endif
}

// Long names on two or three lines, broken at spaces.
QStringList wrap(const QString &text, const QFontMetricsF &fm, double width)
{
    QStringList lines;
    QString line;
    for (const QString &word : text.split(QLatin1Char(' '))) {
        const QString longer = line.isEmpty() ? word : line + QLatin1Char(' ') + word;
        if (!line.isEmpty() && textWidth(fm, longer) > width && lines.size() < 2) {
            lines << line;
            line = word;
        } else {
            line = longer;
        }
    }
    if (!line.isEmpty())
        lines << line;
    return lines;
}

struct LabelMaker
{
    QVector<Label> *out;
    double k;                   // pixels per pixel of a 256-pixel tile
    double span;                // the data tile's width in pixels
    QHash<int, QSharedPointer<QFontMetricsF>> metrics;

    const QFontMetricsF &fm(int pixelSize)
    {
        QSharedPointer<QFontMetricsF> &m = metrics[pixelSize];
        if (!m)
            m.reset(new QFontMetricsF(labelFont(pixelSize)));
        return *m;
    }

    void measure(Label *l, const QString &text, double size, double maxWidth)
    {
        l->pixelSize = std::max(6, int(std::lround(size * k)));
        const QFontMetricsF &m = fm(l->pixelSize);
        l->lines = maxWidth > 0 ? wrap(text, m, maxWidth * k) : QStringList(text);
        for (const QString &line : std::as_const(l->lines))
            l->width = std::max(l->width, textWidth(m, line));
        l->height = l->lines.size() * l->pixelSize * 1.1;
    }

    // At a point. Only labels whose point is the tile's own: what lies in
    // its margin belongs to (and comes again with) the neighbour.
    bool at(Label *l, const Feature &f, double scale) const
    {
        const Point &p = f.points.first();
        l->x = p.x * scale;
        l->y = p.y * scale;
        return l->x >= 0 && l->y >= 0 && l->x < span && l->y < span;
    }
};

// A road's name or number, every `gap` pixels where there is room for it.
// These stay inside the data tile, whose lines end at its edge.
void alongLine(LabelMaker &m, const Feature &f, double scale, const Label &proto, double gap, bool rotate)
{
    const double need = rotate ? proto.width : 0;
    for (int part = 0; part < f.ends.size(); ++part) {
        const int from = part ? f.ends.at(part - 1) : 0, n = f.ends.at(part) - from;
        if (n < 2)
            continue;
        QVector<PointD> pts(n);
        QVector<double> dist(n);
        for (int i = 0; i < n; ++i) {
            pts[i] = { f.points.at(from + i).x * scale, f.points.at(from + i).y * scale };
            dist[i] = i ? dist[i - 1] + std::hypot(pts[i].x - pts[i - 1].x, pts[i].y - pts[i - 1].y) : 0;
        }
        const double total = dist.last();
        if (total < need || total <= 0)
            continue;
        auto pos = [&](double d) {
            const int i = std::clamp(int(std::upper_bound(dist.begin(), dist.end(), d) - dist.begin()), 1, n - 1);
            const double len = dist.at(i) - dist.at(i - 1), a = len > 0 ? (d - dist.at(i - 1)) / len : 0;
            return PointD{ pts.at(i - 1).x + (pts.at(i).x - pts.at(i - 1).x) * a,
                           pts.at(i - 1).y + (pts.at(i).y - pts.at(i - 1).y) * a };
        };
        // From the middle outwards, each spot tried a little to either side.
        const int count = std::min(400, std::max(1, int(total / gap)));
        for (int c = 0; c < count; ++c) {
            const double centre = total * (c + .5) / count;
            for (const double shift : { 0., -.35, .35, -.7, .7 }) {
                const double reach = std::max(need, 20 * m.k);
                const double d = centre + shift * std::min(reach, total / count / 2);
                if (d - need / 2 < 0 || d + need / 2 > total)
                    continue;
                Label l = proto;
                if (rotate) {
                    const PointD a = pos(d - need / 2), b = pos(d + need / 2);
                    const double len = std::hypot(b.x - a.x, b.y - a.y);
                    if (len < need * .96)
                        continue;
                    // Straight enough for the text to stay on the road.
                    double lo = 0, hi = 0;
                    const int i0 = int(std::upper_bound(dist.begin(), dist.end(), d - need / 2) - dist.begin());
                    for (int i = i0; i < n && dist.at(i) < d + need / 2; ++i) {
                        const double off = ((pts.at(i).x - a.x) * (b.y - a.y) - (pts.at(i).y - a.y) * (b.x - a.x)) / len;
                        lo = std::min(lo, off);
                        hi = std::max(hi, off);
                    }
                    if (hi - lo > l.pixelSize * .45)
                        continue;
                    const double mid = (lo + hi) / 2;
                    l.x = (a.x + b.x) / 2 + mid * (b.y - a.y) / len;
                    l.y = (a.y + b.y) / 2 - mid * (b.x - a.x) / len;
                    l.angle = std::atan2(b.y - a.y, b.x - a.x) * 180 / M_PI;
                    if (l.angle > 90) l.angle -= 180;
                    if (l.angle <= -90) l.angle += 180;
                } else {
                    const PointD c2 = pos(d);
                    l.x = c2.x;
                    l.y = c2.y;
                }
                const double r = l.angle * M_PI / 180;
                const double hw = (std::abs(std::cos(r)) * l.width + std::abs(std::sin(r)) * l.height) / 2 + 2 * m.k;
                const double hh = (std::abs(std::sin(r)) * l.width + std::abs(std::cos(r)) * l.height) / 2 + 2 * m.k;
                if (l.x - hw < 0 || l.y - hh < 0 || l.x + hw > m.span || l.y + hh > m.span)
                    continue;
                m.out->append(l);
                break;
            }
        }
    }
}

void placeLabels(LabelMaker &m, const Layer &layer, int z)
{
    const double scale = m.span / layer.extent;
    for (const Feature &f : layer.features) {
        if (f.name.isEmpty())
            continue;
        const QByteArray &c = f.cls;
        Label l;
        double size = 0, wrapAt = 90;
        l.rank = f.rank;
        if (c == "country") {
            if (z > 8 || (z < 4 && f.rank > 2)) continue;
            size = z < 4 ? 10.5 : 13; l.priority = 0; l.tone = ToneTown;
        } else if (c == "city") {
            if (z > 15 || (z < 6 && f.rank > 4 && f.capital != 2)) continue;
            size = f.capital == 2 ? 15 : f.rank <= 5 ? 14 : 13;
            if (z < 7) size -= 2;
            l.priority = f.capital == 2 ? 8 : 10;
        } else if (c == "town") {
            if (z < 8 || z > 16) continue;
            size = z < 11 ? 11 : 12.5; l.priority = 30; l.tone = ToneTown;
        } else if (c == "village") {
            if (z < 10 || z > 17) continue;
            size = z < 13 ? 10.5 : 12; l.priority = 40; l.tone = ToneTown;
        } else if (c == "suburb" || c == "borough") {
            if (z < 12 || z > 16) continue;
            size = z < 14 ? 10.5 : 11.5; l.priority = 58; l.tone = ToneMinor;
        } else if (c == "hamlet" || c == "quarter" || c == "neighbourhood" || c == "isolated_dwelling") {
            if (z < 14 || z > 17) continue;
            size = 10.5; l.priority = 70; l.tone = ToneMinor;
        } else if (c == "island" || c == "islet") {
            if (z < 13) continue;
            size = 10; l.priority = 75; l.tone = ToneMinor;
        } else {
            continue;
        }
        if (!m.at(&l, f, scale))
            continue;
        m.measure(&l, f.name, size, wrapAt);
        m.out->append(l);
    }
}

void roadLabels(LabelMaker &m, const Layer &layer, int z)
{
    const double scale = m.span / layer.extent;
    for (const Feature &f : layer.features) {
        const RoadClass c = roadClass(f);
        if (c == NoRoad || f.shape != Shape::Lines)
            continue;
        // The road's number, on a sign.
        if (!f.ref.isEmpty() && f.ref.size() <= 8 && c <= Tertiary
                && z >= (c == Motorway ? 7 : c == Trunk ? 8 : c == Primary ? 10 : c == Secondary ? 12 : 13)) {
            Label l;
            l.kind = Label::Shield;
            l.tone = c == Motorway;
            l.priority = 45 + c;
            m.measure(&l, f.ref, z < 10 ? 8.5 : 9.5, 0);
            l.width += 7 * m.k;
            l.height = l.pixelSize + 4 * m.k;
            alongLine(m, f, scale, l, 320 * m.k, false);
        }
        if (f.name.isEmpty() || c == Rail || c == Transit || c == Pier || c == FerryLine)
            continue;
        const int from = c <= Trunk ? 12 : c == Primary ? 12 : c <= Tertiary ? 13 : c == Minor ? 14 : 16;
        if (z < from)
            continue;
        Label l;
        l.kind = Label::Road;
        l.tone = ToneRoad;
        l.priority = c <= Tertiary ? 52 + c : c == Minor ? 65 : 80;
        m.measure(&l, f.name, c <= Secondary ? 10.5 : 10, 0);
        alongLine(m, f, scale, l, 260 * m.k, true);
    }
}

void waterLabels(LabelMaker &m, const Tile &t, int z)
{
    const Layer &names = t.layers[WaterName];
    for (const Feature &f : names.features) {
        if (f.name.isEmpty())
            continue;
        const double scale = m.span / names.extent;
        Label l;
        l.tone = ToneWater;
        const bool big = f.cls == "ocean" || f.cls == "sea";
        l.priority = big ? 5 : f.cls == "lake" ? 56 : 72;
        if (!big && z < (f.cls == "lake" ? 10 : 12))
            continue;
        if (f.shape == Shape::Lines) {
            l.kind = Label::Road;
            m.measure(&l, f.name, 10.5, 0);
            alongLine(m, f, scale, l, 400 * m.k, true);
            continue;
        }
        if (!m.at(&l, f, scale))
            continue;
        m.measure(&l, f.name, big ? 13 : 10.5, 80);
        m.out->append(l);
    }
    const Layer &rivers = t.layers[Waterway];
    for (const Feature &f : rivers.features) {
        if (f.name.isEmpty() || f.shape != Shape::Lines || f.level == Level::Tunnel
                || z < (f.cls == "river" ? 12 : 15))
            continue;
        Label l;
        l.kind = Label::Road;
        l.tone = ToneWater;
        l.priority = 73;
        m.measure(&l, f.name, 10, 0);
        alongLine(m, f, m.span / rivers.extent, l, 500 * m.k, true);
    }
}

void poiLabels(LabelMaker &m, const Tile &t, int z)
{
    const Layer &pois = t.layers[Poi];
    for (const Feature &f : pois.features) {
        int from = 99;
        switch (f.poi) {
        case PoiKind::Station: from = f.sub == "station" ? 14 : 15; break;
        case PoiKind::Fuel: case PoiKind::Hospital: case PoiKind::Ferry: from = 15; break;
        case PoiKind::Charging: from = 16; break;
        case PoiKind::Sight: from = f.rank <= 3 ? 15 : 17; break;
        case PoiKind::Parking: case PoiKind::Police: from = 17; break;
        case PoiKind::None: break;
        }
        if (z < from)
            continue;
        Label l;
        l.kind = Label::Symbol;
        l.poi = f.poi;
        l.tone = TonePoi;
        l.rank = f.rank;
        l.priority = f.poi == PoiKind::Parking ? 78 : f.poi == PoiKind::Sight ? 66 : 62;
        if (!m.at(&l, f, m.span / pois.extent))
            continue;
        const QString name = f.poi == PoiKind::Parking ? QString() : f.name;
        m.measure(&l, name, 9.5, 80);
        l.textDy = 8 * m.k + l.height / 2;
        m.out->append(l);
    }
    const Layer &airports = t.layers[AerodromeLabel];
    for (const Feature &f : airports.features) {
        if (f.name.isEmpty() || z < 10)
            continue;
        Label l;
        l.tone = ToneMinor;
        l.priority = 42;
        if (!m.at(&l, f, m.span / airports.extent))
            continue;
        m.measure(&l, f.name, 10.5, 90);
        m.out->append(l);
    }
    const Layer &numbers = t.layers[HouseNumber];
    if (z < 18)
        return;
    for (const Feature &f : numbers.features) {
        Label l;
        l.tone = ToneMinor;
        l.priority = 90;
        if (f.name.isEmpty() || f.name.size() > 8 || !m.at(&l, f, m.span / numbers.extent))
            continue;
        m.measure(&l, f.name, 9, 0);
        m.out->append(l);
    }
}

// What a placed label covers: a chain of boxes along slanted text.
struct Cover { double x0, y0, x1, y1; };

void coverText(const Label &l, double x, double y, double pad, QVector<Cover> *out)
{
    const double r = l.angle * M_PI / 180, c = std::cos(r), s = std::sin(r);
    const double h = l.height / 2 + pad, w = l.width / 2 + pad;
    if (std::abs(s) < .1) {
        out->append({ x - w, y - h - std::abs(s) * w, x + w, y + h + std::abs(s) * w });
        return;
    }
    const int n = std::max(1, int(std::ceil(w / h)));
    for (int i = 0; i < n; ++i) {
        const double d = -w + (i + .5) * 2 * w / n;
        out->append({ x + c * d - h, y + s * d - h, x + c * d + h, y + s * d + h });
    }
}

void paintText(QPainter &p, const QStringList &lines, int pixelSize, const QColor &color, const QColor &halo,
               double haloWidth, double x, double y, double angle)
{
    const QFont font = labelFont(pixelSize);
    const QFontMetricsF fm(font);
    const double step = pixelSize * 1.1;
    QPainterPath path;
    path.setFillRule(Qt::WindingFill);
    double base = -step * (lines.size() - 1) / 2. + (fm.ascent() - fm.descent()) / 2.;
    for (const QString &line : lines) {
        path.addText(QPointF(qreal(-textWidth(fm, line) / 2), qreal(base)), font, line);
        base += step;
    }
    p.save();
    p.translate(qreal(x), qreal(y));
    if (angle != 0)
        p.rotate(qreal(angle));
    if (haloWidth > 0)
        p.strokePath(path, QPen(halo, qreal(haloWidth * 2), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.fillPath(path, color);
    // Sailfish's own font has thin weights only: a little more body.
    p.strokePath(path, QPen(color, qreal(pixelSize * .035), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.restore();
}

void paintShield(QPainter &p, const Label &l, const Style &s, double x, double y, double k)
{
    const QRectF box(qreal(x - l.width / 2), qreal(y - l.height / 2), qreal(l.width), qreal(l.height));
    p.setPen(QPen(l.tone ? s.shieldMajorText : s.shieldEdge, qreal(k)));
    p.setBrush(l.tone ? s.shieldMajor : s.shield);
    p.drawRoundedRect(box, qreal(2.5 * k), qreal(2.5 * k));
    paintText(p, l.lines, l.pixelSize, l.tone ? s.shieldMajorText : s.shieldText, QColor(), 0, x, y, 0);
}

void paintSymbol(QPainter &p, PoiKind kind, bool night, double x, double y, double k)
{
    QColor c;
    switch (kind) {
    case PoiKind::Fuel: c = "#c26a1f"; break;
    case PoiKind::Charging: c = "#2c9160"; break;
    case PoiKind::Parking: c = "#2f6db3"; break;
    case PoiKind::Hospital: c = "#c43d4b"; break;
    case PoiKind::Station: case PoiKind::Ferry: c = "#4a62a8"; break;
    case PoiKind::Police: c = "#3d4f6b"; break;
    default: c = "#8a5aa3"; break;
    }
    if (night)
        c = c.darker(115);
    p.save();
    p.translate(qreal(x), qreal(y));
    p.scale(qreal(k), qreal(k));
    p.setPen(QPen(night ? QColor(230, 235, 240, 190) : QColor(Qt::white), 1));
    p.setBrush(c);
    p.drawEllipse(QPointF(0, 0), 7, 7);
    p.setPen(Qt::NoPen);
    p.setBrush(Qt::white);
    QPainterPath g;
    switch (kind) {
    case PoiKind::Fuel:
        g.addRect(-3.2f, -3.6f, 4, 7.2f);
        p.drawPath(g);
        p.setBrush(c);
        p.drawRect(QRectF(-2.4f, -2.7f, 2.4f, 2));
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(Qt::white, 1));
        p.drawPolyline(QPolygonF() << QPointF(1, 0) << QPointF(2.2f, 0) << QPointF(2.2f, 2.4f) << QPointF(3.4f, 2.4f)
                                   << QPointF(3.4f, -1.6f) << QPointF(2, -3));
        break;
    case PoiKind::Charging:
        p.drawPolygon(QPolygonF() << QPointF(1, -4.6f) << QPointF(-2.8f, .8f) << QPointF(-.3f, .8f) << QPointF(-1, 4.6f)
                                  << QPointF(2.8f, -.9f) << QPointF(.3f, -.9f));
        break;
    case PoiKind::Station:
        g.addRoundedRect(QRectF(-3, -4, 6, 6.6f), 1.2f, 1.2f);
        p.drawPath(g);
        p.setBrush(c);
        p.drawRect(QRectF(-2, -2.8f, 4, 2.2f));
        p.drawEllipse(QPointF(-1.5f, 1.1f), .6f, .6f);
        p.drawEllipse(QPointF(1.5f, 1.1f), .6f, .6f);
        p.setPen(QPen(Qt::white, .9f));
        p.drawLine(QPointF(-1.6f, 2.8f), QPointF(-2.8f, 4.3f));
        p.drawLine(QPointF(1.6f, 2.8f), QPointF(2.8f, 4.3f));
        break;
    case PoiKind::Ferry:
        p.drawPolygon(QPolygonF() << QPointF(-4.2f, .6f) << QPointF(4.2f, .6f) << QPointF(2.8f, 3.4f) << QPointF(-2.8f, 3.4f));
        p.drawRect(QRectF(-2.2f, -2, 4.4f, 2));
        p.drawRect(QRectF(-.6f, -3.8f, 1.2f, 2));
        break;
    case PoiKind::Hospital:
        p.drawRect(QRectF(-1.1f, -3.8f, 2.2f, 7.6f));
        p.drawRect(QRectF(-3.8f, -1.1f, 7.6f, 2.2f));
        break;
    case PoiKind::Parking: {
        const QFont f = labelFont(10, true);
        const QFontMetricsF fm(f);
        g.addText(QPointF(qreal(-textWidth(fm, QStringLiteral("P")) / 2), (fm.ascent() - fm.descent()) / 2), f, QStringLiteral("P"));
        p.drawPath(g);
        break;
    }
    case PoiKind::Police:
        p.drawPolygon(QPolygonF() << QPointF(-3.2f, -3) << QPointF(0, -4) << QPointF(3.2f, -3) << QPointF(2.8f, 1)
                                  << QPointF(0, 4) << QPointF(-2.8f, 1));
        break;
    default:
        for (int i = 0; i < 10; ++i) {
            const double a = -M_PI / 2 + i * M_PI / 5, r = i % 2 ? 1.9 : 4.6;
            const QPointF pt(qreal(r * std::cos(a)), qreal(r * std::sin(a)));
            if (i) g.lineTo(pt); else g.moveTo(pt);
        }
        p.drawPath(g);
    }
    p.restore();
}

void paintLabels(QPainter &p, const TileId &id, int tilePx, bool night, const QVector<LabelSource> &around)
{
    const Style &s = style(night);
    const double k = tilePx / 256., size = tilePx;
    // Every label of this tile and the eight around it competes for room in
    // one fixed order, so the neighbouring pictures come to the same choice
    // and a name that crosses the edge continues on the other side.
    struct Entry { const Label *l; double x, y; };      // pixels from this picture's corner
    QVector<Entry> all;
    for (const LabelSource &src : around) {
        if (!src.labels)
            continue;
        const double f = std::ldexp(1., id.z - src.dataId.z), fa = std::ldexp(1., id.z - src.area.z);
        const double ox = (src.dataId.x * f - id.x) * size, oy = (src.dataId.y * f - id.y) * size;
        const double ax = (src.area.x * fa - id.x) * size, ay = (src.area.y * fa - id.y) * size, as = fa * size;
        for (const Label &l : *src.labels) {
            const double x = l.x + ox, y = l.y + oy;
            if (x < ax || y < ay || x >= ax + as || y >= ay + as)
                continue;
            if (x < -size || y < -size || x >= 2 * size || y >= 2 * size)
                continue;
            all.append({ &l, x, y });
        }
    }
    std::sort(all.begin(), all.end(), [](const Entry &a, const Entry &b) {
        if (a.l->priority != b.l->priority) return a.l->priority < b.l->priority;
        if (a.l->rank != b.l->rank) return a.l->rank < b.l->rank;
        if (std::abs(a.y - b.y) > .01) return a.y < b.y;
        if (std::abs(a.x - b.x) > .01) return a.x < b.x;
        return a.l->lines < b.l->lines;
    });
    QVector<Cover> taken;
    QHash<QString, QVector<PointD>> same;
    QVector<Cover> boxes;
    struct Chosen { Entry e; bool text; };
    QVector<Chosen> chosen;
    auto free = [&taken, &boxes] {
        for (const Cover &b : std::as_const(boxes))
            for (const Cover &t : std::as_const(taken))
                if (b.x0 < t.x1 && b.x1 > t.x0 && b.y0 < t.y1 && b.y1 > t.y0)
                    return false;
        return true;
    };
    for (const Entry &e : std::as_const(all)) {
        const Label &l = *e.l;
        // The same name or number again only some way off.
        const QString text = l.lines.join(QLatin1Char(' '));
        QVector<PointD> *twins = nullptr;
        if (l.kind == Label::Road || l.kind == Label::Shield) {
            twins = &same[text];
            const double apart = (l.kind == Label::Shield ? 110 : 170) * k;
            bool close = false;
            for (const PointD &q : std::as_const(*twins))
                close = close || std::hypot(q.x - e.x, q.y - e.y) < apart;
            if (close)
                continue;
        }
        boxes.clear();
        bool withText = !l.lines.isEmpty();
        if (l.kind == Label::Symbol) {
            boxes.append({ e.x - 8 * k, e.y - 8 * k, e.x + 8 * k, e.y + 8 * k });
            if (!free())
                continue;
            if (withText) {
                coverText(l, e.x, e.y + l.textDy, k, &boxes);
                if (!free()) {
                    boxes.resize(1);
                    withText = false;
                }
            }
        } else {
            coverText(l, e.x, e.y, (l.kind == Label::Shield ? 3 : 2) * k, &boxes);
            if (!free())
                continue;
        }
        taken += boxes;
        if (twins)
            twins->append({ e.x, e.y });
        chosen.append({ e, withText });
    }
    for (int i = chosen.size() - 1; i >= 0; --i) {
        const Label &l = *chosen.at(i).e.l;
        const double x = chosen.at(i).e.x, y = chosen.at(i).e.y;
        const double reach = (l.width + l.height) / 2 + l.textDy + 10 * k;
        if (x + reach < 0 || y + reach < 0 || x - reach > size || y - reach > size)
            continue;
        if (l.kind == Label::Shield) {
            paintShield(p, l, s, x, y, k);
            continue;
        }
        if (chosen.at(i).text)
            paintText(p, l.lines, l.pixelSize, s.text[l.tone], s.halo, 1.5 * k, x, y + l.textDy, l.angle);
        if (l.kind == Label::Symbol)
            paintSymbol(p, l.poi, night, x, y, k);
    }
}

} // namespace

QVector<QVector<PointD>> clipLine(const QVector<PointD> &line, double x0, double y0, double x1, double y1)
{
    QVector<QVector<PointD>> out;
    bool open = false;
    for (int i = 1; i < line.size(); ++i) {
        const PointD a = line.at(i - 1), b = line.at(i);
        const double dx = b.x - a.x, dy = b.y - a.y;
        double t0 = 0, t1 = 1;
        bool in = true;
        const double p[4] = { -dx, dx, -dy, dy }, q[4] = { a.x - x0, x1 - a.x, a.y - y0, y1 - a.y };
        for (int e = 0; e < 4 && in; ++e) {
            if (p[e] == 0) {
                in = q[e] >= 0;
            } else {
                const double t = q[e] / p[e];
                if (p[e] < 0) t0 = std::max(t0, t);
                else t1 = std::min(t1, t);
            }
        }
        if (!in || t0 > t1) {
            open = false;
            continue;
        }
        if (!open || t0 > 0)
            out.append(QVector<PointD>{ { a.x + t0 * dx, a.y + t0 * dy } });
        out.last().append({ a.x + t1 * dx, a.y + t1 * dy });
        open = t1 >= 1;
    }
    return out;
}

QVector<PointD> clipRing(const QVector<PointD> &ring, double x0, double y0, double x1, double y1)
{
    QVector<PointD> in = ring, out;
    for (int side = 0; side < 4 && !in.isEmpty(); ++side) {
        auto inside = [&](const PointD &p) {
            return side == 0 ? p.x >= x0 : side == 1 ? p.x <= x1 : side == 2 ? p.y >= y0 : p.y <= y1;
        };
        auto cross = [&](const PointD &a, const PointD &b) {
            if (side < 2) {
                const double x = side == 0 ? x0 : x1;
                return PointD{ x, a.y + (b.y - a.y) * (x - a.x) / (b.x - a.x) };
            }
            const double y = side == 2 ? y0 : y1;
            return PointD{ a.x + (b.x - a.x) * (y - a.y) / (b.y - a.y), y };
        };
        out.clear();
        PointD prev = in.last();
        for (const PointD &p : std::as_const(in)) {
            if (inside(p) != inside(prev))
                out.append(cross(prev, p));
            if (inside(p))
                out.append(p);
            prev = p;
        }
        in.swap(out);
    }
    return in;
}

QVector<Label> labels(const Tile &tile, const TileId &dataId, int z, int tilePx)
{
    QVector<Label> out;
    LabelMaker m;
    m.out = &out;
    m.k = tilePx / 256.;
    m.span = std::ldexp(double(tilePx), z - dataId.z);
    placeLabels(m, tile.layers[Place], z);
    if (z - dataId.z > 6)               // a far coarser tile stands in: towns are all it knows
        return out;
    roadLabels(m, tile.layers[TransportationName], z);
    waterLabels(m, tile, z);
    poiLabels(m, tile, z);
    return out;
}

QColor groundColor(bool night) { return style(night).ground; }

QImage render(const TileId &id, int tilePx, bool night, const Tile &tile, const TileId &dataId,
              const QVector<LabelSource> &around)
{
    QImage image(tilePx, tilePx, QImage::Format_RGB32);
    const Style &s = style(night);
    image.fill(s.ground);
    QPainter p(&image);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::TextAntialiasing);

    const double f = std::ldexp(1., id.z - dataId.z);
    View v;
    v.size = tilePx;
    v.k = tilePx / 256.;
    v.z = id.z;
    v.cut = id.z > dataId.z;
    v.ox = (id.x - dataId.x * f) * tilePx;
    v.oy = (id.y - dataId.y * f) * tilePx;
    v.span = f * tilePx;
    paintAreas(p, tile, v, s);
    paintWater(p, tile, v, s);
    paintAeroways(p, tile, v, s);
    paintBuildings(p, tile, v, s);
    paintRoads(p, tile, v, s);
    paintArrows(p, tile, v, s);
    paintBorders(p, tile, v, s);
    paintLabels(p, id, tilePx, night, around);
    return image;
}

}
