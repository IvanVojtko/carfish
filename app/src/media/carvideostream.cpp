#include "carvideostream.h"

#include "carscreen.h"
#include "videosource.h"

CarVideoStream::CarVideoStream(CarScreen *screen, const QUrl &carQml, QObject *parent)
    : carfish::VideoStream(parent)
    , m_screen(screen)
    , m_carQml(carQml)
    , m_encoder(new VideoSource(this))
{
    connect(m_screen, &CarScreen::frameReady, m_encoder, &VideoSource::pushFrame);
    connect(m_encoder, &VideoSource::codecConfig, this, &CarVideoStream::codecConfig);
    connect(m_encoder, &VideoSource::frameEncoded, this, &CarVideoStream::frame);
    connect(m_encoder, &VideoSource::pipelineError, this, [this](const QString &e) {
        emit log(tr("video pipeline error: %1").arg(e));
    });
    connect(m_encoder, &VideoSource::pipelineInfo, this, [this](const QString &i) {
        emit log(tr("video: %1").arg(i));
    });
}

bool CarVideoStream::start(const carfish::VideoFormat &format, QString *error)
{
    return m_screen->start(m_carQml, format.size, format.fps, error, format.contentRect)
        && m_encoder->start(format.size, format.fps, format.bitrateKbps, error);
}

void CarVideoStream::stop()
{
    m_encoder->stop();
    m_screen->stop();
}

void CarVideoStream::requestKeyFrame()
{
    m_encoder->requestKeyFrame();
}
