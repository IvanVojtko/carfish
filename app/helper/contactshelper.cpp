#include "contactshelper.h"

#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDBusReply>
#include <QDebug>
#include <QSet>
#include <QDir>
#include <QFile>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>

#include <cstdio>
#include <cstdlib>
#include <pwd.h>
#include <unistd.h>

ContactsHelper::ContactsHelper(QObject *parent)
    : QObject(parent)
{
}

static QString contactsDbPath()
{
    QString home = QStringLiteral("/home/defaultuser");
    if (struct passwd *pw = getpwnam("defaultuser"))
        home = QString::fromLocal8Bit(pw->pw_dir);
    return home + QStringLiteral("/.local/share/system/privileged/Contacts/qtcontacts-sqlite/contacts.db");
}

QStringList ContactsHelper::contacts()
{
    QStringList out;
    const QString src = contactsDbPath();
    if (!QFile::exists(src)) {
        qWarning() << "carfish-helper: contacts DB not found at" << src;
        return out;
    }

    // Work on a copy so we never write to the user's real DB (its WAL). Root can
    // read the privileged directory; the copy lands in /tmp (world-readable dir).
    const QString dir = QStringLiteral("/tmp/carfish-contacts");
    QDir().mkpath(dir);
    const QString copy = dir + QStringLiteral("/contacts.db");
    for (const QString &suf : { QString(), QStringLiteral("-wal"), QStringLiteral("-shm") })
        QFile::remove(copy + suf);
    if (!QFile::copy(src, copy)) {
        qWarning() << "carfish-helper: cannot copy contacts DB";
        return out;
    }
    // Copy the WAL too (if any) so recent, un-checkpointed edits are included.
    if (QFile::exists(src + QStringLiteral("-wal")))
        QFile::copy(src + QStringLiteral("-wal"), copy + QStringLiteral("-wal"));

    int count = 0;
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"),
                                                    QStringLiteral("carfish_contacts"));
        db.setDatabaseName(copy);
        if (!db.open()) {
            qWarning() << "carfish-helper: open contacts DB:" << db.lastError().text();
        } else {
            // This qtcontacts-sqlite schema keeps names in SEPARATE tables (the
            // Contacts table has no name columns). Discover tables/columns at
            // runtime and build the query to match, so it adapts to any version.
            auto colsOf = [&db](const QString &table) {
                QStringList cols;
                QSqlQuery q(QStringLiteral("PRAGMA table_info(") + table + QLatin1Char(')'), db);
                while (q.next())
                    cols << q.value(1).toString();
                return cols;
            };
            QStringList tables;
            { QSqlQuery q(QStringLiteral("SELECT name FROM sqlite_master WHERE type='table'"), db);
              while (q.next()) tables << q.value(0).toString(); }

            // Full schema dump (readable) for diagnosing any future change.
            QFile sf(dir + QStringLiteral("/schema.txt"));
            if (sf.open(QIODevice::WriteOnly | QIODevice::Text)) {
                for (const QString &t : tables)
                    sf.write((t + QStringLiteral(": ") + colsOf(t).join(QLatin1Char(',')) + QLatin1Char('\n')).toUtf8());
                sf.close();
            }

            // Build a coalesced name expression from whichever name tables exist.
            QStringList joins, nameParts;
            if (tables.contains(QStringLiteral("DisplayLabels"))
                    && colsOf(QStringLiteral("DisplayLabels")).contains(QStringLiteral("displayLabel"))) {
                joins << QStringLiteral("LEFT JOIN DisplayLabels dl ON dl.contactId = c.contactId");
                nameParts << QStringLiteral("nullif(dl.displayLabel,'')");
            }
            const QStringList nameCols = colsOf(QStringLiteral("Names"));
            if (tables.contains(QStringLiteral("Names")) && nameCols.contains(QStringLiteral("firstName"))) {
                joins << QStringLiteral("LEFT JOIN Names nm ON nm.contactId = c.contactId");
                const QString ln = nameCols.contains(QStringLiteral("lastName")) ? QStringLiteral("coalesce(nm.lastName,'')") : QStringLiteral("''");
                nameParts << (QStringLiteral("nullif(trim(coalesce(nm.firstName,'')||' '||") + ln + QStringLiteral("),'')"));
            }
            nameParts << QStringLiteral("p.phoneNumber"); // final fallback
            const QString nameExpr = QStringLiteral("coalesce(") + nameParts.join(QStringLiteral(", ")) + QLatin1Char(')');

            // Skip deleted / deactivated contacts, and pick up the number's
            // type (mobile) and context (home/work) for a label.
            const QStringList contactCols = colsOf(QStringLiteral("Contacts"));
            QStringList where{ QStringLiteral("p.phoneNumber IS NOT NULL"), QStringLiteral("p.phoneNumber <> ''") };
            if (contactCols.contains(QStringLiteral("deleted")))
                where << QStringLiteral("coalesce(c.deleted,0) = 0");
            if (contactCols.contains(QStringLiteral("isDeactivated")))
                where << QStringLiteral("coalesce(c.isDeactivated,0) = 0");
            const QString subTypes = colsOf(QStringLiteral("PhoneNumbers")).contains(QStringLiteral("subTypes"))
                    ? QStringLiteral("coalesce(p.subTypes,'')") : QStringLiteral("''");
            QString contexts = QStringLiteral("''");
            if (tables.contains(QStringLiteral("Details"))
                    && colsOf(QStringLiteral("Details")).contains(QStringLiteral("contexts"))) {
                joins << QStringLiteral("LEFT JOIN Details d ON d.detailId = p.detailId");
                contexts = QStringLiteral("coalesce(d.contexts,'')");
            }

            QSqlQuery q(db);
            if (!q.exec(QStringLiteral("SELECT %1 AS nm, p.phoneNumber AS num, %3 AS st, %4 AS ctx "
                                       "FROM PhoneNumbers p JOIN Contacts c ON c.contactId = p.contactId %2 "
                                       "WHERE %5")
                            .arg(nameExpr, joins.join(QLatin1Char(' ')), subTypes, contexts,
                                 where.join(QStringLiteral(" AND "))))) {
                qWarning() << "carfish-helper: contacts query:" << q.lastError().text();
            } else {
                // Sailfish keeps each person once per address book plus once in
                // the merged ("aggregate") address book, so the same name and
                // number come back two or three times: keep one.
                QSet<QString> seen;
                while (q.next()) {
                    QString nm = q.value(0).toString().trimmed();
                    const QString num = q.value(1).toString().trimmed();
                    if (num.isEmpty())
                        continue;
                    if (nm.isEmpty())
                        nm = num;
                    QString digits;
                    for (const QChar c : num)
                        if (c.isDigit())
                            digits += c;
                    if (digits.size() > 9)
                        digits = digits.right(9);
                    const QString key = nm.toLower() + QLatin1Char('\n') + (digits.isEmpty() ? num : digits);
                    if (seen.contains(key))
                        continue;
                    seen.insert(key);
                    // subTypes: ";"-joined QContactPhoneNumber::SubType values
                    // (Mobile = 1), or names in older schemas; contexts likewise.
                    const QStringList st = q.value(2).toString().split(QLatin1Char(';'), QString::SkipEmptyParts);
                    const QString ctx = q.value(3).toString();
                    QString label;
                    if (st.contains(QStringLiteral("1")) || st.contains(QStringLiteral("Mobile"), Qt::CaseInsensitive))
                        label = QStringLiteral("mobile");
                    else if (ctx.contains(QLatin1String("Work"), Qt::CaseInsensitive) || ctx.split(QLatin1Char(';')).contains(QStringLiteral("1")))
                        label = QStringLiteral("work");   // QContactDetail::ContextWork = 1
                    else if (ctx.contains(QLatin1String("Home"), Qt::CaseInsensitive) || ctx.split(QLatin1Char(';')).contains(QStringLiteral("0")))
                        label = QStringLiteral("home");   // ContextHome = 0
                    out << nm + QLatin1Char('\t') + num + QLatin1Char('\t') + label;
                    ++count;
                }
            }
            db.close();
        }
    }
    QSqlDatabase::removeDatabase(QStringLiteral("carfish_contacts"));
    for (const QString &suf : { QString(), QStringLiteral("-wal"), QStringLiteral("-shm") })
        QFile::remove(copy + suf);

    qInfo() << "carfish-helper: provided" << count << "contact numbers";
    return out;
}

ContactsAdaptor::ContactsAdaptor(ContactsHelper *helper)
    : QDBusAbstractAdaptor(helper)
    , m_helper(helper)
{
}

static const char *kCarfishExe = "/usr/bin/carfish";

// Whether the D-Bus caller runs the Carfish binary: its executable is
// /usr/bin/carfish, or it is an app-launcher booster (how the home screen
// starts apps: the booster process loads the app binary as code) with
// /usr/bin/carfish mapped executable. Returns what it found for the log.
static bool callerIsCarfish(const QDBusConnection &bus, const QString &sender, uint *uid, QString *what)
{
    QDBusConnectionInterface *iface = bus.interface();
    const QDBusReply<uint> pid = iface->servicePid(sender);
    const QDBusReply<uint> u = iface->serviceUid(sender);
    *uid = u.isValid() ? u.value() : uint(-1);
    if (!pid.isValid()) {
        *what = QStringLiteral("unknown caller");
        return false;
    }
    const QByteArray proc = QByteArrayLiteral("/proc/") + QByteArray::number(pid.value());
    char buf[512];
    const ssize_t n = ::readlink((proc + "/exe").constData(), buf, sizeof buf - 1);
    QByteArray exe = n > 0 ? QByteArray(buf, int(n)) : QByteArray();
    if (exe.endsWith(" (deleted)")) // the binary was replaced by an update
        exe.chop(10);
    *what = QString::fromLocal8Bit(exe);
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

QStringList ContactsAdaptor::GetContacts()
{
    return m_helper->contactsForCaller();
}

QStringList ContactsHelper::contactsForCaller()
{
    if (!calledFromDBus()) {
        qWarning() << "carfish-helper: contacts call without a D-Bus context; refusing";
        return QStringList();
    }
    {
        uint uid = uint(-1);
        QString exe;
        if (!callerIsCarfish(connection(), message().service(), &uid, &exe) && uid != 0) {
            qWarning() << "carfish-helper: contacts refused for" << (exe.isEmpty() ? QStringLiteral("unknown caller") : exe);
            sendErrorReply(QDBusError::AccessDenied, QStringLiteral("only Carfish may read contacts"));
            return QStringList();
        }
    }
    return contacts();
}
