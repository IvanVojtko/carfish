#pragma once

#include <QByteArray>
#include <QObject>
#include <QString>

namespace carfish { class Session; }
class MprisController;
class QDBusPendingCallWatcher;

// The car's voice button and microphone, handed to SailAssist: the assistant
// app on the phone, which offers a voice conversation on the session bus
// (service org.sailassist.sailassist, object /voice, interface
// org.sailassist.Voice; the call starts the app when it is not running).
//
//   voice button   -> Press(true); on "listen" the car's microphone is opened
//   microphone     -> Begin(rate, channels), then Feed(pcm) per chunk
//   ListeningEnded -> the speaker paused: the microphone is closed
//   MicrophoneWanted -> the assistant asked something back ("...? Yes or no?"):
//                     the microphone is opened again
//
// The assistant decides when it has heard enough and speaks its answer
// through the phone's sound output, which the session's media stream carries
// to the car. Music is paused for the length of the conversation: nobody can
// talk over it, and the answer would be lost in it.
//
// Nothing of what is said or answered is logged.
class VoiceAssistant : public QObject
{
    Q_OBJECT

public:
    // Becomes a child of `session` and lives as long as it does.
    VoiceAssistant(carfish::Session *session, MprisController *players);

    // Whether SailAssist (with its voice service) is installed on this phone.
    static bool installed();

signals:
    void log(const QString &line);

private slots:
    void onVoiceButton(bool active);
    void onPressAnswered(QDBusPendingCallWatcher *watcher);
    void onMicrophoneStarted(int sampleRate, int channels);
    void onBeginAnswered(QDBusPendingCallWatcher *watcher);
    void onMicrophoneData(const QByteArray &pcm);
    void onMicrophoneStopped();
    // From SailAssist:
    void onListeningEnded();
    void onMicrophoneWanted();
    void onStateChanged(const QString &state);

private:
    void pauseMusic();
    void resumeMusic();

    carfish::Session *m_session;
    MprisController *m_players;
    bool m_pressPending = false;   // Press() sent, not yet answered
    bool m_beginPending = false;   // Begin() sent, not yet answered
    bool m_feeding = false;        // SailAssist takes the microphone's sound
    QByteArray m_early;            // sound that arrived before Begin() was answered
    bool m_pausedMusic = false;    // we paused the player and owe it a play()
    bool m_conversing = false;     // between "listen" and the assistant's "idle"
};
