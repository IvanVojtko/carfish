#include "hwencodertest.h"

#include "videosource.h"

#include <QFile>
#include <QImage>

// 2 s of pictures at 30 a second; the encoder's own watchdog gives up on one
// that shows nothing well before the last of them.
static constexpr int kFrames = 60;
static constexpr int kFps = 30;
// How long the last frames get to come out (ms).
static constexpr int kDrainMs = 500;

HwEncoderTest::HwEncoderTest(QObject *parent)
    : QObject(parent)
    , m_encoder(new VideoSource(this))
{
    m_encoder->setHardware(true);
    m_feed.setInterval(1000 / kFps);
    connect(&m_feed, &QTimer::timeout, this, &HwEncoderTest::feed);
    connect(m_encoder, &VideoSource::codecConfig, this, [this](const QByteArray &config) {
        m_stream.append(config);
    });
    connect(m_encoder, &VideoSource::frameEncoded, this, [this](const QByteArray &au, quint64, bool) {
        if (m_firstMs < 0)
            m_firstMs = m_clock.elapsed();
        ++m_frames;
        m_stream.append(au);
    });
    connect(m_encoder, &VideoSource::hardwareFailed, this, [this](const QString &why) {
        finish(false, why);
    });
}

HwEncoderTest::~HwEncoderTest()
{
    m_done = true;
    m_encoder->stop();
}

void HwEncoderTest::start(const QSize &size, const QString &savePath)
{
    m_size = size;
    m_savePath = savePath;
    m_stream.clear();
    m_fed = m_frames = 0;
    m_firstMs = -1;
    m_done = false;
    m_clock.start();
    QString error;
    // hardwareFailed() may come from inside start(): then this is over already.
    if (!m_encoder->start(size, kFps, qMax(2000, int(qint64(size.width()) * size.height() * 275 / 100000) + 1500), &error)) {
        finish(false, error);
        return;
    }
    if (!m_done)
        m_feed.start();
}

// A picture that moves, so every frame gives the encoder something to do:
// colour bands sliding across.
void HwEncoderTest::feed()
{
    if (m_done)
        return;
    if (m_fed >= kFrames) {
        m_feed.stop();
        QTimer::singleShot(kDrainMs, this, [this] {
            if (m_done)
                return;
            if (m_frames > 0)
                finish(true, QStringLiteral("%1 of %2 frames out, %3 kB, the first after %4 ms")
                                 .arg(m_frames).arg(kFrames).arg(m_stream.size() / 1000).arg(m_firstMs));
            else
                finish(false, QStringLiteral("it gave no picture"));
        });
        return;
    }
    QImage frame(m_size, QImage::Format_RGBX8888);
    const int w = m_size.width(), h = m_size.height();
    const int shift = m_fed * 8;
    for (int y = 0; y < h; ++y) {
        uchar *row = frame.scanLine(y);
        for (int x = 0; x < w; ++x) {
            const int v = (x + shift) & 0xff;
            row[x * 4 + 0] = uchar(v);
            row[x * 4 + 1] = uchar((y * 255) / h);
            row[x * 4 + 2] = uchar(255 - v);
            row[x * 4 + 3] = 0xff;
        }
    }
    ++m_fed;
    m_encoder->pushFrame(frame, false);
}

void HwEncoderTest::finish(bool works, const QString &detail)
{
    if (m_done)
        return;
    m_done = true;
    m_feed.stop();
    // Only a stream the hardware encoder made is worth keeping.
    if (works && !m_savePath.isEmpty()) {
        QFile f(m_savePath);
        if (f.open(QIODevice::WriteOnly | QIODevice::Truncate))
            f.write(m_stream);
    }
    m_encoder->stop();
    emit finished(works, detail);
}
