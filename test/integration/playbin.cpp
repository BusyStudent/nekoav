#include <nekoav/elements/playbin.hpp>
#include <nekoav/elements/video.hpp>
#include <nekoav/error.hpp>
#include <ilias/testing.hpp>
#include <gtest/gtest.h>
#include <filesystem>

using namespace nekoav;

namespace {

class FailingRenderer final : public VideoRenderer {
public:
    auto init() -> IoTask<void> override {
        if (++initCount == 1) {
            co_return Err(Error::Internal);
        }
        co_return {};
    }

    auto render(VideoFrame) -> IoTask<void> override { co_return {}; }

    auto shutdown() -> IoTask<void> override {
        ++shutdownCount;
        co_return {};
    }

    auto pixelFormats() const -> std::vector<PixelFormat> override {
        return {PixelFormat::RGB24};
    }

    int initCount = 0;
    int shutdownCount = 0;
};

} // namespace

ILIAS_TEST(PlayBin, CleansUpFailedPrepareAndAllowsRetry) {
    auto fixture = std::filesystem::absolute("test/fixtures/video_1frame.ppm");
    EXPECT_TRUE(std::filesystem::is_regular_file(fixture));
    if (!std::filesystem::is_regular_file(fixture)) {
        co_return;
    }

    // Cover rollback both to Null and to an already initialized Ready state.
    for (auto origin : {State::Null, State::Ready}) {
        auto playbin = std::make_shared<PlayBin>();
        auto renderer = std::make_shared<FailingRenderer>();
        playbin->setUrl(fixture.string());
        playbin->setRenderer(renderer);
        EXPECT_TRUE(co_await playbin->setState(origin));

        auto failed = co_await playbin->setState(State::Paused);
        EXPECT_FALSE(failed);
        if (!failed) {
            EXPECT_EQ(failed.error(), make_error_code(Error::Internal));
        }
        EXPECT_EQ(renderer->initCount, 1);
        EXPECT_EQ(renderer->shutdownCount, 0);
        EXPECT_EQ(playbin->state(), origin);
        EXPECT_TRUE(playbin->empty());

        // Retry on the same PlayBin, keeping its URL and renderer configuration.
        auto retried = co_await playbin->setState(State::Paused);
        EXPECT_TRUE(retried);
        EXPECT_EQ(renderer->initCount, 2);
        EXPECT_FALSE(playbin->empty());
        EXPECT_EQ(playbin->sinks().size(), 1u);

        EXPECT_TRUE(co_await playbin->setState(State::Null));
        EXPECT_TRUE(playbin->empty());
        EXPECT_EQ(renderer->shutdownCount, 1);
    }
    co_return;
}
