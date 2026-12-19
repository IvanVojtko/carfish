#pragma once

#include <carfish/streams.h>

#include <QImage>
#include <QPointer>
#include <QUrl>

class CarScreen;

// The projected screen for a carfish::MirrorLinkSession: the same car UI as
// Android Auto (CarScreen, shared, owned by the Controller), sent as plain
// images. MirrorLink carries raw pixels, so there is no encoder; each frame
// is compared with the previous one and only the rectangle that changed goes
// out. One per session; the session owns it.
class CarScreenStream : public carfish::ScreenStream
{
    Q_OBJECT
public:
    CarScreenStream(CarScreen *screen, const QUrl &carQml, QObject *parent = nullptr);
    ~CarScreenStream() override;

    bool start(const carfish::ScreenFormat &format, QString *error) override;
    void stop() override;

private:
    void onFrame(const QImage &rgba);
    void stopScreen();

    QPointer<CarScreen> m_screen;
    QUrl m_carQml;
    QImage::Format m_format = QImage::Format_RGB32;
    QImage m_last;          // the last frame sent, in m_format
    bool m_running = false;
    bool m_stopPending = false; // stop() asked; the car UI goes on the next turn of the event loop
};
