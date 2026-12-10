#pragma once

#include "HotbarBindings.hpp"
#include "NativeUiString.hpp"

namespace evenbetter {

struct NativeCountApi {
    using Find = std::uintptr_t (*)(const void*, const void*);
    using GetStack = const void* (*)(const void*, const void*, int);
    using EqualTags = bool (*)(const void*, const void*);
    using LockOwner = void* (*)(void*);
    using ReleaseOwner = void (*)(void*);
    std::uintptr_t base{};
    Find find{};
    GetStack stack{};
    EqualTags equalTags{};
    LockOwner lockOwner{};
    ReleaseOwner releaseOwner{};
    NativeBindingWriters writers;
};

struct NativeCountRequest {
    void* controller{};
    const void* collection{};
    std::uint32_t collectionHash{};
    int slot{-1};
    const void* binding{};
    std::uint32_t bindingHash{};
    const void* property{};
    void* output{};
};

struct NativeCountResult {
    std::uint32_t total{};
    bool written{};
};

NativeCountResult applyNativeCount(const NativeCountRequest&, const NativeCountApi&, NativeRead);

}
