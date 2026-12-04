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
#include "ui_player.h"

#if defined(_MSC_VER)
    #pragma comment(linker, "/SUBSYSTEM:CONSOLE")
#endif

class QPlayer final : public QMainWindow {
public:
    QPlayer() {
        ui.setupUi(this);

        // When the open clicked
        connect(ui.actionOpen, &QAction::triggered, [this] {
            auto file = QFileDialog::getOpenFileName(this, "Open media", "", "Media Files (*.mp4 *.mkv *.avi *.mp3 *.flac)");
            if (file.isEmpty()) {
                return;
            }
            play(file);
        });

        connect(ui.actionOpenURL, &QAction::triggered, [this] {
            auto file = QInputDialog::getText(this, "Open media", "URL", QLineEdit::Normal, "");
            if (file.isEmpty()) {
                return;
            }
            play(file);
        });

        // When the play button clicked
        connect(ui.playButton, &QPushButton::clicked, [this] {
            if (mPlayer.state() == nekoav::State::Running) {
                mPlayer.pause();
                ui.playButton->setText("Play");
            }
            else {
                mPlayer.play();
                ui.playButton->setText("Pause");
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

        // Config the player
        mPlayer.setRenderer(ui.videoWidget->renderer());
        mWorkers.spawn(pollClock());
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
private:
    auto play(QString url) -> void {
        mPlayer.setUrl(url.toStdString());
        mPlayer.play();
    }    

    auto watchMessage() -> ilias::Task<void> {
        while (true) {
            auto msg = co_await mPlayer.readMessage();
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

    auto pollClock() -> ilias::Task<void> {
        using namespace std::literals;
        while (true) {
            co_await ilias::sleep(500ms);
            if (auto time = mPlayer.position(); time && !mSliderPressing) {
                auto s = std::chrono::duration_cast<std::chrono::milliseconds>(*time);
                ui.progressSlider->setValue(s.count());
            }
        }
    }

    Ui::MainWindow          ui;
    ilias::TaskScope        mWorkers;
    nekoav::Player          mPlayer;
    bool                    mSliderPressing = false;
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