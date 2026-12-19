#pragma once

#include <QPointer>
#include <QQuickItem>

class DoomGame;

// Draws DoomGame's frames, scaled to fit the item at DOOM's 4:3 aspect
// (its 320x200 pixels were made for 4:3 screens) and centred.
// QML: import Carfish.Games 1.0; DoomView { game: games }
class DoomView : public QQuickItem
{
    Q_OBJECT
    Q_PROPERTY(QObject *game READ game WRITE setGame NOTIFY gameChanged)
    // The picture's rectangle inside the item, for overlays.
    Q_PROPERTY(QRectF pictureRect READ pictureRect NOTIFY pictureRectChanged)
public:
    explicit DoomView(QQuickItem *parent = nullptr);

    QObject *game() const;
    void setGame(QObject *game);
    QRectF pictureRect() const;

    static void registerType();

signals:
    void gameChanged();
    void pictureRectChanged();

protected:
    QSGNode *updatePaintNode(QSGNode *old, UpdatePaintNodeData *) override;
    void geometryChanged(const QRectF &newGeometry, const QRectF &oldGeometry) override;

private:
    QPointer<DoomGame> m_game;
    bool m_dirty = false;
};
