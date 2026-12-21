#include "hwencoder.h"

#include <QLoggingCategory>
#include <QMutex>
#include <QVector>

#include <cstring>
#include <dlfcn.h>

#include "geckocamera-codec.h"

Q_LOGGING_CATEGORY(lcHwEnc, "aap.video.hw")

namespace {

// gecko-camera's codec manager, from the library loaded on first use. It
// stays loaded: its plugins start threads of their own.
gecko::codec::CodecManager *codecManager(QString *why)
{
    static QMutex lock;
    static bool tried = false;
    static gecko::codec::CodecManager *manager = nullptr;
    static QString reason;

    QMutexLocker locker(&lock);
    if (!tried) {
        tried = true;
        void *lib = dlopen("libgeckocamera.so.0", RTLD_NOW | RTLD_GLOBAL);
        if (!lib) {
            reason = QStringLiteral("gecko-camera is not installed");
            qCInfo(lcHwEnc) << "no libgeckocamera:" << dlerror();
        } else {
            using Getter = gecko::codec::CodecManager *(*)();
            Getter get = reinterpret_cast<Getter>(dlsym(lib, "gecko_codec_manager"));
            manager = get ? get() : nullptr;
            if (!manager)
                reason = QStringLiteral("gecko-camera has no codec manager");
            else
                manager->init();
        }
    }
    if (!manager && why)
        *why = reason;
    return manager;
}

// The frame a codec is handed: it may keep the pointer past encode(), so the
// pixels live as long as the last reference to the frame.
struct OwnedFrame {
    gecko::camera::YCbCrFrame frame;
    QByteArray pixels;
};

struct Nal {
    int start; // of the payload (after the start code or the length)
    int size;
    int type;
};

// The NAL units of a buffer with start codes; empty if it has none at its
// very beginning.
QVector<Nal> annexBNals(const QByteArray &data)
{
    QVector<Nal> nals;
    const auto *d = reinterpret_cast<const uchar *>(data.constData());
    const int n = data.size();
    if (n < 4 || d[0] != 0 || d[1] != 0 || !(d[2] == 1 || (d[2] == 0 && d[3] == 1)))
        return nals;
    int payload = -1;
    for (int i = 0; i + 3 <= n; ++i) {
        if (d[i] != 0 || d[i + 1] != 0 || d[i + 2] != 1)
            continue;
        if (payload >= 0) {
            int end = i;
            while (end > payload && d[end - 1] == 0)
                --end; // the zero of a four-byte start code, trailing zeros
            if (end > payload)
                nals.append({ payload, end - payload, d[payload] & 0x1f });
        }
        payload = i + 3;
        i += 2;
    }
    if (payload >= 0 && payload < n)
        nals.append({ payload, n - payload, d[payload] & 0x1f });
    return nals;
}

// The NAL units of a buffer where each has its length in front (four bytes,
// big-endian); empty unless the lengths add up to the buffer exactly.
QVector<Nal> lengthPrefixedNals(const QByteArray &data)
{
    QVector<Nal> nals;
    const auto *d = reinterpret_cast<const uchar *>(data.constData());
    const int n = data.size();
    int at = 0;
    while (at + 4 <= n) {
        const quint32 size = (quint32(d[at]) << 24) | (quint32(d[at + 1]) << 16) | (quint32(d[at + 2]) << 8) | d[at + 3];
        at += 4;
        if (size == 0 || size > quint32(n - at))
            return QVector<Nal>();
        nals.append({ at, int(size), d[at] & 0x1f });
        at += int(size);
    }
    if (at != n)
        return QVector<Nal>();
    return nals;
}

void appendNal(QByteArray *out, const QByteArray &data, const Nal &nal)
{
    static const char startCode[] = { 0, 0, 0, 1 };
    out->append(startCode, 4);
    out->append(data.constData() + nal.start, nal.size);
}

class Listener : public gecko::codec::VideoEncoderListener
{
public:
    HwEncoder::Output output;
    HwEncoder::Failure failure;
    QByteArray config; // SPS + PPS, for key frames that come without

    void onEncodedFrame(uint8_t *data, size_t size, uint64_t timestampUs, gecko::codec::FrameType frameType) override
    {
        bool key = frameType == gecko::codec::KeyFrame;
        const QByteArray au = HwEncoder::normalise(
            QByteArray::fromRawData(reinterpret_cast<const char *>(data), int(size)), &config, &key);
        if (!au.isEmpty() && output)
            output(au, timestampUs, key);
    }

    void onEncoderError(std::string errorDescription) override
    {
        if (failure)
            failure(QString::fromStdString(errorDescription));
    }
};

} // namespace

struct HwEncoder::Private {
    std::shared_ptr<gecko::codec::VideoEncoder> encoder;
    Listener listener;
    QSize size;
};

HwEncoder::HwEncoder()
    : d(new Private)
{
}

HwEncoder::~HwEncoder()
{
    stop();
}

bool HwEncoder::available(QString *why)
{
    gecko::codec::CodecManager *manager = codecManager(why);
    if (!manager)
        return false;
    if (!manager->videoEncoderAvailable(gecko::codec::VideoCodecH264)) {
        if (why)
            *why = QStringLiteral("this phone offers no hardware H.264 encoder");
        return false;
    }
    return true;
}

bool HwEncoder::start(const QSize &size, int fps, int bitrateKbps, const Output &output, const Failure &failure,
                      QString *error)
{
    stop();
    gecko::codec::CodecManager *manager = codecManager(error);
    if (!manager)
        return false;
    // The codec takes 4:2:0 planes: both sides even.
    if (size.width() % 2 || size.height() % 2) {
        *error = QStringLiteral("odd frame size %1x%2").arg(size.width()).arg(size.height());
        return false;
    }
    std::shared_ptr<gecko::codec::VideoEncoder> encoder;
    if (!manager->createVideoEncoder(gecko::codec::VideoCodecH264, encoder) || !encoder) {
        *error = QStringLiteral("no hardware H.264 encoder (none, or all in use)");
        return false;
    }
    d->listener.output = output;
    d->listener.failure = failure;
    d->listener.config.clear();
    encoder->setListener(&d->listener);

    gecko::codec::VideoEncoderMetadata meta;
    memset(&meta, 0, sizeof(meta));
    meta.codecType = gecko::codec::VideoCodecH264;
    meta.width = size.width();
    meta.height = size.height();
    meta.stride = size.width();
    meta.sliceHeight = size.height();
    meta.bitrate = bitrateKbps * 1000;
    meta.framerate = fps;
    if (!encoder->init(meta)) {
        *error = QStringLiteral("the hardware encoder refused %1x%2 at %3 kbit/s")
                     .arg(size.width()).arg(size.height()).arg(bitrateKbps);
        return false;
    }
    d->encoder = encoder;
    d->size = size;
    qCInfo(lcHwEnc) << "hardware encoder started" << size << fps << "fps" << bitrateKbps << "kbps";
    return true;
}

void HwEncoder::stop()
{
    if (!d->encoder)
        return;
    // Destroying it stops the codec and its threads; the listener goes after.
    d->encoder.reset();
    d->listener.output = nullptr;
    d->listener.failure = nullptr;
}

bool HwEncoder::running() const
{
    return bool(d->encoder);
}

bool HwEncoder::encode(const quint8 *y, const quint8 *u, const quint8 *v, quint64 timestampUs, bool keyFrame)
{
    if (!d->encoder)
        return false;
    const int w = d->size.width(), h = d->size.height();
    const int lumaBytes = w * h, chromaBytes = (w / 2) * (h / 2);

    auto owned = std::make_shared<OwnedFrame>();
    owned->pixels.resize(lumaBytes + 2 * chromaBytes);
    quint8 *p = reinterpret_cast<quint8 *>(owned->pixels.data());
    memcpy(p, y, size_t(lumaBytes));
    memcpy(p + lumaBytes, u, size_t(chromaBytes));
    memcpy(p + lumaBytes + chromaBytes, v, size_t(chromaBytes));

    gecko::camera::YCbCrFrame &f = owned->frame;
    f.y = p;
    f.cb = p + lumaBytes;
    f.cr = p + lumaBytes + chromaBytes;
    f.yStride = quint16(w);
    f.cStride = quint16(w / 2);
    f.chromaStep = 1;
    f.width = quint16(w);
    f.height = quint16(h);
    f.timestampUs = timestampUs;

    // The frame pointer shares the ownership of the pixels.
    return d->encoder->encode(std::shared_ptr<const gecko::camera::YCbCrFrame>(owned, &owned->frame), keyFrame);
}

QByteArray HwEncoder::normalise(const QByteArray &data, QByteArray *config, bool *keyFrame)
{
    QVector<Nal> nals = annexBNals(data);
    if (nals.isEmpty())
        nals = lengthPrefixedNals(data);
    if (nals.isEmpty())
        return QByteArray();

    QByteArray sets;
    bool picture = false, idr = false;
    for (const Nal &nal : nals) {
        if (nal.type == 7 || nal.type == 8)
            appendNal(&sets, data, nal);
        else if (nal.type == 5)
            picture = idr = true;
        else if (nal.type >= 1 && nal.type <= 4)
            picture = true;
    }
    if (!sets.isEmpty())
        *config = sets;
    if (!picture)
        return QByteArray(); // parameter sets only: they go out with the key frame

    *keyFrame = idr;
    QByteArray out;
    out.reserve(data.size() + config->size() + 4 * nals.size());
    if (idr && sets.isEmpty())
        out.append(*config);
    for (const Nal &nal : nals)
        appendNal(&out, data, nal);
    return out;
}

int HwEncoder::profileOf(const QByteArray &annexB)
{
    for (const Nal &nal : annexBNals(annexB)) {
        if (nal.type == 7 && nal.size >= 2)
            return uchar(annexB.at(nal.start + 1));
    }
    return -1;
}
