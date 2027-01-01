#include "audiosource.h"

#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDBusVariant>
#include <QHash>
#include <QList>
#include <QLoggingCategory>
#include <QMetaObject>
#include <QProcess>
#include <QThread>
#include <QVariant>

#include <gst/app/gstappsink.h>
#include <gst/gst.h>

Q_LOGGING_CATEGORY(lcAudio, "aap.audio")

// Unique PulseAudio client name for our capture, used to find and re-route the
// stream afterwards (droid parks every record stream on the microphone).
static const char kClientName[] = "sfauto-media";

// Bumped by every start(): a delayed hand-back of streams to the speaker (see
// releasePlayers) must not undo a capture that started again meanwhile.
static int s_startGen = 0;

// Streams left on the capture sink while a phone call is up; moved back to the
// phone's own output after it. App-wide, as the session can end mid-call.
static bool s_inCall = false;
static std::function<void()> s_afterCall;
static int s_afterCallGen = 0;

static void runAfterCall()
{
    const std::function<void()> f = s_afterCall;
    s_afterCall = nullptr;
    if (f)
        f();
}

// Streams left on the capture sink while their players stop (see
// releasePlayers()). Kept here and not only in its timer: the app can close in
// that time, and no timer fires once the event loop has ended, which left the
// streams on the silent sink and the phone mute (see finishPending()).
static const int kHandBackMs = 800;
static std::function<void()> s_handBack;
static QElapsedTimer s_handBackSince;
static int s_handBackGen = 0;

static void runHandBack()
{
    const std::function<void()> f = s_handBack;
    s_handBack = nullptr;
    if (f)
        f();
}

// Config uses the token "@DEFAULT_MONITOR@" to mean "the monitor source of the
// default sink" — i.e. whatever the phone is *playing* (Spotify etc.), so it can
// be streamed to the car as media audio. It must NOT be left unresolved: an empty
// or bogus pulsesrc device falls back to the default *source*, which is the
// microphone, and the car then hears the phone's mic instead of the music.
// On Sailfish the playback monitor is "sink.primary_output.monitor"; we ask
// PulseAudio for the real default sink at runtime and append ".monitor", falling
// back to that known name if pactl is unavailable.
//
// pactl translates its output (German: "Ziel-Eingabe #18", "Ziel:",
// "Unterbrochen:" for "Sink Input #18", "Sink:", "Corked:"), while the parsers
// here key on the English words, so on a non-English phone no stream was ever
// found. Every pactl run whose output we parse (the lists here and in
// pactlAsync, and `pactl subscribe`) therefore runs with LC_ALL=C.
//
// Never QProcess::execute(): it waits for ever, on the thread that also feeds
// the car, for a PulseAudio that does not answer. Empty = no answer (a list,
// even one of nothing, has at least one line).
static QStringList pactl(const QStringList &args)
{
    QProcess p;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("LC_ALL"), QStringLiteral("C"));
    p.setProcessEnvironment(env);
    p.start(QStringLiteral("pactl"), args);
    if (!p.waitForFinished(1500) || p.exitStatus() != QProcess::NormalExit)
        return {};
    return QString::fromUtf8(p.readAllStandardOutput()).split(QLatin1Char('\n'));
}

// Index of a source by name in `pactl list short sources` (-1 if not found).
// Used to tell whether our capture is already on the wanted monitor, so a
// routine re-assert does not needlessly re-route the stream.
static int sourceIndexByName(const QStringList &shortSources, const QString &name)
{
    if (name.isEmpty())
        return -1;
    for (const QString &l : shortSources) {
        const QStringList c = l.split(QLatin1Char('\t'));
        if (c.size() >= 2 && c.at(1).trimmed() == name)
            return c.at(0).trimmed().toInt();
    }
    return -1;
}

// Our dedicated capture sink. Media ("player") streams are redirected into it
// and we record its monitor; the phone speaker stays silent and the capture is
// deterministic (it never drifts onto the mic the way chasing the live sink
// did). A distinctive name lets a stale one (left by a crash) be found/reused.
static const char kCaptureSink[] = "carfish_capture";

// A real hardware sink to move streams back onto when we stop, so the phone
// plays through its speaker again. Prefer the Android media sink, then the
// primary output, then anything that is not a null/monitor sink.
static QString hardwarePlaybackSink()
{
    QStringList names;
    for (const QString &l : pactl({QStringLiteral("list"), QStringLiteral("short"), QStringLiteral("sinks")})) {
        const QStringList c = l.split(QLatin1Char('\t'));
        if (c.size() >= 2)
            names << c.at(1).trimmed();
    }
    for (const QString &pref : {QStringLiteral("sink.deep_buffer"), QStringLiteral("sink.primary_output")})
        if (names.contains(pref))
            return pref;
    for (const QString &n : names)
        if (!n.isEmpty() && !n.contains(QLatin1String("null")) && !n.contains(QLatin1String(kCaptureSink))
            && !n.endsWith(QLatin1String(".monitor")))
            return n;
    return QStringLiteral("sink.primary_output");
}

// How long after a call ends media capture waits (see start()).
static const int kAfterCallMs = 4000;

void AudioSource::setPhoneInCall(bool inCall)
{
    if (inCall == s_inCall)
        return;
    s_inCall = inCall;
    const int gen = ++s_afterCallGen;
    if (inCall)
        return;
    // Later than the capture's own restart, which takes the streams over and
    // makes this a no-op; it matters when the car no longer wants media.
    QTimer::singleShot(kAfterCallMs + 3000, QCoreApplication::instance(), [gen] {
        if (gen == s_afterCallGen)
            runAfterCall();
    });
}

// How long prepare() waits for start(). Cars answer within about 2 s.
static const int kPrepareMs = 3000;
// From raising the volume to the first audio for the car: the step must not be
// heard in it, and our stream has to have settled on the monitor.
static const int kSettleMs = 150;

AudioSource::AudioSource(QObject *parent)
    : carfish::AudioStream(parent)
{
    connect(this, &AudioSource::captureChanged, this,
            [this](const QString &d) { emit log(tr("media audio: now capturing %1").arg(d)); });
    // AAC frames go to the car like PCM chunks do (carfish::AudioCodec::Aac).
    connect(&m_aac, &AacEncoder::frame, this, &AudioSource::pcm);
    connect(&m_aac, &AacEncoder::log, this, &AudioSource::log);
    // Maintain the capture routing for the whole session: the user frequently
    // starts the music well AFTER the car session is up, and droid keeps trying
    // to park the record stream on the microphone, so we re-assert periodically.
    m_watch.setInterval(2000);
    connect(&m_watch, &QTimer::timeout, this, &AudioSource::followActiveSink);
    // PulseAudio events (stream moved/started/paused) trigger an immediate
    // re-check; the 2 s watch stays as a fallback.
    m_recheck.setSingleShot(true);
    m_recheck.setInterval(60);
    connect(&m_recheck, &QTimer::timeout, this, &AudioSource::followActiveSink);
    m_resume.setSingleShot(true);
    connect(&m_resume, &QTimer::timeout, this, &AudioSource::resumeCapture);
    m_stallWatch.setInterval(1000);
    connect(&m_stallWatch, &QTimer::timeout, this, &AudioSource::checkPipeline);
    connect(&m_router, &PulseRouter::recordOnMonitor, this, &AudioSource::setOnMonitor);
    // Counted exactly by the next check, which every stream event triggers.
    connect(&m_router, &PulseRouter::playerTaken, this, [this] { m_playingInputs = qMax(1, m_playingInputs); });
    m_takeOverLate.setSingleShot(true);
    m_takeOverLate.setInterval(1000);
    connect(&m_takeOverLate, &QTimer::timeout, this, &AudioSource::takeOver);
    m_prepareTimeout.setSingleShot(true);
    m_prepareTimeout.setInterval(kPrepareMs);
    connect(&m_prepareTimeout, &QTimer::timeout, this, [this] {
        if (m_prepared)
            stopCapture();
    });
}

AudioSource::~AudioSource()
{
    stop();
}

bool AudioSource::start(const QString &device, int sampleRate, int channels, QString *error)
{
    if (m_prepared && m_pipeline && device == m_startDevice && sampleRate == m_sampleRate
        && channels == m_channels) {
        m_prepared = false;
        m_prepareTimeout.stop();
        m_wanted = true;
        if (m_tookOver)
            beginForwarding();
        return true;
    }
    stop();
    m_wanted = true;
    m_startDevice = device;
    m_sampleRate = sampleRate;
    m_channels = channels;
    if (m_callHold) {
        // Some cars give media focus back while the call is still up (a Ford
        // did, 12 s into one); Android plays nothing then, and neither do we.
        emit log(tr("media audio: waiting for the phone call to end"));
        return true;
    }
    if (m_callEnded.isValid() && m_callEnded.elapsed() < kAfterCallMs) {
        // The car gives focus back as soon as the call ends (a Ford: 2 s
        // later), while PulseAudio is still taking the call's routing down: a
        // capture started now can lose its source and fall silent for good.
        m_resumeTries = 0;
        m_resume.start(int(kAfterCallMs - m_callEnded.elapsed()));
        return true;
    }
    if (startCapture(error))
        return true;
    // e.g. PulseAudio too busy to answer pactl: don't leave the car without
    // media for the rest of the session, try again shortly.
    m_resumeTries = 0;
    m_resume.start(2000);
    return false;
}

void AudioSource::prepare(int sampleRate, int channels)
{
    const bool loopback = m_requestedDevice == QLatin1String("@DEFAULT_MONITOR@") || m_requestedDevice.isEmpty();
    if (!loopback || m_wanted || m_pipeline || m_callHold || s_inCall
        || (m_callEnded.isValid() && m_callEnded.elapsed() < kAfterCallMs))
        return;
    stopCapture();
    m_startDevice = m_requestedDevice;
    m_sampleRate = sampleRate;
    m_channels = channels;
    m_prepared = true;
    QString error;
    if (startCapture(&error))
        m_prepareTimeout.start();
    else
        m_prepared = false; // start() says why, if it still is so then
}

void AudioSource::setCallActive(bool active)
{
    if (active == m_callHold)
        return;
    m_callHold = active;
    m_resume.stop();
    if (active) {
        if (m_pipeline || m_loopback) {
            stopCapture(); // pauses what plays; resumed after the call
            emit log(tr("media audio: paused for the phone call"));
        } else if (m_released.isValid() && m_released.elapsed() < 5000) {
            // The car took audio focus for this call before we heard of it.
            pauseForLater();
        }
        return;
    }
    m_callEnded.start();
    if (m_wanted) {
        // Give the phone a moment to leave its call routing (the volume route
        // switches back from the call's), so the media step is held on the
        // media route and not on the call's.
        m_resumeTries = 0;
        m_resume.start(kAfterCallMs);
    }
}

void AudioSource::resumeCapture()
{
    if (!m_wanted || m_callHold || m_pipeline)
        return;
    QString error;
    if (startCapture(&error)) {
        emit log(tr("media audio: capturing %1 again").arg(m_device));
        return;
    }
    if (++m_resumeTries == 1 || m_resumeTries % 10 == 0)
        emit log(tr("media audio: capture failed (%1), trying again").arg(error));
    if (m_resumeTries < 30)
        m_resume.start(2000);
}

// In this order, each step once the one before has happened: our record stream
// onto the capture sink's monitor, the players onto the capture sink
// (takeOver()), the volume up, the first audio to the car (beginForwarding()).
// Players first made the silent sink, with nobody listening yet, render up to
// 2 s ahead, and the car ran dry for that long right after its first chunks.
bool AudioSource::startCapture(QString *error)
{
    const bool prepared = m_prepared;
    stopCapture();
    m_prepared = prepared;
    ++s_startGen;
    const QString device = m_startDevice;
    // Loopback mode: create a dedicated capture sink, redirect media into it,
    // and record its monitor. Otherwise capture the explicit device as given.
    m_loopback = (device == QLatin1String("@DEFAULT_MONITOR@") || device.isEmpty());
    QString src = device;
    if (m_loopback) {
        if (!ensureCaptureSink(&src, error))
            return false;
        if (!m_router.start(m_captureSink, QString::fromLatin1(kClientName))) {
            if (m_prepared) {
                m_captureModule.clear();
                m_captureSink.clear();
                m_loopback = false;
                return false; // only worth it when it is quick and can be undone
            }
            adoptPlayers(); // move whatever is already playing into the capture sink
        }
    }
    if (!buildPipeline(src, error)) {
        if (m_loopback)
            releasePlayers();
        return false;
    }
    if (m_loopback) {
        m_watch.start();
        startPulseEvents();
        if (m_router.isActive())
            m_takeOverLate.start();
        else
            takeOver();
    } else {
        m_settle.start();
    }
    return true;
}

void AudioSource::setOnMonitor(bool on)
{
    on = on && m_pipeline;
    if (on == m_onMonitor)
        return;
    m_onMonitor = on;
    if (!on)
        return;
    // What was recorded before the move, possibly from the microphone, is
    // still on its way through the pipeline.
    m_skipChunks = 2;
    emit captureChanged(m_device);
    takeOver();
}

void AudioSource::takeOver()
{
    if (m_tookOver || !m_pipeline || !m_loopback)
        return;
    m_tookOver = true;
    m_takeOverLate.stop();
    m_router.takePlayers();
    m_recheck.start(); // and what only the pactl check recognises
    if (!m_prepared)
        beginForwarding();
}

void AudioSource::beginForwarding()
{
    // The capture is taken after each stream's (phone media) volume: hold
    // it at the top so the car gets full-scale audio, as from Android.
    // Done after takeOver() so the phone speaker never plays it loud.
    m_volume.boost();
    const QString v = m_volume.takeLog();
    if (!v.isEmpty())
        emit log(v);
    // Music we paused when the car took audio focus comes back with it.
    for (const QString &name : m_pausedPlayers) {
        QDBusConnection::sessionBus().asyncCall(QDBusMessage::createMethodCall(
            name, QStringLiteral("/org/mpris/MediaPlayer2"),
            QStringLiteral("org.mpris.MediaPlayer2.Player"), QStringLiteral("Play")));
        emit log(QStringLiteral("media audio: resumed %1").arg(name));
    }
    m_pausedPlayers.clear();
    m_settle.start();
}

// Watch PulseAudio for stream changes so a capture re-parked onto the mic is
// silenced and moved back within milliseconds, not at the next 2 s tick.
void AudioSource::startPulseEvents()
{
    stopPulseEvents();
    m_events = new QProcess(this);
    connect(m_events, &QProcess::readyReadStandardOutput, this, &AudioSource::onPulseEvents);
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("LC_ALL"), QStringLiteral("C")); // English event names: see pactl()
    m_events->setProcessEnvironment(env);
    m_events->start(QStringLiteral("pactl"), {QStringLiteral("subscribe")});
}

void AudioSource::stopPulseEvents()
{
    if (!m_events)
        return;
    m_events->disconnect(this);
    m_events->kill();
    m_events->waitForFinished(500);
    delete m_events;
    m_events = nullptr;
    m_eventBuf.clear();
}

void AudioSource::onPulseEvents()
{
    if (!m_events)
        return;
    m_eventBuf += m_events->readAllStandardOutput();
    bool relevant = false, urgent = false;
    int nl;
    while ((nl = m_eventBuf.indexOf('\n')) >= 0) {
        const QByteArray line = m_eventBuf.left(nl);
        m_eventBuf.remove(0, nl + 1);
        // e.g. "Event 'change' on source-output #42", "Event 'new' on sink-input #7"
        if (line.contains("source-output")) {
            relevant = true;
            // Our own record stream changed: droid may just have moved it onto
            // the mic, so check now rather than after the debounce. It is NOT
            // muted on the event itself any more: PulseAudio reports routine
            // changes on the stream too, and muting on each one (until a
            // ~150 ms re-check verified it) cut the music in short, frequent
            // gaps. The check mutes it only if it really left the monitor.
            if (m_captureIdx >= 0 && line.endsWith("#" + QByteArray::number(m_captureIdx)))
                urgent = true;
        } else if (line.contains("sink-input")) {
            relevant = true;
        }
    }
    if (urgent) {
        m_recheck.stop();
        followActiveSink();
    } else if (relevant && !m_recheck.isActive()) {
        m_recheck.start();
    }
}

// Pick (or, as a last resort, create) a null capture sink and return its
// monitor source name. droid PulseAudio already ships a "sink.null", so we
// reuse that rather than loading our own module (which can fail on the device);
// we only create one if no null sink exists, and we unload only what we made.
bool AudioSource::ensureCaptureSink(QString *monitor, QString *error)
{
    auto listSinks = [] {
        QStringList names;
        for (const QString &l : pactl({QStringLiteral("list"), QStringLiteral("short"), QStringLiteral("sinks")})) {
            const QStringList c = l.split(QLatin1Char('\t'));
            if (c.size() >= 2)
                names << c.at(1).trimmed();
        }
        return names;
    };
    QStringList names = listSinks();
    if (names.isEmpty()) {
        // There is always a sink: PulseAudio did not answer. Asking it for
        // more would only block longer; the caller tries again.
        if (error)
            *error = QStringLiteral("PulseAudio does not answer");
        return false;
    }

    // Prefer an existing null sink: the stock "sink.null", a leftover of ours,
    // then any other "*null*" sink. These are reused as-is (not unloaded on stop).
    QString found;
    if (names.contains(QLatin1String(kCaptureSink)))
        found = QLatin1String(kCaptureSink);
    else if (names.contains(QStringLiteral("sink.null")))
        found = QStringLiteral("sink.null");
    else {
        for (const QString &n : names)
            if (n.contains(QLatin1String("null"))) { found = n; break; }
    }
    if (!found.isEmpty()) {
        m_captureSink = found;
        m_captureModule.clear(); // not ours — leave it loaded on stop
        *monitor = found + QStringLiteral(".monitor");
        qCInfo(lcAudio) << "using existing capture sink" << found;
        return true;
    }

    // No null sink anywhere: create one (tracked so we unload it on stop).
    QProcess p;
    p.start(QStringLiteral("pactl"), {QStringLiteral("load-module"), QStringLiteral("module-null-sink"),
                                      QStringLiteral("sink_name=%1").arg(QLatin1String(kCaptureSink))});
    if (p.waitForFinished(2000) && p.exitStatus() == QProcess::NormalExit && p.exitCode() == 0)
        m_captureModule = QString::fromUtf8(p.readAllStandardOutput()).trimmed();
    if (!listSinks().contains(QLatin1String(kCaptureSink))) {
        if (error)
            *error = QStringLiteral("no null sink available and could not create one");
        return false;
    }
    m_captureSink = QLatin1String(kCaptureSink);
    *monitor = m_captureSink + QStringLiteral(".monitor");
    qCInfo(lcAudio) << "created capture sink" << m_captureSink << "module" << m_captureModule;
    return true;
}

// Redirect media ("player") streams into the capture sink so their audio is
// what we record — and so new tracks the user starts AFTER the session is up
// are caught too (this runs on every watch tick). Keyed on PulseAudio's
// policy.group=player (Sailfish/droid tag for music/video apps); as a fallback
// we also adopt uncorked streams sitting on the known media sinks.
void AudioSource::adoptPlayers()
{
    if (m_captureSink.isEmpty())
        return;
    m_sinkNames = parseSinkNames(pactl({QStringLiteral("list"), QStringLiteral("short"), QStringLiteral("sinks")}));
    adoptFrom(pactl({QStringLiteral("list"), QStringLiteral("sink-inputs")}), false);
}

QHash<int, QString> AudioSource::parseSinkNames(const QStringList &shortSinks)
{
    QHash<int, QString> names;
    for (const QString &l : shortSinks) {
        const QStringList c = l.split(QLatin1Char('\t'));
        if (c.size() >= 2)
            names.insert(c.at(0).trimmed().toInt(), c.at(1).trimmed());
    }
    return names;
}

// Parse `pactl list sink-inputs`, move media streams into the capture sink and
// count the uncorked ones already there (the forward/mute gate).
void AudioSource::adoptFrom(const QStringList &lines, bool async)
{
    struct In { int idx = -1; QString sink; bool corked = false; bool player = false; QString app; };
    QList<In> inputs;
    In cur;
    bool have = false;
    auto flush = [&] { if (have && cur.idx >= 0) inputs << cur; cur = In(); have = false; };
    for (const QString &raw : lines) {
        const QString l = raw.trimmed();
        if (l.startsWith(QLatin1String("Sink Input #"))) {
            flush();
            cur.idx = l.midRef(12).toInt();
            have = true;
        } else if (!have) {
            continue;
        } else if (l.startsWith(QLatin1String("Sink:"))) {
            cur.sink = l.mid(5).trimmed();
        } else if (l.startsWith(QLatin1String("Corked:"))) {
            cur.corked = l.contains(QLatin1String("yes"));
        } else if (l.startsWith(QLatin1String("application.name = "))) {
            cur.app = l.mid(19);
        } else if (l.contains(QLatin1String("policy.group =")) && l.contains(QLatin1String("player"))) {
            cur.player = true;
        } else if (l.startsWith(QLatin1String("media.role = ")) &&
                   (l.contains(QLatin1String("music")) || l.contains(QLatin1String("video")) || l.contains(QLatin1String("game")))) {
            cur.player = true;
        }
    }
    flush();

    int moved = 0, playing = 0;
    for (const In &in : inputs) {
        const QString name = m_sinkNames.value(in.sink.toInt(), in.sink);
        if (name == m_captureSink) {
            if (!in.corked)
                ++playing;
            continue; // already captured
        }
        const bool onMediaSink = name.contains(QLatin1String("deep_buffer"))
            || name.contains(QLatin1String("primary_output"));
        if (!in.player && !(onMediaSink && !in.corked))
            continue; // leave ringtones/alarms/system sounds where they are
        const QStringList args = {QStringLiteral("move-sink-input"), QString::number(in.idx), m_captureSink};
        if (async) {
            pactlAsync(args, [](bool, const QStringList &) {});
        } else {
            QProcess p;
            p.start(QStringLiteral("pactl"), args);
            if (!p.waitForFinished(1500)) {
                // The 2 s watch moves the rest, without blocking.
                qCWarning(lcAudio) << "PulseAudio does not answer; media streams are adopted later";
                break;
            }
            if (p.exitStatus() != QProcess::NormalExit || p.exitCode() != 0)
                continue;
        }
        ++moved;
        if (!in.corked)
            ++playing;
        qCInfo(lcAudio) << "adopted media stream" << in.idx << in.app.trimmed() << "->" << m_captureSink;
    }
    m_playingInputs = playing;
    if (moved)
        emit captureChanged(m_device);
}

// Run pactl WITHOUT blocking: this thread also sends the audio and video to the
// car, and the routine 2 s re-check used to block it for ~100 ms (4-5 pactl
// runs of 15-35 ms each on the phone), which starved the car's audio buffer.
// Callbacks from a previous start() are dropped via the generation counter.
void AudioSource::pactlAsync(const QStringList &args, std::function<void(bool, const QStringList &)> done)
{
    auto *p = new QProcess(this);
    const int gen = m_gen;
    auto finish = [this, p, done, gen](bool ok) {
        if (p->property("done").toBool())
            return;
        p->setProperty("done", true);
        const QStringList lines = ok ? QString::fromUtf8(p->readAllStandardOutput()).split(QLatin1Char('\n'))
                                     : QStringList();
        p->deleteLater();
        if (gen == m_gen)
            done(ok, lines);
    };
    connect(p, static_cast<void (QProcess::*)(int, QProcess::ExitStatus)>(&QProcess::finished), this,
            [finish](int code, QProcess::ExitStatus st) { finish(st == QProcess::NormalExit && code == 0); });
    connect(p, &QProcess::errorOccurred, this,
            [finish](QProcess::ProcessError e) { if (e == QProcess::FailedToStart) finish(false); });
    QTimer::singleShot(3000, p, [p] { p->kill(); });
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("LC_ALL"), QStringLiteral("C")); // English list output: see pactl()
    p->setProcessEnvironment(env);
    p->start(QStringLiteral("pactl"), args);
}

// On stop: pause what is playing (as Android does when the car goes away),
// give the phone its media volume back, move the streams still on the capture
// sink back to a real speaker sink and unload the null module if we made it.
void AudioSource::releasePlayers()
{
    if (m_captureSink.isEmpty()) {
        m_volume.restore();
        return;
    }
    QHash<int, QString> sinkName;
    for (const QString &l : pactl({QStringLiteral("list"), QStringLiteral("short"), QStringLiteral("sinks")})) {
        const QStringList c = l.split(QLatin1Char('\t'));
        if (c.size() >= 2)
            sinkName.insert(c.at(0).trimmed().toInt(), c.at(1).trimmed());
    }
    QList<int> ours;
    bool playing = false;
    int idx = -1;
    bool corked = false;
    // No sinks: PulseAudio does not answer, and would only hold us up again.
    const QStringList inputs = sinkName.isEmpty()
            ? QStringList() : pactl({QStringLiteral("list"), QStringLiteral("sink-inputs")});
    for (const QString &raw : inputs) {
        const QString l = raw.trimmed();
        if (l.startsWith(QLatin1String("Sink Input #"))) {
            idx = l.midRef(12).toInt();
            corked = false;
        } else if (idx >= 0 && l.startsWith(QLatin1String("Corked:"))) {
            // `pactl list` prints Sink: before Corked:, so this closes the entry.
            corked = l.contains(QLatin1String("yes"));
            if (ours.contains(idx) && !corked)
                playing = true;
            idx = -1;
        } else if (idx >= 0 && l.startsWith(QLatin1String("Sink:"))) {
            if (sinkName.value(l.midRef(5).trimmed().toInt()) == m_captureSink)
                ours << idx;
        }
    }

    // Pause first; while the players stop, their streams stay on the silent
    // capture sink so the phone speaker does not blurt out the next second.
    // A ringing phone may already have corked the streams (its audio policy
    // does), while the player still thinks it plays: ask the players then, or
    // Spotify runs on unheard through the call.
    // After prepare() alone the car never took the music: nothing to pause.
    const bool pause = (playing && !m_prepared) || m_callHold;
    if (pause)
        pauseForLater();

    m_volume.restore();
    const QString v = m_volume.takeLog();
    if (!v.isEmpty())
        emit log(v);

    const QString module = m_captureModule;
    const int gen = s_startGen;
    auto handBack = [ours, module, gen] {
        if (gen != s_startGen)
            return; // capturing again: the streams belong to the new capture
        if (ours.isEmpty() && module.isEmpty())
            return;
        // In a process of its own, one after the other: nothing here waits for
        // PulseAudio, and it is finished even when Carfish exits meanwhile.
        QStringList args = {QStringLiteral("-c"),
                            QStringLiteral("sink=$1; module=$2; shift 2; "
                                           "for i; do pactl move-sink-input \"$i\" \"$sink\"; done; "
                                           "[ -z \"$module\" ] || pactl unload-module \"$module\""),
                            QStringLiteral("carfish-hand-back"), hardwarePlaybackSink(), module};
        for (int i : ours)
            args << QString::number(i);
        if (!QProcess::startDetached(QStringLiteral("/bin/sh"), args))
            qCWarning(lcAudio) << "cannot give the media streams back to the phone";
        else
            qCInfo(lcAudio) << "gave" << ours.size() << "media streams back to" << args.at(3)
                            << (module.isEmpty() ? "" : "and removed our capture sink");
    };
    if (m_callHold || s_inCall) {
        // Don't move streams while the phone routes the call's audio.
        s_afterCall = handBack;
        static bool atQuit = false;
        if (!atQuit) {
            atQuit = true;
            connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, [] { runAfterCall(); });
        }
    } else if (!pause) {
        handBack();
    } else {
        // One waiting at a time: an older one belongs to a capture that has
        // started again since, and does nothing any more.
        s_handBack = handBack;
        s_handBackSince.start();
        const int waiting = ++s_handBackGen;
        QTimer::singleShot(kHandBackMs, QCoreApplication::instance(), [waiting] {
            if (waiting == s_handBackGen)
                runHandBack();
        });
    }
    m_captureModule.clear();
    m_captureSink.clear();
}

void AudioSource::finishPending()
{
    if (s_handBack) {
        // The players get the rest of their time to stop: moved sooner, a
        // stream that still plays is heard from the phone speaker.
        const qint64 left = kHandBackMs - s_handBackSince.elapsed();
        if (left > 0)
            QThread::msleep(ulong(left));
        runHandBack();
    }
    runAfterCall();
}

void AudioSource::pauseForLater()
{
    // Resumed when we capture again (the car gives audio focus back, the call
    // ends). Added to, not replaced: a call and a focus loss can both stop us.
    for (const QString &name : pausePlayingPlayers()) {
        if (!m_pausedPlayers.contains(name))
            m_pausedPlayers << name;
        emit log(QStringLiteral("media audio: paused %1").arg(name));
    }
}

QStringList AudioSource::pausePlayingPlayers()
{
    QStringList paused;
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected() || !bus.interface())
        return paused;
    const QStringList names = bus.interface()->registeredServiceNames().value();
    for (const QString &name : names) {
        if (!name.startsWith(QLatin1String("org.mpris.MediaPlayer2.")))
            continue;
        QDBusMessage get = QDBusMessage::createMethodCall(
            name, QStringLiteral("/org/mpris/MediaPlayer2"), QStringLiteral("org.freedesktop.DBus.Properties"),
            QStringLiteral("Get"));
        get << QStringLiteral("org.mpris.MediaPlayer2.Player") << QStringLiteral("PlaybackStatus");
        const QDBusMessage r = bus.call(get, QDBus::Block, 500);
        if (r.type() != QDBusMessage::ReplyMessage || r.arguments().isEmpty()
            || r.arguments().first().value<QDBusVariant>().variant().toString() != QLatin1String("Playing"))
            continue;
        bus.asyncCall(QDBusMessage::createMethodCall(
            name, QStringLiteral("/org/mpris/MediaPlayer2"), QStringLiteral("org.mpris.MediaPlayer2.Player"),
            QStringLiteral("Pause")));
        paused << name;
    }
    return paused;
}

bool AudioSource::buildPipeline(const QString &src, QString *error)
{
    teardownPipeline();
    m_device = src;
    const int sampleRate = m_sampleRate;
    const int channels = m_channels;
    // Same frame sizes as the phone app: 2048 samples at 44.1/48 kHz,
    // 1024 samples at 16 kHz.
    const int chunkBytes = (sampleRate >= 44100 ? 2048 : 1024) * channels * 2;
    // client-name lets us find this exact capture stream in `pactl` afterwards so
    // we can force it onto the monitor (see moveCaptureToMonitor).
    //
    // Buffering: the old 40 ms capture ring (2 x 20 ms) overran whenever the
    // capture thread was late by more than ~40 ms (software H.264 encoding and
    // the UI share the CPU), dropping samples = short, frequent dropouts. The
    // 20 ms fragments also made the null sink, and so the Android player
    // feeding it, run in tiny blocks that underrun easily. 400 ms of ring in
    // 40 ms fragments costs a little latency, which music does not mind.
    // do-timestamp is gone (arrival-time stamps are jittery and made
    // audiobuffersplit see discontinuities); gapless keeps it from resyncing.
    const QString desc = QStringLiteral(
        "pulsesrc client-name=%5 device=%1 buffer-time=400000 latency-time=40000 "
        "! audioconvert ! audioresample "
        "! audio/x-raw,format=S16LE,layout=interleaved,rate=%2,channels=%3 "
        "! audiobuffersplit output-buffer-size=%4 gapless=true "
        "! appsink name=sink sync=false max-buffers=50 drop=true")
            .arg(src).arg(sampleRate).arg(channels).arg(chunkBytes).arg(kClientName);

    GError *err = nullptr;
    m_pipeline = gst_parse_launch(desc.toUtf8().constData(), &err);
    if (!m_pipeline) {
        *error = QString::fromUtf8(err ? err->message : "gst_parse_launch failed");
        g_clear_error(&err);
        return false;
    }
    GstElement *sink = gst_bin_get_by_name(GST_BIN(m_pipeline), "sink");
    GstAppSinkCallbacks cb = {};
    cb.new_sample = [](GstAppSink *s, gpointer self) -> GstFlowReturn {
        return GstFlowReturn(AudioSource::onNewSample(s, self));
    };
    gst_app_sink_set_callbacks(GST_APP_SINK(sink), &cb, this, nullptr);
    gst_object_unref(sink);

    if (gst_element_set_state(m_pipeline, GST_STATE_PLAYING) == GST_STATE_CHANGE_FAILURE) {
        *error = QStringLiteral("cannot start audio capture");
        teardownPipeline();
        return false;
    }
    qCInfo(lcAudio) << "capturing" << src << sampleRate << "Hz" << channels << "ch";
    m_lastChunk.start();
    m_chunksSinceStart = 0;
    m_stallWatch.start();
    // On this droid device PulseAudio ignores the requested monitor and binds the
    // capture to the hardware microphone (source.primary_input) — which is why the
    // car heard the mic. Force the stream back onto the monitor once PulseAudio has
    // created the source-output (a moment after PLAYING).
    QTimer::singleShot(350, this, [this] { moveCaptureToMonitor(); });
    return true;
}

// Move our capture stream onto the intended monitor source. `pactl` identifies it
// by our unique client-name; droid otherwise parks every record stream on the mic.
void AudioSource::moveCaptureToMonitor()
{
    if (!m_pipeline || m_device.isEmpty()) {
        m_onMonitor = false;
        return;
    }
    // Silence goes to the car until the answers are in (m_onMonitor).
    pactlAsync({QStringLiteral("list"), QStringLiteral("short"), QStringLiteral("sources")},
               [this](bool ok, const QStringList &sources) {
        if (ok)
            m_monitorIdx = sourceIndexByName(sources, m_device);
        pactlAsync({QStringLiteral("list"), QStringLiteral("source-outputs")}, [this](bool ok, const QStringList &l) {
            if (ok)
                pinFrom(l);
        });
    });
}

// Parse `pactl list source-outputs`: find our record stream, move it back onto
// the monitor if droid parked it elsewhere (the mic), and set the gate.
void AudioSource::pinFrom(const QStringList &lines)
{
    if (!m_pipeline || m_device.isEmpty()) {
        m_onMonitor = false;
        return;
    }
    const int target = m_monitorIdx;
    int idx = -1, curSource = -1, moved = 0;
    bool found = false, verified = false;
    for (const QString &raw : lines) {
        const QString l = raw.trimmed();
        if (l.startsWith(QLatin1String("Source Output #"))) {
            idx = l.midRef(15).toInt();
            curSource = -1;
        } else if (idx >= 0 && l.startsWith(QLatin1String("Source:"))) {
            curSource = l.midRef(7).trimmed().toInt();
        } else if (idx >= 0 && l.startsWith(QLatin1String("application.name = "))
                   && l.contains(QLatin1String(kClientName))) {
            found = true;
            m_captureIdx = idx;
            // Only move when it is not already on the target monitor: a routine
            // re-assert of an already-correct stream would needlessly re-route it
            // (and could glitch the audio). When the monitor's index is unknown,
            // move anyway to be safe.
            if (target < 0 || curSource != target) {
                ++moved;
                // Off the monitor (on the mic): mute until the move lands.
                setOnMonitor(false);
                pactlAsync({QStringLiteral("move-source-output"), QString::number(idx), m_device},
                           [this](bool ok, const QStringList &) { setOnMonitor(ok); });
            } else {
                verified = true;
            }
        }
    }
    if (!moved)
        setOnMonitor(verified);
    if (moved) {
        qCInfo(lcAudio) << "capture was off the monitor; moving it back onto" << m_device;
    } else if (!found) {
        qCWarning(lcAudio) << "capture stream not found to move onto" << m_device;
    }
}

// Keep audio flowing to the car for the whole session. Runs on the watch timer
// and does two cheap things, neither of which rebuilds the pipeline (so no
// choppiness):
//   * adopt any media stream that has appeared since — the user often starts
//     the music minutes after the session is up, and a new track can land on a
//     media sink; and
//   * re-pin our own record stream onto the capture sink's monitor, because
//     droid keeps re-parking record streams on the microphone over time and
//     across the sink's suspend/resume.
void AudioSource::followActiveSink()
{
    if (!m_pipeline || !m_loopback)
        return;
    m_volume.reassert(); // undo phone volume-key presses while projecting
    if (m_checkBusy) {
        m_checkAgain = true;
        return;
    }
    m_checkBusy = true;
    // Our own record stream first (the mic guard), then the players. A failed
    // or timed-out pactl leaves the previous state alone instead of reading as
    // "nothing playing" (which muted the car until the next tick).
    pactlAsync({QStringLiteral("list"), QStringLiteral("source-outputs")}, [this](bool ok, const QStringList &l) {
        if (ok)
            pinFrom(l);
        pactlAsync({QStringLiteral("list"), QStringLiteral("short"), QStringLiteral("sinks")},
                   [this](bool ok, const QStringList &l) {
            if (ok)
                m_sinkNames = parseSinkNames(l);
            pactlAsync({QStringLiteral("list"), QStringLiteral("sink-inputs")}, [this](bool ok, const QStringList &l) {
                if (ok && !m_captureSink.isEmpty())
                    adoptFrom(l, true);
                m_checkBusy = false;
                if (m_checkAgain) {
                    m_checkAgain = false;
                    m_recheck.start();
                }
            });
        });
    });
}

void AudioSource::stop()
{
    m_wanted = false;
    m_resume.stop();
    stopCapture();
}

void AudioSource::stopCapture()
{
    ++m_gen; // drop callbacks of pactl runs still in flight
    m_checkBusy = m_checkAgain = false;
    m_watch.stop();
    m_recheck.stop();
    m_takeOverLate.stop();
    m_prepareTimeout.stop();
    stopPulseEvents();
    if (m_prepared && !m_callHold && !s_inCall)
        m_router.giveBack(); // nothing was paused: it just plays on where it was
    m_router.stop();
    teardownPipeline();
    m_tookOver = false;
    m_settle.invalidate();
    m_edge.reset();
    m_gated = true;
    m_aac.stop();
    m_aacFailed = false;
    if (m_loopback)
        releasePlayers();
    if (m_loopback)
        m_released.start();
    m_loopback = false;
    m_prepared = false;
}

void AudioSource::teardownPipeline()
{
    m_onMonitor = false;
    m_captureIdx = -1;
    m_stallWatch.stop();
    if (!m_pipeline)
        return;
    gst_element_set_state(m_pipeline, GST_STATE_NULL);
    gst_object_unref(m_pipeline);
    m_pipeline = nullptr;
}

void AudioSource::checkPipeline()
{
    if (!m_pipeline) {
        m_stallWatch.stop();
        return;
    }
    QString why;
    if (GstBus *bus = gst_element_get_bus(m_pipeline)) {
        while (GstMessage *msg = gst_bus_pop_filtered(bus, GST_MESSAGE_ERROR)) {
            GError *err = nullptr;
            gst_message_parse_error(msg, &err, nullptr);
            if (why.isEmpty())
                why = QString::fromUtf8(err ? err->message : "unknown error");
            g_clear_error(&err);
            gst_message_unref(msg);
        }
        gst_object_unref(bus);
    }
    // The monitor of our capture sink runs on, with silence when nothing
    // plays: ~23 chunks a second. None for 3 s means the stream is dead
    // (e.g. it sat on the phone call's source, which is gone now). An error
    // restarts at once; a stall waits longer each time restarts don't help
    // (3, 4, 5, 7, 11 .. 33 s).
    if (why.isEmpty()) {
        const qint64 patience = 3000 + (m_stallRestarts ? qMin<qint64>(30000, 1000LL << (m_stallRestarts - 1)) : 0);
        if (m_lastChunk.elapsed() < patience)
            return;
        why = tr("no audio for %1 s").arg(m_lastChunk.elapsed() / 1000);
    }
    ++m_stallRestarts;
    if (m_stallRestarts <= 3 || m_stallRestarts % 10 == 0) {
        // What PulseAudio says about our stream, to learn why it stalled.
        GstState state = GST_STATE_NULL;
        gst_element_get_state(m_pipeline, &state, nullptr, 0);
        QStringList stream;
        int idx = -1;
        QString src, corked;
        const QStringList lines = pactl({QStringLiteral("list"), QStringLiteral("source-outputs")});
        for (const QString &raw : lines) {
            const QString l = raw.trimmed();
            if (l.startsWith(QLatin1String("Source Output #"))) {
                idx = l.midRef(15).toInt();
                src.clear();
                corked.clear();
            } else if (l.startsWith(QLatin1String("Source:"))) {
                src = l.mid(7).trimmed();
            } else if (l.startsWith(QLatin1String("Corked:"))) {
                corked = l.mid(7).trimmed();
            } else if (l.startsWith(QLatin1String("application.name = ")) && l.contains(QLatin1String(kClientName))) {
                stream << QStringLiteral("#%1 on source %2, corked %3").arg(idx).arg(src, corked);
            }
        }
        emit log(tr("media audio: capture stalled (%1; pipeline %2; stream %3), restarting it")
                     .arg(why, QString::fromLatin1(gst_element_state_get_name(state)),
                          stream.isEmpty() ? tr("gone") : stream.join(QStringLiteral(", "))));
    }
    QString error;
    if (!buildPipeline(m_device, &error)) {
        // The old pipeline is gone too: fall back to a full restart, retried.
        emit log(tr("media audio: capture restart failed (%1)").arg(error));
        m_resumeTries = 0;
        m_resume.start(2000);
    }
}

int AudioSource::onNewSample(GstAppSink *sink, void *self)
{
    GstSample *sample = gst_app_sink_pull_sample(sink);
    if (!sample)
        return GST_FLOW_EOS;
    GstBuffer *buf = gst_sample_get_buffer(sample);
    GstMapInfo map;
    if (gst_buffer_map(buf, &map, GST_MAP_READ)) {
        const QByteArray data(reinterpret_cast<const char *>(map.data), int(map.size));
        const quint64 ts = GST_BUFFER_PTS_IS_VALID(buf) ? GST_BUFFER_PTS(buf) / 1000 : 0;
        gst_buffer_unmap(buf, &map);
        QMetaObject::invokeMethod(static_cast<AudioSource *>(self), "handleChunk", Qt::QueuedConnection,
                                  Q_ARG(QByteArray, data), Q_ARG(quint64, ts));
    }
    gst_sample_unref(sample);
    return GST_FLOW_OK;
}

void AudioSource::handleChunk(const QByteArray &data, quint64 timestampUs)
{
    if (!m_pipeline)
        return; // queued from a pipeline already torn down
    m_lastChunk.start();
    // A new pipeline delivers a few chunks even from a dead source: recovered
    // only after ~1 s of steady audio (23 chunks/s).
    if (m_stallRestarts && ++m_chunksSinceStart >= 24) {
        emit log(tr("media audio: capture delivers again"));
        m_stallRestarts = 0;
    }
    // Nothing at all until the capture has settled: the car starts playing with
    // its first chunk, and a hole right after it is a loud pop.
    if (!m_settle.isValid() || m_settle.elapsed() < kSettleMs)
        return;
    // Loopback mode: only real media may reach the car. Until our capture is
    // verified on the monitor (droid starts it on the mic and can move it back
    // there later), or when nothing is playing into the capture sink, send
    // silence instead -- same size, so the stream timing is unchanged.
    const bool stale = m_skipChunks > 0;
    if (stale)
        --m_skipChunks;
    const bool pass = !m_loopback || (m_onMonitor && m_playingInputs > 0 && !stale);
    if (pass != !m_gated) {
        m_gated = !pass;
        qCInfo(lcAudio) << (pass ? "media audio: forwarding" : "media audio: muted")
                        << "(on monitor:" << m_onMonitor << ", playing streams:" << m_playingInputs << ")";
    }
    QByteArray out = data;
    m_edge.apply(out, pass, m_sampleRate, m_channels);
    if (m_codec == carfish::AudioCodec::Aac) {
        // The silence is encoded too: the car's decoder keeps its timing.
        if (!m_aac.isRunning()) {
            if (m_aacFailed)
                return; // said once; not again for every chunk
            QString error;
            if (!m_aac.start(m_sampleRate, m_channels, &error)) {
                m_aacFailed = true;
                emit log(tr("media audio: %1").arg(error));
                return;
            }
        }
        m_gain.apply(out, m_sampleRate, m_channels);
        m_aac.push(out);
        return;
    }
    emit pcm(out, timestampUs);
}

bool AudioSource::setCodec(carfish::AudioCodec codec)
{
    if (codec == carfish::AudioCodec::Aac && !AacEncoder::available()) {
        emit log(tr("media audio: no AAC encoder on this phone (avenc_aac, package gstreamer1.0-libav)"));
        return false;
    }
    if (codec != m_codec)
        m_aac.stop(); // started again at the next chunk, if still wanted
    m_aacFailed = false;
    m_codec = codec;
    return true;
}
