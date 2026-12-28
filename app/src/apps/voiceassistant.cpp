#include "voiceassistant.h"

#include "mpriscontroller.h"

#include <carfish/session.h>

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCall>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QFileInfo>

namespace {
const QString kService = QStringLiteral("org.sailassist.sailassist");
const QString kPath = QStringLiteral("/voice");
const QString kIface = QStringLiteral("org.sailassist.Voice");
// The first call may have to start the app (and its sandbox).
const int kPressTimeoutMs = 30000;
const int kBeginTimeoutMs = 5000;
// Sound kept while SailAssist has not yet said it takes it: 3 s of 48 kHz stereo.
const int kMaxEarlyBytes = 3 * 48000 * 2 * 2;

QDBusMessage method(const char *name)
{
    return QDBusMessage::createMethodCall(kService, kPath, kIface, QLatin1String(name));
}
} // namespace

bool VoiceAssistant::installed()
{
    return QFileInfo::exists(QStringLiteral("/usr/share/dbus-1/services/org.sailassist.sailassist.service"));
}

VoiceAssistant::VoiceAssistant(carfish::Session *session, MprisController *players)
    : QObject(session)
    , m_session(session)
    , m_players(players)
{
    connect(session, &carfish::Session::voiceRequested, this, &VoiceAssistant::onVoiceButton);
    connect(session, &carfish::Session::microphoneStarted, this, &VoiceAssistant::onMicrophoneStarted);
    connect(session, &carfish::Session::microphoneData, this, &VoiceAssistant::onMicrophoneData);
    connect(session, &carfish::Session::microphoneStopped, this, &VoiceAssistant::onMicrophoneStopped);

    QDBusConnection bus = QDBusConnection::sessionBus();
    bus.connect(kService, kPath, kIface, QStringLiteral("ListeningEnded"), this, SLOT(onListeningEnded()));
    bus.connect(kService, kPath, kIface, QStringLiteral("MicrophoneWanted"), this, SLOT(onMicrophoneWanted()));
    bus.connect(kService, kPath, kIface, QStringLiteral("StateChanged"), this, SLOT(onStateChanged(QString)));
}

void VoiceAssistant::onVoiceButton(bool active)
{
    // false is the session closing a microphone left open too long; the
    // sound's end tells SailAssist (onMicrophoneStopped()).
    if (!active || m_pressPending)
        return;
    m_pressPending = true;
    QDBusMessage press = method("Press");
    press << true; // we deliver the sound: the car's microphone, not the phone's
    auto *watcher = new QDBusPendingCallWatcher(
        QDBusConnection::sessionBus().asyncCall(press, kPressTimeoutMs), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, &VoiceAssistant::onPressAnswered);
}

void VoiceAssistant::onPressAnswered(QDBusPendingCallWatcher *watcher)
{
    watcher->deleteLater();
    m_pressPending = false;
    const QDBusPendingReply<QString> reply = *watcher;
    if (reply.isError()) {
        emit log(tr("voice button: the assistant did not answer (%1)").arg(reply.error().message()));
        return;
    }
    const QString answer = reply.value();
    if (answer == QLatin1String("listen")) {
        m_conversing = true;
        pauseMusic();
        if (!m_session->setMicrophone(true))
            emit log(tr("voice button: this head unit offers no microphone"));
        else
            emit log(tr("voice button -> the assistant listens"));
    } else if (answer == QLatin1String("stop")) {
        m_session->setMicrophone(false);
        emit log(tr("voice button -> the assistant stops"));
    } else {
        emit log(tr("voice button: the assistant is not set up for speech (%1)").arg(answer));
    }
}

void VoiceAssistant::onMicrophoneStarted(int sampleRate, int channels)
{
    m_feeding = false;
    m_early.clear();
    m_beginPending = true;
    QDBusMessage begin = method("Begin");
    begin << sampleRate << channels;
    auto *watcher = new QDBusPendingCallWatcher(
        QDBusConnection::sessionBus().asyncCall(begin, kBeginTimeoutMs), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, &VoiceAssistant::onBeginAnswered);
}

void VoiceAssistant::onBeginAnswered(QDBusPendingCallWatcher *watcher)
{
    watcher->deleteLater();
    if (!m_beginPending)
        return; // the microphone closed meanwhile
    m_beginPending = false;
    const QDBusPendingReply<bool> reply = *watcher;
    if (reply.isError() || !reply.value()) {
        emit log(tr("microphone: the assistant does not take the sound%1")
                     .arg(reply.isError() ? QStringLiteral(" (%1)").arg(reply.error().message()) : QString()));
        m_early.clear();
        m_session->setMicrophone(false);
        return;
    }
    m_feeding = true;
    if (!m_early.isEmpty()) {
        const QByteArray early = m_early;
        m_early.clear();
        onMicrophoneData(early);
    }
}

void VoiceAssistant::onMicrophoneData(const QByteArray &pcm)
{
    if (m_beginPending) {
        if (m_early.size() + pcm.size() <= kMaxEarlyBytes)
            m_early += pcm;
        return;
    }
    if (!m_feeding)
        return;
    QDBusMessage feed = method("Feed");
    feed << pcm;
    QDBusConnection::sessionBus().call(feed, QDBus::NoBlock);
}

void VoiceAssistant::onMicrophoneStopped()
{
    m_beginPending = false;
    m_early.clear();
    if (!m_feeding)
        return;
    m_feeding = false;
    QDBusConnection::sessionBus().call(method("End"), QDBus::NoBlock);
}

void VoiceAssistant::onListeningEnded()
{
    // Heard enough (or gave up): the cabin microphone has no reason to stay open.
    m_session->setMicrophone(false);
}

void VoiceAssistant::onMicrophoneWanted()
{
    if (!m_conversing)
        return; // a conversation somebody else started
    if (m_session->setMicrophone(true))
        emit log(tr("the assistant asked something: microphone on"));
}

void VoiceAssistant::onStateChanged(const QString &state)
{
    if (state != QLatin1String("idle") || !m_conversing)
        return;
    m_conversing = false;
    m_session->setMicrophone(false);
    resumeMusic();
    emit log(tr("the assistant is done"));
}

void VoiceAssistant::pauseMusic()
{
    if (m_pausedMusic || !m_players || !m_players->playing())
        return;
    m_players->pause();
    m_pausedMusic = true;
}

void VoiceAssistant::resumeMusic()
{
    if (!m_pausedMusic)
        return;
    m_pausedMusic = false;
    if (m_players)
        m_players->play();
}
