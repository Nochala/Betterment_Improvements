#include "SpecialEdition.h"
#include "../../Headers/Logger.h"
#include <windows.h>
#include <array>
#include <cstdint>
#include <cstring>

namespace
{
    constexpr std::size_t supportedImageSize = 0x7397600;
    constexpr std::uint32_t specialEditionLicenseIndex = 1;
    constexpr std::uint32_t specialEditionUnlock = 0xF8C2B763;
    constexpr std::uint32_t rhodesBankRobbery = 0x7E21EF3A;
    using CodeWord = std::array<std::uint8_t, sizeof(LONG64)>;

    struct Patch
    {
        std::uintptr_t rva;
        CodeWord original;
        CodeWord replacement;
        DWORD protection = 0;
    };

    bool SupportsExecutable(const std::uint8_t* image)
    {
        if (!image)
            return false;
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(image);
        if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew < sizeof(IMAGE_DOS_HEADER) ||
            dos->e_lfanew > 4096)
            return false;
        const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(image + dos->e_lfanew);
        return nt->Signature == IMAGE_NT_SIGNATURE && nt->FileHeader.Machine == IMAGE_FILE_MACHINE_AMD64 &&
            nt->FileHeader.TimeDateStamp == 0x65EEC92E && nt->OptionalHeader.Magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC &&
            nt->OptionalHeader.SizeOfImage == supportedImageSize;
    }

    std::uint8_t* AllocateRelay(const std::uint8_t* image)
    {
        SYSTEM_INFO system{};
        GetSystemInfo(&system);
        const auto granularity = static_cast<std::uintptr_t>(system.dwAllocationGranularity);
        const auto imageEnd = reinterpret_cast<std::uintptr_t>(image) + supportedImageSize;
        const auto searchEnd = imageEnd + 0x40000000;
        const auto align = [granularity](std::uintptr_t address) {
            return (address + granularity - 1) & ~(granularity - 1);
        };
        for (auto address = align(imageEnd); address < searchEnd;)
        {
            MEMORY_BASIC_INFORMATION region{};
            if (!VirtualQuery(reinterpret_cast<void*>(address), &region, sizeof(region)))
                break;
            if (region.State == MEM_FREE)
            {
                auto* relay = static_cast<std::uint8_t*>(VirtualAlloc(reinterpret_cast<void*>(address), 64,
                    MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
                if (relay)
                    return relay;
            }
            address = align(reinterpret_cast<std::uintptr_t>(region.BaseAddress) + region.RegionSize);
        }
        return nullptr;
    }

    void EncodeBranch(std::uint8_t* bytes, std::uint8_t opcode, const std::uint8_t* instruction,
        const std::uint8_t* destination)
    {
        const auto offset = static_cast<std::int32_t>(
            reinterpret_cast<std::intptr_t>(destination) - reinterpret_cast<std::intptr_t>(instruction + 5));
        bytes[0] = opcode;
        std::memcpy(bytes + 1, &offset, sizeof(offset));
    }

    void BuildFilter(std::uint8_t* relay, std::uint8_t compareRegister, std::uint32_t blockedValue,
        const std::uint8_t* originalTarget)
    {
        constexpr std::uint8_t filter[] = {
            0x81, 0xF9, 0, 0, 0, 0,
            0x75, 0x03,
            0x33, 0xC0, 0xC3
        };
        std::memcpy(relay, filter, sizeof(filter));
        relay[1] = compareRegister;
        std::memcpy(relay + 2, &blockedValue, sizeof(blockedValue));
        EncodeBranch(relay + sizeof(filter), 0xE9, relay + sizeof(filter), originalTarget);
    }

    bool ReplaceCode(std::uint8_t* address, const CodeWord& original, const CodeWord& replacement)
    {
        LONG64 expected = 0;
        LONG64 desired = 0;
        std::memcpy(&expected, original.data(), original.size());
        std::memcpy(&desired, replacement.data(), replacement.size());
        if (InterlockedCompareExchange64(reinterpret_cast<volatile LONG64*>(address), desired, expected) != expected)
            return false;
        FlushInstructionCache(GetCurrentProcess(), address, original.size());
        return true;
    }

    template <std::size_t Count>
    bool ApplyPatches(std::uint8_t* image, Patch (&patches)[Count])
    {
        std::size_t prepared = 0;
        for (; prepared < Count; ++prepared)
        {
            auto& patch = patches[prepared];
            if (!VirtualProtect(image + patch.rva, patch.original.size(), PAGE_EXECUTE_READWRITE, &patch.protection))
                break;
        }

        std::size_t applied = 0;
        if (prepared == Count)
        {
            for (; applied < Count; ++applied)
            {
                const auto& patch = patches[applied];
                if (!ReplaceCode(image + patch.rva, patch.original, patch.replacement))
                    break;
            }
        }

        const bool complete = applied == Count;
        if (!complete)
        {
            while (applied)
            {
                const auto& patch = patches[--applied];
                if (!ReplaceCode(image + patch.rva, patch.replacement, patch.original))
                    Logger::Log("[ERROR] DisableSpecialEditionContent: a patch changed during rollback.");
            }
        }
        while (prepared)
        {
            const auto& patch = patches[--prepared];
            DWORD ignored = 0;
            if (!VirtualProtect(image + patch.rva, patch.original.size(), patch.protection, &ignored))
                Logger::Log("[WARNING] DisableSpecialEditionContent: could not restore code page protection.");
        }
        return complete;
    }
}

namespace Main::SpecialEdition
{
    void Initialize(bool disableContent)
    {
        if (!disableContent)
            return;

        auto* image = reinterpret_cast<std::uint8_t*>(GetModuleHandleW(nullptr));
        if (!SupportsExecutable(image))
        {
            Logger::Log("[WARNING] DisableSpecialEditionContent: unsupported game executable.");
            return;
        }

        Patch patches[] = {
            { 0x1073878, { 0xD9, 0x8B, 0x08, 0xE8, 0xA0, 0x28, 0x02, 0x00 }, {} },
            { 0x10465A0, { 0xD9, 0x8B, 0x08, 0xE8, 0x7C, 0x3C, 0x01, 0x00 }, {} },
            { 0xF6DBD0, { 0x5F, 0xC3, 0xCC, 0x45, 0x48, 0x89, 0x5C, 0x24 },
                        { 0x5F, 0xC3, 0xCC, 0x45, 0x33, 0xC0, 0xC3, 0x24 } },
            { 0xF6EB00, { 0xF9, 0x24, 0x02, 0x90, 0x48, 0x89, 0x5C, 0x24 },
                        { 0xF9, 0x24, 0x02, 0x90, 0x33, 0xC0, 0xC3, 0x24 } },
            { 0xE39DA0, { 0xE9, 0xBC, 0x76, 0x52, 0x05, 0xE9, 0xD2, 0x22 }, {} }
        };

        for (const auto& patch : patches)
        {
            CodeWord live{};
            SIZE_T read = 0;
            if (!ReadProcessMemory(GetCurrentProcess(), image + patch.rva, live.data(), live.size(), &read) ||
                read != live.size() || live != patch.original)
            {
                Logger::Log("[WARNING] DisableSpecialEditionContent: game code did not match the expected instructions.");
                return;
            }
        }

        auto* relay = AllocateRelay(image);
        if (!relay)
        {
            Logger::Log("[WARNING] DisableSpecialEditionContent: could not allocate nearby executable memory.");
            return;
        }

        struct Filter
        {
            std::size_t patchIndex;
            std::size_t branchOffset;
            std::uint8_t compareRegister;
            std::uint32_t blockedValue;
        };
        constexpr Filter filters[] = {
            { 0, 3, 0xF9, specialEditionUnlock },
            { 1, 3, 0xF9, rhodesBankRobbery },
            { 4, 0, 0xFA, specialEditionLicenseIndex }
        };
        auto* relayEntry = relay;
        for (const auto& filter : filters)
        {
            auto& patch = patches[filter.patchIndex];
            const auto offset = filter.branchOffset;
            const auto* instruction = image + patch.rva + offset;
            std::int32_t displacement = 0;
            std::memcpy(&displacement, patch.original.data() + offset + 1, sizeof(displacement));
            BuildFilter(relayEntry, filter.compareRegister, filter.blockedValue, instruction + 5 + displacement);
            patch.replacement = patch.original;
            EncodeBranch(patch.replacement.data() + offset, patch.original[offset], instruction, relayEntry);
            relayEntry += 16;
        }

        DWORD previous = 0;
        if (!VirtualProtect(relay, 64, PAGE_EXECUTE_READ, &previous) ||
            !FlushInstructionCache(GetCurrentProcess(), relay, 64))
        {
            VirtualFree(relay, 0, MEM_RELEASE);
            Logger::Log("[WARNING] DisableSpecialEditionContent: could not make the filters executable.");
            return;
        }

        Logger::Log(ApplyPatches(image, patches) ?
            "[SUCCESS] DisableSpecialEditionContent: Story Mode filters installed." :
            "[WARNING] DisableSpecialEditionContent: could not install the Story Mode filters.");
    }
}
