#include "controller.h"

#include "carfish_version.h"

#include <carfish/bluetooth.h>
#include <carfish/bluetoothpairer.h>
#include <carfish/credentials.h>
#include <carfish/mirrorlinkgadgetclient.h>
#include <carfish/mirrorlinksession.h>
#include <carfish/session.h>
#include <carfish/tcptransport.h>
#include <carfish/usbffstransport.h>
#include <carfish/usbgadgetclient.h>
#include <carfish/wirelesssetup.h>

#include "apps/appregistry.h"
#include "apps/mpriscontroller.h"
#include "apps/phonemanager.h"
#include "apps/phonestatus.h"
#include "games/doomgame.h"
#include "led/ledcontroller.h"
#include "media/audiosource.h"
#include "media/callaudiolog.h"
#include "media/carscreen.h"
#include "media/carscreenstream.h"
#include "media/carvideostream.h"
#include "media/hwencodertest.h"
#include "media/mainvolume.h"
#include "media/micreceiver.h"
#include "apps/voiceassistant.h"
#include "media/navbridge.h"
#include "map/osmscouttiles.h"
#include "map/tileproviders.h"
#include "map/tilestore.h"
#include "util/uanetwork.h"
#include "util/autostartrules.h"

#include <QDBusArgument>
#include <QMargins>
#include <QUrl>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QDBusPendingCall>
#include <QBuffer>
#include <QDateTime>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QProcess>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QImage>
#include <QLocale>
#include <QLoggingCategory>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QQmlContext>
#include <QQmlEngine>
#include <QStandardPaths>
#include <QStringList>
#include <QTextStream>
#include <QUuid>

#include <memory>

Q_LOGGING_CATEGORY(lcCtl, "aap.controller")

// Durable log on the device so diagnostics survive closing the app; read it
// with:  ssh defaultuser@<ip> 'cat ~/carfish.log'
static const QString kLogFile = QDir::homePath() + QStringLiteral("/carfish.log");
// Rotated at this size to carfish.log.1, so at most ~2 x 1 MB is kept.
static constexpr qint64 kMaxLogBytes = 1024 * 1024;

// The log is often shared to report a problem, so GPS positions are blanked
// ("48.1374,11.5755" -> "<location>"); the setting logLocation=true keeps them.
static QString redactLocation(const QString &line)
{
    static const QRegularExpression coord(QStringLiteral(
        "(?<![\\d.])-?\\d{1,3}\\.\\d{3,}\\s*,\\s*-?\\d{1,3}\\.\\d{3,}(?![\\d.])"));
    QString out = line;
    out.replace(coord, QStringLiteral("<location>"));
    return out;
}

// Lines written by older versions that named a caller, a dialled number, a
// place searched for or the music playing: the same lines without it.
static QString redactPersonal(const QString &text)
{
    static const struct { const char *pattern, *with; } rules[] = {
        { "(phone status -> HU: state \\d+)[^\\n]*", "\\1" },
        { "\\bdial [^\\n]* via ([^\\n]*)", "dialling via \\1" },
        { "geocode '[^\\n]*' -> (\\d+ local)", "geocode: \\1" },
        { "(now playing -> car: )(?!state \\d)[^\\n]* \\((\\d+ s[^\\n]*\\))", "\\1a new track (\\2" },
        { "(media backend: )(?!no MPRIS)[^\\n]*", "\\1a player is there" },
        { "(AOA start model=\"[^\\n]*\") serial=\"[^\\n]*\"", "\\1" },
    };
    QString out = text;
    for (const auto &r : rules)
        out.replace(QRegularExpression(QString::fromLatin1(r.pattern)), QString::fromLatin1(r.with));
    return out;
}

static constexpr int kMaxLogLines = 200;
// Android's "head unit server" developer option listens on the same port.
static constexpr quint16 kHeadUnitServerPort = 5277;
// How long the car UI and its route outlive a dropped link. A Honda that had
// just booted needed two minutes to take a session again.
static constexpr int kSceneKeptMs = 3 * 60 * 1000;

// The phone identity for wireless head units (WifiVersionResponse). Kept
// exactly as before the move to carfish-lib: a car recognises the phone by it.
static carfish::WirelessSetup::Identity wirelessIdentity()
{
    carfish::WirelessSetup::Identity id;
    id.deviceName = QStringLiteral("Jolla Phone (2026)");
    id.serial = QStringLiteral("carfish");
    id.instanceId = QStringLiteral("5a11f00d-0000-4a7b-8c9d-0e1f2a3b4c5d");
    return id;
}

// The installed app icon, for the service discovery request of older head
// units (null on the desktop build; the library then draws a plain disc).
static QImage carfishIcon()
{
    static const char *const kPaths[] = {
        "/usr/share/icons/hicolor/172x172/apps/carfish.png",
        "/usr/share/icons/hicolor/128x128/apps/carfish.png",
        "/usr/share/icons/hicolor/108x108/apps/carfish.png",
        "/usr/share/icons/hicolor/86x86/apps/carfish.png",
    };
    QImage img;
    for (const char *path : kPaths) {
        if (img.load(QString::fromLatin1(path)))
            break;
    }
    return img;
}

QString Controller::version() const
{
    return QStringLiteral(CARFISH_VERSION);
}

Controller::Controller(QQmlEngine *engine, QObject *parent)
    : QObject(parent)
    , m_engine(engine)
    , m_settings(QStringLiteral("carfish"), QStringLiteral("carfish"))
    , m_apps(new AppRegistry(this))
    , m_mpris(new MprisController(this))
    , m_phone(new PhoneManager(this))
    , m_leds(new LedController(this))
    , m_screen(new CarScreen(engine, this))
    , m_tiles(new TileStore(this))
{
    // The hardware video encoder was being started when Carfish last ran, and
    // that run never got to say how it went: the app died there, or the
    // phone did (one phone froze when its encoder was fed the wrong way).
    // It stays off until the user switches it on again.
    if (m_settings.value(QStringLiteral("hwEncoderTrying"), false).toBool()) {
        m_settings.remove(QStringLiteral("hwEncoderTrying"));
        m_settings.setValue(QStringLiteral("hwEncoder"), false);
        m_settings.setValue(QStringLiteral("hwEncoderNote"),
                            tr("Switched off: Carfish or the phone stopped while the hardware encoder was starting."));
        m_settings.sync();
        QTimer::singleShot(0, this, [this] {
            appendLog(tr("hardware video encoder switched off: the last attempt to start it never finished"));
        });
    }
    // Once it has made video for this long in a session, it counts as started.
    m_hwSettled.setSingleShot(true);
    m_hwSettled.setInterval(10000);
    connect(&m_hwSettled, &QTimer::timeout, this, [this] { markHwEncoderTrying(false); });

    // A session that ended without cleaning up (crash, kill) left the phone's
    // media volume at the top step it held for the car: give the user's back.
    MainVolume::restoreLeftover();
    m_screen->setMediaSource(m_mpris);
    m_screen->setAppRegistry(m_apps);
    m_screen->setPhone(m_phone);
    m_screen->setLeds(m_leds); // Bluetooth ambient lights, on the car's Settings screen
    // Stamp an identifying User-Agent on every QML network request so OSM serves
    // real tiles instead of its "access blocked" placeholder. Must be set before
    // any networked QML (Image tiles) is instantiated.
    if (m_engine) {
        m_namFactory = new UaNetworkAccessManagerFactory;
        m_engine->setNetworkAccessManagerFactory(m_namFactory);
        // Called on the image loader's thread.
        UaNetworkAccessManager::setTileObserver([this](int source, const QString &host, bool traffic,
                                                       int status, int error) {
            QMetaObject::invokeMethod(this, "onTileAnswer", Qt::QueuedConnection, Q_ARG(int, source),
                                      Q_ARG(QString, host), Q_ARG(bool, traffic), Q_ARG(int, status),
                                      Q_ARG(int, error));
        });
        // The map from OSM Scout Server, drawn here. Called on its threads.
        m_engine->addImageProvider(QString::fromLatin1(OsmScoutTiles::kName),
                                   new OsmScoutTiles(QStringLiteral("http://127.0.0.1:8553"),
                                                     [this](OsmScoutTiles::Event event) {
            QMetaObject::invokeMethod(this, "onOsmScout", Qt::QueuedConnection, Q_ARG(int, int(event)));
        }));
        // Offline map areas: the car map reads stored tiles from it, the
        // phone UI manages the downloads.
        m_engine->rootContext()->setContextProperty(QStringLiteral("tileStore"), m_tiles);
    }
    // Mobile signal and battery, under the clock on the car's screen.
    if (m_engine)
        m_engine->rootContext()->setContextProperty(
            QStringLiteral("phoneStatus"), new PhoneStatus(QDBusConnection::systemBus(), this));
    // Entertainment: DOOM, playable only while the car reports it is parked.
    // The parked state comes from the head unit's driving-status sensor.
    m_games = new DoomGame(this);
    if (m_engine)
        m_engine->rootContext()->setContextProperty(QStringLiteral("games"), m_games);
    connect(m_games, &DoomGame::logMessage, this, &Controller::appendLog);
    connect(m_screen, &CarScreen::parkedChanged, m_games, [this] {
        m_games->setAllowed(m_screen->parked());
    });
    connect(m_tiles, &TileStore::log, this, &Controller::appendLog);
    // Let the car QML drop diagnostics into the durable log (carScreen.log(...)).
    connect(m_screen, &CarScreen::logMessage, this, &Controller::appendLog);
    connect(m_phone, &PhoneManager::log, this, &Controller::appendLog);
    // Every call: where its audio goes, and when streams held back for it may
    // move again (that can outlive the session and its AudioSource).
    auto *callLog = new CallAudioLog(this);
    connect(callLog, &CallAudioLog::log, this, &Controller::appendLog);
    auto followCall = [this, callLog] {
        callLog->setCall(m_phone->hasCall(), m_phone->incoming(), m_phone->connected());
        AudioSource::setPhoneInCall(m_phone->hasCall());
    };
    connect(m_phone, &PhoneManager::callChanged, this, followCall);
    followCall();
    connect(m_leds, &LedController::log, this, &Controller::appendLog);
    // Push the saved TomTom traffic key + toggle and the map orientation to the car
    // map, and persist them when they are flipped from the on-map buttons.
    migrateTomTomKey();
    m_screen->setTrafficKey(trafficKey());
    m_screen->setTrafficEnabled(trafficEnabled());
    connect(m_screen, &CarScreen::trafficEnabledChanged, this, [this] {
        if (m_screen->trafficEnabled() != trafficEnabled())
            setTrafficEnabled(m_screen->trafficEnabled());
    });
    m_screen->setTrafficSlowOnly(m_settings.value(QStringLiteral("trafficSlowOnly"), false).toBool());
    connect(m_screen, &CarScreen::trafficSlowOnlyChanged, this, [this] {
        m_settings.setValue(QStringLiteral("trafficSlowOnly"), m_screen->trafficSlowOnly());
        m_settings.sync();
    });
    m_screen->setHidePlayer(m_settings.value(QStringLiteral("hidePlayer"), false).toBool());
    connect(m_screen, &CarScreen::hidePlayerChanged, this, [this] {
        m_settings.setValue(QStringLiteral("hidePlayer"), m_screen->hidePlayer());
        m_settings.sync();
    });
    m_screen->setMapHeadingUp(mapHeadingUp());
    m_screen->setMapTilt(mapTilt());
    syncMapServers();
    // Car Settings screen: day/night theme, driving side and where the menu
    // bar docks, saved as changed.
    m_screen->setThemeMode(m_settings.value(QStringLiteral("themeMode"), QStringLiteral("auto")).toString());
    m_screen->setRightHandDrive(m_settings.value(QStringLiteral("rightHandDrive"), false).toBool());
    connect(m_screen, &CarScreen::themeModeChanged, this, [this] {
        m_settings.setValue(QStringLiteral("themeMode"), m_screen->themeMode());
        m_settings.sync();
    });
    connect(m_screen, &CarScreen::rightHandDriveChanged, this, [this] {
        m_settings.setValue(QStringLiteral("rightHandDrive"), m_screen->rightHandDrive());
        m_settings.sync();
    });
    m_screen->setRailSide(m_settings.value(QStringLiteral("railSide"), QStringLiteral("auto")).toString());
    connect(m_screen, &CarScreen::railSideChanged, this, [this] {
        m_settings.setValue(QStringLiteral("railSide"), m_screen->railSide());
        m_settings.sync();
    });
    m_screen->setUiScale(m_settings.value(QStringLiteral("uiScale"), 100).toInt());
    connect(m_screen, &CarScreen::uiScaleChanged, this, [this] {
        m_settings.setValue(QStringLiteral("uiScale"), m_screen->uiScale());
        m_settings.sync();
    });
    m_screen->setPositionSource(m_settings.value(QStringLiteral("positionSource"), QStringLiteral("auto")).toString());
    connect(m_screen, &CarScreen::positionSourceChanged, this, [this] {
        m_settings.setValue(QStringLiteral("positionSource"), m_screen->positionSource());
        m_settings.sync();
    });
    m_screen->setSpeedTolerance(m_settings.value(QStringLiteral("speedTolerance"), 0).toInt());
    connect(m_screen, &CarScreen::speedToleranceChanged, this, [this] {
        m_settings.setValue(QStringLiteral("speedTolerance"), m_screen->speedTolerance());
        m_settings.sync();
    });
    m_screen->setRouteAvoid(m_settings.value(QStringLiteral("routeAvoid")).toString());
    connect(m_screen, &CarScreen::routeAvoidChanged, this, [this] {
        m_settings.setValue(QStringLiteral("routeAvoid"), m_screen->routeAvoid());
        m_settings.sync();
    });
    m_screen->setEvCapacityKwh(batteryCapacityKwh());
    m_screenCar = m_settings.value(QStringLiteral("carScreen/last")).toString();
    // Saved places (Home/Work + recent destinations) for the car's search screen.
    m_screen->loadPlaces(m_settings.value(QStringLiteral("places")).toMap(),
                         m_settings.value(QStringLiteral("recentPlaces")).toList());
    connect(m_screen, &CarScreen::placesChanged, this, [this] {
        m_settings.setValue(QStringLiteral("places"), m_screen->places());
        m_settings.setValue(QStringLiteral("recentPlaces"), m_screen->recentPlaces());
        m_settings.sync();
        emit placesChanged();
    });
    // A destination sent from the phone waits for a car screen: for two
    // hours, also across a restart.
    {
        const QVariantMap d = m_settings.value(QStringLiteral("sentDestination")).toMap();
        const qint64 at = m_settings.value(QStringLiteral("sentDestinationAt")).toLongLong();
        if (!d.isEmpty() && QDateTime::currentMSecsSinceEpoch() - at < 2 * 3600 * 1000)
            m_screen->sendDestination(d.value(QStringLiteral("label")).toString(),
                                      d.value(QStringLiteral("lat")).toDouble(),
                                      d.value(QStringLiteral("lon")).toDouble());
    }
    connect(m_screen, &CarScreen::sentDestinationChanged, this, [this] {
        const QVariantMap d = m_screen->sentDestination();
        if (d.isEmpty()) {
            m_settings.remove(QStringLiteral("sentDestination"));
            m_settings.remove(QStringLiteral("sentDestinationAt"));
        } else {
            m_settings.setValue(QStringLiteral("sentDestination"), d);
            m_settings.setValue(QStringLiteral("sentDestinationAt"), QDateTime::currentMSecsSinceEpoch());
        }
        m_settings.sync();
        emit sentDestinationChanged();
    });
    // The map's last position (stored on this phone only; see CarScreen::lastFix).
    {
        const QVariant lat = m_settings.value(QStringLiteral("lastFixLat"));
        const QVariant lon = m_settings.value(QStringLiteral("lastFixLon"));
        if (lat.isValid() && lon.isValid())
            m_screen->setLastFix(QPointF(lat.toDouble(), lon.toDouble()));
    }
    connect(m_screen, &CarScreen::lastFixChanged, this, [this] {
        const QPointF p = m_screen->lastFix();
        m_settings.setValue(QStringLiteral("lastFixLat"), p.x());
        m_settings.setValue(QStringLiteral("lastFixLon"), p.y());
    });
    connect(m_screen, &CarScreen::mapTiltChanged, this, [this] {
        if (m_screen->mapTilt() != mapTilt())
            setMapTilt(m_screen->mapTilt());
    });
    connect(m_screen, &CarScreen::mapHeadingUpChanged, this, [this] {
        if (m_screen->mapHeadingUp() != mapHeadingUp())
            setMapHeadingUp(m_screen->mapHeadingUp());
    });
    // Carry settings over from before the rename so an upgrade keeps the user's
    // cert/key paths and chosen media app (the Spotify auto-launch).
    migrateLegacySettings();
    syncPreferredPlayer();
    connect(m_apps, &AppRegistry::changed, this, &Controller::syncPreferredPlayer);
    m_logLocation = m_settings.value(QStringLiteral("logLocation"), false).toBool();
    scrubOldLog();
    m_mode = m_settings.value(QStringLiteral("mode"), int(Wireless)).toInt();
    m_state = tr("Idle");
    refreshCertStatus();

    // Automatic start: carfish-autostartd watches Bluetooth and the USB cable
    // and calls carConnected()/carDisconnected() (launching us first if needed).
    m_usbAutoTimer.setSingleShot(true);
    m_usbAutoTimer.setInterval(15000);
    // The car did not come back for its picture: the drive is over. The car
    // UI must not go on for ever unseen, with the GPS on.
    m_sceneKept.setSingleShot(true);
    m_sceneKept.setInterval(kSceneKeptMs);
    connect(&m_sceneKept, &QTimer::timeout, this, [this] {
        if (m_screen->suspended())
            appendLog(tr("the car has not come back: closing the car screen and its route"));
        releaseCarScene();
    });
    connect(m_screen, &CarScreen::started, &m_sceneKept, &QTimer::stop);
    // Stopped by whatever gives the app something to do again.
    m_quitTimer.setSingleShot(true);
    m_quitTimer.setInterval(1500);
    connect(&m_quitTimer, &QTimer::timeout, this, [this] {
        if (m_running)
            return;
        appendLog(tr("closing Carfish (it was opened for the car)"));
        qApp->quit();
    });
    connect(&m_usbAutoTimer, &QTimer::timeout, this, [this] {
        if (!m_usbAuto)
            return;
        m_usbAuto = false;
        appendLog(tr("USB: no car started %1 within %2 s; normal USB is back")
                      .arg(mirrorLinkRunning() ? QStringLiteral("MirrorLink") : QStringLiteral("Android Auto"))
                      .arg(m_usbAutoTimer.interval() / 1000));
        const bool resume = m_resumeWireless;
        stop();
        if (resume) {
            // The cable went to a port without wired Android Auto (charging or
            // media only): carry on wirelessly.
            appendLog(tr("USB: back to wireless Android Auto"));
            m_wirelessTarget = m_resumeDevice;
            start(Wireless);
            return;
        }
        m_mode = m_usbAutoPrevMode;
        m_settings.setValue(QStringLiteral("mode"), m_mode);
        emit modeChanged();
        closeForCar();
    });
    syncAutostartService();
}

bool Controller::usbAutoStart() const
{
    return m_settings.value(QStringLiteral("usbAutoStart"), false).toBool();
}

void Controller::setUsbAutoStart(bool on)
{
    if (on == usbAutoStart())
        return;
    m_settings.setValue(QStringLiteral("usbAutoStart"), on);
    m_settings.sync(); // carfish-autostartd reads the file
    emit usbAutoStartChanged();
}

// On unless switched off: by the user, or by Carfish when the encoder proved
// no use (see setHwEncoderState() callers and the constructor).
bool Controller::hwEncoder() const
{
    return hwEncoderPossible() && m_settings.value(QStringLiteral("hwEncoder"), true).toBool();
}

QString Controller::hwEncoderNote() const
{
    return m_settings.value(QStringLiteral("hwEncoderNote")).toString();
}

// Cheap, for the settings page: the library and at least one plugin for it
// are on the phone. Whether the encoder is any use shows when it is tried.
bool Controller::hwEncoderPossible() const
{
    if (m_hwPossible < 0) {
        m_hwPossible = 0;
        for (const char *lib : { "/usr/lib64", "/usr/lib" }) {
            const QString dir = QString::fromLatin1(lib);
            if (QFile::exists(dir + QStringLiteral("/libgeckocamera.so.0"))
                    && !QDir(dir + QStringLiteral("/gecko-camera/plugins")).entryList(QDir::Files).isEmpty())
                m_hwPossible = 1;
        }
    }
    return m_hwPossible == 1;
}

void Controller::setHwEncoderState(bool on, const QString &note)
{
    m_settings.setValue(QStringLiteral("hwEncoder"), on);
    m_settings.setValue(QStringLiteral("hwEncoderNote"), note);
    m_settings.sync();
    emit hwEncoderChanged();
}

// Written to disk before the encoder is touched and removed when it has
// answered, one way or the other: see the constructor.
void Controller::markHwEncoderTrying(bool trying)
{
    if (trying)
        m_settings.setValue(QStringLiteral("hwEncoderTrying"), true);
    else
        m_settings.remove(QStringLiteral("hwEncoderTrying"));
    m_settings.sync();
}

void Controller::setHwEncoder(bool on)
{
    if (m_hwTest || m_running)
        return;
    if (!on) {
        if (hwEncoder() || !hwEncoderNote().isEmpty())
            setHwEncoderState(false, QString());
        return;
    }
    if (hwEncoder() || !hwEncoderPossible())
        return;
    // Back on after it was off, maybe because it had failed: it shows first
    // that it works, at the largest picture a car gets (H.264 stops at 1920
    // a side).
    testHwEncoder(QSize(1920, 1080), true);
}

void Controller::testHwEncoder(const QSize &size, bool apply, const QString &savePath)
{
    if (m_hwTest)
        return;
    appendLog(tr("hardware video encoder: trying it at %1x%2").arg(size.width()).arg(size.height()));
    markHwEncoderTrying(true);
    m_hwTestApply = apply;
    m_hwTest = new HwEncoderTest(this);
    connect(m_hwTest, &HwEncoderTest::finished, this, [this](bool works, const QString &detail) {
        markHwEncoderTrying(false);
        m_hwTest->deleteLater();
        m_hwTest = nullptr;
        appendLog(works ? tr("hardware video encoder works: %1").arg(detail)
                        : tr("hardware video encoder not usable: %1").arg(detail));
        if (m_hwTestApply)
            setHwEncoderState(works, works ? tr("Tried on this phone: it works.")
                                           : tr("Not usable on this phone: %1.").arg(detail));
        else
            emit hwEncoderChanged();
        emit hwEncoderTested(works, detail);
    });
    emit hwEncoderChanged();
    m_hwTest->start(size, savePath);
}

// carfish-autostartd runs as a user service whenever the session is up; it
// does nothing for cars without a rule. Enabled on every start so it follows
// reinstalls. The 0.4 USB-only path unit it replaces is switched off.
void Controller::syncAutostartService()
{
#ifndef CARFISH_DESKTOP
    // daemon-reload first: after an install the user manager hasn't read the unit yet.
    QProcess::startDetached(QStringLiteral("sh"),
                            { QStringLiteral("-c"),
                              QStringLiteral("systemctl --user daemon-reload; "
                                             "systemctl --user disable --now carfish-usb-autostart.path 2>/dev/null; "
                                             "rm -f \"$HOME/.config/systemd/user/user-session.target.wants/carfish-usb-autostart.path\"; "
                                             "systemctl --user enable --now carfish-autostart.service") });
#endif
}

void Controller::startUsbAuto()
{
    appendLog(tr("USB cable plugged in: looking for a car (auto-start)"));
    m_usbAutoPrevMode = m_mode;
    if (protocol() == MirrorLink) {
        startMirrorLink();
        if (!m_running)
            return;
        // A MirrorLink car takes the phone's address, searches for it and
        // sends its client profile within seconds; a computer, which may also
        // take an address from the new network adapter, never gets that far.
        m_usbAuto = true;
        m_usbAutoTimer.start(30000);
        return;
    }
    start(Usb);
    if (!m_running)
        return;
    m_usbAuto = true;
    m_usbAutoTimer.start(15000);
}

QVariantMap Controller::places() const { return m_screen->places(); }
QVariantList Controller::recentPlaces() const { return m_screen->recentPlaces(); }
QVariantMap Controller::sentDestination() const { return m_screen->sentDestination(); }

void Controller::sendDestination(const QString &label, double lat, double lon)
{
    if (!(lat >= -90 && lat <= 90 && lon >= -180 && lon <= 180))
        return;
    // The place itself stays out of the log.
    appendLog(m_running ? QStringLiteral("destination sent to the car screen")
                        : QStringLiteral("destination kept for the car screen"));
    m_screen->sendDestination(label, lat, lon);
}

void Controller::clearSentDestination()
{
    m_screen->takeSentDestination();
}

QVariantMap Controller::mapPosition() const
{
    QVariantMap m;
    const QPointF p = m_screen->lastFix();
    if (p.x() != 0 || p.y() != 0) {
        m[QStringLiteral("lat")] = p.x();
        m[QStringLiteral("lon")] = p.y();
    }
    return m;
}

bool Controller::parseGeoUri(const QString &url, double *lat, double *lon, QString *label, QString *query)
{
    if (!url.startsWith(QLatin1String("geo:"), Qt::CaseInsensitive))
        return false;
    QString rest = url.mid(4);
    QString params;
    const int q = rest.indexOf(QLatin1Char('?'));
    if (q >= 0) {
        params = rest.mid(q + 1);
        rest = rest.left(q);
    }
    // "lat,lon[,alt][;crs=...;u=...]"
    auto coords = [](const QString &text, double *la, double *lo) -> bool {
        const QStringList c = text.section(QLatin1Char(';'), 0, 0).split(QLatin1Char(','));
        if (c.size() < 2)
            return false;
        bool okLat = false, okLon = false;
        const double a = c.at(0).trimmed().toDouble(&okLat), b = c.at(1).trimmed().toDouble(&okLon);
        if (!okLat || !okLon || a < -90 || a > 90 || b < -180 || b > 180)
            return false;
        *la = a;
        *lo = b;
        return true;
    };
    double la = 0, lo = 0;
    bool have = coords(rest, &la, &lo) && !(la == 0 && lo == 0);
    QString name, search;
    for (const QString &kv : params.split(QLatin1Char('&'), QString::SkipEmptyParts)) {
        if (!kv.startsWith(QLatin1String("q=")))
            continue;
        QString v = kv.mid(2);
        v.replace(QLatin1Char('+'), QLatin1Char(' '));
        v = QUrl::fromPercentEncoding(v.toUtf8()).trimmed();
        // "lat,lon(label)", "lat,lon" or a free-text address
        const int open = v.indexOf(QLatin1Char('('));
        const QString head = open >= 0 ? v.left(open) : v;
        double qa = 0, qo = 0;
        if (coords(head, &qa, &qo) && !(qa == 0 && qo == 0)) {
            la = qa;
            lo = qo;
            have = true;
            if (open >= 0)
                name = v.mid(open + 1, v.lastIndexOf(QLatin1Char(')')) - open - 1).trimmed();
        } else if (have) {
            name = v;
        } else {
            search = v;
        }
    }
    if (!have && search.isEmpty())
        return false;
    *lat = la;
    *lon = lo;
    *label = name;
    *query = have ? QString() : search;
    return true;
}

void Controller::openUrls(const QStringList &urls)
{
    m_quitTimer.stop(); // the user is here now
    for (const QString &url : urls) {
        double lat = 0, lon = 0;
        QString label, query;
        if (!parseGeoUri(url, &lat, &lon, &label, &query)) {
            appendLog(QStringLiteral("opened a link that is not a place: %1").arg(url.section(QLatin1Char(':'), 0, 0)));
            continue;
        }
        if (query.isEmpty()) {
            if (label.isEmpty())
                label = QStringLiteral("%1, %2").arg(lat, 0, 'f', 5).arg(lon, 0, 'f', 5);
            sendDestination(label, lat, lon);
        }
        emit linkOpened(query);
        return;
    }
}

void Controller::carConnected(const QString &mode, const QString &device, const QString &name)
{
    if (mode == QLatin1String("usb")) {
        if (!usbAutoStart())
            return;
        if (mirrorLinkRunning())
            return;
        if (m_running && m_mode == Usb)
            return;
        // Wireless Android Auto stays: the car speaks it, and MirrorLink
        // would be a step down.
        if (m_running && protocol() == MirrorLink)
            return;
        if (m_running && m_mode == Wireless) {
            // A cable is the deliberate, steadier choice: switch to wired.
            appendLog(tr("USB cable plugged in during wireless Android Auto: switching to USB"));
            m_usbReconnectPending = false;
            const QString device = m_sessionDevice;
            endSession(tr("switching to USB"));
            m_resumeWireless = true;
            m_resumeDevice = device;
        } else if (m_running) {
            return;
        }
        startUsbAuto();
        if (!m_running) {
            // The wired attempt did not even start: there is no wait whose
            // end could take us back.
            m_resumeWireless = false;
            m_resumeDevice.clear();
        }
    } else if (mode == QLatin1String("wireless")) {
        if (m_running)
            return; // already projecting (a cable session wins over Bluetooth)
        appendLog(tr("%1 connected over Bluetooth: starting wireless Android Auto (auto-start)")
                      .arg(name.isEmpty() ? device : name));
        m_wirelessTarget = device;
        start(Wireless);
    }
}

void Controller::carDisconnected(const QString &mode, const QString &device)
{
    // The car a cable took over from has left: nothing to go back to when
    // the cable turns out to be for charging only.
    if (mode == QLatin1String("wireless") && m_resumeWireless && device == m_resumeDevice) {
        m_resumeWireless = false;
        m_resumeDevice.clear();
    }
    if (!m_running)
        return;
    const bool ml = mirrorLinkRunning();
    const bool ours = mode == QLatin1String("usb")
            ? (ml || m_mode == Usb)
            : (!ml && m_mode == Wireless && (m_sessionDevice.isEmpty() || m_sessionDevice == device));
    if (!ours)
        return;
    appendLog(mode == QLatin1String("usb") ? tr("USB cable unplugged: stopping %1")
                                                 .arg(ml ? QStringLiteral("MirrorLink") : QStringLiteral("Android Auto"))
                                           : tr("the car disconnected Bluetooth: stopping Android Auto"));
    stop();
    closeForCar();
}

// The car is gone: an app that was only opened for it closes, in a moment. A
// loose cable or a Bluetooth link that comes straight back starts a session
// again within that time, and it goes on (the quit used to be final, and
// ended the new session).
void Controller::closeForCar()
{
    if (m_launchedForCar && !m_running)
        m_quitTimer.start();
}

QVariantList Controller::btCars() const
{
    QVariantList out;
    QDBusMessage call = QDBusMessage::createMethodCall(
        QStringLiteral("org.bluez"), QStringLiteral("/"),
        QStringLiteral("org.freedesktop.DBus.ObjectManager"), QStringLiteral("GetManagedObjects"));
    const QDBusMessage reply = QDBusConnection::systemBus().call(call, QDBus::Block, 3000);
    if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty())
        return out;
    const QDBusArgument arg = reply.arguments().first().value<QDBusArgument>();
    QVariantList cars, others;
    arg.beginMap(); // a{oa{sa{sv}}}
    while (!arg.atEnd()) {
        arg.beginMapEntry();
        QDBusObjectPath path;
        QMap<QString, QVariantMap> ifaces;
        arg >> path >> ifaces;
        arg.endMapEntry();
        const QVariantMap dev = ifaces.value(QStringLiteral("org.bluez.Device1"));
        if (dev.isEmpty() || !dev.value(QStringLiteral("Paired")).toBool())
            continue;
        if (!carfish::notACarReason(dev.value(QStringLiteral("Class")).toUInt()).isEmpty())
            continue; // headphones, computers, watches...
        const QString address = dev.value(QStringLiteral("Address")).toString();
        const bool aa = carfish::advertisesAndroidAuto(dev.value(QStringLiteral("UUIDs")).toStringList());
        QVariantMap m;
        m[QStringLiteral("address")] = address;
        m[QStringLiteral("path")] = path.path();
        m[QStringLiteral("name")] = dev.value(QStringLiteral("Alias"), dev.value(QStringLiteral("Name"))).toString();
        m[QStringLiteral("androidAuto")] = aa;
        m[QStringLiteral("connected")] = dev.value(QStringLiteral("Connected")).toBool();
        m[QStringLiteral("rule")] = autostart::btRule(m_settings, address, aa);
        (aa ? cars : others) << m;
    }
    arg.endMap();
    return cars + others;
}

void Controller::setBtCarRule(const QString &address, const QString &rule)
{
    if (rule != autostart::kWireless() && rule != autostart::kOff())
        return;
    m_settings.setValue(autostart::btKey(address), rule);
    m_settings.sync(); // carfish-autostartd reads the file
    emit btCarsChanged();
}

Controller::~Controller()
{
    UaNetworkAccessManager::setTileObserver(nullptr);
    if (m_engine)
        m_engine->removeImageProvider(QString::fromLatin1(OsmScoutTiles::kName));
    stop();
}

// Copy any settings from the pre-rename store ("sailfishauto") that the new
// store ("carfish") does not already have. Without this an upgrade silently
// drops the user's configured cert/key paths and media app (so Spotify no
// longer auto-launches and the car cert check fails). Runs once: after the
// first copy the new store has the keys, so legacy values are never re-applied
// over later edits.
void Controller::migrateLegacySettings()
{
    QSettings legacy(QStringLiteral("sailfishauto"), QStringLiteral("sailfishauto"));
    const QStringList keys = legacy.allKeys();
    int copied = 0;
    for (const QString &k : keys) {
        if (!m_settings.contains(k)) {
            m_settings.setValue(k, legacy.value(k));
            ++copied;
        }
    }
    if (copied) {
        m_settings.sync();
        appendLog(tr("migrated %1 setting(s) from the previous version").arg(copied));
    }
}

// The TomTom map could have a key of its own, which stayed behind when the key
// under Live traffic was replaced: routing worked and the map did not. There is
// one key now, the one under Live traffic; the map's is kept only where that
// is empty.
void Controller::migrateTomTomKey()
{
    const QString old = QStringLiteral("tileKeys/tomtom");
    if (!m_settings.contains(old))
        return;
    const QString key = m_settings.value(old).toString().trimmed();
    if (trafficKey().isEmpty() && !key.isEmpty())
        m_settings.setValue(QStringLiteral("trafficKey"), key);
    m_settings.remove(old);
    m_settings.sync();
    appendLog(tr("TomTom: one key for the map, routing and traffic now"));
}

int Controller::protocol() const
{
    return m_settings.value(QStringLiteral("protocol"), int(AndroidAuto)).toInt() == MirrorLink ? MirrorLink
                                                                                               : AndroidAuto;
}

void Controller::setProtocol(int protocol)
{
    if ((protocol != AndroidAuto && protocol != MirrorLink) || protocol == this->protocol())
        return;
    m_settings.setValue(QStringLiteral("protocol"), protocol);
    m_settings.sync(); // carfish-autostartd reads the file
    emit protocolChanged();
}

QStringList Controller::mirrorLinkProfiles() const
{
    QStringList names;
    for (const carfish::mirrorlink::Profile &p : carfish::mirrorlink::Profile::all())
        names << p.name;
    return names;
}

QString Controller::mirrorLinkProfile() const
{
    const QString name = m_settings.value(QStringLiteral("mirrorLink/profile")).toString();
    return mirrorLinkProfiles().contains(name) ? name : carfish::mirrorlink::Profile::phoneLike().name;
}

void Controller::setMirrorLinkProfile(const QString &name)
{
    if (name == mirrorLinkProfile() || !mirrorLinkProfiles().contains(name))
        return;
    m_settings.setValue(QStringLiteral("mirrorLink/profile"), name);
    m_settings.sync();
    // A running session switches too; the car picks it up the next time it
    // reads the description (head units repeat that every few seconds).
    if (m_mlSession) {
        for (const carfish::mirrorlink::Profile &p : carfish::mirrorlink::Profile::all())
            if (p.name == name)
                m_mlSession->setProfile(p);
        appendLog(tr("MirrorLink: describing the phone as \"%1\" from the car's next look").arg(name));
    }
    emit mirrorLinkProfileChanged();
}

bool Controller::mirrorLinkClaimCertified() const
{
    return m_settings.value(QStringLiteral("mirrorLink/claimCertified"), false).toBool();
}

void Controller::setMirrorLinkClaimCertified(bool on)
{
    if (on == mirrorLinkClaimCertified())
        return;
    m_settings.setValue(QStringLiteral("mirrorLink/claimCertified"), on);
    m_settings.sync();
    emit mirrorLinkClaimCertifiedChanged();
}

QString Controller::mirrorLinkCertPath() const
{
    return m_settings.value(QStringLiteral("mirrorLink/certPath")).toString();
}

void Controller::setMirrorLinkCertPath(const QString &path)
{
    const QString p = path.trimmed();
    if (p == mirrorLinkCertPath())
        return;
    m_settings.setValue(QStringLiteral("mirrorLink/certPath"), p);
    m_settings.sync();
    emit mirrorLinkCertPathChanged();
}

// The certificate file as the car will get it, or why it cannot be read.
static QByteArray readMirrorLinkCert(const QString &path, QString *problem)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        *problem = QObject::tr("cannot read %1").arg(path);
        return QByteArray();
    }
    const QByteArray data = f.read(64 * 1024 + 1).trimmed();
    if (data.size() > 64 * 1024)
        *problem = QObject::tr("%1 is larger than 64 KiB: not a certificate").arg(path);
    else if (data.isEmpty())
        *problem = QObject::tr("%1 is empty").arg(path);
    return problem->isEmpty() ? data : QByteArray();
}

QString Controller::mirrorLinkCertStatus() const
{
    const QString path = mirrorLinkCertPath();
    if (path.isEmpty())
        return QString();
    QString problem;
    const QByteArray data = readMirrorLinkCert(path, &problem);
    if (!problem.isEmpty())
        return tr("Problem: %1.").arg(problem);
    return tr("Ready: %n bytes, sent as they are when the car asks for the certificate.", "", data.size());
}

QString Controller::mirrorLinkUuid()
{
    QString uuid = m_settings.value(QStringLiteral("mirrorLink/uuid")).toString();
    if (QUuid(uuid).isNull()) {
        uuid = QUuid::createUuid().toString().mid(1, 36); // without the braces
        m_settings.setValue(QStringLiteral("mirrorLink/uuid"), uuid);
        m_settings.sync();
    }
    return uuid;
}

QString Controller::certPath() const
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return m_settings.value(QStringLiteral("certPath"), dir + QStringLiteral("/phone-cert.pem")).toString();
}

void Controller::setCertPath(const QString &path)
{
    if (path == certPath())
        return;
    m_settings.setValue(QStringLiteral("certPath"), path);
    emit certPathChanged();
    refreshCertStatus();
}

QString Controller::keyPath() const
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return m_settings.value(QStringLiteral("keyPath"), dir + QStringLiteral("/phone-key.pem")).toString();
}

void Controller::setKeyPath(const QString &path)
{
    if (path == keyPath())
        return;
    m_settings.setValue(QStringLiteral("keyPath"), path);
    emit keyPathChanged();
    refreshCertStatus();
}

void Controller::refreshCertStatus()
{
    const QString s = carfish::inspectCredentials(certPath(), keyPath()).summary(certPath(), keyPath());
    if (s == m_certStatus)
        return;
    m_certStatus = s;
    emit certStatusChanged();
}

QVariantList Controller::apps() const
{
    return m_apps->toVariantList();
}

QString Controller::navApp() const
{
    return m_settings.value(QStringLiteral("navApp")).toString();
}

void Controller::setNavApp(const QString &id)
{
    if (id == navApp())
        return;
    m_settings.setValue(QStringLiteral("navApp"), id);
    emit navAppChanged();
}

QString Controller::mediaApp() const
{
    return m_settings.value(QStringLiteral("mediaApp")).toString();
}

void Controller::setMediaApp(const QString &id)
{
    if (id == mediaApp())
        return;
    m_settings.setValue(QStringLiteral("mediaApp"), id);
    syncPreferredPlayer();
    emit mediaAppChanged();
}

// The chosen music player is also the one the car's now-playing pane shows
// when several players are open and none is playing.
void Controller::syncPreferredPlayer()
{
    QStringList hints;
    const QString id = mediaApp();
    if (const AppRegistry::Entry *e = id.isEmpty() ? nullptr : m_apps->find(id))
        hints << e->name << e->id << e->package;
    m_mpris->setPreferredPlayer(hints);
}

QString Controller::trafficKey() const
{
    return m_settings.value(QStringLiteral("trafficKey")).toString();
}

void Controller::setTrafficKey(const QString &text)
{
    const QString key = text.trimmed(); // pasted with a space, TomTom refuses it
    if (key == trafficKey())
        return;
    m_settings.setValue(QStringLiteral("trafficKey"), key);
    if (m_screen)
        m_screen->setTrafficKey(key);
    emit trafficKeyChanged();
    // TomTom routing and the TomTom map use this key too.
    syncMapServers();
    emit routingUrlChanged();
    if (tileProvider() == QLatin1String(TileProviders::kTomTom))
        emit tileKeyChanged();
}

bool Controller::trafficEnabled() const
{
    return m_settings.value(QStringLiteral("trafficEnabled"), true).toBool();
}

void Controller::setTrafficEnabled(bool on)
{
    if (on == trafficEnabled())
        return;
    m_settings.setValue(QStringLiteral("trafficEnabled"), on);
    m_settings.sync(); // write now: the app is often killed rather than quit cleanly
    if (m_screen)
        m_screen->setTrafficEnabled(on);
    emit trafficEnabledChanged();
}

static const QString kDefaultRoutingUrl = QStringLiteral("https://router.project-osrm.org");

QVariantList Controller::tileProviders() const
{
    QVariantList out;
    for (const TileProvider &p : TileProviders::all()) {
        QVariantMap m;
        m[QStringLiteral("id")] = p.id;
        m[QStringLiteral("name")] = p.name;
        m[QStringLiteral("about")] = p.about;
        m[QStringLiteral("needsKey")] = p.needsKey();
        m[QStringLiteral("keySite")] = p.keySite;
        m[QStringLiteral("lookAhead")] = p.lookAhead > 0;
        m[QStringLiteral("night")] = !p.nightUrl.isEmpty();
        m[QStringLiteral("hiRes")] = !p.hiUrl.isEmpty();
        m[QStringLiteral("installed")] = p.id != QLatin1String(TileProviders::kOsmScout)
                                         || TileProviders::osmScoutInstalled();
        out.append(m);
    }
    return out;
}

// Settings from before the provider list had only a custom URL or nothing.
QString Controller::tileProvider() const
{
    const QString id = m_settings.value(QStringLiteral("tileProvider")).toString();
    if (id.isEmpty())
        return QString::fromLatin1(tileUrl().isEmpty() ? TileProviders::kOsm : TileProviders::kCustom);
    return TileProviders::find(id).id;
}

void Controller::setTileProvider(const QString &id)
{
    const QString known = TileProviders::find(id).id;
    if (known == tileProvider() && m_settings.contains(QStringLiteral("tileProvider")))
        return;
    m_settings.setValue(QStringLiteral("tileProvider"), known);
    m_settings.sync();
    m_refusedTileKey.clear(); // chosen again: worth another try
    syncMapServers();
    emit tileProviderChanged();
    emit tileKeyChanged();
}

QString Controller::tileKey() const
{
    const QString id = tileProvider();
    if (id == QLatin1String(TileProviders::kTomTom))
        return trafficKey();
    return m_settings.value(QStringLiteral("tileKeys/") + id).toString();
}

QString Controller::tileKeyId() const
{
    return tileProvider() + QLatin1Char(' ') + tileKey();
}

// A refused key may work by the next start: a new one can take a while to
// become valid, and a used-up quota comes back.
void Controller::retryTileKey()
{
    m_tileFailures.clear();
    if (m_refusedTileKey.isEmpty())
        return;
    m_refusedTileKey.clear();
    syncMapServers();
}

void Controller::onTileAnswer(int source, const QString &host, bool traffic, int status, int error)
{
    // Asked for before the provider or its key changed.
    if (!traffic && source != UaNetworkAccessManager::tileSource())
        return;
    if (status == 200 || status == 304) {
        if (!traffic)
            m_tileRefusals = 0;
        return;
    }
    if (status >= 300 && status < 400)
        return;
    // Each kind of failure once per start: the host and the status, never
    // the address (where the car is, and the key).
    const QString what = traffic ? QStringLiteral("traffic tiles") : QStringLiteral("tiles");
    const QString line = status ? QStringLiteral("map: %1: %2 answered HTTP %3").arg(what, host).arg(status)
                                : QStringLiteral("map: %1: no answer from %2 (network error %3)")
                                      .arg(what, host).arg(error);
    if (!m_tileFailures.contains(line)) {
        m_tileFailures.insert(line);
        appendLog(line);
    }
    // A few in a row, as a single tile can be refused for reasons of its own.
    if (traffic || (status != 401 && status != 403) || ++m_tileRefusals < 3)
        return;
    const TileProvider &p = TileProviders::find(tileProvider());
    if (m_tileFallback || !p.needsKey())
        return;
    appendLog(QStringLiteral("map: %1 refuses the API key (HTTP %2): showing OpenStreetMap instead")
                  .arg(p.name).arg(status));
    m_refusedTileKey = tileKeyId();
    syncMapServers();
}

bool Controller::tileHiRes() const
{
    return m_settings.value(QStringLiteral("tileHiRes"), true).toBool();
}

void Controller::setTileHiRes(bool on)
{
    if (on == tileHiRes())
        return;
    m_settings.setValue(QStringLiteral("tileHiRes"), on);
    syncMapServers();
    emit tileHiResChanged();
}

void Controller::setTileKey(const QString &key)
{
    const QString k = key.trimmed();
    if (k == tileKey())
        return;
    if (tileProvider() == QLatin1String(TileProviders::kTomTom)) {
        setTrafficKey(k);
        return;
    }
    m_settings.setValue(QStringLiteral("tileKeys/") + tileProvider(), k);
    syncMapServers();
    emit tileKeyChanged();
}

QString Controller::tileUrl() const
{
    return m_settings.value(QStringLiteral("tileUrl")).toString();
}

void Controller::setTileUrl(const QString &url)
{
    const QString u = url.trimmed();
    if (u == tileUrl())
        return;
    m_settings.setValue(QStringLiteral("tileUrl"), u);
    syncMapServers();
    emit tileUrlChanged();
}

QString Controller::routingUrl() const
{
    // Never chosen: TomTom's routing once there is a TomTom key (routes and
    // arrival times then follow live traffic), else the OSRM demo server.
    if (!m_settings.contains(QStringLiteral("routingUrl")))
        return trafficKey().isEmpty() ? QString() : QStringLiteral("tomtom");
    return m_settings.value(QStringLiteral("routingUrl")).toString();
}

void Controller::setRoutingUrl(const QString &url)
{
    const QString u = url.trimmed();
    if (u == routingUrl())
        return;
    m_settings.setValue(QStringLiteral("routingUrl"), u);
    syncMapServers();
    emit routingUrlChanged();
}

bool Controller::validTileUrl(const QString &url)
{
    const QString u = url.trimmed();
    return (u.startsWith(QLatin1String("https://")) || u.startsWith(QLatin1String("http://")))
        && u.contains(QLatin1String("{z}")) && u.contains(QLatin1String("{x}"))
        && u.contains(QLatin1String("{y}"));
}

// What the car map uses: the chosen tile provider when it is usable (its key
// is set and not refused, a custom URL is valid), else OpenStreetMap; the
// user's routing server when set, else the default. The tile template also tells the
// network layer which requests are base-map tiles, so every provider's tiles
// are cached, and the offline store which provider its downloads come from.
void Controller::syncMapServers()
{
    const TileProvider *p = &TileProviders::find(tileProvider());
    // The provider's tile URLs: day, night, and both in double resolution.
    // {key} takes the API key; a custom URL may hold {r}, which becomes
    // "@2x" for double resolution and nothing otherwise.
    QString tiles, night, hi, hiNight;
    bool refused = false;
    m_tileRefusals = 0;
    if (p->id == QLatin1String(TileProviders::kCustom)) {
        if (validTileUrl(tileUrl())) {
            const QString custom = tileUrl().trimmed();
            tiles = custom;
            tiles.remove(QLatin1String("{r}"));
            if (custom.contains(QLatin1String("{r}"))) {
                hi = custom;
                hi.replace(QLatin1String("{r}"), QLatin1String("@2x"));
            }
        }
    } else {
        tiles = p->url;
        night = p->nightUrl;
        hi = p->hiUrl;
        hiNight = p->hiNightUrl;
        if (tiles.contains(QLatin1String("{key}"))) {
            const QString key = tileKey();
            const QString enc = QString::fromLatin1(QUrl::toPercentEncoding(key));
            refused = !key.isEmpty() && m_refusedTileKey == tileKeyId();
            if (key.isEmpty() || refused)
                tiles.clear();
            for (QString *t : { &tiles, &night, &hi, &hiNight })
                t->replace(QLatin1String("{key}"), enc);
        }
    }
    const bool fallback = tiles.isEmpty();
    if (fallback) {
        p = &TileProviders::find(QString::fromLatin1(TileProviders::kOsm));
        tiles = p->url;
        night = p->nightUrl;
        hi = p->hiUrl;
        hiNight = p->hiNightUrl;
    }
    if (!tileHiRes()) {
        hi.clear();
        hiNight.clear();
    }
    const QString route = routingUrl().trimmed();
    const bool routeOk = route.startsWith(QLatin1String("https://")) || route.startsWith(QLatin1String("http://"));
    UaNetworkAccessManager::setTileTemplates({ tiles, night, hi, hiNight }, p->cacheGraceDays);
    if (m_screen) {
        CarScreen::TileSource source;
        source.url = tiles;
        source.nightUrl = night;
        source.hiUrl = hi;
        source.hiNightUrl = hiNight;
        source.attribution = p->attribution;
        source.maxZoom = p->maxZoom;
        source.lookAhead = p->lookAhead;
        m_screen->setTileSource(source);
        // "tomtom": TomTom's routing, which needs the traffic key.
        if (route == QLatin1String("tomtom") && !trafficKey().isEmpty())
            m_screen->setRoutingUrl(route);
        else
            m_screen->setRoutingUrl(routeOk ? route : kDefaultRoutingUrl);
    }
    TileStore::Source src;
    src.set = p->id;
    if (p->id == QLatin1String(TileProviders::kCustom)) {
        // One set of stored tiles per custom server, whatever key its URL carries.
        const QString base = tiles.section(QLatin1Char('?'), 0, 0);
        src.set += QLatin1Char('-') + QString::fromLatin1(
            QCryptographicHash::hash(base.toUtf8(), QCryptographicHash::Sha1).toHex().left(10));
    }
    src.name = p->name;
    src.url = tiles;
    src.maxZoom = p->maxZoom;
    src.bulkLimit = p->bulkLimit;
    src.byteLimit = p->byteLimit;
    src.note = p->offlineNote;
    src.parallel = p->parallel;
    src.sizeFactor = p->sizeFactor;
    m_tiles->setSource(src);
    if (p->id == QLatin1String(TileProviders::kOsmScout))
        wakeOsmScout();
    if (fallback != m_tileFallback || refused != m_tileKeyRefused) {
        m_tileFallback = fallback;
        m_tileKeyRefused = refused;
        emit tileFallbackChanged();
    }
}

// OSM Scout Server starts on a call to its D-Bus name and stays up while a
// caller that said Connect() is on the bus. Harmless when it isn't installed.
void Controller::wakeOsmScout()
{
    QDBusConnection::sessionBus().asyncCall(
        QDBusMessage::createMethodCall(QStringLiteral("io.github.rinigus.OSMScoutServer"),
                                       QStringLiteral("/io/github/rinigus/OSMScoutServer"),
                                       QStringLiteral("io.github.rinigus.OSMScoutServer"),
                                       QStringLiteral("Connect")));
}

void Controller::onOsmScout(int event)
{
    switch (event) {
    case OsmScoutTiles::NoServer:
        // Comes every 10 s while tiles wait for it: closed by the user, or
        // still starting.
        if (!m_osmScoutDown)
            appendLog(QStringLiteral("map: OSM Scout Server doesn't answer%1")
                          .arg(TileProviders::osmScoutInstalled() ? QStringLiteral(", starting it")
                                                                  : QStringLiteral(": it isn't installed")));
        m_osmScoutDown = true;
        wakeOsmScout();
        break;
    case OsmScoutTiles::Serving:
        m_osmScoutDown = false;
        appendLog(QStringLiteral("map: vector tiles from OSM Scout Server"));
        break;
    case OsmScoutTiles::PicturesOnly:
        m_osmScoutDown = false;
        appendLog(QStringLiteral("map: OSM Scout Server has picture tiles only, using those"));
        break;
    case OsmScoutTiles::NoTiles:
        m_osmScoutDown = false;
        appendLog(QStringLiteral("map: OSM Scout Server has no map tiles: choose its default profile"));
        break;
    case OsmScoutTiles::NoMapHere:
        appendLog(QStringLiteral("map: OSM Scout Server has no detailed map for a part of the view"));
        break;
    }
}

double Controller::batteryCapacityKwh() const
{
    return m_settings.value(QStringLiteral("batteryCapacityKwh"), 0.0).toDouble();
}

void Controller::setBatteryCapacityKwh(double kwh)
{
    kwh = qBound(0.0, kwh, 500.0);
    if (qFuzzyCompare(kwh + 1.0, batteryCapacityKwh() + 1.0))
        return;
    m_settings.setValue(QStringLiteral("batteryCapacityKwh"), kwh);
    m_settings.sync();
    if (m_screen)
        m_screen->setEvCapacityKwh(kwh);
    if (m_session)
        m_session->setBatteryCapacityKwh(kwh);
    emit batteryCapacityKwhChanged();
}

// ----------------------------------------------------------- car screen
// Corrections for a head unit that describes its screen wrongly, kept per car
// under carScreen/<car name>/{adjust,report}/.

static const char *const kScreenSides[] = { "left", "top", "right", "bottom" };

static QString screenGroup(const QString &car)
{
    return QStringLiteral("carScreen/") + QString::fromLatin1(QUrl::toPercentEncoding(car));
}

static carfish::Session::ScreenAdjust toScreenAdjust(const QVariantMap &m)
{
    carfish::Session::ScreenAdjust a;
    a.overrideMargins = m.value(QStringLiteral("override")).toBool();
    a.margins = QMargins(qMax(0, m.value(QStringLiteral("left")).toInt()),
                         qMax(0, m.value(QStringLiteral("top")).toInt()),
                         qMax(0, m.value(QStringLiteral("right")).toInt()),
                         qMax(0, m.value(QStringLiteral("bottom")).toInt()));
    a.touch = carfish::TouchMapper::Source(qBound(0, m.value(QStringLiteral("touch")).toInt(), 3));
    return a;
}

QVariantMap Controller::screenReport() const
{
    QVariantMap m;
    const QString g = screenGroup(m_screenCar) + QStringLiteral("/report/");
    const int w = m_settings.value(g + QStringLiteral("frameWidth"), 0).toInt();
    m.insert(QStringLiteral("known"), !m_screenCar.isEmpty() && w > 0);
    m.insert(QStringLiteral("frameWidth"), w);
    m.insert(QStringLiteral("frameHeight"), m_settings.value(g + QStringLiteral("frameHeight"), 0).toInt());
    for (const char *side : kScreenSides)
        m.insert(QLatin1String(side), m_settings.value(g + QLatin1String(side), 0).toInt());
    m.insert(QStringLiteral("panelWidth"), m_settings.value(g + QStringLiteral("panelWidth"), 0).toInt());
    m.insert(QStringLiteral("panelHeight"), m_settings.value(g + QStringLiteral("panelHeight"), 0).toInt());
    return m;
}

QVariantMap Controller::screenAdjust() const
{
    QVariantMap m;
    const QString g = screenGroup(m_screenCar) + QStringLiteral("/adjust/");
    m.insert(QStringLiteral("override"), m_settings.value(g + QStringLiteral("override"), false).toBool());
    for (const char *side : kScreenSides)
        m.insert(QLatin1String(side), m_settings.value(g + QLatin1String(side), 0).toInt());
    m.insert(QStringLiteral("touch"), m_settings.value(g + QStringLiteral("touch"), 0).toInt());
    return m;
}

void Controller::setScreenAdjust(const QVariantMap &adjust)
{
    if (m_screenCar.isEmpty())
        return;
    const carfish::Session::ScreenAdjust a = toScreenAdjust(adjust);
    const QString g = screenGroup(m_screenCar) + QStringLiteral("/adjust/");
    m_settings.setValue(g + QStringLiteral("override"), a.overrideMargins);
    m_settings.setValue(g + QStringLiteral("left"), a.margins.left());
    m_settings.setValue(g + QStringLiteral("top"), a.margins.top());
    m_settings.setValue(g + QStringLiteral("right"), a.margins.right());
    m_settings.setValue(g + QStringLiteral("bottom"), a.margins.bottom());
    m_settings.setValue(g + QStringLiteral("touch"), int(a.touch));
    m_settings.sync();
    if (m_session && m_screenCarConnected)
        m_session->setScreenAdjust(a);
    emit screenAdjustChanged();
}

void Controller::resetScreenAdjust()
{
    if (m_screenCar.isEmpty())
        return;
    m_settings.remove(screenGroup(m_screenCar) + QStringLiteral("/adjust"));
    m_settings.sync();
    if (m_session && m_screenCarConnected)
        m_session->setScreenAdjust(carfish::Session::ScreenAdjust());
    emit screenAdjustChanged();
}

bool Controller::screenCalibrating() const
{
    return m_screen->calibrating();
}

void Controller::setScreenCalibrating(bool on)
{
    if (on == m_screen->calibrating())
        return;
    m_screen->setCalibrating(on);
    emit screenCalibratingChanged();
}

bool Controller::mapTilt() const
{
    return m_settings.value(QStringLiteral("mapTilt"), false).toBool();
}
void Controller::setMapTilt(bool on)
{
    if (on == mapTilt())
        return;
    m_settings.setValue(QStringLiteral("mapTilt"), on);
    m_settings.sync();
    if (m_screen)
        m_screen->setMapTilt(on);
}
bool Controller::mapHeadingUp() const
{
    return m_settings.value(QStringLiteral("mapHeadingUp"), false).toBool();
}

void Controller::setMapHeadingUp(bool on)
{
    if (on == mapHeadingUp())
        return;
    m_settings.setValue(QStringLiteral("mapHeadingUp"), on);
    m_settings.sync();
    if (m_screen)
        m_screen->setMapHeadingUp(on);
}

void Controller::refreshApps()
{
    m_apps->refresh();
    emit appsChanged();
}

QString Controller::appName(const QString &id) const
{
    return m_apps->name(id);
}

bool Controller::launchApp(const QString &id)
{
    const bool ok = m_apps->launch(id);
    appendLog(ok ? tr("launched %1").arg(appName(id)) : tr("could not launch %1").arg(id));
    return ok;
}

// Start the chosen navigation/media apps as background backends when a session
// begins, so the car UI (MPRIS now-playing, map) has live data behind it.
void Controller::launchBackendApps()
{
    const QString nav = navApp();
    const QString media = mediaApp();
    if (!media.isEmpty())
        launchApp(media);
    if (!nav.isEmpty() && nav != media)
        launchApp(nav);
}

void Controller::start(int mode)
{
    // Only an automatic start aims at one car; a start from the UI tries all.
    const QString target = m_wirelessTarget;
    m_wirelessTarget.clear();
    if (m_running)
        return;
    m_mode = mode;
    retryTileKey();
    m_settings.setValue(QStringLiteral("mode"), mode);
    emit modeChanged();

    // The cert/key live in phone storage, supplied by the user (never bundled).
    // Fail early with a readable reason instead of a raw OpenSSL error later.
    refreshCertStatus();
    const carfish::CredentialInfo cred = carfish::inspectCredentials(certPath(), keyPath());
    if (!cred.usable()) {
        appendLog(cred.summary(certPath(), keyPath()));
        setState(tr("Cannot start — check the certificate"));
        return;
    }

    m_running = true;
    m_quitTimer.stop();
    emit runningChanged();
    // Every start, with its connection: a log without it could not tell a
    // wired try that the car never answered from no try at all.
    appendLog(tr("starting Android Auto: %1")
                  .arg(mode == Wireless ? QStringLiteral("wireless (Bluetooth + WiFi)")
                       : mode == Usb ? QStringLiteral("USB") : QStringLiteral("TCP server")));

    // Bring up the chosen navigation/media apps as backends for the car UI.
    launchBackendApps();

    switch (mode) {
    case Wireless: {
        m_wireless = new carfish::WirelessSetup(this);
        m_wireless->setIdentity(wirelessIdentity());
        m_wireless->setTarget(target);
        m_sessionDevice = target;
        connect(m_wireless, &carfish::WirelessSetup::status, this, [this](const QString &s) {
            setState(s);
            appendLog(s);
        });
        connect(m_wireless, &carfish::WirelessSetup::log, this, &Controller::appendLog);
        connect(m_wireless, &carfish::WirelessSetup::failed, this, [this](const QString &r) {
            appendLog(tr("Wireless setup failed: %1").arg(r));
            setState(tr("Waiting for head unit"));
        });
        connect(m_wireless, &carfish::WirelessSetup::readyForProjection, this, [this](const QString &host, quint16 port) {
            startSession(carfish::TcpTransport::client(host, port, this));
        });
        QString error;
        if (!m_wireless->start(&error)) {
            endSession(error);
            return;
        }
        setState(tr("Waiting for paired head unit over Bluetooth"));
        break;
    }
    case Usb: {
        // Wired AA. The car is the USB host; the privileged helper waits for
        // the car's AOA START and rebuilds the gadget as a FunctionFS accessory
        // (18d1:2d00), then hands us the FunctionFS mount dir to drive AAP over.
        // The kernel's /dev/usb_accessory chardev does NOT re-enumerate on these
        // devices, so a direct read of it gets no AAP bytes — hence the switch.
        setState(tr("Waiting for the car (USB)"));
        m_usbHelper = new carfish::UsbGadgetClient(this);
        connect(m_usbHelper, &carfish::UsbGadgetClient::log, this, &Controller::appendLog);
        m_usbSwitchTimer.setSingleShot(true);
        m_usbSwitchTimer.setInterval(12000);
        m_usbSwitchTimer.disconnect(this);
        connect(&m_usbSwitchTimer, &QTimer::timeout, this, [this] {
            appendLog(tr("USB: the switch to accessory mode did not finish within 12 s "
                         "(phone USB stuck?). Unplug and replug the cable; details: "
                         "devel-su journalctl -b -u carfish-helper"));
            setState(tr("USB switch stuck: replug the cable"));
        });
        connect(m_usbHelper, &carfish::UsbGadgetClient::startRequested, this, [this](const QString &model) {
            m_usbAuto = false; // a car answered: no auto-start timeout any more
            m_usbAutoTimer.stop();
            // ... and no going back to wireless: the cable is this car's. Left
            // set, the wait for the car after the drive's last session took
            // it for a port without Android Auto and started wireless again,
            // for a car that had gone, and Carfish never closed.
            m_resumeWireless = false;
            m_resumeDevice.clear();
            appendLog(tr("USB: car started Android Auto (%1)").arg(model));
            setState(tr("Switching USB to accessory mode"));
            m_usbSwitchTimer.start();
        });
        connect(m_usbHelper, &carfish::UsbGadgetClient::failed, this, [this](const QString &r) {
            m_usbSwitchTimer.stop();
            appendLog(tr("USB bring-up failed: %1").arg(r));
            setState(tr("Waiting for the car (USB)"));
        });
        connect(m_usbHelper, &carfish::UsbGadgetClient::ready, this, [this](const QString &ffsDir) {
            m_usbSwitchTimer.stop();
            appendLog(tr("USB accessory gadget ready (%1)").arg(ffsDir));
            m_usbUnasked = false;
            startUsbSession(ffsDir);
        });
        // The car has the phone on its USB and does not ask for Android Auto:
        // the helper put the accessory there all the same (a head unit that
        // got "yes" from the phone's kernel once, with Carfish not waiting,
        // does not ask again). Whether the car takes it shows in its first
        // bytes; without them the helper takes it away again (retracted).
        connect(m_usbHelper, &carfish::UsbGadgetClient::unasked, this, [this](const QString &ffsDir) {
            appendLog(tr("USB: the car has not asked for Android Auto; coming to it as an accessory anyway (%1)")
                          .arg(ffsDir));
            setState(tr("Trying the car without its request (USB)"));
            m_usbUnasked = true;
            // An automatic start gives up 15 s after the plug: this try gets its time.
            if (m_usbAuto && m_usbAutoTimer.remainingTime() < 12000)
                m_usbAutoTimer.start(12000);
            startUsbSession(ffsDir);
        });
        connect(m_usbHelper, &carfish::UsbGadgetClient::retracted, this, [this](const QString &why) {
            if (!m_usbUnasked)
                return;
            appendLog(tr("USB: the car did not take the accessory (%1); waiting for it to ask").arg(why));
            dropUnaskedSession();
        });
        m_usbHelper->start();
        break;
    }
    case TcpServer:
        setState(tr("Listening on port %1").arg(kHeadUnitServerPort));
        startSession(carfish::TcpTransport::server(kHeadUnitServerPort, this));
        break;
    }
}

// A wired session on the accessory the helper built. The car's first bytes
// are reported back: an accessory the car did not ask for stays only then.
void Controller::startUsbSession(const QString &ffsDir)
{
    auto *transport = new carfish::UsbFfsTransport(ffsDir, this);
    auto once = std::make_shared<QMetaObject::Connection>();
    *once = connect(transport, &carfish::Transport::dataReceived, this, [this, once] {
        disconnect(*once);
        if (m_usbHelper)
            m_usbHelper->carAnswered();
        if (!m_usbUnasked)
            return;
        m_usbUnasked = false;
        // As when the car asks (startRequested): the cable is this car's.
        m_usbAuto = false;
        m_usbAutoTimer.stop();
        m_resumeWireless = false;
        m_resumeDevice.clear();
        appendLog(tr("USB: the car talks to the accessory: Android Auto without its start request"));
    });
    startSession(transport);
}

// The car said nothing to the accessory it had not asked for. The helper goes
// on waiting for the car, and so do we: only this try's session goes.
void Controller::dropUnaskedSession()
{
    m_usbUnasked = false;
    leaveCar();
    keepCarScene();
    setState(tr("Waiting for the car (USB)"));
}

void Controller::startSession(carfish::Transport *transport)
{
    if (m_session)
        m_session->deleteLater();
    if (m_transport)
        m_transport->deleteLater();
    m_transport = transport;
    // An on-phone map server may have been closed since the app started.
    if (!m_tileFallback && tileProvider() == QLatin1String(TileProviders::kOsmScout))
        wakeOsmScout();

    carfish::Session::Config cfg;
    cfg.certPath = certPath();
    cfg.keyPath = keyPath();
    cfg.label = QStringLiteral("Carfish");
    cfg.deviceName = QStringLiteral("Sailfish OS");
    cfg.icon = carfishIcon();
    // Over USB the car doesn't know which phone this is until we say so on its
    // Bluetooth channel, as the stock phone does; some head units keep their
    // own screen until then. A wireless car already knows us (it was paired to
    // start the session), so its pairing is left alone.
    cfg.bluetoothPairing = m_mode == Usb;
    // The car's voice button can belong to SailAssist, an assistant app that
    // is not published yet: it then opens and closes the cabin microphone
    // itself (VoiceAssistant). Off unless "voiceAssistant=true" is set by
    // hand in carfish.conf and SailAssist is installed; without both the
    // button has no effect, as before. Recording the microphone to a file
    // instead is a test of the audio path, for whoever sets that by hand in
    // carfish.conf.
    const bool recordMic = m_settings.value(QStringLiteral("recordMicrophone"), false).toBool();
    const bool assistant = !recordMic && m_settings.value(QStringLiteral("voiceAssistant"), false).toBool()
            && VoiceAssistant::installed();
    cfg.voiceKeyOpensMicrophone = recordMic;
    // Media audio from the phone's players ("none", for the desktop simulator:
    // no media audio channel at all).
    AudioSource *audio = nullptr;
    if (m_audioDevice != QLatin1String("none")) {
        audio = new AudioSource;
        if (!m_audioDevice.isEmpty())
            audio->setDevice(m_audioDevice);
        // No media while a phone call is up (its voice is on Bluetooth HFP).
        audio->setCallActive(m_phone->hasCall());
        connect(m_phone, &PhoneManager::callChanged, audio,
                [this, audio] { audio->setCallActive(m_phone->hasCall()); });
    }
    // The session owns its streams; the car UI renderer (m_screen) stays ours.
    CarVideoStream *video = new CarVideoStream(m_screen, m_carQml);
    if (hwEncoder()) {
        video->setHardwareEncoder(true);
        // The encoder starts with every video start of the session (the car
        // showing its own screen stops the video in between), and each time
        // it is on record until it has run a while or stopped in good order.
        connect(video, &CarVideoStream::hardwareEncoderStarting, this, [this] { markHwEncoderTrying(true); });
        connect(video, &CarVideoStream::hardwareEncoderWorks, this, [this] { m_hwSettled.start(); });
        connect(video, &CarVideoStream::hardwareEncoderStopped, this, [this] {
            m_hwSettled.stop();
            markHwEncoderTrying(false);
        });
        connect(video, &CarVideoStream::hardwareEncoderFailed, this, [this](const QString &why) {
            // It answered: no need to suspect it of taking the phone down.
            // But a car is no place to try again: it stays off.
            m_hwSettled.stop();
            markHwEncoderTrying(false);
            setHwEncoderState(false, tr("Switched off: with the car it was no use (%1).").arg(why));
        });
    }
    carfish::Session *session = new carfish::Session(transport, cfg, video, audio, this);
    m_session = session;
    session->setBatteryCapacityKwh(batteryCapacityKwh());
    // Car screen adjustments are per car: the car names itself before its
    // video is set up, so its adjustment is in place for the first frame.
    connect(session, &carfish::Session::carIdentified, this, [this, session](const QString &name) {
        m_screenCar = name.isEmpty() ? QStringLiteral("Unnamed car") : name;
        m_screenCarConnected = true;
        m_settings.setValue(QStringLiteral("carScreen/last"), m_screenCar);
        m_settings.sync();
        session->setScreenAdjust(toScreenAdjust(screenAdjust()));
        emit screenCarChanged();
        emit screenReportChanged();
        emit screenAdjustChanged();
    });
    connect(session, &carfish::Session::screenReported, this,
            [this](const QSize &frame, const QMargins &m, const QSize &panel) {
        if (m_screenCar.isEmpty())
            return;
        const QString g = screenGroup(m_screenCar) + QStringLiteral("/report/");
        m_settings.setValue(g + QStringLiteral("frameWidth"), frame.width());
        m_settings.setValue(g + QStringLiteral("frameHeight"), frame.height());
        m_settings.setValue(g + QStringLiteral("left"), m.left());
        m_settings.setValue(g + QStringLiteral("top"), m.top());
        m_settings.setValue(g + QStringLiteral("right"), m.right());
        m_settings.setValue(g + QStringLiteral("bottom"), m.bottom());
        m_settings.setValue(g + QStringLiteral("panelWidth"), panel.width());
        m_settings.setValue(g + QStringLiteral("panelHeight"), panel.height());
        m_settings.sync();
        emit screenReportChanged();
    });
    if (cfg.bluetoothPairing) {
        // The phone's side of the pairing the car may start (BlueZ).
        if (!m_btPairer) {
            m_btPairer = new carfish::BluetoothPairer(this);
            connect(m_btPairer, &carfish::BluetoothPairer::log, this, &Controller::appendLog);
        }
        m_btPairer->attach(session);
    }
    m_sessionClock.start();
    connect(session, &carfish::Session::stateChanged, this, &Controller::setState);
    connect(session, &carfish::Session::logMessage, this, &Controller::appendLog);
    if (assistant) {
        auto *voice = new VoiceAssistant(session, m_mpris);
        connect(voice, &VoiceAssistant::log, this, &Controller::appendLog);
        appendLog(tr("voice button: handed to SailAssist"));
    }
    // Steering-wheel media buttons drive the chosen media app over MPRIS.
    connect(session, &carfish::Session::mediaKey, m_mpris, &MprisController::handleMediaKey);

    // The head unit's touch screen and night-mode sensor drive the car UI.
    connect(session, &carfish::Session::touch, m_screen,
            [this](carfish::Session::TouchAction action, const QPointF &pos) {
                m_screen->touch(action == carfish::Session::TouchDown ? CarScreen::Press
                                : action == carfish::Session::TouchUp ? CarScreen::Release
                                                                      : CarScreen::Move,
                                pos);
            });
    connect(session, &carfish::Session::nightMode, m_screen, &CarScreen::setNightMode);
    // Driving status (0 = unrestricted, i.e. parked) gates the Entertainment pane.
    connect(session, &carfish::Session::drivingStatus, m_screen, &CarScreen::setDrivingStatus);
    // Reflect an explicit play/pause key in the car UI at once. Not
    // "play-pause": that forced the icon to "playing" on every press; the real
    // state comes from the player (MPRIS) a moment later.
    connect(session, &carfish::Session::mediaKey, m_screen, [this](const QString &action) {
        if (action == QLatin1String("play") || action == QLatin1String("pause"))
            m_screen->setCarProperty(QStringLiteral("playing"), action == QLatin1String("play"));
    });

    // Turn-by-turn from the map UI -> the car's instrument cluster.
    if (auto *nav = qobject_cast<NavBridge *>(m_screen->navBridge())) {
        connect(nav, &NavBridge::updated, session, [session, nav] {
            session->updateNavigation(nav->toUpdate());
        });
        session->updateNavigation(nav->toUpdate());
    }

    // The car's microphone (voice button), only when asked for above: recorded
    // to a WAV file. A voice assistant / telephony uplink can attach to
    // MicReceiver::pcm().
    if (recordMic) {
        auto *mic = new MicReceiver(session);
        connect(session, &carfish::Session::microphoneStarted, mic, [this, mic](int rate, int channels) {
            const QString wav = QDir::homePath() + QStringLiteral("/carfish-mic.wav");
            QString err;
            if (!mic->begin(rate, channels, wav, &err))
                appendLog(tr("microphone capture error: %1").arg(err));
            else
                appendLog(tr("microphone: recording to %1").arg(wav));
        });
        connect(session, &carfish::Session::microphoneData, mic, &MicReceiver::feed);
        connect(session, &carfish::Session::microphoneStopped, mic, &MicReceiver::end);
    }

    // Game sound has to follow the picture, but cars keep a long queue of
    // media audio (a Mach-E held a second of it). While a game plays, ask the
    // session to keep the queue short; music gets its cushion back after.
    // CARFISH_GAME_AUDIO_MS tunes it (0 = leave the car's queue alone).
    auto gameAudio = [this] {
        if (!m_session)
            return;
        const int ms = qEnvironmentVariableIsSet("CARFISH_GAME_AUDIO_MS")
                ? qEnvironmentVariableIntValue("CARFISH_GAME_AUDIO_MS") : 150;
        m_session->setAudioLatencyTarget(m_games->running() && !m_games->paused() ? ms : 0);
    };
    connect(m_games, &DoomGame::runningChanged, m_session.data(), gameAudio);
    connect(m_games, &DoomGame::pausedChanged, m_session.data(), gameAudio);
    gameAudio();

    // The car's speed -> the map, for the stretches without GPS. In reverse it
    // is negative, which the map has no use for.
    connect(m_session.data(), &carfish::Session::carSpeed, m_screen,
            [this](double metresPerSecond) { m_screen->setCarSpeed(qMax(0.0, metresPerSecond)); });

    // The car's position -> the map, which picks between it and the phone's GPS.
    connect(m_session.data(), &carfish::Session::carLocation, m_screen,
            [this](const carfish::CarLocation &l) {
                emit m_screen->carFix(l.latitude, l.longitude, l.accuracy, l.speed, l.bearing);
            });

    // What the car runs on -> chargers or petrol stations on the map.
    connect(m_session.data(), &carfish::Session::energySource,
            m_screen, &CarScreen::setEnergySource);
    // Car fuel/energy level (EV battery + range) -> the map UI, for a
    // battery-at-arrival estimate alongside the ETA.
    connect(m_session.data(), &carfish::Session::energyStatus, m_screen,
            [this](int pct, int rangeKm, bool electric, bool low) {
                m_screen->setEnergy(pct, rangeKm, electric, low);
            });

    // Telephony: report call state to the head unit so an incoming/active call
    // shows inside Android Auto (call audio stays on Bluetooth HFP), and let the
    // head unit's answer/reject (and CALL/ENDCALL wheel buttons) drive the phone.
    auto pushCall = [this]() {
        if (!m_session)
            return;
        int state = 3; // PhoneStatus INACTIVE
        if (m_phone->hasCall())
            state = m_phone->incoming() ? 4 /*INCOMING*/ : 1 /*IN_CALL*/;
        m_session->updateCall(state, m_phone->callNumber(), m_phone->callName());
    };
    connect(m_phone, &PhoneManager::callChanged, m_session.data(), pushCall);
    connect(m_session.data(), &carfish::Session::phoneChannelReady, m_session.data(), pushCall);
    connect(m_session.data(), &carfish::Session::phoneAnswer, m_phone, &PhoneManager::answer);
    connect(m_session.data(), &carfish::Session::phoneReject, m_phone, &PhoneManager::hangup);
    // Now playing -> the car's own screens (when it advertises the service; the
    // session caches and replays once the channel opens, so push right away).
    connect(m_mpris, &MprisController::changed, m_session.data(), [this] {
        pushMediaMetadata();
        pushMediaStatus();
    });
    connect(m_mpris, &MprisController::positionChanged, m_session.data(), [this] { pushMediaStatus(); });
    connect(m_session.data(), &carfish::Session::finished, this, [this](const QString &reason) {
        appendLog(tr("Session ended: %1").arg(reason));
        if (m_mode == Usb && m_running && m_usbUnasked && m_usbHelper) {
            // The try on a car that had not asked (see the unasked handler):
            // the helper is still waiting for the car.
            dropUnaskedSession();
        } else if (m_mode == Wireless && m_running && m_wireless) {
            // Auto-reconnect: re-arm the wireless bring-up so a dropped car comes
            // back on its own, without a manual Stop/Start. Stays registered with
            // BlueZ throughout; the next readyForProjection replaces the session.
            setState(tr("Reconnecting to head unit"));
            // This connection is finished, though the car's end may not know
            // it: close it now, not when the next one is up.
            leaveCar();
            keepCarScene();
            m_wireless->retrySoon();
        } else if (m_mode == Usb && m_running && m_session && m_session->reachedCar()) {
            // The car dropped a running wired session (some cars reset USB or
            // restart Android Auto now and then). Wait for it to come back
            // instead of leaving the user to press Start; a session that lasted
            // a while resets the retry budget.
            // Two quick tries for a one-off drop, then slower ones: a Honda
            // that had just booted failed five sessions in a row and only
            // behaved two minutes after the first.
            static const int kRetryDelaysMs[] = {1500, 1500, 5000, 10000, 20000, 20000, 20000, 20000};
            static const int kRetries = int(sizeof(kRetryDelaysMs) / sizeof(kRetryDelaysMs[0]));
            if (m_sessionClock.elapsed() > 30000)
                m_usbReconnects = 0;
            const bool again = m_usbReconnects < kRetries;
            endSession(reason, again);
            if (again) {
                const int delay = kRetryDelaysMs[m_usbReconnects];
                ++m_usbReconnects;
                m_usbReconnectPending = true;
                appendLog(tr("USB: reconnecting to the car in %1 s (attempt %2 of %3)")
                              .arg(delay / 1000.0, 0, 'g', 2).arg(m_usbReconnects).arg(kRetries));
                setState(tr("Reconnecting to the car (USB)"));
                QTimer::singleShot(delay, this, [this] {
                    if (!m_usbReconnectPending || m_running)
                        return;
                    m_usbReconnectPending = false;
                    m_usbAutoPrevMode = Usb;
                    start(Usb);
                    if (!m_running)
                        return;
                    // No car within 30 s (cable pulled): give normal USB back.
                    m_usbAuto = true;
                    m_usbAutoTimer.start(30000);
                });
            }
        } else {
            endSession(reason);
        }
    });
    // Re-scan MPRIS now so the now-playing pane reflects whatever is already
    // playing; later appearances are caught live via NameOwnerChanged.
    m_mpris->refresh();
    appendLog(m_mpris->hasPlayer()
                  ? tr("media backend: a player is there")
                  : tr("media backend: no MPRIS player yet"));

    pushMediaMetadata();
    pushMediaStatus();

    appendLog(tr("Starting session over %1 (Carfish %2)").arg(transport->describe(), version()));
    m_session->start();
    // Look for a Bluetooth ambient-light kit once the projection has settled
    // (an LE scan during the wireless AA bring-up would compete for the radio).
    QTimer::singleShot(8000, this, [this] {
        if (m_session)
            m_leds->start();
    });
}

void Controller::startMirrorLink(const QString &localAddress)
{
    m_wirelessTarget.clear();
    if (m_running)
        return;
    // No certificate here: MirrorLink has none to offer (the car shows an
    // uncertified phone only while parked).
    m_running = true;
    m_quitTimer.stop();
    m_mlActive = true;
    retryTileKey();
    emit runningChanged();
    launchBackendApps();
    appendLog(tr("MirrorLink (experimental) starting, Carfish %1").arg(version()));

    if (!localAddress.isEmpty()) {
        startMirrorLinkSession(QString(), localAddress);
        return;
    }

    // The car is the USB host and expects a network adapter with a DHCP
    // server behind it: the root helper rebuilds the gadget (CDC-NCM),
    // addresses it and serves the car. Unlike Android Auto the USB changes
    // at once, not when the car asks.
    setState(tr("MirrorLink: switching the USB to a network"));
    m_mlUsb = new carfish::MirrorLinkGadgetClient(this);
    connect(m_mlUsb, &carfish::MirrorLinkGadgetClient::log, this, &Controller::appendLog);
    connect(m_mlUsb, &carfish::MirrorLinkGadgetClient::failed, this, [this](const QString &r) {
        appendLog(tr("MirrorLink USB bring-up failed: %1").arg(r));
        endSession(tr("MirrorLink USB failed: %1").arg(r));
    });
    connect(m_mlUsb, &carfish::MirrorLinkGadgetClient::ready, this,
            [this](const QString &interface, const QString &address) {
        m_usbSwitchTimer.stop();
        startMirrorLinkSession(interface, address);
    });
    connect(m_mlUsb, &carfish::MirrorLinkGadgetClient::carAddress, this, [this](const QString &address) {
        appendLog(tr("MirrorLink: the car joined the USB network (%1)").arg(address));
        // The first announcements went out before the car could hear them.
        if (m_mlSession)
            m_mlSession->announce();
    });
    connect(m_mlUsb, &carfish::MirrorLinkGadgetClient::usbCommand, this, [this](const QString &version) {
        appendLog(tr("MirrorLink: the car asked for MirrorLink %1 over USB").arg(version));
        m_usbAuto = false; // a MirrorLink car answered
        m_usbAutoTimer.stop();
    });
    // Nothing on the car's side of the cable talks to the phone: no setting
    // here can help, only another cable or USB socket. The helper's log line
    // (it arrives through log()) says what the port looks like.
    m_mlNoHost = false;
    connect(m_mlUsb, &carfish::MirrorLinkGadgetClient::noUsbHost, this, [this] {
        m_mlNoHost = true;
        setState(tr("MirrorLink: the car does not answer on USB. Check the cable (it must carry data) "
                    "and use the car's USB socket for phones"));
    });
    connect(m_mlUsb, &carfish::MirrorLinkGadgetClient::busState, this, [this](const QString &state) {
        if (!m_mlNoHost || state == QLatin1String("not attached") || state == QLatin1String("suspended"))
            return;
        m_mlNoHost = false;
        setState(tr("MirrorLink: the car is on the USB cable now"));
    });
    // The helper answers Start only with signals: one that is not running,
    // or too old to know MirrorLink, says nothing at all.
    m_usbSwitchTimer.setSingleShot(true);
    m_usbSwitchTimer.setInterval(20000);
    m_usbSwitchTimer.disconnect(this);
    connect(&m_usbSwitchTimer, &QTimer::timeout, this, [this] {
        appendLog(tr("MirrorLink: the USB network did not come up within 20 s. Is carfish-helper "
                     "running and up to date? Details: devel-su journalctl -b -u carfish-helper"));
        endSession(tr("MirrorLink: no answer from carfish-helper"));
    });
    m_usbSwitchTimer.start();
    m_mlUsb->start();
}

void Controller::startMirrorLinkSession(const QString &interface, const QString &address)
{
    if (m_mlSession) {
        m_mlSession->disconnect(this);
        m_mlSession->shutdown();
        m_mlSession->deleteLater();
    }
    if (!m_tileFallback && tileProvider() == QLatin1String(TileProviders::kOsmScout))
        wakeOsmScout();

    carfish::MirrorLinkSession::Config cfg;
    cfg.interface = interface;
    cfg.address = address;
    cfg.friendlyName = QStringLiteral("Carfish");    // the car's application list shows it
    cfg.manufacturer = QStringLiteral("Carfish");
    cfg.modelName = QStringLiteral("Sailfish OS");
    cfg.modelNumber = version();
    cfg.uuid = mirrorLinkUuid();
    cfg.icon = carfishIcon();
    const QString profile = mirrorLinkProfile();
    for (const carfish::mirrorlink::Profile &p : carfish::mirrorlink::Profile::all())
        if (p.name == profile)
            cfg.profile = p;
    // Report the phone's applications as certified so the car shows the
    // picture while driving; off unless switched on on the main page (see
    // carfish-lib's docs/security.md for what it does and does not do).
    cfg.claimCertified = mirrorLinkClaimCertified();
    // The operator's own certificate, for a bench unit set up to trust it.
    if (!mirrorLinkCertPath().isEmpty()) {
        QString problem;
        cfg.appCertificate = readMirrorLinkCert(mirrorLinkCertPath(), &problem);
        appendLog(problem.isEmpty()
                  ? tr("MirrorLink: application certificate from %1 (%2 bytes)")
                        .arg(mirrorLinkCertPath()).arg(cfg.appCertificate.size())
                  : tr("MirrorLink: no application certificate sent: %1").arg(problem));
    }
    // The car's keyboard layout and language follow the phone's.
    const QStringList locale = QLocale::system().name().split(QLatin1Char('_'));
    if (locale.size() == 2 && locale.at(0).size() == 2 && locale.at(1).size() == 2) {
        cfg.language = locale.at(0);
        cfg.country = locale.at(1);
    }

    // The session owns the stream; the car UI renderer (m_screen) stays ours.
    auto *session = new carfish::MirrorLinkSession(cfg, new CarScreenStream(m_screen, m_carQml), this);
    m_mlSession = session;
    connect(session, &carfish::MirrorLinkSession::stateChanged, this, &Controller::setState);
    connect(session, &carfish::MirrorLinkSession::logMessage, this, &Controller::appendLog);
    connect(session, &carfish::MirrorLinkSession::headUnitIdentified, this,
            [this](const QString &manufacturer, const QString &model) {
        appendLog(tr("MirrorLink: the car is %1 %2").arg(manufacturer, model).trimmed());
    });
    connect(session, &carfish::MirrorLinkSession::stageChanged, this,
            [this](carfish::MirrorLinkSession::Stage stage) {
        // Only a MirrorLink car sends its client profile: no more auto-start
        // timeout (see startUsbAuto()).
        if (stage >= carfish::MirrorLinkSession::ProfileSet && m_usbAuto) {
            m_usbAuto = false;
            m_usbAutoTimer.stop();
        }
    });
    connect(session, &carfish::MirrorLinkSession::screenConnected, this, [this] {
        appendLog(tr("MirrorLink: the car is showing the phone"));
        m_mpris->refresh();
    });
    connect(session, &carfish::MirrorLinkSession::screenDisconnected, this, [this](const QString &reason) {
        appendLog(tr("MirrorLink: the car stopped showing the phone (%1)").arg(reason));
        // It said "parked" (or not) on this connection only. The session goes
        // on, and the next one has to say it again before a game may run.
        m_games->stop();
        m_screen->setDrivingStatus(-1);
    });
    connect(session, &carfish::MirrorLinkSession::blocked, this, [this](bool blocked, const QString &reason) {
        // Expected while moving: the phone has no CCC certificate.
        appendLog(blocked ? tr("MirrorLink: the car hides the picture: %1").arg(reason)
                          : tr("MirrorLink: the car shows the picture again"));
        setState(blocked ? tr("MirrorLink: the car hides the phone while driving")
                         : tr("MirrorLink: on the car's screen"));
    });

    // Touch is in framebuffer pixels, which are the car UI's.
    connect(session, &carfish::MirrorLinkSession::touch, m_screen,
            [this](carfish::MirrorLinkSession::TouchAction action, const QPointF &pos) {
                m_screen->touch(action == carfish::MirrorLinkSession::TouchDown ? CarScreen::Press
                                : action == carfish::MirrorLinkSession::TouchUp ? CarScreen::Release
                                                                                : CarScreen::Move,
                                pos);
            });
    connect(session, &carfish::MirrorLinkSession::nightMode, m_screen, &CarScreen::setNightMode);
    // Restricted = the car is moving; the Entertainment pane needs "parked".
    connect(session, &carfish::MirrorLinkSession::drivingMode, m_screen,
            [this](bool restricted) { m_screen->setDrivingStatus(restricted ? 1 : 0); });
    // The car's media keys drive the player over MPRIS (sound is on Bluetooth).
    connect(session, &carfish::MirrorLinkSession::mediaKey, m_mpris, &MprisController::handleMediaKey);
    connect(session, &carfish::MirrorLinkSession::mediaKey, m_screen, [this](const QString &action) {
        if (action == QLatin1String("play") || action == QLatin1String("pause"))
            m_screen->setCarProperty(QStringLiteral("playing"), action == QLatin1String("play"));
    });
    connect(session, &carfish::MirrorLinkSession::phoneAnswer, m_phone, &PhoneManager::answer);
    connect(session, &carfish::MirrorLinkSession::phoneReject, m_phone, &PhoneManager::hangup);

    m_mpris->refresh();
    QString error;
    if (!session->start(&error)) {
        appendLog(tr("MirrorLink: cannot start: %1").arg(error));
        endSession(tr("MirrorLink: %1").arg(error));
        return;
    }
    appendLog(tr("MirrorLink: waiting for the car on %1%2")
                  .arg(address, interface.isEmpty() ? QString() : QStringLiteral(" (%1)").arg(interface)));
    QTimer::singleShot(8000, this, [this] {
        if (m_mlSession)
            m_leds->start();
    });
}

void Controller::stop()
{
    // The Stop button leaves no other trace, and a session that ends without
    // a reason in the log reads like a fault.
    if (m_running)
        appendLog(tr("stopped: %1").arg(mirrorLinkRunning() ? QStringLiteral("MirrorLink")
                                        : m_session ? QStringLiteral("Android Auto was running")
                                                    : QStringLiteral("Android Auto was still connecting")));
    m_usbReconnectPending = false;
    m_usbReconnects = 0; // the user's own Stop/Start gets the full retry budget again
    m_resumeWireless = false;
    endSession(tr("stopped"));
}

// stop() leaves ending the car UI to the event loop (releaseCarScene()), and
// after exec() there is none. The scene then lived on until the controller was
// deleted, after the phone UI had taken the QML engine with it, and Silica
// crashed on the way out (a user's log, closed during a session).
void Controller::closeDown()
{
    stop();
    m_screen->stop();
}

void Controller::startPreview(const QSize &size, int fps, int density)
{
    // Render the car UI headlessly and save frames to a PNG so the projected
    // screen can be checked on the desk (no head unit required). Handy for
    // verifying the map, now-playing pane, etc. without a car.
    QString error;
    connect(m_screen, &CarScreen::frameReady, this, &Controller::savePreviewFrame,
            Qt::UniqueConnection);
    if (!m_screen->start(m_carQml, size, fps, &error, QRect(), QMargins(), density)) {
        appendLog(tr("preview failed: %1").arg(error));
        return;
    }
    m_previewFrames = 0;
    m_screen->setPreviewTools(true); // carScreen.snapshot() / tap() for test scenes
    // Preview stills of the Entertainment pane need a "parked" car.
    if (qEnvironmentVariableIsSet("CARFISH_PREVIEW_PARKED"))
        m_screen->setDrivingStatus(0);
    setState(tr("Preview (%1x%2)").arg(size.width()).arg(size.height()));
    appendLog(tr("preview rendering %1 -> ~/carfish-preview.png").arg(m_carQml.toString()));
    // Once the map has had time to load, run the no-input nav self-test so the
    // preview exercises geocoding + routing end to end.
    QTimer::singleShot(5000, this, [this] {
        if (m_screen) m_screen->setCarProperty(QStringLiteral("previewTest"), true);
    });
}

void Controller::savePreviewFrame(const QImage &rgba)
{
    // Give the scene a moment to load tiles/art, then snapshot roughly once a
    // second (overwriting), so the PNG reflects a settled frame.
    ++m_previewFrames;
    if (m_previewFrames < 10 || m_previewFrames % 5 != 0)
        return;
    const QString path = QDir::homePath() + QStringLiteral("/carfish-preview.png");
    if (rgba.save(path, "PNG") && m_previewFrames % 25 == 0)
        appendLog(tr("preview frame %1 saved").arg(m_previewFrames));
}

// A session's video stream only suspends the car UI when it stops, because it
// stops every time the car shows its own screen and the UI (a running route,
// most of all) has to be there when the car comes back. Once the session is
// over nothing comes back: end the scene, and with it its GPS and map traffic.
// A moment later, not from inside the session's own signals: tearing the
// QQuickWindow down runs pending deleteLater()s at once.
void Controller::releaseCarScene()
{
    QTimer::singleShot(0, m_screen, [this] {
        if (m_screen->suspended())
            m_screen->stop();
    });
}

// The link to the car dropped and is being set up again: the route being
// driven must be there when the picture comes back. It is, for as long as the
// scene lives; the map goes on following the GPS in it. Counted from the first
// drop, over all tries, until the car takes the picture again.
void Controller::keepCarScene()
{
    if (m_screen->suspended() && !m_sceneKept.isActive())
        m_sceneKept.start();
}

void Controller::leaveCar()
{
    if (m_screenCarConnected) {
        m_screenCarConnected = false;
        emit screenCarChanged();
    }
    if (m_session) {
        m_session->disconnect(this);
        m_session->shutdown();
        m_session->deleteLater();
        m_session = nullptr;
        // The session is over and Carfish is still here.
        if (m_settings.contains(QStringLiteral("hwEncoderTrying"))) {
            m_hwSettled.stop();
            markHwEncoderTrying(false);
        }
    }
    if (m_transport) {
        m_transport->stop();
        m_transport->deleteLater();
        m_transport = nullptr;
    }
    // No car, no game: and the next car must report "parked" afresh.
    m_games->stop();
    m_screen->setDrivingStatus(-1);
    m_screen->setCarSpeed(-1);
}

void Controller::endSession(const QString &reason, bool keepScene)
{
    m_usbAutoTimer.stop();
    m_usbAuto = false;
    if (m_mlSession) {
        m_mlSession->disconnect(this);
        m_mlSession->shutdown(); // says goodbye to the car
        m_mlSession->deleteLater();
        m_mlSession = nullptr;
    }
    if (m_mlUsb) {
        m_mlUsb->disconnect(this);
        m_mlUsb->stop(); // restores usb-moded / the normal USB gadget
        m_mlUsb->deleteLater();
        m_mlUsb = nullptr;
    }
    leaveCar();
    if (keepScene) {
        keepCarScene();
    } else {
        m_sceneKept.stop();
        releaseCarScene();
    }
    if (m_wireless) {
        m_wireless->stop();
        m_wireless->deleteLater();
        m_wireless = nullptr;
    }
    m_usbSwitchTimer.stop();
    m_leds->stop();
    m_usbUnasked = false;
    if (m_usbHelper) {
        // The helper puts the normal USB gadget (usb-moded) back, at once or,
        // after a session with the car and the cable still in, when it is pulled.
        m_usbHelper->stop();
        m_usbHelper->deleteLater();
        m_usbHelper = nullptr;
    }
    m_mlActive = false;
    if (m_running) {
        m_running = false;
        emit runningChanged();
    }
    setState(tr("Idle (%1)").arg(reason));
}

void Controller::setState(const QString &state)
{
    if (m_state == state)
        return;
    m_state = state;
    emit stateChanged();
}

// Logs written before positions and personal details were left out: blank them
// once, in place. Only the owner may read them.
void Controller::scrubOldLog()
{
    const bool places = !m_logLocation && !m_settings.value(QStringLiteral("logScrubbed"), false).toBool();
    const bool personal = !m_settings.value(QStringLiteral("logScrubbedPersonal"), false).toBool();
    if (!places && !personal)
        return;
    if (places)
        m_settings.setValue(QStringLiteral("logScrubbed"), true);
    m_settings.setValue(QStringLiteral("logScrubbedPersonal"), true);
    for (const QString &path : { kLogFile, kLogFile + QStringLiteral(".1") }) {
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
            continue;
        const QString text = QString::fromUtf8(f.readAll());
        f.close();
        QString clean = places ? redactLocation(text) : text;
        clean = redactPersonal(clean);
        f.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
        if (clean != text && f.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text))
            f.write(clean.toUtf8());
    }
}

void Controller::appendLog(const QString &rawLine)
{
    const QString line = m_logLocation ? rawLine : redactLocation(rawLine);
    qCInfo(lcCtl).noquote() << line; // journal on device
    if (QFileInfo(kLogFile).size() > kMaxLogBytes) {
        QFile::remove(kLogFile + QStringLiteral(".1"));
        QFile::rename(kLogFile, kLogFile + QStringLiteral(".1"));
    }
    QFile f(kLogFile);
    const bool fresh = !f.exists();
    if (f.open(QIODevice::Append | QIODevice::Text)) {
        if (fresh)
            f.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
        QTextStream(&f) << QDateTime::currentDateTime().toString(Qt::ISODate) << QLatin1Char(' ') << line << QLatin1Char('\n');
    }
    m_log.append(QTime::currentTime().toString(QStringLiteral("hh:mm:ss ")) + line);
    while (m_log.size() > kMaxLogLines)
        m_log.removeFirst();
    emit logChanged();
}

// ------------------------------------------------------------ now playing (car)

void Controller::pushMediaStatus()
{
    if (!m_session)
        return;
    // MediaPlaybackStatus.State: STOPPED 1, PLAYING 2, PAUSED 3.
    const int state = !m_mpris->hasPlayer() ? 1 : m_mpris->playing() ? 2 : 3;
    m_session->updateMediaStatus(state, m_mpris->playerName(), int(m_mpris->position()));
}

void Controller::pushMediaMetadata()
{
    if (!m_session)
        return;
    if (m_mpris->artUrl() != m_coverUrl)
        loadCoverArt(m_mpris->artUrl()); // async for http; re-pushes when done
    m_session->updateMediaMetadata(m_mpris->title(), m_mpris->artist(), m_mpris->album(),
                                   m_coverPng, int(m_mpris->duration()));
}

void Controller::loadCoverArt(const QString &url)
{
    m_coverUrl = url;
    m_coverPng.clear();
    if (m_coverReply)
        m_coverReply->abort();
    if (url.isEmpty())
        return;
    const QUrl u = QUrl::fromUserInput(url);
    if (u.isLocalFile()) {
        setCoverArt(QImage(u.toLocalFile()));
        return;
    }
    if (u.scheme() != QLatin1String("http") && u.scheme() != QLatin1String("https"))
        return;
    if (!m_net)
        m_net = new QNetworkAccessManager(this);
    QNetworkReply *reply = m_net->get(QNetworkRequest(u));
    m_coverReply = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply, url] {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError || url != m_coverUrl)
            return;
        setCoverArt(QImage::fromData(reply->readAll()));
        pushMediaMetadata();
    });
}

// The car takes a PNG of at most 256x256 (Gearhead rejects anything else).
// Shrink further if the PNG is large, to keep the message light.
void Controller::setCoverArt(const QImage &img)
{
    m_coverPng.clear();
    if (img.isNull())
        return;
    for (int side : { 256, 192, 128 }) {
        const QImage scaled = (img.width() > side || img.height() > side)
                ? img.scaled(side, side, Qt::KeepAspectRatio, Qt::SmoothTransformation) : img;
        QByteArray png;
        QBuffer buf(&png);
        buf.open(QIODevice::WriteOnly);
        if (!scaled.save(&buf, "PNG"))
            return;
        m_coverPng = png;
        if (png.size() <= 64 * 1024)
            break;
    }
}
