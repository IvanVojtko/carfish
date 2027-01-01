#include "carscreen.h"

#include "carfish_version.h"

#include "navbridge.h"

#include <QCoreApplication>
#include <QDir>
#include <QLoggingCategory>
#include <QMetaMethod>
#include <QMouseEvent>
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QOpenGLFramebufferObject>
#include <QOpenGLFunctions>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickRenderControl>
#include <QQuickWindow>
#include <QtMath>

Q_LOGGING_CATEGORY(lcScreen, "aap.screen")

CarScreen::CarScreen(QQmlEngine *engine, QObject *parent)
    : QObject(parent)
    , m_engine(engine)
    , m_navBridge(new NavBridge(this))
{
    connect(&m_frameTimer, &QTimer::timeout, this, &CarScreen::tick);
}

CarScreen::~CarScreen()
{
    m_navBridge->blockSignals(true); // whoever listened may be gone already
    stop();
}

QString CarScreen::appVersion() const
{
    return QStringLiteral(CARFISH_VERSION);
}

bool CarScreen::start(const QUrl &qml, const QSize &size, int fps, QString *error,
                      const QRect &contentRect, const QMargins &contentInsets, int density)
{
    density = density > 0 ? qBound(60, density, 640) : 0;
    // Shown again after the car had its own screen up: the scene is still
    // there (suspend()), with its route and whatever else was going on.
    if (m_suspended && m_root && m_window && qml == m_qml && size == m_size && density == m_density) {
        m_suspended = false;
        setLayout(contentRect, contentInsets);
        m_dirty = true;
        m_heldBack = false;
        m_frameTimer.start(1000 / qMax(1, fps));
        qCInfo(lcScreen) << "rendering again, same scene, at" << size << fps << "fps";
        emit started();
        return true;
    }
    stop();
    // Before the scene is created: it reads this when it lays itself out.
    if (m_density != density) {
        m_density = density;
        emit densityChanged();
    }

    QSurfaceFormat format;
    if (QOpenGLContext::openGLModuleType() == QOpenGLContext::LibGLES)
        format.setRenderableType(QSurfaceFormat::OpenGLES);
    format.setDepthBufferSize(16);
    format.setStencilBufferSize(8);

    m_context = new QOpenGLContext;
    m_context->setFormat(format);
    if (!m_context->create()) {
        *error = QStringLiteral("cannot create GL context");
        stop();
        return false;
    }
    m_surface = new QOffscreenSurface;
    m_surface->setFormat(m_context->format());
    m_surface->create();

    m_renderControl = new QQuickRenderControl;
    // Both mean "draw a frame": an item changed, or one asked to be redrawn.
    connect(m_renderControl, &QQuickRenderControl::sceneChanged, this, &CarScreen::sceneChanged);
    connect(m_renderControl, &QQuickRenderControl::renderRequested, this, &CarScreen::sceneChanged);
    m_window = new QQuickWindow(m_renderControl);
    m_window->setGeometry(0, 0, size.width(), size.height());
    m_window->setColor(Qt::black);

    if (!m_context->makeCurrent(m_surface)) {
        *error = QStringLiteral("cannot make GL context current");
        stop();
        return false;
    }
    m_fbo = new QOpenGLFramebufferObject(size, QOpenGLFramebufferObject::CombinedDepthStencil);
    m_window->setRenderTarget(m_fbo);
    m_renderControl->initialize(m_context);

    m_engine->rootContext()->setContextProperty(QStringLiteral("carScreen"), this);
    m_engine->rootContext()->setContextProperty(QStringLiteral("media"), m_media);
    m_engine->rootContext()->setContextProperty(QStringLiteral("appList"), m_apps);
    m_engine->rootContext()->setContextProperty(QStringLiteral("navBridge"), m_navBridge);
    m_engine->rootContext()->setContextProperty(QStringLiteral("phone"), m_phone);
    m_engine->rootContext()->setContextProperty(QStringLiteral("leds"), m_leds);
    m_component = new QQmlComponent(m_engine, qml, QQmlComponent::PreferSynchronous);
    if (m_component->isError()) {
        *error = m_component->errorString();
        stop();
        return false;
    }
    m_root = qobject_cast<QQuickItem *>(m_component->create());
    if (!m_root) {
        *error = QStringLiteral("car QML root must be an Item");
        stop();
        return false;
    }
    m_root->setParentItem(m_window->contentItem());
    m_qml = qml;
    m_size = size;
    setLayout(contentRect, contentInsets);

    m_dirty = true;
    m_heldBack = false;
    m_frameTimer.start(1000 / qMax(1, fps));
    qCInfo(lcScreen) << "rendering" << qml << "at" << size << fps << "fps" << m_density << "dpi";
    emit started();
    return true;
}

void CarScreen::setLayout(const QRect &contentRect, const QMargins &contentInsets)
{
    if (!m_root || !m_window)
        return;
    // The UI goes in the visible area minus what the head unit draws over; the
    // rest stays the window's black. Touches arrive in frame coordinates, so
    // they still hit the item under them wherever the root sits.
    const QRect frame(QPoint(), m_window->size());
    const QRect visible = contentRect.isValid() ? contentRect : frame;
    QRect ui = visible.marginsRemoved(contentInsets);
    if (!ui.isValid())
        ui = visible;
    m_root->setPosition(ui.topLeft());
    m_root->setSize(ui.size());
    m_visible = visible;
    updateOverlay();
    qCInfo(lcScreen) << "car UI at" << ui << "visible" << visible << "insets" << contentInsets;
}

// Drawn over the car UI while the user adjusts the car screen: the edge of the
// visible area (all four sides should just show on the car's screen) and a
// mark where each tap landed. No MouseArea: touches go through to the UI.
static const char kOverlayQml[] = R"(
import QtQuick 2.6
Item {
    property rect visibleRect
    function showTap(x, y) {
        mark.x = x - mark.width / 2
        mark.y = y - mark.height / 2
        fade.restart()
    }
    Rectangle {
        x: visibleRect.x; y: visibleRect.y
        width: visibleRect.width; height: visibleRect.height
        color: "transparent"; border.color: "#ff3b30"; border.width: 4
    }
    Rectangle {
        id: mark
        width: Math.round(Math.min(visibleRect.width, visibleRect.height) * 0.1)
        height: width; radius: width / 2
        color: "#55ff3b30"; border.color: "#ff3b30"; border.width: 3
        opacity: 0
        Rectangle { anchors.centerIn: parent; width: 8; height: 8; radius: 4; color: "#ffffff" }
    }
    SequentialAnimation {
        id: fade
        PropertyAction { target: mark; property: "opacity"; value: 1 }
        PauseAnimation { duration: 1200 }
        NumberAnimation { target: mark; property: "opacity"; to: 0; duration: 400 }
    }
}
)";

void CarScreen::setCalibrating(bool on)
{
    if (m_calibrating == on)
        return;
    m_calibrating = on;
    updateOverlay();
}

void CarScreen::updateOverlay()
{
    if (!m_calibrating || !m_window) {
        delete m_overlay;
        m_overlay = nullptr;
        return;
    }
    if (!m_overlay) {
        if (!m_overlayComponent) {
            m_overlayComponent = new QQmlComponent(m_engine, this);
            m_overlayComponent->setData(QByteArray(kOverlayQml), QUrl(QStringLiteral("qrc:/carfish/CalibrationOverlay.qml")));
        }
        m_overlay = qobject_cast<QQuickItem *>(m_overlayComponent->create());
        if (!m_overlay) {
            qCWarning(lcScreen) << "calibration overlay:" << m_overlayComponent->errorString();
            return;
        }
        m_overlay->setParentItem(m_window->contentItem());
        m_overlay->setZ(1e6);
    }
    m_overlay->setSize(m_window->size());
    const QRect frame(QPoint(), m_window->size());
    m_overlay->setProperty("visibleRect", QRectF(m_visible.isValid() ? m_visible : frame));
}

void CarScreen::suspend()
{
    if (!m_root || !m_window || m_suspended)
        return;
    m_frameTimer.stop();
    // A finger that was down when the car took the screen never comes up.
    if (QQuickItem *grabber = m_window->mouseGrabberItem())
        grabber->ungrabMouse();
    m_suspended = true;
    qCInfo(lcScreen) << "not drawn for now, the scene is kept";
}

void CarScreen::stop()
{
    m_frameTimer.stop();
    m_suspended = false;
    m_heldBack = false;
    m_frame = QImage();
    // The route goes with the scene, and its map says nothing on the way out:
    // the next session would show the car's cluster the last turn of this one.
    if (m_navBridge->active() || m_navBridge->rerouting())
        m_navBridge->stop();
    if (m_context && m_surface)
        m_context->makeCurrent(m_surface);
    delete m_overlay;
    m_overlay = nullptr;
    delete m_root;
    m_root = nullptr;
    delete m_component;
    m_component = nullptr;
    delete m_renderControl; // must go before the window
    m_renderControl = nullptr;
    delete m_window;
    m_window = nullptr;
    delete m_fbo;
    m_fbo = nullptr;
    if (m_context)
        m_context->doneCurrent();
    delete m_surface;
    m_surface = nullptr;
    delete m_context;
    m_context = nullptr;
}

QObject *CarScreen::navBridge() const
{
    return m_navBridge;
}

void CarScreen::setDrivingStatus(int status)
{
    if (m_drivingStatus == status)
        return;
    const bool before = parked();
    m_drivingStatus = status;
    if (parked() != before)
        emit parkedChanged();
}

bool CarScreen::nightMode() const
{
    if (m_themeMode == QLatin1String("day"))
        return false;
    if (m_themeMode == QLatin1String("night"))
        return true;
    return m_nightMode;
}

void CarScreen::setNightMode(bool night)
{
    if (m_nightMode == night)
        return;
    const bool before = nightMode();
    m_nightMode = night;
    if (nightMode() != before)
        emit nightModeChanged();
}

void CarScreen::setThemeMode(const QString &mode)
{
    const QString m = (mode == QLatin1String("day") || mode == QLatin1String("night"))
        ? mode : QStringLiteral("auto");
    if (m_themeMode == m)
        return;
    const bool before = nightMode();
    m_themeMode = m;
    emit themeModeChanged();
    if (nightMode() != before)
        emit nightModeChanged();
}

void CarScreen::setRightHandDrive(bool on)
{
    if (m_rightHandDrive == on)
        return;
    m_rightHandDrive = on;
    emit rightHandDriveChanged();
}

void CarScreen::setRailSide(const QString &side)
{
    const QString s = (side == QLatin1String("left") || side == QLatin1String("right")
                       || side == QLatin1String("top") || side == QLatin1String("bottom"))
        ? side : QStringLiteral("auto");
    if (m_railSide == s)
        return;
    m_railSide = s;
    emit railSideChanged();
}

void CarScreen::setUiScale(int percent)
{
    percent = qBound(70, percent, 150);
    if (m_uiScale == percent)
        return;
    m_uiScale = percent;
    emit uiScaleChanged();
}

void CarScreen::setPositionSource(const QString &source)
{
    const QString s = source == QLatin1String("car") || source == QLatin1String("phone")
            ? source : QStringLiteral("auto");
    if (m_positionSource == s)
        return;
    m_positionSource = s;
    emit positionSourceChanged();
}

void CarScreen::setSpeedTolerance(int kmh)
{
    kmh = qBound(0, kmh, 30);
    if (m_speedTolerance == kmh)
        return;
    m_speedTolerance = kmh;
    emit speedToleranceChanged();
}

// Kept to the words the map knows, in a fixed order.
void CarScreen::setRouteAvoid(const QString &words)
{
    const QStringList given = words.split(QLatin1Char(','), QString::SkipEmptyParts);
    QStringList kept;
    for (const char *w : { "toll", "motorway", "ferry" })
        if (given.contains(QLatin1String(w)))
            kept << QLatin1String(w);
    const QString v = kept.join(QLatin1Char(','));
    if (m_routeAvoid == v)
        return;
    m_routeAvoid = v;
    emit routeAvoidChanged();
}

void CarScreen::setTrafficKey(const QString &key)
{
    if (m_trafficKey == key)
        return;
    m_trafficKey = key;
    emit trafficKeyChanged();
}

void CarScreen::setTrafficEnabled(bool on)
{
    if (m_trafficEnabled == on)
        return;
    m_trafficEnabled = on;
    emit trafficEnabledChanged();
}

void CarScreen::setTrafficSlowOnly(bool on)
{
    if (m_trafficSlowOnly == on)
        return;
    m_trafficSlowOnly = on;
    emit trafficSlowOnlyChanged();
}

void CarScreen::setHidePlayer(bool on)
{
    if (m_hidePlayer == on)
        return;
    m_hidePlayer = on;
    emit hidePlayerChanged();
}

void CarScreen::setTileSource(const TileSource &source)
{
    if (m_tiles == source)
        return;
    m_tiles = source;
    emit tileUrlChanged();
}

void CarScreen::setRoutingUrl(const QString &url)
{
    if (m_routingUrl == url)
        return;
    m_routingUrl = url;
    emit routingUrlChanged();
}

static QVariantMap placeEntry(const QString &label, double lat, double lon)
{
    QVariantMap m;
    m[QStringLiteral("label")] = label;
    m[QStringLiteral("lat")] = lat;
    m[QStringLiteral("lon")] = lon;
    return m;
}

void CarScreen::loadPlaces(const QVariantMap &places, const QVariantList &recents)
{
    m_places = places;
    m_recentPlaces = recents;
}

void CarScreen::setPlace(const QString &kind, const QString &label, double lat, double lon)
{
    if (kind.isEmpty())
        return;
    m_places[kind] = placeEntry(label, lat, lon);
    emit placesChanged();
}

void CarScreen::clearPlace(const QString &kind)
{
    if (m_places.remove(kind))
        emit placesChanged();
}

// Newest first, no duplicates (same label, or within ~50 m), at most 8.
void CarScreen::addRecentPlace(const QString &label, double lat, double lon)
{
    QVariantList out;
    out << placeEntry(label, lat, lon);
    for (const QVariant &v : m_recentPlaces) {
        const QVariantMap m = v.toMap();
        const double dLat = (m.value(QStringLiteral("lat")).toDouble() - lat) * 111320.0;
        const double dLon = (m.value(QStringLiteral("lon")).toDouble() - lon) * 111320.0
                            * qCos(qDegreesToRadians(lat));
        const bool same = m.value(QStringLiteral("label")).toString() == label
                          || (dLat * dLat + dLon * dLon) < 50.0 * 50.0;
        if (!same && out.size() < 8)
            out << m;
    }
    m_recentPlaces = out;
    emit placesChanged();
}

void CarScreen::sendDestination(const QString &label, double lat, double lon)
{
    m_sentDestination = placeEntry(label, lat, lon);
    emit sentDestinationChanged();
}

void CarScreen::takeSentDestination()
{
    if (m_sentDestination.isEmpty())
        return;
    m_sentDestination.clear();
    emit sentDestinationChanged();
}

void CarScreen::removeRecentPlace(int index)
{
    if (index < 0 || index >= m_recentPlaces.size())
        return;
    m_recentPlaces.removeAt(index);
    emit placesChanged();
}

void CarScreen::setMapHeadingUp(bool on)
{
    if (m_mapHeadingUp == on)
        return;
    m_mapHeadingUp = on;
    emit mapHeadingUpChanged();
}

void CarScreen::setMapTilt(bool on)
{
    if (m_mapTilt == on)
        return;
    m_mapTilt = on;
    emit mapTiltChanged();
}

void CarScreen::setLastFix(const QPointF &fix)
{
    if (m_lastFix == fix)
        return;
    m_lastFix = fix;
    emit lastFixChanged();
}

void CarScreen::setCarSpeed(double metresPerSecond)
{
    if (m_carSpeed == metresPerSecond)
        return;
    m_carSpeed = metresPerSecond;
    emit carSpeedChanged();
}

void CarScreen::setEnergySource(bool electric, bool combustion)
{
    const bool evOnly = electric && !combustion, fuelOnly = combustion && !electric;
    if (m_evElectric == evOnly && m_fuelOnly == fuelOnly)
        return;
    m_evElectric = evOnly;
    m_fuelOnly = fuelOnly;
    emit energyChanged();
}

void CarScreen::setEnergy(int levelPct, int rangeKm, bool electric, bool low)
{
    if (m_evLevel == levelPct && m_evRange == rangeKm
            && m_evElectric == electric && m_evLow == low)
        return;
    m_evLevel = levelPct;
    m_evRange = rangeKm;
    m_evElectric = electric;
    m_evLow = low;
    emit energyChanged();
}

void CarScreen::setCarProperty(const QString &name, const QVariant &value)
{
    if (m_root)
        m_root->setProperty(name.toUtf8().constData(), value);
}

// After the last change the picture is drawn this many times more. A still
// frame costs an encoder next to nothing, and it spends those frames on
// sharpening what the change left coarse.
static constexpr int kSettleFrames = 5;
// With nothing changing, a frame this often all the same (ms): a head unit
// that lost one gets the picture back, and the encoder goes on refining it.
static constexpr int kIdleFrameMs = 1000;

void CarScreen::sceneChanged()
{
    m_dirty = true;
}

void CarScreen::requestFrame()
{
    m_dirty = true;
}

void CarScreen::tick()
{
    // A preview draws every frame: its tools count them.
    if (!m_dirty && m_settle <= 0 && !m_previewTools
            && m_sinceFrame.isValid() && m_sinceFrame.elapsed() < kIdleFrameMs)
        return;
    if (m_consumerBusy && m_consumerBusy()) {
        m_heldBack = true; // drawn from consumerReady(), with what has changed by then
        return;
    }
    render();
}

void CarScreen::consumerReady()
{
    if (!m_heldBack || !m_frameTimer.isActive())
        return;
    if (m_consumerBusy && m_consumerBusy())
        return;
    render();
}

void CarScreen::render()
{
    if (!m_context || !m_context->makeCurrent(m_surface))
        return;
    m_heldBack = false;
    if (m_dirty)
        m_settle = kSettleFrames;
    else if (m_settle > 0)
        --m_settle;
    // Cleared before the scene is polished: what changes while it is being
    // drawn asks for the next frame.
    m_dirty = false;
    m_sinceFrame.start();

    m_renderControl->polishItems();
    m_renderControl->sync();
    m_renderControl->render();

    // Read the pixels as the GPU has them (RGBA bytes, bottom row first),
    // into the same buffer every frame. QOpenGLFramebufferObject::toImage()
    // would turn the picture over and un-premultiply it: two more passes
    // over every pixel, and the frame is opaque anyway.
    if (m_frame.size() != m_size || m_frame.format() != QImage::Format_RGBX8888)
        m_frame = QImage(m_size, QImage::Format_RGBX8888);
    QOpenGLFunctions *gl = m_context->functions();
    m_fbo->bind();
    gl->glPixelStorei(GL_PACK_ALIGNMENT, 4);
    gl->glReadPixels(0, 0, m_size.width(), m_size.height(), GL_RGBA, GL_UNSIGNED_BYTE, m_frame.bits());

    emit rawFrameReady(m_frame);

    static const QMetaMethod frameReadySignal = QMetaMethod::fromSignal(&CarScreen::frameReady);
    const bool still = !m_snapshotName.isEmpty();
    if (!still && !isSignalConnected(frameReadySignal))
        return;
    const QImage frame = m_frame.mirrored(false, true);
    if (still && --m_snapshotWait <= 0) {
        const QString dir = QDir::homePath() + QStringLiteral("/carfish-shots");
        QDir().mkpath(dir);
        const QString path = dir + QLatin1Char('/') + m_snapshotName + QStringLiteral(".png");
        const bool ok = frame.save(path, "PNG");
        emit logMessage(QStringLiteral("snapshot %1 %2").arg(path, ok ? QStringLiteral("saved") : QStringLiteral("FAILED")));
        const QString name = m_snapshotName;
        m_snapshotName.clear();
        emit snapshotSaved(name);
    }
    emit frameReady(frame);
}

void CarScreen::snapshot(const QString &name)
{
    if (!m_previewTools)
        return;
    // A file name only: letters, digits, '-', '_' and '.'.
    QString clean;
    for (const QChar c : name)
        if (c.isLetterOrNumber() || c == QLatin1Char('-') || c == QLatin1Char('_') || c == QLatin1Char('.'))
            clean += c;
    while (clean.startsWith(QLatin1Char('.')))
        clean.remove(0, 1);
    if (clean.isEmpty())
        return;
    m_snapshotName = clean;
    m_snapshotWait = 2; // let the scene's last change reach the screen
}

void CarScreen::tap(qreal x, qreal y)
{
    if (!m_previewTools)
        return;
    const QPointF pos(x, y);
    touch(Press, pos);
    QTimer::singleShot(120, this, [this, pos] { touch(Release, pos); });
}

void CarScreen::hold(qreal x, qreal y, int ms)
{
    if (!m_previewTools)
        return;
    const QPointF pos(x, y);
    touch(Press, pos);
    QTimer::singleShot(ms, this, [this, pos] { touch(Release, pos); });
}

void CarScreen::swipe(qreal x0, qreal y0, qreal x1, qreal y1, int ms)
{
    if (!m_previewTools)
        return;
    const QPointF from(x0, y0), to(x1, y1);
    const int steps = qMax(4, ms / 30);
    touch(Press, from);
    for (int i = 1; i <= steps; ++i) {
        const QPointF at = from + (to - from) * (qreal(i) / steps);
        QTimer::singleShot(ms * i / steps, this, [this, at] { touch(Move, at); });
    }
    QTimer::singleShot(ms + 40, this, [this, to] { touch(Release, to); });
}

void CarScreen::touch(TouchAction action, const QPointF &pos)
{
    if (!m_window)
        return;
    QEvent::Type type = QEvent::MouseMove;
    Qt::MouseButtons buttons = Qt::LeftButton;
    if (action == Press)
        type = QEvent::MouseButtonPress;
    else if (action == Release) {
        type = QEvent::MouseButtonRelease;
        buttons = Qt::NoButton;
    }
    if (m_overlay && action == Press)
        QMetaObject::invokeMethod(m_overlay, "showTap", Q_ARG(QVariant, pos.x()), Q_ARG(QVariant, pos.y()));
    QMouseEvent ev(type, pos, pos, pos, Qt::LeftButton, buttons, Qt::NoModifier);
    QCoreApplication::sendEvent(m_window, &ev);
}
