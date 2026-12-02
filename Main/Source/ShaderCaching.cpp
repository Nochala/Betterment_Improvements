#include "../Headers/ShaderCaching.h"
#include "../../Headers/Logger.h"
#include <windows.h>
#include <shlobj.h>
#include <algorithm>
#include <cstdio>
#include <exception>
#include <memory>
#include <string>
#include <string_view>

namespace Main::ShaderCaching
{
    namespace
    {
        constexpr DWORD shareMode = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
        constexpr DWORD settingsReadLimit = 16 * 1024;
        constexpr DWORD cacheReadChunk = 64 * 1024;

        HANDLE OpenReadOnly(const std::wstring& path)
        {
            return CreateFileW(path.c_str(), GENERIC_READ, shareMode, nullptr, OPEN_EXISTING,
                FILE_ATTRIBUTE_NORMAL, nullptr);
        }

        std::wstring GetSettingsFolder()
        {
            wchar_t documents[MAX_PATH];
            if (FAILED(SHGetFolderPathW(nullptr, CSIDL_PERSONAL, nullptr, SHGFP_TYPE_CURRENT, documents)))
                return {};
            return std::wstring(documents) + L"\\Rockstar Games\\Red Dead Redemption 2\\Settings\\";
        }

        std::string_view ReadGraphicsApi(const std::wstring& path, char* buffer)
        {
            HANDLE file = OpenReadOnly(path);
            if (file == INVALID_HANDLE_VALUE)
                return {};

            DWORD bytesRead = 0;
            const BOOL read = ReadFile(file, buffer, settingsReadLimit, &bytesRead, nullptr);
            CloseHandle(file);
            if (!read || bytesRead == settingsReadLimit)
                return {};

            const std::string_view xml(buffer, bytesRead);
            const auto advanced = xml.find("<advancedGraphics>");
            const auto advancedEnd = xml.find("</advancedGraphics>", advanced);
            if (advancedEnd == std::string_view::npos)
                return {};

            const auto settings = xml.substr(advanced, advancedEnd - advanced);
            const auto tag = settings.find("<API>");
            if (tag == std::string_view::npos)
                return {};

            const auto start = tag + 5;
            const auto end = settings.find("</API>", start);
            if (end == std::string_view::npos)
                return {};

            auto value = settings.substr(start, end - start);
            const auto first = value.find_first_not_of(" \t\r\n");
            if (first == std::string_view::npos)
                return {};

            value = value.substr(first, value.find_last_not_of(" \t\r\n") - first + 1);
            if (value == "kSettingAPI_Vulkan")
                return "Vulkan";
            if (value == "kSettingAPI_DX12")
                return "DirectX 12";
            return {};
        }

        DWORD PrefetchFile(const std::wstring& path, DWORD limit, char* buffer)
        {
            HANDLE file = OpenReadOnly(path);
            if (file == INVALID_HANDLE_VALUE)
                return 0;

            DWORD total = 0;
            while (total < limit)
            {
                const DWORD requested = (std::min)(limit - total, cacheReadChunk);
                DWORD bytesRead = 0;
                if (!ReadFile(file, buffer, requested, &bytesRead, nullptr))
                    break;
                total += bytesRead;
                if (bytesRead < requested)
                    break;
            }
            CloseHandle(file);
            return total;
        }

        void PrefetchActiveCache()
        {
            const auto folder = GetSettingsFolder();
            if (folder.empty())
                return;

            const auto buffer = std::make_unique<char[]>(cacheReadChunk);
            const auto api = ReadGraphicsApi(folder + L"system.xml", buffer.get());
            if (api.empty())
            {
                Logger::Debug("ImproveShaderCaching: graphics API unavailable; prefetch skipped.");
                return;
            }

            constexpr DWORD mib = 1024 * 1024;
            DWORD bytesRead = 0;
            if (api == "Vulkan")
            {
                bytesRead += PrefetchFile(folder + L"sga_vulkan_final_init.vkWarmupCacheWindows", 4 * mib, buffer.get());
                bytesRead += PrefetchFile(folder + L"sga_vulkan_final_init.vkPipelineCacheHeaderWindows", 4096, buffer.get());
                bytesRead += PrefetchFile(folder + L"sga_vulkan_final_init.vkPipelineCacheWindows", 128 * mib, buffer.get());
            }
            else
            {
                bytesRead += PrefetchFile(folder + L"sga_win32_60_final_init.d3d12WarmupCacheWindows", 4 * mib, buffer.get());
                bytesRead += PrefetchFile(folder + L"sga_win32_60_final_init.d3d12PipelineCacheWindows", 128 * mib, buffer.get());
            }

            char message[160];
            std::snprintf(message, sizeof(message), "[INFO] ImproveShaderCaching: prefetched %lu bytes (%s).",
                bytesRead, api.data());
            Logger::Log(message);
        }

        DWORD WINAPI PrefetchThread(LPVOID module)
        {
            if (SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_BEGIN))
            {
                try
                {
                    PrefetchActiveCache();
                }
                catch (const std::exception&)
                {
                    OutputDebugStringA("[BettermentImprovements] ImproveShaderCaching: prefetch failed.\n");
                }
            }
            FreeLibraryAndExitThread(static_cast<HMODULE>(module), 0);
        }
    }

    const char* GetConfiguredGraphicsApi()
    {
        const auto folder = GetSettingsFolder();
        if (folder.empty())
            return nullptr;

        const auto buffer = std::make_unique<char[]>(settingsReadLimit);
        return ReadGraphicsApi(folder + L"system.xml", buffer.get()).data();
    }

    void Initialize(bool enabled)
    {
        if (!enabled)
            return;

        HMODULE module = nullptr;
        if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
            reinterpret_cast<LPCWSTR>(&PrefetchThread), &module))
            return;

        HANDLE worker = CreateThread(nullptr, 0, PrefetchThread, module, 0, nullptr);
        if (worker)
            CloseHandle(worker);
        else
            FreeLibrary(module);
    }
}
