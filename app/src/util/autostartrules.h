#pragma once

#include <QSettings>
#include <QString>
#include <QStringList>

// Automatic start rules, shared by the app (settings page) and
// carfish-autostartd (which acts on them). Both use the app's settings file.
// Whether a device is (or may be) an Android Auto car is decided with
// carfish-lib's <carfish/bluetooth.h>.
//
//   usbAutoStart            bool: start wired Android Auto on a USB plug
//   btCars/<AA_BB_CC_..>    "wireless" | "off": what a Bluetooth device's
//                           connection does. No entry: wireless if the device
//                           advertises Android Auto, else off.
namespace autostart {

inline const QString &kWireless() { static const QString s = QStringLiteral("wireless"); return s; }
inline const QString &kOff() { static const QString s = QStringLiteral("off"); return s; }

inline QString btKey(const QString &address)
{
    QString a = address.toUpper();
    a.replace(QLatin1Char(':'), QLatin1Char('_'));
    return QStringLiteral("btCars/") + a;
}

inline QString btRule(const QSettings &s, const QString &address, bool androidAuto)
{
    const QString v = s.value(btKey(address)).toString();
    if (v == kWireless() || v == kOff())
        return v;
    return androidAuto ? kWireless() : kOff();
}

} // namespace autostart
