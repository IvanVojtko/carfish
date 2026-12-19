#include "carscreenstream.h"

#include "carscreen.h"

#include <QTimer>

#include <cstring>

// The car pulls pictures at its own pace (a VW MIB2 took about 20 a second);
// rendering faster only makes more frames to merge.
static constexpr int kFps = 20;

// The smallest rectangle around every pixel that differs between a and b
// (same size and format, Pixel = the format's pixel type). Null when equal.
template <typename Pixel>
static QRect changedRect(const QImage &a, const QImage &b)
{
    const int w = a.width(), h = a.height();
    const size_t rowBytes = size_t(w) * sizeof(Pixel);
    int top = -1, bottom = -1;
    for (int y = 0; y < h; ++y) {
        if (std::memcmp(a.constScanLine(y), b.constScanLine(y), rowBytes) != 0) {
            if (top < 0)
                top = y;
            bottom = y;
        }
    }
    if (top < 0)
        return QRect();
    int left = w, right = -1;
    for (int y = top; y <= bottom; ++y) {
        const Pixel *pa = reinterpret_cast<const Pixel *>(a.constScanLine(y));
        const Pixel *pb = reinterpret_cast<const Pixel *>(b.constScanLine(y));
        for (int x = 0; x < left; ++x) {
            if (pa[x] != pb[x]) {
                left = x;
                break;
            }
        }
        for (int x = w - 1; x > right; --x) {
            if (pa[x] != pb[x]) {
                right = x;
                break;
            }
        }
    }
    return QRect(QPoint(left, top), QPoint(right, bottom));
}

CarScreenStream::CarScreenStream(CarScreen *screen, const QUrl &carQml, QObject *parent)
    : carfish::ScreenStream(parent)
    , m_screen(screen)
    , m_carQml(carQml)
{
}

CarScreenStream::~CarScreenStream()
{
    if (m_running || m_stopPending)
        stopScreen();
}

bool CarScreenStream::start(const carfish::ScreenFormat &format, QString *error)
{
    if (!m_screen) {
        *error = QStringLiteral("no car screen");
        return false;
    }
    m_format = format.imageFormat == QImage::Format_RGB16 ? QImage::Format_RGB16 : QImage::Format_RGB32;
    m_last = QImage();
    m_stopPending = false; // CarScreen::start() replaces the running scene itself
    connect(m_screen.data(), &CarScreen::frameReady, this, &CarScreenStream::onFrame, Qt::UniqueConnection);
    if (!m_screen->start(m_carQml, format.size, kFps, error)) {
        disconnect(m_screen.data(), &CarScreen::frameReady, this, &CarScreenStream::onFrame);
        return false;
    }
    m_running = true;
    QString display;
    if (format.displayPixels.isValid())
        display = tr(", the car's display %1x%2").arg(format.displayPixels.width()).arg(format.displayPixels.height());
    if (format.displayMillimetres.isValid())
        display += tr(" (%1x%2 mm)").arg(format.displayMillimetres.width()).arg(format.displayMillimetres.height());
    emit log(tr("car UI: %1x%2 %3 at up to %4 fps%5")
                 .arg(format.size.width()).arg(format.size.height())
                 .arg(m_format == QImage::Format_RGB16 ? QStringLiteral("RGB 565") : QStringLiteral("ARGB 888"))
                 .arg(kFps).arg(display));
    return true;
}

void CarScreenStream::stop()
{
    m_running = false;
    m_last = QImage();
    if (!m_screen)
        return;
    disconnect(m_screen.data(), &CarScreen::frameReady, this, &CarScreenStream::onFrame);
    // Not here: the session calls stop() from inside the car's socket
    // signals, and tearing down the QQuickWindow runs pending deleteLater()s
    // at once, the socket's included, while Qt is still in it (heap
    // corruption when the car hung up). Pictures stop now; the scene goes
    // a moment later.
    m_stopPending = true;
    QTimer::singleShot(0, this, [this] {
        if (m_stopPending && !m_running)
            stopScreen();
    });
}

void CarScreenStream::stopScreen()
{
    m_stopPending = false;
    if (m_screen)
        m_screen->stop();
}

void CarScreenStream::onFrame(const QImage &rgba)
{
    if (!m_running)
        return;
    const QImage image = rgba.convertToFormat(m_format);
    if (m_last.isNull() || m_last.size() != image.size()) {
        m_last = image;
        emit frame(image, QRect());
        return;
    }
    const QRect changed = m_format == QImage::Format_RGB16 ? changedRect<quint16>(m_last, image)
                                                          : changedRect<quint32>(m_last, image);
    if (changed.isNull())
        return; // nothing moved: the car's request stays open until something does
    m_last = image;
    emit frame(image, changed);
}
