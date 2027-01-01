#pragma once

#include <QImage>
#include <QMargins>
#include <QElapsedTimer>
#include <QObject>
#include <QPointF>
#include <QRect>
#include <QSize>
#include <QString>
#include <QTimer>
#include <QUrl>
#include <QVariant>

#include <functional>

class QOffscreenSurface;
class QOpenGLContext;
class QOpenGLFramebufferObject;
class QQmlComponent;
class QQmlEngine;
class QQuickItem;
class QQuickRenderControl;
class QQuickWindow;

// Renders a dedicated QML scene (the "car UI") offscreen at the head unit's
// video resolution. Sailfish's compositor does not allow third party screen
// capture, so the projected UI is a separate scene rather than a mirror.
class CarScreen : public QObject
{
    Q_OBJECT
    // Effective night mode for the car UI: the head unit's night sensor when
    // themeMode is "auto", else forced by themeMode "day" / "night" (a setting
    // on the car's Settings screen, persisted by the Controller).
    Q_PROPERTY(bool nightMode READ nightMode NOTIFY nightModeChanged)
    // The app version, shown on the car's Settings screen.
    Q_PROPERTY(QString appVersion READ appVersion CONSTANT)
    Q_PROPERTY(QString themeMode READ themeMode WRITE setThemeMode NOTIFY themeModeChanged)
    // Right-hand drive: the car UI mirrors (nav rail and map controls on the
    // right, the driver's side). Set on the car's Settings screen.
    Q_PROPERTY(bool rightHandDrive READ rightHandDrive WRITE setRightHandDrive NOTIFY rightHandDriveChanged)
    // Where the menu bar (the car UI's nav rail) docks: "left", "right",
    // "top", "bottom", or "auto" (the driver's side, or the bottom on a
    // screen taller than wide). Apart from the driving side: some cars keep
    // their own controls along one edge, some screens stand upright. Set on
    // the car's Settings screen, persisted by the Controller.
    Q_PROPERTY(QString railSide READ railSide WRITE setRailSide NOTIFY railSideChanged)
    // The head unit's screen density (dpi) as it reported it for the chosen
    // video mode; 0 = not known (MirrorLink, a preview without one). The car
    // QML sizes itself from it, so text and touch targets come out the same
    // physical size on every car.
    Q_PROPERTY(int density READ density NOTIFY densityChanged)
    // The user's own size for the car UI, in percent of what the density
    // gives (car Settings screen, persisted by the Controller): for a head
    // unit whose density makes everything too small or too large.
    Q_PROPERTY(int uiScale READ uiScale WRITE setUiScale NOTIFY uiScaleChanged)
    // How far over a posted limit (km/h) the speed may go before the car
    // screen marks it: some countries enforce limits with a tolerance. Set on
    // the car's Settings screen, persisted by the Controller.
    Q_PROPERTY(int speedTolerance READ speedTolerance WRITE setSpeedTolerance NOTIFY speedToleranceChanged)
    // Whose GPS the map goes by: "auto", "car" or "phone" (see TileMap.qml).
    // Set on the car's Settings screen, persisted by the Controller.
    Q_PROPERTY(QString positionSource READ positionSource WRITE setPositionSource NOTIFY positionSourceChanged)
    // What routes keep off, where the router can: "toll", "motorway", "ferry",
    // comma-separated ("" = nothing). Set on the car's Settings screen,
    // persisted by the Controller.
    Q_PROPERTY(QString routeAvoid READ routeAvoid WRITE setRouteAvoid NOTIFY routeAvoidChanged)
    // A destination sent from the phone UI (its Destination page, or a geo:
    // link opened with Carfish): {label, lat, lon}, empty when there is none.
    // It waits here until a car screen takes it, shows its routes and calls
    // takeSentDestination().
    Q_PROPERTY(QVariantMap sentDestination READ sentDestination NOTIFY sentDestinationChanged)
    // Live traffic overlay (TomTom). The key is user-supplied (phone settings);
    // the toggle is flipped from a button on the car map and persisted by the
    // Controller. Both are read by the map QML as carScreen.trafficKey / .trafficEnabled.
    Q_PROPERTY(QString trafficKey READ trafficKey WRITE setTrafficKey NOTIFY trafficKeyChanged)
    Q_PROPERTY(bool trafficEnabled READ trafficEnabled WRITE setTrafficEnabled NOTIFY trafficEnabledChanged)
    // The traffic layer colours only the roads where traffic is slow; the ones
    // that flow stay plain. Set on the car's Settings screen, persisted by the
    // Controller.
    Q_PROPERTY(bool trafficSlowOnly READ trafficSlowOnly WRITE setTrafficSlowOnly NOTIFY trafficSlowOnlyChanged)
    // No now-playing bar under the full-screen map: the player shows only when
    // its button in the menu bar is tapped, and goes with a tap on the map. Set
    // on the car's Settings screen, persisted by the Controller.
    Q_PROPERTY(bool hidePlayer READ hidePlayer WRITE setHidePlayer NOTIFY hidePlayerChanged)
    // Map tile URL template ({z}/{x}/{y}, optional {s}) and OSRM routing server
    // (or "tomtom" for TomTom's routing with the traffic key),
    // from the phone settings; always valid (the defaults when unset).
    Q_PROPERTY(QString tileUrl READ tileUrl NOTIFY tileUrlChanged)
    // The tile provider's credit line and the finest zoom level it serves
    // (the map enlarges that level when zoomed in further).
    Q_PROPERTY(QString tileAttribution READ tileAttribution NOTIFY tileUrlChanged)
    Q_PROPERTY(int tileMaxZoom READ tileMaxZoom NOTIFY tileUrlChanged)
    // The provider's night-style tiles ("" = none: the map dims the day tiles).
    Q_PROPERTY(QString tileNightUrl READ tileNightUrl NOTIFY tileUrlChanged)
    // Both again as double-resolution tiles ("" = none, or switched off).
    Q_PROPERTY(QString tileHiUrl READ tileHiUrl NOTIFY tileUrlChanged)
    Q_PROPERTY(QString tileHiNightUrl READ tileHiNightUrl NOTIFY tileUrlChanged)
    // Seconds of driving the map may load ahead of the car (0 = the view and
    // a margin only): what the provider's terms allow.
    Q_PROPERTY(int tileLookAhead READ tileLookAhead NOTIFY tileUrlChanged)
    Q_PROPERTY(QString routingUrl READ routingUrl NOTIFY routingUrlChanged)
    // Map orientation (false = north-up, true = heading-up), toggled by the compass
    // button on the car map and persisted by the Controller.
    Q_PROPERTY(bool mapHeadingUp READ mapHeadingUp WRITE setMapHeadingUp NOTIFY mapHeadingUpChanged)
    // 3D: the heading-up map laid back, as seen from behind the car.
    Q_PROPERTY(bool mapTilt READ mapTilt WRITE setMapTilt NOTIFY mapTiltChanged)
    // Last GPS position (x = latitude, y = longitude; null = none yet), kept
    // across starts so the map opens where the car was, from cached tiles.
    Q_PROPERTY(QPointF lastFix READ lastFix WRITE setLastFix NOTIFY lastFixChanged)
    // Saved places for the destination search, persisted by the Controller:
    // places = {home: {label, lat, lon}, work: {...}} (a key is absent when
    // unset); recentPlaces = newest-first [{label, lat, lon}], at most 8.
    Q_PROPERTY(QVariantMap places READ places NOTIFY placesChanged)
    Q_PROPERTY(QVariantList recentPlaces READ recentPlaces NOTIFY placesChanged)
    // The car's own speed in m/s, -1 while the car doesn't report one. The map
    // goes on with it where there is no GPS.
    Q_PROPERTY(double carSpeed READ carSpeed NOTIFY carSpeedChanged)
    // Car fuel/energy level from the AAP FUEL sensor (−1 until the car reports it,
    // or when it doesn't expose the sensor). For an EV evElectric is true and
    // evLevel/evRange are the battery state-of-charge % and remaining range (km).
    // The map QML uses these to show a battery-at-arrival estimate.
    Q_PROPERTY(int evLevel READ evLevel NOTIFY energyChanged)
    Q_PROPERTY(int evRange READ evRange NOTIFY energyChanged)
    Q_PROPERTY(bool evElectric READ evElectric NOTIFY energyChanged)
    Q_PROPERTY(bool evLow READ evLow NOTIFY energyChanged)
    // The car said that it burns fuel and has no plug. With evElectric false as
    // well it is a plug-in hybrid, or a car that does not say what it runs on.
    Q_PROPERTY(bool fuelOnly READ fuelOnly NOTIFY energyChanged)
    // The head unit's driving status (AAP DrivingStatus bitmask; 0 =
    // unrestricted) and what it means for the UI: parked is true only once the
    // car has reported "unrestricted" in this session. Until the first report,
    // and with no car, it is false: the Entertainment pane stays locked.
    Q_PROPERTY(bool parked READ parked NOTIFY parkedChanged)
public:
    explicit CarScreen(QQmlEngine *engine, QObject *parent = nullptr);
    ~CarScreen() override;

    // contentRect: the part of the frame the head unit actually shows.
    // contentInsets: strips inside it the head unit draws over (its own status
    // bar, rounded corners); the UI is laid out clear of them.
    bool start(const QUrl &qml, const QSize &size, int fps, QString *error,
               const QRect &contentRect = QRect(), const QMargins &contentInsets = QMargins(),
               int density = 0);
    int density() const { return m_density; }
    // The head unit changed the layout mid-stream: move the UI, keep everything else.
    void setLayout(const QRect &contentRect, const QMargins &contentInsets);
    // The car shows its own screen for a while (its settings, the radio, the
    // reversing camera): stop drawing, keep the scene. It goes on working
    // unseen, so a running route is still guided (and still reaches the
    // instrument cluster), and the open pane and anything typed are there
    // when the car shows us again: start() with the same scene, size and
    // density picks it up where it was. stop() ends it for good.
    void suspend();
    bool suspended() const { return m_suspended; }
    void stop();

    // The scene is drawn when something in it changed, at most `fps` times a
    // second, then a few frames more (an encoder sharpens a still picture
    // over them) and after that about once a second. requestFrame() has one
    // drawn although nothing changed: the encoder was asked for a key frame.
    void requestFrame();
    // Whoever takes the frames and needs a while for each (the encoder's
    // thread) says when it is still at the last one: no frame is drawn for
    // it meanwhile. It calls consumerReady() when it is through, and the
    // frame held back is drawn then. Null = frames are taken at once.
    void setConsumerBusy(const std::function<bool()> &busy) { m_consumerBusy = busy; }
    void consumerReady();

    bool nightMode() const;
    QString appVersion() const;
    void setNightMode(bool night);   // the head unit's sensor
    QString themeMode() const { return m_themeMode; }
    void setThemeMode(const QString &mode);
    bool rightHandDrive() const { return m_rightHandDrive; }
    void setRightHandDrive(bool on);
    QString railSide() const { return m_railSide; }
    void setRailSide(const QString &side);
    int uiScale() const { return m_uiScale; }
    void setUiScale(int percent);
    QString positionSource() const { return m_positionSource; }
    void setPositionSource(const QString &source);
    int speedTolerance() const { return m_speedTolerance; }
    void setSpeedTolerance(int kmh);
    QString routeAvoid() const { return m_routeAvoid; }
    void setRouteAvoid(const QString &words);
    QVariantMap sentDestination() const { return m_sentDestination; }
    Q_INVOKABLE void sendDestination(const QString &label, double lat, double lon);
    Q_INVOKABLE void takeSentDestination();

    QString trafficKey() const { return m_trafficKey; }
    void setTrafficKey(const QString &key);
    bool trafficEnabled() const { return m_trafficEnabled; }
    void setTrafficEnabled(bool on);
    bool trafficSlowOnly() const { return m_trafficSlowOnly; }
    void setTrafficSlowOnly(bool on);
    bool hidePlayer() const { return m_hidePlayer; }
    void setHidePlayer(bool on);
    // Where the map's tiles come from: what the chosen provider offers.
    struct TileSource {
        QString url, nightUrl, hiUrl, hiNightUrl, attribution;
        int maxZoom = 19;
        int lookAhead = 0;
        bool operator==(const TileSource &o) const {
            return url == o.url && nightUrl == o.nightUrl && hiUrl == o.hiUrl && hiNightUrl == o.hiNightUrl
                && attribution == o.attribution && maxZoom == o.maxZoom && lookAhead == o.lookAhead;
        }
    };
    QString tileUrl() const { return m_tiles.url; }
    QString tileAttribution() const { return m_tiles.attribution; }
    int tileMaxZoom() const { return m_tiles.maxZoom; }
    int tileLookAhead() const { return m_tiles.lookAhead; }
    QString tileNightUrl() const { return m_tiles.nightUrl; }
    QString tileHiUrl() const { return m_tiles.hiUrl; }
    QString tileHiNightUrl() const { return m_tiles.hiNightUrl; }
    void setTileSource(const TileSource &source);
    QString routingUrl() const { return m_routingUrl; }
    void setRoutingUrl(const QString &url);
    bool mapHeadingUp() const { return m_mapHeadingUp; }
    void setMapHeadingUp(bool on);
    bool mapTilt() const { return m_mapTilt; }
    void setMapTilt(bool on);
    QPointF lastFix() const { return m_lastFix; }
    void setLastFix(const QPointF &fix);

    QVariantMap places() const { return m_places; }
    QVariantList recentPlaces() const { return m_recentPlaces; }
    void loadPlaces(const QVariantMap &places, const QVariantList &recents); // from settings, no signal
    Q_INVOKABLE void setPlace(const QString &kind, const QString &label, double lat, double lon);
    Q_INVOKABLE void clearPlace(const QString &kind);
    Q_INVOKABLE void addRecentPlace(const QString &label, double lat, double lon);
    Q_INVOKABLE void removeRecentPlace(int index);

    double carSpeed() const { return m_carSpeed; }
    void setCarSpeed(double metresPerSecond);

    int evLevel() const { return m_evLevel; }
    int evRange() const { return m_evRange; }
    bool evElectric() const { return m_evElectric; }
    bool evLow() const { return m_evLow; }
    bool fuelOnly() const { return m_fuelOnly; }
    // What the car runs on (Session::energySource), known before any level.
    Q_INVOKABLE void setEnergySource(bool electric, bool combustion);
    Q_INVOKABLE void setEnergy(int levelPct, int rangeKm, bool electric, bool low);
    // Usable battery capacity (kWh) the user entered on the phone; AAP never
    // reports it. 0 = unknown. Used for the cluster battery forecast (Wh).
    double evCapacityKwh() const { return m_evCapacityKwh; }
    void setEvCapacityKwh(double kwh) { m_evCapacityKwh = kwh; }

    bool parked() const { return m_drivingStatus == 0; }
    void setDrivingStatus(int status);   // -1 = unknown (no report yet)

    // Touch input from the head unit, already in video pixel coordinates.
    enum TouchAction { Press, Release, Move };
    void touch(TouchAction action, const QPointF &pos);

    // While the user adjusts the car screen on the phone: outline the visible
    // area and mark every tap, over whatever the car QML draws.
    void setCalibrating(bool on);
    bool calibrating() const { return m_calibrating; }

    // Set a property on the car QML root (e.g. "playing"); no-op if not running.
    void setCarProperty(const QString &name, const QVariant &value);

    // Preview only (no car): a test scene saves the frame after next as
    // ~/carfish-shots/<name>.png, and taps the UI where a finger would
    // (frame pixels). Both do nothing in a session with a car.
    void setPreviewTools(bool on) { m_previewTools = on; }
    Q_INVOKABLE void snapshot(const QString &name);
    Q_INVOKABLE void tap(qreal x, qreal y);
    // A finger held at a point for `ms`, and one dragged from a point to
    // another over `ms`.
    Q_INVOKABLE void hold(qreal x, qreal y, int ms);
    Q_INVOKABLE void swipe(qreal x0, qreal y0, qreal x1, qreal y1, int ms);

    // Let the car QML write a line to the device's durable log (carScreen.log),
    // so diagnostics from the map/UI survive next to the session log.
    Q_INVOKABLE void log(const QString &line) { emit logMessage(line); }

    // Object exposed to the car QML as the "media" context property (MPRIS).
    void setMediaSource(QObject *media) { m_media = media; }
    void setAppRegistry(QObject *apps) { m_apps = apps; }
    void setPhone(QObject *phone) { m_phone = phone; }
    void setLeds(QObject *leds) { m_leds = leds; } // LedController: car QML "leds"
    QObject *navBridge() const; // NavBridge*; defined in the .cpp (complete type)

signals:
    // start() succeeded: a new scene, or the suspended one shown again.
    void started();
    // A frame, top row first (stills, MirrorLink).
    void frameReady(const QImage &rgba);
    // The same frame as it comes off the GPU: RGBX, bottom row first. For a
    // consumer that converts every pixel anyway (the H.264 encoder): turning
    // the picture over costs it nothing, and costs a copy here.
    void rawFrameReady(const QImage &rgbxBottomUp);
    void nightModeChanged();
    void themeModeChanged();
    void rightHandDriveChanged();
    void railSideChanged();
    void speedToleranceChanged();
    void positionSourceChanged();
    // The car's own position; accuracy (m), speed (m/s) and bearing (degrees)
    // are -1 when it doesn't say.
    void carFix(double latitude, double longitude, double accuracy, double speed, double bearing);
    void routeAvoidChanged();
    void sentDestinationChanged();
    void uiScaleChanged();
    void densityChanged();
    void trafficKeyChanged();
    void trafficEnabledChanged();
    void trafficSlowOnlyChanged();
    void hidePlayerChanged();
    void tileUrlChanged();
    void routingUrlChanged();
    void mapHeadingUpChanged();
    void mapTiltChanged();
    void lastFixChanged();
    void carSpeedChanged();
    void placesChanged();
    void energyChanged();
    void parkedChanged();
    void logMessage(const QString &line);
    void snapshotSaved(const QString &name); // preview only: the still is on disk

private:
    void tick();
    void render();
    void sceneChanged();
    void updateOverlay();

    QQmlEngine *m_engine;
    QOpenGLContext *m_context = nullptr;
    QOffscreenSurface *m_surface = nullptr;
    QQuickRenderControl *m_renderControl = nullptr;
    QQuickWindow *m_window = nullptr;
    QOpenGLFramebufferObject *m_fbo = nullptr;
    QQmlComponent *m_component = nullptr;
    QQuickItem *m_root = nullptr;
    QUrl m_qml;                            // what m_root was made from
    QSize m_size;                          // the frame it is drawn into
    bool m_suspended = false;              // scene kept, not drawn
    bool m_calibrating = false;
    bool m_previewTools = false;
    QString m_snapshotName;                // the still to save, "" = none
    int m_snapshotWait = 0;                // frames to let pass before it
    QRect m_visible;                       // the visible area, in frame pixels
    QQmlComponent *m_overlayComponent = nullptr;
    QQuickItem *m_overlay = nullptr;       // calibration marks, above m_root
    QTimer m_frameTimer;
    bool m_dirty = true;                   // the scene changed since the last frame
    int m_settle = 0;                      // frames still to draw after the last change
    bool m_heldBack = false;               // a frame is due, the consumer was busy
    QElapsedTimer m_sinceFrame;            // since the last frame was drawn
    QImage m_frame;                        // the pixels read back, reused frame to frame
    std::function<bool()> m_consumerBusy;
    bool m_nightMode = false;        // sensor value
    QString m_themeMode = QStringLiteral("auto");
    bool m_rightHandDrive = false;
    QString m_railSide = QStringLiteral("auto");
    int m_speedTolerance = 0;
    QString m_positionSource = QStringLiteral("auto");
    QString m_routeAvoid;
    QVariantMap m_sentDestination;
    int m_uiScale = 100;
    int m_density = 0;
    QString m_trafficKey;
    bool m_trafficEnabled = true;
    bool m_trafficSlowOnly = false;
    bool m_hidePlayer = false;
    TileSource m_tiles;
    QString m_routingUrl;
    bool m_mapHeadingUp = false;
    bool m_mapTilt = false;
    QPointF m_lastFix;
    double m_evCapacityKwh = 0;
    QVariantMap m_places;
    QVariantList m_recentPlaces;
    double m_carSpeed = -1;
    int m_evLevel = -1;
    int m_evRange = -1;
    bool m_evElectric = false;
    bool m_evLow = false;
    bool m_fuelOnly = false;
    int m_drivingStatus = -1;
    QObject *m_media = nullptr;
    QObject *m_apps = nullptr;
    QObject *m_phone = nullptr;
    QObject *m_leds = nullptr;
    class NavBridge *m_navBridge = nullptr;
};
