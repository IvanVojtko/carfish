// carfish-autostartd: starts Android Auto when a car connects.
//
// A small user service (carfish-autostart.service, no UI). It watches
//   - BlueZ on the system bus: a paired device connecting or disconnecting;
//   - carfish-helper (root): a USB cable plugged into / unplugged from a host;
// looks up what the user chose for that car (util/autostartrules.h, in the
// app's settings file) and tells the Carfish app over the session bus
// (org.carfish.App1 CarConnected / CarDisconnected). When the app isn't
// running it is launched with --autostarted and gets the queued events as soon
// as it is on the bus. The app decides the rest (USB wins over wireless,
// closing again when the car leaves).

#include "util/autostartrules.h"

#include <carfish/bluetooth.h>

#include <QCoreApplication>
#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QDBusServiceWatcher>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileSystemWatcher>
#include <QProcess>
#include <QHash>
#include <QSet>
#include <QSettings>
#include <QTextStream>
#include <QTimer>

#include <cstdio>

static const QString kAppService = QStringLiteral("org.carfish.App");
static const QString kAppPath = QStringLiteral("/org/carfish/App");
static const QString kAppIface = QStringLiteral("org.carfish.App1");
static const QString kBluez = QStringLiteral("org.bluez");
static const QString kDevice1 = QStringLiteral("org.bluez.Device1");
static const QString kProps = QStringLiteral("org.freedesktop.DBus.Properties");

class AutoStart : public QObject
{
    Q_OBJECT
public:
    AutoStart()
        : m_settings(QStringLiteral("carfish"), QStringLiteral("carfish"))
    {
        QDBusConnection sys = QDBusConnection::systemBus();
        // Any device's property change (no path filter); Device1/Connected is picked out below.
        sys.connect(kBluez, QString(), kProps, QStringLiteral("PropertiesChanged"), this,
                    SLOT(onBluezProps(QString, QVariantMap, QStringList, QDBusMessage)));
        sys.connect(QStringLiteral("org.carfish.Helper"), QStringLiteral("/org/carfish/Usb"),
                    QStringLiteral("org.carfish.Usb1"), QStringLiteral("CablePlugged"),
                    this, SLOT(onCablePlugged()));
        sys.connect(QStringLiteral("org.carfish.Helper"), QStringLiteral("/org/carfish/Usb"),
                    QStringLiteral("org.carfish.Usb1"), QStringLiteral("CableUnplugged"),
                    this, SLOT(onCableUnplugged()));

        m_appWatch = new QDBusServiceWatcher(kAppService, QDBusConnection::sessionBus(),
                                             QDBusServiceWatcher::WatchForRegistration, this);
        connect(m_appWatch, &QDBusServiceWatcher::serviceRegistered, this, &AutoStart::flush);

        // An update replaces this binary: exit so systemd starts the new one.
        const QString self = QCoreApplication::applicationFilePath();
        if (QFile::exists(self)) {
            auto *w = new QFileSystemWatcher({ self }, this);
            connect(w, &QFileSystemWatcher::fileChanged, this, [] {
                QTimer::singleShot(2000, qApp, &QCoreApplication::quit);
            });
        }

        // A car may already be connected (phone restarted in the car).
        QTimer::singleShot(0, this, &AutoStart::scanConnected);
    }

private slots:
    void onBluezProps(const QString &iface, const QVariantMap &changed, const QStringList &,
                      const QDBusMessage &msg)
    {
        if (iface != kDevice1 || !changed.contains(QStringLiteral("Connected")))
            return;
        if (changed.value(QStringLiteral("Connected")).toBool())
            deviceConnected(msg.path());
        else
            deviceDisconnected(msg.path());
    }

    void onCablePlugged()
    {
        m_settings.sync();
        if (!m_settings.value(QStringLiteral("usbAutoStart"), false).toBool()) {
            log(QStringLiteral("USB cable plugged into a USB host; automatic USB start is off"));
            return;
        }
        log(QStringLiteral("USB cable plugged into a USB host: starting wired Android Auto"));
        deliver(QStringLiteral("CarConnected"), { QStringLiteral("usb"), QString(), QString() });
    }

    void onCableUnplugged()
    {
        deliver(QStringLiteral("CarDisconnected"), { QStringLiteral("usb"), QString() });
    }

    // The app is on the bus: hand it what happened while it was starting.
    void flush()
    {
        m_launching = false;
        const auto queue = m_queue;
        m_queue.clear();
        for (const Event &e : queue)
            if (e.at.elapsed() < 60000)
                call(e.method, e.args);
    }

private:
    struct Event {
        QString method;
        QStringList args;
        QElapsedTimer at;
    };

    void scanConnected()
    {
        QDBusMessage m = QDBusMessage::createMethodCall(kBluez, QStringLiteral("/"),
            QStringLiteral("org.freedesktop.DBus.ObjectManager"), QStringLiteral("GetManagedObjects"));
        const QDBusMessage reply = QDBusConnection::systemBus().call(m, QDBus::Block, 5000);
        if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty())
            return;
        const QDBusArgument arg = reply.arguments().first().value<QDBusArgument>();
        QStringList connected;
        arg.beginMap();
        while (!arg.atEnd()) {
            arg.beginMapEntry();
            QDBusObjectPath path;
            QMap<QString, QVariantMap> ifaces;
            arg >> path >> ifaces;
            arg.endMapEntry();
            if (ifaces.value(kDevice1).value(QStringLiteral("Connected")).toBool())
                connected << path.path();
        }
        arg.endMap();
        for (const QString &p : connected)
            deviceConnected(p);
    }

    void deviceConnected(const QString &path)
    {
        QDBusMessage m = QDBusMessage::createMethodCall(kBluez, path, kProps, QStringLiteral("GetAll"));
        m << kDevice1;
        const QDBusMessage reply = QDBusConnection::systemBus().call(m, QDBus::Block, 3000);
        if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty())
            return;
        const QVariantMap dev = qdbus_cast<QVariantMap>(reply.arguments().first());
        if (!dev.value(QStringLiteral("Paired")).toBool())
            return;
        if (!carfish::notACarReason(dev.value(QStringLiteral("Class")).toUInt()).isEmpty())
            return; // headphones, watches, computers: not worth a log line
        const QString address = dev.value(QStringLiteral("Address")).toString();
        const QString name = dev.value(QStringLiteral("Alias"), dev.value(QStringLiteral("Name"))).toString();
        const bool aa = carfish::advertisesAndroidAuto(dev.value(QStringLiteral("UUIDs")).toStringList());
        m_settings.sync();
        const QString rule = autostart::btRule(m_settings, address, aa);
        if (rule != autostart::kWireless()) {
            // Once per device: Bluetooth LE wearables (no device class, so not
            // filtered above) reconnect every few seconds and flooded the log.
            if (!m_ignoredLogged.contains(path)) {
                m_ignoredLogged.insert(path);
                log(QStringLiteral("%1 connected over Bluetooth; set to do nothing").arg(name));
            }
            return;
        }
        if (m_connected.contains(path))
            return;
        m_connected.insert(path, name);
        log(QStringLiteral("%1 connected over Bluetooth: starting wireless Android Auto").arg(name));
        deliver(QStringLiteral("CarConnected"), { QStringLiteral("wireless"), path, name });
    }

    void deviceDisconnected(const QString &path)
    {
        if (!m_connected.contains(path))
            return; // not a car we started for
        log(QStringLiteral("%1 disconnected Bluetooth").arg(m_connected.take(path)));
        deliver(QStringLiteral("CarDisconnected"), { QStringLiteral("wireless"), path });
    }

    bool appRunning() const
    {
        return QDBusConnection::sessionBus().interface()->isServiceRegistered(kAppService);
    }

    void call(const QString &method, const QStringList &args)
    {
        QDBusMessage m = QDBusMessage::createMethodCall(kAppService, kAppPath, kAppIface, method);
        for (const QString &a : args)
            m << a;
        QDBusConnection::sessionBus().asyncCall(m);
    }

    // To the app now, or once the app has been launched and is on the bus.
    // A disconnect never launches the app: there is nothing to stop.
    void deliver(const QString &method, const QStringList &args)
    {
        if (appRunning()) {
            call(method, args);
            return;
        }
        const bool connect = method == QLatin1String("CarConnected");
        if (!connect && !m_launching)
            return;
        Event e{ method, args, QElapsedTimer() };
        e.at.start();
        m_queue << e;
        if (connect && (!m_launching || m_launchClock.elapsed() > 30000))
            launchApp();
    }

    void launchApp()
    {
        m_launching = true;
        m_launchClock.start();
        QString cmd = QString::fromLocal8Bit(qgetenv("CARFISH_LAUNCH"));
        if (cmd.isEmpty())
            cmd = QStringLiteral("/usr/bin/invoker --type=silica-qt5 --single-instance --no-wait "
                                 "/usr/bin/carfish --autostarted");
        QStringList argv = cmd.split(QLatin1Char(' '), QString::SkipEmptyParts);
        const QString prog = argv.takeFirst();
        if (!QProcess::startDetached(prog, argv))
            log(QStringLiteral("could not launch Carfish (%1)").arg(prog));
    }

    void log(const QString &line)
    {
        fprintf(stderr, "carfish-autostartd: %s\n", qPrintable(line));
        QFile f(QDir::homePath() + QStringLiteral("/carfish.log"));
        const bool fresh = !f.exists();
        if (!f.open(QIODevice::Append | QIODevice::Text))
            return;
        if (fresh)
            f.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner); // as the app does
        QTextStream(&f) << QDateTime::currentDateTime().toString(Qt::ISODate)
                        << " autostart: " << line << '\n';
    }

    QSettings m_settings;
    QHash<QString, QString> m_connected; // BlueZ path -> name of cars we started wireless for
    QSet<QString> m_ignoredLogged;       // devices whose "set to do nothing" was logged
    QList<Event> m_queue;        // events waiting for the app to come up
    bool m_launching = false;
    QElapsedTimer m_launchClock;
    QDBusServiceWatcher *m_appWatch = nullptr;
};

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("carfish-autostartd"));
    AutoStart a;
    return app.exec();
}

#include "autostartd.moc"
