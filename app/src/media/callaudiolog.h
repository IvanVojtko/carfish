#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QString>
#include <QTimer>

class QProcess;

// Writes down where the phone sends a call's audio, for the log: the audio
// route, the car's Bluetooth audio (PulseAudio's card and BlueZ's transports),
// the running streams and whether PulseAudio was restarted. The phone's own
// journal keeps only seconds to minutes, so a call that came out of the phone
// instead of the car could not be explained afterwards.
//
// Looks every few seconds during a call and shortly after it, without blocking,
// and logs only what changed. Never logs a number or a name.
class CallAudioLog : public QObject
{
    Q_OBJECT
public:
    explicit CallAudioLog(QObject *parent = nullptr);
    // The call as it is now; only changes are logged.
    void setCall(bool up, bool incoming, bool connected);

signals:
    void log(const QString &line);

private:
    void look();
    void readPulse(const QString &output);
    void readBluez();
    void readRoute();
    void report(QString *last, const QString &now);

    QString m_state;          // "", "ringing", "active", "dialling or held"
    QTimer m_tick;
    QElapsedTimer m_ended;    // since the call ended; invalid while one is up
    QProcess *m_probe = nullptr;
    QString m_route, m_pulse, m_streams, m_bluez;
};
