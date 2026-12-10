#pragma once

// Chat Notify sound playback.
//
// Mechanism is taken from the GrandTeleport preloader mod (Audio.cpp), which is
// a known-working example of producing sound from inside a LeviLamina/Levi
// preloaded module: open an AAudio output stream and feed it PCM from the
// realtime data callback. Minecraft does not have to be involved at all, so
// there is no dependency on any Bedrock sound-event ABI.
//
// AAudio takes raw PCM, not a container format, so it cannot decode an .mp3 by
// itself. The notification tone here is synthesised to PCM instead. If a real
// Discord .mp3 is wanted, decode it to mono/stereo float PCM at build time and
// replace kNotificationSamples.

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

    // Non-blocking. Safe to call from the game thread. Does nothing when the
    // module is muted or when AAudio is unavailable.
    void play() noexcept;

    // Closes the stream. Called on module unload.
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

}  // namespace evenbetter
