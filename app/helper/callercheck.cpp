#include "callercheck.h"

#include <QByteArray>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusReply>
#include <QList>

#include <cstdio>
#include <cstdlib>
#include <pwd.h>
#include <unistd.h>

static const char *kCarfishExe = "/usr/bin/carfish";

bool deviceUser(uint *uid, QString *home)
{
    const struct passwd *pw = getpwnam("defaultuser");
    if (!pw)
        return false;
    if (uid)
        *uid = pw->pw_uid;
    if (home)
        *home = QString::fromLocal8Bit(pw->pw_dir);
    return true;
}

// Whether the process runs the Carfish binary: its executable is
// /usr/bin/carfish, or it is an app-launcher booster (how the home screen
// starts apps: the booster process loads the app binary as code) with
// /usr/bin/carfish mapped executable.
static bool runsCarfish(uint pid, QString *what)
{
    const QByteArray proc = QByteArrayLiteral("/proc/") + QByteArray::number(pid);
    char buf[512];
    const ssize_t n = ::readlink((proc + "/exe").constData(), buf, sizeof buf - 1);
    QByteArray exe = n > 0 ? QByteArray(buf, int(n)) : QByteArray();
    if (exe.endsWith(" (deleted)")) // the binary was replaced by an update
        exe.chop(10);
    *what = exe.isEmpty() ? QStringLiteral("unknown program") : QString::fromLocal8Bit(exe);
    if (exe == kCarfishExe)
        return true;
    if (!exe.startsWith("/usr/libexec/mapplauncherd/"))
        return false;
    // Read with stdio: /proc files report size 0, so QFile::atEnd() is true
    // before anything is read and a `while (!atEnd())` loop never ran. That
    // refused every booster-launched Carfish, i.e. every car session, so the
    // recent calls showed bare numbers.
    FILE *maps = ::fopen((proc + "/maps").constData(), "re");
    if (!maps)
        return false;
    bool found = false;
    char *raw = nullptr;
    size_t cap = 0;
    // "addr perms offset dev inode path"
    while (!found && ::getline(&raw, &cap, maps) > 0) {
        const QByteArray line = QByteArray(raw).trimmed();
        const QList<QByteArray> f = line.split(' ');
        found = f.size() >= 2 && f.at(1).contains('x')
                && (line.endsWith(QByteArray(" ") + kCarfishExe)
                    || line.endsWith(QByteArray(" ") + kCarfishExe + " (deleted)"));
    }
    ::free(raw);
    ::fclose(maps);
    return found;
}

bool callerIsCarfish(const QDBusConnection &bus, const QString &sender, uint ownerUid, QString *what)
{
    *what = QStringLiteral("unknown caller");
    QDBusConnectionInterface *iface = bus.interface();
    if (!iface || sender.isEmpty())
        return false;
    const QDBusReply<uint> uid = iface->serviceUid(sender);
    const QDBusReply<uint> pid = iface->servicePid(sender);
    if (!uid.isValid() || !pid.isValid())
        return false;
    if (uid.value() == 0) {
        *what = QStringLiteral("root");
        return true;
    }
    const bool program = runsCarfish(pid.value(), what);
    if (uid.value() != ownerUid) {
        *what += QStringLiteral(" of user %1").arg(uid.value());
        return false;
    }
    return program;
}
