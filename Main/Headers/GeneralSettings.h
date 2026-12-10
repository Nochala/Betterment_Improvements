#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>
#include <string>
#include <utility>

namespace Main::GeneralSettings
{
    bool MakeGeneralPrototype(const std::uint8_t* stock, std::size_t size,
        bool defaultValue, std::vector<std::uint8_t>& output);

    struct NativeDocuments
    {
        std::vector<std::uint8_t> general;
        std::vector<std::uint8_t> betterment;
        std::vector<std::pair<std::string, std::string>> labels;
    };

    bool BuildNativeDocuments(const std::uint8_t* stock, std::size_t size, const std::wstring& iniPath,
        NativeDocuments& output);

    void InitializePassThroughTest(const wchar_t* ini);
    void VerifyLoadedGame();
    void UpdatePagePreview();
}
