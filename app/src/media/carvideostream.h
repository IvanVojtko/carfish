#pragma once

#include <carfish/streams.h>

#include <QPointer>
#include <QTimer>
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
    ~CarVideoStream() override;

    // Encode with the phone's hardware encoder where it works (VideoSource).
    void setHardwareEncoder(bool on);

    bool start(const carfish::VideoFormat &format, QString *error) override;
    void stop() override;
    void requestKeyFrame() override;
    void updateLayout(const carfish::VideoFormat &format) override;
    void setHeadUnitBusy(bool busy) override;

signals:
    // The hardware encoder is about to be started (with every start of the
    // video), has shown a picture, was given up for the software encoder,
    // or was stopped with the video and let go without trouble.
    void hardwareEncoderStarting();
    void hardwareEncoderStopped();
    void hardwareEncoderWorks();
    void hardwareEncoderFailed(const QString &why);

private:
    QPointer<CarScreen> m_screen; // the Controller's; it can go first when the app closes
    QUrl m_carQml;
    VideoSource *m_encoder;
    bool m_gating = false; // the car screen asks m_encoder whether it is busy
    bool m_carBusy = false; // the car holds all the frames it takes: draw none
    QTimer m_proving;      // frames for a hardware encoder that has yet to show one
};
