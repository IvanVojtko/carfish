#pragma once

#include <QByteArray>
#include <QElapsedTimer>
#include <QHash>
#include <QStringList>
#include <functional>
#include <QObject>
#include <QString>
#include <QTimer>

#include "aacencoder.h"
#include "mainvolume.h"
#include "pcmedge.h"
#include "pulserouter.h"

#include <carfish/pcmgain.h>
#include <carfish/streams.h>

typedef struct _GstElement GstElement;
typedef struct _GstAppSink GstAppSink;
class QProcess;

// Captures PCM from a PulseAudio monitor source and hands out fixed size
// chunks for one AAP audio channel (media: 48 kHz stereo, guidance/system:
// 16 kHz mono, all S16LE). The media audio stream of a carfish::Session.
class AudioSource : public carfish::AudioStream
{
    Q_OBJECT
public:
    explicit AudioSource(QObject *parent = nullptr);
    ~AudioSource() override;

    // carfish::AudioStream: captures the device set with setDevice()
    // (default "@DEFAULT_MONITOR@", the loopback mode described below).
    void setDevice(const QString &device) { m_requestedDevice = device; }
    bool start(int sampleRate, int channels, QString *error) override
    {
        return start(m_requestedDevice, sampleRate, channels, error);
    }
    QString describe() const override
    {
        return m_codec == carfish::AudioCodec::Aac ? m_device + QStringLiteral(", encoded to AAC") : m_device;
    }
    // AAC for a car that asks for it, when avenc_aac is installed.
    bool setCodec(carfish::AudioCodec codec) override;
    // The session lowers the music while the navigation voice speaks. Only
    // asked of us for AAC: PCM it scales itself.
    void setGain(double gain) override { m_gain.setTarget(gain); }

    // device: PulseAudio source name, e.g. "sink.primary.monitor". The token
    // "@DEFAULT_MONITOR@" (or an empty string) selects "loopback" mode
    // (reverse-engineered from mrcyjanek/cargadgetd): a dedicated capture sink
    // is created, every media ("player") stream is redirected into it, and we
    // capture its monitor. This is deterministic (the capture never drifts onto
    // the mic the way chasing the active sink did), keeps the phone speaker
    // silent, and — crucially — catches music the user starts AFTER the car
    // session is already up, because new streams are re-adopted on every tick.
    bool start(const QString &device, int sampleRate, int channels, QString *error);
    void stop() override;
    // The car was asked for audio focus: capture from now on, with the players
    // already on the capture sink, but send nothing until start(). Music that
    // plays (often started by the car's own Bluetooth) is silent on the phone
    // from here instead of playing there until the car answers. Undone, and the
    // streams given back, after kPrepareMs or by stop().
    void prepare(int sampleRate, int channels) override;
    // A phone call is up (ringing, dialling, active or held). The call's voice
    // goes over Bluetooth HFP, so like Android we play no media meanwhile:
    // capture stops, playing players are paused and the phone's own volume and
    // routing are left alone (holding the media step, re-pinning a record
    // stream and resuming Spotify mid-call cut the call's audio in the car and
    // left the capture dead after it). After the call, capture starts again if
    // the car still wants media, and the paused players resume.
    void setCallActive(bool active);
    // The same for the whole app, session or not: media streams released
    // during a call go back to the phone's own output only after it.
    static void setPhoneInCall(bool inCall);
    // Before the app exits, once the session has ended: gives back, now, the
    // streams whose hand-back still waits (for the players to stop, or for a
    // call to end). No timer fires any more by then.
    static void finishPending();
    bool isRunning() const { return m_pipeline != nullptr; }
    // The source actually captured (after resolving "@DEFAULT_MONITOR@").
    QString resolvedDevice() const { return m_device; }

signals:
    // Emitted when the followed capture moves to a different sink monitor.
    // (PCM and log lines go out through carfish::AudioStream's pcm() / log().)
    void captureChanged(const QString &device);

private slots:
    void handleChunk(const QByteArray &data, quint64 timestampUs);
    // While following the default monitor, re-check which sink is actually
    // playing and switch the capture to it (e.g. Spotify starts on deep_buffer
    // after the session is already up).
    void followActiveSink();
    void onPulseEvents();    // `pactl subscribe` output: react to stream changes at once

private:
    static int onNewSample(GstAppSink *sink, void *self);
    void setOnMonitor(bool on);        // our record stream is (not) on the capture sink's monitor
    void takeOver();                   // that is so: now the players, then the volume
    void beginForwarding();            // the car wants it: volume up, paused players on, audio out
    bool startCapture(QString *error); // start() minus the bookkeeping, for resume
    void stopCapture();
    void resumeCapture();              // m_resume: capture again after a call / a failed start
    bool buildPipeline(const QString &src, QString *error);
    void moveCaptureToMonitor();   // force our capture off the mic onto m_device
    void startPulseEvents();
    void stopPulseEvents();
    void teardownPipeline();
    // m_stallWatch: restart the pipeline when it reports an error or delivers
    // nothing (a killed PulseAudio stream fails silently otherwise).
    void checkPipeline();

    // Loopback mode (reverse-engineered from cargadgetd):
    bool ensureCaptureSink(QString *monitor, QString *error); // create/find the capture sink
    void adoptPlayers();   // redirect media streams into the capture sink (blocking; start only)
    void adoptFrom(const QStringList &sinkInputs, bool async);
    void pinFrom(const QStringList &sourceOutputs);
    static QHash<int, QString> parseSinkNames(const QStringList &shortSinks);
    void pactlAsync(const QStringList &args, std::function<void(bool, const QStringList &)> done);
    void releasePlayers(); // move them back to real hardware + unload the sink
    // Pause the MPRIS players that are playing (Android's "audio becoming
    // noisy" when the car goes away); returns the D-Bus names paused.
    QStringList pausePlayingPlayers();
    void pauseForLater(); // the same, remembered in m_pausedPlayers and logged

    GstElement *m_pipeline = nullptr;
    QString m_requestedDevice = QStringLiteral("@DEFAULT_MONITOR@");
    QString m_device;        // source currently being captured
    bool m_loopback = false; // manage a dedicated capture sink + stream routing
    QString m_captureSink;   // our dedicated capture sink name (loopback mode)
    QString m_captureModule; // module-null-sink id to unload on stop (if we made it)
    int m_sampleRate = 0;
    int m_channels = 0;
    QTimer m_watch;          // re-adopts new media streams + re-pins the capture
    // Mic-leak guard: audio goes to the car only while our record stream is
    // confirmed on the capture monitor AND a media stream is actually playing
    // into the capture sink; otherwise we send silence. droid parks record
    // streams on the microphone, so an unverified capture may be the mic.
    bool m_onMonitor = false;
    int m_captureIdx = -1;     // our PulseAudio source-output index
    int m_playingInputs = 0;   // uncorked streams on the capture sink
    bool m_gated = true;       // last state, for logging transitions
    QProcess *m_events = nullptr;       // long-running `pactl subscribe`
    QByteArray m_eventBuf;
    QTimer m_recheck;          // debounced re-check after PulseAudio events
    QHash<int, QString> m_sinkNames; // sink index -> name (refreshed each check)
    int m_monitorIdx = -1;     // source index of m_device
    int m_gen = 0;             // bumps on stop(); stale async pactl results are ignored
    bool m_checkBusy = false;  // an async re-check chain is running
    bool m_checkAgain = false; // another was requested meanwhile
    carfish::AudioCodec m_codec = carfish::AudioCodec::Pcm;
    carfish::PcmGain m_gain;   // applied before the AAC encoder, see setGain()
    AacEncoder m_aac;          // PCM -> AAC when m_codec is Aac (runs with the capture)
    bool m_aacFailed = false;  // the encoder did not start for this capture (logged once)
    MainVolume m_volume;       // phone media volume held at the top while capturing
    QStringList m_pausedPlayers; // paused by us when the car took audio focus
    QString m_startDevice;     // as passed to start(), for resumeCapture()
    PulseRouter m_router;      // moves streams the moment PulseAudio reports them
    PcmEdge m_edge;            // no clicks where audio starts and stops
    bool m_prepared = false;   // prepare() without a start() yet
    QTimer m_prepareTimeout;
    bool m_tookOver = false;   // the players are on the capture sink
    QTimer m_takeOverLate;     // takeOver() even if our stream is not seen on the monitor
    QElapsedTimer m_settle;    // since beginForwarding(); invalid: nothing goes to the car
    int m_skipChunks = 0;      // still holding audio from before the move to the monitor
    bool m_wanted = false;     // the car has given us media audio focus (start() .. stop())
    bool m_callHold = false;   // a phone call is up: no capture
    QElapsedTimer m_released;  // since capture last stopped (invalid: never)
    QTimer m_resume;           // capture again a moment after the call / after a failure
    int m_resumeTries = 0;
    QElapsedTimer m_callEnded;  // since the last call ended (invalid: none yet)
    QTimer m_stallWatch;        // checkPipeline() while a pipeline runs
    QElapsedTimer m_lastChunk;  // since the last PCM chunk (or the pipeline start)
    int m_stallRestarts = 0;    // consecutive restarts without data in between
    int m_chunksSinceStart = 0; // chunks from the current pipeline (while m_stallRestarts)
};
