#include "VisibleBarriersModule.hpp"

#include "Core.hpp"
#include "ExactEngineSites.hpp"
#include "VerifiedSites.hpp"

#include <pl/memory/Hook.hpp>
#include <pl/memory/Patch.hpp>
#include <pl/memory/Signature.hpp>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

extern "C" {

__attribute__((visibility("hidden"), used))
std::uint8_t gEbVbEffectiveActiveByte = 0u;

__attribute__((visibility("hidden"), used))
void* gEbVbOrigProducerTrampoline = nullptr;

__attribute__((visibility("hidden"), used))
void* gEbVbOrigAsyncTaskFn = nullptr;

#if defined(__aarch64__)
__attribute__((naked, visibility("hidden"), used))
void ebVbProducerMaskDetour() {
    __asm__ volatile(
        "adrp x9, gEbVbEffectiveActiveByte\n\t"
        "add x9, x9, :lo12:gEbVbEffectiveActiveByte\n\t"
        "ldarb w9, [x9]\n\t"
        "cbz w9, 1f\n\t"
        "orr w8, w8, #0x7\n\t"
        "1:\n\t"
        "adrp x9, gEbVbOrigProducerTrampoline\n\t"
        "ldr x9, [x9, :lo12:gEbVbOrigProducerTrampoline]\n\t"
        "br x9\n\t");
}
#else
void ebVbProducerMaskDetour() {}
#endif

using EbVbAsyncTaskRunFn = void (*)(void*);

__attribute__((visibility("hidden"), used))
void ebVbAsyncTaskRunDetour(void* taskSelf) noexcept {
    if (taskSelf != nullptr &&
        __atomic_load_n(&gEbVbEffectiveActiveByte, __ATOMIC_ACQUIRE) != 0u) {
        auto* maskPtr = reinterpret_cast<std::uint8_t*>(
            reinterpret_cast<std::uintptr_t>(taskSelf) + 0x40u);
        *maskPtr = static_cast<std::uint8_t>(*maskPtr | 0x07u);
    }

    auto orig = reinterpret_cast<EbVbAsyncTaskRunFn>(
        __atomic_load_n(&gEbVbOrigAsyncTaskFn, __ATOMIC_ACQUIRE));
    if (orig != nullptr) {
        orig(taskSelf);
    }
}

} // extern "C"

namespace evenbetter::visiblebarriers {

namespace {

#if defined(__aarch64__)

inline constexpr const char* kMinecraftModule = "libminecraftpe.so";

inline constexpr std::uintptr_t kRvaProducerPrimary = 0xad550e4U;
inline constexpr std::string_view kSigProducerPrimary =
    "E0 03 18 AA E8 4F 00 B9 ? ? ? ? 68 DA 45 B9 1F 00 08 6B 02 01 00 54 A0 02 41 F8 ? ? ? ? E1 03 00 AA A2 22 40 F9 63 DA 45 B9 E0 03 18 AA";

inline constexpr std::string_view kSigProducerAnchorFallback =
    "09 03 00 12 1F 00 00 72 08 03 00 33 19 11 89 1A 80 AE 44 F9 A1 83 01 D1 22 00 80 52 ? ? ? ? B8 26 40 F9 28 03 1E 32 1F 00 00 72 BA 7E 40 F9";
inline constexpr std::ptrdiff_t kProducerAnchorToSiteDelta = 0x34;

inline constexpr std::uintptr_t kRvaAsyncTaskHeadPrimary = 0xad8e8c8U;
inline constexpr std::string_view kSigAsyncTaskHeadPrimary =
    "FF 03 07 D1 FD 7B 18 A9 FC 5F 19 A9 F6 57 1A A9 F4 4F 1B A9 FD 03 06 91 57 D0 3B D5 ? ? ? ? 94 E2 0D 91 E8 16 40 F9 F3 03 00 AA E0 03 14 AA";

inline constexpr std::size_t kAsyncTaskMaskScanStartOffset = 0x200;
inline constexpr std::size_t kAsyncTaskMaskScanEndOffset = 0x340;

std::mutex g_hookMutex;
pl::memory::HookHandle g_producerHook;
pl::memory::HookHandle g_asyncFallbackHook;
std::atomic<bool> g_installed{false};

std::uint32_t readLe32(const std::uint8_t* ptr) noexcept {
    std::uint32_t value = 0;
    std::memcpy(&value, ptr, sizeof(value));
    return value;
}

bool isGlossJumpHeader(std::uint32_t w0, std::uint32_t w1) noexcept {
    if ((w0 & 0xFF000000u) == 0x58000000u && (w1 & 0xFFFFFC00u) == 0xD61F0000u &&
        (w0 & 0x1Fu) == ((w1 >> 5) & 0x1Fu)) {
        return true;
    }
    return (w0 & 0xFC000000u) == 0x14000000u;
}

bool verifyProducerSite(std::span<const std::uint8_t> window) noexcept {
    if (window.size() < 20u) return false;
    const std::uint32_t w0 = readLe32(window.data() + 0u);
    const std::uint32_t w1 = readLe32(window.data() + 4u);
    const std::uint32_t w2 = readLe32(window.data() + 8u);
    const std::uint32_t w3 = readLe32(window.data() + 12u);
    const std::uint32_t w4 = readLe32(window.data() + 16u);
    if ((w2 & 0xFC000000u) != 0x94000000u) return false;
    if (w0 == 0xAA1803E0u && (w1 & 0xFFC003FFu) == 0xB90003E8u &&
        w3 == 0xB945DA68u && w4 == 0x6B08001Fu) {
        return true;
    }
    return isGlossJumpHeader(w0, w1);
}

bool verifyAsyncTaskEntry(std::span<const std::uint8_t> fnBytes) noexcept {
    if (fnBytes.size() < kAsyncTaskMaskScanEndOffset) return false;
    bool hasGate = false;
    for (std::size_t off = kAsyncTaskMaskScanStartOffset; off + 8u <= kAsyncTaskMaskScanEndOffset; off += 4u) {
        const std::uint32_t i0 = readLe32(fnBytes.data() + off);
        const std::uint32_t i1 = readLe32(fnBytes.data() + off + 4u);
        if (i0 == 0x39410268u && (i1 & 0xFFF8001Fu) == 0x36000008u) {
            hasGate = true;
            break;
        }
    }
    if (!hasGate) return false;
    const std::uint32_t w0 = readLe32(fnBytes.data() + 0u);
    const std::uint32_t w1 = readLe32(fnBytes.data() + 4u);
    if (((w0 & 0xFF8003FFu) == 0xD10003FFu) && ((w1 & 0xFFC07FFFu) == 0xA9007BFDu)) {
        return true;
    }
    return isGlossJumpHeader(w0, w1);
}

bool tryInstallProducer(std::uintptr_t siteAddr) noexcept {
    const auto preBytes = pl::memory::readBytes(siteAddr, 20u);
    if (!verifyProducerSite(preBytes)) return false;

    void* origPtr = nullptr;
    pl::memory::HookHandle handle(
        reinterpret_cast<pl::memory::FuncPtr>(siteAddr),
        reinterpret_cast<pl::memory::FuncPtr>(&ebVbProducerMaskDetour),
        &origPtr,
        pl::memory::HookPriority::Normal);
    if (!handle.installed() || origPtr == nullptr) return false;

    __atomic_store_n(&gEbVbOrigProducerTrampoline, origPtr, __ATOMIC_RELEASE);
    const auto postBytes = pl::memory::readBytes(siteAddr, 8u);
    if (postBytes.size() < 8u || !isGlossJumpHeader(readLe32(postBytes.data()), readLe32(postBytes.data() + 4u))) {
        handle.reset();
        __atomic_store_n(&gEbVbOrigProducerTrampoline, nullptr, __ATOMIC_RELEASE);
        return false;
    }
    g_producerHook = std::move(handle);
    return true;
}

bool tryInstallAsyncFallback(std::uintptr_t entryAddr) noexcept {
    const auto fnBytes = pl::memory::readBytes(entryAddr, kAsyncTaskMaskScanEndOffset);
    if (!verifyAsyncTaskEntry(fnBytes)) return false;

    void* origPtr = nullptr;
    pl::memory::HookHandle handle(
        reinterpret_cast<pl::memory::FuncPtr>(entryAddr),
        reinterpret_cast<pl::memory::FuncPtr>(&ebVbAsyncTaskRunDetour),
        &origPtr,
        pl::memory::HookPriority::Normal);
    if (!handle.installed() || origPtr == nullptr) return false;

    __atomic_store_n(&gEbVbOrigAsyncTaskFn, origPtr, __ATOMIC_RELEASE);
    const auto postBytes = pl::memory::readBytes(entryAddr, 8u);
    if (postBytes.size() < 8u || !isGlossJumpHeader(readLe32(postBytes.data()), readLe32(postBytes.data() + 4u))) {
        handle.reset();
        __atomic_store_n(&gEbVbOrigAsyncTaskFn, nullptr, __ATOMIC_RELEASE);
        return false;
    }
    g_asyncFallbackHook = std::move(handle);
    return true;
}

#endif // defined(__aarch64__)

} // namespace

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

        std::uintptr_t primaryAddr = 0;
        if (base && read && matchesVerifiedSignature(base + kRvaProducerPrimary, kSigProducerPrimary, read)) {
            primaryAddr = base + kRvaProducerPrimary;
        } else {
            primaryAddr = pl::memory::resolveSignature(std::string(kSigProducerPrimary), kMinecraftModule);
        }

        if (primaryAddr && tryInstallProducer(primaryAddr)) {
            g_installed.store(true, std::memory_order_release);
            diagnostics.record(Severity::Info, "VISIBLEBARRIERS_HOOKS_ATTACHED",
                "Visible Barriers visibility mask producer hook attached.");
            return true;
        }

        const std::uintptr_t anchorAddr =
            pl::memory::resolveSignature(std::string(kSigProducerAnchorFallback), kMinecraftModule);
        if (anchorAddr && tryInstallProducer(static_cast<std::uintptr_t>(
                static_cast<std::ptrdiff_t>(anchorAddr) + kProducerAnchorToSiteDelta))) {
            g_installed.store(true, std::memory_order_release);
            diagnostics.record(Severity::Info, "VISIBLEBARRIERS_HOOKS_ATTACHED",
                "Visible Barriers anchor producer hook attached.");
            return true;
        }

        std::uintptr_t asyncAddr = 0;
        if (base && read && matchesVerifiedSignature(base + kRvaAsyncTaskHeadPrimary, kSigAsyncTaskHeadPrimary, read)) {
            asyncAddr = base + kRvaAsyncTaskHeadPrimary;
        } else {
            asyncAddr = pl::memory::resolveSignature(std::string(kSigAsyncTaskHeadPrimary), kMinecraftModule);
        }

        if (asyncAddr && tryInstallAsyncFallback(asyncAddr)) {
            g_installed.store(true, std::memory_order_release);
            diagnostics.record(Severity::Info, "VISIBLEBARRIERS_HOOKS_ATTACHED",
                "Visible Barriers async terrain fallback hook attached.");
            return true;
        }

        diagnostics.record(Severity::Error, "VISIBLEBARRIERS_SIG_MISSING",
            "Visible Barriers could not resolve a verified terrain visibility hook site.");
        return false;
    } catch (...) {
        g_producerHook.reset();
        g_asyncFallbackHook.reset();
        diagnostics.record(Severity::Error, "VISIBLEBARRIERS_HOOK_EXCEPTION",
            "Visible Barriers caught an exception while attaching hooks.");
        return false;
    }
#endif
}

void setEnabled(bool enabled) noexcept {
    __atomic_store_n(
        &gEbVbEffectiveActiveByte,
        static_cast<std::uint8_t>(enabled ? 1u : 0u),
        __ATOMIC_RELEASE);
}

bool isInstalled() noexcept {
#if !defined(__aarch64__)
    return false;
#else
    return g_installed.load(std::memory_order_acquire);
#endif
}

} // namespace evenbetter::visiblebarriers
