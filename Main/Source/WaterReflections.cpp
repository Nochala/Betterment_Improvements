#include "../Headers/WaterReflections.h"
#include "../Headers/ShaderCaching.h"
#include "../../Headers/Logger.h"
#include <windows.h>
#include <intrin.h>
#include <cstdint>
#include <cstring>

namespace
{
    constexpr std::uintptr_t reflectionCodeRva = 0x005C5636;
    constexpr std::size_t branchOffset = 9;
    constexpr unsigned char originalBranch = 0x74;
    constexpr unsigned char disabledBranch = 0xEB;

    bool Read(const void* address, void* value, std::size_t size)
    {
        SIZE_T bytesRead = 0;
        return ReadProcessMemory(GetCurrentProcess(), address, value, size, &bytesRead) && bytesRead == size;
    }

    unsigned char* FindSupportedImage()
    {
        auto* base = reinterpret_cast<unsigned char*>(GetModuleHandleW(nullptr));
        IMAGE_DOS_HEADER dos{};
        if (!base || !Read(base, &dos, sizeof(dos)) || dos.e_magic != IMAGE_DOS_SIGNATURE ||
            dos.e_lfanew <= 0 || dos.e_lfanew > 4096)
            return nullptr;

        IMAGE_NT_HEADERS64 nt{};
        if (!Read(base + dos.e_lfanew, &nt, sizeof(nt)) || nt.Signature != IMAGE_NT_SIGNATURE ||
            nt.OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC ||
            nt.FileHeader.TimeDateStamp != 0x65EEC92E || nt.OptionalHeader.SizeOfImage != 0x07397600)
            return nullptr;

        return base;
    }
}

namespace Main::WaterReflections
{
    DetailShader BuildDetailShader(const std::uint32_t* words, std::size_t sizeBytes,
        bool improveDetail, bool disableHeightField, bool extendCubemapFallback, std::vector<std::uint32_t>& replacement)
    {
        constexpr std::size_t resolveSize = 7156;
        constexpr std::size_t filterSize = 3060;
        constexpr std::size_t combineSize = 86704;
        const bool candidateDetail = improveDetail && (sizeBytes == resolveSize || sizeBytes == filterSize);
        const bool candidateCombine = (disableHeightField || extendCubemapFallback) && sizeBytes == combineSize;
        if (!words || (!candidateDetail && !candidateCombine) || words[0] != 0x07230203u)
            return DetailShader::None;

        std::uint64_t hash = 14695981039346656037ull;
        const auto* bytes = reinterpret_cast<const unsigned char*>(words);
        for (std::size_t i = 0; i < sizeBytes; ++i)
            hash = (hash ^ bytes[i]) * 1099511628211ull;

        const auto wordCount = sizeBytes / sizeof(*words);
        if (candidateCombine)
        {
            constexpr std::size_t heightFieldCondition = 8361;
            constexpr std::size_t probeFadeDistance = 7836;
            constexpr std::uint32_t constantFalse = 228;
            constexpr std::uint32_t waterDistance = 445;
            constexpr std::uint32_t screenSpaceEnabled = 557;
            constexpr std::uint32_t quarter = 212;
            constexpr std::uint32_t floatType = 133;
            if (hash != 0x15fe2c7dc1a9fe43ull || words[heightFieldCondition] != 958 ||
                words[probeFadeDistance + 3] != waterDistance)
                return DetailShader::None;

            constexpr std::size_t extensionWordCount = 11;
            if (extendCubemapFallback)
                replacement.reserve(wordCount + extensionWordCount);
            replacement.assign(words, words + wordCount);
            if (disableHeightField)
                replacement[heightFieldCondition] = constantFalse;
            if (extendCubemapFallback)
            {
                const std::uint32_t scaledDistance = replacement[3];
                const std::uint32_t fadeDistance = scaledDistance + 1;
                const std::uint32_t extension[extensionWordCount] = {
                    0x00050085, floatType, scaledDistance, waterDistance, quarter,
                    0x000600A9, floatType, fadeDistance, screenSpaceEnabled, scaledDistance, waterDistance
                };
                replacement[3] = fadeDistance + 1;
                replacement[probeFadeDistance + 3] = fadeDistance;
                replacement.insert(replacement.begin() + probeFadeDistance, extension, extension + extensionWordCount);
            }
            return DetailShader::Combine;
        }
        if (sizeBytes == resolveSize && hash == 0x73c8a09d85f18095ull)
        {
            constexpr std::size_t spatialBranchEnd = 1560;
            constexpr std::size_t historyBlendVector = 1722;
            constexpr std::size_t spatialResultOperand = 1745;
            constexpr std::uint32_t spatialAverage = 236;
            constexpr std::uint32_t currentSample = 152;
            constexpr std::uint32_t historyWeight = 260;
            constexpr std::uint32_t half = 20;
            constexpr std::uint32_t spatialSum = 270;
            constexpr std::uint32_t spatialResult = 271;
            constexpr std::uint32_t reducedHistoryWeight = 272;
            constexpr std::uint32_t floatType = 19;
            constexpr std::uint32_t float3Type = 27;
            constexpr std::uint32_t spatialBlend[] = {
                0x00050081, float3Type, spatialSum, spatialAverage, currentSample,
                0x0005008E, float3Type, spatialResult, spatialSum, half
            };
            constexpr std::uint32_t historyBlend[] = {
                0x00050085, floatType, reducedHistoryWeight, historyWeight, half
            };

            replacement.reserve(wordCount + 15);
            replacement.assign(words, words + wordCount);
            replacement[3] = reducedHistoryWeight + 1;
            replacement[spatialResultOperand] = spatialResult;
            replacement[historyBlendVector + 3] = reducedHistoryWeight;
            replacement[historyBlendVector + 4] = reducedHistoryWeight;
            replacement[historyBlendVector + 5] = reducedHistoryWeight;
            replacement.insert(replacement.begin() + historyBlendVector, historyBlend, historyBlend + 5);
            replacement.insert(replacement.begin() + spatialBranchEnd, spatialBlend, spatialBlend + 10);
            return DetailShader::Resolve;
        }

        constexpr std::uint64_t horizontalHash = 0x7d0c8ec3b2a9a0b8ull;
        constexpr std::uint64_t verticalHash = 0x2f2bf5cdbc406978ull;
        if (sizeBytes != filterSize || (hash != horizontalHash && hash != verticalHash))
            return DetailShader::None;

        constexpr std::size_t centerWeight = 239;
        constexpr std::size_t nearWeight = 243;
        constexpr std::size_t farWeight = 247;
        replacement.assign(words, words + wordCount);
        replacement[centerWeight] = 0x3f1d0f39;
        replacement[nearWeight] = 0x3e21e718;
        replacement[farWeight] = 0x3d0fe9dc;
        return hash == horizontalHash ? DetailShader::HorizontalFilter : DetailShader::VerticalFilter;
    }

    void InitializeHighResolution(bool enabled)
    {
        if (!enabled)
            return;

        const char* api = ShaderCaching::GetConfiguredGraphicsApi();
        if (!api || std::strcmp(api, "Vulkan") != 0)
        {
            Logger::Log("[WARNING] IncreaseWaterReflectionResolution: Vulkan is required.");
            return;
        }

        constexpr std::uintptr_t dimensionCodeRva = 0x00559A18;
        constexpr unsigned char signature[] = {
            0xBA, 0x00, 0x04, 0x00, 0x00, 0x41, 0x89, 0x46,
            0x10, 0xB8, 0x00, 0x02, 0x00, 0x00, 0x2B, 0x4E,
            0x20, 0xD3, 0xFA, 0x41, 0x89, 0x56, 0x04
        };
        constexpr std::size_t widthByte = 2;
        constexpr std::size_t heightByte = 11;
        auto* base = FindSupportedImage();
        auto* code = base ? base + dimensionCodeRva : nullptr;
        unsigned char actual[sizeof(signature)]{};
        if (!code || !Read(code, actual, sizeof(actual)) ||
            std::memcmp(actual, signature, sizeof(actual)) != 0)
        {
            Logger::Log("[WARNING] IncreaseWaterReflectionResolution: water target sizing code did not match.");
            return;
        }

        DWORD protection = 0;
        if (!VirtualProtect(code, sizeof(signature), PAGE_EXECUTE_READWRITE, &protection))
        {
            Logger::Log("[WARNING] IncreaseWaterReflectionResolution: could not write water target sizes.");
            return;
        }

        auto* width = reinterpret_cast<volatile char*>(code + widthByte);
        auto* height = reinterpret_cast<volatile char*>(code + heightByte);
        const bool widthChanged = _InterlockedCompareExchange8(width, 0x08, signature[widthByte]) ==
            signature[widthByte];
        const bool heightChanged = widthChanged &&
            _InterlockedCompareExchange8(height, 0x04, signature[heightByte]) == signature[heightByte];
        if (widthChanged && !heightChanged)
            _InterlockedCompareExchange8(width, signature[widthByte], 0x08);

        const bool flushed = FlushInstructionCache(GetCurrentProcess(), code, sizeof(signature)) != FALSE;
        DWORD ignored = 0;
        const bool restored = VirtualProtect(code, sizeof(signature), protection, &ignored) != FALSE;
        if (!restored || !flushed)
            Logger::Log("[WARNING] IncreaseWaterReflectionResolution: could not restore code protection or flush the instruction cache.");
        Logger::Log(heightChanged ?
            "[SUCCESS] IncreaseWaterReflectionResolution: doubled the water reflection target dimensions." :
            "[WARNING] IncreaseWaterReflectionResolution: water target sizing code changed during installation.");
    }

    void InitializeDetailedCubemapTrees(bool enabled)
    {
        if (!enabled)
            return;

        const char* api = ShaderCaching::GetConfiguredGraphicsApi();
        if (!api || std::strcmp(api, "Vulkan") != 0)
        {
            Logger::Log("[WARNING] UseDetailedCubemapTrees: Vulkan is required.");
            return;
        }

        constexpr std::uintptr_t cubemapSetupRva = 0x0059D2E2;
        constexpr std::uintptr_t modelSelectionRva = 0x005D93EA;
        constexpr unsigned char cubemapSetup[] = {
            0x48, 0x8D, 0x05, 0xBB, 0xC0, 0x03, 0x00,
            0x48, 0x89, 0x44, 0x24, 0x28
        };
        constexpr unsigned char modelSelection[] = {
            0xB8, 0x08, 0x1D, 0x00, 0x00, 0xC7, 0x04, 0x08, 0x04, 0x00,
            0x00, 0x00, 0x83, 0xFF, 0x09, 0x0F, 0x85, 0xA2, 0x00
        };
        constexpr std::size_t modelMaskOffset = 8;
        constexpr char detailedModelMask = 1;
        auto* base = FindSupportedImage();
        unsigned char setup[sizeof(cubemapSetup)]{};
        unsigned char selection[sizeof(modelSelection)]{};
        if (!base || !Read(base + cubemapSetupRva, setup, sizeof(setup)) ||
            std::memcmp(setup, cubemapSetup, sizeof(setup)) != 0 ||
            !Read(base + modelSelectionRva, selection, sizeof(selection)) ||
            std::memcmp(selection, modelSelection, sizeof(selection)) != 0)
        {
            Logger::Log("[WARNING] UseDetailedCubemapTrees: cubemap model selection did not match.");
            return;
        }

        auto* mask = base + modelSelectionRva + modelMaskOffset;
        DWORD protection = 0;
        if (!VirtualProtect(mask, 1, PAGE_EXECUTE_READWRITE, &protection))
        {
            Logger::Log("[WARNING] UseDetailedCubemapTrees: could not update the cubemap model mask.");
            return;
        }
        const char previous = _InterlockedCompareExchange8(reinterpret_cast<volatile char*>(mask),
            detailedModelMask, modelSelection[modelMaskOffset]);
        DWORD ignored = 0;
        const bool restored = VirtualProtect(mask, 1, protection, &ignored) != FALSE;
        const bool flushed = FlushInstructionCache(GetCurrentProcess(), mask, 1) != FALSE;
        if (!restored || !flushed)
            Logger::Log("[WARNING] UseDetailedCubemapTrees: could not restore code protection or flush the instruction cache.");
        Logger::Log(previous == modelSelection[modelMaskOffset] ?
            "[SUCCESS] UseDetailedCubemapTrees: selected detailed meshes in the Vulkan reflection cubemap." :
            "[WARNING] UseDetailedCubemapTrees: cubemap model mask changed during installation.");
    }

    void UpdateScreenSpaceReflections(bool disabled)
    {
        static bool applied = false;
        static bool warned = false;
        if (applied == disabled)
        {
            warned = false;
            return;
        }

        static auto* const base = FindSupportedImage();
        const auto* const code = base ? base + reflectionCodeRva : nullptr;
        const unsigned char before = applied ? disabledBranch : originalBranch;
        const unsigned char after = disabled ? disabledBranch : originalBranch;
        const unsigned char expected[]{
            0xE8, 0x21, 0x8F, 0xF4, 0xFF, 0x44, 0x38, 0x78, 0x18, before, 0x0A,
            0xF3, 0x0F, 0x10, 0x1D, 0xD7, 0x53, 0x3E, 0x03, 0xEB, 0x03, 0x0F, 0x57, 0xDB
        };
        unsigned char actual[sizeof(expected)]{};
        if (!code || !Read(code, actual, sizeof(actual)) || std::memcmp(actual, expected, sizeof(actual)) != 0)
        {
            if (!warned)
                Logger::Log("[WARNING] DisableScreenSpaceReflections: water shader setup could not be validated.");
            warned = true;
            return;
        }

        auto* branch = base + reflectionCodeRva + branchOffset;
        DWORD oldProtection = 0;
        if (!VirtualProtect(branch, 1, PAGE_EXECUTE_READWRITE, &oldProtection))
        {
            if (!warned)
                Logger::Log("[WARNING] DisableScreenSpaceReflections: water shader setup could not be updated.");
            warned = true;
            return;
        }

        const auto previous = static_cast<unsigned char>(_InterlockedCompareExchange8(
            reinterpret_cast<volatile char*>(branch), static_cast<char>(after), static_cast<char>(before)));
        DWORD ignoredProtection = 0;
        const bool restoredProtection = VirtualProtect(branch, 1, oldProtection, &ignoredProtection) != FALSE;
        if (previous != before)
            return;

        const bool flushed = FlushInstructionCache(GetCurrentProcess(), branch, 1) != FALSE;
        applied = disabled;
        warned = false;
        if (!restoredProtection || !flushed)
            Logger::Log("[WARNING] DisableScreenSpaceReflections: could not restore code protection or flush the instruction cache.");
        Logger::Log(disabled ? "[SUCCESS] DisableScreenSpaceReflections: disabled water SSR." :
            "[SUCCESS] DisableScreenSpaceReflections: restored the game's water SSR setting.");
    }
}
