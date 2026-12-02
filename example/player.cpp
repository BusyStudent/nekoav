#include <nekoav/elements/pipeline.hpp>
#include <nekoav/elements/playbin.hpp>
#include <nekoav/elements/video.hpp>
#include <nekoav/element.hpp>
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

using std::literals::operator""s;

class Player final : public QMainWindow {
public:
    Player() {
        ui.setupUi(this);
        ui.actionAutoPlay->setCheckable(true);
        ui.actionAutoPlay->setChecked(ui.videoListWidget->autoPlay());
        ui.actionLoopPlay->setCheckable(true);
        ui.actionLoopPlay->setChecked(ui.videoListWidget->loopPlay());
        ui.actionRepeatPlay->setCheckable(true);
        ui.actionRepeatPlay->setChecked(ui.videoListWidget->repeatPlay());
#if QT_VERSION >= QT_VERSION_CHECK(6, 7, 0)
        // 获取全屏图标
        QIcon fullscreenIcon = QIcon::fromTheme(QIcon::ThemeIcon::ViewFullscreen);
        // 获取退出全屏图标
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
            } else {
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
        connect(ui.playButton, &QPushButton::clicked, [this, playIcon, pauseIcon] {
            if (!mPipeline) {
                QMessageBox::critical(this, "Error", "No media loaded");
                return;
            }

            ui.videoListWidget->videoPlayResult("", true);
            if (mPipeline->state() == nekoav::State::Running) {
                auto ret = mPipeline->setState(nekoav::State::Paused).wait();
                ui.playButton->setIcon(playIcon);
            }
            else {
                auto ret = mPipeline->setState(nekoav::State::Running).wait();
                ui.playButton->setIcon(pauseIcon);
            }
        });

        // When the slider moved
        connect(ui.progressSlider, &QSlider::sliderPressed, [this]() {
            mSliderPressing = true;
        });

        connect(ui.progressSlider, &QSlider::sliderReleased, [this]() {
            mSliderPressing = false;
            if (!mPipeline) {
                return;
            }
            int value = ui.progressSlider->value();
            std::println("Slider to {}", value);
            mPipeline->sendEvent(nekoav::Event::Seek {
                .timestamp = std::chrono::milliseconds {value}
            }).wait();
        });

        connect(ui.videoListWidget, &VideoListView::currentVideoChanged, this, [this](const QString &video_path) {
            if (video_path.isEmpty()) {
                if (mHandle) {
                    mHandle.stop();
                    mHandle.wait();
                }
            } else {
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
    }

    ~Player() {
        if (mHandle) {
            mHandle.stop();
            mHandle.wait();
        }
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
        // 先交由基类处理
        QMainWindow::changeEvent(event);

        // 过滤出窗口状态改变事件
        if (event->type() == QEvent::WindowStateChange) {
            // 判断当前是否处于全屏状态
            if (isFullScreen()) {
                // === 进入全屏 ===
                // 在这里执行：保存布局、隐藏videoListWidget、调整控制栏父对象等操作
                onEnterFullScreen();
            } else {
                // === 退出全屏 ===
                // 在这里执行：恢复布局、显示videoListWidget、将控制栏放回原布局等操作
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
            } else if (ui.controlBar->isVisible()) {
                ui.controlBar->hide();
            }
            // 也可以检查鼠标是否靠近左侧边界来显示播放列表
            if (pos.x() < triggerZone) {
                ui.videoListWidget->show(); // 简单显示，但可能需要平滑动画
            } else if (ui.videoListWidget->isVisible()) {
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
        if (mHandle) {
            mHandle.stop();
            mHandle.wait();
        }
        mHandle = ilias::spawn(mediaTask(url));
    }

    auto mediaTask(QString url) -> ilias::Task<void> {
        auto pipeline = std::make_shared<nekoav::Pipeline>();
        auto playbin = std::make_shared<nekoav::PlayBin>("PlayBin");

        // Prepare it
        pipeline->addElement(playbin);
        playbin->setUrl(url.toStdString());
        playbin->setRenderer(ui.videoWidget->renderer());
        ui.videoListWidget->videoPlayResult(url, true);

        // Then, start it
        co_await ilias::finally(
            ilias::whenAll(main(pipeline), watchMessage(pipeline), pollClock(pipeline)),
            [&]() -> ilias::Task<void> { // Finally stop it
                auto _ = co_await pipeline->setState(nekoav::State::Null); 
                ui.playButton->setIcon(QIcon::fromTheme("media-playback-start"));
                ui.statusbar->showMessage("Stopped");
                ui.videoListWidget->videoPlayed(url);
            }
        );
    }

    auto main(nekoav::Pipeline::Ptr pipeline) -> ilias::Task<void> {
        if (co_await pipeline->setState(nekoav::State::Running)) {
            mPipeline = pipeline;
            mPipeline->dumpInfo();
            ui.playButton->setIcon(QIcon::fromTheme("media-playback-pause"));
        }
    }
    
    auto watchMessage(nekoav::Pipeline::Ptr pipeline) -> ilias::Task<void> {
        while (true) {
            auto msg = co_await pipeline->readMessage();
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
                if (mHandle) {
                    mHandle.stop();
                }
            }
            if (msg.isBuffering()) {
                auto percent = msg.toBuffering().percent;
                ui.statusbar->showMessage(QString("Buffering %1").arg(percent));
            }
        }
    }

    auto pollClock(nekoav::Pipeline::Ptr pipeline) -> ilias::Task<void> {
        while (true) {
            co_await ilias::sleep(std::chrono::milliseconds{500});
            if (auto time = pipeline->position(); time && !mSliderPressing) {
                auto s = std::chrono::duration_cast<std::chrono::milliseconds>(*time);
                ui.progressSlider->setValue(s.count());
            }
        }
    }

    Ui::MainWindow          ui;
    ilias::WaitHandle<void> mHandle;
    nekoav::Pipeline::Ptr   mPipeline;
    bool                    mSliderPressing = false;
    QByteArray              mSplitterState;
};

auto main(int argc, char** argv) -> int {
    QApplication app(argc, argv);
    ilias::QIoContext ctxt {};
    ilias::TracingWebUi webui {"127.0.0.1:8066"};
    ctxt.install();
    webui.install();

    Player player;
    player.show();
    qDebug() << "ilias version: " << ILIAS_VERSION_STRING;
    return app.exec();
}