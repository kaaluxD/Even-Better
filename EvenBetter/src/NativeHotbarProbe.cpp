#include "NativeHotbarProbe.hpp"
#include "VerifiedSites.hpp"
#include "particleinteractions/ProbeLog.hpp"
#include "Core.hpp"
#include "ModuleRuntime.hpp"
#include "ExpandedFeatures.hpp"
#include "FastXPModule.hpp"
#include "QuickSwapModule.hpp"
#include "SwordAxeSwapModule.hpp"
#include "HotbarBindings.hpp"
#include "NativeUiString.hpp"
#include "NativeCounts.hpp"
#include "generated/NativeCountSites.hpp"
#if defined(__ANDROID__)
#include "CrosshairModule.hpp"
#include "PetOwnerModule.hpp"
#include "SmoothHudModule.hpp"
#include "VisibleBarriersModule.hpp"
#endif

#include <pl/memory/Hook.hpp>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <ctime>
#include <elf.h>
#include <link.h>
#include <limits>
#include <mutex>
#include <span>
#include <sys/uio.h>
#include <thread>
#include <unistd.h>

namespace evenbetter {
namespace {

constexpr std::uintptr_t BindingRva = 0x9d7ddc0;
constexpr std::uintptr_t TableRva = 0x13b656d0;
constexpr std::array<unsigned char, 20> BuildId{
    0xc4, 0x9c, 0xfa, 0x3e, 0x05, 0x86, 0x91, 0x04, 0xc8, 0x91,
    0x54, 0x06, 0xb8, 0x86, 0x59, 0x45, 0xb9, 0xd9, 0xc8, 0xa7
};
constexpr std::array<unsigned char, 48> BindingPrefix{
    0xff, 0xc3, 0x03, 0xd1, 0xfd, 0x7b, 0x0a, 0xa9, 0xfa, 0x67, 0x0b, 0xa9,
    0xf8, 0x5f, 0x0c, 0xa9, 0xf6, 0x57, 0x0d, 0xa9, 0xf4, 0x4f, 0x0e, 0xa9,
    0xfd, 0x83, 0x02, 0x91, 0x5a, 0xd0, 0x3b, 0xd5, 0xa9, 0x05, 0x85, 0x52,
    0xf3, 0x03, 0x07, 0xaa, 0x48, 0x17, 0x40, 0xf9, 0xe9, 0x27, 0xa3, 0x72
};

using Binding = bool (*)(void*, const void*, std::uint32_t, int, const void*,
                         std::uint32_t, const void*, void*);

struct Probe {
    std::mutex mutex;
    std::condition_variable wake;
    std::thread worker;
    std::atomic<bool> observing{};
    std::atomic<bool> resident{};
    std::atomic<bool> countsEnabled{};
    std::atomic<bool> countApiReady{};
    std::atomic<std::uint64_t> countWrites{};
    std::atomic<std::uint64_t> countErrors{};
    NativeCountApi countApi;
    std::atomic<std::uintptr_t> table{};
    std::atomic<std::uint64_t> quantityCalls{};
    std::atomic<std::uint64_t> visibilityCalls{};
    std::atomic<unsigned> slots{};
    std::atomic<unsigned> observations{};
    void* original{};
    bool stop{};
};

Probe& probe() {
    static Probe* value = new Probe;
    return *value;
}

struct PinnedRange {
    std::uintptr_t start{};
    std::uintptr_t end{};
};

std::array<PinnedRange, 8> g_pinnedRanges{};
std::atomic<std::size_t> g_pinnedRangeCount{0};

void publishPinnedImageRanges(const struct Image& image) noexcept;

std::uint64_t monotonicCoarseNs() noexcept {
    timespec ts{};
    clock_gettime(CLOCK_MONOTONIC_COARSE, &ts);
    return static_cast<std::uint64_t>(ts.tv_sec) * 1000000000ULL +
           static_cast<std::uint64_t>(ts.tv_nsec);
}

struct PageTlbEntry {
    std::uintptr_t page{1}; // 1 = sentinel invalid (never page-aligned)
    std::uint64_t validUntilNs{};
};

constexpr std::size_t kPageTlbSlots = 32; // power of two
constexpr std::uintptr_t kPageSize = 4096U;
constexpr std::uintptr_t kPageMask = ~(kPageSize - 1U);
constexpr std::uint64_t kPageTlbTtlNs = 4000000ULL; // 4 ms (< half a 120 Hz frame)

thread_local std::array<PageTlbEntry, kPageTlbSlots> g_tlsPageTlb{};

inline std::size_t pageTlbIndex(std::uintptr_t page) noexcept {
    return static_cast<std::size_t>(((page >> 12U) ^ (page >> 21U)) & (kPageTlbSlots - 1U));
}

bool copyReadable(void* output, std::uintptr_t source, std::size_t bytes) noexcept {
    if (!source || !bytes || bytes > 8192 || source > std::numeric_limits<std::uintptr_t>::max() - bytes)
        return false;

    // 1. O(1) zero-syscall fast path for pinned libminecraftpe.so segments (vtables, rodata, text).
    const std::size_t pinnedCount = g_pinnedRangeCount.load(std::memory_order_acquire);
    for (std::size_t i = 0; i < pinnedCount; ++i) {
        const auto& r = g_pinnedRanges[i];
        if (source >= r.start && source < r.end && bytes <= r.end - source) {
            std::memcpy(output, reinterpret_cast<const void*>(source), bytes);
            return true;
        }
    }

    // 2. Thread-local 4 KB page-residency micro-TLB for small/medium intra-frame heap reads.
    const std::uintptr_t firstPage = source & kPageMask;
    const std::uintptr_t lastPage = (source + bytes - 1U) & kPageMask;
    const std::uint64_t nowNs = monotonicCoarseNs();
    if (lastPage - firstPage <= kPageSize) {
        const auto& e0 = g_tlsPageTlb[pageTlbIndex(firstPage)];
        if (e0.page == firstPage && nowNs <= e0.validUntilNs) {
            if (firstPage == lastPage) {
                std::memcpy(output, reinterpret_cast<const void*>(source), bytes);
                return true;
            }
            const auto& e1 = g_tlsPageTlb[pageTlbIndex(lastPage)];
            if (e1.page == lastPage && nowNs <= e1.validUntilNs) {
                std::memcpy(output, reinterpret_cast<const void*>(source), bytes);
                return true;
            }
        }
    }

    static const pid_t kSelfPid = ::getpid();
    iovec local{output, bytes};
    iovec remote{reinterpret_cast<void*>(source), bytes};
    if (process_vm_readv(kSelfPid, &local, 1, &remote, 1, 0) != static_cast<ssize_t>(bytes))
        return false;

    const std::uint64_t expiry = nowNs + kPageTlbTtlNs;
    for (std::uintptr_t p = firstPage;; p += kPageSize) {
        auto& slot = g_tlsPageTlb[pageTlbIndex(p)];
        slot.page = p;
        slot.validUntilNs = expiry;
        if (p == lastPage) break;
    }
    return true;
}

bool bindingDetour(void* controller, const void* collection, std::uint32_t collectionHash,
                   int slot, const void* binding, std::uint32_t bindingHash,
                   const void* property, void* output) {
    auto& state = probe();
    const auto original = reinterpret_cast<Binding>(state.original);
    if (!original) return false;
    const bool handled = original(controller, collection, collectionHash, slot, binding, bindingHash, property, output);
    if (handled
        && (bindingHash == uiBindingHash("#inventory_stack_count")
            || bindingHash == uiBindingHash("#stack_count_visible"))
        && state.observing.load(std::memory_order_relaxed)
        && state.countsEnabled.load(std::memory_order_relaxed)
        && state.countApiReady.load(std::memory_order_acquire)) {
        try {
            const NativeCountRequest query{controller, collection, collectionHash, slot, binding, bindingHash, property, output};
            if (applyNativeCount(query, state.countApi, copyReadable).written)
                state.countWrites.fetch_add(1, std::memory_order_relaxed);
        } catch (...) {
            state.countErrors.fetch_add(1, std::memory_order_relaxed);
        }
    }
    if (state.observing.load(std::memory_order_relaxed)
        && collectionHash == uiBindingHash("hotbar_items") && slot >= 0 && slot < 9
        && (bindingHash == uiBindingHash("#inventory_stack_count")
            || bindingHash == uiBindingHash("#stack_count_visible"))) {
        const bool quantity = bindingHash == uiBindingHash("#inventory_stack_count");
        const unsigned observedBit = 1U << (static_cast<unsigned>(slot) + (quantity ? 0U : 9U));
        if ((state.observations.load(std::memory_order_relaxed) & observedBit) == 0) {
            std::uintptr_t table{};
            if (copyReadable(&table, reinterpret_cast<std::uintptr_t>(controller), sizeof(table))
                && table == state.table.load(std::memory_order_relaxed)) {
                const auto collectionName = readNativeUiString(reinterpret_cast<std::uintptr_t>(collection), copyReadable);
                const auto bindingName = readNativeUiString(reinterpret_cast<std::uintptr_t>(binding), copyReadable);
                const auto propertyName = readNativeUiString(reinterpret_cast<std::uintptr_t>(property), copyReadable);
                const std::string_view expectedBinding = quantity ? "#inventory_stack_count" : "#stack_count_visible";
                if (collectionName && collectionName->view() == "hotbar_items"
                    && bindingName && bindingName->view() == expectedBinding
                    && propertyName && !propertyName->view().empty()
                    && (state.observations.fetch_or(observedBit, std::memory_order_relaxed) & observedBit) == 0) {
                    if (quantity) state.quantityCalls.fetch_add(1, std::memory_order_relaxed);
                    else state.visibilityCalls.fetch_add(1, std::memory_order_relaxed);
                    state.slots.fetch_or(1U << static_cast<unsigned>(slot), std::memory_order_relaxed);
                }
            }
        }
    }
    return handled;
}

struct Image {
    std::uintptr_t base{};
    std::array<ElfW(Phdr), 32> headers{};
    std::size_t count{};
    unsigned matches{};
};

int findImage(dl_phdr_info* info, std::size_t, void* data) {
    if (!info->dlpi_name) return 0;
    const char* leaf = std::strrchr(info->dlpi_name, '/');
    leaf = leaf ? leaf + 1 : info->dlpi_name;
    if (std::strcmp(leaf, "libminecraftpe.so") != 0) return 0;
    auto& image = *static_cast<Image*>(data);
    ++image.matches;
    if (info->dlpi_phnum > image.headers.size()) return 0;
    image.base = info->dlpi_addr;
    image.count = info->dlpi_phnum;
    std::memcpy(image.headers.data(), info->dlpi_phdr, image.count * sizeof(ElfW(Phdr)));
    return 0;
}

void publishPinnedImageRanges(const Image& image) noexcept {
    if (g_pinnedRangeCount.load(std::memory_order_acquire) != 0) return;
    std::size_t outIdx = 0;
    for (std::size_t i = 0; i < image.count && outIdx < g_pinnedRanges.size(); ++i) {
        const auto& header = image.headers[i];
        if (header.p_type != PT_LOAD || (header.p_flags & PF_R) == 0 || header.p_memsz == 0)
            continue;
        const std::uintptr_t start = image.base + header.p_vaddr;
        const std::uintptr_t end = start + header.p_memsz;
        if (end > start) {
            g_pinnedRanges[outIdx++] = PinnedRange{start, end};
        }
    }
    g_pinnedRangeCount.store(outIdx, std::memory_order_release);
}

int hasCoInstalledHookMod(dl_phdr_info* info, std::size_t, void* data) {
    if (!info || !info->dlpi_name) return 0;
    const char* leaf = std::strrchr(info->dlpi_name, '/');
    leaf = leaf ? leaf + 1 : info->dlpi_name;
    // Detect BedrockTools or similar co-installed mods that hook shared sites on enable().
    if (std::strstr(leaf, "bedrocktools") || std::strstr(leaf, "BedrockTools")) {
        *static_cast<bool*>(data) = true;
        return 1;
    }
    return 0;
}

bool contains(const Image& image, std::uintptr_t rva, std::size_t bytes, unsigned flags) noexcept {
    if (rva > std::numeric_limits<std::uintptr_t>::max() - bytes
        || image.base > std::numeric_limits<std::uintptr_t>::max() - rva - bytes) return false;
    for (std::size_t i = 0; i < image.count; ++i) {
        const auto& header = image.headers[i];
        if (header.p_type == PT_LOAD && (header.p_flags & flags) == flags
            && rva >= header.p_vaddr && rva - header.p_vaddr <= header.p_memsz
            && bytes <= header.p_memsz - (rva - header.p_vaddr)) return true;
    }
    return false;
}

bool matchingBuildId(const Image& image) noexcept {
    unsigned matches{};
    for (std::size_t i = 0; i < image.count; ++i) {
        const auto& header = image.headers[i];
        if (header.p_type != PT_NOTE || header.p_memsz > 4096) continue;
        std::array<unsigned char, 4096> buffer{};
        if (!contains(image, header.p_vaddr, header.p_memsz, PF_R)
            || !copyReadable(buffer.data(), image.base + header.p_vaddr, header.p_memsz)) return false;
        std::size_t position{};
        while (position <= header.p_memsz && header.p_memsz - position >= 12) {
            std::array<std::uint32_t, 3> note{};
            std::memcpy(note.data(), buffer.data() + position, 12);
            const auto nameBytes = (static_cast<std::uint64_t>(note[0]) + 3U) & ~std::uint64_t{3};
            const auto descBytes = (static_cast<std::uint64_t>(note[1]) + 3U) & ~std::uint64_t{3};
            position += 12;
            if (nameBytes > header.p_memsz - position || descBytes > header.p_memsz - position - nameBytes) return false;
            if (note[2] == NT_GNU_BUILD_ID && note[0] == 4
                && std::memcmp(buffer.data() + position, "GNU", 4) == 0) {
                if (note[1] != BuildId.size()
                    || std::memcmp(buffer.data() + position + nameBytes, BuildId.data(), BuildId.size()) != 0) return false;
                ++matches;
            }
            position += static_cast<std::size_t>(nameBytes + descBytes);
        }
    }
    return matches == 1;
}

bool bindingReady(const Image& image) noexcept {
    if (image.matches != 1 || !matchingBuildId(image)
        || !contains(image, BindingRva, BindingPrefix.size(), PF_R | PF_X)
        || !contains(image, TableRva, 20 * sizeof(std::uintptr_t), PF_R)) return false;
    std::array<unsigned char, BindingPrefix.size()> prefix{};
    std::uintptr_t slot{};
    return copyReadable(prefix.data(), image.base + BindingRva, prefix.size())
        && prefix == BindingPrefix
        && copyReadable(&slot, image.base + TableRva + 19 * sizeof(slot), sizeof(slot))
        && slot == image.base + BindingRva;
}

bool install(const Image& image, Diagnostics& diagnostics) {
    if (image.matches != 1 || !matchingBuildId(image)
        || !contains(image, BindingRva, BindingPrefix.size(), PF_R | PF_X)
        || !contains(image, TableRva, 20 * sizeof(std::uintptr_t), PF_R)) {
        diagnostics.record(Severity::Error, "NATIVE_IMAGE_REJECTED", "HUD observer refused: target module/build ID/load ranges do not match the verified 1.26.70 image.");
        return false;
    }
    std::array<unsigned char, BindingPrefix.size()> prefix{};
    std::uintptr_t slot{};
    if (!copyReadable(prefix.data(), image.base + BindingRva, prefix.size()) || prefix != BindingPrefix
        || !copyReadable(&slot, image.base + TableRva + 19 * sizeof(slot), sizeof(slot))
        || slot != image.base + BindingRva) {
        diagnostics.record(Severity::Error, "NATIVE_SITE_REJECTED", "HUD observer refused: function bytes or relocated vtable slot differ. Existing patches were not overwritten.");
        return false;
    }
    for (const auto& site : countsites::All) {
        std::array<unsigned char, 96> actual{};
        if (!contains(image, site.rva, actual.size(), PF_R | PF_X)
            || !copyReadable(actual.data(), image.base + site.rva, actual.size()) || actual != site.prefix) {
            diagnostics.record(Severity::Error, "NATIVE_COUNT_SITE_REJECTED", "Count integration refused: native getter/tag/property-writer code differs from the verified engine.");
            return false;
        }
    }
    for (const auto& table : countsites::Tables) {
        std::uintptr_t target{};
        if (!contains(image, table.rva, (table.slot + 1) * sizeof(target), PF_R)
            || !copyReadable(&target, image.base + table.rva + table.slot * sizeof(target), sizeof(target))
            || target != image.base + table.target) {
            diagnostics.record(Severity::Error, "NATIVE_COUNT_TABLE_REJECTED", "Count integration refused: native receiver table differs from the verified engine.");
            return false;
        }
    }
    auto& state = probe();
    state.table.store(image.base + TableRva, std::memory_order_relaxed);
    const int result = pl::memory::hook(reinterpret_cast<void*>(slot),
        reinterpret_cast<void*>(&bindingDetour), &state.original);
    if (result != 0 || !state.original) {
        diagnostics.record(Severity::Error, "NATIVE_HOOK_FAILED", "Preloader rejected HUD observation hook or did not supply its original; vanilla path retained.");
        return false;
    }
    state.countApi = {image.base,
        reinterpret_cast<NativeCountApi::Find>(image.base + countsites::Find.rva),
        reinterpret_cast<NativeCountApi::GetStack>(image.base + countsites::GetStack.rva),
        reinterpret_cast<NativeCountApi::EqualTags>(image.base + countsites::EqualTags.rva),
        reinterpret_cast<NativeCountApi::LockOwner>(image.base + countsites::LockOwner.rva),
        reinterpret_cast<NativeCountApi::ReleaseOwner>(image.base + countsites::ReleaseOwner.rva),
        {reinterpret_cast<NativeBindingWriters::WriteText>(image.base + countsites::WriteText.rva),
         reinterpret_cast<NativeBindingWriters::WriteBool>(image.base + countsites::WriteBool.rva)}};
    state.countApiReady.store(true, std::memory_order_release);
    state.resident.store(true);
    diagnostics.record(Severity::Info, "NATIVE_HUD_ATTACHED", "Verified HUD collection callback attached. Smart counts can now sample the live HUD/main-36 inventory and replace native text/visibility properties when enabled; unknown data preserves vanilla.");
    return true;
}

#if defined(__ANDROID__)
bool installIntegratedModules(Diagnostics& diagnostics) {
    bool any = false;
    any = crosshair::installHooks(diagnostics) || any;
    any = smoothhud::installHooks(diagnostics) || any;
    any = visiblebarriers::installHooks(diagnostics) || any;
    any = petowner::installHooks(diagnostics) || any;
    return any;
}
#endif

void run(Diagnostics& diagnostics) {
    auto& state = probe();
    try {
        std::unique_lock lock(state.mutex);
        bool found{};
        unsigned attempts{};
        if (!state.resident.load()) {
            while (!state.stop && attempts++ < 2400) {
                Image image;
                dl_iterate_phdr(findImage, &image);
                if (image.matches) {
                    bool settled = bindingReady(image);
                    for (unsigned slice = 0; slice < 20 && !settled && !state.stop; ++slice) {
                        state.wake.wait_for(lock, std::chrono::milliseconds(250), [&] { return state.stop; });
                        if (state.stop) return;
                        image = {};
                        dl_iterate_phdr(findImage, &image);
                        settled = bindingReady(image);
                    }
                    if (state.stop) return;
                    image = {};
                    dl_iterate_phdr(findImage, &image);
#if defined(__ANDROID__)
                    const bool verifiedImage = image.matches == 1 && matchingBuildId(image);
                    if (verifiedImage) {
                        publishPinnedImageRanges(image);
                        setExactEngineImage(image.base, copyReadable);
                        setExpandedImage(image.base, copyReadable);
                    }
                    // Side-by-side ordering with BedrockTools: only perform the full 8 s
                    // trampoline poll when BedrockTools is actually loaded in the process.
                    {
                        const std::uintptr_t sharedSites[] = {
                            image.base + 0xa4d327c, // Actor::normalTick
                            image.base + 0x91f8be0, // ContainerScreenController::open
                            image.base + 0xf99eac8, // GameMode::useItemOn
                        };
                        bool coModLoaded = false;
                        dl_iterate_phdr(hasCoInstalledHookMod, &coModLoaded);
                        const int maxWaits = coModLoaded ? 32 : 1;
                        bool otherModFirst = false;
                        for (int wait = 0; wait < maxWaits && !otherModFirst && !state.stop; ++wait) {
                            for (auto site : sharedSites)
                                if (hookTrampolinePresent(site, copyReadable)) { otherModFirst = true; break; }
                            if (!otherModFirst && coModLoaded)
                                state.wake.wait_for(lock, std::chrono::milliseconds(250), [&] { return state.stop; });
                        }
                        if (state.stop) return;
                        diagnostics.record(Severity::Info, "COMPAT_INSTALL_ORDER",
                            otherModFirst
                                ? "Co-installed mod hooks detected on shared functions; EvenBetter hooks chained on top."
                                : "No co-installed mod hooks detected; EvenBetter hooks installed directly.");
                    }
                    found = installEvenBetterModuleHooks(diagnostics, verifiedImage) || found;
                    found = installExpandedHooks(diagnostics, verifiedImage) || found;
                    found = installFastXPHooks(diagnostics, verifiedImage, image.base, copyReadable) || found;
                    found = installQuickSwapHooks(diagnostics, verifiedImage, image.base, copyReadable) || found;
                    found = installSwordAxeHooks(diagnostics, verifiedImage, image.base, copyReadable) || found;
#endif
                    found = install(image, diagnostics) || found;
#if defined(__ANDROID__)
                    if (verifiedImage) {
                        found = installIntegratedModules(diagnostics) || found;
                    }
#endif
                    break;
                }
                state.wake.wait_for(lock, std::chrono::milliseconds(250), [&] { return state.stop; });
            }
            if (state.stop) return;
            if (!found) {
                if (attempts >= 2400) diagnostics.record(Severity::Error, "NATIVE_WAIT_TIMEOUT", "Timed out waiting for the target engine; no hook was installed.");
                return;
            }
        }
        state.observing.store(true);
        bool reportedText{}, reportedVisibility{}, reportedSlots{}, reportedCounts{}, reportedErrors{}, reportedModuleExceptions{};
        while (!state.stop) {
            if (!reportedCounts && state.countWrites.load(std::memory_order_relaxed)) {
                diagnostics.record(Severity::Info, "NATIVE_COUNTS_WRITTEN", "Applied a native exact-total hotbar property override from a fresh main-36 capture. Device appearance/performance still require testing.");
                reportedCounts = true;
            }
            if (!reportedModuleExceptions && takeEvenBetterModuleException()) {
                diagnostics.record(Severity::Error, "MODULE_HOOK_EXCEPTION", "A module hook contained an exception; original game calls were preserved.");
                reportedModuleExceptions = true;
            }
            if (!reportedErrors && state.countErrors.load(std::memory_order_relaxed)) {
                diagnostics.record(Severity::Error, "NATIVE_COUNTS_EXCEPTION", "Native count adapter raised an exception; original HUD handler was called first. No inventory transaction was issued.");
                reportedErrors = true;
            }
            if (!reportedText && state.quantityCalls.load(std::memory_order_relaxed)) {
                diagnostics.record(Severity::Info, "NATIVE_HUD_TEXT_LIVE", "Observed native hotbar quantity callback with validated HUD receiver, exact collection/binding names and readable output-property name. Original handler was preserved; enabled count integration performs its own fresh identity checks.");
                reportedText = true;
            }
            if (!reportedVisibility && state.visibilityCalls.load(std::memory_order_relaxed)) {
                diagnostics.record(Severity::Info, "NATIVE_HUD_VISIBILITY_LIVE", "Observed native hotbar visibility callback. Count integration respects the native hiding policy.");
                reportedVisibility = true;
            }
            if (!reportedSlots && state.slots.load(std::memory_order_relaxed) == 0x1ff) {
                diagnostics.record(Severity::Info, "NATIVE_HUD_NINE_SLOTS", "Native callbacks have been observed for all nine hotbar indices; this does not establish inventory identity or freshness.");
                reportedSlots = true;
            }
            state.wake.wait_for(lock, std::chrono::milliseconds(250), [&] { return state.stop; });
        }
    } catch (const std::exception& error) {
        state.observing.store(false);
        diagnostics.record(Severity::Error, "NATIVE_WORKER", error.what());
    } catch (...) {
        state.observing.store(false);
        diagnostics.record(Severity::Error, "NATIVE_WORKER", "Unknown observer failure; observation stopped.");
    }
}

}

void startNativeHotbarProbe(Diagnostics& diagnostics) {
    auto& state = probe();
    std::lock_guard lock(state.mutex);
    if (state.worker.joinable()) return;
    state.stop = false;
    state.quantityCalls.store(0);
    state.visibilityCalls.store(0);
    state.slots.store(0);
    state.observations.store(0);
    state.worker = std::thread([&diagnostics] { run(diagnostics); });
}

void stopNativeHotbarProbe() {
    auto& state = probe();
    state.observing.store(false);
    {
        std::lock_guard lock(state.mutex);
        state.stop = true;
    }
    state.wake.notify_all();
    if (state.worker.joinable()) state.worker.join();
#if defined(__ANDROID__)
    stopEvenBetterModuleHooks();
    petowner::flushKnownOwners();
#endif
    state.observing.store(false);
}

bool nativeHotbarProbeResident() noexcept {
#if defined(__ANDROID__)
    return probe().resident.load()
            || crosshair::isInstalled()
            || smoothhud::isInstalled()
            || visiblebarriers::isInstalled()
            || petowner::isInstalled()
            || evenBetterModuleHooksResident()
            || expandedHooksResident();
#else
    return probe().resident.load() || expandedHooksResident();
#endif
}

void setNativeCountsEnabled(bool enabled) noexcept { probe().countsEnabled.store(enabled); }

}
