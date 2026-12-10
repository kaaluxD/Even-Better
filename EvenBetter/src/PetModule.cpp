#include "PetModule.hpp"

#include "PetPng.hpp"
#include "PetSprites.hpp"
#include "PetDefaultPngs.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <span>
#include <string>
#include <atomic>

namespace evenbetter::pet {
namespace {

/* Behaviour constants mirror the launcher chick pet: 200 ms frames,
   blink every ~2.5 s, state changes every 4-10 s, walk is the most
   common state, sleep the rarest, and running is a short burst. */
constexpr long long kFrameNs = 200000000LL;
constexpr long long kStateChangeMinNs = 4000000000LL;
constexpr long long kStateChangeSpanNs = 6000000000LL;
constexpr long long kBlinkNs = 2500000000LL;
constexpr long long kRunNs = 1500000000LL;

enum class PetState { Idle, Walking, Sleeping, Running };

struct Pet {
    bool initialized{};
    PetState state{PetState::Idle};
    float x{};
    float y{};
    float dirX{};
    float dirY{};
    bool facingRight{true};
    int frame{};
    long long lastFrameNs{};
    long long nextStateChangeNs{};
    long long runUntilNs{};
    long long blinkStartedNs{};
    long long nextBlinkNs{};
    long long lastMoveNs{};
    std::uint32_t rng{0x9e3779b9u};
};

Pet& petState() {
    static Pet pet;
    return pet;
}

/* Resolved 16x16 ARGB frames (0 = transparent), in CustomizePet file
   order. Built from the compiled-in cat sprites, then overridden by any
   PNGs found in the CustomizePet folder so people can use their own pet. */
constexpr std::size_t kFrameCount = 12;
constexpr const char* kFrameNames[kFrameCount] = {
    "idle_1", "idle_2", "walk_1", "walk_2", "walk_front_1", "walk_front_2",
    "walk_back_1", "walk_back_2", "sleep_1", "sleep_2", "run_1", "run_2"};
constexpr const char* kCustomFolder =
    "/storage/emulated/0/Android/media/org.levimc.launcher/CustomizePet";

/* Render resolution: custom PNGs are area-averaged (premultiplied alpha)
   down to this grid instead of the old single center sample per 16x16
   cell, which threw away detail and anti-aliased edges and made the pet
   look sloppy. 48x48 keeps edges smooth while staying cheap to draw as
   run-merged rectangles. Built-in frames are upscaled nearest-neighbour
   onto the same grid so both paths share one renderer. */
constexpr std::size_t PetRenderSize = 48;
using ResolvedFrame = std::array<std::uint32_t, PetRenderSize * PetRenderSize>;
std::array<ResolvedFrame, kFrameCount> g_sprites{};
bool g_spritesReady{};
std::mutex g_spritesMutex;

/* Full-resolution RGBA frames (160x160) registered with the launcher as
   overlay images. This is how the launcher's own chick renders: the GPU
   draws the actual texture, so a 160x160 pet stays crisp instead of being
   squeezed through the rectangle grid (which is kept only as a fallback
   when image registration fails). */
constexpr std::size_t kImageSize = 160; /* fixed native size, like the launcher's own pet */
std::array<std::vector<std::uint8_t>, kFrameCount> g_frameRgba;
std::array<bool, kFrameCount> g_imageOk{};
std::array<bool, kFrameCount> g_imageFlipOk{};

std::string petImageId(std::size_t frame, bool flip) {
    return std::string("evenbetter.pet.v7.frame") + std::to_string(frame)
        + (flip ? ".flip" : ".main");
}

/* Bilinear-resize a decoded PNG into the frame canvas, in
   PREMULTIPLIED alpha. Straight-alpha blending is what painted the
   white "particle stroke" around the cat: fully transparent pixels
   still carry RGB (usually white from the source photo), and mixing
   those colours into visible edge pixels creates a halo that does
   not exist in the PNG. Premultiplying makes transparent pixels
   contribute nothing but transparency. */
void storeFrameImage(const petpng::Image& image, std::size_t frameIndex) {
    const std::size_t size = kImageSize;
    auto& dst = g_frameRgba[frameIndex];
    dst.assign(size * size * 4, 0);
    if (!image.valid()) return;
    if (image.width == size && image.height == size) {
        /* Native-size source: register the pixels bit-exactly, the way
           the launcher feeds its own pet texture. No resampling, no
           blur, nothing between the PNG and the GPU. */
        std::memcpy(dst.data(), image.rgba.data(),
                    std::min(dst.size(), image.rgba.size()));
    } else {
    auto premul = [&](std::size_t px, int c) -> float {
        const std::uint8_t* p = image.rgba.data() + px * 4;
        return static_cast<float>(p[c]) * static_cast<float>(p[3]) / 255.0f;
    };
    for (std::size_t y = 0; y < size; ++y) {
        const float sy = (static_cast<float>(y) + 0.5f) * image.height / size - 0.5f;
        const std::size_t y0 = static_cast<std::size_t>(std::max(0.0f, std::floor(sy)));
        const std::size_t y1 = std::min<std::size_t>(y0 + 1, image.height - 1);
        const float fy = std::clamp(sy - static_cast<float>(y0), 0.0f, 1.0f);
        for (std::size_t x = 0; x < size; ++x) {
            const float sx = (static_cast<float>(x) + 0.5f) * image.width / size - 0.5f;
            const std::size_t x0 = static_cast<std::size_t>(std::max(0.0f, std::floor(sx)));
            const std::size_t x1 = std::min<std::size_t>(x0 + 1, image.width - 1);
            const float fx = std::clamp(sx - static_cast<float>(x0), 0.0f, 1.0f);
            std::uint8_t* out = dst.data() + (y * size + x) * 4;
            float ch[4]{};
            for (int c = 0; c < 4; ++c) {
                const std::size_t i00 = y0 * image.width + x0, i10 = y0 * image.width + x1;
                const std::size_t i01 = y1 * image.width + x0, i11 = y1 * image.width + x1;
                const float top = premul(i00, c) * (1 - fx) + premul(i10, c) * fx;
                const float bot = premul(i01, c) * (1 - fx) + premul(i11, c) * fx;
                ch[c] = top * (1 - fy) + bot * fy;
            }
            const float alpha = ch[3];
            out[3] = static_cast<std::uint8_t>(std::clamp(alpha, 0.0f, 255.0f));
            if (alpha > 0.5f) {
                for (int c = 0; c < 3; ++c)
                    out[c] = static_cast<std::uint8_t>(
                        std::clamp(ch[c] * 255.0f / alpha, 0.0f, 255.0f));
            }
        }
    }
    }
    /* Transparent texels must carry black RGB, like properly
       authored game textures (the launcher's own pet included).
       Anything stored in RGB under alpha=0 leaks into the rendered
       frame through the launcher's filtering/blending as a visible
       rectangle or edge specks, even though the PNG looks clean. */
    for (std::size_t i = 0; i + 4 <= dst.size(); i += 4) {
        if (dst[i + 3] == 0) {
            dst[i] = 0;
            dst[i + 1] = 0;
            dst[i + 2] = 0;
        }
    }
}

void registerFrameImages() {
    const std::size_t size = kImageSize;
    for (std::size_t f = 0; f < kFrameCount; ++f) {
        if (g_frameRgba[f].empty()) continue;
        g_imageOk[f] = pl::modmenu::registerImage(
            petImageId(f, false),
            std::span<const unsigned char>(g_frameRgba[f].data(), g_frameRgba[f].size()),
            static_cast<int>(size), static_cast<int>(size));
        std::vector<std::uint8_t> flipped(g_frameRgba[f].size());
        for (std::size_t y = 0; y < size; ++y)
            for (std::size_t x = 0; x < size; ++x) {
                const std::uint8_t* srcPx = g_frameRgba[f].data() + (y * size + (size - 1 - x)) * 4;
                std::uint8_t* dstPx = flipped.data() + (y * size + x) * 4;
                dstPx[0] = srcPx[0]; dstPx[1] = srcPx[1]; dstPx[2] = srcPx[2]; dstPx[3] = srcPx[3];
            }
        g_imageFlipOk[f] = pl::modmenu::registerImage(
            petImageId(f, true),
            std::span<const unsigned char>(flipped.data(), flipped.size()),
            static_cast<int>(size), static_cast<int>(size));
    }
}

const PetFrame& builtinFrame(std::size_t index) noexcept {
    static constexpr std::array<const PetFrame*, kFrameCount> kFrames{{
        &PetIdle1, &PetIdle2, &PetWalkSide1, &PetWalkSide2,
        &PetWalkFront1, &PetWalkFront2, &PetWalkBack1, &PetWalkBack2,
        &PetSleep1, &PetSleep2, &PetRun1, &PetRun2}};
    return *kFrames[index];
}

void resolveBuiltinSprites() noexcept {
    for (std::size_t f = 0; f < kFrameCount; ++f) {
        const PetFrame& frame = builtinFrame(f);
        for (std::size_t y = 0; y < PetRenderSize; ++y)
            for (std::size_t x = 0; x < PetRenderSize; ++x) {
                const std::size_t sx = x * PetFrameSize / PetRenderSize;
                const std::size_t sy = y * PetFrameSize / PetRenderSize;
                g_sprites[f][y * PetRenderSize + x] =
                    frame.rows[sy][sx] == '.' ? 0u : petPaletteColor(frame.rows[sy][sx]);
            }
    }
}

std::atomic<int> g_petOpacity{100};
std::atomic<int> g_petSizePercent{100};
std::atomic<int> g_petSpeedPercent{100};
std::atomic<bool> g_petSmoothFrames{true};

std::uint32_t withOpacity(std::uint32_t color, int opacityPercent) noexcept {
    const std::uint32_t alpha = (color >> 24) & 0xffu;
    if (alpha == 0) return 0;
    const std::uint32_t scaled = alpha * static_cast<std::uint32_t>(opacityPercent) / 100u;
    if (scaled == 0) return 0;
    return (scaled << 24) | (color & 0x00ffffffu);
}

/* Writes the built-in frame PNG (only when missing), so the
   CustomizePet folder always shows people the current pet textures. */
void writeDefaultPng(const std::filesystem::path& path, std::size_t frameIndex) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (out) out.write(reinterpret_cast<const char*>(defaults::kPngData[frameIndex]),
                       static_cast<std::streamsize>(defaults::kPngSize[frameIndex]));
}

void applyCustomPng(const std::filesystem::path& path, std::size_t frameIndex) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return;
    std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(in)),
                                    std::istreambuf_iterator<char>());
    if (bytes.empty()) return;
    const auto image = petpng::decode(bytes.data(), bytes.size());
    if (!image.valid()) return;
    storeFrameImage(image, frameIndex);
    /* Area-average with premultiplied alpha: every source pixel in the
       target cell contributes, so fine detail and soft edges survive the
       downscale instead of being center-sampled away. */
    for (std::size_t y = 0; y < PetRenderSize; ++y) {
        const std::size_t sy0 = y * image.height / PetRenderSize;
        const std::size_t sy1 = std::max(sy0 + 1, (y + 1) * image.height / PetRenderSize);
        for (std::size_t x = 0; x < PetRenderSize; ++x) {
            const std::size_t sx0 = x * image.width / PetRenderSize;
            const std::size_t sx1 = std::max(sx0 + 1, (x + 1) * image.width / PetRenderSize);
            std::uint64_t r{}, g{}, b{}, a{};
            for (std::size_t sy = sy0; sy < sy1 && sy < image.height; ++sy) {
                for (std::size_t sx = sx0; sx < sx1 && sx < image.width; ++sx) {
                    const std::uint8_t* px = image.rgba.data() + (sy * image.width + sx) * 4;
                    const std::uint64_t alpha = px[3];
                    r += static_cast<std::uint64_t>(px[0]) * alpha;
                    g += static_cast<std::uint64_t>(px[1]) * alpha;
                    b += static_cast<std::uint64_t>(px[2]) * alpha;
                    a += alpha;
                }
            }
            std::uint32_t color = 0;
            if (a >= 8 * static_cast<std::uint64_t>((sy1 - sy0) * (sx1 - sx0))) {
                const std::uint64_t count = static_cast<std::uint64_t>((sy1 - sy0) * (sx1 - sx0));
                const std::uint32_t alpha = static_cast<std::uint32_t>(a / count);
                color = (alpha << 24)
                    | (static_cast<std::uint32_t>(r / a) << 16)
                    | (static_cast<std::uint32_t>(g / a) << 8)
                    | static_cast<std::uint32_t>(b / a);
            }
            g_sprites[frameIndex][y * PetRenderSize + x] = color;
        }
    }
}

/* One-time (per enable) folder setup: create CustomizePet, drop the
   current cat PNGs there if absent, then load whatever PNGs are present
   so replaced textures take over. Runs once until resetPet re-arms it. */
void ensureSprites() {
    std::lock_guard lock(g_spritesMutex);
    if (g_spritesReady) return;
    g_spritesReady = true;
    try {
        resolveBuiltinSprites();
        for (std::size_t f = 0; f < kFrameCount; ++f) {
            const auto embedded = petpng::decode(defaults::kPngData[f],
                                                 defaults::kPngSize[f]);
            if (embedded.valid()) storeFrameImage(embedded, f);
        }
        const std::filesystem::path folder(kCustomFolder);
        std::error_code error;
        std::filesystem::create_directories(folder, error);
        /* Older builds dropped the then-current default PNGs into this
           folder once and then re-read them forever, so cleaned
           built-in frames never reached devices that had run an old
           build. Refresh the defaults exactly once per defaults
           version (marker file); after that the folder is the user's. */
        const auto marker = folder / ".evenbetter-defaults-v7";
        const bool refreshDefaults = !std::filesystem::exists(marker);
        for (std::size_t f = 0; f < kFrameCount; ++f) {
            const auto path = folder / (std::string(kFrameNames[f]) + ".png");
            if (refreshDefaults || !std::filesystem::exists(path)) writeDefaultPng(path, f);
            applyCustomPng(path, f);
        }
        if (refreshDefaults) {
            std::ofstream mark(marker, std::ios::binary | std::ios::trunc);
            if (mark) mark << "7\n";
        }
        registerFrameImages();
        for (std::size_t f = 0; f < kFrameCount; ++f) {
            if (g_frameRgba[f].empty()) continue;
            petpng::Image img;
            img.width = kImageSize; img.height = kImageSize;
            img.rgba = g_frameRgba[f];
            /* Reuse the area-average path by way of a temp encode-free
               pass: sample the stored RGBA into the fallback grid. */
            for (std::size_t y = 0; y < PetRenderSize; ++y)
                for (std::size_t x = 0; x < PetRenderSize; ++x) {
                    const std::size_t sx = (x * 2 + 1) * img.width / (PetRenderSize * 2);
                    const std::size_t sy = (y * 2 + 1) * img.height / (PetRenderSize * 2);
                    const std::uint8_t* px = img.rgba.data() + (sy * img.width + sx) * 4;
                    g_sprites[f][y * PetRenderSize + x] = px[3] < 128 ? 0u
                        : (0xff000000u | (std::uint32_t{px[0]} << 16)
                           | (std::uint32_t{px[1]} << 8) | std::uint32_t{px[2]});
                }
        }
    } catch (...) {
        try { resolveBuiltinSprites(); } catch (...) {}
    }
}

std::uint32_t nextRandom(Pet& pet) noexcept {
    pet.rng ^= pet.rng << 13;
    pet.rng ^= pet.rng >> 17;
    pet.rng ^= pet.rng << 5;
    return pet.rng;
}

int randomBelow(Pet& pet, int bound) noexcept {
    if (bound <= 0) return 0;
    return static_cast<int>(nextRandom(pet) % static_cast<std::uint32_t>(bound));
}

float petSizeFor(float surfaceHeight) noexcept {
    return std::clamp(surfaceHeight * 0.14f, 56.0f, 144.0f);
}

void changeToRandomState(Pet& pet, float speedScale, long long nowNs) noexcept {
    const int roll = randomBelow(pet, 100);
    pet.frame = 0;
    if (roll < 30) {
        pet.state = PetState::Idle;
        pet.dirX = 0.0f;
        pet.dirY = 0.0f;
    } else if (roll < 75) {
        pet.state = PetState::Walking;
        const float speed = 2.0f * speedScale;
        pet.dirX = static_cast<float>(randomBelow(pet, 3) - 1) * speed;
        pet.dirY = static_cast<float>(randomBelow(pet, 3) - 1) * speed;
        if (pet.dirX == 0.0f && pet.dirY == 0.0f)
            pet.dirX = randomBelow(pet, 2) == 0 ? speed : -speed;
        if (pet.dirX != 0.0f) pet.facingRight = pet.dirX > 0.0f;
    } else if (roll < 90) {
        pet.state = PetState::Sleeping;
        pet.dirX = 0.0f;
        pet.dirY = 0.0f;
    } else {
        pet.state = PetState::Running;
        const float speed = 6.0f * speedScale;
        pet.dirX = randomBelow(pet, 2) == 0 ? speed : -speed;
        pet.dirY = static_cast<float>(randomBelow(pet, 3) - 1) * 2.0f * speedScale;
        pet.facingRight = pet.dirX > 0.0f;
        pet.runUntilNs = nowNs + kRunNs + static_cast<long long>(randomBelow(pet, 1500)) * 1000000LL;
    }
    pet.nextStateChangeNs = nowNs + kStateChangeMinNs
        + static_cast<long long>(randomBelow(pet, 6000)) * (kStateChangeSpanNs / 6000);
}

void movePet(Pet& pet, float surfaceWidth, float surfaceHeight, float size) noexcept {
    pet.x += pet.dirX;
    pet.y += pet.dirY;
    if (pet.x < 0.0f) {
        pet.x = 0.0f;
        pet.dirX = std::fabs(pet.dirX);
        if (pet.dirX != 0.0f) pet.facingRight = true;
    } else if (pet.x > surfaceWidth - size) {
        pet.x = surfaceWidth - size;
        pet.dirX = -std::fabs(pet.dirX);
        if (pet.dirX != 0.0f) pet.facingRight = false;
    }
    const float topMargin = surfaceHeight * 0.05f;
    const float bottomMargin = surfaceHeight * 0.08f;
    if (pet.y < topMargin) {
        pet.y = topMargin;
        pet.dirY = std::fabs(pet.dirY);
    } else if (pet.y > surfaceHeight - size - bottomMargin) {
        pet.y = surfaceHeight - size - bottomMargin;
        pet.dirY = -std::fabs(pet.dirY);
    }
}

std::size_t currentFrameIndex(const Pet& pet) noexcept {
    const bool second = pet.frame % 2 != 0;
    switch (pet.state) {
        case PetState::Walking:
            if (pet.dirY < 0.0f) return second ? 7 : 6;
            if (pet.dirY > 0.0f) return second ? 5 : 4;
            return second ? 3 : 2;
        case PetState::Sleeping:
            return second ? 9 : 8;
        case PetState::Running:
            return second ? 11 : 10;
        case PetState::Idle:
        default:
            return second ? 1 : 0;
    }
}

bool flipFrame(const Pet& pet) noexcept {
    if (pet.state == PetState::Running) return true;
    return pet.state == PetState::Walking && pet.dirY == 0.0f;
}

void appendFrameCommands(const Pet& pet, float size, std::size_t frameIndex,
                         int alphaPercent,
                         std::vector<pl::modmenu::DrawCommand>& commands) {
    ensureSprites();
    const bool flip = flipFrame(pet) && !pet.facingRight;
    /* Preferred path: one GPU-drawn texture, exactly like the launcher's
       own pet — crisp at any size. */
    if ((flip && g_imageFlipOk[frameIndex]) || (!flip && g_imageOk[frameIndex])) {
        const int opacity = g_petOpacity.load(std::memory_order_relaxed) * alphaPercent / 100;
        pl::modmenu::DrawCommand command;
        command.type = pl::modmenu::DrawCommandType::Image;
        command.x = pet.x;
        command.y = pet.y;
        command.w = size;
        command.h = size;
        command.color = (static_cast<std::uint32_t>(std::clamp(opacity, 0, 100)) * 255u / 100u << 24)
            | 0x00ffffffu;
        command.imageId = petImageId(frameIndex, flip);
        commands.push_back(std::move(command));
        return;
    }
    const ResolvedFrame& frame = g_sprites[frameIndex];
    const float cell = size / static_cast<float>(PetRenderSize);
    const int opacity = g_petOpacity.load(std::memory_order_relaxed) * alphaPercent / 100;
    for (std::size_t row = 0; row < PetRenderSize; ++row) {
        std::size_t col = 0;
        while (col < PetRenderSize) {
            const std::uint32_t color = withOpacity(frame[row * PetRenderSize + col], opacity);
            if (color == 0) {
                ++col;
                continue;
            }
            std::size_t end = col + 1;
            while (end < PetRenderSize
                   && withOpacity(frame[row * PetRenderSize + end], opacity) == color) ++end;
            const float runStart = flip ? static_cast<float>(PetRenderSize - end)
                                        : static_cast<float>(col);
            pl::modmenu::DrawCommand command;
            command.type = pl::modmenu::DrawCommandType::RectFilled;
            command.x = pet.x + runStart * cell;
            command.y = pet.y + static_cast<float>(row) * cell;
            command.w = static_cast<float>(end - col) * cell;
            command.h = cell + 0.5f;
            command.color = color;
            commands.push_back(std::move(command));
            col = end;
        }
    }
}

} // namespace

void setPetSettings(int opacityPercent, int sizePercent, int speedPercent,
                    bool smoothFrames) noexcept {
    g_petOpacity.store(std::clamp(opacityPercent, 10, 100), std::memory_order_relaxed);
    g_petSizePercent.store(std::clamp(sizePercent, 50, 200), std::memory_order_relaxed);
    g_petSpeedPercent.store(std::clamp(speedPercent, 25, 200), std::memory_order_relaxed);
    g_petSmoothFrames.store(smoothFrames, std::memory_order_relaxed);
}

void resetPet() noexcept {
    petState() = Pet{};
    std::lock_guard lock(g_spritesMutex);
    g_spritesReady = false;
}

void appendPetCommands(float surfaceWidth, float surfaceHeight, long long nowNs,
                       std::vector<pl::modmenu::DrawCommand>& commands) {
    Pet& pet = petState();
    const float size = petSizeFor(surfaceHeight)
        * static_cast<float>(g_petSizePercent.load(std::memory_order_relaxed)) / 100.0f;
    if (!pet.initialized) {
        pet.initialized = true;
        pet.rng ^= static_cast<std::uint32_t>(nowNs & 0xffffffffLL);
        pet.x = static_cast<float>(randomBelow(pet,
                    std::max(1, static_cast<int>(surfaceWidth - size))));
        pet.y = surfaceHeight - size - surfaceHeight * 0.10f;
        pet.nextStateChangeNs = nowNs + kStateChangeMinNs;
        pet.nextBlinkNs = nowNs + kBlinkNs;
        pet.lastFrameNs = nowNs;
        pet.lastMoveNs = nowNs;
    }
    const float speedScale = size / 96.0f
        * static_cast<float>(g_petSpeedPercent.load(std::memory_order_relaxed)) / 100.0f;
    bool frameTicked{};
    if (nowNs - pet.lastFrameNs >= kFrameNs) {
        frameTicked = true;
        pet.lastFrameNs = nowNs;
        if (pet.state == PetState::Running && nowNs >= pet.runUntilNs)
            changeToRandomState(pet, speedScale, nowNs);
        if (pet.state != PetState::Running && nowNs >= pet.nextStateChangeNs)
            changeToRandomState(pet, speedScale, nowNs);
        switch (pet.state) {
            case PetState::Walking:
            case PetState::Running:
                pet.frame ^= 1;
                break;
            case PetState::Sleeping:
                pet.frame ^= 1;
                break;
            case PetState::Idle:
                if (pet.blinkStartedNs != 0) {
                    if (nowNs - pet.blinkStartedNs >= kFrameNs) {
                        pet.blinkStartedNs = 0;
                        pet.frame = 0;
                        pet.nextBlinkNs = nowNs + kBlinkNs
                            + static_cast<long long>(randomBelow(pet, 2000)) * 1000000LL;
                    }
                } else if (nowNs >= pet.nextBlinkNs) {
                    pet.blinkStartedNs = nowNs;
                    pet.frame = 1;
                } else {
                    pet.frame = 0;
                }
                break;
        }
    }
    /* Frame smoothness: glide continuously with real elapsed time
       instead of teleporting one step every 200 ms frame tick. The
       direction values are per-200 ms steps, so scale by dt/frame.
       With smoothness off, keep the original once-per-frame step. */
    const bool smooth = g_petSmoothFrames.load(std::memory_order_relaxed);
    if (pet.lastMoveNs == 0) pet.lastMoveNs = nowNs;
    const long long moveDt = std::clamp(nowNs - pet.lastMoveNs, 0LL, 100000000LL);
    pet.lastMoveNs = nowNs;
    const bool moving = pet.state == PetState::Walking || pet.state == PetState::Running;
    const float stepScale = smooth ? static_cast<float>(moveDt) / static_cast<float>(kFrameNs)
                                   : (frameTicked ? 1.0f : 0.0f);
    if (moving && stepScale > 0.0f) {
        const float dirX = pet.dirX;
        const float dirY = pet.dirY;
        pet.dirX = dirX * stepScale;
        pet.dirY = dirY * stepScale;
        movePet(pet, surfaceWidth, surfaceHeight, size);
        /* movePet may flip the sign on a wall bounce; keep that sign
           but restore the unscaled speed. */
        pet.dirX = (pet.dirX < 0.0f ? -std::fabs(dirX) : std::fabs(dirX));
        if (dirX == 0.0f) pet.dirX = 0.0f;
        pet.dirY = (pet.dirY < 0.0f ? -std::fabs(dirY) : std::fabs(dirY));
        if (dirY == 0.0f) pet.dirY = 0.0f;
    }

    const std::size_t frameIndex = currentFrameIndex(pet);
    appendFrameCommands(pet, size, frameIndex, 100, commands);
}

} // namespace evenbetter::pet
