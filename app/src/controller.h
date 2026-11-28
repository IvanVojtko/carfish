#pragma once

#include <QByteArray>
#include <QObject>
#include <QPointer>
#include <QSettings>
#include <QSize>
#include <QElapsedTimer>
#include <QTimer>
#include <QUrl>
#include <QVariantList>

class QImage;

class AppRegistry;
class CarScreen;
class MprisController;
class PhoneManager;
class LedController;
class QQmlEngine;
class QQmlNetworkAccessManagerFactory;
class Transport;
class UsbHelperClient;
class WirelessSetup;
namespace aap { class Session; }

// Glue between the phone UI and the projection pipeline.
class QNetworkAccessManager;
class QNetworkReply;

class Controller : public QObject
{
    Q_OBJECT
    Q_PROPERTY(int mode READ mode NOTIFY modeChanged)
    Q_PROPERTY(bool running READ running NOTIFY runningChanged)
    Q_PROPERTY(QString state READ state NOTIFY stateChanged)
    Q_PROPERTY(QString log READ log NOTIFY logChanged)
    Q_PROPERTY(QString certPath READ certPath WRITE setCertPath NOTIFY certPathChanged)
    Q_PROPERTY(QString keyPath READ keyPath WRITE setKeyPath NOTIFY keyPathChanged)
    Q_PROPERTY(QString certStatus READ certStatus NOTIFY certStatusChanged)
    Q_PROPERTY(QVariantList apps READ apps NOTIFY appsChanged)
    Q_PROPERTY(QString navApp READ navApp WRITE setNavApp NOTIFY navAppChanged)
    Q_PROPERTY(QString mediaApp READ mediaApp WRITE setMediaApp NOTIFY mediaAppChanged)
    Q_PROPERTY(bool autoStart READ autoStart WRITE setAutoStart NOTIFY autoStartChanged)
    // Open Carfish and start wired Android Auto when a USB cable is plugged in.
    Q_PROPERTY(bool usbAutoStart READ usbAutoStart WRITE setUsbAutoStart NOTIFY usbAutoStartChanged)
    Q_PROPERTY(QString trafficKey READ trafficKey WRITE setTrafficKey NOTIFY trafficKeyChanged)
    Q_PROPERTY(bool trafficEnabled READ trafficEnabled WRITE setTrafficEnabled NOTIFY trafficEnabledChanged)
    // Map tiles and routing server; "" = the defaults (OpenStreetMap tiles,
    // the public OSRM demo server). tileUrl is a template with {z} {x} {y}
    // (and optionally {s}); an API key goes in the URL.
    Q_PROPERTY(QString tileUrl READ tileUrl WRITE setTileUrl NOTIFY tileUrlChanged)
    Q_PROPERTY(QString routingUrl READ routingUrl WRITE setRoutingUrl NOTIFY routingUrlChanged)
    Q_PROPERTY(double batteryCapacityKwh READ batteryCapacityKwh WRITE setBatteryCapacityKwh NOTIFY batteryCapacityKwhChanged)
public:
    enum Mode { Wireless = 0, Usb = 1, TcpServer = 2 };
    Q_ENUM(Mode)

    explicit Controller(QQmlEngine *engine, QObject *parent = nullptr);
    ~Controller() override;

    int mode() const { return m_mode; }
    bool running() const { return m_running; }
    QString state() const { return m_state; }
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
    bool autoStart() const;
    void setAutoStart(bool on);
    bool usbAutoStart() const;
    void setUsbAutoStart(bool on);
    // A USB cable was plugged in (helper signal, or the app was launched for
    // it with --usb-autostart): try wired Android Auto for a short while.
    // launched = the app was started just for this, so it closes again if no
    // car answers (e.g. the cable goes to a computer).
    void startUsbAuto(bool launched);
    QString trafficKey() const;
    void setTrafficKey(const QString &key);
    bool trafficEnabled() const;
    void setTrafficEnabled(bool on);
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
    // EV usable battery capacity (kWh), entered by the user; 0 = not set.
    double batteryCapacityKwh() const;
    void setBatteryCapacityKwh(double kwh);

    void setCarQml(const QUrl &url) { m_carQml = url; }
    // PulseAudio source for car media audio ("" = default loopback capture,
    // "none" = no media audio). For the desktop simulator, so a test run doesn't
    // reroute this PC's players.
    void setAudioDevice(const QString &dev) { m_audioDevice = dev; }

    Q_INVOKABLE void start(int mode);
    Q_INVOKABLE void stop();
    // Render the car UI off-car and dump frames to ~/carfish-preview.png,
    // so the projected screen (map etc.) can be inspected on the desk without a
    // head unit. No transport, no session, no credentials needed.
    Q_INVOKABLE void startPreview(const QSize &size = QSize(1920, 1080), int fps = 5);
    Q_INVOKABLE void refreshCertStatus();
    Q_INVOKABLE void refreshApps();
    Q_INVOKABLE QString appName(const QString &id) const;
    Q_INVOKABLE bool launchApp(const QString &id);

signals:
    void modeChanged();
    void runningChanged();
    void stateChanged();
    void logChanged();
    void certPathChanged();
    void keyPathChanged();
    void certStatusChanged();
    void appsChanged();
    void navAppChanged();
    void mediaAppChanged();
    void autoStartChanged();
    void usbAutoStartChanged();
    void trafficKeyChanged();
    void trafficEnabledChanged();
    void tileUrlChanged();
    void routingUrlChanged();
    void batteryCapacityKwhChanged();

public:
    // Durable log line (carfish.log, journal and the in-app log).
    void appendLog(const QString &line);

private slots:
    void onCablePlugged();

private:
    void syncUsbAutoStartUnit();
    void syncPreferredPlayer();
    void syncMapServers();                 // effective tile/routing URLs to the car map           // tell MPRIS which player the user chose
    void setState(const QString &state);
    void scrubOldLog();
    void startSession(Transport *transport);
    void endSession(const QString &reason);
    void launchBackendApps();
    void migrateLegacySettings();          // carry pre-rename ("sailfishauto") settings over
    void savePreviewFrame(const QImage &rgba); // write the preview PNG (throttled)
    void checkAutoStart();                 // poll for a connected car
    bool usbCarConnected() const;          // AOA gadget actively configured by a head unit
    bool aaHeadUnitConnected() const;      // a paired BlueZ device advertising AA is connected

    QQmlEngine *m_engine;
    QSettings m_settings;
    bool m_logLocation = false; // keep GPS positions in the log (setting logLocation)
    bool m_usbAuto = false;         // the running USB attempt was started by a cable plug
    bool m_usbAutoLaunched = false; // ... and the app was launched just for it
    int m_usbAutoPrevMode = 0;      // the mode to put back if no car answers
    QTimer m_usbAutoTimer;
    int m_usbReconnects = 0;            // automatic USB reconnects in a row
    bool m_usbReconnectPending = false; // one is scheduled (cancelled by Stop)
    QElapsedTimer m_sessionClock;       // since the current session started
    AppRegistry *m_apps;
    MprisController *m_mpris;
    PhoneManager *m_phone;
    LedController *m_leds;
    int m_mode = Wireless;
    bool m_running = false;
    QString m_state;
    QString m_certStatus;
    QStringList m_log;
    QString m_audioDevice;
    // Now playing for the car's own screens (MediaPlaybackStatusService).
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
    QQmlNetworkAccessManagerFactory *m_namFactory = nullptr; // sets the OSM User-Agent
    WirelessSetup *m_wireless = nullptr;
    UsbHelperClient *m_usbHelper = nullptr; // wired AA: privileged gadget switch
    // Started when the car requests Android Auto over USB; fires if the helper
    // never reports ready/failed (a gadget switch stuck in the kernel).
    QTimer m_usbSwitchTimer;
    QPointer<Transport> m_transport;
    QPointer<aap::Session> m_session;

    QTimer m_autoDetect;       // polls for a car when auto-start is enabled
    bool m_carPresent = false; // edge-trigger: only auto-start on connect
    int m_previewFrames = 0;   // frames seen in preview mode (for throttling)
};
