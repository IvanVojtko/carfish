#include "videosource.h"

#include "hwencoder.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QLoggingCategory>
#include <QMetaObject>
#include <QMutex>
#include <QThread>
#include <QTimer>
#include <QWaitCondition>

#include <atomic>
#include <functional>

#if defined(__aarch64__) || defined(__ARM_NEON)
#include <arm_neon.h>
#define CARFISH_NEON 1
#endif

// droidvenc's private color-format query (gst-droid gstdroidquery.c).
#define DROID_COLOR_FORMAT_QUERY "GetDroidVideoColorFormatQuery"
// HAL_PIXEL_FORMAT_YV12; droidvenc's pool hands us YV12 gralloc buffers.
#define DEFAULT_DROID_COLOR_FORMAT 0x32315659

#include <gst/app/gstappsink.h>
#include <gst/app/gstappsrc.h>
#include <gst/gst.h>
#include <gst/video/video.h>

#include <wels/codec_api.h>
#include <wels/codec_app_def.h>
#include <wels/codec_def.h>

Q_LOGGING_CATEGORY(lcVideo, "aap.video")

// Encoder candidates in order of preference. We feed system-memory frames from
// the offscreen QML renderer, so we need an encoder that accepts plain
// video/x-raw. droidvenc (the gstreamer1.0-droid HW encoder) only accepts
// Android HAL buffers (video/x-raw(memory:DroidVideoMetaData)) produced by
// droidcamsrc/droidvdec, so it cannot encode our CPU frames -- keep it last as
// a nonfunctional fallback. v4l2h264enc is a kernel M2M HW encoder (system
// memory) where present; the rest are software.
//
// Tested on a Jolla C2 (2026-12-12) against a fake head unit: droidvenc hands
// out its buffer pool, but the MediaTek Codec2 encoder (c2.mtk.avc.encoder)
// rejects the configuration (BAD_VALUE) for every color format tried (HAL
// YV12, YUV420 flexible, planar), and with semi-planar (21) the phone froze
// and needed a hard reboot. Do not force it on a phone in use. The hardware
// encoder that does work is reached another way: see HwEncoder.
static const char *const kEncoders[][2] = {
    { "v4l2h264enc", "v4l2h264enc name=enc" },
    { "x264enc", "x264enc name=enc tune=zerolatency speed-preset=ultrafast byte-stream=true" },
    { "openh264enc", "openh264enc name=enc complexity=low rate-control=bitrate" },
    { "avenc_h264", "avenc_h264 name=enc" },
    { "droidvenc", "droidvenc name=enc" },
};

namespace {

// A thread that runs one function (QThread::create() came with Qt 5.10).
class FnThread : public QThread
{
public:
    explicit FnThread(std::function<void()> fn) : m_fn(std::move(fn)) {}

protected:
    void run() override { m_fn(); }

private:
    std::function<void()> m_fn;
};

// RGBX bytes to I420, BT.601 limited range. At 1080p this runs over two
// million pixels a frame: with NEON, 16 of them at a time. Both paths give
// the same bytes.
inline void lumaRow(const quint8 *row, quint8 *yd, int w)
{
    int x = 0;
#ifdef CARFISH_NEON
    const uint8x8_t cr = vdup_n_u8(66), cg = vdup_n_u8(129), cb = vdup_n_u8(25);
    const uint8x16_t c16 = vdupq_n_u8(16);
    for (; x + 16 <= w; x += 16) {
        const uint8x16x4_t p = vld4q_u8(row + x * 4);
        uint16x8_t lo = vmull_u8(vget_low_u8(p.val[0]), cr);
        lo = vmlal_u8(lo, vget_low_u8(p.val[1]), cg);
        lo = vmlal_u8(lo, vget_low_u8(p.val[2]), cb);
        uint16x8_t hi = vmull_u8(vget_high_u8(p.val[0]), cr);
        hi = vmlal_u8(hi, vget_high_u8(p.val[1]), cg);
        hi = vmlal_u8(hi, vget_high_u8(p.val[2]), cb);
        // The rounding shift is the scalar path's "+ 128 >> 8".
        const uint8x16_t y = vcombine_u8(vrshrn_n_u16(lo, 8), vrshrn_n_u16(hi, 8));
        vst1q_u8(yd + x, vaddq_u8(y, c16));
    }
#endif
    for (; x < w; ++x) {
        const int r = row[x * 4 + 0], g = row[x * 4 + 1], b = row[x * 4 + 2];
        yd[x] = quint8(((66 * r + 129 * g + 25 * b + 128) >> 8) + 16);
    }
}

// One row of U and of V from two rows of pixels: each 2x2 block averaged.
inline void chromaRow(const quint8 *r0, const quint8 *r1, quint8 *ud, quint8 *vd, int w)
{
    const int cw = w / 2;
    int x = 0;
#ifdef CARFISH_NEON
    const int16x8_t c128 = vdupq_n_s16(128);
    for (; x + 8 <= cw; x += 8) {
        const uint8x16x4_t a = vld4q_u8(r0 + x * 8), b = vld4q_u8(r1 + x * 8);
        const int16x8_t r = vreinterpretq_s16_u16(
            vshrq_n_u16(vaddq_u16(vpaddlq_u8(a.val[0]), vpaddlq_u8(b.val[0])), 2));
        const int16x8_t g = vreinterpretq_s16_u16(
            vshrq_n_u16(vaddq_u16(vpaddlq_u8(a.val[1]), vpaddlq_u8(b.val[1])), 2));
        const int16x8_t bl = vreinterpretq_s16_u16(
            vshrq_n_u16(vaddq_u16(vpaddlq_u8(a.val[2]), vpaddlq_u8(b.val[2])), 2));
        int16x8_t u = vmulq_n_s16(bl, 112);
        u = vmlsq_n_s16(u, r, 38);
        u = vmlsq_n_s16(u, g, 74);
        u = vaddq_s16(vshrq_n_s16(vaddq_s16(u, c128), 8), c128);
        vst1_u8(ud + x, vqmovun_s16(u));
        int16x8_t v = vmulq_n_s16(r, 112);
        v = vmlsq_n_s16(v, g, 94);
        v = vmlsq_n_s16(v, bl, 18);
        v = vaddq_s16(vshrq_n_s16(vaddq_s16(v, c128), 8), c128);
        vst1_u8(vd + x, vqmovun_s16(v));
    }
#endif
    for (; x < cw; ++x) {
        const int i0 = 2 * x * 4, i1 = qMin(2 * x + 1, w - 1) * 4;
        const int r = (r0[i0] + r0[i1] + r1[i0] + r1[i1]) >> 2;
        const int g = (r0[i0 + 1] + r0[i1 + 1] + r1[i0 + 1] + r1[i1 + 1]) >> 2;
        const int b = (r0[i0 + 2] + r0[i1 + 2] + r1[i0 + 2] + r1[i1 + 2]) >> 2;
        ud[x] = quint8(((-38 * r - 74 * g + 112 * b + 128) >> 8) + 128);
        vd[x] = quint8(((112 * r - 94 * g - 18 * b + 128) >> 8) + 128);
    }
}

// `top` is the picture's top row and `stride` the way to the row below it
// (negative for a frame stored bottom row first).
void rgbxToI420(const quint8 *top, int stride, int w, int h,
                quint8 *yP, int yStride, quint8 *uP, int uStride, quint8 *vP, int vStride)
{
    for (int y = 0; y < h; ++y)
        lumaRow(top + y * stride, yP + y * yStride, w);
    for (int y = 0; y < h / 2; ++y)
        chromaRow(top + 2 * y * stride, top + qMin(2 * y + 1, h - 1) * stride,
                  uP + y * uStride, vP + y * vStride, w);
}

} // namespace

// A hardware encoder that has given no picture after this long (ms) is
// given up. Frames are fed to it all the while.
static constexpr int kHardwareWaitMs = 3000;
// How long a hardware encoder gets to stop (ms) before its thread is left
// behind: a codec that hangs must not take the app with it.
static constexpr int kHardwareStopMs = 1500;
// The hardware encoder is started anew for a key frame (renewHardware()) no
// more often than this (ms): a car that falls behind asks with every frame.
static constexpr int kHardwareRenewGapMs = 1000;

VideoSource::VideoSource(QObject *parent)
    : QObject(parent)
    , m_hwWatch(new QTimer(this))
    , m_hwRenew(new QTimer(this))
{
    m_hwWatch->setSingleShot(true);
    m_hwWatch->setInterval(kHardwareWaitMs);
    connect(m_hwWatch, &QTimer::timeout, this, [this] {
        if (m_hwActive && !m_hwProven)
            fallBackToSoftware(QStringLiteral("it gave no picture in %1 s").arg(kHardwareWaitMs / 1000));
    });
    m_hwRenew->setSingleShot(true);
    connect(m_hwRenew, &QTimer::timeout, this, [this] {
        if (m_hwKeyWanted)
            renewHardware();
    });
}

VideoSource::~VideoSource()
{
    stop();
}

// Override the color format we report to droidvenc, from a file, so candidates
// can be tried without rebuilding:  echo 0x32315659 > ~/carfish-colorfmt
static int droidColorFormat()
{
    QFile f(QDir::homePath() + QStringLiteral("/carfish-colorfmt"));
    if (f.open(QIODevice::ReadOnly | QIODevice::Text)) {
        bool ok = false;
        const QString s = QString::fromLatin1(f.readLine()).trimmed();
        const int v = s.toInt(&ok, 0); // base 0 accepts 0x.. and decimal
        if (ok)
            return v;
    }
    return DEFAULT_DROID_COLOR_FORMAT;
}

// Answers droidvenc's upstream color-format query on the appsrc src pad, the
// role droidcamsrc plays in a normal pipeline.
static GstPadProbeReturn colorFormatQueryProbe(GstPad *, GstPadProbeInfo *info, gpointer user)
{
    GstQuery *q = GST_PAD_PROBE_INFO_QUERY(info);
    if (!q || GST_QUERY_TYPE(q) != GST_QUERY_CUSTOM)
        return GST_PAD_PROBE_OK;
    GstStructure *s = gst_query_writable_structure(q);
    if (!s || g_strcmp0(gst_structure_get_name(s), DROID_COLOR_FORMAT_QUERY) != 0)
        return GST_PAD_PROBE_OK;
    gst_structure_set(s, "color-format", G_TYPE_INT, GPOINTER_TO_INT(user), nullptr);
    return GST_PAD_PROBE_HANDLED;
}

// One run of the encoder thread, and all the thread works with: the frame
// waiting for it, the encoder, its buffers. An object of its own, shared with
// the thread, because a hardware codec can hang: its thread is then left
// behind with this, and nothing here is used by anyone else again.
struct VideoSource::Run {
    // Set before the thread starts.
    bool hardware = false;
    QSize size;
    int fps = 30;
    int bitrateKbps = 0;
    int generation = 0;
    ISVCEncoder *svc = nullptr; // software: made by start(), destroyed with the run

    // The frame waiting (at most one: a newer frame replaces one not taken yet).
    QMutex lock;
    QWaitCondition wake;
    QImage pending;
    bool pendingBottomUp = false;
    bool quit = false;
    int replaced = 0;
    std::atomic<bool> busy{false};    // a frame is waiting or being converted
    std::atomic<bool> wantKey{false}; // the next frame is to be an IDR (software)
    std::atomic<bool> renew{false};   // hardware: a new codec before the next frame

    // The VideoSource, until it lets go of this run (it ended, or was left
    // behind): what the thread has to say goes through tell().
    QMutex ownerLock;
    VideoSource *owner = nullptr;
    template <typename F> void tell(F f)
    {
        QMutexLocker locker(&ownerLock);
        if (owner)
            f(owner);
    }

    // The thread's own.
    std::unique_ptr<HwEncoder> hw;
    QByteArray i420;
    quint64 frameIndex = 0;
    int statFrames = 0, statSkipped = 0;
    qint64 statConvertUs = 0, statEncodeUs = 0;

    ~Run()
    {
        if (svc) {
            svc->Uninitialize();
            WelsDestroySVCEncoder(svc);
        }
    }

    void convert(const QImage &img, bool bottomUp)
    {
        const int w = size.width(), h = size.height();
        quint8 *yP = reinterpret_cast<quint8 *>(i420.data());
        quint8 *uP = yP + w * h;
        quint8 *vP = uP + (w / 2) * (h / 2);
        const int cs = w / 2;
        const int stride = img.bytesPerLine();
        if (bottomUp)
            rgbxToI420(img.constBits() + (h - 1) * stride, -stride, w, h, yP, w, uP, cs, vP, cs);
        else
            rgbxToI420(img.constBits(), stride, w, h, yP, w, uP, cs, vP, cs);
    }

    void deliver(const QByteArray &au, quint64 ptsUs, bool key)
    {
        const int gen = generation;
        tell([&](VideoSource *o) {
            QMetaObject::invokeMethod(o, "deliverSample", Qt::QueuedConnection,
                                      Q_ARG(QByteArray, au), Q_ARG(quint64, ptsUs), Q_ARG(bool, key),
                                      Q_ARG(int, gen));
        });
    }

    void fail(const QString &what)
    {
        const int gen = generation;
        tell([&](VideoSource *o) {
            QMetaObject::invokeMethod(o, "hardwareError", Qt::QueuedConnection,
                                      Q_ARG(QString, what), Q_ARG(int, gen));
        });
    }

    void startHardware();
    void encodeSoftware();
    void encodeHardware();
    void loop();
};

// Initialise the bundled openh264 encoder for Constrained Baseline, real-time.
// Returns it (an ISVCEncoder), or null with *error set.
void *VideoSource::createOpenH264(int bitrateKbps, QString *error)
{
    ISVCEncoder *svc = nullptr;
    if (WelsCreateSVCEncoder(&svc) != 0 || !svc) {
        *error = QStringLiteral("WelsCreateSVCEncoder failed");
        return nullptr;
    }

    const int w = m_size.width(), h = m_size.height();
    const int bps = bitrateKbps * 1000;

    SEncParamExt p;
    memset(&p, 0, sizeof(p));
    svc->GetDefaultParams(&p); // sensible defaults, then override what matters
    p.iUsageType = CAMERA_VIDEO_REAL_TIME;
    p.iPicWidth = w;
    p.iPicHeight = h;
    p.iTargetBitrate = bps;
    p.iMaxBitrate = bps;
    p.iRCMode = RC_BITRATE_MODE;
    p.fMaxFrameRate = float(m_fps);
    p.iTemporalLayerNum = 1;
    p.iSpatialLayerNum = 1;
    p.uiIntraPeriod = guint(m_fps * 2); // IDR every 60 frames (plus on-demand)
    p.iComplexityMode = LOW_COMPLEXITY;
    p.iEntropyCodingModeFlag = 0;       // CAVLC: required for Baseline
    p.bEnableFrameSkip = false;         // every frame handed over is encoded
    p.bEnableDenoise = false;
    p.bPrefixNalAddingCtrl = false;
    p.eSpsPpsIdStrategy = CONSTANT_ID;
    p.bEnableFrameCroppingFlag = true;
    p.iMultipleThreadIdc = 1;           // single thread + single slice: 1 NAL/frame
    p.bEnableSceneChangeDetect = true;
    // Off: it marks macroblocks that barely changed as background and skips
    // them whatever is left in them. With frames only drawn when the screen
    // changes, the faint rest of a pane that faded out then stayed on the
    // car's screen until the next IDR; without it the frame after is clean.
    p.bEnableBackgroundDetection = false;

    SSpatialLayerConfig &l = p.sSpatialLayers[0];
    l.iVideoWidth = w;
    l.iVideoHeight = h;
    l.fFrameRate = float(m_fps);
    l.iSpatialBitrate = bps;
    l.iMaxSpatialBitrate = bps;
    l.uiProfileIdc = PRO_BASELINE;
    l.uiLevelIdc = LEVEL_3_1;
    l.sSliceArgument.uiSliceMode = SM_SINGLE_SLICE;

    if (svc->InitializeExt(&p) != 0) {
        WelsDestroySVCEncoder(svc);
        *error = QStringLiteral("openh264 InitializeExt rejected %1x%2").arg(w).arg(h);
        return nullptr;
    }
    // Emit I420 input (the default, but be explicit).
    int fmt = videoFormatI420;
    svc->SetOption(ENCODER_OPTION_DATAFORMAT, &fmt);

    emit pipelineInfo(QStringLiteral("encoder openh264 (constrained-baseline) @ %1 kbps").arg(bitrateKbps));
    qCInfo(lcVideo) << "openh264" << m_size << m_fps << "fps" << bitrateKbps << "kbps";
    return svc;
}

// Encode i420 with openh264; the Annex-B access unit goes to the owner's
// deliverSample() (its own thread), like the GStreamer path's, so SPS/PPS
// splitting and signalling are shared.
void VideoSource::Run::encodeSoftware()
{
    const int w = size.width(), h = size.height();
    quint8 *yP = reinterpret_cast<quint8 *>(i420.data());
    quint8 *uP = yP + w * h;
    quint8 *vP = uP + (w / 2) * (h / 2);
    const int cs = w / 2; // chroma stride

    if (wantKey.exchange(false))
        svc->ForceIntraFrame(true);

    SSourcePicture pic;
    memset(&pic, 0, sizeof(pic));
    pic.iColorFormat = videoFormatI420;
    pic.iPicWidth = w;
    pic.iPicHeight = h;
    pic.iStride[0] = w;
    pic.iStride[1] = cs;
    pic.iStride[2] = cs;
    pic.pData[0] = yP;
    pic.pData[1] = uP;
    pic.pData[2] = vP;
    pic.uiTimeStamp = qint64(frameIndex) * 1000 / fps; // ms

    SFrameBSInfo info;
    memset(&info, 0, sizeof(info));
    const int ret = svc->EncodeFrame(&pic, &info);
    if (ret != cmResultSuccess) {
        tell([&](VideoSource *o) {
            emit o->pipelineError(QStringLiteral("openh264 EncodeFrame failed (%1)").arg(ret));
        });
        return;
    }
    if (info.eFrameType == videoFrameTypeSkip || info.eFrameType == videoFrameTypeInvalid)
        return;

    // Concatenate every NAL of every layer: the buffers are already Annex-B.
    QByteArray au;
    au.reserve(info.iFrameSizeInBytes);
    for (int li = 0; li < info.iLayerNum; ++li) {
        const SLayerBSInfo &layer = info.sLayerInfo[li];
        int bytes = 0;
        for (int n = 0; n < layer.iNalCount; ++n)
            bytes += layer.pNalLengthInByte[n];
        au.append(reinterpret_cast<const char *>(layer.pBsBuf), bytes);
    }

    const bool key = info.eFrameType == videoFrameTypeIDR || info.eFrameType == videoFrameTypeI;
    const quint64 ptsUs = gst_util_uint64_scale(frameIndex, G_USEC_PER_SEC, guint64(fps));
    ++frameIndex;
    deliver(au, ptsUs, key);
}

// Hand i420 to the hardware encoder. What it makes of it comes back on a
// thread of the codec's (the callbacks set up in loop()).
void VideoSource::Run::encodeHardware()
{
    if (!hw)
        return; // it never started: frames fall through until the owner ends this run
    const int w = size.width(), h = size.height();
    const quint8 *yP = reinterpret_cast<const quint8 *>(i420.constData());
    const quint8 *uP = yP + w * h;
    const quint8 *vP = uP + (w / 2) * (h / 2);
    const quint64 ptsUs = gst_util_uint64_scale(frameIndex, G_USEC_PER_SEC, guint64(fps));
    ++frameIndex;
    // Never asked for a key frame: the codec would not hear of it (see
    // VideoSource::renewHardware()).
    if (!hw->encode(yP, uP, vP, ptsUs, false))
        fail(QStringLiteral("it would not take a frame"));
}

// Started on the encoder thread, not by the VideoSource: if the codec hangs
// while it is set up (or while the one before is closed), it is this thread
// that hangs.
void VideoSource::Run::startHardware()
{
    hw.reset(); // the one before is gone, with what it had not given yet
    hw.reset(new HwEncoder);
    QString error;
    const bool ok = hw->start(size, fps, bitrateKbps,
                              [this](const QByteArray &au, quint64 ptsUs, bool key) { deliver(au, ptsUs, key); },
                              [this](const QString &what) { fail(what); }, &error);
    if (!ok) {
        hw.reset();
        fail(error);
    }
}

// The encoder thread: takes the waiting frame, encodes it, says so.
void VideoSource::Run::loop()
{
    i420.resize(size.width() * size.height() * 3 / 2);
    if (hardware)
        startHardware();

    QElapsedTimer sinceLog;
    sinceLog.start();
    for (;;) {
        QImage frame;
        bool bottomUp = false;
        {
            QMutexLocker locker(&lock);
            while (!quit && pending.isNull())
                wake.wait(&lock);
            if (quit)
                break;
            frame = pending;
            pending = QImage();
            bottomUp = pendingBottomUp;
            statSkipped += replaced;
            replaced = 0;
        }
        QElapsedTimer took;
        took.start();
        convert(frame, bottomUp);
        const qint64 convertNs = took.nsecsElapsed();
        // The pixels are let go of and "ready for the next" said before the
        // encoding, not after it: the car screen draws its next frame (into
        // the same buffer, which it would have to copy while this still held
        // on to it) while this one is encoded, and that one waits here.
        frame = QImage();
        {
            QMutexLocker locker(&lock);
            if (pending.isNull())
                busy.store(false);
        }
        tell([](VideoSource *o) { emit o->frameDone(); });
        if (hardware && hw && renew.exchange(false))
            startHardware(); // this frame is its first, and so a key frame
        if (hardware)
            encodeHardware();
        else
            encodeSoftware();
        ++statFrames;
        statConvertUs += convertNs / 1000;
        statEncodeUs += (took.nsecsElapsed() - convertNs) / 1000;

        if (sinceLog.elapsed() >= 10000) {
            const QString line = QStringLiteral("%1 frames in %2 s, a frame: convert %3 ms, %4 %5 ms%6")
                    .arg(statFrames)
                    .arg(sinceLog.elapsed() / 1000.0, 0, 'f', 0)
                    .arg(statConvertUs / 1000.0 / statFrames, 0, 'f', 1)
                    .arg(hardware ? QStringLiteral("hand to the hardware encoder") : QStringLiteral("encode"))
                    .arg(statEncodeUs / 1000.0 / statFrames, 0, 'f', 1)
                    .arg(statSkipped ? QStringLiteral(", %1 not encoded (a newer one came)").arg(statSkipped)
                                     : QString());
            tell([&](VideoSource *o) { emit o->pipelineInfo(line); });
            statFrames = statSkipped = 0;
            statConvertUs = statEncodeUs = 0;
            sinceLog.restart();
        }
    }
    // On this thread: a codec that hangs while it closes hangs only this.
    hw.reset();
}

void VideoSource::startRun(bool hardware, void *svc)
{
    m_run = std::make_shared<Run>();
    m_run->hardware = hardware;
    m_run->size = m_size;
    m_run->fps = m_fps;
    m_run->bitrateKbps = m_bitrateKbps;
    m_run->generation = m_generation;
    m_run->svc = static_cast<ISVCEncoder *>(svc);
    m_run->owner = this;
    const std::shared_ptr<Run> run = m_run;
    m_thread = new FnThread([run] { run->loop(); });
    m_thread->setObjectName(QStringLiteral("carfish-encode"));
    m_thread->start();
}

// Ends the run. A software run is waited for. A hardware run gets `waitMs`:
// a thread still inside the codec by then is left behind with its run, and
// false returned.
bool VideoSource::endRun(int waitMs)
{
    if (!m_run)
        return true;
    {
        QMutexLocker locker(&m_run->lock);
        m_run->quit = true;
        m_run->pending = QImage();
        m_run->wake.wakeAll();
    }
    {
        // From here on the thread has nothing to tell us.
        QMutexLocker locker(&m_run->ownerLock);
        m_run->owner = nullptr;
    }
    const bool done = waitMs < 0 ? m_thread->wait() : m_thread->wait(ulong(waitMs));
    if (done)
        delete m_thread;
    else
        connect(m_thread, &QThread::finished, m_thread, &QObject::deleteLater);
    m_thread = nullptr;
    m_run.reset();
    return done;
}

bool VideoSource::busy() const
{
    return m_run && m_run->busy.load();
}

void VideoSource::hardwareError(const QString &what, int generation)
{
    if (generation == m_generation && m_hwActive)
        fallBackToSoftware(what);
}

// The hardware encoder is no use (now, on this phone, at this size): the
// software encoder goes on from here, with a codec config and a key frame
// of its own. In the usual case nothing had reached the car yet.
void VideoSource::fallBackToSoftware(const QString &why)
{
    if (!m_hwActive)
        return;
    m_hwWatch->stop();
    m_hwRenew->stop();
    m_hwKeyWanted = false;
    const bool ended = endRun(kHardwareStopMs);
    m_hwActive = false;
    m_threaded = false;
    ++m_generation; // what the hardware encoder still has on its way is dropped
    m_configSent = false;
    emit pipelineInfo(QStringLiteral("hardware encoder given up (%1)%2: the software encoder takes over")
                          .arg(why, ended ? QString() : QStringLiteral(", and it does not answer any more")));
    emit hardwareFailed(why);
    QString error;
    void *svc = createOpenH264(m_bitrateKbps, &error);
    if (!svc) {
        emit pipelineError(error);
        return;
    }
    m_threaded = true;
    startRun(false, svc);
    emit frameDone();
}

// A key frame from the hardware encoder. It cannot be asked for one:
// gecko-camera's encode() takes the wish, and droidmedia leaves it on the
// input buffer, where the codec never looks (nothing sends it
// "request-sync"). By itself the codec makes a key frame every 2 s of its
// frame rate, 60 frames, and a still screen is drawn once a second: a car
// that gave us its screen after the first key frame had gone by stayed black
// for up to a minute. What a codec does start with is a key frame, so a new
// one is started in place of the old (about as long as a few frames take).
void VideoSource::renewHardware()
{
    if (!m_hwActive || !m_hwProven)
        return; // its first picture is still to come, and that is a key frame
    m_hwKeyWanted = true;
    if (m_hwRenew->isActive())
        return;
    if (m_sinceRenew.isValid() && m_sinceRenew.elapsed() < kHardwareRenewGapMs) {
        m_hwRenew->start(kHardwareRenewGapMs - int(m_sinceRenew.elapsed()));
        return;
    }
    m_hwKeyWanted = false;
    m_sinceRenew.start();
    // As with every start: it has to show a picture in time, and is on
    // record until it has.
    m_hwProven = false;
    m_hwWatch->start();
    emit pipelineInfo(QStringLiteral("hardware encoder: started anew for a key frame"));
    emit hardwareStarting();
    m_run->renew.store(true);
}

void VideoSource::deliverSample(const QByteArray &au, quint64 ptsUs, bool keyFrame, int generation)
{
    if (generation != m_generation)
        return;
    if (keyFrame)
        m_hwKeyWanted = false; // the one that was waited for, whoever made it
    if (m_hwActive && !m_hwProven) {
        if (!keyFrame)
            return; // the stream starts at its first key frame
        // Cars have to show Constrained Baseline and nothing else. An
        // encoder that picks another profile by itself is not for them.
        const int profile = HwEncoder::profileOf(au);
        if (profile != 66) {
            fallBackToSoftware(profile < 0 ? QStringLiteral("its key frame has no SPS")
                                           : QStringLiteral("it makes H.264 profile %1, not Baseline").arg(profile));
            return;
        }
        m_hwProven = true;
        m_hwWatch->stop();
        emit pipelineInfo(QStringLiteral("hardware encoder: first picture out, Baseline"));
        emit hardwareWorks();
    }
    handleSample(au, ptsUs, keyFrame);
}

bool VideoSource::start(const QSize &size, int fps, int bitrateKbps, QString *error)
{
    stop();
    m_size = size;
    m_fps = fps;
    m_frameIndex = 0;
    m_configSent = false;
    m_bitrateKbps = bitrateKbps;

    // The phone's hardware encoder, when the user asked for it. It is set
    // up by the encoder thread; whether it works shows in what comes out.
    if (m_wantHw) {
        QString hwErr;
        if (HwEncoder::available(&hwErr)) {
            m_hwActive = true;
            m_hwProven = false;
            m_hwKeyWanted = false;
            m_sinceRenew.invalidate();
            m_threaded = true;
            m_hwWatch->start();
            emit pipelineInfo(QStringLiteral("encoder: the phone's hardware H.264 @ %1 kbps").arg(bitrateKbps));
            emit hardwareStarting();
            startRun(true, nullptr);
            return true;
        }
        emit pipelineInfo(QStringLiteral("hardware encoder not used: %1").arg(hwErr));
        emit hardwareFailed(hwErr);
    }

    // Preferred: the bundled openh264 software encoder. Self-contained (no
    // GStreamer H.264 element needed on the device) and always Constrained
    // Baseline, which is what head units require. Fall back to GStreamer
    // encoders only if it somehow fails to initialise.
    QString ohErr;
    if (void *svc = createOpenH264(bitrateKbps, &ohErr)) {
        m_threaded = true;
        startRun(false, svc);
        return true;
    }
    emit pipelineInfo(QStringLiteral("openh264 unavailable (%1); trying GStreamer encoders").arg(ohErr));

    const char *encoder = nullptr;
    const char *encoderName = nullptr;
    for (const auto &e : kEncoders) {
        if (GstElementFactory *f = gst_element_factory_find(e[0])) {
            gst_object_unref(f);
            encoderName = e[0];
            encoder = e[1];
            break;
        }
    }
    if (!encoder) {
        *error = QStringLiteral("no H.264 encoder element available");
        return false;
    }
    m_droid = qstrcmp(encoderName, "droidvenc") == 0;

    // Baseline profile, no B-frames: head units are only required to decode
    // H.264 Constrained Baseline.
    //
    // Two pipelines. Software/V4L2 encoders take system-memory frames: let
    // videoconvert pick the raw format they accept. droidvenc (Android HW) only
    // accepts gralloc buffers it allocates itself (YV12,
    // memory:DroidVideoMetaData), so appsrc produces those caps and we fill
    // buffers from droidvenc's own pool (see acquireDroidPool / fillDroidBuffer);
    // no videoconvert, the RGBA->YV12 convert happens as we fill each buffer.
    QString desc;
    if (m_droid) {
        // droidvenc only emits stream-format=avc; force that on its src pad and
        // let h264parse convert avc -> byte-stream (Annex-B) for the head unit.
        desc = QStringLiteral(
            "appsrc name=src is-live=true format=time do-timestamp=false "
            "caps=\"video/x-raw(memory:DroidVideoMetaData),format=YV12,width=%1,height=%2,framerate=%3/1\" "
            "! %4 "
            "! video/x-h264,stream-format=avc,alignment=au "
            "! h264parse config-interval=-1 "
            "! video/x-h264,stream-format=byte-stream,alignment=au "
            "! appsink name=sink emit-signals=false sync=false max-buffers=4 drop=false")
                .arg(size.width()).arg(size.height()).arg(fps).arg(QString::fromLatin1(encoder));
    } else {
        // Force I420 4:2:0 so the encoder can't negotiate a 4:4:4/high profile;
        // head units require H.264 Constrained Baseline.
        desc = QStringLiteral(
            "appsrc name=src is-live=true format=time do-timestamp=false "
            "caps=video/x-raw,format=RGBA,width=%1,height=%2,framerate=%3/1 "
            "! queue ! videoconvert ! video/x-raw,format=I420 "
            "! %4 "
            "! h264parse config-interval=-1 "
            "! video/x-h264,stream-format=byte-stream,alignment=au,profile=constrained-baseline "
            "! appsink name=sink emit-signals=false sync=false max-buffers=4 drop=false")
                .arg(size.width()).arg(size.height()).arg(fps).arg(QString::fromLatin1(encoder));
    }

    GError *err = nullptr;
    m_pipeline = gst_parse_launch(desc.toUtf8().constData(), &err);
    if (!m_pipeline) {
        *error = QString::fromUtf8(err ? err->message : "gst_parse_launch failed");
        g_clear_error(&err);
        return false;
    }

    m_appsrc = gst_bin_get_by_name(GST_BIN(m_pipeline), "src");
    m_encoder = gst_bin_get_by_name(GST_BIN(m_pipeline), "enc");

    if (m_droid) {
        // droidvenc queries its upstream for the HAL color format; appsrc can't
        // answer, so we do (the role droidcamsrc plays). Value is overridable.
        m_droidColorFormat = droidColorFormat();
        GstPad *sp = gst_element_get_static_pad(m_appsrc, "src");
        gst_pad_add_probe(sp, GstPadProbeType(GST_PAD_PROBE_TYPE_QUERY_UPSTREAM
                                              | GST_PAD_PROBE_TYPE_QUERY_DOWNSTREAM),
                          colorFormatQueryProbe, GINT_TO_POINTER(m_droidColorFormat), nullptr);
        gst_object_unref(sp);
        emit pipelineInfo(QStringLiteral("droid color-format answer: 0x%1")
                              .arg(uint(m_droidColorFormat), 0, 16));
    }

    // Property names differ per encoder; set what exists.
    auto setIfExists = [this](const char *prop, int value) {
        if (g_object_class_find_property(G_OBJECT_GET_CLASS(m_encoder), prop))
            g_object_set(m_encoder, prop, value, nullptr);
    };
    // Bitrate units differ: x264enc/v4l2h264enc take kbps, the others bps.
    const bool bitsPerSecond = qstrcmp(encoderName, "openh264enc") == 0
            || qstrcmp(encoderName, "avenc_h264") == 0
            || qstrcmp(encoderName, "droidvenc") == 0;
    setIfExists("bitrate", bitsPerSecond ? bitrateKbps * 1000 : bitrateKbps);
    setIfExists("target-bitrate", bitrateKbps * 1000); // droidvenc's property name
    setIfExists("key-int-max", fps * 2);
    setIfExists("gop-size", fps * 2);
    setIfExists("i-frame-interval", 2);

    GstElement *sink = gst_bin_get_by_name(GST_BIN(m_pipeline), "sink");
    GstAppSinkCallbacks cb = {};
    cb.new_sample = [](GstAppSink *s, gpointer self) -> GstFlowReturn {
        return GstFlowReturn(VideoSource::onNewSample(s, self));
    };
    gst_app_sink_set_callbacks(GST_APP_SINK(sink), &cb, this, nullptr);
    gst_object_unref(sink);

    // Watch the bus so an asynchronous failure (e.g. a HW encoder refusing the
    // raw format after PLAYING) is reported instead of silently stalling.
    GstBus *bus = gst_element_get_bus(m_pipeline);
    m_busWatchId = gst_bus_add_watch(bus, &VideoSource::onBusMessage, this);
    gst_object_unref(bus);

    if (gst_element_set_state(m_pipeline, GST_STATE_PLAYING) == GST_STATE_CHANGE_FAILURE) {
        *error = QStringLiteral("cannot start video pipeline");
        stop();
        return false;
    }
    qCInfo(lcVideo) << "encoding" << size << fps << "fps with" << encoderName << bitrateKbps << "kbps";
    emit pipelineInfo(QStringLiteral("encoder %1 @ %2 kbps").arg(QString::fromLatin1(encoderName)).arg(bitrateKbps));

    if (m_droid && !acquireDroidPool(error)) {
        stop();
        return false;
    }
    return true;
}

// Ask droidvenc for the gralloc buffer pool it proposes, and activate it, so
// pushFrame can hand it HW buffers filled with our frame. Heavy logging to the
// UI because this negotiation is the fragile part of the HW path.
bool VideoSource::acquireDroidPool(QString *error)
{
    GstPad *srcpad = gst_element_get_static_pad(m_appsrc, "src");
    GstCaps *caps = gst_caps_from_string(
        QStringLiteral("video/x-raw(memory:DroidVideoMetaData),format=YV12,width=%1,height=%2,framerate=%3/1")
            .arg(m_size.width()).arg(m_size.height()).arg(m_fps).toUtf8().constData());

    GstQuery *q = gst_query_new_allocation(caps, TRUE);
    const bool answered = gst_pad_peer_query(srcpad, q);
    guint nPools = answered ? gst_query_get_n_allocation_pools(q) : 0;
    emit pipelineInfo(QStringLiteral("droidvenc allocation query %1, %2 pool(s)")
                          .arg(answered ? "answered" : "unanswered").arg(nPools));

    guint size = 0, minBuf = 0, maxBuf = 0;
    if (nPools > 0)
        gst_query_parse_nth_allocation_pool(q, 0, &m_pool, &size, &minBuf, &maxBuf);

    bool ok = false;
    if (m_pool) {
        GstStructure *config = gst_buffer_pool_get_config(m_pool);
        gst_buffer_pool_config_set_params(config, caps, size, minBuf, maxBuf);
        if (!gst_buffer_pool_set_config(m_pool, config)) {
            emit pipelineInfo(QStringLiteral("droid pool rejected our config"));
        } else if (!gst_buffer_pool_set_active(m_pool, TRUE)) {
            emit pipelineInfo(QStringLiteral("droid pool would not activate"));
        } else {
            emit pipelineInfo(QStringLiteral("droid pool active (size %1, %2-%3 buffers)")
                                  .arg(size).arg(minBuf).arg(maxBuf));
            ok = true;
        }
    }

    gst_query_unref(q);
    gst_caps_unref(caps);
    gst_object_unref(srcpad);

    if (!ok) {
        if (m_pool) {
            gst_object_unref(m_pool);
            m_pool = nullptr;
        }
        *error = QStringLiteral("droidvenc did not provide a usable buffer pool "
                                "(the HW encoder will not accept app-fed frames)");
        return false;
    }
    return true;
}

void VideoSource::stop()
{
    // Samples the encoder thread has already posted belong to the run that
    // ends here.
    m_hwWatch->stop();
    m_hwRenew->stop();
    m_hwKeyWanted = false;
    if (!endRun(m_hwActive ? kHardwareStopMs : -1))
        emit pipelineInfo(QStringLiteral("the hardware encoder does not answer: left as it is"));
    ++m_generation;
    m_hwActive = false;
    m_threaded = false;

    if (!m_pipeline)
        return;
    if (m_busWatchId) {
        g_source_remove(m_busWatchId);
        m_busWatchId = 0;
    }
    if (m_pool) {
        gst_buffer_pool_set_active(m_pool, FALSE);
        gst_object_unref(m_pool);
        m_pool = nullptr;
    }
    m_droid = false;
    gst_element_set_state(m_pipeline, GST_STATE_NULL);
    gst_object_unref(m_appsrc);
    gst_object_unref(m_encoder);
    gst_object_unref(m_pipeline);
    m_pipeline = m_appsrc = m_encoder = nullptr;
}

void VideoSource::requestKeyFrame()
{
    if (m_threaded) {
        if (m_hwActive)
            renewHardware();
        else
            m_run->wantKey.store(true); // the encoder is the thread's: it asks before its next frame
        return;
    }
    if (!m_encoder)
        return;
    GstEvent *ev = gst_video_event_new_upstream_force_key_unit(GST_CLOCK_TIME_NONE, TRUE, 0);
    GstPad *pad = gst_element_get_static_pad(m_encoder, "src");
    gst_pad_send_event(pad, ev);
    gst_object_unref(pad);
}

void VideoSource::pushFrame(const QImage &rgba, bool bottomUp)
{
    if (!m_threaded && !m_appsrc)
        return;
    if (rgba.size() != m_size)
        return;

    if (m_threaded) {
        const bool bytesOk = rgba.format() == QImage::Format_RGBA8888 || rgba.format() == QImage::Format_RGBX8888;
        QMutexLocker locker(&m_run->lock);
        if (!m_run->pending.isNull())
            ++m_run->replaced; // the thread never got to the one before
        m_run->pending = bytesOk ? rgba : rgba.convertToFormat(QImage::Format_RGBA8888);
        m_run->pendingBottomUp = bottomUp;
        m_run->busy.store(true);
        m_run->wake.wakeOne();
        return;
    }

    // The GStreamer encoders (only when openh264 would not start) take the
    // frame here, top row first.
    QImage img = bottomUp ? rgba.mirrored(false, true) : rgba;
    if (img.format() != QImage::Format_RGBA8888 && img.format() != QImage::Format_RGBX8888)
        img = img.convertToFormat(QImage::Format_RGBA8888);

    if (m_droid) {
        fillDroidBuffer(img);
        return;
    }

    const gsize bytes = gsize(img.width()) * 4 * gsize(img.height());
    GstBuffer *buf = gst_buffer_new_allocate(nullptr, bytes, nullptr);
    GstMapInfo map;
    gst_buffer_map(buf, &map, GST_MAP_WRITE);
    for (int y = 0; y < img.height(); ++y)
        memcpy(map.data + gsize(y) * img.width() * 4, img.constScanLine(y), size_t(img.width()) * 4);
    gst_buffer_unmap(buf, &map);

    GST_BUFFER_PTS(buf) = gst_util_uint64_scale(m_frameIndex, GST_SECOND, guint64(m_fps));
    GST_BUFFER_DURATION(buf) = gst_util_uint64_scale(1, GST_SECOND, guint64(m_fps));
    ++m_frameIndex;
    gst_app_src_push_buffer(GST_APP_SRC(m_appsrc), buf);
}

// Acquire a gralloc buffer from droidvenc's pool, convert the RGBA frame into it
// as YV12 (BT.601 limited range) honouring the hardware plane strides, and push.
bool VideoSource::fillDroidBuffer(const QImage &img)
{
    if (!m_pool)
        return false;
    GstBuffer *buf = nullptr;
    if (gst_buffer_pool_acquire_buffer(m_pool, &buf, nullptr) != GST_FLOW_OK || !buf) {
        emit pipelineError(QStringLiteral("droid pool: could not acquire a buffer"));
        return false;
    }

    GstVideoInfo info;
    gst_video_info_set_format(&info, GST_VIDEO_FORMAT_YV12, img.width(), img.height());
    GstVideoFrame frame;
    // With a GstVideoMeta on the pool buffer, this maps using the HW strides.
    if (!gst_video_frame_map(&frame, &info, buf, GstMapFlags(GST_MAP_WRITE | GST_VIDEO_FRAME_MAP_FLAG_NO_REF))) {
        emit pipelineError(QStringLiteral("droid buffer: video_frame_map failed"));
        gst_buffer_unref(buf);
        return false;
    }

    const int w = img.width(), h = img.height();
    quint8 *yP = static_cast<quint8 *>(GST_VIDEO_FRAME_COMP_DATA(&frame, 0));
    quint8 *uP = static_cast<quint8 *>(GST_VIDEO_FRAME_COMP_DATA(&frame, 1));
    quint8 *vP = static_cast<quint8 *>(GST_VIDEO_FRAME_COMP_DATA(&frame, 2));
    const int yS = GST_VIDEO_FRAME_COMP_STRIDE(&frame, 0);
    const int uS = GST_VIDEO_FRAME_COMP_STRIDE(&frame, 1);
    const int vS = GST_VIDEO_FRAME_COMP_STRIDE(&frame, 2);

    for (int y = 0; y < h; ++y) {
        const quint8 *row = img.constScanLine(y);
        quint8 *yd = yP + y * yS;
        for (int x = 0; x < w; ++x) {
            const int r = row[x * 4 + 0], g = row[x * 4 + 1], b = row[x * 4 + 2];
            yd[x] = quint8(((66 * r + 129 * g + 25 * b + 128) >> 8) + 16);
        }
    }
    // 4:2:0 chroma: average each 2x2 block.
    for (int y = 0; y < h / 2; ++y) {
        quint8 *ud = uP + y * uS;
        quint8 *vd = vP + y * vS;
        const quint8 *r0 = img.constScanLine(2 * y);
        const quint8 *r1 = img.constScanLine(qMin(2 * y + 1, h - 1));
        for (int x = 0; x < w / 2; ++x) {
            const int i0 = 2 * x * 4, i1 = qMin(2 * x + 1, w - 1) * 4;
            const int r = (r0[i0] + r0[i1] + r1[i0] + r1[i1]) >> 2;
            const int g = (r0[i0 + 1] + r0[i1 + 1] + r1[i0 + 1] + r1[i1 + 1]) >> 2;
            const int b = (r0[i0 + 2] + r0[i1 + 2] + r1[i0 + 2] + r1[i1 + 2]) >> 2;
            ud[x] = quint8(((-38 * r - 74 * g + 112 * b + 128) >> 8) + 128);
            vd[x] = quint8(((112 * r - 94 * g - 18 * b + 128) >> 8) + 128);
        }
    }
    gst_video_frame_unmap(&frame);

    GST_BUFFER_PTS(buf) = gst_util_uint64_scale(m_frameIndex, GST_SECOND, guint64(m_fps));
    GST_BUFFER_DURATION(buf) = gst_util_uint64_scale(1, GST_SECOND, guint64(m_fps));
    ++m_frameIndex;
    gst_app_src_push_buffer(GST_APP_SRC(m_appsrc), buf);
    return true;
}

int VideoSource::onBusMessage(GstBus *, GstMessage *msg, void *self)
{
    auto *vs = static_cast<VideoSource *>(self);
    switch (GST_MESSAGE_TYPE(msg)) {
    case GST_MESSAGE_ERROR: {
        GError *err = nullptr;
        gchar *dbg = nullptr;
        gst_message_parse_error(msg, &err, &dbg);
        const QString where = QString::fromUtf8(GST_OBJECT_NAME(GST_MESSAGE_SRC(msg)));
        const QString what = QString::fromUtf8(err ? err->message : "unknown");
        const QString detail = QString::fromUtf8(dbg ? dbg : "");
        qCWarning(lcVideo) << "pipeline error from" << where << ":" << what << detail;
        emit vs->pipelineError(where + QLatin1String(": ") + what
                               + (detail.isEmpty() ? QString() : QLatin1String(" | ") + detail));
        g_clear_error(&err);
        g_free(dbg);
        break;
    }
    case GST_MESSAGE_WARNING: {
        GError *err = nullptr;
        gchar *dbg = nullptr;
        gst_message_parse_warning(msg, &err, &dbg);
        qCWarning(lcVideo) << "pipeline warning:" << (err ? err->message : "") << (dbg ? dbg : "");
        g_clear_error(&err);
        g_free(dbg);
        break;
    }
    default:
        break;
    }
    return TRUE; // keep the watch
}

int VideoSource::onNewSample(GstAppSink *sink, void *self)
{
    GstSample *sample = gst_app_sink_pull_sample(sink);
    if (!sample)
        return GST_FLOW_EOS;
    GstBuffer *buf = gst_sample_get_buffer(sample);
    GstMapInfo map;
    if (gst_buffer_map(buf, &map, GST_MAP_READ)) {
        const QByteArray au(reinterpret_cast<const char *>(map.data), int(map.size));
        const quint64 ptsUs = GST_BUFFER_PTS_IS_VALID(buf) ? GST_BUFFER_PTS(buf) / 1000 : 0;
        const bool key = !GST_BUFFER_FLAG_IS_SET(buf, GST_BUFFER_FLAG_DELTA_UNIT);
        gst_buffer_unmap(buf, &map);
        // Streaming thread -> main thread.
        QMetaObject::invokeMethod(static_cast<VideoSource *>(self), "handleSample", Qt::QueuedConnection,
                                  Q_ARG(QByteArray, au), Q_ARG(quint64, ptsUs), Q_ARG(bool, key));
    }
    gst_sample_unref(sample);
    return GST_FLOW_OK;
}

// Splits an Annex-B access unit into NAL units: returns [start, end) pairs
// including the start code.
static QVector<QPair<int, int>> splitNals(const QByteArray &au)
{
    QVector<QPair<int, int>> nals;
    const auto *d = reinterpret_cast<const uchar *>(au.constData());
    const int n = au.size();
    int start = -1;
    for (int i = 0; i + 3 <= n; ++i) {
        const bool sc3 = d[i] == 0 && d[i + 1] == 0 && d[i + 2] == 1;
        if (!sc3)
            continue;
        const int scStart = (i > 0 && d[i - 1] == 0) ? i - 1 : i;
        if (start >= 0)
            nals.append(qMakePair(start, scStart));
        start = scStart;
        i += 2;
    }
    if (start >= 0)
        nals.append(qMakePair(start, n));
    return nals;
}

static int nalType(const QByteArray &au, const QPair<int, int> &nal)
{
    int i = nal.first;
    while (i < nal.second && au.at(i) == 0)
        ++i;
    return (i + 1 < nal.second) ? (uchar(au.at(i + 1)) & 0x1f) : -1; // skip the 0x01
}

void VideoSource::handleSample(const QByteArray &au, quint64 ptsUs, bool keyFrame)
{
    if (!m_configSent) {
        if (!keyFrame)
            return; // wait for the first IDR
        QByteArray config, rest;
        for (const auto &nal : splitNals(au)) {
            const int t = nalType(au, nal);
            (t == 7 || t == 8 ? config : rest).append(au.mid(nal.first, nal.second - nal.first));
        }
        if (config.isEmpty()) {
            qCWarning(lcVideo) << "first key frame carries no SPS/PPS";
            return;
        }
        m_configSent = true;
        emit codecConfig(config);
        emit frameEncoded(rest, ptsUs, true);
        return;
    }
    emit frameEncoded(au, ptsUs, keyFrame);
}
