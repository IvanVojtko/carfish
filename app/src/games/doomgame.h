#pragma once

#include <QByteArray>
#include <QImage>
#include <QObject>
#include <QProcess>
#include <QString>
#include <QTimer>
#include <QVariantList>

// DOOM for the car's Entertainment pane. Runs carfish-doom (id Software's
// engine, GPL-2.0, in thirdparty/doom with a platform layer in doom/) as a
// child process: it sends 8-bit frames on stdout, takes commands on stdin and
// reads Bluetooth/USB game controllers itself (see doom/cf_platform.h).
//
// Safety: the game only runs while the car reports it is parked. When the car
// starts moving (or the pane is left) the game is paused at once: no frames,
// no sound, the controller handed back to the phone; it only continues when
// the user taps Resume with the car parked again. start() and resume() refuse
// while the car is not parked. This is enforced here, not only in the QML.
class DoomGame : public QObject
{
    Q_OBJECT
    // Game data found on the phone: [{path, file, title}], the full games first.
    Q_PROPERTY(QVariantList wads READ wads NOTIFY wadsChanged)
    // Where the user is told to put the WAD files.
    Q_PROPERTY(QString wadHint READ wadHint CONSTANT)
    Q_PROPERTY(bool installed READ installed CONSTANT)   // carfish-doom is present
    Q_PROPERTY(bool running READ running NOTIFY runningChanged)
    Q_PROPERTY(bool paused READ paused NOTIFY pausedChanged)
    // The car is parked: playing is allowed.
    Q_PROPERTY(bool allowed READ allowed NOTIFY allowedChanged)
    // Name of the connected controller (or keyboard); empty = none.
    Q_PROPERTY(QString controller READ controller NOTIFY controllerChanged)
    Q_PROPERTY(QString title READ title NOTIFY runningChanged)
    Q_PROPERTY(QString error READ error NOTIFY errorChanged)
public:
    explicit DoomGame(QObject *parent = nullptr);
    ~DoomGame() override;

    QVariantList wads() const { return m_wads; }
    QString wadHint() const;
    bool installed() const;
    bool running() const { return m_proc.state() != QProcess::NotRunning; }
    bool paused() const { return m_paused; }
    bool allowed() const { return m_allowed; }
    QString controller() const { return m_controller; }
    QString title() const { return m_title; }
    QString error() const { return m_error; }

    // The latest frame (RGB32, 640x400: DOOM's 320x200, pixels doubled).
    QImage frame() const { return m_frame; }

    Q_INVOKABLE void rescan();
    Q_INVOKABLE bool start(const QString &wadPath);
    Q_INVOKABLE void stop();
    Q_INVOKABLE bool resume();
    // The Entertainment pane is (not) on the car screen.
    Q_INVOKABLE void setShown(bool shown);
    // A DOOM key code (doomdef.h) from an on-screen button.
    Q_INVOKABLE void key(int doomKey, bool down);

    // The car's driving status: parked or not. Pauses immediately when false.
    void setAllowed(bool allowed);

signals:
    void wadsChanged();
    void runningChanged();
    void pausedChanged();
    void allowedChanged();
    void controllerChanged();
    void errorChanged();
    void frameChanged();
    void logMessage(const QString &line);

private:
    void pause();
    void send(const QByteArray &command);
    void readFrames();
    void readLog();
    void finished(int code, QProcess::ExitStatus status);
    void setError(const QString &error);
    void setPaused(bool paused);

    QProcess m_proc;
    QTimer m_killTimer;
    QByteArray m_buf;
    QByteArray m_logBuf;
    QImage m_frame;
    QVariantList m_wads;
    QString m_controller;
    QString m_title;
    QString m_error;
    bool m_allowed = false;
    bool m_shown = false;
    bool m_paused = false;
    bool m_stopping = false;
};
