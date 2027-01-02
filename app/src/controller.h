#pragma once

#include <QByteArray>
#include <QDBusAbstractAdaptor>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QSettings>
#include <QSize>
#include <QElapsedTimer>
#include <QTimer>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>

class QImage;

class AppRegistry;
class CarScreen;
class HwEncoderTest;
class TileStore;
class DoomGame;
class MprisController;
class PhoneManager;
class LedController;
class QQmlEngine;
class QQmlNetworkAccessManagerFactory;
namespace carfish {
class BluetoothPairer;
class MirrorLinkGadgetClient;
class MirrorLinkSession;
class Session;
class Transport;
class UsbGadgetClient;
class WirelessSetup;
}

// Glue between the phone UI and the projection pipeline.
class QNetworkAccessManager;
class QNetworkReply;

class Controller : public QObject
{
    Q_OBJECT
    Q_PROPERTY(int mode READ mode NOTIFY modeChanged)
    // What the phone speaks to the car: Android Auto or MirrorLink (Protocol).
    // CarPlay is only a placeholder on the phone page, never a value here.
    Q_PROPERTY(int protocol READ protocol WRITE setProtocol NOTIFY protocolChanged)
    // The MirrorLink session is the one running (else Android Auto, if any).
    Q_PROPERTY(bool mirrorLinkRunning READ mirrorLinkRunning NOTIFY runningChanged)
    // How the phone describes itself to a MirrorLink car: one of
    // mirrorLinkProfiles (carfish::mirrorlink::Profile names). Head units
    // differ; one that lists the phone but never shows it may take another.
    Q_PROPERTY(QStringList mirrorLinkProfiles READ mirrorLinkProfiles CONSTANT)
    Q_PROPERTY(QString mirrorLinkProfile READ mirrorLinkProfile WRITE setMirrorLinkProfile NOTIFY mirrorLinkProfileChanged)
    // Report the applications as certified (MirrorLinkSession::Config::
    // claimCertified): lifts the driving lock of a head unit that trusts what
    // the phone says. Off by default; applies from the next session.
    Q_PROPERTY(bool mirrorLinkClaimCertified READ mirrorLinkClaimCertified WRITE setMirrorLinkClaimCertified NOTIFY mirrorLinkClaimCertifiedChanged)
    // A file whose contents answer the car's certificate query as they are
    // (Config::appCertificate), for a bench unit set up to trust it; "" = none.
    // The status says whether it can be read, for the main page.
    Q_PROPERTY(QString mirrorLinkCertPath READ mirrorLinkCertPath WRITE setMirrorLinkCertPath NOTIFY mirrorLinkCertPathChanged)
    Q_PROPERTY(QString mirrorLinkCertStatus READ mirrorLinkCertStatus NOTIFY mirrorLinkCertPathChanged)
    Q_PROPERTY(bool running READ running NOTIFY runningChanged)
    Q_PROPERTY(QString state READ state NOTIFY stateChanged)
    // The app version (package version on RPM builds), shown on the main page.
    Q_PROPERTY(QString version READ version CONSTANT)
    Q_PROPERTY(QString log READ log NOTIFY logChanged)
    Q_PROPERTY(QString certPath READ certPath WRITE setCertPath NOTIFY certPathChanged)
    Q_PROPERTY(QString keyPath READ keyPath WRITE setKeyPath NOTIFY keyPathChanged)
    Q_PROPERTY(QString certStatus READ certStatus NOTIFY certStatusChanged)
    Q_PROPERTY(QVariantList apps READ apps NOTIFY appsChanged)
    Q_PROPERTY(QString navApp READ navApp WRITE setNavApp NOTIFY navAppChanged)
    Q_PROPERTY(QString mediaApp READ mediaApp WRITE setMediaApp NOTIFY mediaAppChanged)
    // Open Carfish and start wired Android Auto when a USB cable is plugged in.
    Q_PROPERTY(bool usbAutoStart READ usbAutoStart WRITE setUsbAutoStart NOTIFY usbAutoStartChanged)
    // The car picture encoded by the phone's hardware H.264 encoder instead
    // of the bundled software one. On where the phone has one, until it
    // proves no use: an encoder that gives a car no picture is given up for
    // the software encoder and switched off here. Switching it back on
    // tries it first (hwEncoderTesting), and it only goes on if video came
    // out. hwEncoderNote says why it is off, or how the try went.
    // hwEncoderPossible: the phone has what it takes.
    Q_PROPERTY(bool hwEncoder READ hwEncoder WRITE setHwEncoder NOTIFY hwEncoderChanged)
    Q_PROPERTY(bool hwEncoderTesting READ hwEncoderTesting NOTIFY hwEncoderChanged)
    Q_PROPERTY(QString hwEncoderNote READ hwEncoderNote NOTIFY hwEncoderChanged)
    Q_PROPERTY(bool hwEncoderPossible READ hwEncoderPossible CONSTANT)
    Q_PROPERTY(QString trafficKey READ trafficKey WRITE setTrafficKey NOTIFY trafficKeyChanged)
    Q_PROPERTY(bool trafficEnabled READ trafficEnabled WRITE setTrafficEnabled NOTIFY trafficEnabledChanged)
    // The map tile provider: one of tileProviders ([{id, name, about,
    // needsKey, keySite, installed}]) by id; tileKey is the API key of the
    // chosen one. A provider that can't be used yet (no key, a bad custom
    // URL) leaves OpenStreetMap on the map: tileFallback is then true. So does
    // one whose server refuses the key: tileKeyRefused is then true as well.
    // TomTom has one key for the map, routing and traffic: trafficKey.
    Q_PROPERTY(QVariantList tileProviders READ tileProviders CONSTANT)
    Q_PROPERTY(QString tileProvider READ tileProvider WRITE setTileProvider NOTIFY tileProviderChanged)
    Q_PROPERTY(QString tileKey READ tileKey WRITE setTileKey NOTIFY tileKeyChanged)
    Q_PROPERTY(bool tileFallback READ tileFallback NOTIFY tileFallbackChanged)
    Q_PROPERTY(bool tileKeyRefused READ tileKeyRefused NOTIFY tileFallbackChanged)
    // Double-resolution tiles where the provider has them: the car map then
    // shows text and roads twice the size (on by default).
    Q_PROPERTY(bool tileHiRes READ tileHiRes WRITE setTileHiRes NOTIFY tileHiResChanged)
    // The custom provider's URL: a template with {z} {x} {y} (and optionally
    // {s}); an API key goes in the URL. Routing server: "" = the public OSRM
    // demo server, "tomtom" = TomTom's routing with the traffic key (the
    // default once that key is set).
    Q_PROPERTY(QString tileUrl READ tileUrl WRITE setTileUrl NOTIFY tileUrlChanged)
    Q_PROPERTY(QString routingUrl READ routingUrl WRITE setRoutingUrl NOTIFY routingUrlChanged)
    Q_PROPERTY(double batteryCapacityKwh READ batteryCapacityKwh WRITE setBatteryCapacityKwh NOTIFY batteryCapacityKwhChanged)
    // The car map's saved places, for the phone's Destination page:
    // places = {home: {label, lat, lon}, work: {...}}, recentPlaces newest first.
    Q_PROPERTY(QVariantMap places READ places NOTIFY placesChanged)
    Q_PROPERTY(QVariantList recentPlaces READ recentPlaces NOTIFY placesChanged)
    // A destination sent to the car that no car screen has taken yet
    // ({label, lat, lon}; empty = none). Kept for two hours, also across a
    // restart, so it can be sent before getting into the car.
    Q_PROPERTY(QVariantMap sentDestination READ sentDestination NOTIFY sentDestinationChanged)
    // Car screen adjustments (Settings > Car screen), kept per car: for the
    // connected car, else the last one ("" before any car connected).
    Q_PROPERTY(QString screenCar READ screenCar NOTIFY screenCarChanged)
    Q_PROPERTY(bool screenCarConnected READ screenCarConnected NOTIFY screenCarChanged)
    // What that car said about its screen: {known, frameWidth, frameHeight,
    // left, top, right, bottom, panelWidth, panelHeight} (pixels).
    Q_PROPERTY(QVariantMap screenReport READ screenReport NOTIFY screenReportChanged)
    // {override, left, top, right, bottom, touch}; touch: 0 automatic,
    // 1 visible area, 2 touch panel, 3 video frame (TouchMapper::Source).
    Q_PROPERTY(QVariantMap screenAdjust READ screenAdjust NOTIFY screenAdjustChanged)
    // The Car screen page is open: outline the visible area and mark taps on
    // the car screen.
    Q_PROPERTY(bool screenCalibrating READ screenCalibrating WRITE setScreenCalibrating NOTIFY screenCalibratingChanged)
public:
    enum Mode { Wireless = 0, Usb = 1, TcpServer = 2 };
    Q_ENUM(Mode)
    enum Protocol { AndroidAuto = 0, MirrorLink = 1 };
    Q_ENUM(Protocol)

    explicit Controller(QQmlEngine *engine, QObject *parent = nullptr);
    ~Controller() override;

    int mode() const { return m_mode; }
    int protocol() const;
    void setProtocol(int protocol);
    bool mirrorLinkRunning() const { return m_mlActive; }
    QStringList mirrorLinkProfiles() const;
    QString mirrorLinkProfile() const;
    void setMirrorLinkProfile(const QString &name);
    bool mirrorLinkClaimCertified() const;
    void setMirrorLinkClaimCertified(bool on);
    QString mirrorLinkCertPath() const;
    void setMirrorLinkCertPath(const QString &path);
    QString mirrorLinkCertStatus() const;
    bool running() const { return m_running; }
    QString state() const { return m_state; }
    QString version() const;
    QString log() const { return m_log.join(QLatin1Char('\n')); }
    QString certPath() const;
    void setCertPath(const QString &path);
    QString keyPath() const;
    void setKeyPath(const QString &path);
    QString certStatus() const { return m_certStatus; }

    QVariantList apps() const;
    QString navApp() const;
    void setNavApp(const QString &id);
    QString mediaApp() const;
    void setMediaApp(const QString &id);
    bool usbAutoStart() const;
    void setUsbAutoStart(bool on);
    bool hwEncoder() const;
    void setHwEncoder(bool on);
    bool hwEncoderTesting() const { return m_hwTest != nullptr; }
    QString hwEncoderNote() const;
    bool hwEncoderPossible() const;
    // Try the hardware encoder with test pictures of `size`; hwEncoderTested()
    // has the outcome. apply: switch the setting on if it worked. savePath:
    // keep the H.264 it made there.
    void testHwEncoder(const QSize &size, bool apply, const QString &savePath = QString());
    // Automatic start (carfish-autostartd tells us over D-Bus, see AppAdaptor).
    // A car connected: mode "usb" (cable plugged into a USB host) or "wireless"
    // (a Bluetooth device whose rule is wireless; device = its BlueZ path).
    void carConnected(const QString &mode, const QString &device, const QString &name);
    // That car went away: stop its session, and close if opened just for it.
    void carDisconnected(const QString &mode, const QString &device);
    // The app was launched by carfish-autostartd (closes again when the car leaves).
    void setLaunchedForCar(bool on) { m_launchedForCar = on; }
    // Paired Bluetooth devices that may be cars, for the settings page:
    // [{address, path, name, androidAuto, connected, rule}], cars first.
    Q_INVOKABLE QVariantList btCars() const;
    // rule: "wireless" or "off".
    Q_INVOKABLE void setBtCarRule(const QString &address, const QString &rule);
    QString trafficKey() const;
    void setTrafficKey(const QString &text);
    bool trafficEnabled() const;
    void setTrafficEnabled(bool on);
    QVariantList tileProviders() const;
    QString tileProvider() const;
    void setTileProvider(const QString &id);
    QString tileKey() const;
    void setTileKey(const QString &key);
    bool tileFallback() const { return m_tileFallback; }
    bool tileKeyRefused() const { return m_tileKeyRefused; }
    bool tileHiRes() const;
    void setTileHiRes(bool on);
    QString tileUrl() const;
    void setTileUrl(const QString &url);
    QString routingUrl() const;
    void setRoutingUrl(const QString &url);
    // A tile URL the map can use: has {z}, {x} and {y}.
    Q_INVOKABLE static bool validTileUrl(const QString &url);
    // Map orientation chosen with the car map's compass button (false = north-up,
    // true = heading-up); persisted so it survives restarts like the traffic toggle.
    bool mapHeadingUp() const;
    void setMapHeadingUp(bool on);
    bool mapTilt() const;                  // the car map's 3D view (set from the car screen)
    void setMapTilt(bool on);
    // EV usable battery capacity (kWh), entered by the user; 0 = not set.
    double batteryCapacityKwh() const;
    void setBatteryCapacityKwh(double kwh);
    QString screenCar() const { return m_screenCar; }
    bool screenCarConnected() const { return m_screenCarConnected; }
    QVariantMap screenReport() const;
    QVariantMap screenAdjust() const;
    // Saved for screenCar and applied at once to its running session.
    Q_INVOKABLE void setScreenAdjust(const QVariantMap &adjust);
    Q_INVOKABLE void resetScreenAdjust();
    bool screenCalibrating() const;
    void setScreenCalibrating(bool on);

    void setCarQml(const QUrl &url) { m_carQml = url; }
    // PulseAudio source for car media audio ("" = default loopback capture,
    // "none" = no media audio). For the desktop simulator, so a test run doesn't
    // reroute this PC's players.
    void setAudioDevice(const QString &dev) { m_audioDevice = dev; }

    Q_INVOKABLE void start(int mode);
    // MirrorLink over USB: the helper turns the phone's USB into a network
    // and the car finds the phone on it. Experimental, not yet tried in a
    // car. localAddress (tests): no USB, serve on that address of this
    // machine, e.g. 127.0.0.1 for the library's tools/fake_ml_hu.py.
    Q_INVOKABLE void startMirrorLink(const QString &localAddress = QString());
    Q_INVOKABLE void stop();
    // stop(), and the car UI with it at once: for the end of the application.
    void closeDown();
    // Render the car UI off-car and dump frames to ~/carfish-preview.png,
    // so the projected screen (map etc.) can be inspected on the desk without a
    // head unit. No transport, no session, no credentials needed.
    Q_INVOKABLE void startPreview(const QSize &size = QSize(1920, 1080), int fps = 5, int density = 0);
    Q_INVOKABLE void refreshCertStatus();
    QVariantMap places() const;
    QVariantList recentPlaces() const;
    QVariantMap sentDestination() const;
    // Sends a place to the car screen, which shows the routes there.
    Q_INVOKABLE void sendDestination(const QString &label, double lat, double lon);
    Q_INVOKABLE void clearSentDestination();
    // Where the car map last was ({lat, lon}; empty = never): places near
    // it come first in the Destination page's search.
    Q_INVOKABLE QVariantMap mapPosition() const;
    // Links opened with Carfish (geo:). One with coordinates goes to the car;
    // one that only names a place opens the Destination page's search.
    void openUrls(const QStringList &urls);
    // geo:<lat>,<lon>[?q=<lat>,<lon>(<label>)] and geo:0,0?q=<address>.
    // True when it holds a place (lat, lon, label) or a query to search for.
    static bool parseGeoUri(const QString &url, double *lat, double *lon, QString *label, QString *query);
    Q_INVOKABLE void refreshApps();
    Q_INVOKABLE QString appName(const QString &id) const;
    Q_INVOKABLE bool launchApp(const QString &id);

signals:
    void modeChanged();
    void protocolChanged();
    void mirrorLinkProfileChanged();
    void mirrorLinkClaimCertifiedChanged();
    void mirrorLinkCertPathChanged();
    void runningChanged();
    void stateChanged();
    void logChanged();
    void certPathChanged();
    void keyPathChanged();
    void certStatusChanged();
    void appsChanged();
    void navAppChanged();
    void mediaAppChanged();
    void btCarsChanged();
    void usbAutoStartChanged();
    void hwEncoderChanged();
    void hwEncoderTested(bool works, const QString &detail);
    void trafficKeyChanged();
    void trafficEnabledChanged();
    void tileProviderChanged();
    void tileKeyChanged();
    void tileFallbackChanged();
    void tileHiResChanged();
    void tileUrlChanged();
    void routingUrlChanged();
    void batteryCapacityKwhChanged();
    void placesChanged();
    void sentDestinationChanged();
    // A link was opened with Carfish: bring the window forward. query: what
    // to search for on the Destination page ("" = a place went to the car).
    void linkOpened(const QString &query);
    void screenCarChanged();
    void screenReportChanged();
    void screenAdjustChanged();
    void screenCalibratingChanged();

public:
    // Durable log line (carfish.log, journal and the in-app log).
    void appendLog(const QString &line);

private:
    void startUsbAuto();                  // wired Android Auto for a plugged cable
    void syncAutostartService();          // the user unit running carfish-autostartd
    void setHwEncoderState(bool on, const QString &note);
    void markHwEncoderTrying(bool trying); // see the constructor
    void syncPreferredPlayer();
    void syncMapServers();                 // effective tile/routing URLs to the car map
    void wakeOsmScout();                   // start OSM Scout Server and keep it running
    bool m_osmScoutDown = false;
    void setState(const QString &state);
    void scrubOldLog();
    void startSession(carfish::Transport *transport);
    void startUsbSession(const QString &ffsDir); // on the helper's accessory gadget
    void dropUnaskedSession();                   // the car ignored an accessory it had not asked for
    void startMirrorLinkSession(const QString &interface, const QString &address);
    QString mirrorLinkUuid();              // stable per install: the car remembers the phone by it
    // keepScene: the car is expected back shortly (see keepCarScene()).
    void endSession(const QString &reason, bool keepScene = false);
    void leaveCar();        // end the session and its connection, and what holds only with a car
    void releaseCarScene(); // the session is over: end the car UI it left suspended
    void keepCarScene();    // the link dropped: keep the car UI, and its route, for a while
    void closeForCar();
    void launchBackendApps();
    void migrateLegacySettings();          // carry pre-rename ("sailfishauto") settings over
    void savePreviewFrame(const QImage &rgba); // write the preview PNG (throttled)

    QPointer<QQmlEngine> m_engine;     // the phone UI's goes before the controller
    QSettings m_settings;
    bool m_logLocation = false; // keep GPS positions in the log (setting logLocation)
    bool m_usbAuto = false;         // the running USB attempt was started by a cable plug
    bool m_usbUnasked = false;      // the wired session runs on an accessory the car has not asked for (yet)
    bool m_launchedForCar = false;  // the app was launched by carfish-autostartd
    int m_usbAutoPrevMode = 0;      // the mode to put back if no car answers
    QString m_wirelessTarget;       // next wireless start: only this BlueZ device
    QString m_sessionDevice;        // the device the running wireless session targets
    bool m_resumeWireless = false;  // USB took over from wireless: go back if no car answers
    QString m_resumeDevice;         // ... to this device
    QTimer m_usbAutoTimer;
    QTimer m_quitTimer;                 // closes an app that was opened for the car (closeForCar())
    mutable int m_hwPossible = -1;      // hwEncoderPossible(), -1 = not looked yet
    HwEncoderTest *m_hwTest = nullptr;  // the hardware encoder is being tried
    bool m_hwTestApply = false;
    QTimer m_hwSettled;                 // the hardware encoder has run this long in a session
    int m_usbReconnects = 0;            // automatic USB reconnects in a row
    bool m_usbReconnectPending = false; // one is scheduled (cancelled by Stop)
    QTimer m_sceneKept;                 // the car UI waits this long for the car to come back
    QElapsedTimer m_sessionClock;       // since the current session started
    AppRegistry *m_apps;
    MprisController *m_mpris;
    PhoneManager *m_phone;
    carfish::BluetoothPairer *m_btPairer = nullptr; // car-initiated Bluetooth pairing (USB sessions)
    LedController *m_leds;
    int m_mode = Wireless;
    bool m_running = false;
    QString m_state;
    QString m_certStatus;
    QStringList m_log;
    QString m_audioDevice;
    // Now playing for the car's own screens (MediaPlaybackStatusService).
    void migrateTomTomKey();
    QString tileKeyId() const;
    void retryTileKey();
    // An answer to a map or traffic tile request (see UaNetworkAccessManager).
    Q_INVOKABLE void onOsmScout(int event);      // an OsmScoutTiles::Event
    Q_INVOKABLE void onTileAnswer(int source, const QString &host, bool traffic, int status, int error);
    void pushMediaStatus();
    void pushMediaMetadata();
    void loadCoverArt(const QString &url);
    void setCoverArt(const QImage &img);
    QString m_coverUrl;          // artUrl the current m_coverPng belongs to
    QByteArray m_coverPng;       // <= 256x256 PNG for the car
    QNetworkAccessManager *m_net = nullptr;
    QPointer<QNetworkReply> m_coverReply;
    QUrl m_carQml = QUrl::fromLocalFile(QStringLiteral("/usr/share/carfish/carqml/CarMain.qml"));
    CarScreen *m_screen;
    TileStore *m_tiles;          // offline map areas; QML "tileStore"
    DoomGame *m_games = nullptr; // Entertainment pane (DOOM); QML "games"
    bool m_tileFallback = false; // the chosen provider isn't usable, OpenStreetMap shows
    bool m_tileKeyRefused = false; // ... because its server refused the key
    QString m_refusedTileKey;    // that key, with its provider (see tileKeyId())
    int m_tileRefusals = 0;      // refusals in a row, without a tile in between
    QSet<QString> m_tileFailures; // tile failures in the log since the last start
    QQmlNetworkAccessManagerFactory *m_namFactory = nullptr; // sets the OSM User-Agent
    carfish::WirelessSetup *m_wireless = nullptr;
    carfish::UsbGadgetClient *m_usbHelper = nullptr; // wired AA: privileged gadget switch
    carfish::MirrorLinkGadgetClient *m_mlUsb = nullptr; // MirrorLink: the USB network (helper)
    QPointer<carfish::MirrorLinkSession> m_mlSession;
    bool m_mlActive = false;                            // the running attempt is MirrorLink
    bool m_mlNoHost = false;                            // the "car does not answer on USB" hint is up
    // Started when the car requests Android Auto over USB; fires if the helper
    // never reports ready/failed (a gadget switch stuck in the kernel).
    QTimer m_usbSwitchTimer;
    QPointer<carfish::Transport> m_transport;
    QPointer<carfish::Session> m_session;
    QString m_screenCar;              // see the screenCar property
    bool m_screenCarConnected = false;

    int m_previewFrames = 0;   // frames seen in preview mode (for throttling)
};

// Session-bus face of the app (org.carfish.App, /org/carfish/App) for
// carfish-autostartd: a car connected or left.
class AppAdaptor : public QDBusAbstractAdaptor
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.carfish.App1")
public:
    explicit AppAdaptor(Controller *c) : QDBusAbstractAdaptor(c), m_c(c) {}

public slots:
    void CarConnected(const QString &mode, const QString &device, const QString &name)
    { m_c->carConnected(mode, device, name); }
    void CarDisconnected(const QString &mode, const QString &device)
    { m_c->carDisconnected(mode, device); }
    // Links handed over by the system (carfish-open-url.desktop).
    void OpenUrl(const QStringList &urls) { m_c->openUrls(urls); }

private:
    Controller *m_c;
};
