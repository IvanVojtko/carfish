#include "phonestatus.h"

#include <QDBusArgument>
#include <QDBusObjectPath>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusServiceWatcher>
#include <QDBusVariant>

namespace {
const QString kOfono = QStringLiteral("org.ofono");
const QString kManager = QStringLiteral("org.ofono.Manager");
const QString kModem = QStringLiteral("org.ofono.Modem");
const QString kSim = QStringLiteral("org.ofono.SimManager");
const QString kNetwork = QStringLiteral("org.ofono.NetworkRegistration");
const QString kPropertyChanged = QStringLiteral("PropertyChanged");

const QString kMce = QStringLiteral("com.nokia.mce");
const QString kMceRequestPath = QStringLiteral("/com/nokia/mce/request");
const QString kMceRequest = QStringLiteral("com.nokia.mce.request");
const QString kMceSignalPath = QStringLiteral("/com/nokia/mce/signal");
const QString kMceSignal = QStringLiteral("com.nokia.mce.signal");

const int kTimeoutMs = 5000;

// The slot number in "/ril_1"; oFono counts from 0. 0 = the path has none.
int slotOf(const QString &path)
{
    int digits = 0;
    while (digits < path.size() && path.at(path.size() - 1 - digits).isDigit())
        ++digits;
    return digits ? path.rightRef(digits).toInt() + 1 : 0;
}
}

PhoneStatus::PhoneStatus(const QDBusConnection &bus, QObject *parent)
    : QObject(parent)
    , m_bus(bus)
{
    // An empty path: the signals of every modem, whichever come and go.
    m_bus.connect(kOfono, QString(), kManager, QStringLiteral("ModemAdded"), this,
                  SLOT(onModemAdded(QDBusMessage)));
    m_bus.connect(kOfono, QString(), kManager, QStringLiteral("ModemRemoved"), this,
                  SLOT(onModemRemoved(QDBusMessage)));
    m_bus.connect(kOfono, QString(), kModem, kPropertyChanged, this,
                  SLOT(onModemProperty(QDBusMessage)));
    m_bus.connect(kOfono, QString(), kSim, kPropertyChanged, this,
                  SLOT(onSimProperty(QDBusMessage)));
    m_bus.connect(kOfono, QString(), kNetwork, kPropertyChanged, this,
                  SLOT(onNetworkProperty(QDBusMessage)));
    m_bus.connect(kMce, kMceSignalPath, kMceSignal, QStringLiteral("battery_level_ind"), this,
                  SLOT(onBatteryLevel(int)));
    m_bus.connect(kMce, kMceSignalPath, kMceSignal, QStringLiteral("charger_state_ind"), this,
                  SLOT(onChargerState(QString)));

    // Either service can restart under us.
    auto *watcher = new QDBusServiceWatcher(this);
    watcher->setConnection(m_bus);
    watcher->setWatchMode(QDBusServiceWatcher::WatchForOwnerChange);
    watcher->addWatchedService(kOfono);
    watcher->addWatchedService(kMce);
    connect(watcher, &QDBusServiceWatcher::serviceOwnerChanged, this,
            [this](const QString &service, const QString &, const QString &owner) {
        if (service == kOfono) {
            m_modems.clear();
            publish();
            if (!owner.isEmpty())
                loadModems();
        } else if (!owner.isEmpty()) {
            loadBattery();
        }
    });

    loadModems();
    loadBattery();
}

int PhoneStatus::barsFor(int strength)
{
    return (qBound(0, strength, 100) + 19) / 20;
}

void PhoneStatus::loadModems()
{
    const QDBusMessage call = QDBusMessage::createMethodCall(kOfono, QStringLiteral("/"), kManager,
                                                             QStringLiteral("GetModems"));
    auto *w = new QDBusPendingCallWatcher(m_bus.asyncCall(call, kTimeoutMs), this);
    connect(w, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        const QDBusMessage reply = w->reply();
        if (reply.type() != QDBusMessage::ReplyMessage || reply.signature() != QLatin1String("a(oa{sv})"))
            return;
        const QDBusArgument list = reply.arguments().constFirst().value<QDBusArgument>();
        list.beginArray();
        while (!list.atEnd()) {
            QDBusObjectPath path;
            QVariantMap properties;
            list.beginStructure();
            list >> path >> properties;
            list.endStructure();
            applyModem(path.path(), properties);
        }
        list.endArray();
        publish();
    });
}

void PhoneStatus::loadBattery()
{
    auto ask = [this](const QString &method) {
        return new QDBusPendingCallWatcher(
            m_bus.asyncCall(QDBusMessage::createMethodCall(kMce, kMceRequestPath, kMceRequest, method),
                            kTimeoutMs), this);
    };
    connect(ask(QStringLiteral("get_battery_level")), &QDBusPendingCallWatcher::finished, this,
            [this](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        const QDBusPendingReply<int> reply = *w;
        if (!reply.isError())
            onBatteryLevel(reply.value());
    });
    connect(ask(QStringLiteral("get_charger_state")), &QDBusPendingCallWatcher::finished, this,
            [this](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        const QDBusPendingReply<QString> reply = *w;
        if (!reply.isError())
            onChargerState(reply.value());
    });
}

void PhoneStatus::applyModem(const QString &path, const QVariantMap &properties)
{
    m_modems[path].online = properties.value(QStringLiteral("Online")).toBool();
    setInterfaces(path, properties.value(QStringLiteral("Interfaces")).toStringList());
}

// A modem's interfaces come and go: no NetworkRegistration in flight mode or
// behind a PIN, no SimManager while the modem starts.
void PhoneStatus::setInterfaces(const QString &path, const QStringList &interfaces)
{
    Modem &modem = m_modems[path];
    const QStringList before = modem.interfaces;
    modem.interfaces = interfaces;
    if (!interfaces.contains(kSim))
        modem.present = false;
    else if (!before.contains(kSim))
        readInterface(path, kSim);
    if (!interfaces.contains(kNetwork)) {
        modem.status.clear();
        modem.strength = 0;
    } else if (!before.contains(kNetwork)) {
        readInterface(path, kNetwork);
    }
}

void PhoneStatus::readInterface(const QString &path, const QString &interface)
{
    const QDBusMessage call = QDBusMessage::createMethodCall(kOfono, path, interface,
                                                             QStringLiteral("GetProperties"));
    auto *w = new QDBusPendingCallWatcher(m_bus.asyncCall(call, kTimeoutMs), this);
    connect(w, &QDBusPendingCallWatcher::finished, this,
            [this, path, interface](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        const QDBusPendingReply<QVariantMap> reply = *w;
        // Gone again while we asked?
        if (reply.isError() || !m_modems.value(path).interfaces.contains(interface))
            return;
        const QVariantMap properties = reply.value();
        for (auto it = properties.cbegin(); it != properties.cend(); ++it)
            applyProperty(path, interface, it.key(), it.value());
        publish();
    });
}

void PhoneStatus::applyProperty(const QString &path, const QString &interface, const QString &name,
                                const QVariant &value)
{
    const auto it = m_modems.find(path);
    if (it == m_modems.end())
        return;
    if (interface == kModem) {
        if (name == QLatin1String("Online"))
            it->online = value.toBool();
        else if (name == QLatin1String("Interfaces"))
            setInterfaces(path, value.toStringList());
    } else if (interface == kSim) {
        if (name == QLatin1String("Present"))
            it->present = value.toBool();
    } else if (interface == kNetwork) {
        if (name == QLatin1String("Status"))
            it->status = value.toString();
        else if (name == QLatin1String("Strength"))
            it->strength = value.toInt();
    }
}

void PhoneStatus::onModemAdded(const QDBusMessage &message)
{
    if (message.signature() != QLatin1String("oa{sv}"))
        return;
    applyModem(message.arguments().at(0).value<QDBusObjectPath>().path(),
               qdbus_cast<QVariantMap>(message.arguments().at(1)));
    publish();
}

void PhoneStatus::onModemRemoved(const QDBusMessage &message)
{
    if (message.signature() != QLatin1String("o"))
        return;
    m_modems.remove(message.arguments().at(0).value<QDBusObjectPath>().path());
    publish();
}

void PhoneStatus::onModemProperty(const QDBusMessage &message)
{
    if (message.signature() != QLatin1String("sv"))
        return;
    applyProperty(message.path(), message.interface(), message.arguments().at(0).toString(),
                  message.arguments().at(1).value<QDBusVariant>().variant());
    publish();
}

void PhoneStatus::onSimProperty(const QDBusMessage &message)
{
    onModemProperty(message);
}

void PhoneStatus::onNetworkProperty(const QDBusMessage &message)
{
    onModemProperty(message);
}

void PhoneStatus::onBatteryLevel(int percent)
{
    // MCE says -1 while it does not know.
    const int battery = percent < 0 ? -1 : qMin(percent, 100);
    if (battery == m_battery)
        return;
    m_battery = battery;
    emit changed();
}

void PhoneStatus::onChargerState(const QString &state)
{
    const bool charging = state == QLatin1String("on");
    if (charging == m_charging)
        return;
    m_charging = charging;
    emit changed();
}

void PhoneStatus::publish()
{
    QVariantList sims;
    for (auto it = m_modems.cbegin(); it != m_modems.cend(); ++it) {
        if (!it->present)
            continue;
        const bool service = it->online && (it->status == QLatin1String("registered")
                                            || it->status == QLatin1String("roaming"));
        QVariantMap sim;
        sim.insert(QStringLiteral("slot"), slotOf(it.key()));
        sim.insert(QStringLiteral("service"), service);
        sim.insert(QStringLiteral("bars"), service ? barsFor(it->strength) : 0);
        sims.append(sim);
    }
    if (sims == m_sims)
        return;
    m_sims = sims;
    emit changed();
}
