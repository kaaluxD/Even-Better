#include "PetOwnerModule.hpp"

#include "Core.hpp"
#include "ExactEngineSites.hpp"
#include "VerifiedSites.hpp"

#include <nlohmann/json.hpp>
#include <pl/memory/Hook.hpp>
#include <pl/memory/Patch.hpp>
#include <pl/memory/Signature.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_map>
#include <utility>
#include <vector>

namespace evenbetter::petowner {

namespace {

inline constexpr std::string_view kOwnerPrefix = "\xc2\xa7" "3Owner: ";
inline constexpr std::string_view kKnownNameColor = "\xc2\xa7" "f";
inline constexpr std::string_view kUnknownOwnerSuffix = "\xc2\xa7" "7Unknown";

class OwnerCache {
public:
    static constexpr std::size_t kMaxNameBytes = 64;
    static constexpr std::size_t kMaxEntries = 4096;

    void loadFromFile(const std::filesystem::path& path) noexcept {
        if (path.empty()) return;
        std::error_code ec;
        if (!std::filesystem::exists(path, ec) || ec) return;
        try {
            std::ifstream ifs(path, std::ios::in | std::ios::binary);
            if (!ifs.is_open()) return;
            std::ostringstream buffer;
            buffer << ifs.rdbuf();
            nlohmann::json parsed = nlohmann::json::parse(buffer.str(), nullptr, false);
            if (parsed.is_discarded() || !parsed.is_object()) return;
            const auto ownersIt = parsed.find("owners");
            if (ownersIt == parsed.end() || !ownersIt->is_object()) return;

            std::unordered_map<std::int64_t, std::string> loaded;
            for (auto it = ownersIt->begin(); it != ownersIt->end(); ++it) {
                if (!it.value().is_string() || loaded.size() >= kMaxEntries) continue;
                const std::string& key = it.key();
                std::int64_t uid = 0;
                const auto [ptr, parseEc] =
                    std::from_chars(key.data(), key.data() + key.size(), uid);
                if (parseEc != std::errc{} || ptr != key.data() + key.size()) continue;
                if (uid == 0 || uid == -1) continue;
                std::string clean = sanitizeOwnerName(it.value().get_ref<const std::string&>());
                if (!clean.empty()) loaded[uid] = std::move(clean);
            }

            std::lock_guard<std::mutex> lock(mMutex);
            for (auto& [uid, name] : loaded) {
                if (mEntries.size() >= kMaxEntries && mEntries.find(uid) == mEntries.end()) break;
                mEntries.emplace(uid, std::move(name));
            }
        } catch (...) {
        }
    }

    bool observe(std::int64_t uniqueId, std::string_view rawName) noexcept {
        if (uniqueId == 0 || uniqueId == -1) return false;
        try {
            std::string clean = sanitizeOwnerName(rawName);
            if (clean.empty()) return false;
            std::lock_guard<std::mutex> lock(mMutex);
            const auto existing = mEntries.find(uniqueId);
            if (existing != mEntries.end()) {
                if (existing->second == clean) return false;
                existing->second = std::move(clean);
                mDirty = true;
                return true;
            }
            if (mEntries.size() >= kMaxEntries) {
                mEntries.erase(mEntries.begin());
            }
            mEntries.emplace(uniqueId, std::move(clean));
            mDirty = true;
            return true;
        } catch (...) {
            return false;
        }
    }

    std::string lookup(std::int64_t uniqueId) const noexcept {
        if (uniqueId == 0 || uniqueId == -1) return {};
        try {
            std::lock_guard<std::mutex> lock(mMutex);
            const auto it = mEntries.find(uniqueId);
            if (it != mEntries.end()) return it->second;
        } catch (...) {
        }
        return {};
    }

    void saveIfDirty(const std::filesystem::path& path) noexcept {
        if (path.empty()) return;
        std::unordered_map<std::int64_t, std::string> snapshot;
        {
            std::lock_guard<std::mutex> lock(mMutex);
            if (!mDirty) return;
            try {
                snapshot = mEntries;
                mDirty = false;
            } catch (...) {
                return;
            }
        }
        try {
            std::error_code ec;
            if (!path.parent_path().empty()) {
                std::filesystem::create_directories(path.parent_path(), ec);
            }
            nlohmann::json root = nlohmann::json::object();
            nlohmann::json owners = nlohmann::json::object();
            for (const auto& [uid, name] : snapshot) {
                owners[std::to_string(uid)] = name;
            }
            root["owners"] = std::move(owners);
            const std::string payload = root.dump(2) + "\n";

            auto tmp = path;
            tmp += ".tmp";
            {
                std::ofstream ofs(tmp, std::ios::binary | std::ios::trunc);
                if (!ofs) return;
                ofs.write(payload.data(), static_cast<std::streamsize>(payload.size()));
                ofs.close();
                if (!ofs) {
                    std::filesystem::remove(tmp, ec);
                    return;
                }
            }
            std::filesystem::rename(tmp, path, ec);
            if (ec) std::filesystem::remove(tmp, ec);
        } catch (...) {
        }
    }

private:
    mutable std::mutex mMutex;
    std::unordered_map<std::int64_t, std::string> mEntries;
    bool mDirty{false};
};

OwnerCache g_ownerCache;
std::mutex g_pathMutex;
std::filesystem::path g_knownOwnersPath;

#if defined(__aarch64__)

inline constexpr const char* kMinecraftModule = "libminecraftpe.so";

struct RvaSigSpec {
    const char* label;
    std::uintptr_t rva;
    std::string_view sig;
};

inline constexpr RvaSigSpec kSpecs[] = {
    {"LevelRendererPlayer::extractNameTags", 0xad68c38U,
     "FF 43 07 D1 EB 2B 15 6D E9 23 16 6D FD 7B 17 A9 FC 6F 18 A9 FA 67 19 A9 F8 5F 1A A9 F6 57 1B A9 F4 4F 1C A9 FD C3 05 91 5B D0 3B D5 F7 03 01 AA F5 03 00 AA 69 17 40 F9 F4 03 08 AA A9 03 1D F8"},
    {"ActorRenderDispatcher::extractText", 0xa0db7e8U,
     "EF 3B B6 6D ED 33 01 6D EB 2B 02 6D E9 23 03 6D FD 7B 04 A9 FC 6F 05 A9 FA 67 06 A9 F8 5F 07 A9 F6 57 08 A9 F4 4F 09 A9 FD 03 01 91 FF 43 06 D1 53 D0 3B D5 F7 03 00 AA E0 03 03 AA 69 16 40 F9"},
    {"Actor::isTame", 0xf568e5cU,
     "00 20 00 91 81 03 80 52 ? ? ? ? 00 20 00 91 41 08 80 52 ? ? ? ? FD 7B BE A9 F3 0B 00 F9 FD 03 00 91 13 F8 40 F9 ? ? ? ? 68 02 40 F9 E1 03 00 AA 02 15 41 F9 E0 03 13 AA F3 0B 40 F9"},
    {"SynchedActorData::getInt64", 0xf2b7cf8U,
     "FD 7B BE A9 F3 0B 00 F9 FD 03 00 91 08 00 40 F9 28 03 00 B4 09 09 40 B9 08 01 40 F9 29 01 08 4B 29 49 03 53 3F 21 21 6B E9 01 00 54 29 3C 40 92 13 79 69 F8 93 01 00 B4 68 02 40 F9 E0 03 13 AA 08 0D 40 F9 00 01 3F D6 08 1C 00 12 1F 1D 00 71"},
    {"SynchedActorData::getString", 0xf2c9a10U,
     "FD 7B BE A9 F4 4F 01 A9 FD 03 00 91 08 00 40 F9 E8 03 00 B4 09 09 40 B9 08 01 40 F9 29 01 08 4B 29 49 03 53 3F 21 21 6B 89 02 00 54 29 3C 40 92 ? ? ? ? 00 20 25 91 08 79 69 F8 88 01 00 B4"},
    {"Actor::getVehicle", 0xf566458U,
     "FD 7B BE A9 F4 4F 01 A9 FD 03 00 91 09 08 40 F9 CA 81 81 52 8A 1C B3 72 2B A1 43 A9 08 01 0B CB 08 FD 43 D3 08 05 00 51 0C 01 0A 8A 08 18 40 B9 6B 0D 0C 8B 2C 29 40 F9 6B 01 40 F9 7F 05 00 B1"},
    {"Actor::getUniqueID", 0xf566558U,
     "FD 7B BE A9 F3 0B 00 F9 FD 03 00 91 09 08 40 F9 EA F5 8A 52 2A 1F A3 72 28 41 40 B9 2B 1D 40 F9 08 01 0B 4B 08 7D 03 53 08 05 00 51 0C 01 0A 8A 08 18 40 B9 6B 0D 0C 8B 2C 29 40 F9 6B 01 40 F9"},
    {"FontHandle::getFont", 0x8cd8f68U,
     "08 0C 40 F9 28 01 00 B4 08 01 40 39 C8 01 00 34 ? ? ? ? 09 20 40 F9 4A F1 44 F9 5F 01 09 EB 61 02 00 54 ? ? ? ? ? ? ? ? CA 1B 98 52 29 25 44 F9 AA D5 BB 72 2A 01 00 B9 08 01 40 39"},
    {"FontHandle::~FontHandle", 0x8cdb040U,
     "FD 7B BE A9 F4 4F 01 A9 FD 03 00 91 F3 03 00 AA ? ? ? ? 08 81 2D 91 08 00 00 F9 ? ? ? ? 21 A0 1E 91 ? ? ? ? 74 1E 40 F9 B4 00 00 B4 81 22 00 91 00 00 80 92 ? ? ? ? 20 03 00 B4"},
    {"NameTagVec::appendRange", 0xad97748U,
     "FF 03 03 D1 FD 7B 06 A9 FC 6F 07 A9 FA 67 08 A9 F8 5F 09 A9 F6 57 0A A9 F4 4F 0B A9 FD 83 01 91 5A D0 3B D5 48 17 40 F9 9F 04 00 F1 A8 83 1F F8 2B 2E 00 54 19 A0 40 A9 F6 03 04 AA F4 03 02 AA"},
    {"NameTagVec::destroy", 0xa0df678U,
     "FF 43 01 D1 FD 7B 01 A9 F8 5F 02 A9 F6 57 03 A9 F4 4F 04 A9 FD 43 00 91 55 D0 3B D5 A8 16 40 F9 E8 07 00 F9 16 00 40 F9 F6 03 00 B4 08 04 40 F9 F3 03 00 AA E0 03 16 AA 1F 01 16 EB 00 03 00 54 14 C1 00 D1 17 00 80 12"},
};

inline constexpr std::size_t kNameTagRenderObjectStride = 0x88;
inline constexpr std::size_t kFontHandleBufferBytes = 0x80;
inline constexpr std::size_t kMaxActorsPerFrame = 2048;
inline constexpr std::size_t kMaxPlayerListWalk = 512;
inline constexpr std::size_t kMaxVehicleDepth = 8;

inline constexpr std::uintptr_t kLrpActorsBeginOffset = 0x1D8;
inline constexpr std::uintptr_t kLrpActorsEndOffset = 0x1E0;
inline constexpr std::uintptr_t kLrpCameraPosOffset = 0x61C;
inline constexpr std::uintptr_t kLrpClientInstanceOffset = 0x1100;
inline constexpr std::uintptr_t kLrpLevelOffset = 0x1140;

inline constexpr std::uintptr_t kScreenCtxAlphaIdxOffset = 0x74;
inline constexpr std::uintptr_t kScreenCtxRenderCtxOffset = 0xB0;
inline constexpr std::uintptr_t kScreenCtxAlphaTableOffset = 0x120;

inline constexpr std::uintptr_t kClientVtableGetLocalPlayer = 0xA0;
inline constexpr std::uintptr_t kClientVtableGetFontHandle = 0x218;
inline constexpr std::uintptr_t kClientVtableGetOptions = 0x4A8;
inline constexpr std::uintptr_t kClientVtableGetActorRenderDispatcher = 0x9C0;
inline constexpr std::uintptr_t kOptionsVtableGetHideHud = 0x2F0;

inline constexpr std::uintptr_t kActorVtableIsInvisible = 0x100;
inline constexpr std::uintptr_t kActorVtableGetNameTagColor = 0x110;
inline constexpr std::uintptr_t kActorSynchedDataOffset = 0x140;
inline constexpr std::uint16_t kActorDataIdName = 4;
inline constexpr std::uint16_t kActorDataIdOwner = 5;

inline constexpr std::uintptr_t kPlayerNameOffset = 0xB40;
inline constexpr std::uintptr_t kLevelVtableGetPlayer = 0x248;
inline constexpr std::uintptr_t kLevelVtableGetPlayerList = 0xA00;
inline constexpr std::uintptr_t kUnorderedMapHeadNodeOffset = 0x10;
inline constexpr std::uintptr_t kPlayerListNodeIdOffset = 0x20;
inline constexpr std::uintptr_t kPlayerListNodeNameOffset = 0x38;

struct Color4f {
    float r = 1.0f;
    float g = 1.0f;
    float b = 1.0f;
    float a = 1.0f;
};

#endif // defined(__aarch64__)

} // namespace

#if defined(__aarch64__)

struct NameTagVec {
    std::byte* begin = nullptr;
    std::byte* end = nullptr;
    std::byte* cap = nullptr;
};

struct NameTagExtractResult {
    NameTagVec vec{};
    void* sharedPtr = nullptr;
    void* sharedCtrl = nullptr;
};

namespace {

using ActorIsTameFn = bool (*)(const void* actor);
using SynchedGetInt64Fn = std::int64_t (*)(const void* synchedWrapper, std::uint16_t id);
using SynchedGetStringFn = const std::string* (*)(const void* synchedWrapper, std::uint16_t id);
using ActorGetVehicleFn = void* (*)(const void* actor);
using ActorGetUniqueIdFn = const std::int64_t* (*)(const void* actor);
using FontHandleGetFontFn = void* (*)(void* fontHandle);
using FontHandleDtorFn = void (*)(void* fontHandle);
using NameTagVecAppendFn = void (*)(
    NameTagVec* destVec,
    std::byte* destEnd,
    std::byte* srcBegin,
    std::byte* srcEnd,
    std::size_t count);
using NameTagVecDestroyFn = void (*)(NameTagVec* vec);

struct ResolvedApi {
    pl::memory::FuncPtr targetExtractNameTags = nullptr;
    pl::memory::FuncPtr targetExtractText = nullptr;
    ActorIsTameFn actorIsTame = nullptr;
    SynchedGetInt64Fn synchedGetInt64 = nullptr;
    SynchedGetStringFn synchedGetString = nullptr;
    ActorGetVehicleFn actorGetVehicle = nullptr;
    ActorGetUniqueIdFn actorGetUniqueId = nullptr;
    FontHandleGetFontFn fontHandleGetFont = nullptr;
    FontHandleDtorFn fontHandleDtor = nullptr;
    NameTagVecAppendFn nameTagVecAppend = nullptr;
    NameTagVecDestroyFn nameTagVecDestroy = nullptr;
};

std::mutex g_hookMutex;
ResolvedApi g_api{};
pl::memory::HookHandle g_hookExtractText;
pl::memory::HookHandle g_hookExtractNameTags;
void* g_origExtractNameTags = nullptr;
void* g_origExtractText = nullptr;
std::atomic<bool> g_installed{false};
std::atomic<bool> g_effectiveEnabled{false};
std::atomic<std::uint32_t> g_flushTickCounter{0};

struct FrameCaptureContext {
    bool active = false;
    void* level = nullptr;
    void* localPlayer = nullptr;
    bool playerListSynced = false;
    std::vector<const void*> handledActors;
};

thread_local FrameCaptureContext g_tlsFrame;

bool isPlausiblePointer(const void* ptr) noexcept {
    const auto addr = reinterpret_cast<std::uintptr_t>(ptr);
    return addr >= 0x10000U && (addr & 0x3U) == 0U;
}

template <typename Fn>
Fn readVtableFn(const void* obj, std::uintptr_t vtableByteOffset) noexcept {
    if (!isPlausiblePointer(obj)) return nullptr;
    const auto vtableAddr = *reinterpret_cast<const std::uintptr_t* const*>(obj);
    if (!isPlausiblePointer(vtableAddr)) return nullptr;
    const auto slotAddr = reinterpret_cast<std::uintptr_t>(vtableAddr) + vtableByteOffset;
    const auto fnPtr = *reinterpret_cast<void* const*>(slotAddr);
    if (!isPlausiblePointer(fnPtr)) return nullptr;
    return reinterpret_cast<Fn>(fnPtr);
}

std::string readEngineStdStringSafe(const void* strPtr, std::size_t maxLen = 256) noexcept {
    if (!isPlausiblePointer(strPtr)) return {};
    try {
        const auto* raw = static_cast<const unsigned char*>(strPtr);
        const unsigned char tag = raw[0];
        if ((tag & 1U) == 0U) {
            const std::size_t shortLen = static_cast<std::size_t>(tag >> 1U);
            if (shortLen == 0U || shortLen > 22U || shortLen > maxLen) return {};
            return std::string(reinterpret_cast<const char*>(raw + 1U), shortLen);
        }
        std::uint64_t capWord = 0;
        std::uint64_t sizeWord = 0;
        const char* dataPtr = nullptr;
        std::memcpy(&capWord, raw, sizeof(capWord));
        std::memcpy(&sizeWord, raw + 8U, sizeof(sizeWord));
        std::memcpy(&dataPtr, raw + 16U, sizeof(dataPtr));
        if (sizeWord == 0U || sizeWord > maxLen || capWord < sizeWord) return {};
        if (reinterpret_cast<std::uintptr_t>(dataPtr) < 0x10000U) return {};
        return std::string(dataPtr, static_cast<std::size_t>(sizeWord));
    } catch (...) {
        return {};
    }
}

float readScreenContextAlpha(const void* screenContext) noexcept {
    if (!isPlausiblePointer(screenContext)) return 1.0f;
    const auto base = reinterpret_cast<std::uintptr_t>(screenContext);
    const std::uint8_t idxRaw = *reinterpret_cast<const std::uint8_t*>(base + kScreenCtxAlphaIdxOffset);
    const std::size_t idx = (idxRaw < 4U) ? static_cast<std::size_t>(idxRaw) : 0U;
    float val = 1.0f;
    std::memcpy(&val, reinterpret_cast<const void*>(base + kScreenCtxAlphaTableOffset + idx * 4U), sizeof(val));
    return val;
}

bool isActorInVehicleChain(const void* rider, const void* candidateVehicle) noexcept {
    if (!isPlausiblePointer(rider) || !isPlausiblePointer(candidateVehicle) ||
        g_api.actorGetVehicle == nullptr) {
        return false;
    }
    const void* current = rider;
    for (std::size_t depth = 0; depth < kMaxVehicleDepth; ++depth) {
        const void* vehicle = g_api.actorGetVehicle(current);
        if (!isPlausiblePointer(vehicle)) return false;
        if (vehicle == candidateVehicle) return true;
        current = vehicle;
    }
    return false;
}

std::string readPlayerName(const void* player) noexcept {
    if (!isPlausiblePointer(player)) return {};
    const auto base = reinterpret_cast<std::uintptr_t>(player);
    std::string direct = sanitizeOwnerName(
        readEngineStdStringSafe(reinterpret_cast<const void*>(base + kPlayerNameOffset), OwnerCache::kMaxNameBytes));
    if (!direct.empty()) return direct;
    if (g_api.synchedGetString != nullptr) {
        const std::string* synched = g_api.synchedGetString(
            reinterpret_cast<const void*>(base + kActorSynchedDataOffset), kActorDataIdName);
        return sanitizeOwnerName(readEngineStdStringSafe(synched, OwnerCache::kMaxNameBytes));
    }
    return {};
}

void syncPlayerListOnce(FrameCaptureContext& frame) noexcept {
    if (frame.playerListSynced) return;
    frame.playerListSynced = true;

    if (isPlausiblePointer(frame.localPlayer) && g_api.actorGetUniqueId != nullptr) {
        const std::int64_t* localUidPtr = g_api.actorGetUniqueId(frame.localPlayer);
        if (isPlausiblePointer(localUidPtr)) {
            const std::string localName = readPlayerName(frame.localPlayer);
            if (!localName.empty()) {
                g_ownerCache.observe(*localUidPtr, localName);
            }
        }
    }

    if (!isPlausiblePointer(frame.level)) return;
    using GetPlayerListFn = const void* (*)(const void* level);
    const auto getPlayerList = readVtableFn<GetPlayerListFn>(frame.level, kLevelVtableGetPlayerList);
    if (getPlayerList == nullptr) return;
    const void* playerListMap = getPlayerList(frame.level);
    if (!isPlausiblePointer(playerListMap)) return;

    const void* node = *reinterpret_cast<const void* const*>(
        reinterpret_cast<std::uintptr_t>(playerListMap) + kUnorderedMapHeadNodeOffset);

    for (std::size_t step = 0; step < kMaxPlayerListWalk && isPlausiblePointer(node); ++step) {
        const auto nodeBase = reinterpret_cast<std::uintptr_t>(node);
        std::int64_t entryUid = 0;
        std::memcpy(&entryUid, reinterpret_cast<const void*>(nodeBase + kPlayerListNodeIdOffset), sizeof(entryUid));
        if (entryUid != 0 && entryUid != -1) {
            const std::string entryName = sanitizeOwnerName(
                readEngineStdStringSafe(
                    reinterpret_cast<const void*>(nodeBase + kPlayerListNodeNameOffset),
                    OwnerCache::kMaxNameBytes));
            if (!entryName.empty()) {
                g_ownerCache.observe(entryUid, entryName);
            }
        }
        node = *reinterpret_cast<const void* const*>(nodeBase);
    }
}

std::string resolveOwnerNameForId(FrameCaptureContext& frame, std::int64_t ownerId) noexcept {
    if (ownerId == 0 || ownerId == -1) return {};

    if (isPlausiblePointer(frame.localPlayer) && g_api.actorGetUniqueId != nullptr) {
        const std::int64_t* localUidPtr = g_api.actorGetUniqueId(frame.localPlayer);
        if (isPlausiblePointer(localUidPtr) && *localUidPtr == ownerId) {
            std::string localName = readPlayerName(frame.localPlayer);
            if (!localName.empty()) {
                g_ownerCache.observe(ownerId, localName);
                return localName;
            }
        }
    }

    if (isPlausiblePointer(frame.level)) {
        using GetPlayerFn = void* (*)(void* level, std::int64_t uniqueId);
        const auto getPlayer = readVtableFn<GetPlayerFn>(frame.level, kLevelVtableGetPlayer);
        if (getPlayer != nullptr) {
            const void* player = getPlayer(frame.level, ownerId);
            if (isPlausiblePointer(player)) {
                std::string onlineName = readPlayerName(player);
                if (!onlineName.empty()) {
                    g_ownerCache.observe(ownerId, onlineName);
                    return onlineName;
                }
            }
        }
    }

    syncPlayerListOnce(frame);
    return g_ownerCache.lookup(ownerId);
}

bool tryBuildPetOwnerLine(
    FrameCaptureContext& frame,
    const void* actor,
    std::string& outOwnerLine) noexcept {
    if (!isPlausiblePointer(actor) || actor == frame.localPlayer) return false;
    if (g_api.actorIsTame == nullptr || g_api.synchedGetInt64 == nullptr) return false;
    if (!g_api.actorIsTame(actor)) return false;
    if (isActorInVehicleChain(frame.localPlayer, actor)) return false;

    const auto actorBase = reinterpret_cast<std::uintptr_t>(actor);
    const std::int64_t ownerId = g_api.synchedGetInt64(
        reinterpret_cast<const void*>(actorBase + kActorSynchedDataOffset), kActorDataIdOwner);
    if (ownerId == 0 || ownerId == -1) return false;

    outOwnerLine = formatOwnerLine(resolveOwnerNameForId(frame, ownerId));
    return true;
}

} // namespace

#endif // defined(__aarch64__)

} // namespace evenbetter::petowner

#if defined(__aarch64__)

extern "C" {

void ebPetOwnerExtractNameTagsEntry();
void ebPetOwnerExtractTextEntry();

void ebPetOwnerCallOrigExtractNameTags(
    evenbetter::petowner::NameTagExtractResult* outResult,
    void* levelRendererPlayer,
    void* screenContext,
    void* targetFn) noexcept;

void ebPetOwnerCallOrigExtractText(
    evenbetter::petowner::NameTagVec* outVec,
    void* dispatcher,
    void* font,
    void* renderCtx,
    void* actor,
    const std::string* text,
    void* targetFn,
    float camX,
    float camY,
    float camZ,
    float alpha,
    float r,
    float g,
    float b,
    float a) noexcept;

void ebPetOwnerCallSret1(
    void* outStruct,
    const void* selfPtr,
    void* targetFn) noexcept;

__asm__(
    ".text\n"
    ".align 2\n"
    ".hidden ebPetOwnerExtractNameTagsEntry\n"
    ".global ebPetOwnerExtractNameTagsEntry\n"
    ".type ebPetOwnerExtractNameTagsEntry, %function\n"
    "ebPetOwnerExtractNameTagsEntry:\n"
    "mov x2, x1\n"
    "mov x1, x0\n"
    "mov x0, x8\n"
    "b ebPetOwnerExtractNameTagsImpl\n"
    ".size ebPetOwnerExtractNameTagsEntry, .-ebPetOwnerExtractNameTagsEntry\n"

    ".align 2\n"
    ".hidden ebPetOwnerCallOrigExtractNameTags\n"
    ".global ebPetOwnerCallOrigExtractNameTags\n"
    ".type ebPetOwnerCallOrigExtractNameTags, %function\n"
    "ebPetOwnerCallOrigExtractNameTags:\n"
    "mov x8, x0\n"
    "mov x0, x1\n"
    "mov x1, x2\n"
    "br x3\n"
    ".size ebPetOwnerCallOrigExtractNameTags, .-ebPetOwnerCallOrigExtractNameTags\n"

    ".align 2\n"
    ".hidden ebPetOwnerExtractTextEntry\n"
    ".global ebPetOwnerExtractTextEntry\n"
    ".type ebPetOwnerExtractTextEntry, %function\n"
    "ebPetOwnerExtractTextEntry:\n"
    "mov x5, x4\n"
    "mov x4, x3\n"
    "mov x3, x2\n"
    "mov x2, x1\n"
    "mov x1, x0\n"
    "mov x0, x8\n"
    "b ebPetOwnerExtractTextImpl\n"
    ".size ebPetOwnerExtractTextEntry, .-ebPetOwnerExtractTextEntry\n"

    ".align 2\n"
    ".hidden ebPetOwnerCallOrigExtractText\n"
    ".global ebPetOwnerCallOrigExtractText\n"
    ".type ebPetOwnerCallOrigExtractText, %function\n"
    "ebPetOwnerCallOrigExtractText:\n"
    "mov x8, x0\n"
    "mov x0, x1\n"
    "mov x1, x2\n"
    "mov x2, x3\n"
    "mov x3, x4\n"
    "mov x4, x5\n"
    "br x6\n"
    ".size ebPetOwnerCallOrigExtractText, .-ebPetOwnerCallOrigExtractText\n"

    ".align 2\n"
    ".hidden ebPetOwnerCallSret1\n"
    ".global ebPetOwnerCallSret1\n"
    ".type ebPetOwnerCallSret1, %function\n"
    "ebPetOwnerCallSret1:\n"
    "mov x8, x0\n"
    "mov x0, x1\n"
    "br x2\n"
    ".size ebPetOwnerCallSret1, .-ebPetOwnerCallSret1\n"
);

__attribute__((used, visibility("hidden")))
void ebPetOwnerExtractTextImpl(
    evenbetter::petowner::NameTagVec* outVec,
    void* dispatcher,
    void* font,
    void* renderCtx,
    void* actor,
    const std::string* text,
    float camX,
    float camY,
    float camZ,
    float alpha,
    float r,
    float g,
    float b,
    float a) noexcept {
    using namespace evenbetter::petowner;

    void* const origFn = g_origExtractText;
    if (origFn == nullptr) {
        if (outVec != nullptr) *outVec = NameTagVec{};
        return;
    }

    if (g_effectiveEnabled.load(std::memory_order_relaxed) &&
        g_tlsFrame.active &&
        isPlausiblePointer(actor) &&
        text != nullptr) {
        std::string ownerLine;
        if (tryBuildPetOwnerLine(g_tlsFrame, actor, ownerLine)) {
            try {
                g_tlsFrame.handledActors.push_back(actor);
                const std::string existing = readEngineStdStringSafe(text, 256);
                const std::string combined = composePetNameTag(existing, ownerLine);
                ebPetOwnerCallOrigExtractText(
                    outVec, dispatcher, font, renderCtx, actor, &combined, origFn,
                    camX, camY, camZ, alpha, r, g, b, a);
                return;
            } catch (...) {
            }
        }
    }

    ebPetOwnerCallOrigExtractText(
        outVec, dispatcher, font, renderCtx, actor, text, origFn,
        camX, camY, camZ, alpha, r, g, b, a);
}

__attribute__((used, visibility("hidden")))
void ebPetOwnerExtractNameTagsImpl(
    evenbetter::petowner::NameTagExtractResult* outResult,
    void* levelRendererPlayer,
    void* screenContext) noexcept {
    using namespace evenbetter::petowner;

    void* const origNameTags = g_origExtractNameTags;
    if (origNameTags == nullptr) {
        if (outResult != nullptr) *outResult = NameTagExtractResult{};
        return;
    }

    if (!g_effectiveEnabled.load(std::memory_order_relaxed) ||
        !isPlausiblePointer(outResult) ||
        !isPlausiblePointer(levelRendererPlayer) ||
        !isPlausiblePointer(screenContext) ||
        g_tlsFrame.active) {
        ebPetOwnerCallOrigExtractNameTags(outResult, levelRendererPlayer, screenContext, origNameTags);
        return;
    }

    const auto lrpBase = reinterpret_cast<std::uintptr_t>(levelRendererPlayer);
    void* const client = *reinterpret_cast<void* const*>(lrpBase + kLrpClientInstanceOffset);
    void* const level = *reinterpret_cast<void* const*>(lrpBase + kLrpLevelOffset);
    if (!isPlausiblePointer(client) || !isPlausiblePointer(level)) {
        ebPetOwnerCallOrigExtractNameTags(outResult, levelRendererPlayer, screenContext, origNameTags);
        return;
    }

    using GetLocalPlayerFn = void* (*)(void* clientInstance);
    const auto getLocalPlayer = readVtableFn<GetLocalPlayerFn>(client, kClientVtableGetLocalPlayer);
    void* const localPlayer = (getLocalPlayer != nullptr) ? getLocalPlayer(client) : nullptr;

    g_tlsFrame.active = true;
    g_tlsFrame.level = level;
    g_tlsFrame.localPlayer = localPlayer;
    g_tlsFrame.playerListSynced = false;
    g_tlsFrame.handledActors.clear();

    struct ScopedFrameReset {
        ~ScopedFrameReset() noexcept {
            g_tlsFrame.active = false;
            g_tlsFrame.level = nullptr;
            g_tlsFrame.localPlayer = nullptr;
            g_tlsFrame.playerListSynced = false;
            g_tlsFrame.handledActors.clear();
        }
    } frameGuard;

    ebPetOwnerCallOrigExtractNameTags(outResult, levelRendererPlayer, screenContext, origNameTags);

    if (!isPlausiblePointer(localPlayer)) return;

    syncPlayerListOnce(g_tlsFrame);

    // Periodically persist newly discovered owners every ~512 frames (~4-8s) without blocking UI
    if ((g_flushTickCounter.fetch_add(1u, std::memory_order_relaxed) & 0x1FFu) == 0u) {
        flushKnownOwners();
    }

    using GetOptionsFn = void* (*)(void* clientInstance);
    using GetHideHudFn = bool (*)(const void* options);
    const auto getOptions = readVtableFn<GetOptionsFn>(client, kClientVtableGetOptions);
    if (getOptions == nullptr) return;
    void* const options = getOptions(client);
    const auto getHideHud = readVtableFn<GetHideHudFn>(options, kOptionsVtableGetHideHud);
    if (getHideHud == nullptr || getHideHud(options)) return;

    void* const* const actorsBegin =
        *reinterpret_cast<void* const* const*>(lrpBase + kLrpActorsBeginOffset);
    void* const* const actorsEnd =
        *reinterpret_cast<void* const* const*>(lrpBase + kLrpActorsEndOffset);
    if (!isPlausiblePointer(actorsBegin) || actorsEnd <= actorsBegin) return;

    const std::size_t actorCount = static_cast<std::size_t>(actorsEnd - actorsBegin);
    if (actorCount == 0U || actorCount > kMaxActorsPerFrame) return;

    void* const origExtractText = g_origExtractText;
    if (origExtractText == nullptr ||
        g_api.fontHandleGetFont == nullptr ||
        g_api.fontHandleDtor == nullptr ||
        g_api.nameTagVecAppend == nullptr ||
        g_api.nameTagVecDestroy == nullptr) {
        return;
    }

    void* const getDispatcherFn = readVtableFn<void*>(client, kClientVtableGetActorRenderDispatcher);
    void* const getFontHandleFn = readVtableFn<void*>(client, kClientVtableGetFontHandle);
    if (getDispatcherFn == nullptr || getFontHandleFn == nullptr) return;

    alignas(std::shared_ptr<void>) std::byte rawDispShared[sizeof(std::shared_ptr<void>)]{};
    ebPetOwnerCallSret1(rawDispShared, client, getDispatcherFn);
    auto* const dispSharedPtr = reinterpret_cast<std::shared_ptr<void>*>(rawDispShared);
    struct ScopedDispRelease {
        std::shared_ptr<void>* ptr;
        ~ScopedDispRelease() noexcept { ptr->~shared_ptr(); }
    } dispGuard{dispSharedPtr};

    void* const dispatcher = dispSharedPtr->get();
    if (!isPlausiblePointer(dispatcher)) return;

    alignas(16) std::byte fontHandleStorage[kFontHandleBufferBytes]{};
    ebPetOwnerCallSret1(fontHandleStorage, client, getFontHandleFn);
    struct ScopedFontHandleDtor {
        void* storage;
        FontHandleDtorFn dtor;
        ~ScopedFontHandleDtor() noexcept { dtor(storage); }
    } fontGuard{fontHandleStorage, g_api.fontHandleDtor};

    void* const font = g_api.fontHandleGetFont(fontHandleStorage);
    if (!isPlausiblePointer(font)) return;

    void* const renderCtx = *reinterpret_cast<void* const*>(
        reinterpret_cast<std::uintptr_t>(screenContext) + kScreenCtxRenderCtxOffset);
    if (!isPlausiblePointer(renderCtx)) return;

    float camX = 0.0f, camY = 0.0f, camZ = 0.0f;
    std::memcpy(&camX, reinterpret_cast<const void*>(lrpBase + kLrpCameraPosOffset), sizeof(float));
    std::memcpy(&camY, reinterpret_cast<const void*>(lrpBase + kLrpCameraPosOffset + 4U), sizeof(float));
    std::memcpy(&camZ, reinterpret_cast<const void*>(lrpBase + kLrpCameraPosOffset + 8U), sizeof(float));
    const float alpha = readScreenContextAlpha(screenContext);

    using IsInvisibleFn = bool (*)(const void* actor);
    using GetNameTagColorFn = Color4f (*)(const void* actor);

    for (std::size_t idx = 0; idx < actorCount; ++idx) {
        void* const actor = actorsBegin[idx];
        if (!isPlausiblePointer(actor) || actor == localPlayer) continue;
        if (std::find(
                g_tlsFrame.handledActors.begin(),
                g_tlsFrame.handledActors.end(),
                actor) != g_tlsFrame.handledActors.end()) {
            continue;
        }

        const auto isInvisible = readVtableFn<IsInvisibleFn>(actor, kActorVtableIsInvisible);
        if (isInvisible == nullptr || isInvisible(actor)) continue;

        std::string ownerLine;
        if (!tryBuildPetOwnerLine(g_tlsFrame, actor, ownerLine)) continue;

        std::string customName;
        if (g_api.synchedGetString != nullptr) {
            const std::string* namePtr = g_api.synchedGetString(
                reinterpret_cast<const void*>(
                    reinterpret_cast<std::uintptr_t>(actor) + kActorSynchedDataOffset),
                kActorDataIdName);
            customName = sanitizeOwnerName(readEngineStdStringSafe(namePtr, 128));
        }

        const std::string fullLabel = composePetNameTag(customName, ownerLine);

        Color4f color{};
        if (const auto getColor = readVtableFn<GetNameTagColorFn>(actor, kActorVtableGetNameTagColor);
            getColor != nullptr) {
            color = getColor(actor);
        }

        NameTagVec tmpVec{};
        ebPetOwnerCallOrigExtractText(
            &tmpVec, dispatcher, font, renderCtx, actor, &fullLabel, origExtractText,
            camX, camY, camZ, alpha, color.r, color.g, color.b, color.a);

        if (tmpVec.begin != nullptr && tmpVec.end > tmpVec.begin) {
            const std::size_t byteSpan = static_cast<std::size_t>(tmpVec.end - tmpVec.begin);
            const std::size_t elemCount = byteSpan / kNameTagRenderObjectStride;
            if (elemCount > 0U) {
                g_api.nameTagVecAppend(
                    &outResult->vec, outResult->vec.end, tmpVec.begin, tmpVec.end, elemCount);
            }
        }
        if (tmpVec.begin != nullptr) {
            g_api.nameTagVecDestroy(&tmpVec);
        }
    }
}

} // extern "C"

#endif // defined(__aarch64__)

namespace evenbetter::petowner {

std::string sanitizeOwnerName(std::string_view rawName) {
    std::string cleaned;
    cleaned.reserve(rawName.size() < OwnerCache::kMaxNameBytes ? rawName.size() : OwnerCache::kMaxNameBytes);
    for (unsigned char ch : rawName) {
        if (ch < 0x20U || ch == 0x7fU) continue;
        if (cleaned.size() >= OwnerCache::kMaxNameBytes) break;
        cleaned.push_back(static_cast<char>(ch));
    }
    while (!cleaned.empty() && cleaned.front() == ' ') cleaned.erase(cleaned.begin());
    while (!cleaned.empty() && cleaned.back() == ' ') cleaned.pop_back();
    return cleaned;
}

std::string formatOwnerLine(std::string_view resolvedOwnerName) {
    std::string line;
    if (!resolvedOwnerName.empty()) {
        line.reserve(kOwnerPrefix.size() + kKnownNameColor.size() + resolvedOwnerName.size());
        line.append(kOwnerPrefix);
        line.append(kKnownNameColor);
        line.append(resolvedOwnerName);
    } else {
        line.reserve(kOwnerPrefix.size() + kUnknownOwnerSuffix.size());
        line.append(kOwnerPrefix);
        line.append(kUnknownOwnerSuffix);
    }
    return line;
}

std::string composePetNameTag(std::string_view existingText, std::string_view ownerLine) {
    while (!existingText.empty() &&
           (existingText.back() == '\n' || existingText.back() == '\r')) {
        existingText.remove_suffix(1);
    }
    if (existingText.empty()) return std::string(ownerLine);
    if (existingText.find(kOwnerPrefix) != std::string_view::npos) {
        return std::string(existingText);
    }
    std::string combined;
    combined.reserve(existingText.size() + 1U + ownerLine.size());
    combined.append(existingText);
    combined.push_back('\n');
    combined.append(ownerLine);
    return combined;
}

void setKnownOwnersPath(const std::filesystem::path& path) noexcept {
    {
        std::lock_guard<std::mutex> lock(g_pathMutex);
        g_knownOwnersPath = path;
    }
    g_ownerCache.loadFromFile(path);
}

void flushKnownOwners() noexcept {
    std::filesystem::path path;
    {
        std::lock_guard<std::mutex> lock(g_pathMutex);
        path = g_knownOwnersPath;
    }
    g_ownerCache.saveIfDirty(path);
}

bool installHooks(Diagnostics& diagnostics) noexcept {
#if !defined(__aarch64__)
    (void)diagnostics;
    return false;
#else
    std::lock_guard<std::mutex> lock(g_hookMutex);
    if (g_installed.load(std::memory_order_acquire)) return true;

    try {
        const auto base = exactEngineBase();
        const auto read = exactEngineRead();

        constexpr std::size_t kCount = sizeof(kSpecs) / sizeof(kSpecs[0]);
        std::array<std::uintptr_t, kCount> addrs{};
        std::vector<std::string> fallbackPatterns;
        std::vector<std::size_t> fallbackIndices;

        for (std::size_t i = 0; i < kCount; ++i) {
            if (base && read && matchesVerifiedSignature(base + kSpecs[i].rva, kSpecs[i].sig, read)) {
                addrs[i] = base + kSpecs[i].rva;
            } else {
                fallbackPatterns.emplace_back(kSpecs[i].sig);
                fallbackIndices.push_back(i);
            }
        }

        if (!fallbackPatterns.empty()) {
            const auto resolved = pl::memory::resolveSignatures(fallbackPatterns, kMinecraftModule);
            for (std::size_t idx : fallbackIndices) {
                const auto it = resolved.find(std::string(kSpecs[idx].sig));
                if (it != resolved.end()) addrs[idx] = it->second;
            }
        }

        for (std::size_t i = 0; i < kCount; ++i) {
            if (!addrs[i]) {
                diagnostics.record(Severity::Error, "PETOWNER_SIG_MISSING",
                    std::string("Pet Owner missing symbol: ") + kSpecs[i].label);
                return false;
            }
        }

        ResolvedApi api{};
        api.targetExtractNameTags = reinterpret_cast<pl::memory::FuncPtr>(addrs[0]);
        api.targetExtractText = reinterpret_cast<pl::memory::FuncPtr>(addrs[1]);
        api.actorIsTame = reinterpret_cast<ActorIsTameFn>(addrs[2]);
        api.synchedGetInt64 = reinterpret_cast<SynchedGetInt64Fn>(addrs[3]);
        api.synchedGetString = reinterpret_cast<SynchedGetStringFn>(addrs[4]);
        api.actorGetVehicle = reinterpret_cast<ActorGetVehicleFn>(addrs[5]);
        api.actorGetUniqueId = reinterpret_cast<ActorGetUniqueIdFn>(addrs[6]);
        api.fontHandleGetFont = reinterpret_cast<FontHandleGetFontFn>(addrs[7]);
        api.fontHandleDtor = reinterpret_cast<FontHandleDtorFn>(addrs[8]);
        api.nameTagVecAppend = reinterpret_cast<NameTagVecAppendFn>(addrs[9]);
        api.nameTagVecDestroy = reinterpret_cast<NameTagVecDestroyFn>(addrs[10]);

        g_api = api;

        pl::memory::HookHandle textHook(
            g_api.targetExtractText,
            reinterpret_cast<pl::memory::FuncPtr>(&ebPetOwnerExtractTextEntry),
            &g_origExtractText,
            pl::memory::HookPriority::Normal);
        if (!textHook.installed() || g_origExtractText == nullptr) {
            textHook.reset();
            g_origExtractText = nullptr;
            g_api = ResolvedApi{};
            diagnostics.record(Severity::Error, "PETOWNER_HOOK_FAILED",
                "Pet Owner failed hooking ActorRenderDispatcher::extractText.");
            return false;
        }

        pl::memory::HookHandle nameTagsHook(
            g_api.targetExtractNameTags,
            reinterpret_cast<pl::memory::FuncPtr>(&ebPetOwnerExtractNameTagsEntry),
            &g_origExtractNameTags,
            pl::memory::HookPriority::Normal);
        if (!nameTagsHook.installed() || g_origExtractNameTags == nullptr) {
            nameTagsHook.reset();
            textHook.reset();
            g_origExtractNameTags = nullptr;
            g_origExtractText = nullptr;
            g_api = ResolvedApi{};
            diagnostics.record(Severity::Error, "PETOWNER_HOOK_FAILED",
                "Pet Owner failed hooking LevelRendererPlayer::extractNameTags.");
            return false;
        }

        g_hookExtractText = std::move(textHook);
        g_hookExtractNameTags = std::move(nameTagsHook);
        g_installed.store(true, std::memory_order_release);
        diagnostics.record(Severity::Info, "PETOWNER_HOOKS_ATTACHED",
            "Pet Owner nametag hooks attached cleanly.");
        return true;
    } catch (...) {
        g_hookExtractNameTags.reset();
        g_hookExtractText.reset();
        g_origExtractNameTags = nullptr;
        g_origExtractText = nullptr;
        g_api = ResolvedApi{};
        diagnostics.record(Severity::Error, "PETOWNER_HOOK_EXCEPTION",
            "Pet Owner caught an exception while attaching hooks.");
        return false;
    }
#endif
}

void setEnabled(bool enabled) noexcept {
#if !defined(__aarch64__)
    (void)enabled;
#else
    g_effectiveEnabled.store(enabled, std::memory_order_release);
#endif
}

bool isInstalled() noexcept {
#if !defined(__aarch64__)
    return false;
#else
    return g_installed.load(std::memory_order_acquire);
#endif
}

} // namespace evenbetter::petowner
