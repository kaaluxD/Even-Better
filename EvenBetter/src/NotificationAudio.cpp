#include "NotificationAudio.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace evenbetter {
namespace {

constexpr float kTau = std::numbers::pi_v<float> * 2.0f;
constexpr float kDurationSeconds = 0.40f;
constexpr float kSecondNoteOnset = 0.085f;

// Discord-style two-note notification chime: a soft bell, then a brighter bell
// a minor third above it. Synthesised because AAudio consumes PCM, not mp3.
struct Bell {
    float onset;
    float frequency;
    float decay;
    float gain;
};

constexpr std::array<Bell, 2> kBells{{
    {0.000f, 830.61f, 0.190f, 0.85f},   // G#5
    {kSecondNoteOnset, 1046.50f, 0.240f, 1.00f},  // C6
}};

float bellAt(const Bell& bell, float t) noexcept {
    const float age = t - bell.onset;
    if (age < 0.0f) return 0.0f;
    // 4 ms attack removes the click a pure exponential would start with.
    const float attack = std::min(1.0f, age / 0.004f);
    const float envelope = attack * std::exp(-age / bell.decay);
    const float phase = kTau * bell.frequency * age;
    // Inharmonic-ish partials give it a struck-bell rather than a beep quality.
    const float partials = std::sin(phase) + 0.42f * std::sin(phase * 2.003f)
            + 0.16f * std::sin(phase * 3.01f + 0.35f)
            + 0.07f * std::sin(phase * 4.71f);
    return envelope * partials * bell.gain;
}

}  // namespace

NotificationAudio& NotificationAudio::instance() noexcept {
    static NotificationAudio audio;
    return audio;
}

void NotificationAudio::setVolume(float volume) noexcept {
    volume_.store(std::clamp(volume, 0.0f, 1.0f), std::memory_order_relaxed);
}

bool NotificationAudio::openLocked() noexcept {
    if (stream_ && AAudioStream_getState(stream_) != AAUDIO_STREAM_STATE_DISCONNECTED) return true;
    if (stream_) {
        AAudioStream_requestStop(stream_);
        AAudioStream_close(stream_);
        stream_ = nullptr;
    }

    AAudioStreamBuilder* builder{};
    if (AAudio_createStreamBuilder(&builder) != AAUDIO_OK) return false;
    AAudioStreamBuilder_setDirection(builder, AAUDIO_DIRECTION_OUTPUT);
    AAudioStreamBuilder_setFormat(builder, AAUDIO_FORMAT_PCM_FLOAT);
    AAudioStreamBuilder_setChannelCount(builder, 2);
    AAudioStreamBuilder_setSharingMode(builder, AAUDIO_SHARING_MODE_SHARED);
    AAudioStreamBuilder_setPerformanceMode(builder, AAUDIO_PERFORMANCE_MODE_LOW_LATENCY);
    // USAGE_GAME so the chime mixes with gameplay instead of ducking it.
    AAudioStreamBuilder_setUsage(builder, AAUDIO_USAGE_GAME);
    AAudioStreamBuilder_setDataCallback(builder, &NotificationAudio::writeCallback, this);

    auto status = AAudioStreamBuilder_openStream(builder, &stream_);
    if (status != AAUDIO_OK) {
        stream_ = nullptr;
        AAudioStreamBuilder_setChannelCount(builder, 1);
        status = AAudioStreamBuilder_openStream(builder, &stream_);
    }
    AAudioStreamBuilder_delete(builder);
    if (status != AAUDIO_OK || !stream_) return false;

    const int channels = AAudioStream_getChannelCount(stream_);
    if (AAudioStream_getFormat(stream_) != AAUDIO_FORMAT_PCM_FLOAT || (channels != 1 && channels != 2)) {
        AAudioStream_close(stream_);
        stream_ = nullptr;
        return false;
    }
    const int rate = AAudioStream_getSampleRate(stream_);
    if (rate <= 0) {
        AAudioStream_close(stream_);
        stream_ = nullptr;
        return false;
    }
    channels_ = channels;
    if (rate_ != rate) {
        rate_ = rate;
        samples_.clear();  // resample-dependent buffer; rebuilt below
    }
    if (AAudioStream_requestStart(stream_) != AAUDIO_OK) {
        AAudioStream_close(stream_);
        stream_ = nullptr;
        return false;
    }
    return true;
}

void NotificationAudio::synthesize() noexcept {
    if (rate_ <= 0 || !samples_.empty()) return;
    const std::size_t count = static_cast<std::size_t>(static_cast<double>(rate_) * kDurationSeconds);
    samples_.assign(count, Sample{});
    float peak = 0.0f;
    for (std::size_t i = 0; i < count; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(rate_);
        float value{};
        for (const auto& bell : kBells) value += bellAt(bell, t);
        // Short fade-out so the tail cannot click when the voice retires.
        const float tail = static_cast<float>(count - i) / static_cast<float>(rate_) ;
        value *= std::min(1.0f, tail / 0.010f);
        samples_[i] = Sample{value, value};
        peak = std::max(peak, std::abs(value));
    }
    if (peak > 1.0f) {
        const float scale = 1.0f / peak;
        for (auto& sample : samples_) {
            sample.left *= scale;
            sample.right *= scale;
        }
    }
}

void NotificationAudio::play() noexcept {
    if (volume_.load(std::memory_order_relaxed) <= 0.0f) return;
    std::scoped_lock lock(voicesMutex_);
    if (!openLocked()) return;
    synthesize();
    if (samples_.empty()) return;

    Voice* voice = std::find_if(std::begin(voices_), std::end(voices_),
                                [](const Voice& candidate) { return !candidate.active; });
    if (!voice) {
        // Steal the voice closest to finishing rather than dropping the ping.
        voice = std::max_element(std::begin(voices_), std::end(voices_),
                                 [](const Voice& a, const Voice& b) { return a.position < b.position; });
    }
    voice->position = 0;
    voice->fade = 0;
    voice->fadeLength = 0;
    voice->volume = volume_.load(std::memory_order_relaxed);
    voice->active = true;
}

void NotificationAudio::close() noexcept {
    std::scoped_lock lock(voicesMutex_);
    if (stream_) {
        AAudioStream_requestStop(stream_);
        AAudioStream_close(stream_);
        stream_ = nullptr;
    }
    for (auto& voice : voices_) voice = Voice{};
    rate_ = 0;
    channels_ = 0;
    samples_.clear();
}

aaudio_data_callback_result_t NotificationAudio::writeCallback(AAudioStream*, void* userData,
                                                              void* audioData,
                                                              std::int32_t numFrames) noexcept {
    auto& self = *static_cast<NotificationAudio*>(userData);
    auto* output = static_cast<float*>(audioData);
    if (numFrames <= 0 || !output) return AAUDIO_CALLBACK_RESULT_CONTINUE;
    const int channels = self.channels_ == 2 ? 2 : 1;
    std::fill_n(output, static_cast<std::size_t>(numFrames) * static_cast<std::size_t>(channels), 0.0f);

    // Never block the realtime audio thread; a dropped frame is inaudible, a
    // deadlock with the game thread is not.
    std::unique_lock lock(self.voicesMutex_, std::try_to_lock);
    if (!lock.owns_lock()) return AAUDIO_CALLBACK_RESULT_CONTINUE;
    if (self.samples_.empty()) return AAUDIO_CALLBACK_RESULT_CONTINUE;

    const std::size_t total = self.samples_.size();
    for (auto& voice : self.voices_) {
        if (!voice.active) continue;
        for (std::int32_t frame = 0; frame < numFrames; ++frame) {
            if (voice.position >= total) {
                voice = Voice{};
                break;
            }
            const auto& sample = self.samples_[voice.position];
            const float gain = voice.volume;
            const std::size_t offset = static_cast<std::size_t>(frame) * static_cast<std::size_t>(channels);
            if (channels == 2) {
                output[offset] = std::clamp(output[offset] + sample.left * gain, -1.0f, 1.0f);
                output[offset + 1] = std::clamp(output[offset + 1] + sample.right * gain, -1.0f, 1.0f);
            } else {
                const float mono = (sample.left + sample.right) * 0.5f * gain;
                output[offset] = std::clamp(output[offset] + mono, -1.0f, 1.0f);
            }
            ++voice.position;
        }
    }
    return AAUDIO_CALLBACK_RESULT_CONTINUE;
}

}  // namespace evenbetter
