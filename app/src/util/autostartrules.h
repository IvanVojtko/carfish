#pragma once

#include <QSettings>
#include <QString>
#include <QStringList>

// Automatic start rules, shared by the app (settings page) and
// carfish-autostartd (which acts on them). Both use the app's settings file.
//
//   usbAutoStart            bool: start wired Android Auto on a USB plug
//   btCars/<AA_BB_CC_..>    "wireless" | "off": what a Bluetooth device's
//                           connection does. No entry: wireless if the device
//                           advertises Android Auto, else off.
namespace autostart {

inline const QString &kWireless() { static const QString s = QStringLiteral("wireless"); return s; }
inline const QString &kOff() { static const QString s = QStringLiteral("off"); return s; }

// The Android Auto wireless service UUID (and the byte-reversed form some
// stacks report).
inline bool isAndroidAutoUuid(const QString &u)
{
    return u.compare(QLatin1String("4de17a00-52cb-11e6-bdf4-0800200c9a66"), Qt::CaseInsensitive) == 0
        || u.compare(QLatin1String("669a0c20-0008-f4bd-e611-cb52007ae14d"), Qt::CaseInsensitive) == 0;
}

inline bool advertisesAndroidAuto(const QStringList &uuids)
{
    for (const QString &u : uuids)
        if (isAndroidAutoUuid(u))
            return true;
    return false;
}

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

// Why a paired device clearly isn't a car, from its Bluetooth Class of Device,
// or "" when it may be one (car audio, hands-free, or unknown class).
inline QString notACarReason(quint32 cls)
{
    if (cls == 0)
        return QString();
    const quint32 major = (cls >> 8) & 0x1f;
    const quint32 minor = (cls >> 2) & 0x3f;
    switch (major) {
    case 1: return QStringLiteral("computer");
    case 2: return QStringLiteral("phone");
    case 5: return QStringLiteral("keyboard/mouse");
    case 6: return QStringLiteral("printer/camera");
    case 7: return QStringLiteral("wearable");
    case 8: return QStringLiteral("toy");
    case 9: return QStringLiteral("health device");
    case 4: // audio/video: keep hands-free (2) and car audio (8)
        switch (minor) {
        case 1: return QStringLiteral("headset");
        case 5: return QStringLiteral("loudspeaker");
        case 6: return QStringLiteral("headphones");
        case 7: return QStringLiteral("portable audio");
        case 12: case 13: case 14: case 15: case 16: return QStringLiteral("video device");
        default: return QString();
        }
    default:
        return QString();
    }
}

} // namespace autostart
