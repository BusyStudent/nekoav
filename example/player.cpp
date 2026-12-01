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
            if (!mPipeline) {
                QMessageBox::critical(this, "Error", "No media loaded");
                return;
            }
            if (mPipeline->state() == nekoav::State::Running) {
                mPipeline->setState(nekoav::State::Paused).wait();
                ui.playButton->setText("Play");
            }
            else {
                mPipeline->setState(nekoav::State::Running).wait();
                ui.playButton->setText("Pause");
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

        connect(ui.videoListWidget, &VideoListView::currentVideoChanged, [this](const QString &video_path) {
            if (video_path.isEmpty()) {
                if (mHandle) {
                    mHandle.stop();
                    mHandle.wait();
                }
            } else {
                std::println("Video selected: {}", video_path.toStdString());
                play(video_path);
            }
        });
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
                std::println("Drag enter {}", path.toStdString());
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
                std::println("Drag drop {}", path.toStdString());
                QMimeDatabase db;
                QMimeType mime = db.mimeTypeForFile(path);
                if (mime.isValid() && mime.name().startsWith("video/")) {
                    ui.videoListWidget->addVideo(path);
                }
            }
        }    
        event->acceptProposedAction();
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

        // Then, start it
        co_await ilias::finally(
            ilias::whenAll(main(pipeline), watchMessage(pipeline), pollClock(pipeline)),
            [&]() -> ilias::Task<void> { // Finally stop it
                auto _ = co_await pipeline->setState(nekoav::State::Null); 
                ui.playButton->setText("Play");
                ui.statusbar->showMessage("Stopped");
                ui.videoListWidget->videoPlayed(url);
            }
        );
    }

    auto main(nekoav::Pipeline::Ptr pipeline) -> ilias::Task<void> {
        if (co_await pipeline->setState(nekoav::State::Running)) {
            mPipeline = pipeline;
            mPipeline->dumpInfo();
            ui.playButton->setText("Pause");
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