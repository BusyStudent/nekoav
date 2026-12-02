#pragma once

#include <QFileInfo>
#include <QListView>
#include <QListWidget>
#include <QStandardItemModel>
#include <QEvent>
#include <QMouseEvent>
#include <QMenu>
#include <QStyledItemDelegate>
#include <QPainter>
#include <QApplication>
#include <QFile>

#include <print>

namespace VideoRoles {
enum Role {
    MediaState = Qt::UserRole + 1, // int: 0 正常 / 1 文件缺失 / 2 播放失败
    IsPlaying  = Qt::UserRole + 2, // bool
};
} // namespace VideoRoles
enum class MediaState { Normal = 0, Missing, Failed };

class VideoItemDelegate : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    void paint(QPainter *p, const QStyleOptionViewItem &opt,
            const QModelIndex &idx) const override
    {
        QStyleOptionViewItem o = opt;   // ← 从 opt 拷贝，rect / widget / palette 都有了
        initStyleOption(&o, idx);       // 只补全 index 相关数据，不会覆盖 rect

        const bool selected = o.state & QStyle::State_Selected;
        const bool hover    = o.state & QStyle::State_MouseOver;
        const int  st       = idx.data(VideoRoles::MediaState).toInt();
        const bool playing  = idx.data(VideoRoles::IsPlaying).toBool();
        const bool bad      = (st != int(MediaState::Normal));

        const QRect full = o.rect;      // ✅ 现在有实际矩形了
        const int markerW = 26;
        const QRect content = full.adjusted(0, 0, -markerW, 0);

        // 以下逻辑保持不变
        QColor bg;
        bool customBg = false;
        if (selected)   { bg = o.palette.color(QPalette::Highlight);    customBg = true; }
        else if (bad)   { bg = QColor(255, 232, 232);                   customBg = true; }
        else if (hover) { bg = o.palette.color(QPalette::AlternateBase); customBg = true; }
        if (customBg) p->fillRect(full, bg);

        o.state &= ~(QStyle::State_Selected | QStyle::State_MouseOver);
        o.rect = content;
        if (selected)
            o.palette.setColor(QPalette::Text,
                            o.palette.color(QPalette::HighlightedText));
        else if (bad)
            o.palette.setColor(QPalette::Text, QColor(200, 40, 40));
        QStyledItemDelegate::paint(p, o, idx);

        const QRect mr(full.right() - markerW, full.top(), markerW, full.height());
        QStyle *style = opt.widget ? opt.widget->style() : QApplication::style();
        if (playing) {
            style->standardIcon(QStyle::SP_MediaPlay).paint(p, mr, Qt::AlignCenter);
        } else if (bad) {
            p->save();
            p->setRenderHint(QPainter::Antialiasing);
            p->setPen(Qt::NoPen);
            p->setBrush(QColor(220, 50, 50));
            p->drawEllipse(mr.center(), 5, 5);
            p->restore();
        }
    }
};

class VideoListView : public QListWidget {
  Q_OBJECT

public:
    VideoListView(QWidget *parent = nullptr) : QListWidget(parent) {
        // Only allow double-clicking or right-click selection, dragging to rearrange order is allowed
        setSelectionMode(QAbstractItemView::SingleSelection);
        setDragEnabled(true);
        setAcceptDrops(true);
        setDropIndicatorShown(true);
        setDragDropMode(QAbstractItemView::InternalMove);
        setDefaultDropAction(Qt::MoveAction);
        setDragDropOverwriteMode(false);
        setItemDelegate(new VideoItemDelegate(this));
        setContextMenuPolicy(Qt::CustomContextMenu);
        connect(this, &QWidget::customContextMenuRequested,
                this, &VideoListView::showContextMenu);

        connect(this, &QListWidget::itemDoubleClicked, this,
                [this](QListWidgetItem *item) {
                    if (item) {
                        auto it = mVideoPathMap.find(item->text());
                        if (it != mVideoPathMap.end() && QFile::exists(it.value())) {
                            item->setData(VideoRoles::MediaState, int(MediaState::Normal));
                            item->setToolTip(it.value());
                            // play video
                            std::println("video {} play", item->text().toStdString());
                            setCurrentVideo(item->text());
                        } else {
                            std::println("video {} not found file path", item->text().toStdString());
                            // make item red
                            item->setData(VideoRoles::MediaState, int(MediaState::Missing));
                            item->setToolTip(tr("video file not found"));
                        }
                    }
        });
    }

    void setVideoList(const QStringList &videoPathList) {
        clear();
        mVideoPathMap.clear();
        mPlayingItem = nullptr;
        for (const QString &video : videoPathList) {
            addVideo(video);
        }
        if (!mVideoPathMap.empty() && mAutoPlay) {
            setCurrentVideoIndex(0);
        }
    }

    void addVideo(const QString &video, bool autoPlay = false) {
        QFileInfo info(video);
        auto fileName = info.fileName();
        if (fileName.isEmpty()) {
            std::println("video name {} is empty", video.toStdString());
            return;
        } else if (mVideoPathMap.find(fileName) != mVideoPathMap.end()) {
            std::println("video {} while override by {}", mVideoPathMap[fileName].toStdString(), video.toStdString());
        } else {
            auto item = new QListWidgetItem(fileName, this);
            item->setData(VideoRoles::IsPlaying, false);
            item->setData(VideoRoles::MediaState, int(MediaState::Normal));
            item->setToolTip(video);
        }
        mVideoPathMap[info.fileName()] = video;
        if (autoPlay) {
            setCurrentVideo(info.fileName());
            return;
        }
        if (mAutoPlay && !mPlayingItem) {
            setCurrentVideo(info.fileName());
        }
    }

    void clearVideoList() {
        clear();
        mPlayingItem = nullptr;
        mVideoPathMap.clear();
        if (!mIsInPlayRequest) {
            mIsInPlayRequest = true;
            Q_EMIT currentVideoChanged("");
        }
    }

    void setCurrentVideo(const QString &video) {
        // find video path by name
        auto it = mVideoPathMap.find(video);
        if (it != mVideoPathMap.end()) {
            // emit currentVideoChanged signal to notice video player
            if (!mIsInPlayRequest) {
                mIsInPlayRequest = true;
                Q_EMIT currentVideoChanged(it.value());
            }
        }
        // select current video in list view
        if (mPlayingItem) { 
            mPlayingItem->setData(VideoRoles::IsPlaying, false);
        }
        for (int i = 0; i < count(); i++) {
            mPlayingItem = item(i);
            if (mPlayingItem->text() == video) {
                mPlayingItem->setData(VideoRoles::IsPlaying, true);
                break;
            }
            mPlayingItem = nullptr;
        }
    }

    void setCurrentVideoIndex(int index) {
        // find video path by index
        if (index >= 0 && index < count()) {
            setCurrentVideo(item(index)->text());
        }
    }

    QString currentVideo() const {
        return mPlayingItem ? mPlayingItem->text() : "";
    }

    auto setAutoPlay(bool autoPlay) -> void     { mAutoPlay = autoPlay; }
    auto autoPlay() const -> bool               { return mAutoPlay; }
    auto setLoopPlay(bool loopPlay) -> void     { mLoopPlay = loopPlay; }
    auto loopPlay() const -> bool               { return mLoopPlay; }
    auto setRepeatPlay(bool repeatPlay) -> void { mRepeatPlay = repeatPlay; }
    auto repeatPlay() const -> bool             { return mRepeatPlay; }

Q_SIGNALS:
    void currentVideoChanged(const QString &video_path);

public Q_SLOTS:

    void videoPlayResult(const QString &video_path, bool success) {
        QFileInfo info(video_path);
        auto fileName = info.fileName();
        mIsInPlayRequest = false;
        if (mPlayingItem && (mPlayingItem->text() == fileName || fileName.isEmpty())) {
            if (success) {
                std::println("Video play success: {}", video_path.toStdString());
                mPlayingItem->setData(VideoRoles::IsPlaying, true);
                mPlayingItem->setData(VideoRoles::MediaState, int(MediaState::Normal));
            } else {
                std::println("Failed to play video: {}", video_path.toStdString());
                mPlayingItem->setData(VideoRoles::IsPlaying, false);
                mPlayingItem->setData(VideoRoles::MediaState, int(MediaState::Failed));
                mPlayingItem->setToolTip("Failed to play video");
                auto citem = mPlayingItem;
                mPlayingItem = nullptr;
                playNextIfAuto(citem);
            }
        }
        
    }

    void videoPlayed(const QString &video_path) {
        if (mPlayingItem && !mIsInPlayRequest) {
            std::println("videoPlayed: {}", video_path.toStdString());
            mPlayingItem->setData(VideoRoles::IsPlaying, false);
            playNextIfAuto(mPlayingItem);
        }
    }

 QItemSelectionModel::SelectionFlags selectionCommand(
        const QModelIndex &index, const QEvent *event) const override
    {
        if (event && index.isValid()) {
            if (event->type() == QEvent::MouseButtonPress) {
                const auto *me = static_cast<const QMouseEvent *>(event);
                if (me->button() == Qt::LeftButton)
                    return QItemSelectionModel::NoUpdate;
                if (me->button() == Qt::RightButton)
                    return QItemSelectionModel::ClearAndSelect;
            }
            if (event->type() == QEvent::MouseButtonDblClick)
                return QItemSelectionModel::ClearAndSelect;
        }
        return QListWidget::selectionCommand(index, event);
    }

    void mousePressEvent(QMouseEvent *e) override
    {
        if (e->button() == Qt::LeftButton)
            mPressItem = itemAt(e->pos()); // Qt6: e->position().toPoint()
        QListWidget::mousePressEvent(e);
    }

    void startDrag(Qt::DropActions supportedActions) override
    {
        if (!mPressItem)
            return;

        const bool wasSelected = mPressItem->isSelected();

        // 临时选中被拖项，否则 QListWidget::dropEvent 找不到要移动的项
        if (!wasSelected) {
            QSignalBlocker b1(this);
            QSignalBlocker b2(selectionModel());
            selectionModel()->select(model()->index(row(mPressItem), 0),
                                     QItemSelectionModel::ClearAndSelect);
            setCurrentItem(mPressItem);
        }

        QListWidget::startDrag(supportedActions);

        // 只撤销临时选中，不要 clear()，否则会误清掉用户右键选中的项
        if (!wasSelected && mPressItem) {
            QSignalBlocker b1(this);
            QSignalBlocker b2(selectionModel());
            mPressItem->setSelected(false);
            setCurrentItem(nullptr);
        }
        mPressItem = nullptr;
    }

private:
    void showContextMenu(const QPoint &pos)
    {
        QListWidgetItem *item = itemAt(pos);
        if (!item) return; // 右键已通过 selectionCommand 高亮该项，这里不再改选中

        QMenu menu(this);
        QAction *playAct   = menu.addAction(tr("播放"));
        QAction *removeAct = menu.addAction(tr("移除"));
        menu.addSeparator();
        QAction *upAct     = menu.addAction(tr("上移"));
        QAction *downAct   = menu.addAction(tr("下移"));

        upAct->setEnabled(row(item) > 0);
        downAct->setEnabled(row(item) < count() - 1);

        QAction *chosen = menu.exec(viewport()->mapToGlobal(pos));
        if (!chosen) return;

        if (chosen == playAct) {
            setCurrentVideo(item->text());
        } else if (chosen == removeAct) {
            setCurrentVideo("");
            delete takeItem(row(item));
        } else if (chosen == upAct) {
            moveItemBy(item, -1);
        } else if (chosen == downAct) {
            moveItemBy(item, +1);
        }
    }

    // 拖拽排序与菜单上移/下移共用的移动逻辑
    void moveItemBy(QListWidgetItem *item, int delta)
    {
        if (!item) return;
        const int from = row(item);
        const int to   = from + delta;
        if (to < 0 || to >= count()) return;

        const bool wasCurrent = (currentItem() == item);
        const bool wasSelected = item->isSelected();

        takeItem(from);           // 会丢失 selected 状态
        insertItem(to, item);

        if (wasSelected) item->setSelected(true);
        if (wasCurrent)  setCurrentItem(item);
    }

    void playNextIfAuto(QListWidgetItem *citem) {
        if (mAutoPlay && !mIsInPlayRequest) {
            auto cIndex = this->indexFromItem(citem);
            if (!cIndex.isValid()) {
                return;
            }
            if (mRepeatPlay) {
                setCurrentVideo(cIndex.data(Qt::DisplayRole).toString());
                return;
            }
            auto nextIndex = cIndex.sibling(cIndex.row() + 1, cIndex.column());
            if (!nextIndex.isValid() && !mLoopPlay) {
                return;
            }
            if (!nextIndex.isValid()) {
                nextIndex = cIndex.sibling(0, cIndex.column());
            }
            if (!nextIndex.isValid()) {
                setCurrentVideo(cIndex.data(Qt::DisplayRole).toString());
                return;
            }
            setCurrentVideo(nextIndex.data(Qt::DisplayRole).toString());
        }
    }

private:
    QMap<QString, QString>  mVideoPathMap;
    QListWidgetItem        *mPlayingItem = nullptr;
    QListWidgetItem        *mPressItem = nullptr;
    bool                    mAutoPlay = true;
    bool                    mLoopPlay = true;
    bool                    mRepeatPlay = false;
    bool                    mIsInPlayRequest = false;
};
