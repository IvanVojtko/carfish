#include "doomgame.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QProcessEnvironment>
#include <QStandardPaths>

namespace {

// Must match doom/cf_video.c.
constexpr int kWidth = 320;
constexpr int kHeight = 200;
constexpr int kHeader = 8;
constexpr int kFrameSize = kHeader + 768 + kWidth * kHeight;

struct KnownWad {
    const char *file;
    const char *title;
};
// In the order offered: the full games before the shareware/free ones.
const KnownWad kKnownWads[] = {
    { "doom2.wad", "DOOM II" },
    { "plutonia.wad", "Final DOOM: Plutonia" },
    { "tnt.wad", "Final DOOM: TNT" },
    { "doomu.wad", "The Ultimate DOOM" },
    { "doom.wad", "DOOM" },
    { "doom1.wad", "DOOM (shareware)" },
    { "freedoom2.wad", "Freedoom: Phase 2" },
    { "freedoom1.wad", "Freedoom: Phase 1" },
};

QString dataDir()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)
        + QStringLiteral("/carfish/doom");
}

QStringList searchDirs()
{
    const QString home = QDir::homePath();
    QStringList dirs{ home + QStringLiteral("/Documents/Doom"),
                      home + QStringLiteral("/Documents"),
                      home + QStringLiteral("/Downloads"),
                      dataDir() };
    // A memory card: <card>/Doom
    const QDir media(QStringLiteral("/run/media/") + QFileInfo(home).fileName());
    for (const QString &card : media.entryList(QDir::Dirs | QDir::NoDotAndDotDot))
        dirs << media.filePath(card) + QStringLiteral("/Doom");
    return dirs;
}

} // namespace

DoomGame::DoomGame(QObject *parent)
    : QObject(parent)
{
    m_proc.setProcessChannelMode(QProcess::SeparateChannels);
    connect(&m_proc, &QProcess::readyReadStandardOutput, this, &DoomGame::readFrames);
    connect(&m_proc, &QProcess::readyReadStandardError, this, &DoomGame::readLog);
    connect(&m_proc, static_cast<void (QProcess::*)(int, QProcess::ExitStatus)>(&QProcess::finished),
            this, &DoomGame::finished);
    connect(&m_proc, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) {
            setError(tr("DOOM could not be started"));
            emit runningChanged();
        }
    });
    m_killTimer.setSingleShot(true);
    connect(&m_killTimer, &QTimer::timeout, this, [this] {
        if (running())
            m_proc.kill();
    });
    rescan();
}

DoomGame::~DoomGame()
{
    if (running()) {
        m_proc.disconnect(this);
        m_proc.kill();
        m_proc.waitForFinished(1000);
    }
}

QString DoomGame::wadHint() const
{
    return QStringLiteral("Documents/Doom");
}

bool DoomGame::installed() const
{
    return QFileInfo(QCoreApplication::applicationDirPath() + QStringLiteral("/carfish-doom")).isExecutable();
}

void DoomGame::rescan()
{
    QVariantList found;
    const QStringList dirs = searchDirs();
    for (const KnownWad &known : kKnownWads) {
        // The first copy of each game; name filters ignore case, so
        // DOOM2.WAD from an old DOS install is found too.
        for (const QString &dir : dirs) {
            const QFileInfoList hits = QDir(dir).entryInfoList(
                { QString::fromLatin1(known.file) }, QDir::Files | QDir::Readable);
            if (hits.isEmpty())
                continue;
            found << QVariantMap{ { QStringLiteral("path"), hits.first().absoluteFilePath() },
                                  { QStringLiteral("file"), hits.first().fileName() },
                                  { QStringLiteral("title"), QString::fromLatin1(known.title) } };
            break;
        }
    }
    if (found != m_wads) {
        m_wads = found;
        emit wadsChanged();
    }
}

bool DoomGame::start(const QString &wadPath)
{
    if (!m_allowed) {
        setError(tr("DOOM can only be played while the car is parked"));
        return false;
    }
    if (running())
        return true;
    if (!installed()) {
        setError(tr("carfish-doom is missing from this installation"));
        return false;
    }
    if (!QFileInfo(wadPath).isReadable()) {
        setError(tr("Cannot read %1").arg(wadPath));
        rescan();
        return false;
    }
    QDir().mkpath(dataDir());
    m_title.clear();
    for (const QVariant &w : m_wads) {
        const QVariantMap map = w.toMap();
        if (map.value(QStringLiteral("path")).toString() == wadPath)
            m_title = map.value(QStringLiteral("title")).toString();
    }
    setError(QString());
    m_buf.clear();
    m_logBuf.clear();
    m_frame = QImage();
    m_controller.clear();
    m_stopping = false;
    setPaused(false);

    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    // Lets Carfish's media capture pick the game's sound up for the car.
    env.insert(QStringLiteral("PULSE_PROP"), QStringLiteral("media.role=game"));
    m_proc.setProcessEnvironment(env);
    // Saved games and settings live in the working directory / -config file.
    m_proc.setWorkingDirectory(dataDir());
    m_proc.start(QCoreApplication::applicationDirPath() + QStringLiteral("/carfish-doom"),
                 { QStringLiteral("-iwad"), wadPath,
                   QStringLiteral("-config"), dataDir() + QStringLiteral("/doomrc") });
    emit logMessage(tr("doom: starting %1").arg(QFileInfo(wadPath).fileName()));
    emit runningChanged();
    emit controllerChanged();
    return true;
}

void DoomGame::stop()
{
    if (!running())
        return;
    m_stopping = true;
    send("quit\n");     // saves its settings and exits
    m_killTimer.start(1500);
}

void DoomGame::send(const QByteArray &command)
{
    if (running())
        m_proc.write(command);
}

void DoomGame::pause()
{
    if (!running() || m_paused)
        return;
    send("pause\n");
    setPaused(true);
}

bool DoomGame::resume()
{
    if (!running() || !m_paused)
        return running();
    if (!m_allowed || !m_shown)
        return false;
    send("resume\n");
    setPaused(false);
    return true;
}

void DoomGame::setPaused(bool paused)
{
    if (m_paused == paused)
        return;
    m_paused = paused;
    emit pausedChanged();
}

void DoomGame::setShown(bool shown)
{
    m_shown = shown;
    if (!shown)
        pause();
}

void DoomGame::setAllowed(bool allowed)
{
    if (m_allowed == allowed)
        return;
    m_allowed = allowed;
    if (!allowed) {
        pause();
        if (running())
            emit logMessage(tr("doom: paused, the car is moving"));
    }
    emit allowedChanged();
}

void DoomGame::key(int doomKey, bool down)
{
    if (!running() || m_paused || doomKey <= 0 || doomKey > 255)
        return;
    send(QByteArrayLiteral("key ") + QByteArray::number(doomKey) + (down ? " 1\n" : " 0\n"));
}

void DoomGame::readFrames()
{
    m_buf.append(m_proc.readAllStandardOutput());
    int latest = -1;
    int pos = 0;
    for (;;) {
        const int at = m_buf.indexOf("CFDM", pos);
        if (at < 0) {
            // keep a possible partial magic at the end
            pos = qMax(pos, m_buf.size() - 3);
            break;
        }
        if (m_buf.size() - at < kFrameSize) {
            pos = at;
            break;
        }
        latest = at;
        pos = at + kFrameSize;
    }
    // Draw only the newest complete frame; drop anything older.
    if (latest >= 0 && !m_paused && m_allowed) {
        const uchar *pal = reinterpret_cast<const uchar *>(m_buf.constData()) + latest + kHeader;
        const uchar *px = pal + 768;
        QRgb colors[256];
        for (int i = 0; i < 256; ++i)
            colors[i] = qRgb(pal[i * 3], pal[i * 3 + 1], pal[i * 3 + 2]);
        if (m_frame.size() != QSize(kWidth * 2, kHeight * 2))
            m_frame = QImage(kWidth * 2, kHeight * 2, QImage::Format_RGB32);
        // Each pixel doubled: the view then scales smoothly without blurring
        // the pixels into mush (or shimmering, as plain nearest would).
        for (int y = 0; y < kHeight; ++y) {
            QRgb *a = reinterpret_cast<QRgb *>(m_frame.scanLine(y * 2));
            QRgb *b = reinterpret_cast<QRgb *>(m_frame.scanLine(y * 2 + 1));
            const uchar *src = px + y * kWidth;
            for (int x = 0; x < kWidth; ++x) {
                const QRgb c = colors[src[x]];
                a[x * 2] = a[x * 2 + 1] = b[x * 2] = b[x * 2 + 1] = c;
            }
        }
        emit frameChanged();
    }
    m_buf.remove(0, pos);
}

void DoomGame::readLog()
{
    m_logBuf.append(m_proc.readAllStandardError());
    int nl;
    while ((nl = m_logBuf.indexOf('\n')) >= 0) {
        const QString line = QString::fromLocal8Bit(m_logBuf.left(nl)).trimmed();
        m_logBuf.remove(0, nl + 1);
        if (line.isEmpty())
            continue;
        if (line.startsWith(QLatin1Char('@'))) {
            const QString status = line.mid(1);
            QString pad = m_controller;
            if (status.startsWith(QLatin1String("pad ")))
                pad = status.mid(4);
            else if (status.startsWith(QLatin1String("keyboard ")))
                pad = m_controller.isEmpty() ? status.mid(9) : m_controller;
            else if (status == QLatin1String("nopad"))
                pad.clear();
            if (pad != m_controller) {
                m_controller = pad;
                emit controllerChanged();
            }
            continue;
        }
        if (line.startsWith(QLatin1String("Error: ")))
            setError(line.mid(7));
        emit logMessage(QStringLiteral("doom: ") + line);
    }
}

void DoomGame::finished(int code, QProcess::ExitStatus status)
{
    m_killTimer.stop();
    if (!m_stopping && m_error.isEmpty() && (status != QProcess::NormalExit || code != 0))
        setError(tr("DOOM stopped unexpectedly"));
    emit logMessage(tr("doom: exited (%1)").arg(status == QProcess::NormalExit ? QString::number(code)
                                                                              : tr("crashed")));
    m_stopping = false;
    m_frame = QImage();
    m_buf.clear();
    setPaused(false);
    if (!m_controller.isEmpty()) {
        m_controller.clear();
        emit controllerChanged();
    }
    emit frameChanged();
    emit runningChanged();
}

void DoomGame::setError(const QString &error)
{
    if (m_error == error)
        return;
    m_error = error;
    emit errorChanged();
}
