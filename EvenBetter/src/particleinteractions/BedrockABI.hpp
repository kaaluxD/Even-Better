#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <string_view>

namespace particular::abi {

inline constexpr std::string_view kMinecraftModule = "libminecraftpe.so";

struct Vec3 {
    float x{};
    float y{};
    float z{};
};

struct BlockPos {
    int32_t x{};
    int32_t y{};
    int32_t z{};

    bool operator==(const BlockPos&) const = default;
};

struct StringViewArg {
    const char* data{};
    std::size_t size{};
};

// Verified 1.26.60.04_RC3 layout (0x134ee6b4):
//   +0x00 uint64_t hash
//   +0x08 std::string str (NDK r28c libc++_shared.so, 24 bytes)
//   +0x20 const void* lastMatch
struct alignas(8) RawHashedString {
    uint64_t hash{};
    std::string str{};
    uint64_t variantIndex{};
    const void* lastMatch{};
};
#ifdef __ANDROID__
static_assert(sizeof(RawHashedString) == 0x30, "HashedString size mismatch");
#endif
static_assert(offsetof(RawHashedString, str) == 0x08, "HashedString::str offset mismatch");

// Verified 1.26.60.04_RC3 layout (0x135264e0):
//   +0x00 int32_t fileSystem (0 = UserPackage)
//   +0x08 std::string path (24 bytes)
//   +0x20 uint64_t pathHash
//   +0x28 uint64_t fullHash
struct alignas(8) RawResourceLocation {
    int32_t fileSystem{};
    int32_t pad{};
    std::string path{};
    uint64_t pathHash{};
    uint64_t fullHash{};
};
#ifdef __ANDROID__
static_assert(sizeof(RawResourceLocation) == 0x30, "ResourceLocation size mismatch");
#endif
static_assert(offsetof(RawResourceLocation, path) == 0x08, "ResourceLocation::path offset mismatch");

// Verified 1.26.60.04_RC3 layout (0x117a878c): 16-byte shared_ptr<RenderMaterialInfo>.
struct alignas(8) RawMaterialPtr {
    std::shared_ptr<void> info{};
};
static_assert(sizeof(RawMaterialPtr) == 0x10, "MaterialPtr size mismatch");

// Verified 1.26.60.04_RC3 layout (0x117b5c0c / 0x117b5dc4): 32-byte pair of shared_ptrs.
struct alignas(8) RawTexturePtr {
    uint64_t words[4]{};
};
static_assert(sizeof(RawTexturePtr) == 0x20, "TexturePtr size mismatch");

struct alignas(8) RawTextureVariant1 {
    RawTexturePtr texture{};
    int32_t index{0};
    int32_t pad{0};
};
static_assert(offsetof(RawTextureVariant1, index) == 0x20, "TextureVariant1 index offset mismatch");

struct alignas(8) RawTextureVariant2 {
    uint64_t payload[3]{};
    int32_t index{0};
    int32_t pad{0};
};
static_assert(offsetof(RawTextureVariant2, index) == 0x18, "TextureVariant2 index offset mismatch");

// Verified 1.26.60.04_RC3 layout for PNG decode & GPU upload pipeline:
//   - RawImageData (0x30 B): [+0x00] fmt/w/h/cnt, [+0x18] mce::Blob (24B)
//   - RawCgImageBuffer (0x30 B): [+0x00] mce::Blob (24B), [+0x18] w/h/fmt/cnt
//   - RawTextureContainer (0x70 B): [+0x00] std::shared_ptr<TextureContainerData> (16B) + metadata
//   - RawDecodeStatus (0x18 B, returned via sret x8): [+0x10] uint8_t ok (1 = success)
struct alignas(16) RawImageData {
    uint8_t bytes[0x30]{};
};
struct alignas(16) RawCgImageBuffer {
    uint8_t bytes[0x30]{};
};
struct alignas(16) RawTextureContainer {
    uint8_t bytes[0x70]{};
};
struct alignas(8) RawDecodeStatus {
    uint64_t err[2]{};
    uint8_t ok{};
    uint8_t pad[7]{};
};
static_assert(sizeof(RawDecodeStatus) == 0x18, "DecodeStatus size mismatch");
static_assert(offsetof(RawDecodeStatus, ok) == 0x10, "DecodeStatus::ok offset mismatch");

// Verified 1.26.60.04_RC3 struct offsets & vtable indices.
namespace offsets {
// GameMode
inline constexpr std::size_t kGameModePlayer = 0x08;
inline constexpr std::size_t kGameModeVSlotUseItemOn = 14;

// Actor / Player
inline constexpr std::size_t kActorLevel = 0x1F0;

// ClientInstance
inline constexpr std::size_t kClientInstanceVSlotGetCameraActor = 38; // +0x130 (0x09b8642c)

// Level / ClientLevel
inline constexpr std::size_t kLevelVSlotGetTime = 134;                // +0x428 (0x10b1343c)

// BlockSource (vtable 0x13d6dcd0)
inline constexpr std::size_t kBlockSourceVSlotGetBlock = 2;           // +0x10 (0x10371248)
inline constexpr std::size_t kBlockSourceVSlotGetLiquidBlock = 6;     // +0x30 (0x10371548)
inline constexpr std::size_t kBlockSourceVSlotGetDimensionId = 19;    // +0x98 (0x1036eb44)
inline constexpr std::size_t kBlockSourceVSlotGetDimension = 38;      // +0x130 (0x1036eb04 -> [bs+0x38])

// Dimension & Weather (verified from 0x10b3eb2c & 0x10aa0678)
inline constexpr std::size_t kDimensionWeather = 0x1B8;
inline constexpr std::size_t kWeatherRainLevelPrev = 0x34;
inline constexpr std::size_t kWeatherRainLevelCurr = 0x38;

// Block & BlockType
inline constexpr std::size_t kBlockBlockType = 0x68;
inline constexpr std::size_t kBlockTypeNameHashedString = 0xD0;

// ParticleSystemInterfaceProxy (vtable 0x13a02178)
inline constexpr std::size_t kParticleProxyVSlotAddParticleEffect = 6; // +0x30 (0x0b06104c)

// LevelRenderer (vtable 0x13a54f80)
inline constexpr std::size_t kLevelRendererVSlotDtor = 0;
inline constexpr std::size_t kLevelRendererVSlotOnBlockChanged = 5;

// BaseActorRenderContext & ScreenContext (verified from 0x0ae04b7c, 0x0ae17d48/58/74, 0x0b7f1c40)
inline constexpr std::size_t kBarcClientInstance = 0x18;
inline constexpr std::size_t kBarcScreenContext = 0x28;
inline constexpr std::size_t kBarcCameraState = 0xA8;
inline constexpr std::size_t kCameraStateTargetPos = 0x20;
inline constexpr std::size_t kCameraStatePos = 0x2C;
inline constexpr std::size_t kScreenContextMatrixStackGroup = 0x18;
inline constexpr std::size_t kScreenContextShaderConstants = 0x20;
inline constexpr std::size_t kScreenContextTessellator = 0xB0;

// MatrixStack triplet inside *(ScreenContext + 0x18) (verified from 0x0b80a740..0x0b80a78c):
//   +0x00 ViewMatrixStack, +0x48 WorldMatrixStack, +0x90 ProjectionMatrixStack
inline constexpr std::size_t kMatrixStackViewOffset = 0x00;
inline constexpr std::size_t kMatrixStackWorldOffset = 0x48;
inline constexpr std::size_t kMatrixStackProjOffset = 0x90;

// mce::ShaderConstantBase layout
inline constexpr std::size_t kShaderConstName = 0x08;
inline constexpr std::size_t kShaderConstType = 0x28;
inline constexpr std::size_t kShaderConstDirty = 0x29;
inline constexpr std::size_t kShaderConstData = 0x30;

inline constexpr uint8_t kShaderConstTypeFloat2 = 2u;
inline constexpr uint8_t kShaderConstTypeFloat4 = 4u;

inline constexpr std::size_t kHintOverlayColor = 0x0D0;
inline constexpr std::size_t kHintTileLightColor = 0x0D8;
inline constexpr std::size_t kHintTileLightIntensity = 0x0E0;
inline constexpr std::size_t kHintBlockLightColor = 0x0E8;
inline constexpr std::size_t kHintChangeColor = 0x0F0;
inline constexpr std::size_t kHintGlintColor = 0x0F8;
inline constexpr std::size_t kHintUvAnim = 0x100;
inline constexpr std::size_t kHintMultTintChangeColor = 0x108;
inline constexpr std::size_t kHintUvOffset = 0x110;
inline constexpr std::size_t kHintUvRotation = 0x118;
inline constexpr std::size_t kHintCurrentColor = 0x138;
inline constexpr std::size_t kHintDarken = 0x140;
} // namespace offsets

// Version-resilient wildcarded AArch64 signatures (100% verified uniquely against libminecraftpe.so 1.26.60.04_RC3).
namespace signatures {
inline constexpr const char* kRenderEntitiesPass =
    "EF 3B B6 6D ED 33 01 6D EB 2B 02 6D E9 23 03 6D FD 7B 04 A9 FC 6F 05 A9 FA 67 06 A9 F8 5F 07 A9 F6 57 08 A9 F4 4F 09 A9 FD 03 01 91 FF 83 10 D1";

inline constexpr const char* kBaseActorRendererRenderRopes =
    "FF 43 06 D1 EF 3B 0F 6D ED 33 10 6D EB 2B 11 6D E9 23 12 6D FD 7B 13 A9 FC 6F 14 A9 FA 67 15 A9 F8 5F 16 A9 F6 57 17 A9 F4 4F 18 A9 FD C3 04 91 E2 17 00 F9 48 D0 3B D5";

inline constexpr const char* kTessellatorBegin =
    "FD 7B BC A9 F8 5F 01 A9 F6 57 02 A9 F4 4F 03 A9 FD 03 00 91 08 60 4A 39 09 54 49 39 08 01 09 2A 28 0E 00 35 F3 03 00 AA 1F 90 02 B9 F6 03 04 2A";

inline constexpr const char* kTessellatorColor4f =
    "E8 6F A8 52 0C 50 49 39 04 01 27 1E 00 08 24 1E 21 08 24 1E 42 08 24 1E 63 08 24 1E 08 00 38 1E 29 00 38 1E 4A 00 38 1E 6B 00 38 1E EC 02 00 37";

inline constexpr const char* kTessellatorNormal4f =
    "08 20 46 39 00 78 01 BD E8 00 00 36 08 00 40 39 01 7C 01 BD 02 80 01 BD 03 84 01 BD 28 01 00 36 C0 03 5F D6 28 00 80 52 08 20 06 39 08 00 40 39";

inline constexpr const char* kTessellatorVertexUV5f =
    "05 10 2E 1E E6 03 22 1E 06 10 2E 1E 70 20 25 1E 4D 01 00 54 90 20 25 1E AD 01 00 54 08 50 46 39 06 8C 01 BD 08 02 00 36 08 00 40 39 05 90 01 BD";

inline constexpr const char* kRenderMeshImmediately =
    "FD 7B BB A9 FC 0B 00 F9 F8 5F 02 A9 F6 57 03 A9 F4 4F 04 A9 FD 03 00 91 FF C3 09 D1 58 D0 3B D5 F7 03 00 AA E0 03 01 AA 08 17 40 F9 F4 03 04 AA";

inline constexpr const char* kHashedStringCtor =
    "FF 03 01 D1 FD 7B 02 A9 F4 4F 03 A9 FD 83 00 91 54 D0 3B D5 F3 03 00 AA 88 16 40 F9 A8 83 1F F8 E2 01 00 B4 A8 64 84 D2 69 36 80 D2 EA 03 02 AA";

inline constexpr const char* kResourceLocationCtor =
    "FD 7B BD A9 F5 0B 00 F9 F4 4F 02 A9 FD 03 00 91 28 08 40 A9 F3 03 00 AA 1F 84 00 B8 E1 03 08 AA ? ? ? ? 68 22 40 39 69 0E 40 F9 6A 26 00 91";

inline constexpr const char* kRenderMaterialGroupGetMaterial =
    "FF 43 01 D1 FD 7B 02 A9 F5 1B 00 F9 F4 4F 04 A9 FD 83 00 91 55 D0 3B D5 F3 03 00 AA A8 16 40 F9 A8 83 1F F8 1F 7C 00 A9 28 00 40 F9 09 09 40 F9";

inline constexpr const char* kTextureGroupGetTexture =
    "FF C3 05 D1 FD 7B 11 A9 FC 6F 12 A9 FA 67 13 A9 F8 5F 14 A9 F6 57 15 A9 F4 4F 16 A9 FD 43 04 91 E2 2F 00 B9 56 D0 3B D5 FC 03 08 AA C8 16 40 F9";

inline constexpr const char* kTextureGroupUploadTexture =
    "FF 43 05 D1 FD 7B 0F A9 FC 6F 10 A9 FA 67 11 A9 F8 5F 12 A9 F6 57 13 A9 F4 4F 14 A9 FD C3 03 91 5A D0 3B D5 F7 03 04 AA F8 03 03 AA 48 17 40 F9";

inline constexpr const char* kDecodePngToImageBuffer =
    "FF 83 04 D1 FD 7B 0C A9 FC 6F 0D A9 FA 67 0E A9 F8 5F 0F A9 F6 57 10 A9 F4 4F 11 A9 FD 03 03 91 5A D0 3B D5 F3 03 08 AA F4 03 00 AA 48 17 40 F9 E0 43 01 91 F6 03 04 2A";

inline constexpr const char* kImageBufferFromRaw =
    "FF C3 01 D1 FD 7B 04 A9 F5 2B 00 F9 F4 4F 06 A9 FD 03 01 91 55 D0 3B D5 F3 03 01 AA F4 03 00 AA A8 16 40 F9 A8 83 1F F8 ? ? ? ? 28 00 80 52";

inline constexpr const char* kTextureContainerCtor =
    "FF C3 02 D1 FD 7B 08 A9 F6 57 09 A9 F4 4F 0A A9 FD 03 02 91 56 D0 3B D5 F3 03 00 AA F4 03 02 2A C8 16 40 F9 F5 03 01 AA A8 83 1F F8 1F 7C 00 A9";

inline constexpr const char* kImageBufferDtor =
    "FD 7B BF A9 FD 03 00 91 E8 03 00 AA 00 00 40 F9 1F 01 00 F9 60 00 00 B4 08 05 40 F9 00 01 3F D6 FD 7B C1 A8 C0 03 5F D6 ? ? ? ? 28 00 40 F9";

inline constexpr const char* kMatrixStackGetTop =
    "09 20 42 A9 0A 04 40 F9 08 01 09 8B 08 05 00 D1 09 FD 43 D3 08 15 40 92 29 E5 7D 92 49 69 69 F8 20 19 08 8B C0 03 5F D6 08 E0 40 39 1F 01 00 71";

inline constexpr const char* kParticleEngineInitMaterials =
    "FF 83 02 D1 FD 7B 04 A9 FC 6F 05 A9 FA 67 06 A9 F8 5F 07 A9 F6 57 08 A9 F4 4F 09 A9 FD 03 01 91 57 D0 3B D5 F3 03 00 AA F4 03 03 AA E8 16 40 F9";

inline constexpr const char* kParticleProxyAddEffectFallback =
    "FF ?? ?? D1 FD ?? ?? A9 F6 ?? ?? A9 F4 ?? ?? A9 "
    "FD ?? ?? 91 56 D0 3B D5 C8 16 40 F9 A8 ?? ?? F8 "
    "14 ?? ?? F9 ?? ?? ?? ?? F5 03 01 AA E0 03 00 91 "
    "E1 03 03 AA F3 03 02 AA ?? ?? ?? ?? E3 03 00 91 "
    "E0 03 14 AA E1 03 15 AA E2 03 13 AA";

inline constexpr const char* kGameModeUseItemOnFallback =
    "FD ?? ?? A9 FC ?? ?? A9 FA ?? ?? A9 F8 ?? ?? A9 "
    "F6 ?? ?? A9 F4 ?? ?? A9 FD 03 00 91 FF ?? ?? D1 "
    "E7 ?? ?? B9 F4 03 00 AA F3 03 04 AA E6 ?? ?? F9 "
    "F5 03 03 2A F6 03 02 AA E5 ?? ?? B9 5C D0 3B D5 "
    "F8 03 01 AA 88 17 40 F9 FB ?? ?? 91 A8 ?? ?? F8";

inline constexpr const char* kActorGetDimensionBlockSource =

    "FD 7B BE A9 F4 4F 01 A9 FD 03 00 91 F3 03 00 AA 00 F4 40 F9 46 44 E1 94 73 F2 40 F9 F4 03 00 AA 01 20 00 91 00 00 80 92 51 50 2C 96 E0 00 00 B4 68 02 40 F9 01 39 40 F9 E0 03 13 AA F4 4F 41 A9";
} // namespace signatures

enum class PrimitiveMode : uint8_t {
    QuadList = 1,
    TriangleList = 2,
    TriangleStrip = 3,
    LineList = 4,
};

struct ResolvedSymbols {
    // Hook targets
    uintptr_t renderEntitiesPass{};
    uintptr_t particleProxyAddEffect{};
    uintptr_t gameModeUseItemOn{};
    uintptr_t levelRendererDtor{};
    uintptr_t levelRendererOnBlockChanged{};

    // World / gameplay helpers
    void* (*actorGetDimensionBlockSource)(void* actor){};

    // Material & Texture helpers
    void* renderMaterialGroupCommon{};
    void* renderMaterialGroupSwitchable{};
    void (*hashedStringCtor)(RawHashedString* out, const char* cstr, std::size_t len){};
    void (*resourceLocationCtor)(RawResourceLocation* out, const StringViewArg* path){};
    void (*renderMaterialGroupGetMaterial)(RawMaterialPtr* out, void* group, const RawHashedString* name){};
    bool (*materialPtrIsValid)(const RawMaterialPtr* mat){};
    std::shared_ptr<void> (*barcGetTextureGroup)(void* barc){};
    RawTexturePtr (*textureGroupGetTexture)(void* textureGroup, const RawResourceLocation* loc,
                                            int32_t loadOrder, uint64_t flags, uint32_t opt){};
    bool (*texturePtrIsValid)(const RawTexturePtr* tex){};
    void (*texturePtrCopy)(RawTexturePtr* dst, const RawTexturePtr* src){};
    void (*texturePtrDtor)(RawTexturePtr* self){};

    // Runtime in-memory PNG -> GPU TextureGroup upload pipeline
    void (*rawBufInit)(void* blob){};
    RawDecodeStatus (*decodePngToImageBuffer)(RawImageData* outRaw, uint32_t channels,
                                              const uint8_t* pngData, std::size_t pngSize, uint32_t flags){};
    void (*imageBufferFromRaw)(RawCgImageBuffer* outImg, const RawImageData* raw){};
    void (*textureContainerCtor)(RawTextureContainer* outTc, const RawCgImageBuffer* img, uint32_t mipCount){};
    void (*textureGroupUploadTexture)(void* textureGroup, const RawResourceLocation* loc,
                                      const RawTextureContainer* tc, const char* tag, uint64_t opt){};
    void (*imageBufferDtor)(void* blob){};

    // Tessellator & Matrix helpers
    const float* (*matrixStackGetTop)(const void* matrixStack){};
    void (*tessellatorBegin)(void* tess, uint32_t unused, uint32_t mode, int32_t maxVerts, bool buildFaceData){};
    void (*tessellatorColor4f)(void* tess, float r, float g, float b, float a){};
    void (*tessellatorNormal4f)(void* tess, float nx, float ny, float nz, float nw){};
    void (*tessellatorVertexUV)(void* tess, float x, float y, float z, float u, float v){};
    void (*renderMeshImmediately)(void* screenCtx, void* tess, const RawMaterialPtr* mat,
                                  const RawTextureVariant1* tex1, const RawTextureVariant2* tex2){};

    [[nodiscard]] bool pngUploadReady() const noexcept {
        return rawBufInit != nullptr &&
               decodePngToImageBuffer != nullptr &&
               imageBufferFromRaw != nullptr &&
               textureContainerCtor != nullptr &&
               textureGroupUploadTexture != nullptr &&
               imageBufferDtor != nullptr;
    }

    [[nodiscard]] bool rendererReady() const noexcept {
        return renderEntitiesPass != 0 &&
               (renderMaterialGroupCommon != nullptr || renderMaterialGroupSwitchable != nullptr) &&
               hashedStringCtor != nullptr &&
               resourceLocationCtor != nullptr &&
               renderMaterialGroupGetMaterial != nullptr &&
               materialPtrIsValid != nullptr &&
               barcGetTextureGroup != nullptr &&
               textureGroupGetTexture != nullptr &&
               texturePtrIsValid != nullptr &&
               texturePtrCopy != nullptr &&
               texturePtrDtor != nullptr &&
               tessellatorBegin != nullptr &&
               tessellatorColor4f != nullptr &&
               tessellatorNormal4f != nullptr &&
               tessellatorVertexUV != nullptr &&
               renderMeshImmediately != nullptr &&
               pngUploadReady();
    }
};

// ARM64 Android (API 30+ Scudo TBI/MTE) stores a tag in bits [63:56].
inline bool isPlausiblePointer(uintptr_t addr) noexcept {
    const uintptr_t untagged = addr & 0x00FFFFFFFFFFFFFFull;
    return untagged >= 0x10000u && (untagged & 0x7u) == 0u && untagged < 0x0001000000000000ull;
}

template <typename Ret, typename... Args>
inline Ret callVtableSlot(const void* instance, std::size_t slot, Args... args) noexcept {
    const auto* vtable = *reinterpret_cast<void* const* const*>(instance);
    auto fn = reinterpret_cast<Ret (*)(const void*, Args...)>(vtable[slot]);
    return fn(instance, args...);
}

inline std::string_view readLibcxxStringView(const void* stdStringPtr) noexcept {
    if (!stdStringPtr) return {};
    const auto* base = static_cast<const uint8_t*>(stdStringPtr);
    const uint8_t firstByte = base[0];
    if ((firstByte & 1u) == 0u) {
        const std::size_t len = static_cast<std::size_t>(firstByte >> 1u);
        if (len > 22u) return {};
        return {reinterpret_cast<const char*>(base + 1), len};
    }
    std::size_t len = 0;
    const char* data = nullptr;
    std::memcpy(&len, base + 0x08, sizeof(len));
    std::memcpy(&data, base + 0x10, sizeof(data));
    if (!data || len > 512u) return {};
    return {data, len};
}

inline std::string_view readHashedStringView(const void* hashedStringPtr) noexcept {
    if (!hashedStringPtr) return {};
    const auto* hs = static_cast<const uint8_t*>(hashedStringPtr);
    uint32_t idx = 0;
    std::memcpy(&idx, hs + 0x20, sizeof(idx));
    if (idx == 1u) {
        const char* data = nullptr;
        std::size_t len = 0;
        std::memcpy(&data, hs + 0x08, sizeof(data));
        std::memcpy(&len, hs + 0x10, sizeof(len));
        if (!isPlausiblePointer(reinterpret_cast<uintptr_t>(data)) || len > 512u) return {};
        return std::string_view{data, len};
    }
    return readLibcxxStringView(hs + 0x08);
}

inline std::string_view readBlockName(const void* blockPtr) noexcept {
    if (!blockPtr || !isPlausiblePointer(reinterpret_cast<uintptr_t>(blockPtr))) return {};
    const void* blockType = nullptr;
    std::memcpy(&blockType, static_cast<const uint8_t*>(blockPtr) + offsets::kBlockBlockType, sizeof(blockType));
    if (!blockType || !isPlausiblePointer(reinterpret_cast<uintptr_t>(blockType))) return {};
    return readHashedStringView(static_cast<const uint8_t*>(blockType) + offsets::kBlockTypeNameHashedString);
}

inline uintptr_t decodeAArch64BL(uintptr_t pc) noexcept {
    if (!pc) return 0;
    uint32_t insn = 0;
    std::memcpy(&insn, reinterpret_cast<const void*>(pc), sizeof(insn));
    if ((insn >> 26u) != 0x25u) return 0;
    int32_t imm26 = static_cast<int32_t>(insn & 0x03FFFFFFu);
    if (imm26 & 0x02000000) imm26 |= ~0x03FFFFFF;
    return static_cast<uintptr_t>(static_cast<intptr_t>(pc) + (static_cast<intptr_t>(imm26) << 2));
}

inline bool decodeAArch64Adrp(uintptr_t pc, uint32_t& outRd, uintptr_t& outPage) noexcept {
    if (!pc) return false;
    uint32_t insn = 0;
    std::memcpy(&insn, reinterpret_cast<const void*>(pc), sizeof(insn));
    if ((insn & 0x9F000000u) != 0x90000000u) return false;
    outRd = insn & 0x1Fu;
    const uint32_t immlo = (insn >> 29u) & 0x3u;
    const uint32_t immhi = (insn >> 5u) & 0x7FFFFu;
    int32_t imm21 = static_cast<int32_t>((immhi << 2u) | immlo);
    if (imm21 & 0x100000) imm21 |= ~0x1FFFFF;
    outPage = static_cast<uintptr_t>(
        static_cast<intptr_t>(pc & ~uintptr_t{0xFFF}) + (static_cast<intptr_t>(imm21) << 12));
    return true;
}

inline bool decodeAArch64AddImm(uintptr_t pc, uint32_t& outRd, uint32_t& outRn, uint32_t& outImm) noexcept {
    if (!pc) return false;
    uint32_t insn = 0;
    std::memcpy(&insn, reinterpret_cast<const void*>(pc), sizeof(insn));
    if ((insn & 0xFF800000u) != 0x91000000u) return false;
    outRd = insn & 0x1Fu;
    outRn = (insn >> 5u) & 0x1Fu;
    const uint32_t imm12 = (insn >> 10u) & 0xFFFu;
    const uint32_t shift = ((insn >> 22u) & 1u) ? 12u : 0u;
    outImm = imm12 << shift;
    return true;
}

inline uintptr_t decodeAArch64AdrpAdd(uintptr_t pc) noexcept {
    uint32_t adrpRd = 0;
    uintptr_t page = 0;
    if (!decodeAArch64Adrp(pc, adrpRd, page)) return 0;
    uint32_t addRd = 0;
    uint32_t addRn = 0;
    uint32_t imm = 0;
    if (!decodeAArch64AddImm(pc + 4, addRd, addRn, imm)) return 0;
    if (addRn != adrpRd) return 0;
    return page + imm;
}

} // namespace particular::abi
