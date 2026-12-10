#include "BedrockToolsBridge.hpp"

#include <atomic>
#include <cstddef>
#include <dlfcn.h>
#include <mutex>

namespace evenbetter::bedrocktools {
namespace {

struct ApiV1 {
    std::uint32_t abiVersion;
    std::uint32_t structSize;
    std::uintptr_t (*resolveSignature)(std::uint16_t id);
    void* (*clientInstance)();
    std::uint64_t (*subscribe)(std::uint32_t type, std::int32_t priority,
                               void (*callback)(std::uint32_t, void*, void*),
                               void* userData);
    void (*unsubscribe)(std::uint64_t subscription);
};

using GetApiFunction = const ApiV1* (*)(std::uint32_t version);

std::mutex g_probeMutex;
std::atomic<bool> g_present{false};
std::uintptr_t (*g_resolve)(std::uint16_t) = nullptr;

void probe() noexcept {
    if (g_present.load(std::memory_order_acquire)) return;
    std::lock_guard lock(g_probeMutex);
    if (g_present.load(std::memory_order_relaxed)) return;
    void* handle = dlopen("libBedrockTools.so", RTLD_NOW | RTLD_NOLOAD);
    if (!handle) return;
    auto getter = reinterpret_cast<GetApiFunction>(
        dlsym(handle, "BedrockTools_GetApi"));
    const ApiV1* api = getter ? getter(1) : nullptr;
    if (api && api->abiVersion == 1 && api->structSize >= sizeof(ApiV1)
        && api->resolveSignature) {
        g_resolve = api->resolveSignature;
        g_present.store(true, std::memory_order_release);
    }
}

}

bool present() noexcept {
    try {
        probe();
    } catch (...) {
        return false;
    }
    return g_present.load(std::memory_order_acquire);
}

std::uintptr_t resolveSignature(std::uint16_t signatureId) noexcept {
    if (!present() || !g_resolve) return 0;
    try {
        return g_resolve(signatureId);
    } catch (...) {
        return 0;
    }
}

}
