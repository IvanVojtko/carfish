#pragma once

#include <QByteArray>
#include <QElapsedTimer>
#include <QObject>
#include <QSize>
#include <QString>
#include <QTimer>

class VideoSource;

// Tries the phone's hardware H.264 encoder without a car: moving test
// pictures go through the same VideoSource a session uses, for a second or
// two, and finished() says whether usable video came out. Run when the
// setting is switched on, so a phone whose encoder is no use (or worse)
// shows it there and then, not at the car.
class HwEncoderTest : public QObject
{
    Q_OBJECT
public:
    explicit HwEncoderTest(QObject *parent = nullptr);
    ~HwEncoderTest() override;

    // savePath: where to keep the H.264 that came out ("" = nowhere).
    void start(const QSize &size, const QString &savePath = QString());

signals:
    // detail: for the log and the settings page ("42 frames, 310 kB, first
    // after 180 ms", or why not).
    void finished(bool works, const QString &detail);

private:
    void feed();
    void finish(bool works, const QString &detail);

    VideoSource *m_encoder;
    QTimer m_feed;
    QElapsedTimer m_clock;
    QSize m_size;
    QString m_savePath;
    QByteArray m_stream;
    int m_fed = 0;
    int m_frames = 0;
    qint64 m_firstMs = -1;
    bool m_done = true;
};
