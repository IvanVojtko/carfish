// Desktop preview of the projected car UI (carqml/CarMain.qml), so you can see
// and interact with it on a computer without a head unit. It provides the one
// thing CarMain expects from the app -- a `carScreen` object with a `nightMode`
// property -- then loads the real QML in a resizable, rescaling frame with
// on-screen controls for day/night and the common head-unit resolutions.
//
// Build: part of the DESKTOP_BUILD (-DDESKTOP_BUILD=ON); run `carfish-preview`.
#include "apps/phonemanager.h"
#include "util/uanetwork.h"

#include <QGuiApplication>
#include <QObject>
#include <QQmlContext>
#include <QQmlEngine>
#include <QColor>
#include <QQuickItem>
#include <QQuickView>
#include <QTimer>
#include <QUrl>
#include <cstdio>

class PreviewScreen : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool nightMode READ nightMode WRITE setNightMode NOTIFY nightModeChanged)
    Q_PROPERTY(QString themeMode READ themeMode WRITE setThemeMode NOTIFY themeModeChanged)
    Q_PROPERTY(bool rightHandDrive READ rightHandDrive WRITE setRightHandDrive NOTIFY rightHandDriveChanged)
    Q_PROPERTY(QString trafficKey READ trafficKey WRITE setTrafficKey NOTIFY trafficKeyChanged)
    Q_PROPERTY(bool trafficEnabled READ trafficEnabled WRITE setTrafficEnabled NOTIFY trafficEnabledChanged)
    Q_PROPERTY(bool trafficSlowOnly MEMBER m_trafficSlowOnly NOTIFY trafficSlowOnlyChanged)
    Q_PROPERTY(bool mapHeadingUp READ mapHeadingUp WRITE setMapHeadingUp NOTIFY mapHeadingUpChanged)
    // PREVIEW_TILE_URL / PREVIEW_ROUTING_URL: the phone settings' map servers.
    Q_PROPERTY(QString tileUrl READ tileUrl CONSTANT)
    Q_PROPERTY(QString routingUrl READ routingUrl CONSTANT)
    Q_PROPERTY(QVariantMap places READ places NOTIFY placesChanged)
    Q_PROPERTY(QVariantList recentPlaces READ recentPlaces NOTIFY placesChanged)
    Q_PROPERTY(int evLevel READ evLevel NOTIFY energyChanged)
    Q_PROPERTY(int evRange READ evRange NOTIFY energyChanged)
    Q_PROPERTY(bool evElectric READ evElectric NOTIFY energyChanged)
    Q_PROPERTY(bool evLow READ evLow NOTIFY energyChanged)
public:
    // Same rule as CarScreen: themeMode "day"/"night" overrides the sensor.
    bool nightMode() const
    {
        return m_theme == QLatin1String("day") ? false : m_theme == QLatin1String("night") ? true : m_night;
    }
    void setNightMode(bool n)
    {
        if (n == m_night)
            return;
        m_night = n;
        emit nightModeChanged();
    }
    QString themeMode() const { return m_theme; }
    void setThemeMode(const QString &t)
    {
        if (t == m_theme)
            return;
        m_theme = t;
        emit themeModeChanged();
        emit nightModeChanged();
    }
    bool rightHandDrive() const { return m_rhd; }
    void setRightHandDrive(bool on)
    {
        if (on == m_rhd)
            return;
        m_rhd = on;
        emit rightHandDriveChanged();
    }
    QString trafficKey() const { return m_trafficKey; }
    void setTrafficKey(const QString &k)
    {
        if (k == m_trafficKey)
            return;
        m_trafficKey = k;
        emit trafficKeyChanged();
    }
    bool trafficEnabled() const { return m_trafficEnabled; }
    void setTrafficEnabled(bool on)
    {
        if (on == m_trafficEnabled)
            return;
        m_trafficEnabled = on;
        emit trafficEnabledChanged();
    }
    bool mapHeadingUp() const { return m_headingUp; }
    void setMapHeadingUp(bool on)
    {
        if (on == m_headingUp)
            return;
        m_headingUp = on;
        emit mapHeadingUpChanged();
    }
    // Saved places (in memory only in the preview).
    static QVariantMap entry(const QString &l, double lat, double lon)
    {
        QVariantMap m;
        m[QStringLiteral("label")] = l; m[QStringLiteral("lat")] = lat; m[QStringLiteral("lon")] = lon;
        return m;
    }
    QVariantMap places() const { return m_places; }
    QVariantList recentPlaces() const { return m_recent; }
    Q_INVOKABLE void setPlace(const QString &k, const QString &l, double lat, double lon)
    { m_places[k] = entry(l, lat, lon); emit placesChanged(); }
    Q_INVOKABLE void clearPlace(const QString &k) { m_places.remove(k); emit placesChanged(); }
    Q_INVOKABLE void addRecentPlace(const QString &l, double lat, double lon)
    { m_recent.prepend(entry(l, lat, lon)); while (m_recent.size() > 8) m_recent.removeLast(); emit placesChanged(); }
    Q_INVOKABLE void removeRecentPlace(int i)
    { if (i >= 0 && i < m_recent.size()) { m_recent.removeAt(i); emit placesChanged(); } }
    void seedPlaces(bool germany)
    {
        if (germany) {   // PREVIEW_PLACES=de: Munich, incl. an old full-display_name recent
            m_places[QStringLiteral("home")] = entry(QStringLiteral("Sendlinger Straße 1, München"), 48.1351, 11.5700);
            m_recent << entry(QStringLiteral("Marienplatz, Marienplatz 8, München"), 48.1374, 11.5755)
                     << entry(QStringLiteral("Rewe, 12/3, Leopoldstraße, Schwabing, München, Bayern, 80802, Deutschland"), 48.1600, 11.5860)
                     << entry(QStringLiteral("Augsburg, Bayern, Deutschland"), 48.3705, 10.8978);
            emit placesChanged();
            return;
        }
        m_places[QStringLiteral("home")] = entry(QStringLiteral("Runeberginkatu 5, Etu-Töölö, Helsinki, 00100, Finland"), 60.1736, 24.9283);
        m_recent << entry(QStringLiteral("Kamppi Shopping Centre, Urho Kekkosen katu 1, Kamppi, Helsinki"), 60.1690, 24.9320)
                 << entry(QStringLiteral("Helsinki Airport, Lentoasemantie 1, Vantaa, Finland"), 60.3172, 24.9633)
                 << entry(QStringLiteral("IONITY Kehä III, Kehä III, Vantaa, Finland"), 60.2950, 24.8500);
        emit placesChanged();
    }
    // PREVIEW_LOG=1 prints the car QML's diagnostics (map: route ready, ...).
    Q_INVOKABLE void log(const QString &line)
    { if (qEnvironmentVariableIsSet("PREVIEW_LOG")) fprintf(stderr, "%s\n", qPrintable(line)); }
    QString tileUrl() const { return QString::fromLocal8Bit(qgetenv("PREVIEW_TILE_URL")); }
    QString routingUrl() const { return QString::fromLocal8Bit(qgetenv("PREVIEW_ROUTING_URL")); }
    int evLevel() const { return m_evLevel; }
    int evRange() const { return m_evRange; }
    bool evElectric() const { return m_evElectric; }
    bool evLow() const { return m_evLow; }
    Q_INVOKABLE void setEnergy(int levelPct, int rangeKm, bool electric, bool low)
    {
        m_evLevel = levelPct; m_evRange = rangeKm; m_evElectric = electric; m_evLow = low;
        emit energyChanged();
    }
signals:
    void nightModeChanged();
    void trafficKeyChanged();
    void trafficEnabledChanged();
    void trafficSlowOnlyChanged();
    void mapHeadingUpChanged();
    void themeModeChanged();
    void rightHandDriveChanged();
    void placesChanged();
    void energyChanged();

private:
    bool m_night = false;
    QString m_theme = QStringLiteral("auto");
    bool m_rhd = false;
    QString m_trafficKey;
    bool m_trafficEnabled = true;
    bool m_trafficSlowOnly = false;
    bool m_headingUp = false;
    QVariantMap m_places;
    QVariantList m_recent;
    int m_evLevel = -1;
    int m_evRange = -1;
    bool m_evElectric = false;
    bool m_evLow = false;
};

// Mock MPRIS backend so the now-playing pane and the play-queue overlay render
// with sample data in the preview (the real one is MprisController on device).
class PreviewMedia : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool hasPlayer READ hasPlayer CONSTANT)
    Q_PROPERTY(bool playing READ playing CONSTANT)
    Q_PROPERTY(QString title READ title CONSTANT)
    Q_PROPERTY(QString artist READ artist CONSTANT)
    Q_PROPERTY(QString album READ album CONSTANT)
    Q_PROPERTY(QString artUrl READ artUrl CONSTANT)
    Q_PROPERTY(double progress READ progress CONSTANT)
    Q_PROPERTY(QVariantList queue READ queue NOTIFY queueChanged)
public:
    PreviewMedia()
    {
        auto t = [](const QString &id, const QString &ti, const QString &ar, bool cur) {
            QVariantMap m;
            m[QStringLiteral("id")] = id; m[QStringLiteral("title")] = ti;
            m[QStringLiteral("artist")] = ar; m[QStringLiteral("current")] = cur;
            return QVariant(m);
        };
        m_queue << t(QStringLiteral("/q0"), QStringLiteral("Golden Hour"), QStringLiteral("Sailfish FM"), true)
                << t(QStringLiteral("/q1"), QStringLiteral("Night Drive"), QStringLiteral("The Commuters"), false)
                << t(QStringLiteral("/q2"), QStringLiteral("Coastline"), QStringLiteral("Aurora Lights"), false)
                << t(QStringLiteral("/q3"), QStringLiteral("Afterglow"), QStringLiteral("Mica"), false)
                << t(QStringLiteral("/q4"), QStringLiteral("Low Beams"), QStringLiteral("Radio Static"), false);
    }
    bool hasPlayer() const { return true; }
    bool playing() const { return true; }
    QString title() const { return QStringLiteral("Golden Hour"); }
    QString artist() const { return QStringLiteral("Sailfish FM"); }
    QString album() const { return QStringLiteral("Drive playlist"); }
    QString artUrl() const { return QString(); }
    double progress() const { return 0.4; }
    QVariantList queue() const { return m_queue; }
    Q_INVOKABLE void playPause() {}
    Q_INVOKABLE void next() {}
    Q_INVOKABLE void previous() {}
    Q_INVOKABLE void refreshQueue() {}
    Q_INVOKABLE void goToTrack(const QString &) {}
signals:
    void queueChanged();
private:
    QVariantList m_queue;
};

// Mock ambient-light kit (LedController on the device). PREVIEW_LED=1 makes
// it "found" so the car Settings screen shows the Ambient lights section.
class PreviewLeds : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool found READ found NOTIFY changed)
    Q_PROPERTY(QString name READ name NOTIFY changed)
    Q_PROPERTY(QString state READ state NOTIFY changed)
    Q_PROPERTY(bool on READ on NOTIFY changed)
    Q_PROPERTY(QColor color READ color NOTIFY changed)
    Q_PROPERTY(int brightness READ brightness NOTIFY changed)
public:
    bool m_found = false;
    bool found() const { return m_found; }
    QString name() const { return QStringLiteral("LEDCAR-01-3F2A"); }
    QString state() const { return QStringLiteral("connected"); }
    bool on() const { return m_on; }
    QColor color() const { return m_color; }
    int brightness() const { return m_brightness; }
    Q_INVOKABLE void setOn(bool on) { m_on = on; emit changed(); }
    Q_INVOKABLE void setColor(const QColor &c) { m_color = c; m_on = true; emit changed(); }
    Q_INVOKABLE void setBrightness(int b) { m_brightness = qBound(1, b, 100); emit changed(); }
signals:
    void changed();
private:
    bool m_on = true;
    QColor m_color = QColor(QStringLiteral("#8a2be2"));
    int m_brightness = 70;
};

#include "preview.moc"

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    app.setApplicationDisplayName(QStringLiteral("Carfish — car UI preview"));

    PreviewScreen screen;
    PreviewMedia mediaMock; // mock now-playing + queue
    PhoneManager phone;   // mock contacts/recents on the desktop build

    QQuickView view;
    view.setTitle(QStringLiteral("Carfish — car UI preview"));
    view.setResizeMode(QQuickView::SizeRootObjectToView);
    // Stamp a User-Agent on QML network requests so OSM serves real tiles in the
    // preview too (same as the app's Controller does on the device).
    view.engine()->setNetworkAccessManagerFactory(new UaNetworkAccessManagerFactory);
    if (!screen.tileUrl().isEmpty())
        UaNetworkAccessManager::setTileTemplate(screen.tileUrl());
    // PREVIEW_TRAFFIC_KEY makes the traffic toggle button appear (a real key also
    // fetches live TomTom tiles).
    screen.setTrafficKey(QString::fromLocal8Bit(qgetenv("PREVIEW_TRAFFIC_KEY")));
    view.rootContext()->setContextProperty(QStringLiteral("carScreen"), &screen);
    view.rootContext()->setContextProperty(QStringLiteral("media"), &mediaMock);
    view.rootContext()->setContextProperty(QStringLiteral("phone"), &phone);
    PreviewLeds leds;
    leds.m_found = !qgetenv("PREVIEW_LED").isEmpty();
    view.rootContext()->setContextProperty(QStringLiteral("leds"), &leds);
    // PREVIEW_QUEUE=1 opens the play-queue (track list) overlay for a still.
    view.rootContext()->setContextProperty(QStringLiteral("previewQueue"),
                                           QString::fromLocal8Bit(qgetenv("PREVIEW_QUEUE")));
    // PREVIEW_HEADINGUP=1 forces heading-up map rotation (no GPS off-car).
    view.rootContext()->setContextProperty(QStringLiteral("previewHeadingUp"),
                                           QString::fromLocal8Bit(qgetenv("PREVIEW_HEADINGUP")));
    // PREVIEW_PANE=phone|media|apps|maps opens that pane for a still/grab.
    view.rootContext()->setContextProperty(QStringLiteral("previewPane"),
                                           QString::fromLocal8Bit(qgetenv("PREVIEW_PANE")));
    // PREVIEW_EXPANDED=1 opens the full-screen map state (music as a status bar).
    view.rootContext()->setContextProperty(QStringLiteral("previewExpanded"),
                                           QString::fromLocal8Bit(qgetenv("PREVIEW_EXPANDED")));
    // PREVIEW_SEARCH=1 opens the destination search overlay (shows the keyboard);
    // PREVIEW_SEARCH_TEXT overrides the query it runs.
    view.rootContext()->setContextProperty(QStringLiteral("previewSearch"),
                                           QString::fromLocal8Bit(qgetenv("PREVIEW_SEARCH")));
    // PREVIEW_PLACES=1 seeds sample saved places and opens the search on them.
    if (!qgetenv("PREVIEW_PLACES").isEmpty())
        screen.seedPlaces(qgetenv("PREVIEW_PLACES") == "de");
    view.rootContext()->setContextProperty(QStringLiteral("previewPlaces"),
                                           QString::fromLocal8Bit(qgetenv("PREVIEW_PLACES")));
    // PREVIEW_EV_PCT=<n> sets the EV charge used by the nav preview (low-battery
    // warning below ~10% at arrival); PREVIEW_CHARGERS=1 opens nearby chargers.
    view.rootContext()->setContextProperty(QStringLiteral("previewEvPct"),
                                           QString::fromLocal8Bit(qgetenv("PREVIEW_EV_PCT")));
    view.rootContext()->setContextProperty(QStringLiteral("previewLimit"),
                                           QString::fromLocal8Bit(qgetenv("PREVIEW_LIMIT")));
    view.rootContext()->setContextProperty(QStringLiteral("previewChargers"),
                                           QString::fromLocal8Bit(qgetenv("PREVIEW_CHARGERS")));
    view.rootContext()->setContextProperty(QStringLiteral("previewSearchText"),
                                           QString::fromLocal8Bit(qgetenv("PREVIEW_SEARCH_TEXT")));
    // PREVIEW_STOP=1|resume: charging-stop pill during nav / "Continue to" card after.
    view.rootContext()->setContextProperty(QStringLiteral("previewStop"),
                                           QString::fromLocal8Bit(qgetenv("PREVIEW_STOP")));
    // PREVIEW_CENTER=lat,lon moves the map there before the search preview runs.
    view.rootContext()->setContextProperty(QStringLiteral("previewCenter"),
                                           QString::fromLocal8Bit(qgetenv("PREVIEW_CENTER")));
    // PREVIEW_ROUTE=lat,lon;lat,lon fetches a real route between the two points.
    view.rootContext()->setContextProperty(QStringLiteral("previewRoute"),
                                           QString::fromLocal8Bit(qgetenv("PREVIEW_ROUTE")));
    // PREVIEW_NAV=1 runs the no-input nav self-test (shows the turn + arrival bars).
    view.rootContext()->setContextProperty(QStringLiteral("previewNav"),
                                           QString::fromLocal8Bit(qgetenv("PREVIEW_NAV")));
    view.rootContext()->setContextProperty(QStringLiteral("carMainUrl"),
                                           QUrl::fromLocalFile(QStringLiteral(CARMAIN_QML)));
    // PREVIEW_SIZE=WxH renders CarMain ALONE at an exact head-unit resolution
    // (no desktop frame/controls), for a faithful still at e.g. 800x480.
    const QByteArray rawSize = qgetenv("PREVIEW_SIZE");
    int rawW = 0, rawH = 0;
    if (!rawSize.isEmpty()) {
        const QList<QByteArray> wh = rawSize.split('x');
        if (wh.size() == 2) { rawW = wh[0].trimmed().toInt(); rawH = wh[1].trimmed().toInt(); }
    }
    if (rawW > 0 && rawH > 0)
        view.setSource(QUrl::fromLocalFile(QStringLiteral(CARMAIN_QML)));
    else
        view.setSource(QUrl::fromLocalFile(QStringLiteral(PREVIEW_QML)));
    if (view.status() == QQuickView::Error)
        return 1;
    if (!qgetenv("PREVIEW_NIGHT").isEmpty())
        screen.setNightMode(true);
    // PREVIEW_RHD=1: right-hand-drive (mirrored) layout. PREVIEW_THEME=day|night|auto.
    screen.setRightHandDrive(!qgetenv("PREVIEW_RHD").isEmpty());
    if (!qgetenv("PREVIEW_THEME").isEmpty())
        screen.setThemeMode(QString::fromLocal8Bit(qgetenv("PREVIEW_THEME")));

    if (rawW > 0 && rawH > 0)
        view.resize(rawW, rawH);
    else
        view.resize(980, 620);
    view.show();

    // Optional: render once to a PNG and quit (PREVIEW_GRAB=path), for stills/CI.
    const QByteArray grab = qgetenv("PREVIEW_GRAB");
    if (!grab.isEmpty()) {
        bool ok = false;
        const int ms = qEnvironmentVariableIntValue("PREVIEW_GRAB_MS", &ok);
        QTimer::singleShot(ok ? ms : 400, &app, [&]() {
            view.grabWindow().save(QString::fromLocal8Bit(grab));
            app.quit();
        });
    }
    return app.exec();
}
