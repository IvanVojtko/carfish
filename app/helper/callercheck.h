#pragma once

#include <QString>

class QDBusConnection;

// Who may use carfish-helper. It runs as root, so what it does (switch the
// phone's USB, join a WiFi network and move the default route, read the
// address book) is for the Carfish app of the phone's owner, and for root.
// The bus policy (config/carfish-helper-dbus.conf) already keeps other users
// out; every app on a Sailfish phone runs as the same user, though, so the
// caller's executable is looked at as well. That is a hurdle and not a wall:
// a process of the same user can make /usr/bin/carfish run code of its own.
//
// `sender` is the caller's unique bus name; `what` gets what was found, for
// the log.
bool callerIsCarfish(const QDBusConnection &bus, const QString &sender, uint ownerUid, QString *what);

// The user Carfish belongs to ("defaultuser"); false when there is none.
bool deviceUser(uint *uid, QString *home);
