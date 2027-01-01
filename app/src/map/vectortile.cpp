#include "vectortile.h"

#include <QtEndian>
#include <algorithm>
#include <cstring>
#include <vector>

namespace VectorTile {

namespace {

// Just enough of the protocol buffer wire format to walk a tile.
class Reader
{
public:
    Reader() = default;
    Reader(const uchar *begin, const uchar *end) : m_p(begin), m_end(end) {}

    // The next field; false at the end and on malformed data (see ok()).
    bool next()
    {
        if (!m_ok || m_p >= m_end)
            return false;
        const quint64 tag = varint();
        field = int(tag >> 3);
        wire = int(tag & 7);
        switch (wire) {
        case 0: value = varint(); break;
        case 1: value = fixed<quint64>(); break;
        case 5: value = fixed<quint32>(); break;
        case 2: {
            const quint64 n = varint();
            if (!m_ok || n > quint64(m_end - m_p))
                return m_ok = false;
            data = m_p;
            size = int(n);
            m_p += n;
            break;
        }
        default: m_ok = false;
        }
        return m_ok;
    }
    bool atEnd() const { return !m_ok || m_p >= m_end; }
    bool ok() const { return m_ok; }

    quint64 varint()
    {
        quint64 v = 0;
        for (int shift = 0; shift < 64; shift += 7) {
            if (m_p >= m_end)
                break;
            const uchar c = *m_p++;
            v |= quint64(c & 0x7f) << shift;
            if (!(c & 0x80))
                return v;
        }
        m_ok = false;
        return 0;
    }

    Reader sub() const { return Reader(data, data + size); }
    QByteArray bytes() const { return QByteArray(reinterpret_cast<const char *>(data), size); }

    int field = 0, wire = 0, size = 0;
    quint64 value = 0;
    const uchar *data = nullptr;

private:
    template <typename T> T fixed()
    {
        if (m_end - m_p < int(sizeof(T))) {
            m_ok = false;
            return 0;
        }
        const T v = qFromLittleEndian<T>(m_p);
        m_p += sizeof(T);
        return v;
    }
    const uchar *m_p = nullptr, *m_end = nullptr;
    bool m_ok = true;
};

struct Value { QByteArray text; qint64 number = 0; };

qint64 zigzag(quint64 v) { return qint64(v >> 1) ^ -qint64(v & 1); }

Value readValue(Reader r)
{
    Value v;
    while (r.next()) {
        switch (r.field) {
        case 1: if (r.wire == 2) v.text = r.bytes(); break;
        case 2: {
            const quint32 bits = quint32(r.value);
            float f;
            std::memcpy(&f, &bits, sizeof f);
            v.number = f > -1e15f && f < 1e15f ? qint64(f) : 0;
            break;
        }
        case 3: {
            double d;
            std::memcpy(&d, &r.value, sizeof d);
            v.number = d > -1e15 && d < 1e15 ? qint64(d) : 0;
            break;
        }
        case 4: case 5: case 7: v.number = qint64(r.value); break;
        case 6: v.number = zigzag(r.value); break;
        }
    }
    return v;
}

enum Key { NoKey, Class, Subclass, Name, Ref, Rank, Capital, AdminLevel, Brunnel, StackLayer, Oneway,
           Ramp, Service, Intermittent, Maritime, Iata };

Key keyOf(const QByteArray &k)
{
    static const struct { const char *name; Key key; } keys[] = {
        { "class", Class }, { "subclass", Subclass }, { "name", Name }, { "housenumber", Name }, { "ref", Ref },
        { "rank", Rank }, { "capital", Capital }, { "admin_level", AdminLevel }, { "brunnel", Brunnel },
        { "layer", StackLayer }, { "oneway", Oneway }, { "ramp", Ramp }, { "service", Service }, { "intermittent", Intermittent },
        { "maritime", Maritime }, { "iata", Iata },
    };
    for (const auto &e : keys)
        if (k == e.name)
            return e.key;
    return NoKey;
}

int layerOf(const QByteArray &name)
{
    static const char *const names[LayerCount] = {
        "landcover", "landuse", "park", "water", "waterway", "aeroway", "building", "transportation",
        "boundary", "water_name", "place", "transportation_name", "poi", "aerodrome_label", "housenumber",
    };
    for (int i = 0; i < LayerCount; ++i)
        if (name == names[i])
            return i;
    return -1;
}

PoiKind poiOf(const QByteArray &cls, const QByteArray &sub)
{
    if (cls == "fuel") return sub == "charging_station" ? PoiKind::Charging : PoiKind::Fuel;
    if (sub == "charging_station") return PoiKind::Charging;
    if (cls == "parking" && sub == "parking") return PoiKind::Parking;
    if (cls == "hospital") return sub == "hospital" ? PoiKind::Hospital : PoiKind::None;
    if (cls == "railway") return sub == "station" || sub == "halt" ? PoiKind::Station : PoiKind::None;
    if (cls == "ferry_terminal" || sub == "ferry_terminal") return PoiKind::Ferry;
    if (cls == "police") return PoiKind::Police;
    if (cls == "castle" || cls == "attraction" || cls == "museum" || cls == "stadium" || cls == "zoo")
        return PoiKind::Sight;
    return PoiKind::None;
}

// Tiles hold at most a little more than their own extent; anything farther
// out is damage, and is kept from overflowing what comes after.
qint32 clampCoord(qint64 v) { return qint32(std::clamp<qint64>(v, -(1 << 24), 1 << 24)); }

bool readGeometry(Reader r, Feature &f)
{
    qint64 x = 0, y = 0;
    while (!r.atEnd()) {
        const quint64 cmd = r.varint();
        const int id = int(cmd & 7);
        quint64 count = cmd >> 3;
        if (!r.ok())
            return false;
        if (id == 7) {                       // close the ring
            if (!f.ends.isEmpty() && f.ends.last() == f.points.size())
                continue;
            f.ends.append(f.points.size());
            continue;
        }
        if (id != 1 && id != 2)
            return false;
        while (count--) {
            x = clampCoord(x + zigzag(r.varint()));
            y = clampCoord(y + zigzag(r.varint()));
            if (!r.ok())
                return false;
            if (id == 1 && !f.points.isEmpty() && (f.ends.isEmpty() || f.ends.last() != f.points.size()))
                f.ends.append(f.points.size());
            f.points.append({ qint32(x), qint32(y) });
        }
    }
    if (!f.points.isEmpty() && (f.ends.isEmpty() || f.ends.last() != f.points.size()))
        f.ends.append(f.points.size());
    return r.ok();
}

} // namespace

bool Tile::decode(const QByteArray &raw)
{
    const uchar *begin = reinterpret_cast<const uchar *>(raw.constData());
    Reader tile(begin, begin + raw.size());
    while (tile.next()) {
        if (tile.field != 3 || tile.wire != 2)
            continue;
        QByteArray name;
        int extent = 4096;
        QVector<Key> keys;
        QVector<Value> values;
        std::vector<Reader> features;
        for (Reader r = tile.sub(); ; ) {
            if (!r.next()) {
                if (!r.ok())
                    return false;
                break;
            }
            if (r.field == 5 && r.wire == 0)
                extent = int(std::clamp<quint64>(r.value, 1, 1 << 16));
            if (r.wire != 2)
                continue;
            if (r.field == 1) name = r.bytes();
            else if (r.field == 2) features.push_back(r.sub());
            else if (r.field == 3) keys.append(keyOf(r.bytes()));
            else if (r.field == 4) values.append(readValue(r.sub()));
        }
        const int id = layerOf(name);
        if (id < 0)
            continue;
        Layer &layer = layers[id];
        layer.extent = extent;
        layer.features.reserve(int(features.size()));
        for (Reader r : features) {
            Feature f;
            Reader geometry;
            bool iata = false;
            while (r.next()) {
                if (r.field == 3 && r.wire == 0) {
                    f.shape = r.value <= 3 ? Shape(r.value) : Shape::None;
                } else if (r.field == 4 && r.wire == 2) {
                    geometry = r.sub();
                } else if (r.field == 2 && r.wire == 2) {
                    for (Reader tags = r.sub(); !tags.atEnd(); ) {
                        const quint64 k = tags.varint(), v = tags.varint();
                        if (!tags.ok() || k >= quint64(keys.size()) || v >= quint64(values.size()))
                            return false;
                        const Value &val = values.at(int(v));
                        const int n = int(std::clamp<qint64>(val.number, -1000000, 1000000));
                        switch (keys.at(int(k))) {
                        case NoKey: break;
                        case Class: f.cls = val.text; break;
                        case Subclass: f.sub = val.text; break;
                        case Name: f.name = QString::fromUtf8(val.text).simplified(); break;
                        case Ref: f.ref = QString::fromUtf8(val.text).simplified(); break;
                        case Rank: f.rank = n; break;
                        case Capital: f.capital = n; break;
                        case AdminLevel: f.adminLevel = n; break;
                        case Brunnel: f.level = val.text == "bridge" ? Level::Bridge
                                              : val.text == "tunnel" ? Level::Tunnel : Level::Ground; break;
                        case StackLayer: f.stack = qint8(std::clamp(n, -20, 20)); break;
                        case Oneway: f.oneway = qint8(std::clamp(n, -1, 1)); break;
                        case Ramp: f.ramp = n != 0; break;
                        case Service: f.siding = !val.text.isEmpty(); break;
                        case Intermittent: f.intermittent = n != 0; break;
                        case Maritime: f.maritime = n != 0; break;
                        case Iata: iata = !val.text.isEmpty(); break;
                        }
                    }
                }
            }
            if (!r.ok())
                return false;
            if (id == Poi && (f.poi = poiOf(f.cls, f.sub)) == PoiKind::None)
                continue;
            if (id == AerodromeLabel && !iata)
                continue;
            if (!readGeometry(geometry, f))
                return false;
            if (f.points.isEmpty())
                continue;
            bytes += int(sizeof(Feature)) + f.points.size() * int(sizeof(Point)) + f.ends.size() * 4
                + f.name.size() * 2 + 64;
            layer.features.append(f);
        }
    }
    return tile.ok();
}

}
