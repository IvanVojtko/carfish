#include "controller.h"
#include "carfish_version.h"
#include "crashlog.h"
#include "games/doomview.h"
#include "media/audiosource.h"

#include <QCommandLineParser>
#include <QDBusConnection>
#include <QDBusError>
#include <QGuiApplication>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickView>
#include <QScopedPointer>
#include <QTimer>

#ifndef CARFISH_DESKTOP
#include <sailfishapp.h>
#endif

#include <gst/gst.h>

#include <QDir>

#include <dlfcn.h>

// Headless mode runs a session without the phone UI, e.g. over SSH on the
// phone or on a desktop PC against a fake head unit:
//   carfish --headless --mode tcp-server --cert c.pem --key k.pem
// MirrorLink against the library's scripted car (tools/fake_ml_hu.py):
//   carfish --headless --mode mirrorlink-local
//   python3 fake_ml_hu.py --url http://127.0.0.1:8080/description.xml
static int runHeadless(QGuiApplication &app)
{
    QCommandLineParser p;
    p.addHelpOption();
    p.addOption({ QStringLiteral("headless"), QStringLiteral("Run without UI.") });
    p.addOption({ QStringLiteral("mode"), QStringLiteral("wireless | usb | tcp-server | mirrorlink (USB) | mirrorlink-local (127.0.0.1, no USB)"), QStringLiteral("mode"),
                  QStringLiteral("tcp-server") });
    p.addOption({ QStringLiteral("cert"), QStringLiteral("PEM certificate chain."), QStringLiteral("file") });
    p.addOption({ QStringLiteral("key"), QStringLiteral("PEM private key."), QStringLiteral("file") });
    p.addOption({ QStringLiteral("car-qml"), QStringLiteral("QML scene projected to the car."), QStringLiteral("file") });
    p.addOption({ QStringLiteral("audio-device"),
                  QStringLiteral("PulseAudio source for car media audio, or \"none\" (default: loopback capture)."),
                  QStringLiteral("source") });
    p.addOption({ QStringLiteral("preview"),
                  QStringLiteral("Render the car UI to ~/carfish-preview.png (no car).") });
    p.addOption({ QStringLiteral("preview-size"),
                  QStringLiteral("Preview resolution, e.g. 800x480 (default 1920x1080)."),
                  QStringLiteral("WxH") });
    p.addOption({ QStringLiteral("preview-dpi"),
                  QStringLiteral("The density a head unit would report for the preview, e.g. 160 (default: none)."),
                  QStringLiteral("dpi") });
    p.addOption({ QStringLiteral("test-hw-encoder"),
                  QStringLiteral("Try the phone's hardware H.264 encoder with test pictures (size: --preview-size, "
                                 "default 1920x1080), keep what it made as ~/carfish-hwtest.h264 and exit. "
                                 "Changes no setting.") });
    p.process(app);

    QQmlEngine engine;
    Controller controller(&engine);
    controller.appendLog(QStringLiteral("Carfish %1 started headless (pid %2)")
                             .arg(controller.version()).arg(QCoreApplication::applicationPid()));
    if (p.isSet(QStringLiteral("cert")))
        controller.setCertPath(p.value(QStringLiteral("cert")));
    if (p.isSet(QStringLiteral("key")))
        controller.setKeyPath(p.value(QStringLiteral("key")));
    if (p.isSet(QStringLiteral("audio-device")))
        controller.setAudioDevice(p.value(QStringLiteral("audio-device")));
    if (p.isSet(QStringLiteral("car-qml")))
        controller.setCarQml(QUrl::fromLocalFile(p.value(QStringLiteral("car-qml"))));

    if (p.isSet(QStringLiteral("test-hw-encoder"))) {
        QSize size(1920, 1080);
        const QStringList wh = p.value(QStringLiteral("preview-size")).split(QLatin1Char('x'));
        if (wh.size() == 2 && wh[0].toInt() > 0 && wh[1].toInt() > 0)
            size = QSize(wh[0].toInt(), wh[1].toInt());
        QObject::connect(&controller, &Controller::hwEncoderTested, &app, [&app](bool works, const QString &detail) {
            fprintf(stderr, "carfish: hardware encoder %s: %s\n", works ? "works" : "not usable", qPrintable(detail));
            app.exit(works ? 0 : 1);
        });
        controller.testHwEncoder(size, false, QDir::homePath() + QStringLiteral("/carfish-hwtest.h264"));
        return app.exec();
    }

    // Desk preview: render the projected UI and dump PNGs, no transport/session.
    if (p.isSet(QStringLiteral("preview"))) {
        QSize size(1920, 1080);
        if (p.isSet(QStringLiteral("preview-size"))) {
            const QStringList wh = p.value(QStringLiteral("preview-size")).split(QLatin1Char('x'));
            if (wh.size() == 2 && wh[0].toInt() > 0 && wh[1].toInt() > 0)
                size = QSize(wh[0].toInt(), wh[1].toInt());
        }
        controller.startPreview(size, 5, p.value(QStringLiteral("preview-dpi")).toInt());
        return app.exec();
    }

    const QString mode = p.value(QStringLiteral("mode"));
    if (mode == QLatin1String("mirrorlink"))
        controller.startMirrorLink();
    else if (mode == QLatin1String("mirrorlink-local"))
        controller.startMirrorLink(QStringLiteral("127.0.0.1"));
    else
        controller.start(mode == QLatin1String("wireless") ? Controller::Wireless
                         : mode == QLatin1String("usb")    ? Controller::Usb
                                                           : Controller::TcpServer);
    // start() bails synchronously (without ever running) when the credentials
    // in phone storage are missing or invalid; don't hang the event loop.
    if (!controller.running()) {
        fprintf(stderr, "carfish: %s\n", qPrintable(controller.certStatus()));
        return 1;
    }
    QObject::connect(&controller, &Controller::runningChanged, &app, [&] {
        if (!controller.running())
            app.exit(1);
    });
    const int ret = app.exec();
    controller.closeDown();
    AudioSource::finishPending(); // as in main()
    return ret;
}

#ifndef CARFISH_DESKTOP
// Qt Quick asks for a scene graph context twice here: once for the phone UI
// (QSGRenderLoop) and once for the car screen (QQuickRenderControl), and each
// deletes its own in a cleanup routine that ~QGuiApplication runs. Sailfish's
// scene graph plugin ("customcontext") gives both the same object, so the
// second delete crashed every exit after a car screen had been made. Leave it
// to the car screen's routine: the render loop, and the context when there was
// no car screen, end with the process instead. Harmless with a fixed plugin
// (https://github.com/sailfishos/qtscenegraph-adaptation/pull/5).
// Looked up by name: the function is private to Qt Quick, and without it the
// exit is merely as it was.
static void keepRenderLoopCleanupFromCrashing()
{
    typedef void (*Cleanup)();
    if (void *f = ::dlsym(RTLD_DEFAULT, "_ZN13QSGRenderLoop7cleanupEv"))
        qRemovePostRoutine(reinterpret_cast<Cleanup>(f));
}
#endif

int main(int argc, char *argv[])
{
    crashlog::install((QDir::homePath() + QStringLiteral("/carfish.log")).toLocal8Bit().constData(), CARFISH_VERSION);
    // A crash while closing says which step it was in. This one is destroyed
    // last, after the Qt application object.
    struct AfterMain {
        ~AfterMain() { crashlog::setStage("running exit handlers, after main()"); }
    } afterMain;
    QCoreApplication::setApplicationVersion(QStringLiteral(CARFISH_VERSION));
    gst_init(&argc, &argv);
    DoomView::registerType(); // the car UI's Entertainment pane

#ifdef CARFISH_DESKTOP
    QGuiApplication app(argc, argv);
    return runHeadless(app);
#else
    QScopedPointer<QGuiApplication> app(SailfishApp::application(argc, argv));
    if (app->arguments().contains(QStringLiteral("--headless")))
        return runHeadless(*app);

    QScopedPointer<QQuickView> view(SailfishApp::createView());
    QScopedPointer<Controller> owner(new Controller(view->engine()));
    Controller &controller = *owner;
    controller.appendLog(QStringLiteral("Carfish %1 started (pid %2)")
                             .arg(controller.version()).arg(QCoreApplication::applicationPid()));
    QObject::connect(app.data(), &QCoreApplication::aboutToQuit, &controller,
                     [&controller] {
                         controller.appendLog(QStringLiteral("app closed"));
                         crashlog::setStage("leaving the event loop");
                     });
    controller.setCarQml(QUrl::fromLocalFile(SailfishApp::pathTo(QStringLiteral("carqml/CarMain.qml")).toLocalFile()));
    view->rootContext()->setContextProperty(QStringLiteral("controller"), &controller);
    view->setSource(SailfishApp::pathToMainQml());
    view->show();
    // Automatic start: carfish-autostartd calls us here (launching us with
    // --autostarted first when we aren't running).
    controller.setLaunchedForCar(app->arguments().contains(QStringLiteral("--autostarted")));
    new AppAdaptor(&controller);
    QDBusConnection session = QDBusConnection::sessionBus();
    if (!session.registerObject(QStringLiteral("/org/carfish/App"), &controller)
            || !session.registerService(QStringLiteral("org.carfish.App")))
        controller.appendLog(QStringLiteral("automatic start unavailable: %1").arg(session.lastError().message()));
    const int ret = app->exec();

    // Tear down in dependency order. The phone UI binds to `controller`, and a
    // session puts the car screen's objects into the same QML engine, so the
    // controller must outlive the view: end the session (and the car QML it
    // created in this engine) first, then the UI, then the controller. The
    // reverse order let the UI's teardown reach freed objects, which is the
    // likely cause of the crash on exit after a drive.
    crashlog::setStage("ending the session");
    session.unregisterObject(QStringLiteral("/org/carfish/App"));
    controller.closeDown();
    // Closed while music played to the car: its streams go back to the phone's
    // own output now. The timer for that can't fire any more, and they stayed
    // on the silent capture sink, so the phone played without sound.
    AudioSource::finishPending();
    crashlog::setStage("closing the phone UI");
    view.reset();
    crashlog::setStage("deleting the controller");
    owner.reset();
    crashlog::setStage("closing the Qt application");
    keepRenderLoopCleanupFromCrashing();
    return ret;
#endif
}
