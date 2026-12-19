#pragma once

#include <QByteArray>
#include <QObject>
#include <QString>

typedef struct _GstElement GstElement;
typedef struct _GstAppSink GstAppSink;

// Encodes interleaved S16LE PCM to AAC-LC for a head unit that asks for AAC
// media audio instead of PCM. GStreamer's avenc_aac (FFmpeg's native encoder,
// package gstreamer1.0-libav) does the work; frame() hands out one raw AAC
// access unit (1024 frames, no ADTS header) at a time, which is what
// carfish::AudioCodec::Aac expects.
class AacEncoder : public QObject
{
    Q_OBJECT
public:
    explicit AacEncoder(QObject *parent = nullptr);
    ~AacEncoder() override;

    // The encoder element is installed (gst_init() must have run).
    static bool available();

    bool start(int sampleRate, int channels, QString *error);
    void stop();
    bool isRunning() const { return m_pipeline != nullptr; }
    // Encode PCM; frames come back through frame(), a little later.
    void push(const QByteArray &pcm);

signals:
    void frame(const QByteArray &accessUnit, quint64 timestampUs);
    void log(const QString &line);

private slots:
    void handleFrame(const QByteArray &data, quint64 timestampUs);

private:
    static int onNewSample(GstAppSink *sink, void *self);

    GstElement *m_pipeline = nullptr;
    GstElement *m_src = nullptr;
    int m_sampleRate = 0;
    int m_channels = 0;
    quint64 m_samples = 0; // frames pushed so far, for the timestamps
    bool m_pushFailed = false;
};
