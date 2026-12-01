#pragma once

#include <carfish/streams.h>

#include <QUrl>

class CarScreen;
class VideoSource;

// The projected video for a carfish::Session: the car UI rendered offscreen by
// CarScreen (shared, owned by the Controller) and encoded to H.264 by a
// VideoSource of our own. One per session; the session owns it.
class CarVideoStream : public carfish::VideoStream
{
    Q_OBJECT
public:
    CarVideoStream(CarScreen *screen, const QUrl &carQml, QObject *parent = nullptr);

    bool start(const carfish::VideoFormat &format, QString *error) override;
    void stop() override;
    void requestKeyFrame() override;
    void updateLayout(const carfish::VideoFormat &format) override;

private:
    CarScreen *m_screen;
    QUrl m_carQml;
    VideoSource *m_encoder;
};
