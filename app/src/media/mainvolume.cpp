#include "mainvolume.h"

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusVariant>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLoggingCategory>
#include <QCoreApplication>
#include <QStandardPaths>
#include <QTimer>
#include <QVariant>

Q_LOGGING_CATEGORY(lcVolume, "aap.volume")

static const char kPath[] = "/com/meego/mainvolume2";
static const char kIface[] = "com.Meego.MainVolume2";
static const char kConnName[] = "carfish-pulseaudio";

// PulseAudio's D-Bus server is a peer socket; its address is published on the
// session bus. Empty connection (isConnected() false) when unavailable, e.g. on
// a desktop build without module-dbus-protocol / mainvolume.
static QDBusConnection pulseBus()
{
    {
        QDBusConnection existing(QString::fromLatin1(kConnName));
        if (existing.isConnected())
            return existing;
    }
    // Gone (PulseAudio restarted) or never made: connect afresh.
    QDBusConnection::disconnectFromPeer(QString::fromLatin1(kConnName));
    QDBusMessage call = QDBusMessage::createMethodCall(
        QStringLiteral("org.PulseAudio1"), QStringLiteral("/org/pulseaudio/server_lookup1"),
        QStringLiteral("org.freedesktop.DBus.Properties"), QStringLiteral("Get"));
    call << QStringLiteral("org.PulseAudio.ServerLookup1") << QStringLiteral("Address");
    const QDBusMessage reply = QDBusConnection::sessionBus().call(call, QDBus::Block, 1000);
    QString address;
    if (reply.type() == QDBusMessage::ReplyMessage && !reply.arguments().isEmpty())
        address = reply.arguments().first().value<QDBusVariant>().variant().toString();
    if (address.isEmpty())
        return QDBusConnection(QString::fromLatin1(kConnName)); // not connected
    return QDBusConnection::connectToPeer(address, QString::fromLatin1(kConnName));
}

static bool getUint(QDBusConnection &bus, const char *prop, uint *out)
{
    QDBusMessage call = QDBusMessage::createMethodCall(
        QString(), QString::fromLatin1(kPath), QStringLiteral("org.freedesktop.DBus.Properties"),
        QStringLiteral("Get"));
    call << QString::fromLatin1(kIface) << QString::fromLatin1(prop);
    const QDBusMessage reply = bus.call(call, QDBus::Block, 1000);
    if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty())
        return false;
    bool ok = false;
    *out = reply.arguments().first().value<QDBusVariant>().variant().toUInt(&ok);
    return ok;
}

// StepCount and CurrentStep of the current route; false when unavailable.
static bool readSteps(QDBusConnection &bus, uint *count, uint *step, uint *high = nullptr)
{
    if (!bus.isConnected())
        return false;
    if (!getUint(bus, "StepCount", count) || !getUint(bus, "CurrentStep", step) || *count == 0)
        return false;
    if (high && !getUint(bus, "HighVolumeStep", high))
        *high = 0;
    return true;
}

static bool setStep(QDBusConnection &bus, uint step)
{
    QDBusMessage call = QDBusMessage::createMethodCall(
        QString(), QString::fromLatin1(kPath), QStringLiteral("org.freedesktop.DBus.Properties"),
        QStringLiteral("Set"));
    call << QString::fromLatin1(kIface) << QStringLiteral("CurrentStep")
         << QVariant::fromValue(QDBusVariant(QVariant::fromValue(step)));
    const QDBusMessage reply = bus.call(call, QDBus::Block, 1000);
    return reply.type() == QDBusMessage::ReplyMessage;
}

static QString stateFile()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
            + QStringLiteral("/media-volume");
}

// "<StepCount> <step>" saved by boost(); false when there is none.
static bool readState(uint *count, uint *step)
{
    QFile f(stateFile());
    if (!f.open(QIODevice::ReadOnly))
        return false;
    const QList<QByteArray> parts = f.readAll().trimmed().split(' ');
    if (parts.size() != 2)
        return false;
    bool ok1 = false, ok2 = false;
    *count = parts.at(0).toUInt(&ok1);
    *step = parts.at(1).toUInt(&ok2);
    return ok1 && ok2 && *count > 0 && *step < *count;
}

static void writeState(uint count, uint step)
{
    const QString path = stateFile();
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        f.write(QByteArray::number(count) + ' ' + QByteArray::number(step) + '\n');
}

// Polls for the route a restore is waiting for (see restore()); one for the
// whole app, since the session (and its MainVolume) may be gone by then.
static QTimer *s_pending = nullptr;
static int s_pendingTicks = 0;
static bool tryRestoreLeftover();

// Every 3 s for up to an hour: a long call, a car's Bluetooth going away.
static void startPendingRestore()
{
    if (!QCoreApplication::instance())
        return;
    if (!s_pending) {
        s_pending = new QTimer(QCoreApplication::instance());
        s_pending->setInterval(3000);
        QObject::connect(s_pending, &QTimer::timeout, [] {
            if (tryRestoreLeftover() || ++s_pendingTicks >= 1200)
                s_pending->stop();
        });
    }
    s_pendingTicks = 0;
    s_pending->start();
}

static void stopPendingRestore()
{
    if (s_pending)
        s_pending->stop();
}

void MainVolume::boost()
{
    if (m_boosted)
        return;
    // A restore still waiting for its route: the step on disk is taken over
    // below and given back by this boost's restore().
    stopPendingRestore();
    QDBusConnection bus = pulseBus();
    uint count = 0, step = 0, high = 0;
    if (!readSteps(bus, &count, &step, &high))
        return;
    // A step left on disk is the user's (we crashed while boosted, so the
    // current step is our own maximum): keep that one.
    uint savedCount = 0, savedStep = 0;
    if (readState(&savedCount, &savedStep) && savedCount == count)
        step = savedStep;
    // Stay at or below the hearing-safety step where the route has one
    // (headphones); going over it pops a warning on the phone.
    const uint target = high > 0 ? qMin(high, count - 1) : count - 1;
    m_count = count;
    m_original = step;
    m_target = target;
    m_boosted = true;
    writeState(count, step);
    uint now = 0;
    if (!getUint(bus, "CurrentStep", &now) || now != target)
        setStep(bus, target);
    m_log = QStringLiteral("media volume: holding step %1/%2 for the car (phone was at %3)")
                .arg(target).arg(count - 1).arg(step);
    qCInfo(lcVolume).noquote() << m_log;
}

void MainVolume::reassert()
{
    if (!m_boosted)
        return;
    QDBusConnection bus = pulseBus();
    uint count = 0, step = 0;
    // Another route (e.g. headphones plugged in) has its own step: leave it.
    if (!readSteps(bus, &count, &step) || count != m_count || step == m_target)
        return;
    setStep(bus, m_target);
}

void MainVolume::restore()
{
    if (!m_boosted)
        return;
    m_boosted = false;
    QDBusConnection bus = pulseBus();
    uint count = 0, step = 0;
    if (readSteps(bus, &count, &step) && count == m_count) {
        setStep(bus, m_original);
        m_log = QStringLiteral("media volume: back to step %1/%2").arg(m_original).arg(count - 1);
        QFile::remove(stateFile());
    } else {
        // Another route is current: a phone call (it has its own volume), or
        // the car's Bluetooth just went away. The step can only be set on the
        // current route, so keep it on disk and set it once the route is back;
        // dropping it here left the phone's media volume at the top for good.
        m_log = QStringLiteral("media volume: phone on another route, step %1/%2 is given back when it returns")
                    .arg(m_original).arg(m_count - 1);
        startPendingRestore();
    }
    qCInfo(lcVolume).noquote() << m_log;
}

// The step on disk, set if its route is current. True when nothing is left.
static bool tryRestoreLeftover()
{
    uint savedCount = 0, savedStep = 0;
    if (!readState(&savedCount, &savedStep))
        return true; // nothing to do
    QDBusConnection bus = pulseBus();
    uint count = 0, step = 0;
    if (!readSteps(bus, &count, &step) || count != savedCount)
        return false; // PulseAudio not up yet, or the phone is on another route
    if (step != savedStep) {
        setStep(bus, savedStep);
        qCInfo(lcVolume) << "restored media volume step" << savedStep << "of" << count - 1;
    }
    QFile::remove(stateFile());
    return true;
}

bool MainVolume::restoreLeftover()
{
    if (tryRestoreLeftover())
        return true;
    startPendingRestore(); // and on disk for the next start
    return false;
}
