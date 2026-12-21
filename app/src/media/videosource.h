#pragma once

#include <QByteArray>
#include <QElapsedTimer>
#include <QImage>
#include <QObject>
#include <QSize>

#include <memory>

class HwEncoder;
class QThread;
class QTimer;

typedef struct _GstElement GstElement;
typedef struct _GstAppSink GstAppSink;
typedef struct _GstBus GstBus;
typedef struct _GstMessage GstMessage;
typedef struct _GstBufferPool GstBufferPool;

// Encodes RGBA frames from CarScreen into H.264 Annex-B access units.
// The first access unit is split: SPS/PPS go out as the AAP "codec config"
// media message, everything else as timestamped media data.
//
// The colour conversion and the encoding run on a thread of their own, one
// frame at a time: pushFrame() only hands the frame over. One frame can wait
// there while the one before is encoded. busy() says that place is taken and
// frameDone() that it is free again, so the car screen draws the next frame
// no sooner than it can be handed over.
class VideoSource : public QObject
{
    Q_OBJECT
public:
    explicit VideoSource(QObject *parent = nullptr);
    ~VideoSource() override;

    // Try the phone's hardware encoder first (HwEncoder). If it will not
    // start, gives no picture, or gives one cars need not be able to show,
    // the bundled software encoder takes over and hardwareFailed() says why.
    void setHardware(bool on) { m_wantHw = on; }
    bool hardwareActive() const { return m_hwActive; }
    // The hardware encoder runs but has not shown yet that it works: keep
    // the frames coming, it is judged by what comes out.
    bool hardwarePending() const { return m_hwActive && !m_hwProven; }

    bool start(const QSize &size, int fps, int bitrateKbps, QString *error);
    void stop();
    bool isRunning() const { return m_pipeline != nullptr || m_threaded; }
    bool busy() const;

    // The next frame out is to be a key frame. The hardware encoder is
    // started anew for it (hardwarePending() again until its picture comes).
    void requestKeyFrame();

public slots:
    // RGBA or RGBX bytes; bottomUp = the first row in memory is the bottom
    // one (a frame as glReadPixels gives it).
    void pushFrame(const QImage &rgba, bool bottomUp = false);

signals:
    void codecConfig(const QByteArray &spsPps);
    void frameEncoded(const QByteArray &accessUnit, quint64 timestampUs, bool keyFrame);
    void frameDone(); // the frame pushed last has been taken: the next can come
    void hardwareStarting();                  // about to be set up: nothing has touched the codec yet
    void hardwareWorks();                     // its first picture is out, and one a car can show
    void hardwareFailed(const QString &why);  // the software encoder has taken over
    void pipelineError(const QString &message);
    void pipelineInfo(const QString &message);

private slots:
    void handleSample(const QByteArray &au, quint64 ptsUs, bool keyFrame);
    // From the encoder's thread: a sample of run `generation` (one that
    // arrives after stop() belongs to an encoder that is gone).
    void deliverSample(const QByteArray &au, quint64 ptsUs, bool keyFrame, int generation);
    void hardwareError(const QString &what, int generation);

private:
    static int onNewSample(GstAppSink *sink, void *self);
    static int onBusMessage(GstBus *bus, GstMessage *msg, void *self);

    bool fillDroidBuffer(const QImage &rgba); // returns false if no HW buffer available
    bool acquireDroidPool(QString *error);

    // The encoders that run on a thread of their own (see Run in the .cpp):
    // the bundled openh264 software encoder (Constrained Baseline; the
    // default: self-contained, needs no H.264 encoder on the device) and the
    // phone's hardware encoder (HwEncoder).
    struct Run;
    void *createOpenH264(int bitrateKbps, QString *error); // an ISVCEncoder
    void startRun(bool hardware, void *svc);
    bool endRun(int waitMs);
    void fallBackToSoftware(const QString &why);
    void renewHardware();
    std::shared_ptr<Run> m_run;
    QThread *m_thread = nullptr;
    bool m_threaded = false;             // m_run is what encodes
    bool m_wantHw = false;
    bool m_hwActive = false;             // ... with the hardware encoder
    bool m_hwProven = false;             // its first picture came, Baseline
    QTimer *m_hwWatch = nullptr;         // no picture by the time it fires: give it up
    QTimer *m_hwRenew = nullptr;         // a key frame asked for too soon after the last new start
    QElapsedTimer m_sinceRenew;          // since that start
    bool m_hwKeyWanted = false;          // asked for, and none has come since
    int m_bitrateKbps = 0;
    int m_generation = 0;                // counts runs: see deliverSample()

    GstElement *m_pipeline = nullptr;
    GstElement *m_appsrc = nullptr;
    GstElement *m_encoder = nullptr;
    GstBufferPool *m_pool = nullptr; // droidvenc's gralloc pool, HW path only
    bool m_droid = false;            // feeding droidvenc HW encoder
    int m_droidColorFormat = 0;      // answer to droidvenc's color-format query
    unsigned int m_busWatchId = 0;
    QSize m_size;
    int m_fps = 30;
    quint64 m_frameIndex = 0;
    bool m_configSent = false;
};
