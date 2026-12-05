#include "Camera.h"
#include "../Headers/NotifStats.h"
#include "../../Headers/Logger.h"
#include "main.h"
#include <windows.h>
#include <shlobj.h>
#include <algorithm>
#include <atomic>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <cwchar>
#include <iterator>
#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

#pragma comment(lib, "shell32.lib")

namespace
{
    constexpr std::uintptr_t smoothingCameraVtableRva = 0x337EA90;
    constexpr std::uint32_t smoothingModifierHash = 0x1385680D;
    constexpr std::uint32_t underFireModifierHash = 0xC9B22720;
    constexpr std::uintptr_t jointShakeVtableRva = 0x337DF30;
    constexpr std::uintptr_t firstPersonCameraVtableRva = 0x337E770;
    constexpr std::uintptr_t underFireVtableRva = 0x337E170;
    constexpr std::uintptr_t gameplayDirectorVtableRva = 0x337EF80;
    constexpr std::size_t smoothingScanBytes = 8 * 1024 * 1024;

    struct CameraModifierList
    {
        std::uint32_t* entries;
        std::uint16_t count;
        std::uint16_t capacity;
    };

    bool smoothingDisabled = false;
    bool swayReductionEnabled = false;
    bool headBobReductionEnabled = false;
    bool shakeReductionEnabled = false;
    bool motionMetadataSupported = false;
    bool motionScanPending = false;
    bool motionGameplaySeen = false;
    enum class CameraMotion { HeadBob, Sway, Shake };
    struct CameraMotionField
    {
        std::size_t offset;
        float original;
        float patched;
    };
    struct CameraMotionPatch
    {
        CameraMotion feature;
        std::uintptr_t address;
        std::array<std::uintptr_t, 2> identity;
        std::vector<CameraMotionField> fields;
    };
    std::vector<CameraMotionPatch> cameraMotionPatches;
    std::uintptr_t smoothingScanCursor = 0;
    std::vector<std::uintptr_t> smoothingScanBuffer;
    struct CameraSmoothingTarget
    {
        std::uint32_t cameraHash;
        std::uint32_t modifierSequence[5];
        bool supportsUnderFire;
        std::uintptr_t camera = 0;
        CameraModifierList* list = nullptr;
        CameraModifierList original{};
        std::vector<std::uint32_t> entries;
    };

    CameraSmoothingTarget smoothingTargets[] = {
        { 0xFBE36564, { 0xD9A293BF, 0x52264339, smoothingModifierHash, 0x1DFC2FC7, underFireModifierHash }, true },
        { 0xB611DAF3, { 0xA93D4712, 0x52264339, smoothingModifierHash, 0x85B59D8B, 0x19149792 }, false }
    };

    bool ShouldFilterCameraModifier(const CameraSmoothingTarget& target, std::uint32_t hash)
    {
        return (smoothingDisabled && hash == smoothingModifierHash) ||
            (swayReductionEnabled && target.supportsUnderFire && hash == underFireModifierHash);
    }

    bool NeedsCameraModifierPatch(const CameraSmoothingTarget& target)
    {
        return !target.list && (smoothingDisabled || (swayReductionEnabled && target.supportsUnderFire));
    }

    bool HasCameraSmoothingWork()
    {
        return smoothingScanCursor != UINTPTR_MAX &&
            (motionScanPending ||
                std::any_of(std::begin(smoothingTargets), std::end(smoothingTargets), NeedsCameraModifierPatch));
    }

    bool ReadCameraMemory(const void* address, void* output, std::size_t size)
    {
        SIZE_T read = 0;
        return ReadProcessMemory(GetCurrentProcess(), address, output, size, &read) && read == size;
    }

    bool WriteCameraMemory(void* address, const void* input, std::size_t size)
    {
        SIZE_T written = 0;
        return WriteProcessMemory(GetCurrentProcess(), address, input, size, &written) && written == size;
    }

    bool IsSupportedMotionImage()
    {
        const auto image = reinterpret_cast<const std::uint8_t*>(GetModuleHandleW(nullptr));
        if (!image)
            return false;
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(image);
        if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew <= 0 || dos->e_lfanew > 0x1000)
            return false;
        const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(image + dos->e_lfanew);
        return nt->Signature == IMAGE_NT_SIGNATURE && nt->FileHeader.Machine == IMAGE_FILE_MACHINE_AMD64 &&
            nt->FileHeader.TimeDateStamp == 0x65EEC92E && nt->OptionalHeader.SizeOfImage == 0x7397600;
    }

    void ApplyCameraMotionFields(CameraMotion feature, std::uintptr_t address, const char* profile,
        float scale, std::initializer_list<std::size_t> offsets)
    {
        if (std::any_of(cameraMotionPatches.begin(), cameraMotionPatches.end(), [=](const CameraMotionPatch& patch) {
                return patch.feature == feature && patch.address == address;
            }))
            return;

        CameraMotionPatch patch{ feature, address, {}, {} };
        if (!ReadCameraMemory(reinterpret_cast<const void*>(address), patch.identity.data(), sizeof(patch.identity)))
            return;

        for (const auto offset : offsets)
        {
            float value = 0.0f;
            if (!ReadCameraMemory(reinterpret_cast<const void*>(address + offset), &value, sizeof(value)) ||
                !std::isfinite(value) || value < 0.0f || value > 100.0f)
                return;
            if (value != 0.0f)
                patch.fields.push_back({ offset, value, value * scale });
        }

        if (patch.fields.empty())
            return;

        cameraMotionPatches.push_back(std::move(patch));
        auto& fields = cameraMotionPatches.back().fields;
        auto field = fields.begin();
        for (; field != fields.end(); ++field)
        {
            if (!WriteCameraMemory(reinterpret_cast<void*>(address + field->offset),
                    &field->patched, sizeof(field->patched)))
                break;
        }
        if (field != fields.end())
        {
            fields.erase(field, fields.end());
            fields.erase(std::remove_if(fields.begin(), fields.end(), [address](const CameraMotionField& written) {
                auto* fieldAddress = reinterpret_cast<void*>(address + written.offset);
                float current = 0.0f;
                return !ReadCameraMemory(fieldAddress, &current, sizeof(current)) || current != written.patched ||
                    WriteCameraMemory(fieldAddress, &written.original, sizeof(written.original));
            }), fields.end());
            Logger::Log("[WARNING] Camera: motion profile write stopped before all fields were applied.");
            if (fields.empty())
                cameraMotionPatches.pop_back();
            return;
        }

        if (Logger::IsDebugEnabled())
        {
            char message[192]{};
            std::snprintf(message, sizeof(message), "Camera: %s profile=%08X fields=%zu scale=%.2f.",
                profile, static_cast<unsigned>(cameraMotionPatches.back().identity[1]), fields.size(), scale);
            Logger::Debug(message);
        }
    }

    void RestoreCameraMotion(CameraMotion feature)
    {
        cameraMotionPatches.erase(std::remove_if(cameraMotionPatches.begin(), cameraMotionPatches.end(),
            [feature](CameraMotionPatch& patch) {
                if (patch.feature != feature)
                    return false;

                std::array<std::uintptr_t, 2> identity{};
                if (!ReadCameraMemory(reinterpret_cast<const void*>(patch.address), identity.data(), sizeof(identity)) ||
                    identity != patch.identity)
                    return true;

                auto& fields = patch.fields;
                fields.erase(std::remove_if(fields.begin(), fields.end(), [&patch](const CameraMotionField& field) {
                    auto* address = reinterpret_cast<void*>(patch.address + field.offset);
                    float current = 0.0f;
                    return !ReadCameraMemory(address, &current, sizeof(current)) || current != field.patched ||
                        WriteCameraMemory(address, &field.original, sizeof(field.original));
                }), fields.end());
                if (!fields.empty())
                    Logger::Log("[WARNING] Camera: could not restore all motion fields.");
                return fields.empty();
            }), cameraMotionPatches.end());
    }

    bool CameraMetadataHasVtable(std::uintptr_t address, std::uintptr_t expected)
    {
        std::uintptr_t vtable = 0;
        return ReadCameraMemory(reinterpret_cast<const void*>(address), &vtable, sizeof(vtable)) && vtable == expected;
    }

    void ApplyCameraMotionProfile(std::uintptr_t image, std::uintptr_t address,
        std::uintptr_t vtable, std::uint32_t hash)
    {
        if (!motionMetadataSupported || !hash)
            return;

        const auto memberIs = [=](std::size_t offset, std::uintptr_t rva) {
            return CameraMetadataHasVtable(address + offset, image + rva);
        };

        if (vtable == image + firstPersonCameraVtableRva)
        {
            if (!(headBobReductionEnabled || swayReductionEnabled || shakeReductionEnabled) ||
                !memberIs(0x220, 0x337E2A0) ||
                !memberIs(0x238, 0x337E280) || !memberIs(0x250, 0x337E290) ||
                !memberIs(0x280, 0x337E290) || !memberIs(0x2B0, 0x337E290) ||
                !memberIs(0x2E0, 0x337E280) || !memberIs(0x2F8, 0x337E290) ||
                !memberIs(0x328, 0x337E280) || !memberIs(0x340, 0x337E280))
                return;

            if (headBobReductionEnabled)
                ApplyCameraMotionFields(CameraMotion::HeadBob, address, "first-person locomotion", 0.0f,
                    { 0x264, 0x268, 0x294, 0x298, 0x2C4, 0x2C8, 0x30C, 0x310, 0x334, 0x34C });
            if (swayReductionEnabled)
                ApplyCameraMotionFields(CameraMotion::Sway, address, "first-person idle and aim", 0.2f,
                    { 0x244, 0x2EC });
            if (shakeReductionEnabled)
                ApplyCameraMotionFields(CameraMotion::Shake, address, "first-person recoil", 0.2f, { 0x1CC });
            return;
        }

        if (headBobReductionEnabled && vtable == image + jointShakeVtableRva &&
            memberIs(0x20, 0x337DEF0) && memberIs(0x50, 0x337DF00) &&
            memberIs(0x70, 0x337DF10) && memberIs(0xB0, 0x337DF20))
        {
            ApplyCameraMotionFields(CameraMotion::HeadBob, address, "third-person joint shake", 0.001f,
                { 0xEC, 0xF0, 0xF4, 0x100, 0x104, 0x108 });
        }
        if (headBobReductionEnabled && vtable == image + smoothingCameraVtableRva &&
            memberIs(0x468, 0x337EA50) && memberIs(0x488, 0x337EA60) &&
            memberIs(0x4A8, 0x337EA70) && memberIs(0x4C8, 0x337EA80))
        {
            ApplyCameraMotionFields(CameraMotion::HeadBob, address, "third-person running shake", 0.0f,
                { 0x474, 0x478 });
        }
        if (swayReductionEnabled && vtable == image + underFireVtableRva && hash == underFireModifierHash)
        {
            std::array<std::uint32_t, 4> shakeRefs{};
            if (ReadCameraMemory(reinterpret_cast<const void*>(address + 0x18), shakeRefs.data(), sizeof(shakeRefs)) &&
                shakeRefs == std::array<std::uint32_t, 4>{ 0x38AEF2A2, 0x6FC852EF, 0x38AEF2A2, 0x8E60C7BF })
                ApplyCameraMotionFields(CameraMotion::Sway, address, "under-fire anxiety and flinch", 0.2f,
                    { 0x28, 0x2C, 0x30 });
        }
        if (shakeReductionEnabled && vtable == image + gameplayDirectorVtableRva && hash == 0x9C5250F4 &&
            memberIs(0x270, 0x337EF40) && memberIs(0x2A8, 0x337EF20) && memberIs(0x2E0, 0x337EF30))
        {
            ApplyCameraMotionFields(CameraMotion::Shake, address, "gameplay recoil and explosion shake", 0.2f,
                { 0x1CC, 0x1D0, 0x1DC, 0x1E0, 0x2A0 });
        }
    }

    bool SetCameraSmoothingList(std::uintptr_t camera, CameraSmoothingTarget& target)
    {
        const auto image = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
        std::uintptr_t identity[2]{};
        if (!ReadCameraMemory(reinterpret_cast<const void*>(camera), identity, sizeof(identity)) ||
            identity[0] != image + smoothingCameraVtableRva ||
            static_cast<std::uint32_t>(identity[1]) != target.cameraHash)
            return false;

        auto* list = reinterpret_cast<CameraModifierList*>(camera + 0x30);
        CameraModifierList original{};
        if (!ReadCameraMemory(list, &original, sizeof(original)) || !original.entries ||
            original.count < std::size(target.modifierSequence) || original.count > original.capacity ||
            original.capacity > 256)
            return false;

        std::vector<std::uint32_t> entries(original.count);
        if (!ReadCameraMemory(original.entries, entries.data(), entries.size() * sizeof(entries[0])))
            return false;

        const auto modifier = std::search(entries.begin(), entries.end(),
            std::begin(target.modifierSequence), std::end(target.modifierSequence));
        if (modifier == entries.end() || std::count_if(entries.begin(), entries.end(), [&target](std::uint32_t hash) {
                return ShouldFilterCameraModifier(target, hash);
            }) != static_cast<int>(smoothingDisabled) + static_cast<int>(swayReductionEnabled && target.supportsUnderFire))
            return false;

        auto filtered = entries;
        filtered.erase(std::remove_if(filtered.begin(), filtered.end(), [&target](std::uint32_t hash) {
            return ShouldFilterCameraModifier(target, hash);
        }), filtered.end());
        const auto count = static_cast<std::uint16_t>(filtered.size());
        if (!WriteCameraMemory(&list->count, &count, sizeof(count)))
            return false;
        if (!WriteCameraMemory(original.entries, filtered.data(), filtered.size() * sizeof(filtered[0])))
        {
            if (WriteCameraMemory(original.entries, entries.data(), entries.size() * sizeof(entries[0])))
                WriteCameraMemory(&list->count, &original.count, sizeof(original.count));
            return false;
        }

        target.camera = camera;
        target.list = list;
        target.original = original;
        target.entries = std::move(entries);
        if (smoothingDisabled)
            Logger::Log("[INFO] DisableCameraSmoothing: third-person camera modifier removed.");
        if (swayReductionEnabled && target.supportsUnderFire)
            Logger::Log("[INFO] ReduceCameraSway: third-person under-fire modifier removed.");
        return true;
    }

    void RestoreCameraSmoothing(CameraSmoothingTarget& target)
    {
        if (!target.list)
            return;

        CameraModifierList current{};
        auto expected = target.entries;
        expected.erase(std::remove_if(expected.begin(), expected.end(), [&target](std::uint32_t hash) {
            return ShouldFilterCameraModifier(target, hash);
        }), expected.end());
        std::vector<std::uint32_t> filtered(expected.size());
        if (ReadCameraMemory(target.list, &current, sizeof(current)) &&
            current.entries == target.original.entries && current.capacity == target.original.capacity &&
            current.count == filtered.size() &&
            ReadCameraMemory(current.entries, filtered.data(), filtered.size() * sizeof(filtered[0])) &&
            filtered == expected &&
            WriteCameraMemory(current.entries, target.entries.data(), target.entries.size() * sizeof(target.entries[0])) &&
            WriteCameraMemory(&target.list->count, &target.original.count, sizeof(target.original.count)))
        {
            Logger::Log("[INFO] Camera: original third-person modifiers restored.");
        }
        else
        {
            target.camera = 0;
            Logger::Log("[WARNING] Camera: could not restore the original third-person modifiers.");
        }

        target.list = nullptr;
        target.original = {};
        target.entries.clear();
    }

    void RestoreCameraSmoothing()
    {
        for (auto& target : smoothingTargets)
            RestoreCameraSmoothing(target);
    }

    void UpdateCameraSmoothing()
    {
        if (!HasCameraSmoothingWork())
            return;

        const auto image = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
        const auto vtable = image + smoothingCameraVtableRva;
        if (smoothingScanBuffer.empty())
            smoothingScanBuffer.resize(smoothingScanBytes / sizeof(std::uintptr_t) + 1);

        const bool scanMotion = motionScanPending;
        const ULONGLONG scanStarted = GetTickCount64();
        MEMORY_BASIC_INFORMATION region{};
        while (VirtualQuery(reinterpret_cast<const void*>(smoothingScanCursor), &region, sizeof(region)) == sizeof(region))
        {
            const auto end = reinterpret_cast<std::uintptr_t>(region.BaseAddress) + region.RegionSize;
            const auto cursor = smoothingScanCursor;
            smoothingScanCursor = end;
            if (region.State != MEM_COMMIT || region.Type != MEM_PRIVATE || region.Protect != PAGE_READWRITE)
                continue;

            const auto size = (std::min)(end - cursor, smoothingScanBytes + sizeof(std::uintptr_t));
            smoothingScanCursor = cursor + (std::min)(end - cursor, smoothingScanBytes);
            if (ReadCameraMemory(reinterpret_cast<const void*>(cursor), smoothingScanBuffer.data(), size))
            {
                const auto words = size / sizeof(std::uintptr_t);
                for (std::size_t index = 0; index + 1 < words; ++index)
                {
                    const auto candidateVtable = smoothingScanBuffer[index];
                    const auto rva = candidateVtable - image;
                    if (candidateVtable != vtable && rva != jointShakeVtableRva &&
                        rva != firstPersonCameraVtableRva && rva != underFireVtableRva &&
                        rva != gameplayDirectorVtableRva)
                        continue;

                    const auto hash = static_cast<std::uint32_t>(smoothingScanBuffer[index + 1]);
                    const auto address = cursor + index * sizeof(std::uintptr_t);
                    if (scanMotion)
                        ApplyCameraMotionProfile(image, address, candidateVtable, hash);
                    if (candidateVtable == vtable)
                    {
                        for (auto& target : smoothingTargets)
                        {
                            if (target.cameraHash == hash && NeedsCameraModifierPatch(target))
                                SetCameraSmoothingList(address, target);
                        }
                    }

                    if (!HasCameraSmoothingWork())
                    {
                        std::vector<std::uintptr_t>().swap(smoothingScanBuffer);
                        return;
                    }
                }
            }
            if (!scanMotion && GetTickCount64() - scanStarted >= 4)
                return;
        }

        smoothingScanCursor = UINTPTR_MAX;
        motionScanPending = false;
        std::vector<std::uintptr_t>().swap(smoothingScanBuffer);
        if (scanMotion)
        {
            const auto count = [](CameraMotion feature) {
                return std::count_if(cameraMotionPatches.begin(), cameraMotionPatches.end(),
                    [=](const CameraMotionPatch& patch) { return patch.feature == feature; });
            };
            char message[192]{};
            std::snprintf(message, sizeof(message),
                "[INFO] Camera: motion profiles patched headBob=%td sway=%td shake=%td scanMs=%llu.",
                count(CameraMotion::HeadBob), count(CameraMotion::Sway), count(CameraMotion::Shake),
                static_cast<unsigned long long>(GetTickCount64() - scanStarted));
            Logger::Log(message);
        }
        if (std::any_of(std::begin(smoothingTargets), std::end(smoothingTargets), NeedsCameraModifierPatch))
            Logger::Log("[WARNING] Camera: one or more matching third-person modifier lists were unavailable.");
    }

    constexpr std::uint64_t animpostfxIsRunning = 0x4A123E85D7C4CA0BULL;
    constexpr std::uint64_t animpostfxSetStrength = 0xCAB4DD2D5B2B7246ULL;
    // RDR2 1.0.1491.50 animpostfx.ymt metadata. Each effect has six inline layer records.
    constexpr std::uintptr_t animPostFxTableRva = 0x45915A0;
    constexpr std::size_t animPostFxRecordSize = 0x1420;
    constexpr std::size_t animPostFxLayerSize = 0x330;
    constexpr std::size_t animPostFxDisabledOffset = 0x10;
    constexpr std::size_t animPostFxLayerCount = 6;

    struct AnimPostFxTable
    {
        std::uintptr_t records;
        std::uint16_t count;
        std::uint16_t capacity;
    };

    struct AnimPostFxRecord
    {
        std::uint32_t hash;
        std::size_t index;
        std::uint8_t changedLayers = 0;
    };

    AnimPostFxRecord drunkFilterRecords[] = {
        { 0xD2A91C85, 6 },   // PlayerDrunk01
        { 0x4184DCA3, 52 },  // PlayerWakeUpDrunk
        { 0xACF375A8, 211 }, // PlayerDrunkAberdeen
        { 0x837C36D1, 212 }, // PlayerWakeUpAberdeen
        { 0x700F2B37, 216 }  // PlayerDrunkSaloon1
    };

    AnimPostFxRecord pauseMenuFilterRecords[] = {
        { 0x44DABE22, 0 } // PauseMenuIn
    };

    struct AnimPostFxPatch
    {
        const char* name;
        const char* successMessage;
        std::uint8_t layers;
        bool disabled = false;
        std::uintptr_t patchedTable = 0;
        bool patchReported = false;
        bool unavailableReported = false;
        ULONGLONG nextCheck = 0;
    };

    AnimPostFxPatch drunkFilterPatch{
        "DisableDrunkFilter", "five drunk animpostfx records patched.", 0x3F
    };
    // Both reference archives disable only the first and last PauseMenuIn layers.
    AnimPostFxPatch pauseMenuFilterPatch{
        "DisablePauseMenuFilter", "PauseMenuIn animpostfx layers patched.", 0x21
    };

    bool ReadAnimPostFxTable(AnimPostFxTable& table)
    {
        const auto image = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
        const auto* address = reinterpret_cast<const void*>(image + animPostFxTableRva);
        return ReadCameraMemory(address, &table, sizeof(table)) && table.records &&
            table.count != 0 &&
            table.count <= table.capacity && table.capacity <= 1024;
    }

    bool ReadAnimPostFxRecord(std::uintptr_t table, const AnimPostFxRecord& record,
        std::uint8_t (&data)[animPostFxRecordSize])
    {
        const auto address = table + record.index * animPostFxRecordSize;
        std::uint32_t hash = 0;
        if (!ReadCameraMemory(reinterpret_cast<const void*>(address), data, sizeof(data)))
            return false;
        std::memcpy(&hash, data, sizeof(hash));
        if (hash != record.hash)
            return false;
        for (std::size_t layer = 0; layer < animPostFxLayerCount; ++layer)
        {
            if (data[animPostFxDisabledOffset + layer * animPostFxLayerSize] > 1)
                return false;
        }
        return true;
    }

    bool SetAnimPostFxLayers(std::uintptr_t table, AnimPostFxRecord& record, std::uint8_t layers, bool disable)
    {
        std::uint8_t data[animPostFxRecordSize];
        if (!ReadAnimPostFxRecord(table, record, data))
            return false;

        bool complete = true;
        for (std::size_t layer = 0; layer < animPostFxLayerCount; ++layer)
        {
            const auto mask = static_cast<std::uint8_t>(1U << layer);
            if (!(layers & mask) || (!disable && !(record.changedLayers & mask)))
                continue;
            const auto offset = animPostFxDisabledOffset + layer * animPostFxLayerSize;
            const auto current = data[offset];
            const std::uint8_t desired = disable ? 1 : 0;
            if (current != desired &&
                !WriteCameraMemory(reinterpret_cast<void*>(table + record.index * animPostFxRecordSize + offset),
                    &desired, sizeof(desired)))
            {
                complete = false;
                continue;
            }
            if (!disable)
                record.changedLayers &= static_cast<std::uint8_t>(~mask);
            else if (current != desired)
                record.changedLayers |= mask;
        }
        return complete;
    }

    template <std::size_t Count>
    void UpdateAnimPostFxPatch(AnimPostFxPatch& patch, AnimPostFxRecord (&records)[Count])
    {
        if (!patch.disabled && !patch.patchedTable)
            return;
        const auto now = GetTickCount64();
        if (now < patch.nextCheck)
            return;
        patch.nextCheck = now + 1000;

        AnimPostFxTable table{};
        if (!ReadAnimPostFxTable(table))
        {
            if (!patch.unavailableReported)
                Logger::Log((std::string("[WARNING] ") + patch.name + ": animpostfx table unavailable; will retry.").c_str());
            patch.unavailableReported = true;
            return;
        }

        if (table.records != patch.patchedTable)
        {
            for (auto& record : records)
                record.changedLayers = 0;
            patch.patchedTable = 0;
            patch.patchReported = false;
            if (!patch.disabled)
                return;

            // Validate record identities and layer flags before writing to the table.
            for (const auto& record : records)
            {
                std::uint8_t data[animPostFxRecordSize];
                if (record.index >= table.count || !ReadAnimPostFxRecord(table.records, record, data))
                {
                    if (!patch.unavailableReported)
                        Logger::Log((std::string("[WARNING] ") + patch.name + ": animpostfx record layout did not match.").c_str());
                    patch.unavailableReported = true;
                    return;
                }
            }
            patch.patchedTable = table.records;
        }

        bool complete = true;
        for (auto& record : records)
            complete = (record.index < table.count &&
                SetAnimPostFxLayers(table.records, record, patch.layers, patch.disabled)) && complete;
        if (!complete)
        {
            if (!patch.unavailableReported)
                Logger::Log((std::string("[WARNING] ") + patch.name + ": animpostfx layer update incomplete; will retry.").c_str());
            patch.unavailableReported = true;
            return;
        }

        patch.unavailableReported = false;
        if (!patch.disabled)
        {
            patch.patchedTable = 0;
            patch.patchReported = false;
            Logger::Log((std::string("[INFO] ") + patch.name + ": original animpostfx layer flags restored.").c_str());
        }
        else if (!patch.patchReported)
        {
            patch.patchReported = true;
            Logger::Log((std::string("[SUCCESS] ") + patch.name + ": " + patch.successMessage).c_str());
        }
    }

    template <std::size_t Count>
    void SetAnimPostFxDisabled(AnimPostFxPatch& patch, AnimPostFxRecord (&records)[Count], bool disable)
    {
        patch.disabled = disable;
        patch.nextCheck = 0;
        UpdateAnimPostFxPatch(patch, records);
    }


    constexpr const char* eagleEyeFilter = "EagleEye";
    constexpr const char* deadEyeFilter = "DEADEYE";
    constexpr const char* weaponWheelFilter = "WheelHUDIn";
    constexpr const char* lowHealthFilters[] = {
        "PlayerHealthLow",
        "PlayerHealthPoor"
    };
    constexpr std::uint64_t isPlayerControlOn = 0x7964097FCE4C244BULL;
    constexpr std::uint64_t isGameplayCamRendering = 0x8660EA714834E412ULL;
    constexpr std::uint64_t isLoadingScreenActive = 0x71D4BF5890659B0CULL;
    constexpr std::uint64_t isScreenFadedIn = 0x37F9A426FBCF4AF2ULL;
    constexpr std::uint64_t playerPedId = 0x096275889B8E0EE0ULL;
    constexpr std::uint64_t setGameplayCamShakeAmplitude = 0x570E35F5C4A44838ULL;
    constexpr std::uint64_t isGameplayCamShaking = 0xEA4C5F4AA0A4DBEFULL;
    constexpr std::uint64_t stopGameplayCamShaking = 0xE0DE43D290FB65F9ULL;
    constexpr std::uint64_t stopNamedGameplayCamShake = 0x4285804FD65D8066ULL;
    constexpr char handShakeName[] = "HAND_SHAKE";
    constexpr const char* gameplayShakeNames[] = {
        handShakeName, "DRUNK_SHAKE", "REINFORCED_LASSO_STRUGGLE_SHAKE",
        "CORRECTOR_SHAKE", "MINIGAME_BOUNTY_SHAKE", "MINIGAME_TRAIN_SHAKE"
    };
    constexpr std::uint64_t isInCinematicMode = 0x74F1D22EFA71FAB8ULL;
    constexpr std::uint64_t isCinematicCamRendering = 0xBF7C780731AADBF8ULL;
    constexpr std::uint64_t isControlPressed = 0xF3A21BCD95725A4AULL;
    constexpr std::uint64_t disableAllControlActions = 0x5F4B6931816E599BULL;
    constexpr std::uint64_t disableCinematicModeThisFrame = 0x8910C24B7E0046ECULL;
    constexpr std::uint64_t invalidateCinematicVehicleIdleMode = 0x634F4A0562CF19B8ULL;
    constexpr std::uint32_t cinematicCameraControl = 0x620A6C5E;
    constexpr std::uint32_t cinematicCameraHoldControl = 0xD7E7B375;
    constexpr ULONGLONG vehicleRefreshMs = 1000;
    constexpr ULONGLONG manualCameraAllowanceMs = 3000;

    bool enabled = false;
    bool eagleEyeFilterDisabled = false;
    bool deadEyeFilterDisabled = false;
    bool weaponWheelFilterDisabled = false;
    bool lowHealthFilterDisabled = false;
    bool eagleEyeFilterStatusReported = false;
    bool deadEyeFilterStatusReported = false;
    bool weaponWheelFilterStatusReported = false;
    bool lowHealthFilterStatusReported = false;
    bool shakeReductionApplied = false;
    bool activeShakeReported = false;
    ULONGLONG nextVehicleRefresh = 0;
    ULONGLONG manualCameraAllowanceUntil = 0;
    bool gameplayCameraBeforeFocusLoss = false;
    bool backgroundIdleStatusReported = false;
    std::atomic<bool> fullscreenTabOutEnabled{ false };
    std::atomic<bool> minimizeOnTabOutEnabled{ false };
    std::atomic<bool> windowFocusReady{ false };
    bool minimizeGameFocused = false;
    HWND minimizeGameWindow = nullptr;
    HANDLE focusMonitorStop = nullptr;
    bool focusMonitorStarted = false;
    bool fullscreenModeSelected = false;
    bool fullscreenModeKnown = false;
    bool fullscreenFocusInitialized = false;
    std::atomic<bool> fullscreenGameFocused{ false };
    std::atomic<bool> fullscreenRestorePending{ false };
    bool fullscreenBackgroundInputReported = false;
    bool fullscreenRestoreDuringLoading = false;
    ULONGLONG fullscreenRestoreReadyAt = 0;
    ULONGLONG fullscreenFocusLostAt = 0;
    ULONGLONG fullscreenLastRestoreInputAt = 0;
    ULONGLONG fullscreenModeCheckedAt = 0;
    std::wstring fullscreenSettingsPath;

    bool ReadConfigFile(const std::wstring& path, std::string& content)
    {
        if (path.empty())
            return false;

        HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE)
            return false;

        LARGE_INTEGER length = {};
        const bool validLength = GetFileSizeEx(file, &length) && length.QuadPart >= 0 && length.QuadPart <= 262144;
        if (!validLength)
        {
            CloseHandle(file);
            return false;
        }

        content.resize(static_cast<std::size_t>(length.QuadPart));
        DWORD bytesRead = 0;
        const bool read = ReadFile(file, content.data(), static_cast<DWORD>(content.size()), &bytesRead, nullptr) != 0;
        CloseHandle(file);
        if (!read)
            return false;
        content.resize(bytesRead);

        return true;
    }

    std::string_view TrimIniWhitespace(std::string_view text)
    {
        const auto first = text.find_first_not_of(" \t\r");
        if (first == std::string_view::npos)
            return {};
        return text.substr(first, text.find_last_not_of(" \t\r") - first + 1);
    }

    bool IniNameEquals(std::string_view name, std::string_view expected)
    {
        return name.size() == expected.size() && _strnicmp(name.data(), expected.data(), name.size()) == 0;
    }

    void SetScriptHookIniValue(std::string& content, std::string_view section,
        std::string_view key, std::string_view value, bool preserveExisting)
    {
        const auto firstNewline = content.find('\n');
        const char* newline = firstNewline != std::string::npos && firstNewline != 0 &&
            content[firstNewline - 1] != '\r' ? "\n" : "\r\n";
        const std::size_t start = content.compare(0, 3, "\xEF\xBB\xBF") == 0 ? 3 : 0;
        std::size_t sectionBody = std::string::npos;
        bool inSection = false;
        bool found = false;
        for (std::size_t pos = start; pos < content.size();)
        {
            const auto end = content.find('\n', pos);
            const std::string_view line(content.data() + pos,
                (end == std::string::npos ? content.size() : end) - pos);
            const auto trimmed = TrimIniWhitespace(line);
            const auto next = end == std::string::npos ? content.size() : end + 1;
            if (!trimmed.empty() && trimmed.front() == '[')
            {
                const auto close = trimmed.find(']');
                inSection = close != std::string_view::npos &&
                    IniNameEquals(TrimIniWhitespace(trimmed.substr(1, close - 1)), section);
                if (inSection && sectionBody == std::string::npos)
                    sectionBody = next;
            }
            else if (inSection && !trimmed.empty() && trimmed.front() != ';' && trimmed.front() != '#')
            {
                const auto equals = line.find('=');
                if (equals != std::string_view::npos && IniNameEquals(TrimIniWhitespace(line.substr(0, equals)), key))
                {
                    const auto tail = line.substr(equals + 1);
                    const auto comment = tail.find_first_of(";#");
                    const auto field = tail.substr(0, comment);
                    const auto first = field.find_first_not_of(" \t\r");
                    const auto offset = first == std::string_view::npos ? field.find('\r') : first;
                    const auto current = TrimIniWhitespace(field);
                    found = true;
                    if ((!preserveExisting || current.empty()) && current != value)
                    {
                        const auto valuePos = pos + equals + 1 + (offset == std::string_view::npos ? field.size() : offset);
                        content.replace(valuePos, current.size(), value);
                        pos = next - current.size() + value.size();
                        continue;
                    }
                }
            }
            pos = next;
        }
        if (found)
            return;

        std::string entry;
        if (sectionBody == std::string::npos)
        {
            if (content.size() > start)
            {
                if (content.back() != '\n')
                    entry += newline;
                entry += newline;
            }
            entry += '[';
            entry += section;
            entry += ']';
            entry += newline;
            sectionBody = content.size();
        }
        else if (sectionBody == content.size() && content.back() != '\n')
            entry += newline;
        entry += key;
        entry += " = ";
        entry += value;
        entry += newline;
        content.insert(sectionBody, entry);
    }

    bool ReadVideoSetting(const std::string& content, const char* tag, char& result)
    {
        const std::size_t video = content.find("<video>");
        if (video == std::string::npos)
            return false;
        const std::size_t endVideo = content.find("</video>", video);
        if (endVideo == std::string::npos)
            return false;
        const std::size_t setting = content.find(tag, video);
        if (setting == std::string::npos || setting >= endVideo)
            return false;
        const std::size_t endSetting = content.find('>', setting);
        if (endSetting == std::string::npos || endSetting > endVideo)
            return false;
        const std::size_t attribute = content.find("value=\"", setting);
        if (attribute == std::string::npos || attribute >= endSetting)
            return false;
        const std::size_t value = attribute + sizeof("value=\"") - 1;
        if (value + 1 >= endSetting || content[value + 1] != '"')
            return false;

        result = content[value];
        return true;
    }

    bool ReadFullscreenDisplayMode(bool& fullscreen)
    {
        std::string content;
        char mode = 0;
        if (!ReadConfigFile(fullscreenSettingsPath, content) ||
            !ReadVideoSetting(content, "<windowed ", mode))
            return false;
        if (mode != '0' && mode != '1' && mode != '2' && mode != '3')
            return false;
        fullscreen = mode == '0';
        return true;
    }

    std::wstring ScriptHookV2ConfigPath()
    {
        HMODULE scriptHook = GetModuleHandleW(L"ScriptHookRDR2.dll");
        if (!scriptHook)
            return {};

        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(scriptHook);
        if (dos->e_magic != IMAGE_DOS_SIGNATURE ||
            dos->e_lfanew < static_cast<LONG>(sizeof(IMAGE_DOS_HEADER)) || dos->e_lfanew > 4096)
            return {};

        const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(
            reinterpret_cast<const std::uint8_t*>(scriptHook) + dos->e_lfanew);
        if (nt->Signature != IMAGE_NT_SIGNATURE ||
            nt->OptionalHeader.SizeOfImage != 0x48A000 ||
            nt->FileHeader.TimeDateStamp != 0x669669F6)
            return {};

        wchar_t modulePath[MAX_PATH] = {};
        const DWORD length = GetModuleFileNameW(scriptHook, modulePath, MAX_PATH);
        if (!length || length >= MAX_PATH)
            return {};

        std::wstring configPath(modulePath, length);
        const std::size_t slash = configPath.find_last_of(L"\\/");
        if (slash == std::wstring::npos)
            return {};
        configPath.resize(slash + 1);
        return configPath + L"ScriptHookConfig.ini";

    }

    bool scriptHookV2InterfaceWasEnabled = false;

    bool ScriptHookV2InterfaceActive(const std::wstring& configPath)
    {
        const DWORD attributes = GetFileAttributesW(configPath.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_DIRECTORY))
            return false;

        constexpr const wchar_t* sections[] = { L"Interface", L"Overlay" };
        for (const wchar_t* section : sections)
        {
            wchar_t value[16] = {};
            GetPrivateProfileStringW(section, L"Enable", L"", value, 16, configPath.c_str());
            if (CompareStringOrdinal(value, -1, L"true", -1, TRUE) == CSTR_EQUAL ||
                std::wcscmp(value, L"1") == 0)
                return true;
        }
        return false;
    }

    void FixFullscreenTabOut()
    {
        if (!fullscreenTabOutEnabled)
            return;

        HWND foreground = GetForegroundWindow();
        DWORD process = 0;
        if (foreground)
            GetWindowThreadProcessId(foreground, &process);
        const bool focused = process == GetCurrentProcessId();
        const ULONGLONG now = GetTickCount64();

        if (!fullscreenFocusInitialized)
        {
            fullscreenFocusInitialized = true;
            fullscreenGameFocused = focused;
        }

        const bool ready = windowFocusReady.load();
        if (fullscreenRestorePending && !ready)
            fullscreenRestoreDuringLoading = true;

        if (!focused)
        {
            fullscreenRestoreReadyAt = 0;
            if (fullscreenGameFocused && !fullscreenRestorePending)
            {
                fullscreenFocusLostAt = now;
                fullscreenRestorePending = fullscreenModeKnown && fullscreenModeSelected &&
                    (fullscreenLastRestoreInputAt == 0 || now - fullscreenLastRestoreInputAt >= 2500);
                fullscreenRestoreDuringLoading = !ready;
                if (fullscreenRestorePending && Logger::IsDebugEnabled())
                    Logger::Log("[DEBUG] FixFullscreenTabOut: focus lost; fullscreen restoration queued.");
            }
            fullscreenGameFocused = false;
            return;
        }

        HWND window = GetAncestor(foreground, GA_ROOT);
        if (!window || !IsWindow(window))
            window = foreground;

        if (!fullscreenGameFocused)
        {
            fullscreenGameFocused = true;
            if (!fullscreenRestoreDuringLoading &&
                (fullscreenFocusLostAt == 0 || now - fullscreenFocusLostAt < 250))
                fullscreenRestorePending = false;
        }

        if (!ready || !fullscreenRestorePending || IsIconic(window))
            fullscreenRestoreReadyAt = 0;
        else if (fullscreenRestoreReadyAt == 0)
            fullscreenRestoreReadyAt = now;

        if (fullscreenRestoreReadyAt != 0 && now - fullscreenRestoreReadyAt >= 1200 &&
            GetForegroundWindow() == foreground &&
            (GetAsyncKeyState(VK_MENU) & 0x8000) == 0 &&
            (GetAsyncKeyState(VK_TAB) & 0x8000) == 0 &&
            (GetAsyncKeyState(VK_RETURN) & 0x8000) == 0)
        {
            fullscreenRestorePending = false;
            fullscreenRestoreReadyAt = 0;
            if (fullscreenModeKnown && fullscreenModeSelected &&
                (fullscreenLastRestoreInputAt == 0 || now - fullscreenLastRestoreInputAt >= 2500))
            {
                fullscreenLastRestoreInputAt = now;
                INPUT keys[4] = {};
                for (INPUT& key : keys)
                    key.type = INPUT_KEYBOARD;
                keys[0].ki.wVk = VK_MENU;
                keys[1].ki.wVk = VK_RETURN;
                keys[2].ki.wVk = VK_RETURN;
                keys[2].ki.dwFlags = KEYEVENTF_KEYUP;
                keys[3].ki.wVk = VK_MENU;
                keys[3].ki.dwFlags = KEYEVENTF_KEYUP;
                if (SendInput(4, keys, sizeof(INPUT)) == 4)
                    Logger::Log("[INFO] FixFullscreenTabOut: fullscreen restore requested after focus return.");
                else
                    Logger::Log("[WARNING] FixFullscreenTabOut: fullscreen restore input failed.");
            }
            fullscreenModeCheckedAt = now;
            return;
        }

        if (!fullscreenRestorePending && now - fullscreenModeCheckedAt >= 3000)
        {
            bool selected = false;
            if (ReadFullscreenDisplayMode(selected))
            {
                fullscreenModeSelected = selected;
                fullscreenModeKnown = true;
            }
            else
                fullscreenModeKnown = false;
            fullscreenModeCheckedAt = now;
        }
    }

    void MinimizeOnTabOut()
    {
        if (!minimizeOnTabOutEnabled)
            return;
        if (fullscreenTabOutEnabled && fullscreenLastRestoreInputAt != 0 &&
            GetTickCount64() - fullscreenLastRestoreInputAt < 2500)
            return;

        HWND foreground = GetForegroundWindow();
        if (!foreground)
            return;

        DWORD process = 0;
        GetWindowThreadProcessId(foreground, &process);
        if (process == 0)
            return;

        if (process == GetCurrentProcessId())
        {
            HWND root = GetAncestor(foreground, GA_ROOT);
            if (root && IsWindow(root) && IsWindowVisible(root))
            {
                minimizeGameWindow = root;
                minimizeGameFocused = true;
            }
            return;
        }

        if (!minimizeGameFocused)
            return;

        minimizeGameFocused = false;
        if (windowFocusReady && minimizeGameWindow && IsWindow(minimizeGameWindow) && !IsIconic(minimizeGameWindow))
        {
            if (ShowWindowAsync(minimizeGameWindow, SW_MINIMIZE))
            {
                if (Logger::IsDebugEnabled())
                    Logger::Log("[DEBUG] MinimizeOnTabOut: minimize requested after focus loss.");
            }
            else
                Logger::Log("[WARNING] MinimizeOnTabOut: unable to request window minimization.");
        }
    }

    void ResetFullscreenTabOut()
    {
        fullscreenFocusInitialized = false;
        fullscreenGameFocused = false;
        fullscreenRestorePending = false;
        fullscreenRestoreDuringLoading = false;
        fullscreenRestoreReadyAt = 0;
        fullscreenFocusLostAt = 0;
        fullscreenModeCheckedAt = GetTickCount64();
        fullscreenSettingsPath.clear();
        fullscreenModeKnown = false;
        fullscreenModeSelected = false;
        if (!fullscreenTabOutEnabled)
            return;

        wchar_t documents[MAX_PATH] = {};
        if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_PERSONAL, nullptr, SHGFP_TYPE_CURRENT, documents)))
        {
            fullscreenSettingsPath = documents;
            fullscreenSettingsPath += L"\\Rockstar Games\\Red Dead Redemption 2\\Settings\\system.xml";
        }
        fullscreenModeKnown = ReadFullscreenDisplayMode(fullscreenModeSelected);
        Logger::Log("[INFO] FixFullscreenTabOut: focus monitor enabled.");
        if (Logger::IsDebugEnabled())
            Logger::Log(!fullscreenModeKnown ?
                "[DEBUG] FixFullscreenTabOut: system.xml display mode unavailable; restore disabled until detected." :
                fullscreenModeSelected ?
                "[DEBUG] FixFullscreenTabOut: fullscreen mode selected in system.xml." :
                "[DEBUG] FixFullscreenTabOut: system.xml selects windowed or borderless mode.");
    }

    void UpdateWindowFocus()
    {
        static bool lastFullscreen = false;
        static bool lastMinimize = false;
        const bool fullscreen = fullscreenTabOutEnabled.load();
        const bool minimize = minimizeOnTabOutEnabled.load();
        if (fullscreen != lastFullscreen)
        {
            ResetFullscreenTabOut();
            lastFullscreen = fullscreen;
        }
        if (minimize != lastMinimize)
        {
            minimizeGameFocused = false;
            minimizeGameWindow = nullptr;
            lastMinimize = minimize;
            if (minimize)
                Logger::Log("[INFO] MinimizeOnTabOut: enabled.");
        }

        FixFullscreenTabOut();
        if (windowFocusReady)
            MinimizeOnTabOut();
        else
        {
            minimizeGameFocused = false;
            minimizeGameWindow = nullptr;
        }
    }

    DWORD WINAPI WindowFocusMonitor(LPVOID context)
    {
        HANDLE stop = static_cast<HANDLE>(context);
        do
        {
            UpdateWindowFocus();
        } while (WaitForSingleObject(stop, 50) == WAIT_TIMEOUT);
        CloseHandle(stop);
        return 0;
    }

    bool InvokeBoolean(std::uint64_t hash)
    {
        nativeInit(hash);
        return static_cast<std::uint32_t>(*nativeCall()) != 0;
    }

    bool ReadFocusNative(std::uint64_t hash, std::uint32_t& value)
    {
        nativeInit(hash);
        const auto* result = nativeCall();
        if (!result)
            return false;

        // These BOOL and Ped natives return 32 bits. ScriptHook V2 can leave the upper slot bits set.
        value = static_cast<std::uint32_t>(*result);
        return true;
    }

    void UpdateWindowFocusReadiness()
    {
        std::uint32_t loading = 0;
        std::uint32_t ped = 0;
        if ((!fullscreenTabOutEnabled && !minimizeOnTabOutEnabled) ||
            !ReadFocusNative(isLoadingScreenActive, loading) || loading != 0 ||
            !ReadFocusNative(playerPedId, ped) || ped == 0)
        {
            windowFocusReady = false;
            return;
        }

        std::uint32_t fadedIn = 0;
        if (!windowFocusReady && ReadFocusNative(isScreenFadedIn, fadedIn) && fadedIn != 0)
        {
            windowFocusReady = true;
            if (Logger::IsDebugEnabled())
                Logger::Log("[DEBUG] Tab-out monitor: armed after Story Mode became visible.");
        }
    }

    bool SuppressPostFx(const char* effect, bool observe)
    {
        nativeInit(animpostfxSetStrength);
        nativePush64(reinterpret_cast<std::uint64_t>(effect));
        nativePush64(0);
        nativeCall();

        if (!observe)
            return false;
        nativeInit(animpostfxIsRunning);
        nativePush64(reinterpret_cast<std::uint64_t>(effect));
        return static_cast<std::uint32_t>(*nativeCall()) != 0;
    }

    bool ControlPressed(std::uint32_t control)
    {
        nativeInit(isControlPressed);
        nativePush64(0);
        nativePush64(control);
        return static_cast<std::uint32_t>(*nativeCall()) != 0;
    }

    void Invoke(std::uint64_t hash)
    {
        nativeInit(hash);
        nativeCall();
    }

    void StopNamedGameplayShake(const char* name)
    {
        nativeInit(stopNamedGameplayCamShake);
        nativePush64(reinterpret_cast<std::uint64_t>(name));
        nativePush64(1);
        nativeCall();
    }

    void SetShakeAmplitude(float amplitude)
    {
        std::uint32_t bits = 0;
        static_assert(sizeof(bits) == sizeof(amplitude));
        std::memcpy(&bits, &amplitude, sizeof(bits));
        nativeInit(setGameplayCamShakeAmplitude);
        nativePush64(bits);
        nativeCall();
    }
}

namespace Main::Camera
{
    void PrepareScriptHookV2Config()
    {
        const std::wstring path = ScriptHookV2ConfigPath();
        if (path.empty())
            return;

        scriptHookV2InterfaceWasEnabled = ScriptHookV2InterfaceActive(path);

        const DWORD attributes = GetFileAttributesW(path.c_str());
        const bool exists = attributes != INVALID_FILE_ATTRIBUTES;
        if (!exists && GetLastError() != ERROR_FILE_NOT_FOUND)
        {
            Logger::Log("[WARNING] ScriptHookV2CrashFix: could not inspect ScriptHookConfig.ini.");
            return;
        }

        std::string original;
        if (exists && (!ReadConfigFile(path, original) || original.find('\0') != std::string::npos))
        {
            Logger::Log("[WARNING] ScriptHookV2CrashFix: could not read ScriptHookConfig.ini as text.");
            return;
        }

        std::string updated = original;
        SetScriptHookIniValue(updated, "Lua", "Load on startup", "false", false);
        SetScriptHookIniValue(updated, "Interface", "Enable", "false", false);
        SetScriptHookIniValue(updated, "Overlay", "Enable", "false", false);
        SetScriptHookIniValue(updated, "General", "Enable Reload Hotkey", "false", false);
        SetScriptHookIniValue(updated, "General", "Show errors", "false", false);
        SetScriptHookIniValue(updated, "General", "Show notifications", "false", false);
        SetScriptHookIniValue(updated, "Open Key", "Hold Key", "16", true);
        SetScriptHookIniValue(updated, "Open Key", "Press Key", "45", true);
        if (updated == original)
            return;

        const std::wstring directory = path.substr(0, path.find_last_of(L"\\/"));
        wchar_t temporary[MAX_PATH] = {};
        if (!GetTempFileNameW(directory.c_str(), L"BMI", 0, temporary))
        {
            Logger::Log("[WARNING] ScriptHookV2CrashFix: could not stage ScriptHookConfig.ini.");
            return;
        }

        HANDLE file = CreateFileW(temporary, GENERIC_WRITE, 0, nullptr, TRUNCATE_EXISTING,
            FILE_ATTRIBUTE_NORMAL, nullptr);
        bool success = false;
        if (file != INVALID_HANDLE_VALUE)
        {
            DWORD written = 0;
            success = WriteFile(file, updated.data(), static_cast<DWORD>(updated.size()), &written, nullptr) &&
                written == updated.size();
            CloseHandle(file);
        }
        if (success)
            success = MoveFileExW(temporary, path.c_str(),
                MOVEFILE_WRITE_THROUGH | (exists ? MOVEFILE_REPLACE_EXISTING : 0)) != FALSE;
        if (!success)
            DeleteFileW(temporary);
        Logger::Log(success ?
            "[INFO] ScriptHookV2CrashFix: updated ScriptHookConfig.ini for the next ScriptHook load." :
            "[WARNING] ScriptHookV2CrashFix: could not update ScriptHookConfig.ini.");
        if (success)
            NotifStats::RequestRestartNotice();
    }

    void InitializeWindowFocus(bool fixFullscreenTabOut, bool minimizeOnTabOut)
    {
        const bool v2InterfaceActive = (fixFullscreenTabOut || minimizeOnTabOut) &&
            (scriptHookV2InterfaceWasEnabled || ScriptHookV2InterfaceActive(ScriptHookV2ConfigPath()));
        const bool effectiveFullscreenTabOut = fixFullscreenTabOut && !v2InterfaceActive;
        const bool effectiveMinimizeOnTabOut = minimizeOnTabOut && !v2InterfaceActive;
        fullscreenTabOutEnabled.store(effectiveFullscreenTabOut);
        minimizeOnTabOutEnabled.store(effectiveMinimizeOnTabOut);
        if (!effectiveFullscreenTabOut && !effectiveMinimizeOnTabOut)
            windowFocusReady = false;
        if (v2InterfaceActive)
            Logger::Log("[WARNING] Tab-out compatibility: ScriptHook V2 interface/overlay is active; BettermentImprovements automatic minimize and fullscreen restore suppressed to avoid Vulkan resize conflicts.");
        if ((!effectiveFullscreenTabOut && !effectiveMinimizeOnTabOut) || focusMonitorStarted)
            return;

        HANDLE stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (stop)
        {
            HANDLE thread = CreateThread(nullptr, 0, WindowFocusMonitor, stop, 0, nullptr);
            if (thread)
            {
                focusMonitorStop = stop;
                focusMonitorStarted = true;
                CloseHandle(thread);
                return;
            }
            CloseHandle(stop);
        }
        Logger::Log("[WARNING] Tab-out monitor: could not start; using ScriptMain fallback.");
    }

    void Initialize(bool active, bool fixFullscreenTabOut, bool minimizeOnTabOut, bool disableCameraSmoothing, bool disableHeadBob, bool reduceCameraShake, bool reduceCameraSway,
        bool disableDrunkFilter, bool disablePauseMenuFilter, bool disableEagleEyeFilter, bool disableDeadEyeFilter,
        bool disableWeaponWheelFilter, bool disableLowHealthFilter)
    {
        enabled = active;
        if (headBobReductionEnabled != disableHeadBob || swayReductionEnabled != reduceCameraSway ||
            shakeReductionEnabled != reduceCameraShake)
        {
            const bool motionRequested = disableHeadBob || reduceCameraSway || reduceCameraShake;
            const bool motionEnabled = (disableHeadBob && !headBobReductionEnabled) ||
                (reduceCameraSway && !swayReductionEnabled) || (reduceCameraShake && !shakeReductionEnabled);
            motionMetadataSupported = motionRequested && IsSupportedMotionImage();
            motionScanPending = motionMetadataSupported && (motionScanPending || motionEnabled);
            if (motionScanPending)
                smoothingScanCursor = 0;
            if (motionRequested && !motionMetadataSupported)
                Logger::Log("[WARNING] Camera: motion profiles unavailable for this executable.");

            if (!disableHeadBob)
                RestoreCameraMotion(CameraMotion::HeadBob);
            if (!reduceCameraSway)
                RestoreCameraMotion(CameraMotion::Sway);
            if (!reduceCameraShake)
                RestoreCameraMotion(CameraMotion::Shake);
        }
        if (smoothingDisabled != disableCameraSmoothing || swayReductionEnabled != reduceCameraSway)
        {
            const bool smoothingChanged = smoothingDisabled != disableCameraSmoothing;
            const bool swayChanged = swayReductionEnabled != reduceCameraSway;
            if (swayChanged)
                Logger::Log(reduceCameraSway ? "[INFO] ReduceCameraSway: enable requested." :
                    "[INFO] ReduceCameraSway: disable requested.");
            RestoreCameraSmoothing();
            smoothingDisabled = disableCameraSmoothing;
            swayReductionEnabled = reduceCameraSway;
            if (smoothingChanged || (swayChanged && reduceCameraSway))
                smoothingScanCursor = 0;
            for (auto& target : smoothingTargets)
            {
                if (target.camera && NeedsCameraModifierPatch(target) &&
                    !SetCameraSmoothingList(target.camera, target))
                    target.camera = 0;
            }
            if (swayChanged && swayReductionEnabled && !smoothingTargets[0].list)
                Logger::Log("[INFO] ReduceCameraSway: searching for the loaded under-fire modifier.");
            if (!HasCameraSmoothingWork())
                std::vector<std::uintptr_t>().swap(smoothingScanBuffer);
        }
        headBobReductionEnabled = disableHeadBob;
        SetAnimPostFxDisabled(drunkFilterPatch, drunkFilterRecords, disableDrunkFilter);
        SetAnimPostFxDisabled(pauseMenuFilterPatch, pauseMenuFilterRecords, disablePauseMenuFilter);
        eagleEyeFilterDisabled = disableEagleEyeFilter;
        deadEyeFilterDisabled = disableDeadEyeFilter;
        weaponWheelFilterDisabled = disableWeaponWheelFilter;
        lowHealthFilterDisabled = disableLowHealthFilter;
        eagleEyeFilterStatusReported = false;
        deadEyeFilterStatusReported = false;
        weaponWheelFilterStatusReported = false;
        lowHealthFilterStatusReported = false;
        if (shakeReductionApplied && !reduceCameraShake)
            SetShakeAmplitude(1.0f);
        if (!reduceCameraShake)
            shakeReductionApplied = false;
        if (shakeReductionEnabled != reduceCameraShake)
            activeShakeReported = false;
        shakeReductionEnabled = reduceCameraShake;
        if (!HasCameraSmoothingWork())
            std::vector<std::uintptr_t>().swap(smoothingScanBuffer);
        nextVehicleRefresh = 0;
        manualCameraAllowanceUntil = 0;
        gameplayCameraBeforeFocusLoss = false;
        backgroundIdleStatusReported = false;
        InitializeWindowFocus(fixFullscreenTabOut, minimizeOnTabOut);
        if (enabled)
            Logger::Log("[INFO] DisableIdleCamera: enabled.");
        if (eagleEyeFilterDisabled)
            Logger::Log("[INFO] DisableEagleEyeFilter: Eagle Eye screen effect disabled.");
        if (deadEyeFilterDisabled)
            Logger::Log("[INFO] DisableDeadEyeFilter: Dead Eye screen effect disabled.");
        if (weaponWheelFilterDisabled)
            Logger::Log("[INFO] DisableWeaponWheelFilter: weapon wheel screen effect disabled.");
        if (lowHealthFilterDisabled)
            Logger::Log("[INFO] DisableLowHealthFilter: low-health screen effect disabled.");
        if (shakeReductionEnabled)
            Logger::Log("[INFO] ReduceCameraShake: enabled.");
    }

    bool NeedsFastUpdate()
    {
        return HasCameraSmoothingWork() || (fullscreenTabOutEnabled && fullscreenRestorePending && !fullscreenGameFocused);
    }

    void Shutdown()
    {
        RestoreCameraSmoothing();
        RestoreCameraMotion(CameraMotion::HeadBob);
        RestoreCameraMotion(CameraMotion::Sway);
        RestoreCameraMotion(CameraMotion::Shake);
        SetAnimPostFxDisabled(drunkFilterPatch, drunkFilterRecords, false);
        SetAnimPostFxDisabled(pauseMenuFilterPatch, pauseMenuFilterRecords, false);
        if (focusMonitorStop)
            SetEvent(focusMonitorStop);
    }

    void Update()
    {
        UpdateWindowFocusReadiness();
        if (motionMetadataSupported && !motionGameplaySeen && InvokeBoolean(isGameplayCamRendering))
        {
            motionGameplaySeen = true;
            motionScanPending = true;
            smoothingScanCursor = 0;
        }
        UpdateCameraSmoothing();
        UpdateAnimPostFxPatch(drunkFilterPatch, drunkFilterRecords);
        UpdateAnimPostFxPatch(pauseMenuFilterPatch, pauseMenuFilterRecords);
        if (!focusMonitorStarted)
            UpdateWindowFocus();
        if (windowFocusReady && fullscreenTabOutEnabled && fullscreenRestorePending && !fullscreenGameFocused)
        {
            nativeInit(disableAllControlActions);
            nativePush64(0);
            nativeCall();
            if (!fullscreenBackgroundInputReported && Logger::IsDebugEnabled())
                Logger::Log("[DEBUG] FixFullscreenTabOut: background controls blocked.");
            fullscreenBackgroundInputReported = true;
        }
        else if (fullscreenBackgroundInputReported)
        {
            fullscreenBackgroundInputReported = false;
            if (Logger::IsDebugEnabled())
                Logger::Log("[DEBUG] FixFullscreenTabOut: background controls restored.");
        }
        const bool cameraFeaturesEnabled = enabled || shakeReductionEnabled || swayReductionEnabled;
        if (!cameraFeaturesEnabled && !eagleEyeFilterDisabled && !deadEyeFilterDisabled &&
            !weaponWheelFilterDisabled && !lowHealthFilterDisabled)
            return;

        if (eagleEyeFilterDisabled && SuppressPostFx(eagleEyeFilter,
            !eagleEyeFilterStatusReported && Logger::IsDebugEnabled()) && !eagleEyeFilterStatusReported)
        {
            eagleEyeFilterStatusReported = true;
            Logger::Log("[DEBUG] DisableEagleEyeFilter: active Eagle Eye post-effect was suppressed.");
        }

        if (deadEyeFilterDisabled && SuppressPostFx(deadEyeFilter,
            !deadEyeFilterStatusReported && Logger::IsDebugEnabled()) && !deadEyeFilterStatusReported)
        {
            deadEyeFilterStatusReported = true;
            Logger::Log("[DEBUG] DisableDeadEyeFilter: active Dead Eye post-effect was suppressed.");
        }

        if (weaponWheelFilterDisabled && SuppressPostFx(weaponWheelFilter,
            !weaponWheelFilterStatusReported && Logger::IsDebugEnabled()) && !weaponWheelFilterStatusReported)
        {
            weaponWheelFilterStatusReported = true;
            Logger::Log("[DEBUG] DisableWeaponWheelFilter: active weapon wheel post-effect was suppressed.");
        }

        if (lowHealthFilterDisabled)
        {
            bool suppressed = false;
            const bool observe = !lowHealthFilterStatusReported && Logger::IsDebugEnabled();
            for (const char* effect : lowHealthFilters)
                suppressed = SuppressPostFx(effect, observe) || suppressed;
            if (suppressed && !lowHealthFilterStatusReported && Logger::IsDebugEnabled())
            {
                lowHealthFilterStatusReported = true;
                Logger::Log("[DEBUG] DisableLowHealthFilter: an active low health post-effect was suppressed.");
            }
        }

        if (!cameraFeaturesEnabled)
            return;

        nativeInit(isPlayerControlOn);
        nativePush64(0);
        const bool gameplayCameraActive = static_cast<std::uint32_t>(*nativeCall()) != 0 && InvokeBoolean(isGameplayCamRendering);

        if (enabled)
        {
            DWORD foregroundProcessId = 0;
            GetWindowThreadProcessId(GetForegroundWindow(), &foregroundProcessId);
            const bool gameInForeground = foregroundProcessId == GetCurrentProcessId();
            if (gameInForeground)
                gameplayCameraBeforeFocusLoss = gameplayCameraActive;

            const bool backgroundGameplay = !gameInForeground && gameplayCameraBeforeFocusLoss;
            if (gameplayCameraActive || backgroundGameplay)
            {
                const ULONGLONG now = GetTickCount64();
                if (ControlPressed(cinematicCameraControl) || ControlPressed(cinematicCameraHoldControl))
                    manualCameraAllowanceUntil = now + manualCameraAllowanceMs;

                if (now >= manualCameraAllowanceUntil && !InvokeBoolean(isInCinematicMode) &&
                    !InvokeBoolean(isCinematicCamRendering))
                {
                    if (now >= nextVehicleRefresh)
                    {
                        Invoke(invalidateCinematicVehicleIdleMode);
                        nextVehicleRefresh = now + vehicleRefreshMs;
                    }

                    Invoke(disableCinematicModeThisFrame);
                    if (backgroundGameplay && !backgroundIdleStatusReported && Logger::IsDebugEnabled())
                    {
                        backgroundIdleStatusReported = true;
                        Logger::Log("[DEBUG] DisableIdleCamera: blocked while game is unfocused.");
                    }
                }
            }
        }

        if (!gameplayCameraActive)
        {
            if (shakeReductionApplied)
                SetShakeAmplitude(1.0f);
            shakeReductionApplied = false;
            return;
        }

        if (shakeReductionEnabled)
        {
            const bool observeShake = !activeShakeReported && Logger::IsDebugEnabled();
            const bool wasShaking = observeShake && InvokeBoolean(isGameplayCamShaking);
            nativeInit(stopGameplayCamShaking);
            nativePush64(1);
            nativeCall();
            for (const char* name : gameplayShakeNames)
                StopNamedGameplayShake(name);
            if (wasShaking && !InvokeBoolean(isGameplayCamShaking))
            {
                activeShakeReported = true;
                Logger::Log("[DEBUG] ReduceCameraShake: active gameplay camera shake stopped.");
            }
            SetShakeAmplitude(0.0f);
            if (!shakeReductionApplied)
            {
                shakeReductionApplied = true;
                if (Logger::IsDebugEnabled())
                    Logger::Log("[DEBUG] ReduceCameraShake: gameplay shake and named shake suppression active.");
            }
        }
        else if (swayReductionEnabled)
        {
            StopNamedGameplayShake(handShakeName);
        }
    }
}
