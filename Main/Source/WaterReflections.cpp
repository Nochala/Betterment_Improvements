#include "../Headers/WaterReflections.h"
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

    unsigned char* FindReflectionCode()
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

        return base + reflectionCodeRva;
    }
}

namespace Main::WaterReflections
{
    void UpdateScreenSpaceReflections(bool disabled)
    {
        static bool applied = false;
        static bool warned = false;
        if (applied == disabled)
        {
            warned = false;
            return;
        }

        static auto* const code = FindReflectionCode();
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

        auto* branch = code + branchOffset;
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
