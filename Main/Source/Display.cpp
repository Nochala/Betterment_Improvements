#include "../Headers/Display.h"
#include "../../Headers/Logger.h"
#include <windows.h>
#include <DirectXPackedVector.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <unordered_map>
#include <vector>

namespace
{
    struct RecordArray
    {
        std::uintptr_t entries;
        std::uint16_t count;
        std::uint16_t capacity;
    };

    struct ModifierValue
    {
        std::uint32_t field;
        std::uint32_t intensity;
        std::uint32_t secondary;
    };

    static_assert(offsetof(RecordArray, count) == 8);
    static_assert(sizeof(ModifierValue) == 12);

    inline bool Read(std::uintptr_t address, void* buffer, std::size_t size)
    {
        SIZE_T read = 0;
        return address && ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address),
            buffer, size, &read) && read == size;
    }

    inline std::uintptr_t FindManager()
    {
        const auto base = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
        IMAGE_DOS_HEADER dos{};
        if (!Read(base, &dos, sizeof(dos)) || dos.e_magic != IMAGE_DOS_SIGNATURE ||
            dos.e_lfanew <= 0 || dos.e_lfanew > 4096)
            return 0;

        IMAGE_NT_HEADERS64 nt{};
        if (!Read(base + dos.e_lfanew, &nt, sizeof(nt)) || nt.Signature != IMAGE_NT_SIGNATURE ||
            nt.OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC ||
            nt.FileHeader.TimeDateStamp != 0x65EEC92E || nt.OptionalHeader.SizeOfImage != 0x07397600)
            return 0;

        constexpr std::uint8_t expected[] = {
            0x48, 0x8D, 0x0D, 0x44, 0x4E, 0x67, 0x03, 0xE8, 0x47, 0x98, 0xB0, 0xFF
        };
        std::uint8_t actual[sizeof(expected)]{};
        if (!Read(base + 0x01422035, actual, sizeof(actual)) ||
            std::memcmp(actual, expected, sizeof(expected)) != 0)
            return 0;

        return base + 0x04A96E80;
    }

    inline bool WriteIntensity(std::uintptr_t address, const ModifierValue& expected, std::uint32_t intensity)
    {
        MEMORY_BASIC_INFORMATION region{};
        if (!VirtualQuery(reinterpret_cast<const void*>(address), &region, sizeof(region)) ||
            region.State != MEM_COMMIT || (region.Protect & PAGE_GUARD) ||
            (region.Protect & 0xFF) != PAGE_READWRITE)
            return false;

        ModifierValue current{};
        if (!Read(address, &current, sizeof(current)) ||
            current.field != expected.field || current.intensity != expected.intensity ||
            current.secondary != expected.secondary)
            return false;

        SIZE_T written = 0;
        return WriteProcessMemory(GetCurrentProcess(),
            reinterpret_cast<void*>(address + offsetof(ModifierValue, intensity)),
            &intensity, sizeof(intensity), &written) && written == sizeof(intensity);
    }

    inline bool ExchangeWeatherIntensity(std::uintptr_t address, std::uint16_t expected, std::uint16_t replacement)
    {
        __try
        {
            auto* value = reinterpret_cast<volatile SHORT*>(address);
            return static_cast<std::uint16_t>(InterlockedCompareExchange16(value,
                static_cast<SHORT>(replacement), static_cast<SHORT>(expected))) == expected;
        }
        __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ||
            GetExceptionCode() == EXCEPTION_IN_PAGE_ERROR || GetExceptionCode() == EXCEPTION_GUARD_PAGE ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH)
        {
            return false;
        }
    }

    template <typename Bits, typename Scale>
    struct IntensityOverride
    {
        Bits original = 0;
        Bits applied = 0;

        Bits Resolve(int reduction, Scale scale) const
        {
            if (reduction == 0)
                return original;
            constexpr auto magnitudeMask = (std::numeric_limits<Bits>::max)() >> 1;
            if ((original & magnitudeMask) == 0)
                return original;
            if (reduction == 100)
                return 0;
            return scale(original, static_cast<float>(100 - reduction) / 100.0f);
        }
    };

    std::uint16_t ScaleWeatherIntensity(std::uint16_t bits, float scale)
    {
        using namespace DirectX::PackedVector;
        const auto value = XMConvertHalfToFloat(bits);
        return std::isfinite(value) ? XMConvertFloatToHalf(value * scale) : bits;
    }

    std::uint32_t ScaleModifierIntensity(std::uint32_t bits, float scale)
    {
        float value = 0.0f;
        std::memcpy(&value, &bits, sizeof(value));
        if (std::isfinite(value))
        {
            value *= scale;
            std::memcpy(&bits, &value, sizeof(bits));
        }
        return bits;
    }

    using WeatherIntensity = IntensityOverride<std::uint16_t, decltype(&ScaleWeatherIntensity)>;
    using ModifierIntensity = IntensityOverride<std::uint32_t, decltype(&ScaleModifierIntensity)>;

    struct SavedIntensity
    {
        std::uintptr_t modifier;
        std::uint32_t nameHash;
        std::uint32_t field;
        std::uint32_t secondary;
        ModifierIntensity intensity;
        unsigned int lastSeen;
    };

    template <std::uint32_t... Hashes>
    bool UpdateWeather(std::uintptr_t manager, const char* name, int reduction, bool pending,
        const std::array<std::uint32_t, sizeof...(Hashes)>& fields)
    {
        if (!reduction && !pending)
            return false;

        constexpr std::size_t maxWeatherRecords = 64;
        constexpr std::size_t keyframeCount = 26;
        constexpr std::size_t fieldsPerKeyframe = 592;

        constexpr std::size_t weatherIdOffset = keyframeCount * fieldsPerKeyframe * sizeof(std::uint16_t);
        constexpr std::size_t recordSize = weatherIdOffset + 0x20;
        static_assert(recordSize == 0x7860);

        struct WeatherSnapshot
        {
            std::uint32_t id;
            std::array<std::array<WeatherIntensity, keyframeCount>, sizeof...(Hashes)> intensity;
        };

        const auto base = manager - 0x04A96E80;
        constexpr std::uint8_t expectedLayout[] = {
            0x49, 0x81, 0xC1, 0x60, 0x78, 0x00, 0x00
        };
        std::uint8_t layout[sizeof(expectedLayout)]{};
        if (!Read(base + 0x02B38930, layout, sizeof(layout)) ||
            std::memcmp(layout, expectedLayout, sizeof(layout)) != 0)
            return pending;

        std::uintptr_t table = 0;
        std::uint64_t capacity = 0;
        if (!Read(manager + 0x68, &table, sizeof(table)) || !table ||
            !Read(table - 0x10, &capacity, sizeof(capacity)) || capacity != maxWeatherRecords)
            return pending;

        static std::uintptr_t previousTable = 0;
        static std::array<WeatherSnapshot, maxWeatherRecords> saved{};
        static std::array<std::uint8_t, recordSize> record;
        if (previousTable != table)
        {
            saved = {};
            previousTable = table;
        }

        unsigned int changed = 0;
        for (std::size_t i = 0; i < saved.size(); ++i)
        {
            const auto recordAddress = table + i * recordSize;
            if (!Read(recordAddress, record.data(), record.size()))
                continue;

            std::uint32_t id = 0;
            std::memcpy(&id, record.data() + weatherIdOffset, sizeof(id));
            auto& original = saved[i];
            if (id != original.id)
                original = WeatherSnapshot{ id, {} };
            if (!id)
                continue;

            bool verified = false;
            bool recordCurrent = true;
            MEMORY_BASIC_INFORMATION region{};
            for (std::size_t field = 0; recordCurrent && field < fields.size(); ++field)
            {
                for (std::size_t keyframe = 0; keyframe < keyframeCount; ++keyframe)
                {
                    const auto offset = (keyframe * fieldsPerKeyframe + fields[field]) * sizeof(std::uint16_t);
                    const auto address = recordAddress + offset;
                    std::uint16_t value = 0;
                    std::memcpy(&value, record.data() + offset, sizeof(value));

                    auto& snapshot = original.intensity[field][keyframe];
                    if (value != snapshot.applied)
                        snapshot = { value, value };
                    const auto replacement = snapshot.Resolve(reduction, ScaleWeatherIntensity);
                    if (replacement == value)
                        continue;

                    if (!verified)
                    {
                        std::uintptr_t currentTable = 0;
                        std::uint32_t currentId = 0;
                        if (!Read(manager + 0x68, &currentTable, sizeof(currentTable)) || currentTable != table ||
                            !Read(recordAddress + weatherIdOffset, &currentId, sizeof(currentId)) || currentId != id)
                        {
                            recordCurrent = false;
                            break;
                        }
                        verified = true;
                    }

                    const auto regionStart = reinterpret_cast<std::uintptr_t>(region.BaseAddress);
                    if (address < regionStart || address - regionStart >= region.RegionSize)
                    {
                        if (!VirtualQuery(reinterpret_cast<const void*>(address), &region, sizeof(region)))
                        {
                            region = {};
                            continue;
                        }
                    }
                    if (region.State != MEM_COMMIT || (region.Protect & PAGE_GUARD) ||
                        (region.Protect & 0xFF) != PAGE_READWRITE)
                        continue;

                    if (ExchangeWeatherIntensity(address, value, replacement))
                    {
                        snapshot.applied = replacement;
                        ++changed;
                    }
                }
            }
        }

        if (changed)
        {
            char message[128]{};
            std::snprintf(message, sizeof(message),
                "[SUCCESS] %s: wrote %u base-weather values at %d%% reduction.", name, changed, reduction);
            Logger::Log(message);
        }

        for (const auto& weather : saved)
            for (const auto& field : weather.intensity)
                for (const auto& value : field)
                    if (value.original != value.applied)
                        return true;
        return false;
    }


    template <std::uint32_t... Hashes>
    void UpdateEffect(const char* name, int reduction)
    {
        static std::unordered_map<std::uintptr_t, SavedIntensity> saved;
        static int lastReduction = 0;
        static bool weatherPending = false;
        static unsigned int scan = 0;
        if (!reduction && saved.empty() && !weatherPending)
        {
            lastReduction = 0;
            return;
        }

        static const auto manager = FindManager();
        if (!manager)
        {
            static bool reportedUnsupported = false;
            if (!reportedUnsupported)
            {
                reportedUnsupported = true;
                char message[128]{};
                std::snprintf(message, sizeof(message), "[WARNING] %s: unsupported timecycle modifier manager.", name);
                Logger::Log(message);
            }
            return;
        }

        static ULONGLONG nextUpdate = 0;
        const auto now = GetTickCount64();
        if (reduction == lastReduction && now < nextUpdate)
            return;
        lastReduction = reduction;
        nextUpdate = now + 2000;

        constexpr std::array<std::uint32_t, sizeof...(Hashes)> hashes{ Hashes... };
        constexpr std::uint32_t fieldCount = 0x248;
        struct FieldDescriptor
        {
            std::uint32_t index;
            std::uint32_t hash;
            std::uint8_t other[16];
        };
        static_assert(sizeof(FieldDescriptor) == 24);

        const auto base = manager - 0x04A96E80;
        std::uintptr_t registry = 0;
        std::uint32_t count = 0;
        static std::array<FieldDescriptor, fieldCount> descriptors{};
        if (!Read(base + 0x059B769C, &count, sizeof(count)) || count == 0 ||
            !Read(base + 0x059B76A0, &registry, sizeof(registry)) || !registry)
            return;

        if (count != fieldCount || registry != base + 0x03A83F90 ||
            !Read(registry, descriptors.data(), sizeof(descriptors)))
        {
            static bool reportedRegistry = false;
            if (!reportedRegistry)
            {
                reportedRegistry = true;
                char message[160]{};
                std::snprintf(message, sizeof(message),
                    "[WARNING] %s: timecycle registry validation failed (fields=%u, expected=%u).",
                    name, count, fieldCount);
                Logger::Log(message);
            }
            return;
        }

        std::array<std::uint32_t, sizeof...(Hashes)> fields{};
        fields.fill(fieldCount);
        for (std::uint32_t i = 0; i < fieldCount; ++i)
        {
            if (descriptors[i].index != i)
                continue;
            for (std::size_t field = 0; field < hashes.size(); ++field)
                if (descriptors[i].hash == hashes[field])
                    fields[field] = i;
        }
        if (std::find(fields.begin(), fields.end(), fieldCount) != fields.end())
        {
            static bool reportedMissing = false;
            if (!reportedMissing)
            {
                reportedMissing = true;
                char message[128]{};
                std::snprintf(message, sizeof(message), "[WARNING] %s: required timecycle fields were not found.", name);
                Logger::Log(message);
            }
            return;
        }

        static bool reportedFields = false;
        if (!reportedFields)
        {
            reportedFields = true;
            char message[128]{};
            std::snprintf(message, sizeof(message),
                "[INFO] %s: resolved %zu timecycle intensity fields.", name, fields.size());
            Logger::Log(message);
        }

        weatherPending = UpdateWeather<Hashes...>(manager, name, reduction, weatherPending, fields);

        static std::array<std::uintptr_t, 4096> modifiers{};
        RecordArray list{};
        if (!Read(manager + 0x40, &list, sizeof(list)) || list.count == 0 ||
            list.count > list.capacity || list.capacity > modifiers.size() ||
            !Read(list.entries, modifiers.data(), list.count * sizeof(modifiers[0])))
            return;

        static std::array<ModifierValue, fieldCount> values{};
        unsigned int changed = 0;
        bool scanComplete = true;
        ++scan;
        for (std::size_t i = 0; i < list.count; ++i)
        {
            RecordArray entries{};
            if (!modifiers[i])
                continue;

            std::uint32_t nameHash = 0;
            if (!Read(modifiers[i], &entries, sizeof(entries)) ||
                !Read(modifiers[i] + 0x10, &nameHash, sizeof(nameHash)) ||
                entries.count > entries.capacity || entries.count > values.size() ||
                (entries.count && !Read(entries.entries, values.data(), entries.count * sizeof(values[0]))))
            {
                scanComplete = false;
                continue;
            }

            for (std::size_t j = 0; j < entries.count; ++j)
            {
                const auto& value = values[j];
                if (std::find(fields.begin(), fields.end(), value.field) == fields.end())
                    continue;

                const auto address = entries.entries + j * sizeof(values[0]);
                auto original = saved.find(address);
                if (original != saved.end() &&
                    (original->second.modifier != modifiers[i] || original->second.nameHash != nameHash ||
                        original->second.field != value.field || original->second.secondary != value.secondary))
                {
                    saved.erase(original);
                    original = saved.end();
                }

                if (original != saved.end())
                    original->second.lastSeen = scan;

                if (original != saved.end() && original->second.intensity.applied != value.intensity)
                {
                    saved.erase(original);
                    original = saved.end();
                }

                const ModifierIntensity intensity = original == saved.end() ?
                    ModifierIntensity{ value.intensity, value.intensity } : original->second.intensity;
                const auto replacement = intensity.Resolve(reduction, ScaleModifierIntensity);
                if (replacement == value.intensity)
                    continue;

                RecordArray currentList{};
                RecordArray currentEntries{};
                std::uintptr_t currentModifier = 0;
                std::uint32_t currentNameHash = 0;
                if (!Read(manager + 0x40, &currentList, sizeof(currentList)) ||
                    currentList.entries != list.entries || currentList.count != list.count ||
                    !Read(list.entries + i * sizeof(currentModifier), &currentModifier, sizeof(currentModifier)) ||
                    currentModifier != modifiers[i] || !Read(currentModifier, &currentEntries, sizeof(currentEntries)) ||
                    currentEntries.entries != entries.entries || currentEntries.count != entries.count ||
                    !Read(currentModifier + 0x10, &currentNameHash, sizeof(currentNameHash)) || currentNameHash != nameHash)
                {
                    scanComplete = false;
                    break;
                }

                const SavedIntensity snapshot{ modifiers[i], nameHash, value.field, value.secondary,
                    { intensity.original, replacement }, scan };
                auto [position, inserted] = saved.try_emplace(address, snapshot);
                if (WriteIntensity(address, value, replacement))
                {
                    if (replacement == intensity.original)
                        saved.erase(position);
                    else
                        position->second = snapshot;
                    ++changed;
                }
                else if (inserted)
                    saved.erase(position);
            }
        }

        RecordArray currentList{};
        if (scanComplete && Read(manager + 0x40, &currentList, sizeof(currentList)) &&
            currentList.entries == list.entries && currentList.count == list.count)
        {
            for (auto it = saved.begin(); it != saved.end();)
            {
                if (it->second.lastSeen != scan)
                    it = saved.erase(it);
                else
                    ++it;
            }
        }

        if (changed != 0)
        {
            char message[128]{};
            std::snprintf(message, sizeof(message),
                "[SUCCESS] %s: wrote %u loaded modifier values at %d%% reduction.", name, changed, reduction);
            Logger::Log(message);
        }
    }
    template <bool Bloom>
    void UpdateVisualSettings(bool enabled)
    {
        struct Setting
        {
            std::uint32_t hash;
            LONG value;
        };

        struct Snapshot
        {
            LONG value = 0;
            bool saved = false;
        };

        constexpr std::array<std::uint32_t, 26> bloomHashes{
            0xC9C3DC42, 0xE7D08433, 0xA4180F6E, 0x404E5357, 0x9892E071,
            0xF1B4434B, 0xB550DC1A, 0x126F7111, 0xC73347F8, 0x1024D58D,
            0x5124A371, 0x18FCF5EA, 0x9CD4F294, 0xDD606388, 0x13708671,
            0x09F4FB6F, 0x1D86B546, 0xA4EA52ED, 0x565A7701, 0x7B130762,
            0xFFB6177C, 0xD55E0C2A, 0x749BFD44, 0xDDB2912D, 0x1356EE18,
            0x90FC6A67
        };
        constexpr std::size_t airyColorCount = Bloom ? bloomHashes.size() - 5 : 0;
        constexpr std::array<std::uint32_t, 1> grainHashes{ 0xD6CD68A4 };
        const auto& hashes = [&]() -> const auto&
        {
            if constexpr (Bloom)
                return bloomHashes;
            else
                return grainHashes;
        }();
        static_assert(sizeof(Setting) == 8);

        static std::array<Snapshot, Bloom ? bloomHashes.size() : grainHashes.size()> settings{};
        static std::array<Snapshot, airyColorCount> colors{};
        static std::uintptr_t previousTable = 0;
        static bool pending = false;
        static ULONGLONG nextUpdate = 0;
        static bool wasEnabled = false;
        if (!enabled && !pending)
        {
            wasEnabled = false;
            return;
        }

        const auto now = GetTickCount64();
        if (wasEnabled == enabled && now < nextUpdate)
            return;
        wasEnabled = enabled;
        nextUpdate = now + 2000;

        static const auto manager = FindManager();
        if (!manager)
            return;
        const auto base = manager - 0x04A96E80;
        constexpr std::uint8_t loadColors[] = { 0x48, 0x8D, 0x0D, 0x74, 0xC5, 0xA6, 0x03 };
        constexpr std::uint8_t readSetting[] = {
            0x48, 0x89, 0x5C, 0x24, 0x08, 0x44, 0x0F, 0xB7, 0x59, 0x10, 0x48, 0x8B, 0x59, 0x08
        };
        std::uint8_t colorCode[sizeof(loadColors)]{};
        std::uint8_t settingCode[sizeof(readSetting)]{};
        if (!Read(base + 0x00F2B3C4, settingCode, sizeof(settingCode)) ||
            std::memcmp(settingCode, readSetting, sizeof(settingCode)) != 0)
            return;
        if constexpr (Bloom)
        {
            if (!Read(base + 0x0060B455, colorCode, sizeof(colorCode)) ||
                std::memcmp(colorCode, loadColors, sizeof(colorCode)) != 0)
                return;
        }

        unsigned int changed = 0;
        const auto updateValue = [&](std::uintptr_t address, LONG current, Snapshot& snapshot)
        {
            if (enabled ? (static_cast<std::uint32_t>(current) & 0x7FFFFFFF) == 0 : !snapshot.saved)
                return;
            if (!enabled && current != 0)
            {
                snapshot = {};
                return;
            }

            MEMORY_BASIC_INFORMATION region{};
            if (!VirtualQuery(reinterpret_cast<const void*>(address), &region, sizeof(region)) ||
                region.State != MEM_COMMIT || (region.Protect & PAGE_GUARD) ||
                (region.Protect & 0xFF) != PAGE_READWRITE)
                return;
            auto* value = reinterpret_cast<volatile LONG*>(address);
            if (InterlockedCompareExchange(value, enabled ? 0 : snapshot.value, current) != current)
                return;
            snapshot = enabled ? Snapshot{ current, true } : Snapshot{};
            ++changed;
        };

        RecordArray table{};
        if (Read(base + 0x04A96E00, &table, sizeof(table)))
        {
            if (table.entries != previousTable)
            {
                previousTable = table.entries;
                settings = {};
            }
            static std::array<Setting, 8192> records{};
            if (table.count && table.count <= table.capacity && table.count <= records.size() &&
                Read(table.entries, records.data(), table.count * sizeof(records[0])))
            {
                for (std::size_t i = 0; i < hashes.size(); ++i)
                {
                    const auto end = records.begin() + table.count;
                    const auto found = std::lower_bound(records.begin(), end, hashes[i],
                        [](const Setting& entry, std::uint32_t hash) { return entry.hash < hash; });
                    if (found != end && found->hash == hashes[i])
                    {
                        const auto address = table.entries + (found - records.begin()) * sizeof(Setting);
                        Setting current{};
                        std::uintptr_t activeTable = 0;
                        if (Read(base + 0x04A96E00, &activeTable, sizeof(activeTable)) && activeTable == table.entries &&
                            Read(address, &current, sizeof(current)) && current.hash == hashes[i])
                            updateValue(address + offsetof(Setting, value), current.value, settings[i]);
                    }
                }
            }
        }

        for (std::size_t i = 0; i < colors.size(); ++i)
        {
            const auto scale = i / 3;
            const auto channel = i % 3;
            const auto address = base + 0x040779F0 + scale * 0x10 + channel * sizeof(LONG);
            LONG current = 0;
            if (Read(address, &current, sizeof(current)))
                updateValue(address, current, colors[i]);
        }

        const auto isSaved = [](const Snapshot& snapshot) { return snapshot.saved; };
        pending = std::any_of(settings.begin(), settings.end(), isSaved) ||
            std::any_of(colors.begin(), colors.end(), isSaved);

        if (!changed)
            return;
        if constexpr (Bloom)
        {
            char message[128]{};
            std::snprintf(message, sizeof(message), enabled ?
                "[SUCCESS] DisableBloom: zeroed %u visual settings and Airy bloom color values." :
                "[SUCCESS] DisableBloom: restored %u visual settings and Airy bloom color values.", changed);
            Logger::Log(message);
        }
        else
        {
            Logger::Log(enabled ?
                "[SUCCESS] DisableFilmGrain: zeroed misc.HDRNoiseStrengthMult." :
                "[SUCCESS] DisableFilmGrain: restored misc.HDRNoiseStrengthMult.");
        }
    }

    std::atomic<float> cameraFovScale{ 1.0f };
    bool runtimeFovReady = false;
    bool ssrCoverageEnabled = false;

    constexpr unsigned int maxFovProbeSamples = 48;
    struct FovProbeSample
    {
        std::atomic<bool> ready{ false };
        ULONGLONG elapsedMs = 0;
        float original = 0.0f;
        float expanded = 0.0f;
        std::uintptr_t camera = 0;
        std::uintptr_t context = 0;
    };
    FovProbeSample fovProbeSamples[maxFovProbeSamples];
    std::atomic<bool> fovProbeActive{ false };
    std::atomic<unsigned int> fovProbeCalls{ 0 };
    std::atomic<unsigned int> fovProbeCount{ 0 };
    std::atomic<int> fovProbeLastBucket{ -999999 };
    std::atomic<ULONGLONG> fovProbeLastCapture{ 0 };
    ULONGLONG fovProbeStart = 0;
    ULONGLONG fovProbeLastPoll = 0;
    ULONGLONG fovProbeNextStatus = 10000;
    unsigned int fovProbeReported = 0;

    void CaptureFovProbe(float original, float expanded, std::uintptr_t camera, std::uintptr_t context)
    {
        if (!fovProbeActive.load(std::memory_order_acquire))
            return;
        fovProbeCalls.fetch_add(1, std::memory_order_relaxed);
        if (!std::isfinite(original) || !std::isfinite(expanded) ||
            original < 1.0f || original > 170.0f ||
            fovProbeCount.load(std::memory_order_relaxed) >= maxFovProbeSamples)
            return;
        const int bucket = static_cast<int>(original / 2.0f);
        if (bucket == fovProbeLastBucket.load(std::memory_order_relaxed))
            return;
        const ULONGLONG now = GetTickCount64();
        ULONGLONG previous = fovProbeLastCapture.load(std::memory_order_relaxed);
        if (now - previous < 200 ||
            !fovProbeLastCapture.compare_exchange_strong(previous, now, std::memory_order_acq_rel))
            return;
        fovProbeLastBucket.store(bucket, std::memory_order_relaxed);
        const unsigned int slot = fovProbeCount.fetch_add(1, std::memory_order_acq_rel);
        if (slot >= maxFovProbeSamples)
            return;
        FovProbeSample& sample = fovProbeSamples[slot];
        sample.elapsedMs = now - fovProbeStart;
        sample.original = original;
        sample.expanded = expanded;
        sample.camera = camera;
        sample.context = context;
        sample.ready.store(true, std::memory_order_release);
    }

    bool IsReadableProjectionRange(const void* address, std::size_t bytes)
    {
        MEMORY_BASIC_INFORMATION region = {};
        if (!VirtualQuery(address, &region, sizeof(region)) || region.State != MEM_COMMIT ||
            (region.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0)
            return false;
        const DWORD protection = region.Protect & 0xff;
        if (protection != PAGE_READWRITE && protection != PAGE_WRITECOPY &&
            protection != PAGE_EXECUTE_READWRITE && protection != PAGE_EXECUTE_WRITECOPY &&
            protection != PAGE_READONLY && protection != PAGE_EXECUTE_READ)
            return false;
        const std::uintptr_t start = reinterpret_cast<std::uintptr_t>(address);
        const std::uintptr_t regionEnd = reinterpret_cast<std::uintptr_t>(region.BaseAddress) + region.RegionSize;
        return regionEnd >= start && bytes <= regionEnd - start;
    }

    constexpr std::uint32_t fovConstructorCallRva = 0x003182AFu;
    constexpr std::uint32_t fovConstructorRva = 0x026F50E4u;
    constexpr std::uint32_t fovWriteRva = 0x026F518Cu;
    constexpr std::uint32_t fovInputRva = 0x026F5108u;
    constexpr std::uint32_t fovProjectionReadRva = 0x026F658Au;
    constexpr std::uint8_t originalFovProjectionRead[] = { 0xF3, 0x0F, 0x10, 0x83, 0x4C, 0x06, 0x00, 0x00 };
    constexpr std::uint8_t patchedFovProjectionRead[] = { 0xF3, 0x0F, 0x10, 0x83, 0x40, 0x06, 0x00, 0x00 };
    std::uint8_t* fovProjectionReadSite = nullptr;
    constexpr std::uint8_t originalFovWrite[] = { 0xF3, 0x0F, 0x11, 0xB9, 0x40, 0x06, 0x00, 0x00 };
    constexpr std::uint8_t originalFovInput[] = { 0x0F, 0x28, 0xF9 };
    constexpr std::size_t fovCallLength = 5;
    std::uint8_t* fovCallSite = nullptr;
    std::uint8_t originalFovCall[fovCallLength] = {};
    std::uint8_t fovCallPatch[fovCallLength] = {};
    void* fovRelay = nullptr;
    float ExpandCameraFov(float original, std::uintptr_t camera, std::uintptr_t context)
    {
        if (!std::isfinite(original) || original < 1.0f || original > 170.0f)
        {
            CaptureFovProbe(original, original, camera, context);
            return original;
        }
        float result = original;
        const float fovScale = cameraFovScale.load(std::memory_order_relaxed);
        if (fovScale != 1.0f)
        {
            constexpr float radiansPerDegree = 0.017453292519943295769f;
            constexpr float degreesPerRadian = 57.295779513082320877f;
            const float adjusted = 2.0f * std::atan(std::tan(result * radiansPerDegree * 0.5f) *
                fovScale) * degreesPerRadian;
            if (std::isfinite(adjusted) && adjusted >= 1.0f && adjusted < 175.0f)
                result = adjusted;
        }
        CaptureFovProbe(original, result, camera, context);
        return result;
    }

    void* AllocateFovRelay(std::uintptr_t target)
    {
        SYSTEM_INFO system = {};
        GetSystemInfo(&system);
        const std::uintptr_t granularity = system.dwAllocationGranularity;
        const std::uintptr_t center = target & ~(granularity - 1u);
        for (std::uintptr_t offset = 0; offset <= 0x40000000u; offset += granularity)
        {
            for (unsigned int side = 0; side < 2; ++side)
            {
                if (!offset && side)
                    continue;
                if (side == 0 && center > (std::numeric_limits<std::uintptr_t>::max)() - offset)
                    continue;
                if (side == 1 && center < offset)
                    continue;
                const std::uintptr_t address = side ? center - offset : center + offset;
                const std::int64_t distance = static_cast<std::int64_t>(address) -
                    static_cast<std::int64_t>(target + 5);
                if (distance < (std::numeric_limits<std::int32_t>::min)() ||
                    distance > (std::numeric_limits<std::int32_t>::max)())
                    continue;
                void* block = VirtualAlloc(reinterpret_cast<void*>(address), 4096,
                    MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
                if (block)
                    return block;
            }
        }
        return nullptr;
    }

    bool InstallCameraFovHook()
    {
        const auto* base = reinterpret_cast<const std::uint8_t*>(GetModuleHandleW(nullptr));
        if (!base)
            return false;
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
        if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew < 0)
            return false;
        const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
        if (nt->Signature != IMAGE_NT_SIGNATURE || nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC ||
            nt->FileHeader.TimeDateStamp != 0x65EEC92Eu || nt->OptionalHeader.SizeOfImage != 0x07397600u ||
            fovConstructorCallRva > nt->OptionalHeader.SizeOfImage - fovCallLength ||
            fovWriteRva > nt->OptionalHeader.SizeOfImage - sizeof(originalFovWrite) ||
            fovInputRva > nt->OptionalHeader.SizeOfImage - sizeof(originalFovInput) ||
            fovProjectionReadRva > nt->OptionalHeader.SizeOfImage - sizeof(originalFovProjectionRead))
            return false;

        auto* site = const_cast<std::uint8_t*>(base + fovConstructorCallRva);
        const auto* fovInput = base + fovInputRva;
        const auto* fovWrite = base + fovWriteRva;
        const auto* projectionRead = base + fovProjectionReadRva;
        if (!IsReadableProjectionRange(site, fovCallLength) ||
            !IsReadableProjectionRange(fovInput, sizeof(originalFovInput)) ||
            !IsReadableProjectionRange(fovWrite, sizeof(originalFovWrite)) ||
            !IsReadableProjectionRange(projectionRead, sizeof(originalFovProjectionRead)) ||
            site[0] != 0xE8 ||
            std::memcmp(fovInput, originalFovInput, sizeof(originalFovInput)) != 0 ||
            std::memcmp(fovWrite, originalFovWrite, sizeof(originalFovWrite)) != 0 ||
            std::memcmp(projectionRead, originalFovProjectionRead, sizeof(originalFovProjectionRead)) != 0)
            return false;

        std::int32_t originalDisplacement = 0;
        std::memcpy(&originalDisplacement, site + 1, sizeof(originalDisplacement));
        const auto originalTarget = reinterpret_cast<std::uintptr_t>(site + fovCallLength) +
            static_cast<std::intptr_t>(originalDisplacement);
        if (originalTarget != reinterpret_cast<std::uintptr_t>(base + fovConstructorRva))
            return false;

        void* relay = AllocateFovRelay(reinterpret_cast<std::uintptr_t>(site));
        if (!relay)
            return false;

        std::vector<std::uint8_t> code;
        code.reserve(256);
        const auto emit = [&code](std::initializer_list<std::uint8_t> bytes)
        {
            code.insert(code.end(), bytes.begin(), bytes.end());
        };
        const auto emitAddress = [&code](std::uintptr_t address)
        {
            const auto* bytes = reinterpret_cast<const std::uint8_t*>(&address);
            code.insert(code.end(), bytes, bytes + sizeof(address));
        };

        emit({ 0x9C, 0x50, 0x51, 0x52, 0x41, 0x50, 0x41, 0x51, 0x41, 0x52, 0x41, 0x53, 0x55 });
        emit({ 0x48, 0x89, 0xE5, 0x48, 0x83, 0xE4, 0xF0, 0x48, 0x81, 0xEC, 0x80, 0x00, 0x00, 0x00 });
        for (std::uint8_t index = 0; index < 6; ++index)
            emit({ 0xF3, 0x0F, 0x7F, static_cast<std::uint8_t>(0x44 + index * 8),
                0x24, static_cast<std::uint8_t>(0x20 + index * 16) });
        emit({ 0x48, 0x89, 0xCA, 0x49, 0x89, 0xF8 });
        emit({ 0xF3, 0x0F, 0x10, 0xC1, 0x48, 0xB8 });
        emitAddress(reinterpret_cast<std::uintptr_t>(&ExpandCameraFov));
        emit({ 0xFF, 0xD0, 0xF3, 0x0F, 0x11, 0x44, 0x24, 0x30 });
        for (std::uint8_t index = 0; index < 6; ++index)
            emit({ 0xF3, 0x0F, 0x6F, static_cast<std::uint8_t>(0x44 + index * 8),
                0x24, static_cast<std::uint8_t>(0x20 + index * 16) });
        emit({ 0x48, 0x89, 0xEC, 0x5D, 0x41, 0x5B, 0x41, 0x5A, 0x41, 0x59, 0x41, 0x58, 0x5A, 0x59,
            0x58, 0x9D, 0xFF, 0x25, 0x00, 0x00, 0x00, 0x00 });
        emitAddress(originalTarget);

        if (code.size() > 4096)
        {
            VirtualFree(relay, 0, MEM_RELEASE);
            return false;
        }
        std::memcpy(relay, code.data(), code.size());
        DWORD relayProtection = 0;
        if (!VirtualProtect(relay, 4096, PAGE_EXECUTE_READ, &relayProtection) ||
            !FlushInstructionCache(GetCurrentProcess(), relay, code.size()))
        {
            VirtualFree(relay, 0, MEM_RELEASE);
            return false;
        }

        const std::int64_t displacement = static_cast<std::int64_t>(reinterpret_cast<std::uintptr_t>(relay)) -
            static_cast<std::int64_t>(reinterpret_cast<std::uintptr_t>(site + fovCallLength));
        if (displacement < (std::numeric_limits<std::int32_t>::min)() ||
            displacement > (std::numeric_limits<std::int32_t>::max)())
        {
            VirtualFree(relay, 0, MEM_RELEASE);
            return false;
        }
        const std::int32_t relative = static_cast<std::int32_t>(displacement);
        std::uint8_t patch[fovCallLength] = { 0xE8, 0, 0, 0, 0 };
        std::memcpy(patch + 1, &relative, sizeof(relative));
        DWORD oldProtection = 0;
        if (!VirtualProtect(site, sizeof(patch), PAGE_EXECUTE_READWRITE, &oldProtection))
        {
            VirtualFree(relay, 0, MEM_RELEASE);
            return false;
        }
        if (site[0] != 0xE8 || std::memcmp(site + 1, &originalDisplacement, sizeof(originalDisplacement)) != 0)
        {
            DWORD ignored = 0;
            VirtualProtect(site, sizeof(patch), oldProtection, &ignored);
            VirtualFree(relay, 0, MEM_RELEASE);
            return false;
        }
        std::memcpy(originalFovCall, site, fovCallLength);
        std::memcpy(site, patch, sizeof(patch));
        const bool flushed = FlushInstructionCache(GetCurrentProcess(), site, sizeof(patch)) != FALSE;
        DWORD ignored = 0;
        const bool restored = VirtualProtect(site, sizeof(patch), oldProtection, &ignored) != FALSE;
        if (!flushed || !restored)
        {
            bool rolledBack = false;
            DWORD writable = 0;
            if (VirtualProtect(site, sizeof(patch), PAGE_EXECUTE_READWRITE, &writable))
            {
                if (std::memcmp(site, patch, sizeof(patch)) == 0)
                {
                    std::memcpy(site, originalFovCall, sizeof(originalFovCall));
                    rolledBack = FlushInstructionCache(GetCurrentProcess(), site, sizeof(patch)) != FALSE;
                }
                VirtualProtect(site, sizeof(patch), oldProtection, &ignored);
            }
            if (rolledBack)
                VirtualFree(relay, 0, MEM_RELEASE);
            else
            {
                fovCallSite = site;
                fovRelay = relay;
                std::memcpy(fovCallPatch, patch, sizeof(patch));
                Logger::Log("[WARNING] CameraFOVOffset: constructor call rollback could not be confirmed; relay retained for safety.");
            }
            return false;
        }
        fovCallSite = site;
        fovRelay = relay;
        std::memcpy(fovCallPatch, patch, sizeof(patch));
        return true;
    }

    void RemoveCameraFovHook()
    {
        if (!fovCallSite)
            return;
        DWORD protection = 0;
        if (!VirtualProtect(fovCallSite, fovCallLength, PAGE_EXECUTE_READWRITE, &protection))
            return;
        const bool owned = std::memcmp(fovCallSite, fovCallPatch, sizeof(fovCallPatch)) == 0;
        if (owned)
        {
            std::memcpy(fovCallSite, originalFovCall, sizeof(originalFovCall));
            FlushInstructionCache(GetCurrentProcess(), fovCallSite, sizeof(originalFovCall));
        }
        DWORD ignored = 0;
        VirtualProtect(fovCallSite, fovCallLength, protection, &ignored);
        fovCallSite = nullptr;
        if (owned && fovRelay)
            VirtualFree(fovRelay, 0, MEM_RELEASE);
        fovRelay = nullptr;
    }

    bool InstallCameraProjectionPatch()
    {
        if (fovProjectionReadSite)
            return false;
        const auto* base = reinterpret_cast<const std::uint8_t*>(GetModuleHandleW(nullptr));
        if (!base)
            return false;
        auto* site = const_cast<std::uint8_t*>(base + fovProjectionReadRva);
        if (!IsReadableProjectionRange(site, sizeof(originalFovProjectionRead)) ||
            std::memcmp(site, originalFovProjectionRead, sizeof(originalFovProjectionRead)) != 0)
            return false;
        DWORD protection = 0;
        if (!VirtualProtect(site, sizeof(originalFovProjectionRead), PAGE_EXECUTE_READWRITE, &protection))
            return false;
        if (std::memcmp(site, originalFovProjectionRead, sizeof(originalFovProjectionRead)) != 0)
        {
            DWORD ignored = 0;
            VirtualProtect(site, sizeof(originalFovProjectionRead), protection, &ignored);
            return false;
        }
        site[4] = patchedFovProjectionRead[4];
        fovProjectionReadSite = site;
        const bool flushed = FlushInstructionCache(GetCurrentProcess(), site, sizeof(patchedFovProjectionRead)) != FALSE;
        DWORD ignored = 0;
        const bool restored = VirtualProtect(site, sizeof(patchedFovProjectionRead), protection, &ignored) != FALSE;
        return flushed && restored &&
            std::memcmp(site, patchedFovProjectionRead, sizeof(patchedFovProjectionRead)) == 0;
    }

    bool RemoveCameraProjectionPatch()
    {
        if (!fovProjectionReadSite)
            return true;
        DWORD protection = 0;
        if (!VirtualProtect(fovProjectionReadSite, sizeof(patchedFovProjectionRead), PAGE_EXECUTE_READWRITE, &protection))
            return false;
        const bool owned = std::memcmp(fovProjectionReadSite, patchedFovProjectionRead, sizeof(patchedFovProjectionRead)) == 0;
        bool flushed = false;
        if (owned)
        {
            fovProjectionReadSite[4] = originalFovProjectionRead[4];
            flushed = FlushInstructionCache(GetCurrentProcess(), fovProjectionReadSite, sizeof(originalFovProjectionRead)) != FALSE;
        }
        DWORD ignored = 0;
        const bool restored = VirtualProtect(fovProjectionReadSite, sizeof(originalFovProjectionRead), protection, &ignored) != FALSE;
        if (restored && std::memcmp(fovProjectionReadSite, originalFovProjectionRead, sizeof(originalFovProjectionRead)) == 0)
            fovProjectionReadSite = nullptr;
        return owned && flushed && restored;
    }
}

namespace Main::Display
{
    void UpdateTimecycleEffects(bool vignetteEnabled, bool bloomEnabled, bool chromaticAberrationEnabled,
        bool filmGrainEnabled, int colorCorrectionReduction)
    {
        UpdateEffect<0xC51C8494>("DisableVignette", vignetteEnabled ? 100 : 0);
        UpdateEffect<0x5023E4B8, 0x2598D888>("DisableBloom", bloomEnabled ? 100 : 0);
        UpdateVisualSettings<true>(bloomEnabled);
        UpdateEffect<0xB0709481, 0xBC790EB8>("DisableChromaticAberration", chromaticAberrationEnabled ? 100 : 0);
        UpdateEffect<0x55B54020>("ReduceColorCorrection", colorCorrectionReduction);
        UpdateEffect<0xAA4D2860>("DisableFilmGrain", filmGrainEnabled ? 100 : 0);
        UpdateVisualSettings<false>(filmGrainEnabled);
    }

    void UpdateScreenSpaceShadows(bool disabled)
    {
        constexpr std::array<std::uintptr_t, 3> opacityOffsets{ 0xDE0, 0xE08, 0xE30 };
        static std::array<LONG, opacityOffsets.size()> saved{};
        static bool lastDisabled = false;
        static ULONGLONG nextCheck = 0;
        if (!disabled && std::all_of(saved.begin(), saved.end(), [](LONG value) { return value == 0; }))
        {
            lastDisabled = false;
            return;
        }

        const auto now = GetTickCount64();
        if (disabled == lastDisabled && now < nextCheck)
            return;
        lastDisabled = disabled;
        nextCheck = now + 250;

        static const auto shadowSettings = []() -> std::uintptr_t
        {
            if (!FindManager())
                return 0;
            const auto base = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
            constexpr std::uint8_t applyQuality[]{
                0xF3, 0x0F, 0x10, 0x4B, 0x40, 0x48, 0x8D, 0x0D, 0x5C, 0x2F, 0xB0, 0x03,
                0xE8, 0xBF, 0xF3, 0x07, 0x00
            };
            constexpr std::uint8_t writeOpacity[]{
                0xF3, 0x0F, 0x11, 0x49, 0x10, 0x48, 0x83, 0xC1, 0x28, 0x49, 0x83, 0xE8, 0x01, 0x75, 0x85, 0xC3
            };
            constexpr std::uint8_t readPedOpacity[]{ 0xF3, 0x44, 0x0F, 0x59, 0xAF, 0x30, 0x0E, 0x00, 0x00 };
            const auto matches = [base](std::uintptr_t rva, const auto& expected)
            {
                std::uint8_t actual[sizeof(expected)]{};
                return Read(base + rva, actual, sizeof(actual)) &&
                    std::memcmp(actual, expected, sizeof(actual)) == 0;
            };
            if (!matches(0x00568F78, applyQuality) || !matches(0x005E83D4, writeOpacity) ||
                !matches(0x005EEE43, readPedOpacity))
                return 0;
            return base + 0x0406BEE0;
        }();
        if (!shadowSettings)
        {
            static bool warned = false;
            if (!warned)
            {
                Logger::Log("[WARNING] DisableScreenSpaceShadows: directional shadow settings could not be validated.");
                warned = true;
            }
            return;
        }

        static bool accessWarning = false;
        bool inaccessible = false;
        unsigned int changed = 0;
        for (std::size_t i = 0; i < opacityOffsets.size(); ++i)
        {
            const auto address = shadowSettings + opacityOffsets[i];
            LONG current = 0;
            MEMORY_BASIC_INFORMATION region{};
            const auto queried = VirtualQuery(reinterpret_cast<const void*>(address), &region, sizeof(region));
            const auto protection = region.Protect & 0xFF;
            if (!queried || region.State != MEM_COMMIT || (region.Protect & PAGE_GUARD) ||
                (protection != PAGE_READWRITE && protection != PAGE_EXECUTE_READWRITE) ||
                !Read(address, &current, sizeof(current)))
            {
                inaccessible = true;
                continue;
            }

            float opacity = 0.0f;
            std::memcpy(&opacity, &current, sizeof(opacity));
            if (!disabled && current != 0)
                saved[i] = 0;
            if (disabled ? !std::isfinite(opacity) || opacity <= 0.0f : saved[i] == 0)
                continue;

            auto* value = reinterpret_cast<volatile LONG*>(address);
            if (InterlockedCompareExchange(value, disabled ? 0 : saved[i], current) != current)
                continue;

            saved[i] = disabled ? current : 0;
            ++changed;
        }

        if (inaccessible && !accessWarning)
            Logger::Log("[WARNING] DisableScreenSpaceShadows: one or more directional shadow opacity values are inaccessible; will retry.");
        accessWarning = inaccessible;

        if (changed)
        {
            char message[128]{};
            std::snprintf(message, sizeof(message), disabled ?
                "[SUCCESS] DisableScreenSpaceShadows: zeroed %u directional shadow opacity values." :
                "[SUCCESS] DisableScreenSpaceShadows: restored %u directional shadow opacity values.", changed);
            Logger::Log(message);
        }
    }

    void UpdateCompositeDithering(bool enabled)
    {
        static bool applied = false;
        static bool warned = false;
        if (enabled == applied)
        {
            warned = false;
            return;
        }

        static const auto manager = FindManager();
        if (!manager)
        {
            if (!warned)
                Logger::Log("[WARNING] DisableCompositeDithering: unsupported game build.");
            warned = true;
            return;
        }

        const auto base = manager - 0x04A96E80;
        constexpr std::uintptr_t firstOffset = 0x005E4408;
        constexpr std::uintptr_t secondOffset = 0x005E4428;
        constexpr LONG64 firstOriginal = 0xF3CB8B44DA140F00;
        constexpr LONG64 secondOriginal = 0x41C2140F44202444;
        constexpr LONG64 firstDisabled = 0xF3CB8B44DB570F00;
        constexpr LONG64 secondDisabled = 0x41C0570F45202444;
        const LONG64 firstBefore = enabled ? firstOriginal : firstDisabled;
        const LONG64 secondBefore = enabled ? secondOriginal : secondDisabled;
        const LONG64 firstAfter = enabled ? firstDisabled : firstOriginal;
        const LONG64 secondAfter = enabled ? secondDisabled : secondOriginal;
        auto* first = reinterpret_cast<LONG64*>(base + firstOffset);
        auto* second = reinterpret_cast<LONG64*>(base + secondOffset);
        constexpr auto span = secondOffset - firstOffset + sizeof(LONG64);

        LONG64 firstCurrent = 0;
        LONG64 secondCurrent = 0;
        auto reportFailure = [&]()
        {
            if (!warned)
                Logger::Log("[WARNING] DisableCompositeDithering: could not change the composite dither upload.");
            warned = true;
        };
        if (!Read(base + firstOffset, &firstCurrent, sizeof(firstCurrent)) ||
            !Read(base + secondOffset, &secondCurrent, sizeof(secondCurrent)) ||
            firstCurrent != firstBefore || secondCurrent != secondBefore)
        {
            reportFailure();
            return;
        }

        DWORD oldProtection = 0;
        if (!VirtualProtect(first, span, PAGE_EXECUTE_READWRITE, &oldProtection))
        {
            reportFailure();
            return;
        }

        const bool firstChanged = InterlockedCompareExchange64(first, firstAfter, firstBefore) == firstBefore;
        const bool secondChanged = firstChanged &&
            InterlockedCompareExchange64(second, secondAfter, secondBefore) == secondBefore;
        if (firstChanged && !secondChanged)
            InterlockedCompareExchange64(first, firstBefore, firstAfter);

        const bool flushed = FlushInstructionCache(GetCurrentProcess(), first, span) != FALSE;
        DWORD ignored = 0;
        const bool restored = VirtualProtect(first, span, oldProtection, &ignored) != FALSE;
        if (!secondChanged)
        {
            reportFailure();
            return;
        }

        applied = enabled;
        warned = false;
        if (!flushed || !restored)
            Logger::Log("[WARNING] DisableCompositeDithering: upload changed, but code cache or protection restoration failed.");
        else
            Logger::Log(enabled ?
                "[SUCCESS] DisableCompositeDithering: zeroed composite dither amplitudes." :
                "[SUCCESS] DisableCompositeDithering: restored composite dither amplitudes.");
    }

    void ReportCameraStartupStatus()
    {
        if (!Logger::IsDebugEnabled())
            return;
        if (fovCallSite && cameraFovScale.load(std::memory_order_relaxed) != 1.0f)
        {
            fovProbeStart = GetTickCount64();
            fovProbeLastPoll = fovProbeStart;
            fovProbeActive.store(true, std::memory_order_release);
            Logger::Debug("CameraFOVOffset: FOV probe active for 90s (no camera changes).");
        }
    }

    void UpdateCameraFovDiagnostics()
    {
        if (!fovProbeActive.load(std::memory_order_acquire))
            return;
        const ULONGLONG now = GetTickCount64();
        if (now - fovProbeLastPoll < 500)
            return;
        fovProbeLastPoll = now;
        unsigned int published = fovProbeCount.load(std::memory_order_acquire);
        if (published > maxFovProbeSamples)
            published = maxFovProbeSamples;
        while (fovProbeReported < published &&
            fovProbeSamples[fovProbeReported].ready.load(std::memory_order_acquire))
        {
            const FovProbeSample& sample = fovProbeSamples[fovProbeReported];
            char message[256] = {};
            std::snprintf(message, sizeof(message),
                "CameraFOVOffset: FOV sample #%u at +%llums original=%.3f adjusted=%.3f camera=%p context=%p.",
                fovProbeReported + 1, static_cast<unsigned long long>(sample.elapsedMs),
                sample.original, sample.expanded, reinterpret_cast<void*>(sample.camera),
                reinterpret_cast<void*>(sample.context));
            Logger::Debug(message);
            ++fovProbeReported;
        }
        const ULONGLONG elapsed = now - fovProbeStart;
        if (elapsed >= fovProbeNextStatus || published >= maxFovProbeSamples || elapsed >= 90000)
        {
            char message[200] = {};
            std::snprintf(message, sizeof(message),
                "CameraFOVOffset: FOV probe +%llums calls=%u captured=%u reported=%u.",
                static_cast<unsigned long long>(elapsed), fovProbeCalls.load(),
                published, fovProbeReported);
            Logger::Debug(message);
            fovProbeNextStatus = elapsed + 10000;
            if (published >= maxFovProbeSamples || elapsed >= 90000)
                fovProbeActive.store(false, std::memory_order_release);
        }
    }

    void InitializeCameraFovOffset(bool modEnabled, float fovOffset)
    {
        if (!modEnabled)
            return;
        if (!std::isfinite(fovOffset))
            fovOffset = 0.0f;

        const float offset = std::clamp(fovOffset, -5.0f, 10.0f);
        runtimeFovReady = InstallCameraFovHook();
        if (!runtimeFovReady)
        {
            if (offset != 0.0f)
                Logger::Log("[WARNING] CameraFOVOffset: FOV constructor call hook rejected by build, instruction validation, or memory protection.");
            return;
        }

        if (offset == 0.0f)
            return;

        if (!InstallCameraProjectionPatch())
        {
            if (!RemoveCameraProjectionPatch())
                Logger::Log("[WARNING] CameraFOVOffset: projection patch rollback could not be confirmed.");
            runtimeFovReady = false;
            RemoveCameraFovHook();
            Logger::Log("[WARNING] CameraFOVOffset: projection FOV read patch rejected; constructor hook rollback attempted.");
            return;
        }

        const float scale = std::pow(1.25f, offset);
        cameraFovScale.store(scale, std::memory_order_relaxed);
        char message[192] = {};
        std::snprintf(message, sizeof(message),
            "[INFO] CameraFOVOffset: strength=%+.2f, FOV scale=%.3f, constructor=on, projection=on.",
            offset, scale);
        Logger::Log(message);
    }

    void ApplyCameraFovOffset(float offset)
    {
        if (!std::isfinite(offset))
            return;
        offset = std::clamp(offset, -5.0f, 10.0f);
        if (!runtimeFovReady)
        {
            Logger::Log("[WARNING] CameraFOVOffset: live FOV hook is unavailable.");
            return;
        }

        if (offset != 0.0f)
        {
            if (!fovProjectionReadSite && !InstallCameraProjectionPatch())
            {
                RemoveCameraProjectionPatch();
                Logger::Log("[WARNING] CameraFOVOffset: projection patch rejected; offset not changed.");
                return;
            }
            cameraFovScale.store(std::pow(1.25f, offset), std::memory_order_relaxed);
        }
        else
        {
            cameraFovScale.store(1.0f, std::memory_order_relaxed);
            if (!RemoveCameraProjectionPatch())
                Logger::Log("[WARNING] CameraFOVOffset: projection read restoration could not be confirmed.");
        }
    }

    void ShutdownCamera()
    {
        runtimeFovReady = false;
        fovProbeActive.store(false, std::memory_order_release);
        if (!RemoveCameraProjectionPatch())
            Logger::Log(ssrCoverageEnabled ?
                "[WARNING] CameraFOVOffset: projection FOV read could not be restored during shutdown." :
                "[WARNING] CameraFOVOffset: projection FOV read could not be restored during shutdown.");
        RemoveCameraFovHook();
    }
}
