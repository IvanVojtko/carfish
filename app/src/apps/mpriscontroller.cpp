#include "mpriscontroller.h"

#include <QDBusPendingCallWatcher>

#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QDBusServiceWatcher>
#include <QDBusVariant>
#include <QLoggingCategory>

Q_LOGGING_CATEGORY(lcMpris, "aap.mpris")

static const QString kPrefix = QStringLiteral("org.mpris.MediaPlayer2.");
static const QString kPath = QStringLiteral("/org/mpris/MediaPlayer2");
static const QString kPlayerIface = QStringLiteral("org.mpris.MediaPlayer2.Player");
static const QString kTrackListIface = QStringLiteral("org.mpris.MediaPlayer2.TrackList");
static const QString kPropsIface = QStringLiteral("org.freedesktop.DBus.Properties");
static const QString kRootIface = QStringLiteral("org.mpris.MediaPlayer2");

// A player that does not answer in this time is taken for one without the
// property asked for. Nothing waits for it: this is the thread that feeds the
// car its picture and sound, and a player that hangs (or an Android one while
// App Support is busy) used to stop both, for up to 25 s a call.
static const int kReplyMs = 2000;

MprisController::MprisController(QObject *parent)
    : QObject(parent)
{
    // Watch *every* service appearing/leaving and filter by the MPRIS prefix.
    // (QDBusServiceWatcher's wildcard matching is unreliable for arbitrary new
    // player names, so subscribe to the raw NameOwnerChanged signal instead.)
    QDBusConnection::sessionBus().connect(
        QStringLiteral("org.freedesktop.DBus"), QStringLiteral("/org/freedesktop/DBus"),
        QStringLiteral("org.freedesktop.DBus"), QStringLiteral("NameOwnerChanged"),
        this, SLOT(onNameOwnerChanged(QString, QString, QString)));
    // MPRIS Position is not delivered via PropertiesChanged, so poll it while
    // something is playing to drive the now-playing progress bar.
    m_posTimer.setInterval(1000);
    connect(&m_posTimer, &QTimer::timeout, this, &MprisController::pollPosition);
    // Not every player announces its changes: the play/pause icon stayed stale
    // after a tap (the PlayPause went through, no PropertiesChanged followed).
    // Check the status every 2 s, asynchronously, and re-read on a mismatch.
    m_stateTimer.setInterval(2000);
    connect(&m_stateTimer, &QTimer::timeout, this, &MprisController::checkState);
    refresh();
}

// Ask a service without waiting: done(ok, reply) comes later, and not at all
// once this object is gone.
void MprisController::ask(const QDBusMessage &msg, const std::function<void(bool, const QDBusMessage &)> &done)
{
    auto *w = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg, kReplyMs), this);
    connect(w, &QDBusPendingCallWatcher::finished, this, [w, done] {
        w->deleteLater();
        const QDBusMessage reply = w->reply();
        done(reply.type() == QDBusMessage::ReplyMessage && !reply.arguments().isEmpty(), reply);
    });
}

void MprisController::askProperty(const QString &service, const QString &iface, const QString &prop,
                                  const std::function<void(const QVariant &)> &done)
{
    QDBusMessage msg = QDBusMessage::createMethodCall(service, kPath, kPropsIface, QStringLiteral("Get"));
    msg << iface << prop;
    ask(msg, [done](bool ok, const QDBusMessage &reply) {
        done(ok ? reply.arguments().first().value<QDBusVariant>().variant() : QVariant());
    });
}

void MprisController::pollPosition()
{
    // One question at a time, for a player slower than the timer.
    if (m_service.isEmpty() || m_positionAsked)
        return;
    m_positionAsked = true;
    const QString svc = m_service;
    const int seeks = m_seeks;
    askProperty(svc, kPlayerIface, QStringLiteral("Position"), [this, svc, seeks](const QVariant &v) {
        m_positionAsked = false;
        // An answer from before a seek would make the progress line jump back.
        if (!v.isValid() || svc != m_service || seeks != m_seeks)
            return;
        m_positionUs = v.toLongLong();
        emit positionChanged();
    });
}

// Demarshal a metadata value that may be wrapped in a QDBusArgument.
static QString asString(const QVariant &v)
{
    if (v.canConvert<QDBusArgument>())
        return QString();
    return v.toString();
}

static QStringList asStringList(const QVariant &v)
{
    if (v.canConvert<QDBusArgument>()) {
        QStringList list;
        QDBusArgument arg = v.value<QDBusArgument>();
        arg >> list;
        return list;
    }
    return v.toStringList();
}

static QVariantMap asMap(const QVariant &v)
{
    if (!v.canConvert<QDBusArgument>())
        return v.toMap();
    QVariantMap map;
    QDBusArgument arg = v.value<QDBusArgument>();
    arg >> map;
    return map;
}

static QString trackIdOf(const QVariantMap &meta)
{
    const QVariant tid = meta.value(QStringLiteral("mpris:trackid"));
    return tid.canConvert<QDBusObjectPath>() ? tid.value<QDBusObjectPath>().path() : tid.toString();
}

void MprisController::checkState()
{
    askState(true);
}

void MprisController::readState()
{
    askState(false);
}

// All the player's properties in one question. onlyIfChanged: for the regular
// check, which must not redraw anything when all is as it was.
void MprisController::askState(bool onlyIfChanged)
{
    if (m_service.isEmpty())
        return;
    QDBusMessage msg = QDBusMessage::createMethodCall(m_service, kPath, kPropsIface, QStringLiteral("GetAll"));
    msg << kPlayerIface;
    const QString svc = m_service;
    ask(msg, [this, svc, onlyIfChanged](bool ok, const QDBusMessage &reply) {
        if (svc != m_service)
            return;
        if (!ok) {
            // A player just chosen that says nothing: not the last one's title.
            if (m_stateOf != svc) {
                m_stateOf = svc;
                applyState(QVariantMap());
            }
            return;
        }
        const QVariantMap props = asMap(reply.arguments().first());
        if (onlyIfChanged && m_stateOf == svc) {
            const bool playing = props.value(QStringLiteral("PlaybackStatus")).toString() == QLatin1String("Playing");
            const QString trackId = trackIdOf(asMap(props.value(QStringLiteral("Metadata"))));
            if (playing == m_playing && (trackId.isEmpty() || trackId == m_trackId))
                return;
            qCInfo(lcMpris) << "player changed without notifying (playing" << playing << ")";
        }
        m_stateOf = svc;
        applyState(props);
    });
}

// After a command, look again shortly so the controls follow the player within
// a fraction of a second even when it sends no PropertiesChanged.
void MprisController::confirmSoon()
{
    for (int ms : { 250, 700, 1500, 3000 })
        QTimer::singleShot(ms, this, &MprisController::checkState);
}

void MprisController::applyState(const QVariantMap &props)
{
    m_playing = props.value(QStringLiteral("PlaybackStatus")).toString() == QLatin1String("Playing");
    const QVariantMap meta = asMap(props.value(QStringLiteral("Metadata")));
    const QString prevTrackId = m_trackId;
    m_title = asString(meta.value(QStringLiteral("xesam:title")));
    m_artist = asStringList(meta.value(QStringLiteral("xesam:artist"))).join(QStringLiteral(", "));
    m_album = asString(meta.value(QStringLiteral("xesam:album")));
    m_artUrl = asString(meta.value(QStringLiteral("mpris:artUrl")));
    m_lengthUs = meta.value(QStringLiteral("mpris:length")).toLongLong();
    m_canSeek = props.value(QStringLiteral("CanSeek")).toBool();
    m_trackId = trackIdOf(meta);

    // Refresh the position now and keep it ticking only while playing.
    pollPosition();
    if (m_playing && !m_posTimer.isActive())
        m_posTimer.start();
    else if (!m_playing && m_posTimer.isActive())
        m_posTimer.stop();
    emit changed();

    // When the list view is open, re-fetch the queue on a track change: this
    // bridge slides the current song forward, so the rows (and which one is
    // "current") need rebuilding as playback advances.
    if (m_wantQueue && m_trackId != prevTrackId)
        refreshQueue();
}

void MprisController::setPlayerConnected(const QString &service, bool on)
{
    if (service.isEmpty())
        return;
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (on) {
        bus.connect(service, kPath, kPropsIface, QStringLiteral("PropertiesChanged"),
                    this, SLOT(onPropertiesChanged(QString, QVariantMap, QStringList)));
    } else {
        bus.disconnect(service, kPath, kPropsIface, QStringLiteral("PropertiesChanged"),
                       this, SLOT(onPropertiesChanged(QString, QVariantMap, QStringList)));
    }
}

void MprisController::selectPlayer(const QString &service)
{
    if (service == m_service)
        return;
    if (!m_service.isEmpty())
        setPlayerConnected(m_service, false);
    m_service = service;
    m_hasTrackList = false;
    if (!m_service.isEmpty()) {
        setPlayerConnected(m_service, true);
        // The root interface's HasTrackList says whether the queue can be read.
        askProperty(service, kRootIface, QStringLiteral("HasTrackList"), [this, service](const QVariant &v) {
            if (service != m_service)
                return;
            m_hasTrackList = v.toBool();
            qCInfo(lcMpris) << "active player:" << m_service << (m_hasTrackList ? "(has a track list)" : "");
            if (m_hasTrackList)
                emit changed();
        });
        readState();
        m_stateTimer.start();
    } else {
        m_playing = false;
        m_stateOf.clear();
        m_title = m_artist = m_album = m_artUrl = m_trackId = QString();
        m_positionUs = m_lengthUs = 0;
        m_canSeek = false;
        m_posTimer.stop();
        m_stateTimer.stop();
        emit changed();
        if (!m_queue.isEmpty()) {
            m_queue.clear();
            emit queueChanged();
        }
    }
}

// Which player to show: the bus is asked for its names, then every player for
// its status (and its name, to find the user's choice); once all have answered,
// or had their time, choosePlayer() decides.
void MprisController::refresh()
{
    const int scan = ++m_scan; // a newer look replaces one still under way
    ask(QDBusMessage::createMethodCall(QStringLiteral("org.freedesktop.DBus"), QStringLiteral("/org/freedesktop/DBus"),
                                       QStringLiteral("org.freedesktop.DBus"), QStringLiteral("ListNames")),
        [this, scan](bool ok, const QDBusMessage &reply) {
        if (scan != m_scan || !ok)
            return;
        m_found.clear();
        for (const QString &n : reply.arguments().first().toStringList())
            if (n.startsWith(kPrefix))
                m_found << Found{n, false, matchesPreferred(n.mid(kPrefix.size()), true)};
        if (m_found.isEmpty()) {
            selectPlayer(QString());
            return;
        }
        m_answersDue = 0;
        for (int i = 0; i < m_found.size(); ++i) {
            const QString svc = m_found.at(i).service;
            auto asked = [this, scan](const std::function<void(const QVariant &)> &use) {
                ++m_answersDue;
                return [this, scan, use](const QVariant &v) {
                    if (scan != m_scan)
                        return;
                    use(v);
                    if (--m_answersDue == 0)
                        choosePlayer();
                };
            };
            askProperty(svc, kPlayerIface, QStringLiteral("PlaybackStatus"), asked([this, i](const QVariant &v) {
                m_found[i].playing = v.toString() == QLatin1String("Playing");
            }));
            if (m_preferred.isEmpty() || m_found.at(i).preferred)
                continue;
            for (const QString &prop : { QStringLiteral("Identity"), QStringLiteral("DesktopEntry") })
                askProperty(svc, kRootIface, prop, asked([this, i](const QVariant &v) {
                    if (matchesPreferred(v.toString(), false))
                        m_found[i].preferred = true;
                }));
        }
    });
}

// Prefer a player that is currently Playing; else the user's choice; else keep
// the current one if still present; else the first available.
void MprisController::choosePlayer()
{
    QString playing, preferred;
    bool present = false;
    for (const Found &f : m_found) {
        if (f.playing && playing.isEmpty())
            playing = f.service;
        if (f.preferred && preferred.isEmpty())
            preferred = f.service;
        present = present || f.service == m_service;
    }
    const QString best = !playing.isEmpty() ? playing
                       : !preferred.isEmpty() ? preferred
                       : present ? m_service : m_found.first().service;
    if (best == m_service)
        readState();
    else
        selectPlayer(best);
}

// "Jolla Media Player" / "com.spotify.music" / "jolla-mediaplayer" ->
// "jollamediaplayer" etc., so names compare across bus names, MPRIS Identity
// and .desktop ids.
static QString normalise(const QString &s)
{
    QString out;
    for (const QChar c : s)
        if (c.isLetterOrNumber())
            out += c.toLower();
    return out;
}

void MprisController::setPreferredPlayer(const QStringList &hints)
{
    QStringList norm;
    for (const QString &h : hints) {
        const QString n = normalise(h);
        if (n.size() >= 3 && !norm.contains(n))
            norm << n;
    }
    if (norm == m_preferred)
        return;
    m_preferred = norm;
    refresh();
}

// Whether a player is the user's chosen one: one of the hints is part of its
// bus name (App Support names Android players after the package), or equals its
// Identity / DesktopEntry.
bool MprisController::matchesPreferred(const QString &name, bool busName) const
{
    const QString n = normalise(name);
    if (!busName)
        return !n.isEmpty() && m_preferred.contains(n);
    for (const QString &h : m_preferred)
        if (n.contains(h))
            return true;
    return false;
}

void MprisController::onPropertiesChanged(const QString &iface, const QVariantMap &, const QStringList &)
{
    if (iface == kPlayerIface)
        readState();
}

void MprisController::onNameOwnerChanged(const QString &name, const QString &, const QString &newOwner)
{
    if (!name.startsWith(kPrefix))
        return;
    if (newOwner.isEmpty() && name == m_service)
        selectPlayer(QString()); // current player went away
    refresh();
}

void MprisController::call(const QString &method)
{
    if (m_service.isEmpty()) {
        qCInfo(lcMpris) << "no player for" << method;
        return;
    }
    QDBusMessage msg = QDBusMessage::createMethodCall(m_service, kPath, kPlayerIface, method);
    QDBusConnection::sessionBus().asyncCall(msg);
    qCInfo(lcMpris) << method << "->" << m_service;
    confirmSoon();
}

// Read the optional MPRIS TrackList interface: the Tracks property is an array
// of object paths; GetTracksMetadata returns their metadata (a{sv} per track).
// The third-party mprisam bridge implements it for Android players, but
// Jolla's own App Support bridge does not (HasTrackList false, checked
// 2026-12-11 with Spotify), so there the queue stays empty.
void MprisController::refreshQueue()
{
    m_wantQueue = true;
    const int asked = ++m_queueAsked; // only the latest answer counts
    auto clearQueue = [this] {
        if (!m_queue.isEmpty()) {
            m_queue.clear();
            emit queueChanged();
        }
    };
    if (m_service.isEmpty()) {
        clearQueue();
        return;
    }

    // 1) TrackList.Tracks (ao). Absent interface -> error reply -> empty queue.
    const QString svc = m_service;
    askProperty(svc, kTrackListIface, QStringLiteral("Tracks"), [this, svc, asked, clearQueue](const QVariant &tv) {
        if (asked != m_queueAsked || svc != m_service)
            return;
        QList<QDBusObjectPath> paths;
        if (tv.canConvert<QDBusArgument>()) {
            QDBusArgument arg = tv.value<QDBusArgument>();
            arg >> paths;
        }
        if (paths.isEmpty()) {
            qCInfo(lcMpris) << "player has no track list";
            clearQueue();
            return;
        }
        // 2) TrackList.GetTracksMetadata(ao) -> aa{sv}.
        QDBusMessage mm = QDBusMessage::createMethodCall(svc, kPath, kTrackListIface,
                                                         QStringLiteral("GetTracksMetadata"));
        mm << QVariant::fromValue(paths);
        ask(mm, [this, svc, asked, paths](bool ok, const QDBusMessage &reply) {
            if (ok && asked == m_queueAsked && svc == m_service)
                setQueue(paths, reply.arguments().first());
        });
    });
}

void MprisController::setQueue(const QList<QDBusObjectPath> &paths, const QVariant &mv)
{
    QVariantList out;
    if (mv.canConvert<QDBusArgument>()) {
        QDBusArgument arg = mv.value<QDBusArgument>();
        arg.beginArray();
        int i = 0;
        while (!arg.atEnd()) {
            QVariantMap meta;
            arg >> meta; // a{sv}
            const QString id = (i < paths.size()) ? paths.at(i).path() : QString();
            QVariantMap item;
            item[QStringLiteral("id")] = id;
            item[QStringLiteral("title")] = asString(meta.value(QStringLiteral("xesam:title")));
            item[QStringLiteral("artist")] = asStringList(meta.value(QStringLiteral("xesam:artist"))).join(QStringLiteral(", "));
            item[QStringLiteral("album")] = asString(meta.value(QStringLiteral("xesam:album")));
            // Highlight the row that is playing now. The bridge's per-track
            // mpris:trackid may differ from the Tracks path, so match on title+
            // artist as well as id.
            const QString mid = trackIdOf(meta);
            const bool current = (!m_trackId.isEmpty() && (mid == m_trackId || id == m_trackId))
                || (item[QStringLiteral("title")].toString() == m_title && !m_title.isEmpty()
                    && item[QStringLiteral("artist")].toString() == m_artist);
            item[QStringLiteral("current")] = current;
            out << item;
            ++i;
        }
        arg.endArray();
    }
    m_queue = out;
    qCInfo(lcMpris) << "queue:" << m_queue.size() << "tracks";
    emit queueChanged();
}

// SetPosition wants the current track's id (so a seek that arrives after the
// track changed is dropped by the player); a player that gives no usable id
// gets the relative Seek instead.
void MprisController::seek(double seconds)
{
    if (m_service.isEmpty() || !canSeek())
        return;
    const qint64 target = qBound<qint64>(0, qint64(seconds * 1e6), m_lengthUs);
    QDBusMessage msg;
    if (m_trackId.startsWith(QLatin1Char('/'))) {
        msg = QDBusMessage::createMethodCall(m_service, kPath, kPlayerIface, QStringLiteral("SetPosition"));
        msg << QVariant::fromValue(QDBusObjectPath(m_trackId)) << QVariant::fromValue(qlonglong(target));
    } else {
        msg = QDBusMessage::createMethodCall(m_service, kPath, kPlayerIface, QStringLiteral("Seek"));
        msg << QVariant::fromValue(qlonglong(target - m_positionUs));
    }
    QDBusConnection::sessionBus().asyncCall(msg);
    qCInfo(lcMpris) << msg.member() << target / 1000000 << "s ->" << m_service;
    ++m_seeks;
    // Show it at once; the player's own position follows.
    m_positionUs = target;
    emit positionChanged();
    QTimer::singleShot(600, this, &MprisController::pollPosition);
}

void MprisController::goToTrack(const QString &id)
{
    if (m_service.isEmpty() || id.isEmpty())
        return;
    QDBusMessage msg = QDBusMessage::createMethodCall(m_service, kPath, kTrackListIface, QStringLiteral("GoTo"));
    msg << QVariant::fromValue(QDBusObjectPath(id));
    QDBusConnection::sessionBus().asyncCall(msg);
    qCInfo(lcMpris) << "GoTo" << id << "->" << m_service;
    // The bridge updates the current track + slides the queue shortly after.
    QTimer::singleShot(400, this, [this] {
        readState();
        if (m_wantQueue)
            refreshQueue();
    });
}

// The Sailfish App Support MPRIS bridge honours transport commands (verified on
// device: PlayPause toggles PlaybackStatus, Next advances the track id), so
// Android players (e.g. Spotify) are driven over MPRIS exactly like native ones.
// No aliendalvik-control keyevent detour — that package isn't even installed.
void MprisController::playPause() { call(QStringLiteral("PlayPause")); }
void MprisController::play() { call(QStringLiteral("Play")); }
void MprisController::pause() { call(QStringLiteral("Pause")); }
void MprisController::next() { call(QStringLiteral("Next")); }
void MprisController::previous() { call(QStringLiteral("Previous")); }
void MprisController::stop() { call(QStringLiteral("Stop")); }

QString MprisController::playerName() const
{
    QString n = m_service;
    n.remove(QStringLiteral("org.mpris.MediaPlayer2."));
    const int inst = n.indexOf(QLatin1String(".instance"));
    if (inst > 0)
        n.truncate(inst);
    return n;
}

void MprisController::handleMediaKey(const QString &action)
{
    if (action.startsWith(QLatin1String("play-pause")))
        playPause();
    else if (action == QLatin1String("play"))
        play();
    else if (action == QLatin1String("pause"))
        pause();
    else if (action == QLatin1String("next"))
        next();
    else if (action == QLatin1String("prev"))
        previous();
    else if (action == QLatin1String("stop"))
        stop();
    // ff / rew: no standard MPRIS verb; could Seek, left for later.
}
