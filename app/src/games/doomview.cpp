#include "doomview.h"

#include "doomgame.h"

#include <QQuickWindow>
#include <QSGSimpleTextureNode>
#include <QtQml>

DoomView::DoomView(QQuickItem *parent)
    : QQuickItem(parent)
{
    setFlag(ItemHasContents, true);
}

void DoomView::registerType()
{
    qmlRegisterType<DoomView>("Carfish.Games", 1, 0, "DoomView");
}

QObject *DoomView::game() const
{
    return m_game;
}

void DoomView::setGame(QObject *game)
{
    DoomGame *g = qobject_cast<DoomGame *>(game);
    if (g == m_game)
        return;
    if (m_game)
        m_game->disconnect(this);
    m_game = g;
    if (m_game) {
        connect(m_game, &DoomGame::frameChanged, this, [this] {
            m_dirty = true;
            update();
        });
    }
    m_dirty = true;
    update();
    emit gameChanged();
}

QRectF DoomView::pictureRect() const
{
    // 4:3, as large as fits, centred.
    qreal w = width();
    qreal h = w * 3 / 4;
    if (h > height()) {
        h = height();
        w = h * 4 / 3;
    }
    return QRectF((width() - w) / 2, (height() - h) / 2, w, h);
}

void DoomView::geometryChanged(const QRectF &newGeometry, const QRectF &oldGeometry)
{
    QQuickItem::geometryChanged(newGeometry, oldGeometry);
    if (newGeometry.size() != oldGeometry.size()) {
        m_dirty = true;
        update();
        emit pictureRectChanged();
    }
}

QSGNode *DoomView::updatePaintNode(QSGNode *old, UpdatePaintNodeData *)
{
    const QImage frame = m_game ? m_game->frame() : QImage();
    if (frame.isNull() || !window()) {
        delete old;
        return nullptr;
    }
    auto *node = static_cast<QSGSimpleTextureNode *>(old);
    if (!node) {
        node = new QSGSimpleTextureNode;
        node->setOwnsTexture(true);
        m_dirty = true;
    }
    if (m_dirty) {
        // A fresh texture per frame: 640x400 at 35 fps is a small upload.
        QSGTexture *tex = window()->createTextureFromImage(frame);
        tex->setFiltering(QSGTexture::Linear);
        node->setTexture(tex);   // deletes the previous one (owns it)
        node->setFiltering(QSGTexture::Linear);
        m_dirty = false;
    }
    node->setRect(pictureRect());
    return node;
}
