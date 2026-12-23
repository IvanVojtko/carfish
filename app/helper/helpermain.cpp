#include "callercheck.h"
#include "contactshelper.h"

#include <carfish/system/callercheck.h>
#include <carfish/system/mirrorlinkgadget.h>
#include <carfish/system/usbgadget.h>
#include <carfish/system/wifihelper.h>

#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusError>
#include <QDBusMessage>
#include <QDebug>
#include <QProcess>
#include <QRegularExpression>

// carfish-helper: a small privileged system service. It runs as root (via
// systemd) so it can drive connman, the USB gadget and read the (privileged)
// contacts DB on a stock Sailfish OS, and exposes org.carfish.Helper1
// (WiFi/routing), org.carfish.Usb1 (wired AA gadget switch),
// org.carfish.MirrorLink1 (MirrorLink's USB network) and org.carfish.Contacts1
// on the system bus for the unprivileged app.
static const char *kServiceName = "org.carfish.Helper";
static const char *kObjectPath = "/org/carfish/Helper";
static const char *kUsbObjectPath = "/org/carfish/Usb";
static const char *kMirrorLinkObjectPath = "/org/carfish/MirrorLink";
static const char *kContactsObjectPath = "/org/carfish/Contacts";

// Sailfish's firewall (connman) drops incoming traffic below port 1024, so
// the car's DHCP requests to the phone's MirrorLink DHCP server (UDP 67)
// never arrive and the car never joins the USB network. Let them in on that
// interface only; everything else MirrorLink uses is above 1024. The rule is
// left in place (it names the gadget's interface, which exists only while
// MirrorLink runs) and goes with the next reboot or firewall reload.
static void allowMirrorLinkDhcp(carfish::MirrorLinkGadget *gadget, const QString &interface)
{
    static const QRegularExpression safe(QStringLiteral("^[A-Za-z0-9_.-]{1,15}$"));
    if (!safe.match(interface).hasMatch())
        return;
    const QStringList rule = { QStringLiteral("INPUT"), QStringLiteral("-i"), interface,
                               QStringLiteral("-p"), QStringLiteral("udp"), QStringLiteral("--dport"),
                               QStringLiteral("67"), QStringLiteral("-j"), QStringLiteral("ACCEPT") };
    if (QProcess::execute(QStringLiteral("iptables"), QStringList{ QStringLiteral("-C") } + rule) == 0)
        return; // already there
    const int rc = QProcess::execute(QStringLiteral("iptables"), QStringList{ QStringLiteral("-I") } + rule);
    emit gadget->log(rc == 0 ? QStringLiteral("firewall: DHCP requests from the car allowed on %1").arg(interface)
                             : QStringLiteral("firewall: could not allow DHCP on %1 (iptables %2); "
                                              "the car may not get an address").arg(interface).arg(rc));
}

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);

    // For every method of the library's interfaces below; the contacts one
    // asks the same question itself.
    carfish::setCallerCheck([](const QDBusConnection &bus, const QDBusMessage &call, QString *who) {
        uint owner = 0;
        return deviceUser(&owner, nullptr) && callerIsCarfish(bus, call.service(), owner, who);
    });

    carfish::WifiHelper helper;
    new carfish::WifiHelperAdaptor(&helper); // parented to helper; exports org.carfish.Helper1

    carfish::UsbGadget usb;
    new carfish::UsbGadgetAdaptor(&usb); // parented to usb; exports org.carfish.Usb1

    // Same process as `usb` on purpose: the two share the one-gadget-at-a-time
    // claim, and Usb1 stays quiet about "cable plugged" while MirrorLink holds
    // the USB.
    carfish::MirrorLinkGadget mirrorLink;
    // Connected before the adaptor relays Ready to the app, so it runs first.
    QObject::connect(&mirrorLink, &carfish::MirrorLinkGadget::ready, &mirrorLink,
                     [&mirrorLink](const QString &interface, const QString &) {
                         allowMirrorLinkDhcp(&mirrorLink, interface);
                     });
    new carfish::MirrorLinkGadgetAdaptor(&mirrorLink); // exports org.carfish.MirrorLink1

    ContactsHelper contacts;
    new ContactsAdaptor(&contacts); // parented to contacts; exports org.carfish.Contacts1

    QDBusConnection bus = QDBusConnection::systemBus();
    if (!bus.registerObject(QString::fromLatin1(kObjectPath), &helper)) {
        qWarning() << "carfish-helper: cannot export object:" << bus.lastError().message();
        return 1;
    }
    if (!bus.registerObject(QString::fromLatin1(kUsbObjectPath), &usb)) {
        qWarning() << "carfish-helper: cannot export USB object:" << bus.lastError().message();
        return 1;
    }
    if (!bus.registerObject(QString::fromLatin1(kMirrorLinkObjectPath), &mirrorLink)) {
        qWarning() << "carfish-helper: cannot export MirrorLink object:" << bus.lastError().message();
        return 1;
    }
    if (!bus.registerObject(QString::fromLatin1(kContactsObjectPath), &contacts)) {
        qWarning() << "carfish-helper: cannot export Contacts object:" << bus.lastError().message();
        return 1;
    }
    if (!bus.registerService(QString::fromLatin1(kServiceName))) {
        qWarning() << "carfish-helper: cannot own" << kServiceName << ":" << bus.lastError().message();
        return 1;
    }
    qInfo() << "carfish-helper: ready on" << kServiceName;
    return app.exec();
}
