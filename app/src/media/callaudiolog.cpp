#include "callaudiolog.h"

#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QMap>
#include <QProcess>
#include <QProcessEnvironment>
#include <QStringList>
#include <QVariantMap>

static const int kTickMs = 3000;
static const int kAfterMs = 20000; // keep looking this long after a call

CallAudioLog::CallAudioLog(QObject *parent)
    : QObject(parent)
{
    m_tick.setInterval(kTickMs);
    connect(&m_tick, &QTimer::timeout, this, [this] {
        if (m_ended.isValid() && m_ended.elapsed() > kAfterMs) {
            m_tick.stop();
            return;
        }
        look();
    });
}

void CallAudioLog::setCall(bool up, bool incoming, bool connected)
{
    const QString state = !up ? QString()
        : incoming ? QStringLiteral("ringing")
        : connected ? QStringLiteral("active") : QStringLiteral("dialling or held");
    if (state == m_state)
        return;
    if (m_state.isEmpty() && !m_tick.isActive()) {
        // A new call: write everything down once, changed or not.
        m_route.clear();
        m_pulse.clear();
        m_streams.clear();
        m_bluez.clear();
    }
    m_state = state;
    emit log(QStringLiteral("call audio: call %1").arg(up ? state : QStringLiteral("ended")));
    if (up)
        m_ended.invalidate();
    else
        m_ended.start();
    m_tick.start();
    look();
}

void CallAudioLog::report(QString *last, const QString &now)
{
    if (*last == now)
        return;
    *last = now;
    emit log(QStringLiteral("call audio: ") + now);
}

void CallAudioLog::look()
{
    readRoute();
    readBluez();
    if (m_probe)
        return; // the last one still waits for PulseAudio
    m_probe = new QProcess(this);
    QProcess *p = m_probe;
    auto done = [this, p](const QString &out) {
        if (m_probe != p)
            return;
        m_probe = nullptr;
        p->deleteLater();
        readPulse(out);
    };
    connect(p, static_cast<void (QProcess::*)(int, QProcess::ExitStatus)>(&QProcess::finished), this,
            [p, done](int, QProcess::ExitStatus) { done(QString::fromUtf8(p->readAllStandardOutput())); });
    connect(p, &QProcess::errorOccurred, this, [done](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart)
            done(QString());
    });
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("LC_ALL"), QStringLiteral("C")); // English output, see pactl() in audiosource.cpp
    p->setProcessEnvironment(env);
    // q: give up after 2 s (the phone has no timeout(1)), so a hung PulseAudio
    // does not leave pactl processes behind.
    p->start(QStringLiteral("/bin/sh"), {QStringLiteral("-c"), QStringLiteral(
        "q() { \"$@\" & p=$!; (sleep 2; kill $p) >/dev/null 2>&1 & w=$!; wait $p; kill $w 2>/dev/null; };"
        "systemctl --user show pulseaudio.service -p MainPID -p NRestarts;"
        "echo @sinks; q pactl list short sinks;"
        "echo @inputs; q pactl list short sink-inputs;"
        "echo @cards; q pactl list cards")});
}

void CallAudioLog::readPulse(const QString &output)
{
    QString pid, restarts, section, card, profile;
    QStringList cards, handsFree;
    QMap<QString, QString> sinks; // index -> name
    QStringList running, streams;
    auto closeCard = [&] {
        if (card.startsWith(QLatin1String("bluez")))
            cards << QStringLiteral("%1 on profile %2 (%3)").arg(card, profile,
                handsFree.isEmpty() ? QStringLiteral("no hands-free profile") : handsFree.join(QStringLiteral(", ")));
        card.clear();
        profile.clear();
        handsFree.clear();
    };
    for (const QString &raw : output.split(QLatin1Char('\n'))) {
        const QString l = raw.trimmed();
        const QStringList c = l.split(QLatin1Char('\t'));
        if (l.startsWith(QLatin1Char('@'))) {
            section = l;
        } else if (l.startsWith(QLatin1String("MainPID="))) {
            pid = l.mid(8);
        } else if (l.startsWith(QLatin1String("NRestarts="))) {
            restarts = l.mid(10);
        } else if (section == QLatin1String("@sinks") && c.size() >= 5) {
            sinks.insert(c.at(0), c.at(1));
            if (c.last() == QLatin1String("RUNNING"))
                running << c.at(1);
        } else if (section == QLatin1String("@inputs") && c.size() >= 2) {
            streams << QStringLiteral("#%1 on %2").arg(c.at(0), sinks.value(c.at(1), c.at(1)));
        } else if (section == QLatin1String("@cards")) {
            if (l.startsWith(QLatin1String("Card #")))
                closeCard();
            else if (l.startsWith(QLatin1String("Name: ")))
                card = l.mid(6);
            else if (l.startsWith(QLatin1String("Active Profile: ")))
                profile = l.mid(16);
            else if ((l.startsWith(QLatin1String("headset")) || l.startsWith(QLatin1String("handsfree")))
                     && l.contains(QLatin1String("available: ")))
                handsFree << l.section(QLatin1Char(':'), 0, 0)
                        + (l.contains(QLatin1String("available: yes")) ? QStringLiteral(" available")
                                                                       : QStringLiteral(" unavailable"));
        }
    }
    closeCard();
    const QString none = QStringLiteral("none");
    report(&m_pulse, QStringLiteral("PulseAudio pid %1, %2 restarts, %3; Bluetooth card: %4")
           .arg(pid.isEmpty() ? QStringLiteral("?") : pid, restarts.isEmpty() ? QStringLiteral("?") : restarts,
                sinks.isEmpty() ? QStringLiteral("NOT ANSWERING") : QStringLiteral("answering"),
                cards.isEmpty() ? none : cards.join(QStringLiteral("; "))));
    report(&m_streams, QStringLiteral("streams: %1; running sinks: %2")
           .arg(streams.isEmpty() ? none : streams.join(QStringLiteral(", ")),
                running.isEmpty() ? none : running.join(QStringLiteral(", "))));
}

void CallAudioLog::readRoute()
{
    // Output and input device in use, and the routing overrides. The phone's
    // call screen turns "bluetooth_override" on to take a call off Bluetooth.
    const QString service = QStringLiteral("org.nemomobile.Route.Manager");
    const QDBusMessage m = QDBusMessage::createMethodCall(
        service, QStringLiteral("/org/nemomobile/Route/Manager"), service, QStringLiteral("GetAll"));
    auto *w = new QDBusPendingCallWatcher(QDBusConnection::systemBus().asyncCall(m, 3000), this);
    connect(w, &QDBusPendingCallWatcher::finished, this, [this, w] {
        w->deleteLater();
        const QDBusMessage r = w->reply();
        const QVariantList a = r.arguments();
        if (r.type() != QDBusMessage::ReplyMessage || a.size() < 5) {
            report(&m_route, QStringLiteral("route unknown (%1)").arg(r.errorName()));
            return;
        }
        QStringList on;
        const QDBusArgument features = a.at(4).value<QDBusArgument>();
        features.beginArray();
        while (!features.atEnd()) {
            QString name;
            uint allowed = 0, enabled = 0;
            features.beginStructure();
            features >> name >> allowed >> enabled;
            features.endStructure();
            if (enabled)
                on << name;
        }
        features.endArray();
        report(&m_route, QStringLiteral("route %1 / %2, overrides: %3")
               .arg(a.at(0).toString(), a.at(2).toString(),
                    on.isEmpty() ? QStringLiteral("none") : on.join(QStringLiteral(", "))));
    });
}

void CallAudioLog::readBluez()
{
    const QDBusMessage m = QDBusMessage::createMethodCall(
        QStringLiteral("org.bluez"), QStringLiteral("/"),
        QStringLiteral("org.freedesktop.DBus.ObjectManager"), QStringLiteral("GetManagedObjects"));
    auto *w = new QDBusPendingCallWatcher(QDBusConnection::systemBus().asyncCall(m, 3000), this);
    connect(w, &QDBusPendingCallWatcher::finished, this, [this, w] {
        w->deleteLater();
        const QDBusMessage r = w->reply();
        if (r.type() != QDBusMessage::ReplyMessage || r.arguments().isEmpty()) {
            report(&m_bluez, QStringLiteral("BlueZ unknown (%1)").arg(r.errorName()));
            return;
        }
        QMap<QDBusObjectPath, QMap<QString, QVariantMap>> objects;
        r.arguments().first().value<QDBusArgument>() >> objects;
        QStringList devices, transports;
        for (auto it = objects.constBegin(); it != objects.constEnd(); ++it) {
            const QString path = it.key().path();
            if (it.value().value(QStringLiteral("org.bluez.Device1")).value(QStringLiteral("Connected")).toBool())
                devices << path.section(QLatin1Char('/'), -1);
            const QVariantMap t = it.value().value(QStringLiteral("org.bluez.MediaTransport1"));
            if (!t.isEmpty())
                transports << QStringLiteral("%1 %2").arg(path.section(QLatin1Char('/'), 4),
                                                          t.value(QStringLiteral("State")).toString());
        }
        report(&m_bluez, QStringLiteral("Bluetooth connected: %1; music transports: %2")
               .arg(devices.isEmpty() ? QStringLiteral("none") : devices.join(QStringLiteral(", ")),
                    transports.isEmpty() ? QStringLiteral("none") : transports.join(QStringLiteral(", "))));
    });
}
