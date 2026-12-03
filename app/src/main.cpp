#include "controller.h"
#include "carfish_version.h"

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

#include <csignal>
#include <cstdint>
#include <cstring>
#include <fcntl.h>
#include <sys/syscall.h>
#include <ucontext.h>
#include <unistd.h>
#if defined(__GLIBC__)
#include <execinfo.h>
#endif

// A crash used to leave no trace in carfish.log (the system journal needs
// root to read). On a fatal signal, append the signal and a raw backtrace to
// the log with async-signal-safe calls, then die the normal way.
static int g_crashFd = -1;

// Async-signal-safe formatting helpers for the crash handler.
struct CrashLine {
    char buf[256];
    size_t n = 0;
    void add(const char *s) { while (*s && n < sizeof(buf) - 1) buf[n++] = *s++; }
    void hex(uintptr_t v)
    {
        char tmp[2 + 2 * sizeof(v)];
        int i = 0;
        do { tmp[i++] = "0123456789abcdef"[v & 0xf]; v >>= 4; } while (v && i < int(sizeof(tmp)));
        add("0x");
        while (i > 0 && n < sizeof(buf) - 1) buf[n++] = tmp[--i];
    }
    void dec(long v)
    {
        char tmp[24];
        int i = 0;
        if (v < 0) { add("-"); v = -v; }
        do { tmp[i++] = char('0' + v % 10); v /= 10; } while (v && i < int(sizeof(tmp)));
        while (i > 0 && n < sizeof(buf) - 1) buf[n++] = tmp[--i];
    }
    void flush(int fd) { buf[n++] = '\n'; (void)!::write(fd, buf, n); n = 0; }
};

static uintptr_t crashPc(void *ucontext)
{
    const ucontext_t *uc = static_cast<const ucontext_t *>(ucontext);
    if (!uc)
        return 0;
#if defined(__aarch64__)
    return uintptr_t(uc->uc_mcontext.pc);
#elif defined(__arm__)
    return uintptr_t(uc->uc_mcontext.arm_pc);
#elif defined(__x86_64__)
    return uintptr_t(uc->uc_mcontext.gregs[REG_RIP]);
#elif defined(__i386__)
    return uintptr_t(uc->uc_mcontext.gregs[REG_EIP]);
#else
    return 0;
#endif
}

// Writes the /proc/self/maps line that contains `addr` (which library the
// crash happened in), using only read()/write().
static void writeMapping(int fd, uintptr_t addr)
{
    const int maps = ::open("/proc/self/maps", O_RDONLY | O_CLOEXEC);
    if (maps < 0)
        return;
    char buf[4096];
    char line[512];
    size_t len = 0;
    ssize_t got;
    bool found = false;
    while (!found && (got = ::read(maps, buf, sizeof(buf))) > 0) {
        for (ssize_t i = 0; i < got && !found; ++i) {
            if (buf[i] != '\n') {
                if (len < sizeof(line) - 1)
                    line[len++] = buf[i];
                continue;
            }
            // "start-end perms ..." in hex
            uintptr_t start = 0, end = 0;
            size_t p = 0;
            auto parse = [&](uintptr_t &v) {
                for (; p < len; ++p) {
                    const char c = line[p];
                    const int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
                    if (d < 0)
                        break;
                    v = (v << 4) | uintptr_t(d);
                }
            };
            parse(start);
            ++p; // '-'
            parse(end);
            if (addr >= start && addr < end) {
                const char pre[] = "  in: ";
                (void)!::write(fd, pre, sizeof(pre) - 1);
                line[len++] = '\n';
                (void)!::write(fd, line, len);
                found = true;
            }
            len = 0;
        }
    }
    ::close(maps);
}

static void crashHandler(int sig, siginfo_t *info, void *ucontext)
{
    if (g_crashFd >= 0) {
        const char *name = sig == SIGSEGV ? "SIGSEGV" : sig == SIGABRT ? "SIGABRT" : sig == SIGBUS ? "SIGBUS"
                         : sig == SIGFPE ? "SIGFPE" : sig == SIGILL ? "SIGILL" : "signal";
        CrashLine l;
        l.add("CRASH: Carfish " CARFISH_VERSION " died on ");
        l.add(name);
        l.flush(g_crashFd);
        // Where and in which thread, written before the backtrace: unwinding a
        // broken stack can itself fault, and then nothing more gets written.
        const uintptr_t pc = crashPc(ucontext);
        const long tid = long(::syscall(SYS_gettid));
        l.add("  pc ");
        l.hex(pc);
        if (info && info->si_code > 0 && (sig == SIGSEGV || sig == SIGBUS)) { // a real fault, not kill()
            l.add(" fault address ");
            l.hex(uintptr_t(info->si_addr));
        }
        l.add(tid == long(::getpid()) ? " in the main thread" : " in thread ");
        if (tid != long(::getpid()))
            l.dec(tid);
        l.flush(g_crashFd);
        if (pc)
            writeMapping(g_crashFd, pc);
#if defined(__GLIBC__)
        void *frames[48];
        const int depth = backtrace(frames, 48);
        backtrace_symbols_fd(frames, depth, g_crashFd);
#endif
    }
    ::signal(sig, SIG_DFL);
    ::raise(sig);
}

static void installCrashHandler()
{
    const QByteArray path = (QDir::homePath() + QStringLiteral("/carfish.log")).toLocal8Bit();
    g_crashFd = ::open(path.constData(), O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC, 0644);
#if defined(__GLIBC__)
    // backtrace() loads libgcc on first use, which is not safe inside a signal
    // handler; warm it up now.
    void *warm[1];
    backtrace(warm, 1);
#endif
    struct sigaction sa;
    std::memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = crashHandler;
    sa.sa_flags = SA_SIGINFO | SA_RESETHAND; // a second fault kills us the normal way
    sigemptyset(&sa.sa_mask);
    for (int sig : { SIGSEGV, SIGABRT, SIGBUS, SIGFPE, SIGILL })
        ::sigaction(sig, &sa, nullptr);
}

// Headless mode runs a session without the phone UI, e.g. over SSH on the
// phone or on a desktop PC against a fake head unit:
//   carfish --headless --mode tcp-server --cert c.pem --key k.pem
static int runHeadless(QGuiApplication &app)
{
    QCommandLineParser p;
    p.addHelpOption();
    p.addOption({ QStringLiteral("headless"), QStringLiteral("Run without UI.") });
    p.addOption({ QStringLiteral("mode"), QStringLiteral("wireless | usb | tcp-server"), QStringLiteral("mode"),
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

    // Desk preview: render the projected UI and dump PNGs, no transport/session.
    if (p.isSet(QStringLiteral("preview"))) {
        QSize size(1920, 1080);
        if (p.isSet(QStringLiteral("preview-size"))) {
            const QStringList wh = p.value(QStringLiteral("preview-size")).split(QLatin1Char('x'));
            if (wh.size() == 2 && wh[0].toInt() > 0 && wh[1].toInt() > 0)
                size = QSize(wh[0].toInt(), wh[1].toInt());
        }
        controller.startPreview(size);
        return app.exec();
    }

    const QString mode = p.value(QStringLiteral("mode"));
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
    return app.exec();
}

int main(int argc, char *argv[])
{
    installCrashHandler();
    QCoreApplication::setApplicationVersion(QStringLiteral(CARFISH_VERSION));
    gst_init(&argc, &argv);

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
                     [&controller] { controller.appendLog(QStringLiteral("app closed")); });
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
    session.unregisterObject(QStringLiteral("/org/carfish/App"));
    controller.stop();
    view.reset();
    owner.reset();
    return ret;
#endif
}
