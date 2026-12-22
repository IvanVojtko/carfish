#include "carvideostream.h"

#include "carscreen.h"
#include "videosource.h"

CarVideoStream::CarVideoStream(CarScreen *screen, const QUrl &carQml, QObject *parent)
    : carfish::VideoStream(parent)
    , m_screen(screen)
    , m_carQml(carQml)
    , m_encoder(new VideoSource(this))
{
    // The frame as the GPU gives it (bottom row first): the encoder turns it
    // over while it converts the colours.
    connect(m_screen.data(), &CarScreen::rawFrameReady, m_encoder, [this](const QImage &frame) {
        m_encoder->pushFrame(frame, true);
    });
    connect(m_encoder, &VideoSource::frameDone, m_screen.data(), &CarScreen::consumerReady);
    connect(m_encoder, &VideoSource::hardwareStarting, this, &CarVideoStream::hardwareEncoderStarting);
    connect(m_encoder, &VideoSource::hardwareWorks, this, &CarVideoStream::hardwareEncoderWorks);
    connect(m_encoder, &VideoSource::hardwareFailed, this, [this](const QString &why) {
        emit hardwareEncoderFailed(why);
        if (m_screen)
            m_screen->requestFrame(); // the software encoder starts with a picture of its own
    });
    // A hardware encoder is judged by what comes out of it, and a still
    // scene would give it one frame a second to show that. Every frame the
    // screen can draw: the car shows nothing until that picture is out.
    m_proving.setInterval(15);
    connect(&m_proving, &QTimer::timeout, this, [this] {
        if (!m_encoder->hardwarePending())
            m_proving.stop();
        else if (m_screen)
            m_screen->requestFrame();
    });
    connect(m_encoder, &VideoSource::codecConfig, this, &CarVideoStream::codecConfig);
    connect(m_encoder, &VideoSource::frameEncoded, this, &CarVideoStream::frame);
    connect(m_encoder, &VideoSource::pipelineError, this, [this](const QString &e) {
        emit log(tr("video pipeline error: %1").arg(e));
    });
    connect(m_encoder, &VideoSource::pipelineInfo, this, [this](const QString &i) {
        emit log(tr("video: %1").arg(i));
    });
}

void CarVideoStream::setHardwareEncoder(bool on)
{
    m_encoder->setHardware(on);
}

CarVideoStream::~CarVideoStream()
{
    if (m_gating && m_screen)
        m_screen->setConsumerBusy(nullptr);
}

bool CarVideoStream::start(const carfish::VideoFormat &format, QString *error)
{
    if (!m_screen) {
        *error = QStringLiteral("no car screen");
        return false;
    }
    if (!m_screen->start(m_carQml, format.size, format.fps, error, format.contentRect,
                         format.contentInsets, format.density)
            || !m_encoder->start(format.size, format.fps, format.bitrateKbps, error))
        return false;
    // No frame is drawn while the encoder is still at the last one, nor
    // while the car has no room for one: a frame made then would only wait
    // (or be dropped, and the car would wait for a key frame). A hardware
    // encoder still to show its first picture (a key frame) gets frames all
    // the same: it gives nothing without them.
    m_carBusy = false;
    m_screen->setConsumerBusy([this] {
        return m_encoder->busy() || (m_carBusy && !m_encoder->hardwarePending());
    });
    m_gating = true;
    if (m_encoder->hardwarePending())
        m_proving.start();
    return true;
}

void CarVideoStream::stop()
{
    if (m_gating && m_screen)
        m_screen->setConsumerBusy(nullptr);
    m_gating = false;
    m_proving.stop();
    const bool hardware = m_encoder->hardwareActive();
    m_encoder->stop();
    if (hardware)
        emit hardwareEncoderStopped();
    if (!m_screen)
        return;
    // The session stops its video not only when it ends but every time the
    // car shows its own screen (native video focus), and starts it again when
    // the car comes back to us. The car UI has to outlive that, or a running
    // route is gone after a look at the car's settings: it is only suspended
    // here, and the Controller ends it when the session is over.
    m_screen->suspend();
}

void CarVideoStream::requestKeyFrame()
{
    m_encoder->requestKeyFrame();
    if (m_screen)
        m_screen->requestFrame(); // a still scene draws no frame by itself
    // The hardware encoder starts anew for a key frame, and needs frames
    // until that one is out.
    if (m_encoder->hardwarePending() && !m_proving.isActive())
        m_proving.start();
}

void CarVideoStream::setHeadUnitBusy(bool busy)
{
    m_carBusy = busy;
    // The frame held back meanwhile is drawn now, with what has changed.
    if (!busy && m_gating && m_screen)
        m_screen->consumerReady();
}

void CarVideoStream::updateLayout(const carfish::VideoFormat &format)
{
    if (!m_screen)
        return;
    m_screen->setLayout(format.contentRect, format.contentInsets);
    emit log(tr("car UI layout updated: visible %1x%2+%3+%4, insets l%5 t%6 r%7 b%8")
                 .arg(format.contentRect.width()).arg(format.contentRect.height())
                 .arg(format.contentRect.x()).arg(format.contentRect.y())
                 .arg(format.contentInsets.left()).arg(format.contentInsets.top())
                 .arg(format.contentInsets.right()).arg(format.contentInsets.bottom()));
}
