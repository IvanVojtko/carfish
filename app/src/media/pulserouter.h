#pragma once

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QString>

// PulseAudio's own D-Bus server (module-dbus-protocol), one connection for the
// whole app. Not connected where it is missing, e.g. on a desktop.
QDBusConnection pulseBus();

// Puts audio streams where AudioSource wants them, at once: the players on the
// silent capture sink, our record stream on that sink's monitor.
//
// PulseAudio opens a new player stream on the phone's own output, and the
// phone's media volume is held at the top while projecting: until the stream
// was moved, the phone speaker played it at full volume. Found and moved with
// pactl that took 220-340 ms; told by PulseAudio over D-Bus it is a few.
// AudioSource's checks with pactl stay, for what is missed here.
class PulseRouter : public QObject
{
    Q_OBJECT
public:
    using QObject::QObject;
    ~PulseRouter() override { stop(); }

    // recordClient: application.name of our record stream, moved to the
    // monitor of `sink` when it appears. Players are left alone until
    // takePlayers(). False when PulseAudio has no D-Bus server.
    bool start(const QString &sink, const QString &recordClient);
    void stop();
    bool isActive() const { return m_active; }

    // Move the players there are, and from now on every new one.
    void takePlayers();
    // Undo that: every stream back to the output it was taken from.
    void giveBack();

signals:
    void recordOnMonitor(bool on);
    void playerTaken();

private slots:
    void onNewPlayback(const QDBusObjectPath &stream);
    void onPlaybackRemoved(const QDBusObjectPath &stream);
    void onNewRecord(const QDBusObjectPath &stream);
    void onDeviceUpdated(const QDBusMessage &message);

private:
    bool take(const QString &stream);
    bool mayMoveBack();
    void listen(bool on);

    bool m_active = false;
    bool m_taking = false;
    QString m_sink;              // object paths
    QString m_monitor;
    QString m_record;
    QString m_recordClient;
    QHash<QString, QString> m_taken; // player stream -> the sink it was on
    QElapsedTimer m_backSince;   // limits a tug-of-war with the phone's audio policy
    int m_backMoves = 0;
};
