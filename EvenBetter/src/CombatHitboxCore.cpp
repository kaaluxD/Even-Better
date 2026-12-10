#include <pl/Mod.hpp>
#include <pl/ModMenu.hpp>
#include <pl/memory/Hook.hpp>

#include <android/log.h>
#include <dlfcn.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "ModuleRuntime.hpp"
#include "ExpandedFeatures.hpp"
#include "Core.hpp"
#include "ExactEngineSites.hpp"
#include "VerifiedSites.hpp"

namespace evenbetter::combat {
namespace {

constexpr const char* kLogTag = "CombatHitbox";
constexpr std::size_t kRuntimeLogCap = 64 * 1024;

struct Vec2 {
    float x;
    float y;
};

struct Vec3 {
    float x;
    float y;
    float z;
};

struct AABB {
    Vec3 min;
    Vec3 max;
};

struct DistanceSortedActor {
    void* actor;
    float distance;
    float padding;
};

struct ActorVec {
    DistanceSortedActor* begin;
    DistanceSortedActor* end;
    DistanceSortedActor* cap;
};

static_assert(sizeof(DistanceSortedActor) == 16);
static_assert(sizeof(ActorVec) == 24);

struct HashedString {
    std::uint64_t hash;
    std::string value;
    std::uint64_t variantIndex{0};
    mutable const HashedString* lastMatch;

    HashedString() : hash(0), value(), variantIndex(0), lastMatch(nullptr) {}

    explicit HashedString(const char* text) : variantIndex(0), lastMatch(nullptr) {
        value = text ? text : "";
        hash = computeHash(value);
    }

private:
    static std::uint64_t computeHash(const std::string& text) {
        if (text.empty()) return 0;
        constexpr std::uint64_t offset = 0xcbf29ce484222325ull;
        constexpr std::uint64_t prime = 0x100000001b3ull;
        std::uint64_t result = offset;
        for (char character : text) {
            result = static_cast<std::uint64_t>(static_cast<unsigned char>(character)) ^ (prime * result);
        }
        return result;
    }
};

struct MaterialPtr {
    void* sharedPtrData[2]{nullptr, nullptr};

    MaterialPtr() = default;
    MaterialPtr(const MaterialPtr&) = delete;
    MaterialPtr& operator=(const MaterialPtr&) = delete;

    MaterialPtr(MaterialPtr&& other) noexcept
        : sharedPtrData{other.sharedPtrData[0], other.sharedPtrData[1]} {
        other.sharedPtrData[0] = nullptr;
        other.sharedPtrData[1] = nullptr;
    }

    MaterialPtr& operator=(MaterialPtr&& other) noexcept {
        if (this != &other) {
            sharedPtrData[0] = other.sharedPtrData[0];
            sharedPtrData[1] = other.sharedPtrData[1];
            other.sharedPtrData[0] = nullptr;
            other.sharedPtrData[1] = nullptr;
        }
        return *this;
    }

    ~MaterialPtr() {}

    explicit operator bool() const {
        return sharedPtrData[0] != nullptr;
    }
};

using TessellatorBeginFn = void (*)(void*, void*, int, int, int);
using TessellatorColorFn = void (*)(void*, float, float, float, float);
using TessellatorVertexFn = void (*)(void*, float, float, float);
using RenderMeshFn = void (*)(void*, void*, void*, char*);
using LevelGetHitResultFn = void* (*)(void*);
using HitResultGetEntityFn = void* (*)(void*);
using ActorQueryFn = bool (*)(void*);
using FetchNearbyFn = ActorVec (*)(void*, void*, int);
using EngineOperatorDeleteFn = void (*)(void*) noexcept;

constexpr std::uintptr_t kEngineOperatorDeleteRva = 0x137b4280ULL;
constexpr std::uintptr_t kLocalPlayerVtableRva = 0x13ba10b8ULL;

std::atomic<bool> g_enabled{true};
std::atomic<bool> g_configuredEnabled{true};
std::atomic<std::uint32_t> g_hitboxColor{0xffffffffu};
std::atomic<std::uint32_t> g_targetColor{0xffff0000u};
std::atomic<int> g_lineWidth{2};
std::atomic<int> g_hitboxOffset{5};
TessellatorBeginFn g_tessellatorBegin = nullptr;
TessellatorColorFn g_tessellatorColor = nullptr;
TessellatorVertexFn g_tessellatorVertex = nullptr;
RenderMeshFn g_renderMesh = nullptr;
HitResultGetEntityFn g_hitResultGetEntity = nullptr;
ActorQueryFn g_actorIsPlayer = nullptr;
ActorQueryFn g_actorIsInvisible = nullptr;
FetchNearbyFn g_fetchNearby = nullptr;
EngineOperatorDeleteFn g_engineOperatorDelete = nullptr;
std::uintptr_t g_engineBase = 0;
ExpandedRead g_engineRead = nullptr;
MaterialPtr g_selectionMaterial;
uintptr_t g_renderMaterialGroup = 0;
std::atomic<float> g_playerPosX{0.0f};
std::atomic<float> g_playerPosY{0.0f};
std::atomic<float> g_playerPosZ{0.0f};
std::atomic<void*> g_localPlayerPtr{nullptr};

struct ActorVecGuard {
    const ActorVec& vec;
    explicit ActorVecGuard(const ActorVec& v) noexcept : vec(v) {}
    ~ActorVecGuard() noexcept {
        if (vec.begin && g_engineOperatorDelete) {
            g_engineOperatorDelete(vec.begin);
        }
    }
    ActorVecGuard(const ActorVecGuard&) = delete;
    ActorVecGuard& operator=(const ActorVecGuard&) = delete;
};
std::string g_runtimeErrorPath;
std::atomic<unsigned int> g_diagnosticFlags{0};
std::mutex g_runtimeMutex;

constexpr bool kShowEntities = true;
constexpr bool kShowPlayers = true;
constexpr bool kShowSelf = false;
constexpr bool kShowEyeLine = true;
constexpr bool kShowLookLine = true;
constexpr float kLookLineLength = 2.0f;
constexpr std::uint32_t kEyeLineColor = 0xffff0000u;
constexpr std::uint32_t kLookLineColor = 0xff0000ffu;

enum DiagnosticBit : unsigned int {
    dTickArrival = 1u << 0,
    dRenderArrival = 1u << 1,
    dRenderDisabled = 1u << 2,
    dLocalPlayer = 1u << 3,
    dRenderFunctions = 1u << 4,
    dScreenContext = 1u << 5,
    dTessellator = 1u << 6,
    dPlayerRenderer = 1u << 7,
    dColorHolder = 1u << 8,
    dRenderContext = 1u << 9,
    dActorQuery = 1u << 10,
    dMeshSubmission = 1u << 11,
};

bool firstDiagnostic(unsigned int bit) noexcept {
    return (g_diagnosticFlags.fetch_or(bit, std::memory_order_acq_rel) & bit) == 0;
}

void runtimeLog(const char* message) noexcept {
    if (!message) return;
    __android_log_print(ANDROID_LOG_INFO, kLogTag, "%s", message);
    try {
        std::lock_guard lock(g_runtimeMutex);
        if (g_runtimeErrorPath.empty()) return;
        namespace fs = std::filesystem;
        const fs::path path(g_runtimeErrorPath);
        std::error_code error;
        fs::create_directories(path.parent_path(), error);
        if (error) return;
        const auto size = fs::file_size(path, error);
        if (!error && size >= kRuntimeLogCap) return;
        std::ofstream stream(path, std::ios::app);
        if (!stream) return;
        stream << message << '\n';
        stream.flush();
    } catch (...) {
    }
}

void runtimeLogf(const char* format, ...) noexcept {
    if (!format) return;
    char buffer[768];
    va_list arguments;
    va_start(arguments, format);
    std::vsnprintf(buffer, sizeof(buffer), format, arguments);
    va_end(arguments);
    runtimeLog(buffer);
}

void resetRuntimeLog() noexcept {
    try {
        std::lock_guard lock(g_runtimeMutex);
        if (g_runtimeErrorPath.empty()) return;
        namespace fs = std::filesystem;
        const fs::path path(g_runtimeErrorPath);
        std::error_code error;
        fs::create_directories(path.parent_path(), error);
        if (error) return;
        std::ofstream stream(path, std::ios::trunc);
        if (!stream) return;
        stream << "Combat Hitbox runtime diagnostics\n";
        stream.flush();
    } catch (...) {
    }
}

uintptr_t resolveADRP(std::uint32_t* instructions, std::size_t count, std::uint32_t targetRegister) {
    for (std::size_t i = 0; i < count; ++i) {
        const std::uint32_t instruction = instructions[i];
        if ((instruction & 0x1f) != targetRegister) continue;
        if ((instruction & 0x9f000000) == 0x90000000) {
            const uintptr_t page = (reinterpret_cast<uintptr_t>(&instructions[i]) & ~0xfffull) +
                    ((static_cast<std::int64_t>(static_cast<std::uint64_t>(
                              ((instruction >> 3) & 0x1ffffc) | ((instruction >> 29) & 3)) << 43)) >> 31);
            for (std::size_t j = i + 1; j < count; ++j) {
                const std::uint32_t add = instructions[j];
                if ((add & 0xff000000) == 0x91000000 &&
                    ((add >> 5) & 0x1f) == targetRegister && (add & 0x1f) == targetRegister) {
                    std::uint32_t immediate = (add >> 10) & 0xfff;
                    if (add & 0x400000) immediate <<= 12;
                    return page + immediate;
                }
                if ((add & 0x1f) == targetRegister) break;
            }
        }
        if ((instruction & 0x9f000000) == 0x10000000) {
            const std::int64_t immediate = static_cast<std::int64_t>(static_cast<std::uint64_t>(
                    ((instruction >> 3) & 0x1ffffc) | (instruction >> 29)) << 43) >> 43;
            return reinterpret_cast<uintptr_t>(&instructions[i]) + immediate;
        }
    }
    return 0;
}

MaterialPtr getMaterial(const char* name) {
    if (!g_renderMaterialGroup) return {};
    HashedString hashed(name);
    void** vtable = *reinterpret_cast<void***>(g_renderMaterialGroup);
    if (!vtable || !vtable[2]) return {};
    using GetMaterialFn = MaterialPtr (*)(void*, const HashedString*);
    return reinterpret_cast<GetMaterialFn>(vtable[2])(
            reinterpret_cast<void*>(g_renderMaterialGroup), &hashed);
}

void ensureMaterials() {
    if (g_selectionMaterial) return;
    if (!g_renderMaterialGroup) return;
    if (!g_selectionMaterial) g_selectionMaterial = getMaterial("selection_box");
}

AABB getActorAABB(void* actor) {
    AABB aabb{{0, 0, 0}, {0, 0, 0}};
    const uintptr_t actorAddress = reinterpret_cast<uintptr_t>(actor);
    const uintptr_t builtInPtr = *reinterpret_cast<uintptr_t*>(actorAddress + 0x230);
    if (builtInPtr) {
        const uintptr_t aabbComponentPtr = *reinterpret_cast<uintptr_t*>(actorAddress + 0x238);
        if (aabbComponentPtr) aabb = *reinterpret_cast<AABB*>(aabbComponentPtr);
    }
    return aabb;
}

Vec2 getActorRotation(void* actor) {
    Vec2 rotation{0.0f, 0.0f};
    const uintptr_t rotationComponent = *reinterpret_cast<uintptr_t*>(
            reinterpret_cast<uintptr_t>(actor) + 0x240);
    if (rotationComponent) rotation = *reinterpret_cast<Vec2*>(rotationComponent);
    return rotation;
}

void hitboxTickCallback(void* actor) {
    if (!g_enabled.load(std::memory_order_acquire)) return;
    g_localPlayerPtr.store(actor, std::memory_order_release);
    const uintptr_t stateVector = *reinterpret_cast<uintptr_t*>(
            reinterpret_cast<uintptr_t>(actor) + 0x230);
    if (stateVector) {
        const Vec3 pos = *reinterpret_cast<Vec3*>(stateVector);
        g_playerPosX.store(pos.x, std::memory_order_relaxed);
        g_playerPosY.store(pos.y, std::memory_order_relaxed);
        g_playerPosZ.store(pos.z, std::memory_order_relaxed);
    }
}

void tickCallback(void* actor) {
    hitboxTickCallback(actor);
    if (firstDiagnostic(dTickArrival)) {
        runtimeLogf("hook: first NormalTick arrival actor=%p position=(%.2f,%.2f,%.2f)",
                    actor,
                    g_playerPosX.load(std::memory_order_relaxed),
                    g_playerPosY.load(std::memory_order_relaxed),
                    g_playerPosZ.load(std::memory_order_relaxed));
    }
}

void renderCallback(void* levelRenderer, void* screenContext, void* parameters) {
    static_cast<void>(parameters);
    if (firstDiagnostic(dRenderArrival)) {
        runtimeLogf("hook: first RenderLevel arrival levelRenderer=%p screenContext=%p",
                    levelRenderer, screenContext);
    }
    if (!g_enabled.load(std::memory_order_acquire)) {
        if (firstDiagnostic(dRenderDisabled)) runtimeLog("render: module disabled");
        return;
    }
    void* const localPlayer = g_localPlayerPtr.load(std::memory_order_acquire);
    if (!localPlayer) {
        if (firstDiagnostic(dLocalPlayer)) runtimeLog("render: waiting for local player");
        return;
    }
    if (!g_tessellatorBegin || !g_tessellatorColor || !g_tessellatorVertex || !g_renderMesh) {
        if (firstDiagnostic(dRenderFunctions)) runtimeLog("ERROR render: core functions unavailable");
        return;
    }
    if (!screenContext || reinterpret_cast<uintptr_t>(screenContext) < 0x1000) {
        if (firstDiagnostic(dScreenContext)) runtimeLog("ERROR render: invalid ScreenContext");
        return;
    }

    const uintptr_t tessellatorPtr = *reinterpret_cast<uintptr_t*>(
            reinterpret_cast<uintptr_t>(screenContext) + 0xb0);
    if (!tessellatorPtr || tessellatorPtr < 0x1000) {
        if (firstDiagnostic(dTessellator)) runtimeLog("ERROR render: invalid tessellator");
        return;
    }
    void* tessellator = reinterpret_cast<void*>(tessellatorPtr);

    const uintptr_t playerRendererPtr = *reinterpret_cast<uintptr_t*>(
            reinterpret_cast<uintptr_t>(levelRenderer) + 0x440);
    if (!playerRendererPtr || playerRendererPtr < 0x1000) {
        if (firstDiagnostic(dPlayerRenderer)) runtimeLog("ERROR render: invalid LevelRendererPlayer");
        return;
    }

    // Validate localPlayer is still live in the active Level before dereferencing
    const uintptr_t renderLevelPtr = *reinterpret_cast<uintptr_t*>(playerRendererPtr + 0x1140);
    if (!renderLevelPtr || renderLevelPtr < 0x1000) {
        return;
    }
    if (g_engineBase && g_engineRead) {
        const auto lpAddr = reinterpret_cast<std::uintptr_t>(localPlayer);
        std::uintptr_t lpVtable{};
        std::uintptr_t lpLevel{};
        if (lpAddr < 0x1000 ||
            !g_engineRead(&lpVtable, lpAddr, sizeof(lpVtable)) ||
            lpVtable != g_engineBase + kLocalPlayerVtableRva ||
            !g_engineRead(&lpLevel, lpAddr + 0x1f0, sizeof(lpLevel)) ||
            lpLevel != renderLevelPtr) {
            return;
        }
    }

    const float camX = *reinterpret_cast<float*>(playerRendererPtr + 0x61c);
    const float camY = *reinterpret_cast<float*>(playerRendererPtr + 0x620);
    const float camZ = *reinterpret_cast<float*>(playerRendererPtr + 0x624);

    ensureMaterials();
    void* material = g_selectionMaterial ? static_cast<void*>(&g_selectionMaterial)
                                         : reinterpret_cast<void*>(playerRendererPtr + 0x1088);

    const uintptr_t colorHolderPtr = *reinterpret_cast<uintptr_t*>(
            reinterpret_cast<uintptr_t>(screenContext) + 0x30);
    if (!colorHolderPtr || colorHolderPtr < 0x1000) {
        if (firstDiagnostic(dColorHolder)) runtimeLog("ERROR render: invalid color holder");
        return;
    }
    float* colorHolder = reinterpret_cast<float*>(colorHolderPtr);
    float savedColor[4]{colorHolder[0], colorHolder[1], colorHolder[2], colorHolder[3]};
    colorHolder[0] = 1.0f;
    colorHolder[1] = 1.0f;
    colorHolder[2] = 1.0f;
    colorHolder[3] = 1.0f;

    const std::uint32_t normalColor = g_hitboxColor.load(std::memory_order_acquire);
    const std::uint32_t targetColor = g_targetColor.load(std::memory_order_acquire);
    const int lineWidth = std::clamp(g_lineWidth.load(std::memory_order_acquire), 1, 4);
    const float hitboxOffset =
            std::clamp(g_hitboxOffset.load(std::memory_order_acquire), -10, 30) * 0.01f;
    if (firstDiagnostic(dRenderContext)) {
        runtimeLogf("render: context local=%p tessellator=%p material=%p group=%p camera=(%.2f,%.2f,%.2f)",
                    localPlayer, tessellator, material,
                    reinterpret_cast<void*>(g_renderMaterialGroup), camX, camY, camZ);
    }

    auto drawLines = [&](const std::vector<std::pair<Vec3, Vec3>>& lines, std::uint32_t color,
                         int thickness = 1) {
        if (lines.empty()) return;
        const int strands = std::clamp(thickness, 1, 4);
        thread_local std::vector<std::pair<Vec3, Vec3>> t_expanded;
        const std::vector<std::pair<Vec3, Vec3>>* submitted = &lines;
        if (strands > 1) {
            t_expanded.clear();
            t_expanded.reserve(lines.size() * static_cast<std::size_t>(strands));
            const auto normalize = [](const Vec3& value, const Vec3& fallback) {
                const float length = std::sqrt(value.x * value.x + value.y * value.y +
                                               value.z * value.z);
                return length > 0.0001f
                        ? Vec3{value.x / length, value.y / length, value.z / length}
                        : fallback;
            };
            for (const auto& line : lines) {
                const Vec3 direction = normalize(
                        Vec3{line.second.x - line.first.x, line.second.y - line.first.y,
                             line.second.z - line.first.z},
                        Vec3{0.0f, 1.0f, 0.0f});
                const Vec3 midpoint{(line.first.x + line.second.x) * 0.5f,
                                    (line.first.y + line.second.y) * 0.5f,
                                    (line.first.z + line.second.z) * 0.5f};
                const Vec3 toCamera = normalize(
                        Vec3{camX - midpoint.x, camY - midpoint.y, camZ - midpoint.z},
                        Vec3{0.0f, 0.0f, 1.0f});
                const Vec3 perpendicular = normalize(
                        Vec3{direction.y * toCamera.z - direction.z * toCamera.y,
                             direction.z * toCamera.x - direction.x * toCamera.z,
                             direction.x * toCamera.y - direction.y * toCamera.x},
                        Vec3{1.0f, 0.0f, 0.0f});
                for (int i = 0; i < strands; ++i) {
                    const float offset = (i - (strands - 1) * 0.5f) * 0.0035f;
                    const Vec3 delta{perpendicular.x * offset, perpendicular.y * offset,
                                     perpendicular.z * offset};
                    t_expanded.push_back({
                            Vec3{line.first.x + delta.x, line.first.y + delta.y,
                                 line.first.z + delta.z},
                            Vec3{line.second.x + delta.x, line.second.y + delta.y,
                                 line.second.z + delta.z}});
                }
            }
            submitted = &t_expanded;
        }
        const float red = ((color >> 16) & 0xff) / 255.0f;
        const float green = ((color >> 8) & 0xff) / 255.0f;
        const float blue = (color & 0xff) / 255.0f;
        const float alpha = ((color >> 24) & 0xff) / 255.0f;
        constexpr std::size_t kMaxSegmentsPerBatch = 4096;
        char pad[0x58]{};
        for (std::size_t baseIdx = 0; baseIdx < submitted->size(); baseIdx += kMaxSegmentsPerBatch) {
            const std::size_t count = std::min(kMaxSegmentsPerBatch, submitted->size() - baseIdx);
            g_tessellatorBegin(tessellator, nullptr, 4, static_cast<int>(count * 2), 0);
            g_tessellatorColor(tessellator, red, green, blue, alpha);
            for (std::size_t k = 0; k < count; ++k) {
                const auto& line = (*submitted)[baseIdx + k];
                g_tessellatorVertex(tessellator, line.first.x - camX, line.first.y - camY, line.first.z - camZ);
                g_tessellatorVertex(tessellator, line.second.x - camX, line.second.y - camY, line.second.z - camZ);
            }
            g_renderMesh(screenContext, tessellator, material, pad);
        }
        if (firstDiagnostic(dMeshSubmission)) {
            runtimeLogf("render: first mesh submitted material=%p vertices=%zu",
                        material, submitted->size() * 2);
        }
    };

    thread_local std::vector<std::pair<Vec3, Vec3>> t_normalBoxLines;
    thread_local std::vector<std::pair<Vec3, Vec3>> t_targetBoxLines;
    thread_local std::vector<std::pair<Vec3, Vec3>> t_eyeLines;
    thread_local std::vector<std::pair<Vec3, Vec3>> t_lookLines;
    t_normalBoxLines.clear();
    t_targetBoxLines.clear();
    t_eyeLines.clear();
    t_lookLines.clear();

    auto appendBox = [&](std::vector<std::pair<Vec3, Vec3>>& out, const AABB& aabb) {
        const Vec3 mn{aabb.min.x - hitboxOffset, aabb.min.y - hitboxOffset,
                      aabb.min.z - hitboxOffset};
        const Vec3 mx{aabb.max.x + hitboxOffset, aabb.max.y + hitboxOffset,
                      aabb.max.z + hitboxOffset};
        out.push_back({Vec3{mn.x, mn.y, mn.z}, Vec3{mx.x, mn.y, mn.z}});
        out.push_back({Vec3{mx.x, mn.y, mn.z}, Vec3{mx.x, mn.y, mx.z}});
        out.push_back({Vec3{mx.x, mn.y, mx.z}, Vec3{mn.x, mn.y, mx.z}});
        out.push_back({Vec3{mn.x, mn.y, mx.z}, Vec3{mn.x, mn.y, mn.z}});
        out.push_back({Vec3{mn.x, mx.y, mn.z}, Vec3{mx.x, mx.y, mn.z}});
        out.push_back({Vec3{mx.x, mx.y, mn.z}, Vec3{mx.x, mx.y, mx.z}});
        out.push_back({Vec3{mx.x, mx.y, mx.z}, Vec3{mn.x, mx.y, mx.z}});
        out.push_back({Vec3{mn.x, mx.y, mx.z}, Vec3{mn.x, mx.y, mn.z}});
        out.push_back({Vec3{mn.x, mn.y, mn.z}, Vec3{mn.x, mx.y, mn.z}});
        out.push_back({Vec3{mx.x, mn.y, mn.z}, Vec3{mx.x, mx.y, mn.z}});
        out.push_back({Vec3{mx.x, mn.y, mx.z}, Vec3{mx.x, mx.y, mx.z}});
        out.push_back({Vec3{mn.x, mn.y, mx.z}, Vec3{mn.x, mx.y, mx.z}});
    };

    void* selectedEntity = nullptr;
    const uintptr_t levelPtr = renderLevelPtr;
    if (levelPtr && g_hitResultGetEntity) {
        void** levelVtable = *reinterpret_cast<void***>(levelPtr);
        if (levelVtable && levelVtable[0x150]) {
            void* hitResult = reinterpret_cast<LevelGetHitResultFn>(levelVtable[0x150])(
                    reinterpret_cast<void*>(levelPtr));
            if (hitResult &&
                *reinterpret_cast<int*>(reinterpret_cast<uintptr_t>(hitResult) + 0x18) == 1) {
                void* candidate = g_hitResultGetEntity(hitResult);
                if (candidate && candidate != localPlayer) {
                    selectedEntity = candidate;
                }
            }
        }
    }

    const Vec3 localPos{
        g_playerPosX.load(std::memory_order_relaxed),
        g_playerPosY.load(std::memory_order_relaxed),
        g_playerPosZ.load(std::memory_order_relaxed)};
    const float dx = camX - localPos.x;
    const float dy = camY - (localPos.y + 1.62f);
    const float dz = camZ - localPos.z;
    const bool thirdPerson = dx * dx + dy * dy + dz * dz > 0.05f;

    auto accumulateActor = [&](void* actor) {
        const AABB aabb = getActorAABB(actor);
        if (aabb.min.x == 0.0f && aabb.min.y == 0.0f && aabb.min.z == 0.0f &&
            aabb.max.x == 0.0f && aabb.max.y == 0.0f && aabb.max.z == 0.0f) {
            return;
        }
        appendBox(actor == selectedEntity ? t_targetBoxLines : t_normalBoxLines, aabb);

        const float entityHeight = aabb.max.y - aabb.min.y;
        const float eyeHeight = aabb.min.y + entityHeight * 0.85f;

        if (kShowEyeLine) {
            const float minX = aabb.min.x;
            const float maxX = aabb.max.x;
            const float minZ = aabb.min.z;
            const float maxZ = aabb.max.z;
            t_eyeLines.push_back({Vec3{minX, eyeHeight, minZ}, Vec3{maxX, eyeHeight, minZ}});
            t_eyeLines.push_back({Vec3{maxX, eyeHeight, minZ}, Vec3{maxX, eyeHeight, maxZ}});
            t_eyeLines.push_back({Vec3{maxX, eyeHeight, maxZ}, Vec3{minX, eyeHeight, maxZ}});
            t_eyeLines.push_back({Vec3{minX, eyeHeight, maxZ}, Vec3{minX, eyeHeight, minZ}});
        }

        if (kShowLookLine) {
            const Vec2 rotation = getActorRotation(actor);
            constexpr float degreesToRadians = 3.14159265f / 180.0f;
            const float yaw = rotation.y * degreesToRadians;
            const float pitch = rotation.x * degreesToRadians;
            const float cosPitch = std::cos(pitch);
            const float directionX = -std::sin(yaw) * cosPitch;
            const float directionY = -std::sin(pitch);
            const float directionZ = std::cos(yaw) * cosPitch;
            const float centerX = (aabb.min.x + aabb.max.x) * 0.5f;
            const float centerZ = (aabb.min.z + aabb.max.z) * 0.5f;
            const Vec3 start{centerX, eyeHeight, centerZ};
            const Vec3 end{start.x + directionX * kLookLineLength,
                           start.y + directionY * kLookLineLength,
                           start.z + directionZ * kLookLineLength};
            t_lookLines.push_back({start, end});
        }
    };

    if (kShowSelf && thirdPerson) accumulateActor(localPlayer);

    if (g_fetchNearby) {
        Vec3 extent{30.0f, 30.0f, 30.0f};
        const ActorVec actors = g_fetchNearby(localPlayer, &extent, 1);
        ActorVecGuard actorsGuard{actors};
        if (firstDiagnostic(dActorQuery)) {
            runtimeLogf("render: nearby query begin=%p end=%p", actors.begin, actors.end);
        }
        if (actors.begin && actors.end) {
            for (DistanceSortedActor* iterator = actors.begin; iterator < actors.end; ++iterator) {
                void* actor = iterator->actor;
                if (!actor || actor == localPlayer) continue;
                bool isPlayer = false;
                if (g_actorIsPlayer) isPlayer = g_actorIsPlayer(actor);
                if (isPlayer && !kShowPlayers) continue;
                if (!isPlayer && !kShowEntities) continue;
                if (g_actorIsInvisible && g_actorIsInvisible(actor)) continue;
                accumulateActor(actor);
            }
        }
    }

    drawLines(t_normalBoxLines, normalColor, lineWidth);
    drawLines(t_targetBoxLines, targetColor, lineWidth);
    drawLines(t_eyeLines, kEyeLineColor);
    drawLines(t_lookLines, kLookLineColor);

    colorHolder[0] = savedColor[0];
    colorHolder[1] = savedColor[1];
    colorHolder[2] = savedColor[2];
    colorHolder[3] = savedColor[3];
}

struct Settings {
    bool enabled = true;
    std::uint32_t hitboxColor = 0xffffffffu;
    std::uint32_t targetColor = 0xffff0000u;
    int lineWidth = 2;
    int hitboxOffset = 5;
};

using LocalSettings = Settings;

void applyRuntime(const LocalSettings& settings) {
    g_configuredEnabled.store(settings.enabled, std::memory_order_release);
    g_enabled.store(settings.enabled, std::memory_order_release);
    g_hitboxColor.store(settings.hitboxColor, std::memory_order_release);
    g_targetColor.store(settings.targetColor, std::memory_order_release);
    g_lineWidth.store(std::clamp(settings.lineWidth, 1, 4), std::memory_order_release);
    g_hitboxOffset.store(std::clamp(settings.hitboxOffset, -10, 30), std::memory_order_release);
}

struct Addresses {
    uintptr_t tick;
    uintptr_t renderLevel;
    uintptr_t tessellatorBegin;
    uintptr_t tessellatorColor;
    uintptr_t tessellatorVertex;
    uintptr_t renderMesh;
    uintptr_t actorIsPlayer;
    uintptr_t actorIsInvisible;
    uintptr_t fetchNearby;
    uintptr_t hitResultGetEntity;
    uintptr_t renderMaterialGroupCommon;
};

std::uintptr_t g_tickTarget{};
std::uintptr_t g_renderTarget{};

bool resolveAndBind() {
    Addresses addresses{};
    const auto base = exactEngineBase();
    const auto read = exactEngineRead();
    if (!base || !read) {
        runtimeLog("ERROR attach: exact engine image unavailable");
        return false;
    }
    const auto exact = [&](std::size_t index) -> std::uintptr_t {
        const auto& site = CombatExactSites[index];
        if (site.rva > std::numeric_limits<std::uintptr_t>::max() - base) return std::uintptr_t{};
        const auto address = base + site.rva;
        return matchesVerifiedSignature(address, site.signature, read) ? address : std::uintptr_t{};
    };
    addresses.tick = exact(0);
    addresses.renderLevel = exact(1);
    addresses.tessellatorBegin = exact(2);
    addresses.tessellatorColor = exact(3);
    addresses.tessellatorVertex = exact(4);
    addresses.renderMesh = exact(5);
    if (!addresses.renderMesh) addresses.renderMesh = exact(6);
    addresses.actorIsPlayer = exact(7);
    addresses.actorIsInvisible = exact(8);
    addresses.fetchNearby = exact(9);
    addresses.hitResultGetEntity = exact(10);
    addresses.renderMaterialGroupCommon = exact(11);
    if (!addresses.tick || !addresses.renderLevel || !addresses.tessellatorBegin
        || !addresses.tessellatorColor || !addresses.tessellatorVertex || !addresses.renderMesh
        || !addresses.actorIsPlayer || !addresses.actorIsInvisible || !addresses.fetchNearby
        || !addresses.hitResultGetEntity) {
        runtimeLog("ERROR attach: exact hitbox sites did not match");
        return false;
    }
    g_tessellatorBegin = reinterpret_cast<TessellatorBeginFn>(addresses.tessellatorBegin);
    g_tessellatorColor = reinterpret_cast<TessellatorColorFn>(addresses.tessellatorColor);
    g_tessellatorVertex = reinterpret_cast<TessellatorVertexFn>(addresses.tessellatorVertex);
    g_renderMesh = reinterpret_cast<RenderMeshFn>(addresses.renderMesh);
    g_actorIsPlayer = reinterpret_cast<ActorQueryFn>(addresses.actorIsPlayer);
    g_actorIsInvisible = reinterpret_cast<ActorQueryFn>(addresses.actorIsInvisible);
    g_fetchNearby = reinterpret_cast<FetchNearbyFn>(addresses.fetchNearby);
    g_hitResultGetEntity = reinterpret_cast<HitResultGetEntityFn>(addresses.hitResultGetEntity);
    g_engineBase = base;
    g_engineRead = read;
    g_engineOperatorDelete = reinterpret_cast<EngineOperatorDeleteFn>(base + kEngineOperatorDeleteRva);
    g_renderMaterialGroup = 0;
    if (addresses.renderMaterialGroupCommon) {
        const std::uintptr_t groupAddress = resolveADRP(
                reinterpret_cast<std::uint32_t*>(addresses.renderMaterialGroupCommon), 2, 0);
        if (groupAddress) g_renderMaterialGroup = groupAddress + 0x20;
    }
    g_tickTarget = addresses.tick;
    g_renderTarget = addresses.renderLevel;
    return true;
}

}


void setRuntimeLogPath(const std::filesystem::path& path) {
    try {
        {
            std::lock_guard lock(g_runtimeMutex);
            g_runtimeErrorPath = path.string();
        }
        resetRuntimeLog();
    } catch (...) {
    }
}

void applySettings(bool enabled, const evenbetter::CombatSettings& settings) {
    applyRuntime(LocalSettings{enabled, settings.hitboxColor, settings.targetColor,
                               settings.lineWidth, settings.hitboxOffset});
}

void setEnabled(bool enabled) {
    g_configuredEnabled.store(enabled, std::memory_order_release);
    g_enabled.store(enabled, std::memory_order_release);
}

void onTick(void* actor) { tickCallback(actor); }

void onRender(void* levelRenderer, void* screenContext, void* parameters) {
    renderCallback(levelRenderer, screenContext, parameters);
}

bool attach() { return resolveAndBind(); }

std::uintptr_t tickTarget() { return g_tickTarget; }
std::uintptr_t renderTarget() { return g_renderTarget; }

void clearRuntimeState() {
    g_localPlayerPtr.store(nullptr, std::memory_order_release);
    g_playerPosX.store(0.0f, std::memory_order_relaxed);
    g_playerPosY.store(0.0f, std::memory_order_relaxed);
    g_playerPosZ.store(0.0f, std::memory_order_relaxed);
    g_renderMaterialGroup = 0;
    g_selectionMaterial = MaterialPtr{};
    g_diagnosticFlags.store(0, std::memory_order_release);
}

std::size_t collectNearbyActors(void* localPlayer, float extent, void** actors,
                                float* distances, std::size_t capacity,
                                ExpandedRead read) noexcept {
    if (!actors || !distances || !capacity || !read) return 0;
    std::fill_n(actors, capacity, nullptr);
    std::fill_n(distances, capacity, 0.0f);
    if (!g_fetchNearby || !localPlayer || !std::isfinite(extent) || extent <= 0.0f)
        return 0;
    try {
        Vec3 bounds{extent, extent, extent};
        const ActorVec nearby = g_fetchNearby(localPlayer, &bounds, 1);
        ActorVecGuard nearbyGuard{nearby};
        if (!nearby.begin || !nearby.end || nearby.end < nearby.begin) return 0;
        const auto available = static_cast<std::size_t>(nearby.end - nearby.begin);
        const std::size_t count = std::min({capacity, available, std::size_t{1024}});
        std::size_t accepted{};
        for (std::size_t i = 0; i < count; ++i) {
            DistanceSortedActor entry{};
            const auto address = reinterpret_cast<std::uintptr_t>(nearby.begin + i);
            if (!read(&entry, address, sizeof(entry))) continue;
            const auto actor = reinterpret_cast<std::uintptr_t>(entry.actor);
            if (!actor || actor < 0x1000 || !std::isfinite(entry.distance)
                || entry.distance < 0.0f)
                continue;
            actors[accepted] = entry.actor;
            distances[accepted] = entry.distance;
            ++accepted;
            if (accepted >= capacity) break;
        }
        return accepted;
    } catch (...) {
        return 0;
    }
}

void drawWorldOverlay(void* levelRenderer, void* screenContext,
                      const evenbetter::WorldBeam* beams, std::size_t beamCount,
                      const evenbetter::WorldLine* lines, std::size_t lineCount,
                      evenbetter::ExpandedRead read) noexcept {
    if (!levelRenderer || !screenContext || !read || !g_tessellatorBegin
        || !g_tessellatorColor || !g_tessellatorVertex || !g_renderMesh) return;
    const auto lr = reinterpret_cast<std::uintptr_t>(levelRenderer);
    const auto sc = reinterpret_cast<std::uintptr_t>(screenContext);
    if (lr < 0x1000 || sc < 0x1000) return;
    beamCount = std::min<std::size_t>(beamCount, 64);
    lineCount = std::min<std::size_t>(lineCount, 128);
    if (!beamCount && !lineCount) return;
    if ((beamCount && !beams) || (lineCount && !lines)) return;

    auto readValue = [&](void* destination, std::uintptr_t address,
                         std::size_t size) noexcept {
        return address >= 0x1000 && read(destination, address, size);
    };

    std::uintptr_t tessellatorPtr{};
    if (!readValue(&tessellatorPtr, sc + 0xb0, sizeof(tessellatorPtr))
        || tessellatorPtr < 0x1000) return;
    void* tessellator = reinterpret_cast<void*>(tessellatorPtr);

    std::uintptr_t playerRendererPtr{};
    if (!readValue(&playerRendererPtr, lr + 0x440, sizeof(playerRendererPtr))
        || playerRendererPtr < 0x1000) return;

    float camera[3]{};
    for (std::size_t i = 0; i < 3; ++i) {
        if (!readValue(&camera[i], playerRendererPtr + 0x61c + i * sizeof(float),
                       sizeof(float))) return;
    }
    const float camX = camera[0];
    const float camY = camera[1];
    const float camZ = camera[2];
    if (!std::isfinite(camX) || !std::isfinite(camY) || !std::isfinite(camZ)) return;

    std::uintptr_t colorHolderPtr{};
    if (!readValue(&colorHolderPtr, sc + 0x30, sizeof(colorHolderPtr))
        || colorHolderPtr < 0x1000) return;
    float savedColor[4]{};
    if (!readValue(savedColor, colorHolderPtr, sizeof(savedColor))) return;
    float* colorHolder = reinterpret_cast<float*>(colorHolderPtr);

    ensureMaterials();
    void* material = g_selectionMaterial
            ? static_cast<void*>(&g_selectionMaterial)
            : reinterpret_cast<void*>(playerRendererPtr + 0x1088);
    if (!material) return;

    auto setColor = [&](std::uint32_t argb) noexcept {
        g_tessellatorColor(tessellator,
                           static_cast<float>((argb >> 16) & 0xffu) / 255.0f,
                           static_cast<float>((argb >> 8) & 0xffu) / 255.0f,
                           static_cast<float>(argb & 0xffu) / 255.0f,
                           static_cast<float>((argb >> 24) & 0xffu) / 255.0f);
    };
    auto submitMesh = [&]() noexcept {
        char pad[0x58];
        std::memset(pad, 0, sizeof(pad));
        g_renderMesh(screenContext, tessellator, material, pad);
    };

    struct ColorGuard {
        float* holder;
        float saved[4];
        ~ColorGuard() { std::memcpy(holder, saved, sizeof(saved)); }
    } guard{colorHolder, {savedColor[0], savedColor[1], savedColor[2], savedColor[3]}};
    colorHolder[0] = 1.0f;
    colorHolder[1] = 1.0f;
    colorHolder[2] = 1.0f;
    colorHolder[3] = 1.0f;

    for (std::size_t i = 0; i < beamCount; ++i) {
        const auto& beam = beams[i];
        if (!std::isfinite(beam.base.x) || !std::isfinite(beam.base.y)
            || !std::isfinite(beam.base.z) || !std::isfinite(beam.width)
            || !std::isfinite(beam.height) || ((beam.color >> 24) & 0xffu) == 0)
            continue;
        const float width = std::clamp(beam.width, 0.02f, 1.0f);
        const float height = std::clamp(beam.height, 0.1f, 8.0f);
        const float halfWidth = width * 0.5f;
        const float top = beam.base.y + height;
        const float centerY = beam.base.y + height * 0.5f;
        const float dx = camX - beam.base.x;
        const float dz = camZ - beam.base.z;
        const float horizontal = std::sqrt(dx * dx + dz * dz);
        float rx = 1.0f;
        float rz = 0.0f;
        if (horizontal > 0.0001f) {
            rx = dz / horizontal;
            rz = -dx / horizontal;
        }
        const float px = -rz;
        const float pz = rx;
        const Vec3 vertices[8]{
            {beam.base.x - rx * halfWidth, beam.base.y, beam.base.z - rz * halfWidth},
            {beam.base.x + rx * halfWidth, beam.base.y, beam.base.z + rz * halfWidth},
            {beam.base.x + rx * halfWidth, top, beam.base.z + rz * halfWidth},
            {beam.base.x - rx * halfWidth, top, beam.base.z - rz * halfWidth},
            {beam.base.x - px * halfWidth, beam.base.y, beam.base.z - pz * halfWidth},
            {beam.base.x + px * halfWidth, beam.base.y, beam.base.z + pz * halfWidth},
            {beam.base.x + px * halfWidth, top, beam.base.z + pz * halfWidth},
            {beam.base.x - px * halfWidth, top, beam.base.z - pz * halfWidth},
        };
        static_cast<void>(centerY);
        /* Layered glow: wide faint halo, mid glow, bright core. */
        const std::uint32_t baseAlpha = (beam.color >> 24) & 0xffu;
        auto glowColor = [&](float, float alphaScale) noexcept {
            const auto a = static_cast<std::uint32_t>(std::clamp(
                    static_cast<float>(baseAlpha) * alphaScale, 0.0f, 255.0f));
            return (a << 24) | (beam.color & 0x00ffffffu);
        };
        auto drawPass = [&](float widthScale, std::uint32_t color) noexcept {
            const float hw = halfWidth * widthScale;
            const Vec3 pass[8]{
                {beam.base.x - rx * hw, beam.base.y, beam.base.z - rz * hw},
                {beam.base.x + rx * hw, beam.base.y, beam.base.z + rz * hw},
                {beam.base.x + rx * hw, top, beam.base.z + rz * hw},
                {beam.base.x - rx * hw, top, beam.base.z - rz * hw},
                {beam.base.x - px * hw, beam.base.y, beam.base.z - pz * hw},
                {beam.base.x + px * hw, beam.base.y, beam.base.z + pz * hw},
                {beam.base.x + px * hw, top, beam.base.z + pz * hw},
                {beam.base.x - px * hw, top, beam.base.z - pz * hw},
            };
            g_tessellatorBegin(tessellator, nullptr, 1, 8, 0);
            for (std::size_t v = 0; v < 8; ++v) {
                /* Fade the top edge away so the beam has no sharp cap. */
                const bool topVertex = (v == 2 || v == 3 || v == 6 || v == 7);
                const std::uint32_t a = topVertex
                        ? static_cast<std::uint32_t>(
                                  static_cast<float>((color >> 24) & 0xffu) * 0.08f)
                        : ((color >> 24) & 0xffu);
                setColor((a << 24) | (color & 0x00ffffffu));
                g_tessellatorVertex(tessellator, pass[v].x - camX, pass[v].y - camY,
                                    pass[v].z - camZ);
            }
            submitMesh();
        };
        static_cast<void>(vertices);
        drawPass(2.2f, glowColor(2.2f, 0.14f));
        drawPass(1.45f, glowColor(1.45f, 0.28f));
        drawPass(1.0f, glowColor(1.0f, 1.0f));
    }

    for (std::size_t i = 0; i < lineCount; ++i) {
        const auto& line = lines[i];
        if (!std::isfinite(line.start.x) || !std::isfinite(line.start.y)
            || !std::isfinite(line.start.z) || !std::isfinite(line.end.x)
            || !std::isfinite(line.end.y) || !std::isfinite(line.end.z)
            || ((line.color >> 24) & 0xffu) == 0)
            continue;
        setColor(line.color);
        g_tessellatorBegin(tessellator, nullptr, 4, 2, 0);
        g_tessellatorVertex(tessellator, line.start.x - camX, line.start.y - camY,
                            line.start.z - camZ);
        g_tessellatorVertex(tessellator, line.end.x - camX, line.end.y - camY,
                            line.end.z - camZ);
        submitMesh();
    }
}

}
