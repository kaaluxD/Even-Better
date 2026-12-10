#pragma once


#include <aaudio/AAudio.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <vector>

namespace evenbetter {

class NotificationAudio {
public:
    struct Sample {
        float left{};
        float right{};
    };

    static NotificationAudio& instance() noexcept;

    void play() noexcept;

    void close() noexcept;

    void setVolume(float volume) noexcept;

private:
    struct Voice {
        std::size_t position{};
        std::size_t fade{};
        std::size_t fadeLength{};
        float volume{1.0f};
        bool active{};
    };

    static aaudio_data_callback_result_t writeCallback(AAudioStream* stream, void* userData,
                                                       void* audioData,
                                                       std::int32_t numFrames) noexcept;

    bool openLocked() noexcept;
    void synthesize() noexcept;

    AAudioStream* stream_{};
    int rate_{};
    int channels_{};
    std::atomic<float> volume_{0.8f};
    std::mutex voicesMutex_;
    static constexpr std::size_t kVoices = 3;
    Voice voices_[kVoices]{};
    std::vector<Sample> samples_;
};

}
