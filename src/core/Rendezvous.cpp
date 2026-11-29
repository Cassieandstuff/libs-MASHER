#include "core/Rendezvous.h"

#ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#    define NOMINMAX
#endif
#include <Windows.h>

#include <cwchar>

namespace masher::core {

    const void* Claim(const wchar_t* name, const void* mine)
    {
        const HANDLE mapping = ::CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(void*), name);
        if (!mapping) return nullptr;
        auto* slot = static_cast<void* volatile*>(::MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(void*)));
        if (!slot) {
            ::CloseHandle(mapping);
            return nullptr;
        }
        /// @note A fresh mapping is zero-filled, so the first claimer sees null and wins.
        void* const was = ::InterlockedCompareExchangePointer(slot, const_cast<void*>(mine), nullptr);
        return was ? was : mine;
    }

    const wchar_t* Process()
    {
        static const auto name = [] {
            static wchar_t buf[64];
            std::swprintf(buf, 64, L"Local\\MASHER.Host.%lu", ::GetCurrentProcessId());
            return buf;
        }();
        return name;
    }

}  // namespace masher::core
