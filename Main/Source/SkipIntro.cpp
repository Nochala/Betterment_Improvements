#include "SkipIntro.h"
#include "../../Headers/Logger.h"
#include <windows.h>
#include <intrin.h>
#include <string>
#include <vector>
#include <cstring>
#include <atomic>
#include <cstdint>
#include <cstddef>
#include <algorithm>
#include <sstream>
#include <iomanip>

namespace
{
    using BinkOpenWithOptionsFn = void* (*)(const char*, const void*, unsigned int);
    using BinkNextFrameFn = void (*)(void*);
    using BinkWaitFn = int (*)(void*);
    using BinkCloseFn = void (*)(void*);
    using BinkGotoFn = void (*)(void*, unsigned int, int);

    BinkOpenWithOptionsFn originalBinkOpen = nullptr;
    BinkNextFrameFn originalBinkNextFrame = nullptr;
    BinkWaitFn originalBinkWait = nullptr;
    BinkCloseFn originalBinkClose = nullptr;
    BinkGotoFn originalBinkGoto = nullptr;
    IMAGE_THUNK_DATA64* activeBinkSlots[4] = {};
    void* activeBinkHooks[4] = {};
    void* activeBinkOriginals[4] = {};
    bool binkHooksInstalled = false;
    std::atomic<bool> splashSeekEnabled{ false };

    struct StartupMovie
    {
        std::atomic<void*> handle{ nullptr };
        std::atomic<unsigned int> nextFrames{ 0 };
        std::atomic<unsigned int> waits{ 0 };
        std::atomic<ULONGLONG> openedAt{ 0 };
        std::atomic<ULONGLONG> lastWaitAt{ 0 };
        std::atomic<ULONGLONG> lastFrameAt{ 0 };
        std::atomic<int> lastWaitResult{ 0 };
        std::atomic<unsigned int> targetFrame{ 0 };
        std::atomic<bool> seekAttempted{ false };
    };

    StartupMovie startupMovies[2];
    std::atomic<unsigned int> trackedMovieCount{ 0 };
    std::atomic<unsigned int> binkOpensObserved{ 0 };
    std::atomic<ULONGLONG> splashHookStartedAt{ 0 };
    std::atomic<bool> startupHeartbeatEnabled{ false };

    void LogStartupHeartbeat(const char* event)
    {
        if (!Logger::IsDebugEnabled())
            return;

        const ULONGLONG now = GetTickCount64();
        const ULONGLONG started = splashHookStartedAt.load(std::memory_order_relaxed);
        if (started == 0)
            return;
        std::ostringstream line;
        line << "SkipIntroSplashes: " << event << ", startupElapsedMs="
            << (started != 0 && now >= started ? now - started : 0)
            << ", binkOpens=" << binkOpensObserved.load(std::memory_order_relaxed);
        for (size_t i = 0; i < 2; ++i)
        {
            const StartupMovie& movie = startupMovies[i];
            const ULONGLONG opened = movie.openedAt.load(std::memory_order_relaxed);
            const ULONGLONG lastWait = movie.lastWaitAt.load(std::memory_order_relaxed);
            const ULONGLONG lastFrame = movie.lastFrameAt.load(std::memory_order_relaxed);
            line << ", movie" << (i + 1)
                << "={opened:" << (opened != 0 ? "yes" : "no")
                << ",active:" << (movie.handle.load(std::memory_order_acquire) != nullptr ? "yes" : "no")
                << ",frames:" << movie.nextFrames.load(std::memory_order_relaxed)
                << ",waits:" << movie.waits.load(std::memory_order_relaxed)
                << ",lastWaitResult:" << movie.lastWaitResult.load(std::memory_order_relaxed)
                << ",lastWaitAgeMs:" << (lastWait != 0 && now >= lastWait ? now - lastWait : 0)
                << ",lastFrameAgeMs:" << (lastFrame != 0 && now >= lastFrame ? now - lastFrame : 0)
                << "}";
        }
        line << ".";
        Logger::Debug(line.str().c_str());
    }

    DWORD WINAPI StartupHeartbeatThread(LPVOID)
    {
        const ULONGLONG began = GetTickCount64();
        constexpr unsigned int checkpoints[] = { 45, 90 };
        for (const unsigned int seconds : checkpoints)
        {
            while (startupHeartbeatEnabled.load(std::memory_order_acquire))
            {
                const ULONGLONG now = GetTickCount64();
                if (now >= began && now - began >= static_cast<ULONGLONG>(seconds) * 1000)
                    break;
                Sleep(1000);
            }
            if (!startupHeartbeatEnabled.load(std::memory_order_acquire))
                return 0;
            LogStartupHeartbeat("startup heartbeat");
        }
        startupHeartbeatEnabled.store(false, std::memory_order_release);
        return 0;
    }

    void StartStartupHeartbeat()
    {
        if (!Logger::IsDebugEnabled() || !binkHooksInstalled ||
            !splashSeekEnabled.load(std::memory_order_acquire))
            return;

        bool expected = false;
        if (!startupHeartbeatEnabled.compare_exchange_strong(expected, true, std::memory_order_acq_rel))
            return;

        HANDLE thread = CreateThread(nullptr, 0, StartupHeartbeatThread, nullptr, 0, nullptr);
        if (thread == nullptr)
        {
            startupHeartbeatEnabled.store(false, std::memory_order_release);
            Logger::Log("[WARNING] SkipIntroSplashes: startup monitor unavailable; playback hooks unchanged.");
            return;
        }
        CloseHandle(thread);
        Logger::Debug("SkipIntroSplashes: startup monitor active (read-only).");
    }

    bool ReadableRegion(const void* pointer, size_t required, size_t* available = nullptr)
    {
        if (pointer == nullptr)
            return false;

        MEMORY_BASIC_INFORMATION information = {};
        if (VirtualQuery(pointer, &information, sizeof(information)) != sizeof(information) ||
            information.State != MEM_COMMIT || (information.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0)
            return false;

        const DWORD protection = information.Protect & 0xFF;
        if (protection != PAGE_READONLY && protection != PAGE_READWRITE &&
            protection != PAGE_WRITECOPY && protection != PAGE_EXECUTE_READ &&
            protection != PAGE_EXECUTE_READWRITE && protection != PAGE_EXECUTE_WRITECOPY)
            return false;

        const uintptr_t start = reinterpret_cast<uintptr_t>(pointer);
        const uintptr_t regionStart = reinterpret_cast<uintptr_t>(information.BaseAddress);
        if (start < regionStart || start - regionStart >= information.RegionSize)
            return false;

        const size_t remaining = information.RegionSize - (start - regionStart);
        if (available != nullptr)
            *available = remaining;
        return remaining >= required;
    }

    bool ReadMovieName(const char* name, std::string& movie)
    {
        size_t available = 0;
        if (!ReadableRegion(name, 1, &available))
            return false;

        const size_t limit = (std::min)(available, static_cast<size_t>(384));
        const char* terminator = static_cast<const char*>(std::memchr(name, 0, limit));
        if (terminator == nullptr || terminator == name)
            return false;

        for (const char* current = name; current != terminator; ++current)
        {
            if (static_cast<unsigned char>(*current) < 32 || static_cast<unsigned char>(*current) > 126)
                return false;
        }

        movie.assign(name, terminator);
        std::transform(movie.begin(), movie.end(), movie.begin(), [](unsigned char c) {
            return static_cast<char>(c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c);
        });
        return true;
    }

    struct MemoryMovieHeader
    {
        char magic[4];
        unsigned int fileSizeMinus8;
        unsigned int frames;
        unsigned int largestFrameSize;
        unsigned int internalFrames;
        unsigned int width;
        unsigned int height;
        unsigned int frameRate;
        unsigned int frameRateDiv;
    };

    bool ReadMemoryMovieHeader(const char* name, unsigned int flags, MemoryMovieHeader& header)
    {
        if ((flags & 0x04000000u) == 0 || !ReadableRegion(name, sizeof(header)))
            return false;

        std::memcpy(&header, name, sizeof(header));
        if (std::memcmp(header.magic, "KB2", 3) != 0 ||
            header.magic[3] < 'a' || header.magic[3] > 'z' ||
            header.fileSizeMinus8 < 4096 || header.fileSizeMinus8 > 0x40000000u ||
            header.frames < 2 || header.frames > 1800 ||
            header.width < 320 || header.width > 7680 ||
            header.height < 180 || header.height > 4320 ||
            header.frameRateDiv == 0 ||
            (static_cast<double>(header.frameRate) / header.frameRateDiv) < 10.0 ||
            (static_cast<double>(header.frameRate) / header.frameRateDiv) > 120.0)
            return false;
        return true;
    }

    StartupMovie* FindStartupMovie(void* handle)
    {
        if (handle == nullptr)
            return nullptr;
        for (auto& movie : startupMovies)
        {
            if (movie.handle.load(std::memory_order_acquire) == handle)
                return &movie;
        }
        return nullptr;
    }

    int BinkWaitHook(void* handle)
    {
        const int result = originalBinkWait(handle);
        StartupMovie* movie = FindStartupMovie(handle);
        if (movie != nullptr)
        {
            movie->lastWaitAt.store(GetTickCount64(), std::memory_order_relaxed);
            movie->lastWaitResult.store(result, std::memory_order_relaxed);
            const unsigned int count = movie->waits.fetch_add(1, std::memory_order_relaxed);
            if (count == 0 && Logger::IsDebugEnabled())
            {
                std::ostringstream line;
                line << "SkipIntroSplashes: startup movie #" << (movie - startupMovies + 1)
                    << " entered BinkWait, result=" << result << ".";
                Logger::Debug(line.str().c_str());
            }
        }
        return result;
    }

    void BinkNextFrameHook(void* handle)
    {
        StartupMovie* movie = FindStartupMovie(handle);
        originalBinkNextFrame(handle);
        if (movie != nullptr)
        {
            movie->lastFrameAt.store(GetTickCount64(), std::memory_order_relaxed);
            const unsigned int count = movie->nextFrames.fetch_add(1, std::memory_order_relaxed) + 1;
            if ((count == 1 || count == 30 ||
                (movie == &startupMovies[1] && (count == 150 || count == 300 || count == 450))) &&
                Logger::IsDebugEnabled())
            {
                std::ostringstream line;
                line << "SkipIntroSplashes: startup movie #" << (movie - startupMovies + 1)
                    << " BinkNextFrame count=" << count;
                if (movie == &startupMovies[1] && count >= 150)
                {
                    const ULONGLONG opened = movie->openedAt.load(std::memory_order_relaxed);
                    const ULONGLONG now = GetTickCount64();
                    line << ", elapsedMs=" << (now >= opened ? now - opened : 0);
                }
                line << ".";
                Logger::Debug(line.str().c_str());
            }
            if (count == 1 && movie == &startupMovies[0] &&
                splashSeekEnabled.load(std::memory_order_acquire) && originalBinkGoto != nullptr)
            {
                const unsigned int frame = movie->targetFrame.load(std::memory_order_relaxed);
                if (frame != 0 && !movie->seekAttempted.exchange(true, std::memory_order_acq_rel))
                {
                    Logger::Log("[INFO] SkipIntroSplashes: first logo reached; requesting Bink seek.");
                    originalBinkGoto(handle, frame, 1);
                    Logger::Log("[INFO] SkipIntroSplashes: Bink seek returned; waiting for playback.");
                }
            }
        }
    }

    void BinkCloseHook(void* handle)
    {
        StartupMovie* movie = FindStartupMovie(handle);
        if (movie != nullptr)
        {
            movie->handle.store(nullptr, std::memory_order_release);
            if (Logger::IsDebugEnabled())
            {
                std::ostringstream line;
                const ULONGLONG opened = movie->openedAt.load(std::memory_order_relaxed);
                const ULONGLONG now = GetTickCount64();
                line << "SkipIntroSplashes: startup movie #" << (movie - startupMovies + 1)
                    << " BinkClose, nextFrames=" << movie->nextFrames.load(std::memory_order_relaxed)
                    << ", waits=" << movie->waits.load(std::memory_order_relaxed)
                    << ", elapsedMs=" << (now >= opened ? now - opened : 0) << ".";
                Logger::Debug(line.str().c_str());
            }
        }
        originalBinkClose(handle);
    }

    void* BinkOpenHook(const char* name, const void* options, unsigned int flags)
    {
        std::string movie;
        const bool hasMovieName = (flags & 0x04000000u) == 0 && ReadMovieName(name, movie);
        MemoryMovieHeader sourceHeader = {};
        const bool hasMemoryHeader = ReadMemoryMovieHeader(name, flags, sourceHeader);
        void* handle = originalBinkOpen(name, options, flags);

        const unsigned int openIndex = binkOpensObserved.fetch_add(1);
        const ULONGLONG installTime = splashHookStartedAt.load();
        const ULONGLONG now = GetTickCount64();
        const bool withinStartup = installTime != 0 && now >= installTime && now - installTime <= 120000;
        const bool firstLogo = hasMemoryHeader && sourceHeader.frames == 301 &&
            ((sourceHeader.width == 1920 && sourceHeader.height == 1080) ||
                (sourceHeader.width == 3840 && sourceHeader.height == 2160));
        const bool knownSplash = firstLogo || (hasMemoryHeader && sourceHeader.width == 1920 &&
            sourceHeader.height == 440 && sourceHeader.frames == 451);
        if (handle != nullptr && withinStartup && knownSplash)
        {
            const unsigned int trackedIndex = trackedMovieCount.fetch_add(1, std::memory_order_relaxed);
            if (trackedIndex < 2)
            {
                StartupMovie& tracked = startupMovies[trackedIndex];
                tracked.nextFrames.store(0, std::memory_order_relaxed);
                tracked.waits.store(0, std::memory_order_relaxed);
                tracked.openedAt.store(now, std::memory_order_relaxed);
                tracked.lastWaitAt.store(0, std::memory_order_relaxed);
                tracked.lastFrameAt.store(0, std::memory_order_relaxed);
                tracked.lastWaitResult.store(0, std::memory_order_relaxed);
                tracked.targetFrame.store(splashSeekEnabled.load(std::memory_order_acquire) &&
                    trackedIndex == 0 && firstLogo ? sourceHeader.frames : 0,
                    std::memory_order_relaxed);
                tracked.seekAttempted.store(false, std::memory_order_relaxed);
                tracked.handle.store(handle, std::memory_order_release);
            }
        }
        if (Logger::IsDebugEnabled() && openIndex < 6)
        {
            std::ostringstream line;
            line << "SkipIntroSplashes: Bink open #" << (openIndex + 1)
                << ", source=" << (hasMovieName ? movie.substr(0, 140) :
                    (hasMemoryHeader ? "Bink2 memory" : "memory or unrecognized"))
                << ", flags=0x" << std::uppercase << std::hex << flags << std::dec
                << ", handle=" << (handle != nullptr ? "valid" : "null")
                << ", startupWindow=" << (withinStartup ? "yes" : "no");
            if (hasMemoryHeader)
                line << ", sourceVideo=" << sourceHeader.width << "x" << sourceHeader.height
                    << ", sourceFrames=" << sourceHeader.frames;
            line << ".";
            Logger::Debug(line.str().c_str());
        }

        return handle;
    }

    bool ImageStringEquals(const unsigned char* image, size_t imageSize, size_t offset,
        const char* expected, bool ignoreCase = false)
    {
        const size_t length = std::strlen(expected);
        if (offset >= imageSize || length >= imageSize - offset)
            return false;
        const char* value = reinterpret_cast<const char*>(image + offset);
        return ignoreCase ? _strnicmp(value, expected, length + 1) == 0 :
            std::memcmp(value, expected, length + 1) == 0;
    }

    bool InstallSplashHook()
    {
        splashSeekEnabled.store(true, std::memory_order_release);
        auto* base = reinterpret_cast<unsigned char*>(GetModuleHandleW(nullptr));
        HMODULE bink = GetModuleHandleW(L"bink2w64.dll");
        if (base == nullptr || bink == nullptr)
        {
            Logger::Log("[WARNING] SkipIntroSplashes: game or Bink library not found.");
            return false;
        }

        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
        if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew <= 0 || dos->e_lfanew > 4096)
            return false;

        const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
        if (nt->Signature != IMAGE_NT_SIGNATURE || nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC ||
            nt->OptionalHeader.NumberOfRvaAndSizes <= IMAGE_DIRECTORY_ENTRY_IMPORT)
            return false;

        const DWORD imageSize = nt->OptionalHeader.SizeOfImage;
        if (imageSize < sizeof(IMAGE_DOS_HEADER) ||
            static_cast<size_t>(dos->e_lfanew) + sizeof(IMAGE_NT_HEADERS64) > imageSize)
            return false;
        const auto& imports = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
        if (imports.VirtualAddress == 0 || imports.VirtualAddress >= imageSize ||
            imports.Size < sizeof(IMAGE_IMPORT_DESCRIPTOR) ||
            imports.Size > imageSize - imports.VirtualAddress)
            return false;

        originalBinkGoto = reinterpret_cast<BinkGotoFn>(GetProcAddress(bink, "BinkGoto"));
        if (originalBinkGoto == nullptr)
            Logger::Log("[WARNING] SkipIntroSplashes: BinkGoto unavailable; playback skips disabled.");

        constexpr const char* importedNames[4] = {
            "BinkOpenWithOptions", "BinkNextFrame", "BinkWait", "BinkClose"
        };
        void* hookAddresses[4] = {
            reinterpret_cast<void*>(&BinkOpenHook),
            reinterpret_cast<void*>(&BinkNextFrameHook),
            reinterpret_cast<void*>(&BinkWaitHook),
            reinterpret_cast<void*>(&BinkCloseHook)
        };
        IMAGE_THUNK_DATA64* slots[4] = {};
        void* originals[4] = {};

        const auto* descriptors = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(base + imports.VirtualAddress);
        const size_t descriptorCount = imports.Size / sizeof(IMAGE_IMPORT_DESCRIPTOR);
        for (size_t i = 0; i < descriptorCount && descriptors[i].Name != 0; ++i)
        {
            const auto& descriptor = descriptors[i];
            if (!ImageStringEquals(base, imageSize, descriptor.Name, "bink2w64.dll", true))
                continue;

            if (descriptor.OriginalFirstThunk == 0 || descriptor.FirstThunk == 0 ||
                descriptor.OriginalFirstThunk >= imageSize || descriptor.FirstThunk >= imageSize)
                break;

            const size_t count = (std::min)(static_cast<size_t>((imageSize - descriptor.OriginalFirstThunk) / sizeof(IMAGE_THUNK_DATA64)),
                static_cast<size_t>((imageSize - descriptor.FirstThunk) / sizeof(IMAGE_THUNK_DATA64)));
            const auto* names = reinterpret_cast<const IMAGE_THUNK_DATA64*>(base + descriptor.OriginalFirstThunk);
            auto* addresses = reinterpret_cast<IMAGE_THUNK_DATA64*>(base + descriptor.FirstThunk);
            for (size_t j = 0; j < count && names[j].u1.AddressOfData != 0; ++j)
            {
                if (IMAGE_SNAP_BY_ORDINAL64(names[j].u1.Ordinal))
                    continue;

                const uintptr_t nameRva = names[j].u1.AddressOfData;
                if (nameRva >= imageSize || imageSize - nameRva < sizeof(IMAGE_IMPORT_BY_NAME))
                    continue;

                const size_t textRva = nameRva + offsetof(IMAGE_IMPORT_BY_NAME, Name);
                for (size_t k = 0; k < 4; ++k)
                {
                    if (ImageStringEquals(base, imageSize, textRva, importedNames[k]))
                    {
                        if (slots[k] != nullptr)
                        {
                            Logger::Log("[WARNING] SkipIntroSplashes: ambiguous Bink imports; game unchanged.");
                            return false;
                        }
                        slots[k] = &addresses[j];
                    }
                }
            }
            break;
        }

        for (size_t k = 0; k < 4; ++k)
        {
            if (slots[k] == nullptr || slots[k]->u1.Function == 0)
            {
                Logger::Log("[WARNING] SkipIntroSplashes: required Bink import missing; game unchanged.");
                return false;
            }
            originals[k] = reinterpret_cast<void*>(slots[k]->u1.Function);
            if (originals[k] == hookAddresses[k])
                return false;
        }

        uintptr_t first = reinterpret_cast<uintptr_t>(slots[0]);
        uintptr_t last = first + sizeof(*slots[0]);
        for (size_t k = 1; k < 4; ++k)
        {
            const uintptr_t address = reinterpret_cast<uintptr_t>(slots[k]);
            first = (std::min)(first, address);
            last = (std::max)(last, address + sizeof(*slots[k]));
        }

        MEMORY_BASIC_INFORMATION firstRegion = {};
        MEMORY_BASIC_INFORMATION lastRegion = {};
        if (VirtualQuery(reinterpret_cast<void*>(first), &firstRegion, sizeof(firstRegion)) != sizeof(firstRegion) ||
            VirtualQuery(reinterpret_cast<void*>(last - 1), &lastRegion, sizeof(lastRegion)) != sizeof(lastRegion) ||
            firstRegion.State != MEM_COMMIT || lastRegion.State != MEM_COMMIT ||
            firstRegion.Protect != lastRegion.Protect ||
            (firstRegion.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0 ||
            reinterpret_cast<uintptr_t>(firstRegion.BaseAddress) + firstRegion.RegionSize < last)
        {
            Logger::Log("[WARNING] SkipIntroSplashes: Bink imports span incompatible memory; game unchanged.");
            return false;
        }

        DWORD oldProtection = 0;
        if (!VirtualProtect(reinterpret_cast<void*>(first), last - first, PAGE_READWRITE, &oldProtection))
        {
            Logger::Log("[WARNING] SkipIntroSplashes: could not make Bink imports writable.");
            return false;
        }

        originalBinkOpen = reinterpret_cast<BinkOpenWithOptionsFn>(originals[0]);
        originalBinkNextFrame = reinterpret_cast<BinkNextFrameFn>(originals[1]);
        originalBinkWait = reinterpret_cast<BinkWaitFn>(originals[2]);
        originalBinkClose = reinterpret_cast<BinkCloseFn>(originals[3]);
        splashHookStartedAt.store(GetTickCount64(), std::memory_order_release);
        size_t changed = 0;
        for (; changed < 4; ++changed)
        {
            void* previous = InterlockedCompareExchangePointer(
                reinterpret_cast<PVOID volatile*>(&slots[changed]->u1.Function),
                hookAddresses[changed], originals[changed]);
            if (previous != originals[changed])
                break;
        }

        if (changed != 4)
        {
            for (size_t k = 0; k < changed; ++k)
            {
                InterlockedCompareExchangePointer(
                    reinterpret_cast<PVOID volatile*>(&slots[k]->u1.Function),
                    originals[k], hookAddresses[k]);
            }
        }

        DWORD restoredProtection = 0;
        const bool restored = VirtualProtect(reinterpret_cast<void*>(first), last - first, oldProtection, &restoredProtection) != FALSE;
        if (changed != 4)
        {
            Logger::Log("[WARNING] SkipIntroSplashes: Bink import changed during installation; hook changes rolled back.");
            return false;
        }

        for (size_t k = 0; k < 4; ++k)
        {
            activeBinkSlots[k] = slots[k];
            activeBinkHooks[k] = hookAddresses[k];
            activeBinkOriginals[k] = originals[k];
        }
        binkHooksInstalled = true;
        Logger::Log(restored ?
            "[SUCCESS] SkipIntroSplashes: Bink hooks installed; first-logo seek enabled when supported." :
            "[WARNING] Startup: Bink hooks installed, but import page protection could not be restored.");
        return true;
    }

    void RemoveSplashHook()
    {
        if (!binkHooksInstalled)
            return;

        uintptr_t first = reinterpret_cast<uintptr_t>(activeBinkSlots[0]);
        uintptr_t last = first + sizeof(*activeBinkSlots[0]);
        for (size_t i = 1; i < 4; ++i)
        {
            const uintptr_t address = reinterpret_cast<uintptr_t>(activeBinkSlots[i]);
            first = (std::min)(first, address);
            last = (std::max)(last, address + sizeof(*activeBinkSlots[i]));
        }

        DWORD oldProtection = 0;
        if (!VirtualProtect(reinterpret_cast<void*>(first), last - first, PAGE_READWRITE, &oldProtection))
        {
            Logger::Log("[WARNING] SkipIntroSplashes: unable to restore Bink imports after startup.");
            return;
        }

        size_t removed = 0;
        for (size_t i = 0; i < 4; ++i)
        {
            void* previous = InterlockedCompareExchangePointer(
                reinterpret_cast<PVOID volatile*>(&activeBinkSlots[i]->u1.Function),
                activeBinkOriginals[i], activeBinkHooks[i]);
            if (previous == activeBinkHooks[i] || previous == activeBinkOriginals[i])
                ++removed;
        }

        DWORD restoredProtection = 0;
        const bool protectedAgain = VirtualProtect(reinterpret_cast<void*>(first), last - first,
            oldProtection, &restoredProtection) != FALSE;
        binkHooksInstalled = removed != 4;
        Logger::Log(removed == 4 && protectedAgain ?
            "[SUCCESS] SkipIntroSplashes: temporary Bink hooks removed at script startup." :
            "[WARNING] SkipIntroSplashes: Bink hook cleanup incomplete; other hooks or page protection may have changed.");
    }

    constexpr std::uintptr_t flowTransitionRva = 0x2C82BB4;
    constexpr std::uintptr_t flowBlockTableRva = 0x367EF90;
    constexpr std::uintptr_t flowNodeTableRva = 0x367EF38;
    constexpr std::uintptr_t flowLinkTableRva = 0x367EED8;
    constexpr std::uint32_t bootFlow = 0xBAAB6434;
    constexpr std::uint32_t landingFlow = 0x1DBAC0C2;
    constexpr std::uint32_t parentNode = 0xB51A6A1A;
    constexpr std::uint32_t waitForProfile = 0x6FC6317F;
    constexpr std::uint32_t launchStory = 0xD9068D6E;
    constexpr std::uint32_t exitPoint = 0x728E4B44;
    constexpr std::uint32_t nextPoint = 0x4BCD2941;
    constexpr std::uint32_t yesPoint = 0xEBD19C80;
    constexpr std::uint32_t bootLaunchNode = 0x17037244;
    constexpr std::uint32_t bootSignOutNode = 0x694E0360;
    constexpr std::uint32_t legalDecisionNode = 0xC1048F76;
    constexpr std::uint32_t profileSentinel = 0x57B1C5DA;
    constexpr std::uint32_t inputContext = 0x5D25AB30;
    constexpr std::uint32_t storyDispatchEvent = 0xE2BEA655;

    struct FlowLink
    {
        const void* table;
        std::uint64_t reserved;
        const char* target;
        const std::uint32_t* path;
        std::uint64_t pathCount;
        std::uint32_t inlinePath[24];
        std::uint32_t inlineCount;
        std::uint32_t padding;
        const void* context;
        std::uint8_t flags[4];
        std::uint32_t kind;
    };
    static_assert(sizeof(FlowLink) == 0xA0 && offsetof(FlowLink, inlineCount) == 0x88 &&
        offsetof(FlowLink, kind) == 0x9C);

    using FlowTransition = bool (*)(const unsigned char*, const unsigned char*, const FlowLink*);
    std::atomic<FlowTransition> originalFlowTransition{ nullptr };
    std::atomic<bool> patchLegalFlow{ false };
    std::atomic<bool> patchStoryFlow{ false };
    std::atomic<bool> flowStartupFinished{ false };
    const unsigned char* flowImage = nullptr;

    FlowLink legalToProfile;
    FlowLink profileToExit;
    FlowLink bootToStory;
    std::atomic<bool> loggedLegalEntry{ false };
    std::atomic<bool> loggedLegalExit{ false };
    std::atomic<bool> loggedStory{ false };

    template <typename T>
    T FlowField(const unsigned char* object, std::size_t offset)
    {
        T value;
        std::memcpy(&value, object + offset, sizeof(value));
        return value;
    }

    bool HasFlowTable(const unsigned char* object, std::size_t size, std::uintptr_t tableRva)
    {
        return ReadableRegion(object, size) && FlowField<const void*>(object, 0) == flowImage + tableRva;
    }

    template <std::size_t Count>
    void InitializeFlowLink(FlowLink& link, const char* target, const std::uint32_t (&path)[Count],
        std::uint32_t kind)
    {
        link.table = flowImage + flowLinkTableRva;
        link.target = target;
        link.path = link.inlinePath;
        link.pathCount = link.inlineCount = static_cast<std::uint32_t>(Count);
        std::copy_n(path, Count, link.inlinePath);
        link.kind = kind;
    }

    bool FlowTargetEquals(const FlowLink* link, const char* expected)
    {
        const auto size = std::strlen(expected) + 1;
        return ReadableRegion(link->target, size) && std::memcmp(link->target, expected, size) == 0;
    }

    const unsigned char* FindFlowChild(const unsigned char* node, std::uint32_t id)
    {
        const auto count = FlowField<std::uint16_t>(node, 0x20);
        const auto children = FlowField<const unsigned char* const*>(node, 0x18);
        if (count == 0 || count > 64 || !ReadableRegion(children, count * sizeof(*children)))
            return nullptr;
        for (std::uint16_t index = 0; index < count; ++index)
        {
            const auto child = children[index];
            if (HasFlowTable(child, 0x58, flowNodeTableRva) &&
                FlowField<const void*>(child, 0x10) == node && FlowField<std::uint32_t>(child, 0x28) == id)
                return child;
        }
        return nullptr;
    }

    bool HasStoryTarget(const unsigned char* source)
    {
        auto node = FlowField<const unsigned char*>(source, 0x10);
        if (!HasFlowTable(node, 0x58, flowNodeTableRva) || FlowField<std::uint32_t>(node, 0x28) != inputContext)
            return false;
        for (std::size_t index = 1; index < bootToStory.pathCount && node; ++index)
            node = FindFlowChild(node, bootToStory.inlinePath[index]);
        if (!node)
            return false;
        const auto state = FlowField<const unsigned char*>(node, 0x50);
        return HasFlowTable(state, 0x30, 0x3330778) &&
            FlowField<std::uint32_t>(state, 0x2C) == storyDispatchEvent;
    }

    bool HasProfileTarget(const unsigned char* source)
    {
        auto node = source;
        for (unsigned int depth = 0; depth < 3; ++depth)
        {
            node = FlowField<const unsigned char*>(node, 0x10);
            if (!HasFlowTable(node, 0x58, flowNodeTableRva))
                return false;
        }
        node = FindFlowChild(node, profileSentinel);
        return node && FindFlowChild(node, waitForProfile);
    }

    bool HasFlowExit(const unsigned char* block)
    {
        const auto count = FlowField<std::uint16_t>(block, 0x78);
        const auto exits = FlowField<const unsigned char*>(block, 0x70);
        if (count == 0 || count > 16 || !ReadableRegion(exits, count * 0x20))
            return false;
        for (std::uint16_t index = 0; index < count; ++index)
        {
            if (FlowField<std::uint32_t>(exits + index * 0x20, 0x10) == exitPoint)
                return true;
        }
        return false;
    }

    bool StartupTransitionHook(const unsigned char* block, const unsigned char* source, const FlowLink* link)
    {
        const auto original = originalFlowTransition.load(std::memory_order_acquire);
        if (flowStartupFinished.load(std::memory_order_acquire) ||
            !HasFlowTable(block, 0x80, flowBlockTableRva) || !HasFlowTable(source, 0x58, flowNodeTableRva) ||
            !HasFlowTable(reinterpret_cast<const unsigned char*>(link), sizeof(*link), flowLinkTableRva) ||
            link->kind != 0)
            return original(block, source, link);

        const auto flow = FlowField<std::uint32_t>(block, 0x18);
        const auto node = FlowField<std::uint32_t>(source, 0x28);
        const FlowLink* replacement = nullptr;
        std::atomic<bool>* logged = nullptr;
        const char* message = nullptr;
        if (flow == bootFlow && patchLegalFlow.load(std::memory_order_relaxed))
        {
            if (node == legalDecisionNode &&
                (FlowTargetEquals(link, "^.^.legal_screen_activity_sentinel.legal_screen") ||
                    FlowTargetEquals(link, "^.^.legal_screen_activity_sentinel.stinger")) &&
                HasProfileTarget(source))
            {
                replacement = &legalToProfile;
                logged = &loggedLegalEntry;
                message = "SkipLegal: redirected stock legal flow to profile loading.";
            }
            else if (node == waitForProfile && loggedLegalEntry.load(std::memory_order_relaxed) && HasFlowExit(block) &&
                (FlowTargetEquals(link, "^.exit_wait_for_hdr_apply") ||
                    FlowTargetEquals(link, "^.language_screen_wrapper_without_profile")))
            {
                replacement = &profileToExit;
                logged = &loggedLegalExit;
                message = "SkipLegal: profile loading completed and boot flow exited.";
            }
        }
        else if (flow == landingFlow && patchStoryFlow.load(std::memory_order_relaxed) &&
            (node == bootLaunchNode || node == bootSignOutNode) &&
            FlowTargetEquals(link, "^.can_access_sp_check") && HasStoryTarget(source))
        {
            replacement = &bootToStory;
            logged = &loggedStory;
            message = "StraightToStoryMode: redirected boot completion to the stock LOAD_SP action.";
        }

        if (!replacement)
            return original(block, source, link);
        const bool result = original(block, source, replacement);
        if (result && !logged->exchange(true, std::memory_order_relaxed))
            Logger::Debug(message);
        return result;
    }

    unsigned char* AllocateFlowRelay(const unsigned char* entry)
    {
        SYSTEM_INFO info = {};
        GetSystemInfo(&info);
        const auto granularity = info.dwAllocationGranularity;
        const auto base = reinterpret_cast<std::uintptr_t>(entry) & ~(static_cast<std::uintptr_t>(granularity) - 1);
        constexpr std::uintptr_t range = 0x7FFF0000;
        for (std::uintptr_t distance = granularity; distance < range; distance += granularity)
        {
            if (auto memory = VirtualAlloc(reinterpret_cast<void*>(base + distance), 64,
                MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE))
                return static_cast<unsigned char*>(memory);
            if (base > distance)
            {
                if (auto memory = VirtualAlloc(reinterpret_cast<void*>(base - distance), 64,
                    MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE))
                    return static_cast<unsigned char*>(memory);
            }
        }
        return nullptr;
    }

    void WriteFlowJump(unsigned char* destination, std::uintptr_t target)
    {
        const unsigned char instruction[] = { 0xFF, 0x25, 0, 0, 0, 0 };
        std::memcpy(destination, instruction, sizeof(instruction));
        std::memcpy(destination + sizeof(instruction), &target, sizeof(target));
    }

    bool InstallFlowHook(unsigned char* entry)
    {
        constexpr unsigned char expected[] = {
            0x83, 0xC4, 0x28, 0xC3, 0x48, 0x89, 0x5C, 0x24,
            0x08, 0x48, 0x89, 0x6C, 0x24, 0x10, 0x56, 0x57
        };
        auto* aligned = entry - 4;
        if (std::memcmp(aligned, expected, sizeof(expected)) != 0)
            return false;
        auto* relay = AllocateFlowRelay(entry);
        if (!relay)
            return false;

        WriteFlowJump(relay, reinterpret_cast<std::uintptr_t>(&StartupTransitionHook));
        auto* trampoline = relay + 16;
        std::memcpy(trampoline, entry, 5);
        WriteFlowJump(trampoline + 5, reinterpret_cast<std::uintptr_t>(entry + 5));

        DWORD protection = 0;
        if (!VirtualProtect(relay, 64, PAGE_EXECUTE_READ, &protection))
        {
            VirtualFree(relay, 0, MEM_RELEASE);
            return false;
        }
        FlushInstructionCache(GetCurrentProcess(), relay, 64);
        const auto displacement = static_cast<std::int32_t>(
            reinterpret_cast<std::intptr_t>(relay) - reinterpret_cast<std::intptr_t>(entry + 5));
        alignas(16) long long replacement[2] = {};
        alignas(16) long long compare[2] = {};
        std::memcpy(compare, expected, sizeof(compare));
        std::memcpy(replacement, expected, sizeof(replacement));
        auto* bytes = reinterpret_cast<unsigned char*>(replacement);
        bytes[4] = 0xE9;
        std::memcpy(bytes + 5, &displacement, sizeof(displacement));

        if (!VirtualProtect(aligned, 16, PAGE_EXECUTE_READWRITE, &protection))
        {
            VirtualFree(relay, 0, MEM_RELEASE);
            return false;
        }
        originalFlowTransition.store(reinterpret_cast<FlowTransition>(trampoline), std::memory_order_release);
        const bool installed = _InterlockedCompareExchange128(reinterpret_cast<volatile long long*>(aligned),
            replacement[1], replacement[0], compare) != 0;
        if (installed)
            FlushInstructionCache(GetCurrentProcess(), aligned, 16);
        DWORD previous = 0;
        if (!VirtualProtect(aligned, 16, protection, &previous))
            Logger::Log("[WARNING] Startup: could not restore flow resolver page protection.");
        if (!installed)
        {
            originalFlowTransition.store(nullptr, std::memory_order_release);
            VirtualFree(relay, 0, MEM_RELEASE);
        }
        return installed;
    }

    DWORD WINAPI InstallStartupFlowWorker(void* parameter)
    {
        auto* entry = static_cast<unsigned char*>(parameter);
        constexpr unsigned char prefix[] = { 0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C };
        constexpr unsigned char packed[] = { 0x2E, 0x3E, 0x92, 0xD1, 0x92, 0x10, 0xE2, 0x8C };
        const ULONGLONG start = GetTickCount64();
        while (!flowStartupFinished.load(std::memory_order_acquire) && GetTickCount64() - start < 120000)
        {
            if (ReadableRegion(entry - 4, 16) && std::memcmp(entry, prefix, sizeof(prefix)) == 0)
            {
                Logger::Log(InstallFlowHook(entry) ? "[SUCCESS] Startup: runtime flow hook installed." :
                    "[WARNING] Startup: runtime flow hook installation failed.");
                return 0;
            }
            if (ReadableRegion(entry, sizeof(packed)) && std::memcmp(entry, packed, sizeof(packed)) != 0)
                break;
            Sleep(2);
        }
        Logger::Log("[WARNING] Startup: runtime flow resolver did not become available.");
        return 0;
    }

    void InitializeStartupFlow(bool skipLegal, bool straightToStoryMode)
    {
        if (!skipLegal && !straightToStoryMode)
            return;
        auto* image = reinterpret_cast<unsigned char*>(GetModuleHandleW(nullptr));
        if (!ReadableRegion(image, sizeof(IMAGE_DOS_HEADER)))
            return;
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(image);
        if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew <= 0 || dos->e_lfanew > 4096)
            return;
        const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(image + dos->e_lfanew);
        if (!ReadableRegion(nt, sizeof(*nt)) || nt->Signature != IMAGE_NT_SIGNATURE ||
            nt->FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64 || nt->FileHeader.TimeDateStamp != 0x65EEC92E ||
            nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC || nt->OptionalHeader.SizeOfImage != 0x7397600)
        {
            Logger::Log("[WARNING] Startup: unsupported game image for runtime flow patches.");
            return;
        }

        flowImage = image;
        constexpr std::uint32_t profilePath[] = { parentNode, parentNode, parentNode, profileSentinel, waitForProfile };
        constexpr std::uint32_t exitPath[] = { exitPoint };
        constexpr std::uint32_t storyPath[] = { parentNode, 0x6A907C7D, 0x907E3EAE, 0x53903FFD, launchStory };
        InitializeFlowLink(legalToProfile, "^.^.^.profile_flow_activity_sentinel.wait_for_profile", profilePath, 0);
        InitializeFlowLink(profileToExit, "exit", exitPath, 2);
        InitializeFlowLink(bootToStory, nullptr, storyPath, 0);
        patchLegalFlow.store(skipLegal, std::memory_order_relaxed);
        patchStoryFlow.store(straightToStoryMode, std::memory_order_relaxed);
        HANDLE thread = CreateThread(nullptr, 0, &InstallStartupFlowWorker, image + flowTransitionRva, 0, nullptr);
        if (thread)
            CloseHandle(thread);
        else
            Logger::Log("[WARNING] Startup: could not start the runtime flow installer.");
    }

}

namespace Main::SkipIntro
{
    void Initialize(bool skipIntroSplashes, bool skipLegal, bool straightToStoryMode)
    {
        InitializeStartupFlow(skipLegal, straightToStoryMode);
        if (skipIntroSplashes)
        {
            InstallSplashHook();
            StartStartupHeartbeat();
        }
        else
            Logger::Log("[INFO] SkipIntroSplashes: disabled; original video playback unchanged.");
    }

    void FinishStartup()
    {
        flowStartupFinished.store(true, std::memory_order_release);
        startupHeartbeatEnabled.store(false, std::memory_order_release);
        LogStartupHeartbeat("ScriptMain startup summary");
        RemoveSplashHook();
    }
}
