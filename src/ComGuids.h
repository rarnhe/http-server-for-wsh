#pragma once

#include <windows.h>
#include <guiddef.h>
#include <atomic>

namespace wsh_http {

// {7A4C2E91-5B8D-4F13-9C24-6E8A1D3F5B02}
inline constexpr GUID CLSID_WshHttpServer = {
    0x7a4c2e91,
    0x5b8d,
    0x4f13,
    { 0x9c, 0x24, 0x6e, 0x8a, 0x1d, 0x3f, 0x5b, 0x02 }
};

inline constexpr wchar_t kProgId[] = L"WshHttpServer.Server";
inline constexpr wchar_t kClsidString[] = L"{7A4C2E91-5B8D-4F13-9C24-6E8A1D3F5B02}";
inline constexpr wchar_t kFriendlyName[] = L"WSH Minimal HTTP.sys Server";

extern std::atomic<long> g_dllRefCount;

inline void DllAddRef() noexcept {
    g_dllRefCount.fetch_add(1, std::memory_order_relaxed);
}

inline void DllRelease() noexcept {
    g_dllRefCount.fetch_sub(1, std::memory_order_acq_rel);
}

} // namespace wsh_http
