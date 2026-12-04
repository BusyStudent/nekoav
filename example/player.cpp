#include <nekoav/player.hpp>
#include <nekoav/event.hpp>
#include <ilias/platform/qt.hpp>
#include <ilias/console.hpp>
#include <ilias/signal.hpp>
#include <ilias/task.hpp>
#include <QApplication>
#include <QMessageBox>
#include <QMainWindow>
#include <QFileDialog>
#include <QInputDialog>
#include <QKeyEvent>
#include <QDebug>
#include <QMimeData>
#include <QMimeDatabase>

#include "ui_player.h"

#if defined(_MSC_VER)
    #pragma comment(linker, "/SUBSYSTEM:CONSOLE")
#endif

class QPlayer final : public QMainWindow {
public:
    QPlayer() {
        ui.setupUi(this);
        ui.actionAutoPlay->setCheckable(true);
        ui.actionAutoPlay->setChecked(ui.videoListWidget->autoPlay());
        ui.actionLoopPlay->setCheckable(true);
        ui.actionLoopPlay->setChecked(ui.videoListWidget->loopPlay());
        ui.actionRepeatPlay->setCheckable(true);
        ui.actionRepeatPlay->setChecked(ui.videoListWidget->repeatPlay());
#if QT_VERSION >= QT_VERSION_CHECK(6, 7, 0)
        // Get the fullscreen icon
        QIcon fullscreenIcon = QIcon::fromTheme(QIcon::ThemeIcon::ViewFullscreen);
        // Get the exit fullscreen icon
        QIcon exitFullscreenIcon = QIcon::fromTheme(QIcon::ThemeIcon::ViewRestore);
#elif
        QStyle* style = QApplication::style();
        QIcon fullscreenIcon = style->standardIcon(QStyle::SP_TitleBarMaxButton);
        QIcon exitFullscreenIcon = style->standardIcon(QStyle::SP_TitleBarNormalButton)
#endif
        ui.minmaxButton->setIcon(fullscreenIcon);

        QIcon playIcon  = QIcon::fromTheme("media-playback-start");
        QIcon pauseIcon = QIcon::fromTheme("media-playback-pause");
        ui.playButton->setIcon(playIcon);
        
        connect(ui.minmaxButton, &QPushButton::clicked, [this, fullscreenIcon, exitFullscreenIcon] {
            if (windowState() == Qt::WindowFullScreen) {
                showNormal();
                ui.minmaxButton->setIcon(fullscreenIcon);
            } 
            else {
                showFullScreen();
                ui.minmaxButton->setIcon(exitFullscreenIcon);
            }
        });

        setAcceptDrops(true);

        // When the open clicked
        connect(ui.actionOpen, &QAction::triggered, [this] {
            auto file = QFileDialog::getOpenFileName(this, "Open media", "", "Media Files (*.mp4 *.mkv *.avi *.mp3 *.flac)");
            if (file.isEmpty()) {
                return;
            }
            ui.videoListWidget->addVideo(file, true);
        });

        connect(ui.actionOpenURL, &QAction::triggered, [this] {
            auto file = QInputDialog::getText(this, "Open media", "URL", QLineEdit::Normal, "");
            if (file.isEmpty()) {
                return;
            }
            ui.videoListWidget->addVideo(file, true);
        });

        // When the play button clicked
        connect(ui.playButton, &QPushButton::clicked, [this] {
            if (mPlayer.state() == nekoav::State::Running) {
                mPlayer.pause();
            }
            else {
                mPlayer.play();
            }
        });

        // When the slider moved
        connect(ui.progressSlider, &QSlider::sliderPressed, [this]() {
            mSliderPressing = true;
        });

        connect(ui.progressSlider, &QSlider::sliderReleased, [this]() {
            mSliderPressing = false;
            int value = ui.progressSlider->value();
            std::println("Slider to {}", value);
            mPlayer.seek(std::chrono::milliseconds{value});
        });
        
        connect(ui.videoListWidget, &VideoListView::currentVideoChanged, this, [this](const QString &video_path) {
            if (video_path.isEmpty()) {
                mPlayer.stop();
            }
            else {
                std::println("Video selected: {}", video_path.toStdString());
                play(video_path);
            }
        }, Qt::QueuedConnection);

        connect(ui.actionAutoPlay, &QAction::triggered, this, [this](bool checked) {
            ui.videoListWidget->setAutoPlay(checked);
        });

        connect(ui.actionLoopPlay, &QAction::triggered, this, [this](bool checked) {
            ui.videoListWidget->setLoopPlay(checked);
        });

        connect(ui.actionRepeatPlay, &QAction::triggered, this, [this](bool checked) {
            ui.videoListWidget->setRepeatPlay(checked);
        });

        ui.videoWidget->installEventFilter(this);
        ui.videoWidget->setMouseTracking(true);

        // Set the button
        ui.playButton->setText("Play");
        ui.playButton->setIcon(playIcon);

        // Config the player
        mPlayer.setRenderer(ui.videoWidget->renderer());
        mWorkers.spawn(onStateChanged(playIcon, pauseIcon));
        mWorkers.spawn(onClockUpdated());
        mWorkers.spawn(watchMessage());
    }

    ~QPlayer() {
        ilias::blockingWait(mWorkers.shutdown());
        ilias::blockingWait(mPlayer.shutdown());
    }
protected:
    auto keyPressEvent(QKeyEvent *event) -> void override {
        if (event->key() == Qt::Key_F11) {
            if (windowState() == Qt::WindowFullScreen) {
                setWindowState(Qt::WindowNoState);
            }
            else {
                setWindowState(Qt::WindowFullScreen);
            }
        }
    }

    auto dragEnterEvent(QDragEnterEvent *event) -> void override {
        if (event->mimeData()->hasUrls()) {
            QStringList filePaths;
            for (const QUrl &url : event->mimeData()->urls()) {
                if (url.isLocalFile()) {
                    filePaths << url.toLocalFile();
                }
            }
            for (const QString &path : filePaths) {
                QMimeDatabase db;
                QMimeType mime = db.mimeTypeForFile(path);
                if (mime.isValid() && mime.name().startsWith("video/")) {
                    event->acceptProposedAction();
                    return;
                }
            }
        }
        event->ignore();
    }

    auto dropEvent(QDropEvent *event) -> void override {
        if (event->mimeData()->hasUrls()) {
            QStringList filePaths;
            for (const QUrl &url : event->mimeData()->urls()) {
                if (url.isLocalFile()) {
                    filePaths << url.toLocalFile();
                }
            }
            for (const QString &path : filePaths) {
                QMimeDatabase db;
                QMimeType mime = db.mimeTypeForFile(path);
                if (mime.isValid() && mime.name().startsWith("video/")) {
                    ui.videoListWidget->addVideo(path);
                }
            }
        }    
        event->acceptProposedAction();
    }

    auto changeEvent(QEvent *event) -> void override {
        QMainWindow::changeEvent(event);

        // Handle the fullscreen here
        if (event->type() == QEvent::WindowStateChange) {
            if (isFullScreen()) {
                onEnterFullScreen();
            }
            else {
                onExitFullScreen();
            }
        }
    }

    auto eventFilter(QObject *obj, QEvent *event) -> bool override {
        if (isFullScreen() && event->type() == QEvent::MouseMove) {
            QMouseEvent *mouseEvent = static_cast<QMouseEvent*>(event);
            // 获取鼠标在 videoWidget 中的位置
            QPoint pos = mouseEvent->pos();
            // 定义触发区域的高度（例如 60 像素）
            int triggerZone = 60;

            // 检查鼠标是否靠近窗口底部
            if (pos.y() > ui.videoWidget->height() - triggerZone) {
                ui.controlBar->show();
            }
            else if (ui.controlBar->isVisible()) {
                ui.controlBar->hide();
            }
            
            // 也可以检查鼠标是否靠近左侧边界来显示播放列表
            if (pos.x() < triggerZone) {
                ui.videoListWidget->show(); // 简单显示，但可能需要平滑动画
            }
            else if (ui.videoListWidget->isVisible()) {
                ui.videoListWidget->hide(); // 简单隐藏，但可能需要平滑动画
            }
        }
        return QMainWindow::eventFilter(obj, event);
    }

    

    void onEnterFullScreen() {
        mSplitterState = ui.splitter->saveState();

        // hide the ui
        ui.videoListWidget->hide();
        ui.menubar->hide();
        ui.statusbar->hide();
        ui.verticalFrame->layout()->removeWidget(ui.controlBar);
        ui.controlBar->setParent(ui.videoWidget);
        ui.videoWidget->layout()->addWidget(ui.controlBar);
        ui.controlBar->hide();
    }

    void onExitFullScreen() {
        // restore the ui
        ui.videoListWidget->show();
        ui.menubar->show();
        ui.statusbar->show();
        ui.videoWidget->layout()->removeWidget(ui.controlBar);
        ui.controlBar->setParent(ui.verticalFrame);
        ui.verticalFrame->layout()->addWidget(ui.controlBar);
        ui.controlBar->show();
        ui.videoWidget->showNormal();
        ui.splitter->restoreState(mSplitterState);
    }

private:
    auto play(QString url) -> void {
        mPlayer.setUrl(url.toStdString());
        mPlayer.play();
    }    

    auto watchMessage() -> ilias::Task<void> {
        ILIAS_FOR_AWAIT(auto &msg, mPlayer.messages()) {
            if (msg.isMediaLoaded()) {
                auto media = msg.toMediaLoaded();
                auto startTime = std::chrono::duration_cast<std::chrono::milliseconds>(media.startTime);
                auto duration = std::chrono::duration_cast<std::chrono::milliseconds>(media.duration);
                ui.progressSlider->setRange(startTime.count(), duration.count());
            }
            if (msg.isError()) {
                auto error = msg.toError();
                ui.statusbar->showMessage(error.message.c_str());
            }
            if (msg.isEos()) {
                // Done
                mPlayer.stop();
            }
            if (msg.isBuffering()) {
                auto percent = msg.toBuffering().percent;
                ui.statusbar->showMessage(QString("Buffering %1").arg(percent));
            }
        }
    }

    auto onClockUpdated() -> ilias::Task<void> {
        using namespace std::literals;
        ILIAS_FOR_AWAIT(auto time, mPlayer.positionChanged()) {
            if (mSliderPressing) {
                continue; // Ignore
            }
            auto s = std::chrono::duration_cast<std::chrono::milliseconds>(time.value_or(0ms));
            ui.progressSlider->setValue(s.count());
        }
    }

    auto onStateChanged(QIcon playIcon, QIcon pauseIcon) -> ilias::Task<void> {
        ILIAS_FOR_AWAIT(auto state, mPlayer.stateChanged()) {
            switch (state) {
                // Playing
                case nekoav::State::Running: {
                    ui.playButton->setText("Pause");
                    ui.playButton->setIcon(pauseIcon);
                    break;
                }
                default: {
                    ui.playButton->setText("Play");
                    ui.playButton->setIcon(playIcon);
                    break;
                }
            }
        }
    }

    Ui::MainWindow          ui;
    ilias::TaskScope        mWorkers;
    nekoav::Player          mPlayer;
    bool                    mSliderPressing = false;
    QByteArray              mSplitterState;
};

auto main(int argc, char** argv) -> int {
    QApplication app(argc, argv);
    ilias::QIoContext ctxt {};
    ilias::TracingWebUi webui {"127.0.0.1:8066"};
    ctxt.install();
    webui.install();

    QPlayer player;
    player.show();
    qDebug() << "ilias version: " << ILIAS_VERSION_STRING;
    return app.exec();
}