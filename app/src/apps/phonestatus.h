#pragma once

#include <QDBusConnection>
#include <QDBusMessage>
#include <QMap>
#include <QObject>
#include <QStringList>
#include <QVariantList>

// The phone's mobile signal and battery for the car UI, which shows them under
// the clock (context property "phoneStatus").
//
//   - signal  : oFono (org.ofono on the system bus), one modem per SIM slot
//   - battery : MCE (com.nokia.mce on the system bus)
//
// Both are followed by their change signals, nothing is polled, and changed()
// only fires when something on the screen would look different: every change
// costs the car's video stream a frame.
class PhoneStatus : public QObject
{
    Q_OBJECT
    // One entry per SIM card in the phone, in slot order:
    // { slot: 1.., service: bool, bars: 0..5 }. An empty slot has none.
    Q_PROPERTY(QVariantList sims READ sims NOTIFY changed)
    Q_PROPERTY(int battery READ battery NOTIFY changed)      // %, -1 = not known
    Q_PROPERTY(bool charging READ charging NOTIFY changed)
public:
    explicit PhoneStatus(const QDBusConnection &bus = QDBusConnection::systemBus(),
                         QObject *parent = nullptr);

    QVariantList sims() const { return m_sims; }
    int battery() const { return m_battery; }
    bool charging() const { return m_charging; }

    // Sailfish's own rule for its status bar, so that both show the same.
    static int barsFor(int strength);

signals:
    void changed();

private slots:
    void onModemAdded(const QDBusMessage &message);
    void onModemRemoved(const QDBusMessage &message);
    void onModemProperty(const QDBusMessage &message);
    void onSimProperty(const QDBusMessage &message);
    void onNetworkProperty(const QDBusMessage &message);
    void onBatteryLevel(int percent);
    void onChargerState(const QString &state);

private:
    struct Modem {
        bool online = false;
        bool present = false;    // a SIM card is in the slot
        QString status;          // oFono's: registered, roaming, searching...
        int strength = 0;        // 0..100
        QStringList interfaces;
    };

    void loadModems();
    void loadBattery();
    void setInterfaces(const QString &path, const QStringList &interfaces);
    void readInterface(const QString &path, const QString &interface);
    void applyModem(const QString &path, const QVariantMap &properties);
    void applyProperty(const QString &path, const QString &interface, const QString &name,
                       const QVariant &value);
    void publish();

    QDBusConnection m_bus;
    QMap<QString, Modem> m_modems;   // by object path: /ril_0, /ril_1
    QVariantList m_sims;
    int m_battery = -1;
    bool m_charging = false;
};
