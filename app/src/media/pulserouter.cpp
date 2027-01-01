#include "pulserouter.h"

#include <QDBusArgument>
#include <QDBusVariant>
#include <QLoggingCategory>
#include <QMap>
#include <QVariant>

Q_LOGGING_CATEGORY(lcRouter, "aap.audio.router")

static const char kConnName[] = "carfish-pulseaudio";
static const char kCorePath[] = "/org/pulseaudio/core1";
static const char kCore[] = "org.PulseAudio.Core1";
static const char kStream[] = "org.PulseAudio.Core1.Stream";
static const int kTimeoutMs = 500; // an answer normally takes about a millisecond

QDBusConnection pulseBus()
{
    {
        QDBusConnection existing(QString::fromLatin1(kConnName));
        if (existing.isConnected())
            return existing;
    }
    // Gone (PulseAudio restarted) or never made: connect afresh. The server is
    // a peer socket whose address is published on the session bus.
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

static QVariant busProperty(const QString &path, const char *iface, const char *name)
{
    QDBusMessage call = QDBusMessage::createMethodCall(
        QString(), path, QStringLiteral("org.freedesktop.DBus.Properties"), QStringLiteral("Get"));
    call << QString::fromLatin1(iface) << QString::fromLatin1(name);
    const QDBusMessage reply = pulseBus().call(call, QDBus::Block, kTimeoutMs);
    if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty())
        return QVariant();
    return reply.arguments().first().value<QDBusVariant>().variant();
}

static QString objectByName(const char *method, const QString &name)
{
    QDBusMessage call = QDBusMessage::createMethodCall(QString(), QString::fromLatin1(kCorePath),
                                                       QString::fromLatin1(kCore), QString::fromLatin1(method));
    call << name;
    const QDBusMessage reply = pulseBus().call(call, QDBus::Block, kTimeoutMs);
    if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty())
        return QString();
    return reply.arguments().first().value<QDBusObjectPath>().path();
}

static QMap<QString, QString> streamProperties(const QString &stream)
{
    QMap<QString, QString> out;
    const QVariant v = busProperty(stream, kStream, "PropertyList");
    if (!v.canConvert<QDBusArgument>())
        return out;
    const auto raw = qdbus_cast<QMap<QString, QByteArray>>(v.value<QDBusArgument>());
    for (auto it = raw.constBegin(); it != raw.constEnd(); ++it)
        out.insert(it.key(), QString::fromUtf8(it.value().constData())); // values end in a NUL
    return out;
}

static QString deviceOf(const QString &stream)
{
    return busProperty(stream, kStream, "Device").value<QDBusObjectPath>().path();
}

static bool moveStream(const QString &stream, const QString &device)
{
    QDBusMessage call = QDBusMessage::createMethodCall(QString(), stream, QString::fromLatin1(kStream),
                                                       QStringLiteral("Move"));
    call << QVariant::fromValue(QDBusObjectPath(device));
    return pulseBus().call(call, QDBus::Block, kTimeoutMs).type() == QDBusMessage::ReplyMessage;
}

// Music, video and games. "othermedia" is where the phone's policy puts an app
// it has no rule for. Ringtones, alarms and calls have groups of their own.
static bool isPlayer(const QMap<QString, QString> &props)
{
    const QString group = props.value(QStringLiteral("policy.group"));
    const QString role = props.value(QStringLiteral("media.role"));
    return group == QLatin1String("player") || group == QLatin1String("game") || group == QLatin1String("othermedia")
        || role == QLatin1String("music") || role == QLatin1String("video") || role == QLatin1String("game");
}

bool PulseRouter::start(const QString &sink, const QString &recordClient)
{
    stop();
    if (!pulseBus().isConnected())
        return false;
    m_sink = objectByName("GetSinkByName", sink);
    m_monitor = objectByName("GetSourceByName", sink + QStringLiteral(".monitor"));
    if (m_sink.isEmpty() || m_monitor.isEmpty())
        return false;
    m_recordClient = recordClient;
    m_active = true;
    listen(true);
    return true;
}

void PulseRouter::stop()
{
    if (!m_active)
        return;
    m_active = m_taking = false;
    listen(false);
    m_taken.clear();
    m_record.clear();
    m_backMoves = 0;
}

void PulseRouter::listen(bool on)
{
    struct { const char *iface, *name, *slot; } const signalList[] = {
        {kCore, "NewPlaybackStream", SLOT(onNewPlayback(QDBusObjectPath))},
        {kCore, "PlaybackStreamRemoved", SLOT(onPlaybackRemoved(QDBusObjectPath))},
        {kCore, "NewRecordStream", SLOT(onNewRecord(QDBusObjectPath))},
        {kStream, "DeviceUpdated", SLOT(onDeviceUpdated(QDBusMessage))},
    };
    QDBusConnection bus = pulseBus();
    for (const auto &s : signalList) {
        const QString iface = QString::fromLatin1(s.iface), name = QString::fromLatin1(s.name);
        QDBusMessage call = QDBusMessage::createMethodCall(
            QString(), QString::fromLatin1(kCorePath), QString::fromLatin1(kCore),
            on ? QStringLiteral("ListenForSignal") : QStringLiteral("StopListeningForSignal"));
        call << QString(iface + QLatin1Char('.') + name);
        if (on) {
            call << QVariant::fromValue(QList<QDBusObjectPath>()); // from every object
            if (!bus.connect(QString(), QString(), iface, name, this, s.slot))
                qCWarning(lcRouter) << "cannot follow" << name;
        } else {
            bus.disconnect(QString(), QString(), iface, name, this, s.slot);
        }
        bus.call(call, QDBus::Block, kTimeoutMs);
    }
}

void PulseRouter::takePlayers()
{
    if (!m_active)
        return;
    m_taking = true;
    const QVariant v = busProperty(QString::fromLatin1(kCorePath), kCore, "PlaybackStreams");
    if (!v.canConvert<QDBusArgument>())
        return;
    for (const QDBusObjectPath &p : qdbus_cast<QList<QDBusObjectPath>>(v.value<QDBusArgument>()))
        take(p.path());
}

bool PulseRouter::take(const QString &stream)
{
    const QMap<QString, QString> props = streamProperties(stream);
    if (!isPlayer(props))
        return false;
    const QString from = deviceOf(stream);
    if (from != m_sink) {
        if (!moveStream(stream, m_sink))
            return false;
        qCInfo(lcRouter) << "took" << props.value(QStringLiteral("application.name")) << stream << "from" << from;
    }
    if (!m_taken.contains(stream))
        m_taken.insert(stream, from == m_sink ? QString() : from);
    emit playerTaken();
    return true;
}

void PulseRouter::giveBack()
{
    m_taking = false; // or onDeviceUpdated() would fetch them again
    for (auto it = m_taken.constBegin(); it != m_taken.constEnd(); ++it)
        if (!it.value().isEmpty())
            moveStream(it.key(), it.value());
    m_taken.clear();
}

void PulseRouter::onNewPlayback(const QDBusObjectPath &stream)
{
    if (m_active && m_taking)
        take(stream.path());
}

void PulseRouter::onPlaybackRemoved(const QDBusObjectPath &stream)
{
    m_taken.remove(stream.path());
}

void PulseRouter::onNewRecord(const QDBusObjectPath &stream)
{
    if (!m_active
        || streamProperties(stream.path()).value(QStringLiteral("application.name")) != m_recordClient)
        return;
    m_record = stream.path();
    // droid opens every record stream on the microphone.
    emit recordOnMonitor(deviceOf(m_record) == m_monitor || moveStream(m_record, m_monitor));
}

// The phone's audio policy moves streams too, when its routing changes (a car's
// Bluetooth or USB coming and going, as at every connect).
void PulseRouter::onDeviceUpdated(const QDBusMessage &message)
{
    if (!m_active || message.arguments().isEmpty())
        return;
    const QString stream = message.path();
    const QString device = message.arguments().first().value<QDBusObjectPath>().path();
    if (stream == m_record) {
        if (device == m_monitor) {
            emit recordOnMonitor(true);
            return;
        }
        emit recordOnMonitor(false);
        if (mayMoveBack())
            moveStream(stream, m_monitor);
    } else if (m_taking && m_taken.contains(stream) && device != m_sink && mayMoveBack()) {
        qCInfo(lcRouter) << "the phone moved" << stream << "to" << device << "- taking it back";
        moveStream(stream, m_sink);
    }
}

// Against something that keeps moving a stream away, leave it to AudioSource's
// slower checks rather than spin.
bool PulseRouter::mayMoveBack()
{
    if (!m_backSince.isValid() || m_backSince.elapsed() > 2000) {
        m_backSince.start();
        m_backMoves = 0;
    }
    return ++m_backMoves <= 8;
}
