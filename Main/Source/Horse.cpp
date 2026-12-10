#include "Horse.h"
#include "../Headers/Helpers/MissionState.h"
#include "../../Headers/Logger.h"
#include "main.h"
#include <windows.h>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cmath>

namespace
{
    constexpr std::uint64_t playerPedId = 0x096275889B8E0EE0ULL;
    constexpr std::uint64_t isPedOnMount = 0x460BC76A0E10655EULL;
    constexpr std::uint64_t getMount = 0xE7E11B8DCBED1058ULL;
    constexpr std::uint64_t setPedResetFlag = 0xC1E8A365BF3B29F2ULL;
    constexpr int disableHorseAutoJumpFlag = 247;
    constexpr std::uint64_t doesEntityExist = 0xD42BD6EB2E0F1677ULL;
    constexpr std::uint64_t setForceAutoEquip = 0xBE711B14A159E84FULL;
    constexpr std::uint64_t setInstantlyStoreLongarmsOnDismount = 0xB832F1A686B9B810ULL;
    constexpr std::uint64_t getCurrentPedWeapon = 0x3A87E44BB9A01D54ULL;
    constexpr std::uint64_t setCurrentPedWeapon = 0xADF692B254977C0CULL;
    constexpr std::uint64_t isWeaponTwoHanded = 0x0556E9D2ECF39D01ULL;
    constexpr std::uint64_t getWeaponFromHorseHolster = 0xAFFD0CCF31F469B8ULL;
    constexpr std::uint64_t isWeaponHolsterStateChanging = 0x2387D6E9C6B478AAULL;
    constexpr std::uint64_t isControlJustReleased = 0x50F940259D3841E6ULL;
    constexpr std::uint64_t animpostfxIsRunning = 0x4A123E85D7C4CA0BULL;
    constexpr std::uint64_t getHashKey = 0xFD340785ADF8CFB7ULL;
    constexpr std::uint64_t isControlJustPressed = 0x580417101DDB492FULL;
    constexpr std::uint64_t isControlPressed = 0xF3A21BCD95725A4AULL;
    constexpr std::uint64_t playPedAmbientSpeech = 0x8E04FEDD28D42462ULL;
    constexpr std::uint64_t playerId = 0x217E9DC48139933DULL;
    constexpr std::uint64_t getSaddleHorseForPlayer = 0xB48050D326E9A2F3ULL;
    constexpr std::uint64_t isPedDeadOrDying = 0x3317DEDB88C95038ULL;
    constexpr std::uint64_t getRiderOfMount = 0xB676EFDA03DADA52ULL;
    constexpr std::uint64_t isPedBeingLed = 0xAC5045AB7F1A34FDULL;
    constexpr std::uint64_t isPedFleeing = 0xBBCCE00B381F8482ULL;
    constexpr std::uint64_t isPedOnFoot = 0x01FEE67DB37F59B2ULL;
    constexpr std::uint64_t getEntityCoords = 0xA86D5F069399F44DULL;
    constexpr std::uint64_t getSafeCoordForPed = 0xB61C8E878A4199CAULL;
    constexpr std::uint64_t getGroundZFor3DCoord = 0x24FA4267BB8D2431ULL;
    constexpr std::uint64_t getClosestVehicleNode = 0x240A18690AE96513ULL;
    constexpr std::uint64_t navmeshRequestPath = 0x348F211CA2404039ULL;
    constexpr std::uint64_t navmeshPathStatus = 0x3A0F82F6EE2291C8ULL;
    constexpr std::uint64_t navmeshPathFound = 0x8800776E410EB669ULL;
    constexpr std::uint64_t navmeshPathTerrain = 0xF61CFEDEAB627BFAULL;
    constexpr std::uint64_t navmeshClearPath = 0x661BB1E1FF77742DULL;
    constexpr std::uint64_t requestCollisionAtCoord = 0x0A3720F162A033C9ULL;
    constexpr std::uint64_t hasCollisionLoadedAroundEntity = 0xBEB1600952B9CF5CULL;
    constexpr std::uint64_t isEntityWaitingForWorldCollision = 0x5E1CC2E8DC3111DDULL;
    constexpr std::uint64_t isEntityInAir = 0x886E37EC497200B6ULL;
    constexpr std::uint64_t getWaterHeight = 0xFCA8B23F28813F69ULL;
    constexpr std::uint64_t isSphereVisible = 0x2E941B5FFA2989C6ULL;
    constexpr std::uint64_t setEntityCoordsNoOffset = 0x239A3351AC1DA385ULL;
    constexpr std::uint64_t taskGoToWhistle = 0xBAD6545608CECA6EULL;
    constexpr std::uint64_t taskFollowToOffsetOfEntity = 0x304AE42E357B8C7EULL;
    constexpr std::uint64_t getEntityForwardVector = 0x2412D9C05BB09B97ULL;
    constexpr std::uint64_t getBlipFromEntity = 0x6D2C41A8BD6D6FD0ULL;
    constexpr std::uint64_t doesBlipExist = 0xCD82FA174080B3B1ULL;
    constexpr std::uint64_t blipAddModifier = 0x662D364ABF16DE2FULL;
    constexpr std::uint64_t blipRemoveModifier = 0xB059D7BD3D78C16FULL;
    constexpr std::uint64_t getLoadingScreenActive = 0x71D4BF5890659B0CULL;
    constexpr std::uint64_t isScreenFadedIn = 0x37F9A426FBCF4AF2ULL;
    constexpr std::uint64_t uiFeedGetCurrentMessage = 0xC17F69E1418CD11FULL;
    constexpr std::uint64_t uiFeedClearHelpTextFeed = 0x2F901291EF177B02ULL;
    constexpr ULONGLONG horseGameplayCheckMs = 150;
    constexpr ULONGLONG horseFollowRefreshMs = 650;
    constexpr ULONGLONG horseFollowRecoveryMs = 5500;
    constexpr ULONGLONG horseWhistleCooldownMs = 1000;
    constexpr ULONGLONG horseRecallSettleMs = 500;
    constexpr ULONGLONG horseRecallPathPollMs = 50;
    constexpr ULONGLONG horseRecallPathTimeoutMs = 750;
    constexpr ULONGLONG horseRecallSearchTimeoutMs = 4500;
    constexpr ULONGLONG horseRecallLandingTimeoutMs = 2500;
    constexpr float horseRecallMinimumLandingDistance = 28.0f;
    constexpr ULONGLONG horseRecallStallMs = 5500;
    constexpr int horseRecallApproachMs = 120000;
    constexpr ULONGLONG horseBlipRefreshMs = 800;
    constexpr ULONGLONG horseHelpPollMs = 75;
    constexpr ULONGLONG horseHelpClearRepeatMs = 250;
    constexpr ULONGLONG horseWhistleHelpWindowMs = 1000;
    constexpr ULONGLONG horseDistantWhistleGraceMs = 15000;
    constexpr ULONGLONG horseWeaponSampleMs = 100;
    constexpr ULONGLONG horseWeaponInputMs = 50;
    constexpr ULONGLONG horseWeaponStableMs = 5000;
    constexpr ULONGLONG horseWeaponManualGraceMs = 5000;
    constexpr ULONGLONG horseHolsterInputGraceMs = 350;
    constexpr ULONGLONG horseWeaponRestoreCooldownMs = 1200;
    constexpr ULONGLONG horseWeaponTransferWindowMs = 2500;
    constexpr int horseWeaponPoints[] = { 0, 7, 8, 9, 10 };

    bool disableAutoEquip = false;
    bool disableAutoHolster = false;
    bool disableAutoJump = false;
    bool disableWhistleDistance = false;
    bool fixFollowBehavior = false;
    bool followActive = false;
    bool followTaskIssued = false;
    bool pendingWhistle = false;
    bool pendingWhistleFiltered = false;
    std::uint32_t pendingWhistleHorse = 0;
    ULONGLONG pendingWhistleAt = 0;
    std::uint32_t recallingHorse = 0;
    ULONGLONG nextRecallCheck = 0;
    ULONGLONG lastRecallProgressAt = 0;
    float lastRecallDistance = 0.0f;
    bool recallApproachIssued = false;
    bool recallRecoveryIssued = false;
    std::uint32_t followHorse = 0;
    std::uint32_t whistleControl = 0;
    std::uint32_t followControl = 0;
    std::uint32_t stayControl = 0;
    std::uint32_t fleeControl = 0;
    ULONGLONG nextFollowCheck = 0;
    ULONGLONG followTaskAt = 0;
    ULONGLONG lastFollowProgressAt = 0;
    ULONGLONG nextWhistleAt = 0;
    float lastFollowDistance = 0.0f;
    std::uint32_t horseBlip = 0;
    std::uint32_t horseBlipOwner = 0;
    std::uint32_t recentWhistleHorse = 0;
    bool horseBlipOverridden = false;
    bool horseBlipPulsing = false;
    bool horseGameplayReady = true;
    ULONGLONG nextHorseGameplayCheck = 0;
    std::uint32_t inRangeModifier = 0;
    std::uint32_t recallPulseModifier = 0;
    std::uint32_t outOfRangeModifier = 0;
    std::uint32_t previousHelpMessage = 0;
    std::uint32_t helpMessageBeforeWhistle = 0;
    ULONGLONG nextBlipRefresh = 0;
    ULONGLONG nextHelpPoll = 0;
    ULONGLONG helpSuppressionUntil = 0;
    ULONGLONG recentDistantWhistleUntil = 0;
    ULONGLONG lastHelpClearAt = 0;
    std::uint32_t lastClearedHelpMessage = 0;
    std::uint64_t lastPlayerPed = 0;
    bool mounted = false;
    ULONGLONG recentDismountUntil = 0;
    std::uint32_t unarmedWeapon = 0;
    std::uint32_t bowWeapon = 0;
    std::uint32_t improvedBowWeapon = 0;
    std::uint32_t wheelControl = 0;
    std::uint32_t holsterControl = 0;
    std::uint32_t trackedWeapons[5] = {};
    ULONGLONG weaponChangedAt[5] = {};
    ULONGLONG saddleTransferUntil[5] = {};
    unsigned char weaponRestoreAttempts[5] = {};
    ULONGLONG nextWeaponSample = 0;
    ULONGLONG nextWeaponInputCheck = 0;
    ULONGLONG mountedSince = 0;
    std::atomic<ULONGLONG> manualHolsterGraceUntil{ 0 };
    std::atomic<ULONGLONG> explicitHolsterUntil{ 0 };
    ULONGLONG weaponWheelUntil = 0;
    ULONGLONG lastWeaponRestore = 0;
    bool weaponTrackingReady = false;
    bool weaponSnapshotLogged = false;
    std::uint32_t lastReportedWeapons[5] = {};

    std::uint32_t HashName(const char* value)
    {
        nativeInit(getHashKey);
        nativePush64(reinterpret_cast<std::uint64_t>(value));
        return static_cast<std::uint32_t>(*nativeCall());
    }

    bool JustPressed(std::uint32_t control)
    {
        if (control == 0)
            return false;
        nativeInit(isControlJustPressed);
        nativePush64(0);
        nativePush64(control);
        return static_cast<std::uint32_t>(*nativeCall()) != 0;
    }

    bool Pressed(std::uint32_t control)
    {
        if (control == 0)
            return false;
        nativeInit(isControlPressed);
        nativePush64(0);
        nativePush64(control);
        return static_cast<std::uint32_t>(*nativeCall()) != 0;
    }

    bool JustReleased(std::uint32_t control)
    {
        if (control == 0)
            return false;
        nativeInit(isControlJustReleased);
        nativePush64(0);
        nativePush64(control);
        return static_cast<std::uint32_t>(*nativeCall()) != 0;
    }

    void ResetMountedCarrySnapshot();

    void ResetWeaponTracking()
    {
        ResetMountedCarrySnapshot();
        for (int i = 0; i < 5; ++i)
        {
            trackedWeapons[i] = 0;
            weaponChangedAt[i] = 0;
            saddleTransferUntil[i] = 0;
            weaponRestoreAttempts[i] = 0;
            lastReportedWeapons[i] = 0;
        }
        nextWeaponSample = 0;
        nextWeaponInputCheck = 0;
        mountedSince = 0;
        manualHolsterGraceUntil = 0;
        explicitHolsterUntil = 0;
        weaponWheelUntil = 0;
        lastWeaponRestore = 0;
        weaponTrackingReady = false;
        weaponSnapshotLogged = false;
    }

    std::uint32_t ReadWeaponSlot(std::uint64_t ped, int attachPoint)
    {
        std::uint32_t weapon = 0;
        nativeInit(getCurrentPedWeapon);
        nativePush64(ped);
        nativePush64(reinterpret_cast<std::uint64_t>(&weapon));
        nativePush64(0);
        nativePush64(static_cast<std::uint64_t>(attachPoint));
        nativePush64(0);
        nativeCall();
        return weapon;
    }

    bool IsLongarm(std::uint32_t weapon)
    {
        if (weapon == 0 || weapon == unarmedWeapon)
            return false;
        if (weapon == bowWeapon || weapon == improvedBowWeapon)
            return true;
        nativeInit(isWeaponTwoHanded);
        nativePush64(weapon);
        return static_cast<std::uint32_t>(*nativeCall()) != 0;
    }

    bool WeaponWheelActive()
    {
        nativeInit(animpostfxIsRunning);
        nativePush64(reinterpret_cast<std::uint64_t>("WheelHUDIn"));
        return static_cast<std::uint32_t>(*nativeCall()) != 0;
    }

    bool InvokeBoolean(std::uint64_t hash)
    {
        nativeInit(hash);
        return static_cast<std::uint32_t>(*nativeCall()) != 0;
    }

    std::uint32_t InvokeInt(std::uint64_t hash, std::uint64_t value)
    {
        nativeInit(hash);
        nativePush64(value);
        return static_cast<std::uint32_t>(*nativeCall());
    }

    using WeaponSelection = bool(*)(const void*, const void*, const void*, const void*);
    using FistsSelection = bool(*)(const void*, const void*);
    using GetWeaponManager = std::uintptr_t(*)(std::uintptr_t);

    struct SelectionCall
    {
        std::uint8_t* site = nullptr;
        std::uint8_t patch[5] = {};
    };

    constexpr std::uint8_t timedSelectionBytes[] = {
        0xE8, 0x0D, 0x94, 0x04, 0x00, 0x48, 0x83, 0xC4, 0x40, 0x5B, 0xC3
    };
    constexpr std::uint8_t queuedFistsBytes[] = {
        0xE8, 0xE5, 0xA8, 0x04, 0x00, 0x48, 0x83, 0xC4, 0x38, 0xC3
    };
    constexpr std::uint8_t horseNoShowBytes[] = {
        0xE8, 0xAC, 0x6B, 0x00, 0x00, 0x0F, 0xB6, 0xD0, 0x48, 0x8B, 0x03, 0x89, 0x10
    };
    std::atomic<std::uintptr_t> mountedPlayerAddress{ 0 };
    std::atomic<std::uint32_t> protectedAutoEquipPed{ 0 };
    WeaponSelection originalWeaponSelection = nullptr;
    FistsSelection originalFistsSelection = nullptr;
    GetWeaponManager getWeaponManager = nullptr;
    SelectionCall timedSelectionCall;
    SelectionCall queuedFistsCall;
    SelectionCall horseNoShowCall;
    std::atomic<std::uint32_t> horseNoShowPlayer{ 0 };
    std::atomic<ULONGLONG> horseNoShowUntil{ 0 };
    std::atomic<ULONGLONG> horseSpeechTraceUntil{ 0 };
    std::atomic<bool> horseNoShowSuppressed{ false };
    constexpr char horseNoShowLine[] = "HORSE_NO_SHOW";
    using PlayAmbientSpeech = bool(*)(std::uint32_t, const void*);
    PlayAmbientSpeech originalAmbientSpeech = nullptr;
    using NativeCommand = void(*)(void*);
    NativeCommand originalForceAutoEquip = nullptr;
    std::uint8_t* forceAutoEquipEntry = nullptr;
    std::uint8_t forceAutoEquipJump[8]{};
    constexpr std::uint8_t forceAutoEquipPrologue[] = {
        0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10
    };

    void OnForceAutoEquip(void* context)
    {
        std::uint64_t* args = nullptr;
        std::memcpy(&args, static_cast<const std::uint8_t*>(context) + 0x10, sizeof(args));
        const auto ped = static_cast<std::uint32_t>(args[0]);
        if (!ped || ped != protectedAutoEquipPed.load() || !static_cast<std::uint32_t>(args[1]))
        {
            originalForceAutoEquip(context);
            return;
        }

        const auto requested = args[1];
        args[1] = 0;
        originalForceAutoEquip(context);
        args[1] = requested;
        if (Logger::IsDebugEnabled())
            Logger::Debug("DisableAutoHorseEquip: blocked forced weapon equip during horse transition.");
    }

    struct WeaponIdentity
    {
        std::uint64_t low;
        std::uint64_t high;

        bool operator==(const WeaponIdentity& other) const
        {
            return low == other.low && high == other.high;
        }
    };

    constexpr WeaponIdentity unarmedIdentity{ 0x8000000000000000ULL, 0xAA5F3FF571E47700ULL };

    template<typename T>
    bool ReadGameValue(std::uintptr_t address, T& value)
    {
        SIZE_T read = 0;
        return address && ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address),
            &value, sizeof(value), &read) && read == sizeof(value);
    }

    bool OnHorseAmbientSpeech(std::uint32_t ped, const void* params)
    {
        const auto now = GetTickCount64();
        const auto player = horseNoShowPlayer.load();
        const bool trace = now < horseSpeechTraceUntil.load();
        const bool filter = ped && ped == player && now < horseNoShowUntil.load();
        if (trace || filter)
        {
            std::uintptr_t line = 0;
            char name[sizeof(horseNoShowLine)]{};
            const bool hasLine = ReadGameValue(reinterpret_cast<std::uintptr_t>(params), line);
            const bool noShow = hasLine && ReadGameValue(line, name) &&
                std::memcmp(name, horseNoShowLine, sizeof(name)) == 0;
            if (trace && (ped == player || noShow))
            {
                char speech[65]{};
                if (hasLine)
                {
                    for (std::size_t i = 0; i + 1 < sizeof(speech); ++i)
                    {
                        char character = 0;
                        if (!ReadGameValue(line + i, character) || character < ' ' || character > '~')
                            break;
                        speech[i] = character;
                    }
                }
                char message[180]{};
                std::snprintf(message, sizeof(message),
                    "DisableHorseWhistleDistance: speech line=%s ped=%u player=%u filterActive=%s.",
                    speech[0] ? speech : "<unavailable>", ped, player, filter ? "true" : "false");
                Logger::Debug(message);
            }
            if (filter && noShow)
            {
                if (!horseNoShowSuppressed.exchange(true) && Logger::IsDebugEnabled())
                    Logger::Debug("DisableHorseWhistleDistance: held HORSE_NO_SHOW during recall.");
                return false;
            }
        }
        return originalAmbientSpeech(ped, params);
    }

    std::uintptr_t WeaponSlotEntry(std::uintptr_t manager, std::uintptr_t slots, int slot)
    {
        std::uint8_t index = 0xFF;
        std::uintptr_t entry = 0;
        if (ReadGameValue(manager + 0x98 + slot, index) && index != 0xFF)
            ReadGameValue(slots + index * sizeof(entry), entry);
        return entry;
    }

    SRWLOCK mountedCarryLock = SRWLOCK_INIT;
    std::uintptr_t mountedCarryOwner = 0;
    WeaponIdentity mountedCarry[4] = {};

    void ResetMountedCarrySnapshot()
    {
        AcquireSRWLockExclusive(&mountedCarryLock);
        mountedCarryOwner = 0;
        ReleaseSRWLockExclusive(&mountedCarryLock);
    }

    void UpdateMountedCarrySnapshot()
    {
        const auto player = mountedPlayerAddress.load(std::memory_order_acquire);
        if (!player || !getWeaponManager || !queuedFistsCall.site)
            return;

        const auto manager = getWeaponManager(player);
        std::uintptr_t owner = 0, slots = 0;
        if (!manager || !ReadGameValue(manager + 0x20, owner) || owner != player ||
            !ReadGameValue(manager + 0x88, slots) || !slots)
            return;

        const auto hand = WeaponSlotEntry(manager, slots, horseWeaponPoints[0]);
        WeaponIdentity current = {}, pending = {};
        if (!hand || !ReadGameValue(hand + 8, current) || !ReadGameValue(hand + 0x28, pending) ||
            !(current == unarmedIdentity) || !(pending == unarmedIdentity))
            return;

        WeaponIdentity carried[4] = {};
        for (int i = 1; i < 5; ++i)
        {
            const auto carry = WeaponSlotEntry(manager, slots, horseWeaponPoints[i]);
            std::uintptr_t weapon = 0;
            if (carry && ReadGameValue(carry + 0x68, weapon) && weapon)
                ReadGameValue(carry + 8, carried[i - 1]);
        }

        AcquireSRWLockExclusive(&mountedCarryLock);
        std::memcpy(mountedCarry, carried, sizeof(carried));
        mountedCarryOwner = player;
        ReleaseSRWLockExclusive(&mountedCarryLock);
    }

    const char* MountedDrawDecision(std::uintptr_t player, std::uintptr_t manager, std::uintptr_t options)
    {
        std::uintptr_t owner = 0, slots = 0;
        std::uint32_t requestedSlot = 0;
        if (!manager || !ReadGameValue(manager + 0x20, owner) || owner != player)
            return "weapon manager does not belong to mounted player";
        if (GetTickCount64() < explicitHolsterUntil.load())
            return "explicit holster input";
        if (!ReadGameValue(options, requestedSlot) || requestedSlot != 0)
            return "request does not select the hand slot";
        if (!ReadGameValue(manager + 0x88, slots) || !slots)
            return "weapon slots unavailable";

        const auto hand = WeaponSlotEntry(manager, slots, horseWeaponPoints[0]);
        WeaponIdentity current = {}, pending = {};
        std::uintptr_t weapon = 0;
        if (!hand || !ReadGameValue(hand + 8, current) || current == unarmedIdentity || !current.high ||
            !ReadGameValue(hand + 0x28, pending) ||
            !ReadGameValue(hand + 0x68, weapon) || !weapon)
            return "drawn weapon unavailable";
        if (!(pending == current) && !(pending == unarmedIdentity))
            return "different weapon pending";

        bool wasCarried = false;
        AcquireSRWLockShared(&mountedCarryLock);
        if (mountedCarryOwner == player)
        {
            for (const auto& identity : mountedCarry)
                wasCarried |= identity == current;
        }
        ReleaseSRWLockShared(&mountedCarryLock);
        return wasCarried ? nullptr : "drawn weapon missing from carry snapshot";
    }

    void LogMountedWeaponDecision(const char* hook, const char* reason, bool result)
    {
        if (!Logger::IsDebugEnabled())
            return;
        char message[224] = {};
        std::snprintf(message, sizeof(message), "Horse: %s decision=%s reason=%s result=%s",
            hook, reason ? "forwarded" : "blocked", reason ? reason : "matched carried weapon",
            result ? "true" : "false");
        Logger::Debug(message);
    }

    bool OnQueuedFistsSelection(const void* manager, const void* options)
    {
        const auto player = mountedPlayerAddress.load(std::memory_order_acquire);
        if (!player)
            return originalFistsSelection(manager, options);
        const auto* reason = MountedDrawDecision(player, reinterpret_cast<std::uintptr_t>(manager),
            reinterpret_cast<std::uintptr_t>(options));
        const bool result = reason && originalFistsSelection(manager, options);
        LogMountedWeaponDecision("queued return-to-Fists", reason, result);
        return result;
    }

    const char* MountedFistsDecision(std::uintptr_t player, std::uintptr_t manager, std::uintptr_t requested)
    {
        std::uintptr_t owner = 0;
        std::uintptr_t slots = 0;
        if (!manager || !ReadGameValue(manager + 0x20, owner) || owner != player)
            return "weapon manager does not belong to mounted player";
        if (GetTickCount64() < manualHolsterGraceUntil.load())
            return "manual input grace";
        if (!ReadGameValue(manager + 0x88, slots) || !slots)
            return "weapon slots unavailable";

        const auto hand = WeaponSlotEntry(manager, slots, horseWeaponPoints[0]);
        WeaponIdentity current = {}, pending = {}, target = {};
        if (!ReadGameValue(requested, target) || target == unarmedIdentity || !target.high)
            return "requested weapon unavailable";
        if (!hand || !ReadGameValue(hand + 8, current) || !(current == unarmedIdentity) ||
            !ReadGameValue(hand + 0x28, pending))
            return "hand is not unarmed";
        if (!(pending == unarmedIdentity) && !(pending == target))
            return "different weapon pending";

        for (int i = 1; i < 5; ++i)
        {
            const auto carry = WeaponSlotEntry(manager, slots, horseWeaponPoints[i]);
            WeaponIdentity identity = {};
            if (carry && ReadGameValue(carry + 8, identity) && identity == target)
                return nullptr;
        }
        return "requested weapon missing from carry slots";
    }

    bool OnTimedWeaponSelection(const void* manager, const void* weapon, const void* options, const void* context)
    {
        const auto player = mountedPlayerAddress.load(std::memory_order_acquire);
        if (!player)
            return originalWeaponSelection(manager, weapon, options, context);
        const auto* reason = MountedFistsDecision(player, reinterpret_cast<std::uintptr_t>(manager),
            reinterpret_cast<std::uintptr_t>(weapon));
        const bool result = reason && originalWeaponSelection(manager, weapon, options, context);
        LogMountedWeaponDecision("timed stow", reason, result);
        return result;
    }

    std::uint8_t* AllocateTimedSelectionRelay(std::uintptr_t site)
    {
        SYSTEM_INFO system = {};
        GetNativeSystemInfo(&system);
        const auto granularity = static_cast<std::uintptr_t>(system.dwAllocationGranularity);
        if (!granularity)
            return nullptr;

        const auto origin = site & ~(granularity - 1);
        for (std::uintptr_t offset = granularity; offset < 0x70000000; offset += granularity)
        {
            const std::uintptr_t locations[] = { origin - offset, origin + offset };
            for (const auto location : locations)
            {
                MEMORY_BASIC_INFORMATION region = {};
                if (VirtualQuery(reinterpret_cast<const void*>(location), &region, sizeof(region)) != sizeof(region) ||
                    region.State != MEM_FREE)
                    continue;
                auto* page = static_cast<std::uint8_t*>(VirtualAlloc(reinterpret_cast<void*>(location),
                    4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
                if (page)
                    return page;
            }
        }
        return nullptr;
    }

    bool ReplaceTimedSelectionCall(std::uint8_t* site, const std::uint8_t* expected, const std::uint8_t* replacement)
    {
        const bool alignedDisplacement = reinterpret_cast<std::uintptr_t>(site + 1) % alignof(LONG) == 0;
        if ((!alignedDisplacement && reinterpret_cast<std::uintptr_t>(site + 2) % alignof(LONG) != 0) ||
            expected[0] != replacement[0] || (!alignedDisplacement && expected[1] != replacement[1]))
            return false;

        DWORD originalProtection = 0;
        if (!VirtualProtect(site, sizeof(timedSelectionCall.patch) + 1, PAGE_EXECUTE_READWRITE, &originalProtection))
            return false;

        constexpr std::uint8_t followingOpcode = 0x48;
        const std::uint8_t expectedWord[] = { expected[2], expected[3], expected[4], followingOpcode };
        const std::uint8_t replacementWord[] = { replacement[2], replacement[3], replacement[4], followingOpcode };
        LONG oldWord = 0;
        LONG newWord = 0;
        std::memcpy(&oldWord, alignedDisplacement ? expected + 1 : expectedWord, sizeof(oldWord));
        std::memcpy(&newWord, alignedDisplacement ? replacement + 1 : replacementWord, sizeof(newWord));
        const bool owned = site[0] == expected[0] && (alignedDisplacement || site[1] == expected[1]) &&
            InterlockedCompareExchange(reinterpret_cast<volatile LONG*>(site + (alignedDisplacement ? 1 : 2)),
                newWord, oldWord) == oldWord;
        if (owned)
        {
            FlushInstructionCache(GetCurrentProcess(), site, sizeof(timedSelectionCall.patch));
        }
        DWORD ignored = 0;
        VirtualProtect(site, sizeof(timedSelectionCall.patch) + 1, originalProtection, &ignored);
        return owned;
    }

    std::uint8_t* SupportedWeaponSelectionImage()
    {
        auto* image = reinterpret_cast<std::uint8_t*>(GetModuleHandleW(nullptr));
        if (!image)
            return nullptr;
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(image);
        if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew <= 0)
            return nullptr;
        const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(image + dos->e_lfanew);
        if (nt->Signature != IMAGE_NT_SIGNATURE || nt->FileHeader.TimeDateStamp != 0x65EEC92E ||
            nt->OptionalHeader.SizeOfImage != 0x7397600)
            return nullptr;

        return image;
    }

    template<std::size_t N, typename Callback>
    bool InstallSelectionCall(SelectionCall& hook, std::uint8_t* site,
        const std::uint8_t (&expectedSite)[N], Callback callback)
    {
        if (hook.site)
            return std::memcmp(hook.site, hook.patch, sizeof(hook.patch)) == 0;
        if (std::memcmp(site, expectedSite, sizeof(expectedSite)) != 0)
        {
            char message[128] = {};
            const auto offset = static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(site) -
                reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)));
            std::snprintf(message, sizeof(message), "[WARN] Horse: call-site bytes differ at RDR2.exe+0x%llX.", offset);
            Logger::Log(message);
            return false;
        }

        auto* relayPage = AllocateTimedSelectionRelay(reinterpret_cast<std::uintptr_t>(site));
        if (!relayPage)
            return false;
        const auto originalTargetLow = (reinterpret_cast<std::uintptr_t>(site + sizeof(hook.patch)) +
            expectedSite[1]) & 0xFF;
        auto* relay = relayPage + originalTargetLow;

        constexpr std::size_t indirectJumpSize = 6;
        const auto target = reinterpret_cast<std::uintptr_t>(callback);
        std::uint8_t relayCode[indirectJumpSize + sizeof(target)] = { 0xFF, 0x25 };
        std::memcpy(relayCode + indirectJumpSize, &target, sizeof(target));
        std::memcpy(relay, relayCode, sizeof(relayCode));

        DWORD ignored = 0;
        if (!VirtualProtect(relay, sizeof(relayCode), PAGE_EXECUTE_READ, &ignored))
        {
            VirtualFree(relayPage, 0, MEM_RELEASE);
            return false;
        }
        FlushInstructionCache(GetCurrentProcess(), relay, sizeof(relayCode));

        const auto displacement = static_cast<std::int32_t>(reinterpret_cast<std::intptr_t>(relay) -
            reinterpret_cast<std::intptr_t>(site + sizeof(hook.patch)));
        hook.patch[0] = 0xE8;
        std::memcpy(hook.patch + 1, &displacement, sizeof(displacement));
        if (hook.patch[1] != expectedSite[1] ||
            !ReplaceTimedSelectionCall(site, expectedSite, hook.patch))
        {
            VirtualFree(relayPage, 0, MEM_RELEASE);
            return false;
        }
        hook.site = site;
        return true;
    }


    void InstallMountedWeaponHooks()
    {
        auto* image = SupportedWeaponSelectionImage();
        if (!image)
        {
            Logger::Log("[WARN] Horse: mounted weapon hooks unavailable for this executable.");
            return;
        }

        constexpr std::uint8_t selectionEntry[] = { 0x48, 0x8B, 0xC4, 0x48, 0x89, 0x58, 0x08 };
        const auto selection = image + 0x114C140;
        if (std::memcmp(selection, selectionEntry, sizeof(selectionEntry)) == 0)
        {
            if (!originalWeaponSelection)
                originalWeaponSelection = reinterpret_cast<WeaponSelection>(selection);
            if (InstallSelectionCall(timedSelectionCall, image + 0x1102D2E, timedSelectionBytes,
                &OnTimedWeaponSelection))
                Logger::Log("[SUCCESS] Horse: timed stow hook enabled.");
            else
                Logger::Log("[WARN] Horse: timed stow call could not be patched.");
        }
        else
            Logger::Log("[WARN] Horse: timed stow target bytes differ.");

        constexpr std::uint8_t fistsEntry[] = { 0x48, 0x89, 0x5C, 0x24, 0x08, 0x57, 0x48, 0x83, 0xEC, 0x30 };
        constexpr std::uint8_t managerEntry[] = { 0x8B, 0x81, 0x9C, 0, 0, 0, 0x25, 0xFF, 0xFF, 0x01, 0 };
        const auto fists = image + 0x114D078;
        const auto manager = image + 0xCC8C58;
        if (std::memcmp(fists, fistsEntry, sizeof(fistsEntry)) == 0 &&
            std::memcmp(manager, managerEntry, sizeof(managerEntry)) == 0)
        {
            if (!originalFistsSelection)
                originalFistsSelection = reinterpret_cast<FistsSelection>(fists);
            getWeaponManager = reinterpret_cast<GetWeaponManager>(manager);
            if (InstallSelectionCall(queuedFistsCall, image + 0x110278E, queuedFistsBytes,
                &OnQueuedFistsSelection))
                Logger::Log("[SUCCESS] Horse: queued return-to-Fists hook enabled.");
            else
                Logger::Log("[WARN] Horse: queued return-to-Fists call could not be patched.");
        }
        else
            Logger::Log("[WARN] Horse: queued return-to-Fists target or weapon manager bytes differ.");
    }

    void InstallHorseNoShowHook()
    {
        if (horseNoShowCall.site)
            return;
        auto* image = SupportedWeaponSelectionImage();
        if (image)
        {
            originalAmbientSpeech = reinterpret_cast<PlayAmbientSpeech>(image + 0xF6A0CC);
            if (InstallSelectionCall(horseNoShowCall, image + 0xF6351B, horseNoShowBytes, &OnHorseAmbientSpeech))
            {
                Logger::Log("[INFO] DisableHorseWhistleDistance: horse failure dialogue filter installed.");
                return;
            }
        }
        Logger::Log("[WARNING] DisableHorseWhistleDistance: horse failure dialogue filter could not be installed.");
    }

    bool ReplaceForceAutoEquipEntry(std::uint8_t* entry, const std::uint8_t* expected, const std::uint8_t* replacement)
    {
        LONG64 oldWord = 0;
        LONG64 newWord = 0;
        std::memcpy(&oldWord, expected, sizeof(oldWord));
        std::memcpy(&newWord, replacement, sizeof(newWord));
        DWORD oldProtection = 0;
        if (!VirtualProtect(entry, sizeof(oldWord), PAGE_EXECUTE_READWRITE, &oldProtection))
            return false;
        const bool owned = InterlockedCompareExchange64(reinterpret_cast<volatile LONG64*>(entry),
            newWord, oldWord) == oldWord;
        if (owned)
            FlushInstructionCache(GetCurrentProcess(), entry, sizeof(oldWord));
        DWORD ignored = 0;
        VirtualProtect(entry, sizeof(oldWord), oldProtection, &ignored);
        return owned;
    }

    bool InstallForceAutoEquipHook()
    {
        if (forceAutoEquipEntry)
            return true;
        auto* image = SupportedWeaponSelectionImage();
        if (!image)
            return false;
        auto* entry = image + 0x10E0550;
        constexpr std::uint8_t setterTail[] = { 0xE9, 0x0B, 0x08, 0x01, 0x00 };
        if (std::memcmp(entry, forceAutoEquipPrologue, sizeof(forceAutoEquipPrologue)) != 0 ||
            std::memcmp(image + 0x10E05A4, setterTail, sizeof(setterTail)) != 0)
            return false;

        auto* relay = AllocateTimedSelectionRelay(reinterpret_cast<std::uintptr_t>(entry));
        if (!relay)
            return false;
        const auto writeJump = [](std::uint8_t* address, std::uintptr_t target) {
            constexpr std::uint8_t opcode[] = { 0xFF, 0x25, 0, 0, 0, 0 };
            std::memcpy(address, opcode, sizeof(opcode));
            std::memcpy(address + sizeof(opcode), &target, sizeof(target));
        };
        auto* trampoline = relay + 16;
        writeJump(relay, reinterpret_cast<std::uintptr_t>(&OnForceAutoEquip));
        std::memcpy(trampoline, forceAutoEquipPrologue, sizeof(forceAutoEquipPrologue));
        writeJump(trampoline + sizeof(forceAutoEquipPrologue),
            reinterpret_cast<std::uintptr_t>(entry + sizeof(forceAutoEquipPrologue)));
        DWORD ignored = 0;
        if (!VirtualProtect(relay, 64, PAGE_EXECUTE_READ, &ignored))
        {
            VirtualFree(relay, 0, MEM_RELEASE);
            return false;
        }
        FlushInstructionCache(GetCurrentProcess(), relay, 64);
        const auto displacement = static_cast<std::int32_t>(reinterpret_cast<std::intptr_t>(relay) -
            reinterpret_cast<std::intptr_t>(entry + 5));
        std::memset(forceAutoEquipJump, 0x90, sizeof(forceAutoEquipJump));
        forceAutoEquipJump[0] = 0xE9;
        std::memcpy(forceAutoEquipJump + 1, &displacement, sizeof(displacement));
        originalForceAutoEquip = reinterpret_cast<NativeCommand>(trampoline);
        if (!ReplaceForceAutoEquipEntry(entry, forceAutoEquipPrologue, forceAutoEquipJump))
        {
            originalForceAutoEquip = nullptr;
            VirtualFree(relay, 0, MEM_RELEASE);
            return false;
        }
        forceAutoEquipEntry = entry;
        return true;
    }

    void RestoreCarriedWeapon(std::uint64_t ped, int slot, ULONGLONG now)
    {
        nativeInit(setCurrentPedWeapon);
        nativePush64(ped);
        nativePush64(trackedWeapons[slot]);
        nativePush64(0);
        nativePush64(static_cast<std::uint64_t>(horseWeaponPoints[slot]));
        nativePush64(0);
        nativePush64(0);
        nativeCall();
        lastWeaponRestore = now;
    }

    void UpdateWeaponTracking(std::uint64_t ped, ULONGLONG now, bool onMount)
    {
        if (onMount || now >= nextWeaponInputCheck)
        {
            nextWeaponInputCheck = now + horseWeaponInputMs;
            if (WeaponWheelActive())
            {
                weaponWheelUntil = now + horseHolsterInputGraceMs;
                explicitHolsterUntil = 0;
            }
            const bool holsterInput = JustPressed(holsterControl) || JustReleased(holsterControl);
            if (holsterInput && now >= weaponWheelUntil)
                explicitHolsterUntil = now + horseHolsterInputGraceMs;
            if (Pressed(wheelControl) || JustReleased(wheelControl) || holsterInput)
                manualHolsterGraceUntil = now + horseWeaponManualGraceMs;
        }

        if (now < nextWeaponSample)
            return;
        nextWeaponSample = now + horseWeaponSampleMs;

        if (InvokeBoolean(getLoadingScreenActive) || !InvokeBoolean(isScreenFadedIn) ||
            InvokeInt(isPedDeadOrDying, ped))
        {
            ResetWeaponTracking();
            nextWeaponInputCheck = now + horseWeaponInputMs;
            nextWeaponSample = now + horseWeaponSampleMs;
            return;
        }

        if (onMount)
            UpdateMountedCarrySnapshot();

        const bool wheelActive = WeaponWheelActive();
        if (wheelActive)
            manualHolsterGraceUntil = now + horseWeaponManualGraceMs;

        std::uint32_t current[5] = {};
        for (int i = 0; i < 5; ++i)
            current[i] = ReadWeaponSlot(ped, horseWeaponPoints[i]);

        if (!weaponTrackingReady)
        {
            for (int i = 0; i < 5; ++i)
            {
                trackedWeapons[i] = current[i];
                weaponChangedAt[i] = now;
            }
            weaponTrackingReady = true;
            mountedSince = now;
            for (int i = 0; i < 5; ++i)
                lastReportedWeapons[i] = current[i];
            if (Logger::IsDebugEnabled())
            {
                char message[224] = {};
                std::snprintf(message, sizeof(message), "Horse: weapon slots initialized hand=%08X bow=%08X altBow=%08X rifle=%08X altRifle=%08X",
                    current[0], current[1], current[2], current[3], current[4]);
                Logger::Debug(message);
            }
            return;
        }

        if (onMount && !weaponSnapshotLogged && now - mountedSince >= 12000)
        {
            weaponSnapshotLogged = true;
            if (Logger::IsDebugEnabled())
            {
                char message[224] = {};
                std::snprintf(message, sizeof(message), "Horse: mounted weapon snapshot hand=%08X bow=%08X altBow=%08X rifle=%08X altRifle=%08X",
                    current[0], current[1], current[2], current[3], current[4]);
                Logger::Debug(message);
            }
        }

        for (int i = 1; i < 5; ++i)
        {
            if (Logger::IsDebugEnabled() && current[i] != lastReportedWeapons[i])
            {
                const std::uint32_t mount = onMount ? InvokeInt(getMount, ped) : 0;
                const std::uint32_t saddleWeapon = mount ? InvokeInt(getWeaponFromHorseHolster, mount) : 0;
                const bool holsterChanging = InvokeInt(isWeaponHolsterStateChanging, ped) != 0;
                char message[320] = {};
                std::snprintf(message, sizeof(message),
                    "Horse: weapon slot changed slot=%d previous=%08X current=%08X hand=%08X manualGrace=%s onMount=%s trackingMs=%llu saddleFirst=%08X holsterChanging=%s",
                    horseWeaponPoints[i], lastReportedWeapons[i], current[i], current[0],
                    now < manualHolsterGraceUntil ? "true" : "false", onMount ? "true" : "false",
                    static_cast<unsigned long long>(now - mountedSince), saddleWeapon, holsterChanging ? "true" : "false");
                Logger::Debug(message);
                lastReportedWeapons[i] = current[i];
            }
            const bool automaticTransition = onMount && !wheelActive && now >= manualHolsterGraceUntil;
            const bool carrySlotEmpty = current[i] == 0 || current[i] == unarmedWeapon;
            const bool restoreReady = lastWeaponRestore == 0 || now - lastWeaponRestore >= horseWeaponRestoreCooldownMs;
            if (!automaticTransition || now >= saddleTransferUntil[i] ||
                (!carrySlotEmpty && current[i] != trackedWeapons[i]))
                saddleTransferUntil[i] = 0;

            if (automaticTransition && carrySlotEmpty && current[0] == trackedWeapons[i] &&
                InvokeInt(isWeaponHolsterStateChanging, ped) && IsLongarm(trackedWeapons[i]))
            {
                if (saddleTransferUntil[i] == 0 && restoreReady &&
                    now - weaponChangedAt[i] >= horseWeaponStableMs)
                    saddleTransferUntil[i] = now + horseWeaponTransferWindowMs;
                continue;
            }

            if (saddleTransferUntil[i] != 0 && restoreReady && current[0] == unarmedWeapon)
            {
                const auto mount = InvokeInt(getMount, ped);
                if (mount && InvokeInt(getWeaponFromHorseHolster, mount) == trackedWeapons[i])
                {
                    saddleTransferUntil[i] = 0;
                    RestoreCarriedWeapon(ped, i, now);
                    ++weaponRestoreAttempts[i];
                    if (Logger::IsDebugEnabled())
                    {
                        char message[160] = {};
                        std::snprintf(message, sizeof(message), "Horse: restoring confirmed saddle transfer slot=%d weapon=%08X",
                            horseWeaponPoints[i], trackedWeapons[i]);
                        Logger::Debug(message);
                    }
                    continue;
                }
            }

            if (current[i] == trackedWeapons[i])
            {
                weaponRestoreAttempts[i] = 0;
                continue;
            }

            bool weaponMoved = false;
            for (int j = 0; j < 5; ++j)
            {
                if (j != i && current[j] == trackedWeapons[i])
                {
                    weaponMoved = true;
                    break;
                }
            }

            const bool lostLongarm = !weaponMoved &&
                carrySlotEmpty &&
                trackedWeapons[i] != 0 && trackedWeapons[i] != unarmedWeapon &&
                now - weaponChangedAt[i] >= horseWeaponStableMs &&
                now - mountedSince >= horseWeaponStableMs &&
                !wheelActive && now >= manualHolsterGraceUntil &&
                IsLongarm(trackedWeapons[i]);

            if (lostLongarm && weaponRestoreAttempts[i] < 2)
            {
                if (restoreReady && saddleTransferUntil[i] == 0)
                {
                    RestoreCarriedWeapon(ped, i, now);
                    ++weaponRestoreAttempts[i];
                    if (Logger::IsDebugEnabled())
                    {
                        char message[160] = {};
                        std::snprintf(message, sizeof(message), "Horse: restoring longarm slot=%d weapon=%08X attempt=%u",
                            horseWeaponPoints[i], trackedWeapons[i], static_cast<unsigned>(weaponRestoreAttempts[i]));
                        Logger::Debug(message);
                    }
                }
                continue;
            }

            saddleTransferUntil[i] = 0;
            trackedWeapons[i] = current[i];
            weaponChangedAt[i] = now;
            weaponRestoreAttempts[i] = 0;
        }

        if (current[0] != trackedWeapons[0])
        {
            trackedWeapons[0] = current[0];
            weaponChangedAt[0] = now;
        }
    }

    struct Position
    {
        alignas(8) float x;
        alignas(8) float y;
        alignas(8) float z;
    };

    static_assert(sizeof(Position) == 24, "");

    struct RecallLanding
    {
        Position playerStart{};
        Position routeTarget{};
        Position destination{};
        std::uint32_t path = 0;
        unsigned int nextSample = 0;
        unsigned int pathsRequested = 0;
        unsigned int pathsRejected = 0;
        unsigned int landingsRejected = 0;
        unsigned int missingPoints = 0;
        unsigned int groundRejected = 0;
        unsigned int wetPoints = 0;
        unsigned int pathStartFailed = 0;
        ULONGLONG pathExpiresAt = 0;
        ULONGLONG settleExpiresAt = 0;
        bool planning = false;
        bool whistleFiltered = false;
    };

    RecallLanding recallLanding;

    std::uint64_t FloatArg(float value)
    {
        std::uint32_t bits = 0;
        std::memcpy(&bits, &value, sizeof(bits));
        return bits;
    }

    bool ReadPosition(std::uint32_t entity, Position& position)
    {
        nativeInit(getEntityCoords);
        nativePush64(entity);
        nativePush64(1);
        nativePush64(1);
        const auto* value = nativeCall();
        if (value == nullptr)
            return false;
        std::memcpy(&position, value, sizeof(position));
        return std::isfinite(position.x) && std::isfinite(position.y) && std::isfinite(position.z);
    }

    bool ReadForward(std::uint32_t entity, Position& direction)
    {
        nativeInit(getEntityForwardVector);
        nativePush64(entity);
        const auto* value = nativeCall();
        if (!value)
            return false;
        std::memcpy(&direction, value, sizeof(direction));
        return std::isfinite(direction.x) && std::isfinite(direction.y);
    }

    float DistanceSquared(const Position& a, const Position& b)
    {
        const float x = a.x - b.x;
        const float y = a.y - b.y;
        const float z = a.z - b.z;
        return x * x + y * y + z * z;
    }

    void CancelFollow()
    {
        followActive = false;
        followTaskIssued = false;
        followHorse = 0;
        nextFollowCheck = 0;
        followTaskAt = 0;
        lastFollowProgressAt = 0;
        lastFollowDistance = 0.0f;
    }

    void ClearRecallPath()
    {
        if (!recallLanding.path)
            return;
        nativeInit(navmeshClearPath);
        nativePush64(recallLanding.path);
        nativeCall();
        recallLanding.path = 0;
    }

    void ResetRecall()
    {
        ClearRecallPath();
        recallLanding = {};
        recallingHorse = 0;
        nextRecallCheck = 0;
        lastRecallProgressAt = 0;
        lastRecallDistance = 0.0f;
        recallApproachIssued = false;
        recallRecoveryIssued = false;
    }

    void ResetWhistleState()
    {
        ResetRecall();
        pendingWhistle = false;
        pendingWhistleFiltered = false;
        horseNoShowUntil.store(0);
        horseSpeechTraceUntil.store(0);
        pendingWhistleHorse = 0;
        pendingWhistleAt = 0;
        nextWhistleAt = 0;
        recentWhistleHorse = 0;
        helpSuppressionUntil = 0;
        recentDistantWhistleUntil = 0;
        helpMessageBeforeWhistle = 0;
        previousHelpMessage = 0;
        lastClearedHelpMessage = 0;
        lastHelpClearAt = 0;
        nextHelpPoll = 0;
    }

    std::uint32_t GetUsableHorse(std::uint32_t ped)
    {
        nativeInit(playerId);
        const std::uint32_t player = static_cast<std::uint32_t>(*nativeCall());
        const std::uint32_t horse = InvokeInt(getSaddleHorseForPlayer, player);
        if (horse == 0 || horse == ped || !InvokeInt(doesEntityExist, horse) ||
            InvokeInt(isPedDeadOrDying, horse))
            return 0;
        nativeInit(getRiderOfMount);
        nativePush64(horse);
        nativePush64(1);
        if (static_cast<std::uint32_t>(*nativeCall()) != 0 || InvokeInt(isPedBeingLed, horse))
            return 0;
        return horse;
    }

    bool SuppressHorseNoShow(std::uint32_t player, ULONGLONG now)
    {
        if (!horseNoShowCall.site)
            return false;
        horseNoShowSuppressed.store(false);
        horseNoShowPlayer.store(player);
        horseNoShowUntil.store(now + 10000);
        return true;
    }

    void ReleaseHorseNoShow(bool filtered, std::uint32_t player)
    {
        if (!filtered)
            return;

        horseNoShowUntil.store(0);
        if (!horseNoShowSuppressed.exchange(false))
            return;

        const std::uint64_t params[] = {
            reinterpret_cast<std::uint64_t>(horseNoShowLine), 0, 0, HashName("SPEECH_PARAMS_STANDARD"),
            0, 1, 1
        };
        nativeInit(playPedAmbientSpeech);
        nativePush64(player);
        nativePush64(reinterpret_cast<std::uint64_t>(params));
        nativeCall();
        if (Logger::IsDebugEnabled())
            Logger::Debug("DisableHorseWhistleDistance: allowed failure dialogue after recall failed.");
    }

    bool ReadRecallGround(Position& point, float probeHeight = 2.0f, float maxHeightDifference = 1.0f)
    {
        float groundZ = 0.0f;
        nativeInit(getGroundZFor3DCoord);
        nativePush64(FloatArg(point.x));
        nativePush64(FloatArg(point.y));
        nativePush64(FloatArg(point.z + probeHeight));
        nativePush64(reinterpret_cast<std::uint64_t>(&groundZ));
        nativePush64(0);
        if (static_cast<std::uint32_t>(*nativeCall()) == 0 ||
            !std::isfinite(groundZ) ||
            std::fabs(groundZ - point.z) > maxHeightDifference)
            return false;
        point.z = groundZ;
        return true;
    }

    bool RecallLandingHasGround(Position& point)
    {
        if (!ReadRecallGround(point))
            return false;
        constexpr Position offsets[] = {
            { 1.25f, 0.0f, 0.0f }, { -1.25f, 0.0f, 0.0f },
            { 0.0f, 1.25f, 0.0f }, { 0.0f, -1.25f, 0.0f }
        };
        for (const auto& offset : offsets)
        {
            Position ground{ point.x + offset.x, point.y + offset.y, point.z };
            if (!ReadRecallGround(ground) || std::fabs(ground.z - point.z) > 0.75f)
                return false;
        }
        return true;
    }

    bool ReadRecallNavmeshPoint(float x, float y, float z, Position& point)
    {
        nativeInit(getSafeCoordForPed);
        nativePush64(FloatArg(x));
        nativePush64(FloatArg(y));
        nativePush64(FloatArg(z));
        nativePush64(1);
        nativePush64(reinterpret_cast<std::uint64_t>(&point));
        nativePush64(0);
        return static_cast<std::uint32_t>(*nativeCall()) != 0 &&
            std::isfinite(point.x) && std::isfinite(point.y) && std::isfinite(point.z);
    }

    bool ReadRecallRoadPoint(float x, float y, float z, Position& point)
    {
        nativeInit(getClosestVehicleNode);
        nativePush64(FloatArg(x));
        nativePush64(FloatArg(y));
        nativePush64(FloatArg(z));
        nativePush64(reinterpret_cast<std::uint64_t>(&point));
        nativePush64(1);
        nativePush64(FloatArg(3.0f));
        nativePush64(FloatArg(0.0f));
        return static_cast<std::uint32_t>(*nativeCall()) != 0 &&
            std::isfinite(point.x) && std::isfinite(point.y) && std::isfinite(point.z);
    }

    bool RecallPointIsDry(const Position& point)
    {
        float waterHeight = 0.0f;
        nativeInit(getWaterHeight);
        nativePush64(FloatArg(point.x));
        nativePush64(FloatArg(point.y));
        nativePush64(FloatArg(point.z + 3.0f));
        nativePush64(reinterpret_cast<std::uint64_t>(&waterHeight));
        return static_cast<std::uint32_t>(*nativeCall()) == 0 ||
            (std::isfinite(waterHeight) && point.z >= waterHeight + 0.8f);
    }

    bool IsHiddenRecallLanding(const Position& player, const Position& point)
    {
        if (std::hypot(point.x - player.x, point.y - player.y) < horseRecallMinimumLandingDistance)
            return false;
        nativeInit(isSphereVisible);
        nativePush64(FloatArg(point.x));
        nativePush64(FloatArg(point.y));
        nativePush64(FloatArg(point.z + 1.5f));
        nativePush64(FloatArg(2.5f));
        return static_cast<std::uint32_t>(*nativeCall()) == 0;
    }

    bool ReadRecallPoint(const Position& player, float x, float y, float probeHeight, Position& point)
    {
        const float z = player.z + probeHeight;
        if (!ReadRecallNavmeshPoint(x, y, z, point) && !ReadRecallRoadPoint(x, y, z, point))
        {
            ++recallLanding.missingPoints;
            return false;
        }
        const float distance = std::hypot(point.x - player.x, point.y - player.y);
        if (std::fabs(point.z - player.z) > 30.0f || std::hypot(point.x - x, point.y - y) > 12.0f ||
            distance < horseRecallMinimumLandingDistance || distance > 92.0f || !ReadRecallGround(point))
        {
            ++recallLanding.groundRejected;
            return false;
        }

        if (!RecallPointIsDry(point))
        {
            ++recallLanding.wetPoints;
            return false;
        }
        return true;
    }

    std::uint32_t RequestRecallPath(std::uint32_t horse, const Position& from, const Position& to)
    {
        nativeInit(navmeshRequestPath);
        nativePush64(horse);
        nativePush64(FloatArg(from.x));
        nativePush64(FloatArg(from.y));
        nativePush64(FloatArg(from.z));
        nativePush64(FloatArg(to.x));
        nativePush64(FloatArg(to.y));
        nativePush64(FloatArg(to.z));
        nativePush64(23);
        const auto path = static_cast<std::int32_t>(*nativeCall());
        return path > 0 ? static_cast<std::uint32_t>(path) : 0;
    }

    void RelocateRecallHorse(std::uint32_t horse, const Position& destination, const char* method, ULONGLONG now)
    {
        nativeInit(requestCollisionAtCoord);
        nativePush64(FloatArg(destination.x));
        nativePush64(FloatArg(destination.y));
        nativePush64(FloatArg(destination.z));
        nativeCall();

        nativeInit(setEntityCoordsNoOffset);
        nativePush64(horse);
        nativePush64(FloatArg(destination.x));
        nativePush64(FloatArg(destination.y));
        nativePush64(FloatArg(destination.z + 0.35f));
        nativePush64(0);
        nativePush64(0);
        nativePush64(1);
        nativeCall();
        recallLanding.destination = destination;
        recallLanding.planning = false;
        recallLanding.settleExpiresAt = now + horseRecallLandingTimeoutMs;
        nextRecallCheck = now + horseRecallSettleMs;
        if (Logger::IsDebugEnabled())
        {
            char message[192]{};
            std::snprintf(message, sizeof(message),
                "DisableHorseWhistleDistance: relocation via %s (%.1f, %.1f, %.1f) horse=%u; waiting for footing.",
                method, destination.x, destination.y, destination.z, horse);
            Logger::Debug(message);
        }
    }

    bool TryGroundRecallLanding(std::uint32_t horse, const Position& player, const Position& horsePos, ULONGLONG now)
    {
        const float heading = std::atan2(horsePos.y - player.y, horsePos.x - player.x);
        constexpr float angles[] = { 0.0f, 0.785f, -0.785f, 1.571f, -1.571f, 2.356f, -2.356f, 3.142f };
        constexpr float radii[] = { 36.0f, 48.0f, 62.0f };
        for (const float radius : radii)
        {
            for (const float angle : angles)
            {
                Position point{ player.x + radius * std::cos(heading + angle),
                    player.y + radius * std::sin(heading + angle), player.z };
                if (ReadRecallGround(point, 18.0f, 14.0f) && IsHiddenRecallLanding(player, point) &&
                    RecallPointIsDry(point) && RecallLandingHasGround(point))
                {
                    RelocateRecallHorse(horse, point, "off-screen ground fallback", now);
                    return true;
                }
            }
        }
        return false;
    }

    void UpdateRecallLanding(std::uint32_t horse, const Position& player, const Position& horsePos, ULONGLONG now)
    {
        if (DistanceSquared(player, recallLanding.playerStart) <= 8.0f * 8.0f &&
            now - lastRecallProgressAt < horseRecallSearchTimeoutMs)
        {
            if (recallLanding.path)
            {
                const auto status = InvokeInt(navmeshPathStatus, recallLanding.path);
                if (status == 2 && now < recallLanding.pathExpiresAt)
                    return;
                const bool routed = status == 1 && InvokeInt(navmeshPathFound, recallLanding.path) &&
                    !(InvokeInt(navmeshPathTerrain, recallLanding.path) & 2);
                ClearRecallPath();
                if (routed && IsHiddenRecallLanding(player, recallLanding.destination) &&
                    RecallLandingHasGround(recallLanding.destination))
                {
                    RelocateRecallHorse(horse, recallLanding.destination, "routed navmesh", now);
                    return;
                }
                if (routed)
                    ++recallLanding.landingsRejected;
                else
                    ++recallLanding.pathsRejected;
            }

            const auto& origin = recallLanding.playerStart;
            const float heading = std::atan2(horsePos.y - origin.y, horsePos.x - origin.x);
            constexpr float angles[] = { 0.0f, 0.785f, -0.785f, 1.571f, -1.571f, 2.356f, -2.356f, 3.142f };
            constexpr float radii[] = { 36.0f, 48.0f, 64.0f, 84.0f };
            constexpr float probeHeights[] = { 3.0f, -16.0f, 22.0f };
            constexpr unsigned int angleCount = sizeof(angles) / sizeof(angles[0]);
            constexpr unsigned int heightCount = sizeof(probeHeights) / sizeof(probeHeights[0]);
            constexpr unsigned int sampleCount = angleCount * heightCount * (sizeof(radii) / sizeof(radii[0]));
            for (unsigned int attempts = 0; attempts < 4 && recallLanding.nextSample < sampleCount; ++attempts)
            {
                const auto sample = recallLanding.nextSample++;
                const auto direction = sample / heightCount;
                const float angle = heading + angles[direction % angleCount];
                const float radius = radii[direction / angleCount];
                Position point{};
                if (!ReadRecallPoint(origin, origin.x + radius * std::cos(angle),
                        origin.y + radius * std::sin(angle), probeHeights[sample % heightCount], point) ||
                    !IsHiddenRecallLanding(player, point))
                    continue;
                if (recallLanding.pathExpiresAt && DistanceSquared(point, recallLanding.destination) < 1.0f)
                    continue;

                recallLanding.path = RequestRecallPath(horse, point, recallLanding.routeTarget);
                if (recallLanding.path)
                {
                    ++recallLanding.pathsRequested;
                    recallLanding.destination = point;
                    recallLanding.pathExpiresAt = now + horseRecallPathTimeoutMs;
                    return;
                }
                ++recallLanding.pathStartFailed;
            }
            if (recallLanding.nextSample < sampleCount)
                return;
        }

        ClearRecallPath();
        if (Logger::IsDebugEnabled())
        {
            char message[300]{};
            std::snprintf(message, sizeof(message),
                "DisableHorseWhistleDistance: no safe routed landing (samples=%u, paths=%u, rejectedPaths=%u, rejectedFootprints=%u, noPoint=%u, invalidGroundOrDistance=%u, wet=%u, pathStartFailed=%u).",
                recallLanding.nextSample, recallLanding.pathsRequested, recallLanding.pathsRejected,
                recallLanding.landingsRejected, recallLanding.missingPoints, recallLanding.groundRejected,
                recallLanding.wetPoints, recallLanding.pathStartFailed);
            Logger::Debug(message);
        }
        if (TryGroundRecallLanding(horse, player, horsePos, now))
            return;
        recallLanding.planning = false;
        if (Logger::IsDebugEnabled())
            Logger::Debug("DisableHorseWhistleDistance: no off-screen landing; trying native recall without relocation.");
    }

    bool RecallHorseHasFooting(std::uint32_t horse)
    {
        if (!InvokeInt(hasCollisionLoadedAroundEntity, horse) || InvokeInt(isEntityWaitingForWorldCollision, horse))
            return false;
        nativeInit(isEntityInAir);
        nativePush64(horse);
        nativePush64(1);
        return static_cast<std::uint32_t>(*nativeCall()) == 0;
    }

    void RemoveHorseBlipModifier(std::uint32_t modifier)
    {
        nativeInit(blipRemoveModifier);
        nativePush64(horseBlip);
        nativePush64(modifier);
        nativeCall();
    }

    void RestoreHorseBlip()
    {
        if ((horseBlipOverridden || horseBlipPulsing) && horseBlip && horseBlipOwner &&
            InvokeInt(doesEntityExist, horseBlipOwner) &&
            InvokeInt(getBlipFromEntity, horseBlipOwner) == horseBlip &&
            InvokeInt(doesBlipExist, horseBlip))
        {
            if (horseBlipOverridden)
                RemoveHorseBlipModifier(inRangeModifier);
            if (horseBlipPulsing)
                RemoveHorseBlipModifier(recallPulseModifier);
        }
        horseBlip = 0;
        horseBlipOwner = 0;
        horseBlipOverridden = false;
        horseBlipPulsing = false;
    }

    void UpdateHorseBlip(std::uint32_t player, bool onMount, ULONGLONG now)
    {
        if (!disableWhistleDistance || now < nextBlipRefresh)
            return;
        nextBlipRefresh = now + horseBlipRefreshMs;
        if (onMount || Main::MissionState::IsActiveOrRecentlyEnded(1500))
        {
            RestoreHorseBlip();
            return;
        }
        const std::uint32_t horse = GetUsableHorse(player);
        if (!horse)
        {
            RestoreHorseBlip();
            return;
        }
        if (recentWhistleHorse != 0 && recentWhistleHorse != horse)
            ResetWhistleState();
        Position playerPos = {}, horsePos = {};
        if (!ReadPosition(player, playerPos) || !ReadPosition(horse, horsePos))
            return;
        if (recentDistantWhistleUntil != 0 &&
            DistanceSquared(playerPos, horsePos) < 35.0f * 35.0f)
        {
            helpSuppressionUntil = 0;
            recentDistantWhistleUntil = 0;
            recentWhistleHorse = 0;
        }
        const std::uint32_t blip = InvokeInt(getBlipFromEntity, horse);
        if (!blip || !InvokeInt(doesBlipExist, blip))
        {
            RestoreHorseBlip();
            return;
        }
        if (blip != horseBlip || horse != horseBlipOwner)
        {
            RestoreHorseBlip();
            horseBlip = blip;
            horseBlipOwner = horse;
        }
        if (DistanceSquared(playerPos, horsePos) > 140.0f * 140.0f)
        {
            nativeInit(blipRemoveModifier);
            nativePush64(blip);
            nativePush64(outOfRangeModifier);
            nativeCall();
            nativeInit(blipAddModifier);
            nativePush64(blip);
            nativePush64(inRangeModifier);
            nativeCall();
            horseBlipOverridden = true;
        }
        else if (horseBlipOverridden)
        {
            RemoveHorseBlipModifier(inRangeModifier);
            horseBlipOverridden = false;
        }

        const bool shouldPulse = recallingHorse == horse ||
            (pendingWhistle && pendingWhistleHorse == horse && recentWhistleHorse == horse);
        if (shouldPulse && !horseBlipPulsing)
        {
            nativeInit(blipAddModifier);
            nativePush64(blip);
            nativePush64(recallPulseModifier);
            nativeCall();
            horseBlipPulsing = true;
        }
        else if (!shouldPulse && horseBlipPulsing)
        {
            RemoveHorseBlipModifier(recallPulseModifier);
            horseBlipPulsing = false;
        }
    }

    void UpdateWhistleHelp(ULONGLONG now)
    {
        if (!disableWhistleDistance || now < nextHelpPoll)
            return;
        nextHelpPoll = now + (helpSuppressionUntil > now ? horseHelpPollMs : horseBlipRefreshMs);
        const std::uint32_t message = InvokeInt(uiFeedGetCurrentMessage, 1);
        if (helpSuppressionUntil > now)
        {
            if (message != 0 && message != 0xFFFFFFFFu &&
                (message != helpMessageBeforeWhistle || message == lastClearedHelpMessage) &&
                (message != lastClearedHelpMessage || now - lastHelpClearAt >= horseHelpClearRepeatMs))
            {
                nativeInit(uiFeedClearHelpTextFeed);
                nativePush64(message);
                nativePush64(1);
                nativeCall();
                lastClearedHelpMessage = message;
                lastHelpClearAt = now;
                if (Logger::IsDebugEnabled())
                    Logger::Debug("DisableHorseWhistleDistance: cleared out-of-range whistle help message.");
            }
        }
        else
        {
            helpSuppressionUntil = 0;
            previousHelpMessage = message;
            if (recentDistantWhistleUntil <= now)
                lastClearedHelpMessage = 0;
        }
    }

    void RequestWhistle(std::uint32_t horse, std::uint32_t player)
    {
        nativeInit(taskGoToWhistle);
        nativePush64(horse);
        nativePush64(player);
        nativePush64(0);
        nativeCall();
    }

    void RequestFollow(std::uint32_t horse, std::uint32_t player, bool recall = false)
    {
        nativeInit(taskFollowToOffsetOfEntity);
        nativePush64(horse);
        nativePush64(player);
        nativePush64(FloatArg(recall ? 0.0f : 1.5f));
        nativePush64(FloatArg(recall ? 0.0f : -8.0f));
        nativePush64(FloatArg(0.0f));
        nativePush64(FloatArg(1.4f));
        nativePush64(static_cast<std::uint64_t>(recall ? horseRecallApproachMs : -1));
        nativePush64(FloatArg(recall ? 8.0f : 5.0f));
        nativePush64(recall ? 0 : 1);
        nativePush64(0);
        nativePush64(0);
        nativePush64(0);
        nativePush64(0);
        nativeCall();
    }

    void UpdateRecall(std::uint32_t player, ULONGLONG now)
    {
        if (!recallingHorse || now < nextRecallCheck)
            return;
        const std::uint32_t horse = GetUsableHorse(player);
        if (horse != recallingHorse || (!recallLanding.planning && InvokeInt(isPedFleeing, horse)))
        {
            ReleaseHorseNoShow(recallLanding.whistleFiltered, player);
            ResetRecall();
            return;
        }
        nextRecallCheck = now + horseFollowRefreshMs;
        Position playerPos = {}, horsePos = {};
        if (!ReadPosition(player, playerPos) || !ReadPosition(horse, horsePos))
        {
            if (now - lastRecallProgressAt >= horseRecallStallMs)
            {
                ReleaseHorseNoShow(recallLanding.whistleFiltered, player);
                ResetRecall();
            }
            return;
        }

        const float distance = std::sqrt(DistanceSquared(playerPos, horsePos));
        if (distance <= 8.0f && (!recallLanding.whistleFiltered || !recallLanding.settleExpiresAt))
        {
            ResetRecall();
            return;
        }
        if (recallLanding.planning)
        {
            nextRecallCheck = now + horseRecallPathPollMs;
            UpdateRecallLanding(horse, playerPos, horsePos, now);
            return;
        }
        if (!recallApproachIssued)
        {
            const bool relocated = recallLanding.settleExpiresAt != 0;
            Position ground = horsePos;
            if (relocated && (!RecallHorseHasFooting(horse) ||
                DistanceSquared(horsePos, recallLanding.destination) > 6.0f * 6.0f || !ReadRecallGround(ground)))
            {
                if (now < recallLanding.settleExpiresAt)
                    nextRecallCheck = now + 150;
                else
                {
                    if (Logger::IsDebugEnabled())
                        Logger::Debug("DisableHorseWhistleDistance: recall stopped because the horse had no confirmed footing.");
                    ReleaseHorseNoShow(recallLanding.whistleFiltered, player);
                    ResetRecall();
                }
                return;
            }
            recallLanding.settleExpiresAt = 0;
            if (relocated)
                recallLanding.whistleFiltered = false;
            if (distance <= 8.0f)
            {
                ResetRecall();
                return;
            }
            RequestWhistle(horse, player);
            recallApproachIssued = true;
            lastRecallDistance = distance;
            lastRecallProgressAt = now;
            if (Logger::IsDebugEnabled())
                Logger::Debug(relocated ? "DisableHorseWhistleDistance: issued native whistle task after landing." :
                    "DisableHorseWhistleDistance: issued native whistle task from the horse's current location.");
            return;
        }
        if (distance < lastRecallDistance - 2.0f)
        {
            lastRecallDistance = distance;
            lastRecallProgressAt = now;
        }
        if (now - lastRecallProgressAt < horseRecallStallMs)
            return;
        if (recallRecoveryIssued || !RecallHorseHasFooting(horse))
        {
            if (!recallRecoveryIssued && Logger::IsDebugEnabled())
                Logger::Debug("DisableHorseWhistleDistance: native recall stalled; approach skipped because footing is unconfirmed.");
            ReleaseHorseNoShow(recallLanding.whistleFiltered, player);
            ResetRecall();
            return;
        }

        RequestFollow(horse, player, true);
        recallRecoveryIssued = true;
        lastRecallDistance = distance;
        lastRecallProgressAt = now;
        if (Logger::IsDebugEnabled())
            Logger::Debug("DisableHorseWhistleDistance: issued approach task after stalled recall.");
    }

    void UpdateHorseCommands(std::uint32_t player, bool onMount, ULONGLONG now)
    {
        if (!disableWhistleDistance && !fixFollowBehavior)
            return;
        if ((onMount || (helpSuppressionUntil > now && !InvokeInt(isPedOnFoot, player))) &&
            (pendingWhistle || recallingHorse || followActive || helpSuppressionUntil > now || recentDistantWhistleUntil > now))
        {
            CancelFollow();
            ResetWhistleState();
        }
        UpdateWhistleHelp(now);
        if (disableWhistleDistance && helpSuppressionUntil > now &&
            recentDistantWhistleUntil > now && Pressed(whistleControl))
            helpSuppressionUntil = now + horseWhistleHelpWindowMs;
        const bool whistle = disableWhistleDistance && JustPressed(whistleControl);
        const bool follow = fixFollowBehavior && JustPressed(followControl);
        const bool stop = (fixFollowBehavior || pendingWhistle || recallingHorse) &&
            (JustPressed(stayControl) || JustPressed(fleeControl));
        if (!whistle && !follow && !stop && !followActive && !pendingWhistle && !recallingHorse)
            return;
        if (stop || onMount || !InvokeInt(isPedOnFoot, player) || Main::MissionState::IsActiveOrRecentlyEnded(1500))
        {
            CancelFollow();
            ResetWhistleState();
            return;
        }
        if (whistle || follow)
        {
            if (whistle && horseNoShowCall.site && Logger::IsDebugEnabled())
            {
                horseNoShowPlayer.store(player);
                horseSpeechTraceUntil.store(now + 12000);
            }
            const std::uint32_t horse = GetUsableHorse(player);
            if (!horse)
            {
                horseNoShowUntil.store(0);
                CancelFollow();
                return;
            }
            if (follow)
            {
                ResetRecall();
                pendingWhistle = false;
                pendingWhistleFiltered = false;
                horseNoShowUntil.store(0);
                followActive = true;
                followTaskIssued = false;
                followHorse = horse;
                followTaskAt = now + 400;
                lastFollowProgressAt = now;
                lastFollowDistance = 0.0f;
                nextFollowCheck = followTaskAt;
            }
            if (whistle && !follow)
            {
                Position playerPos = {}, horsePos = {};
                const bool positionsAvailable = ReadPosition(player, playerPos) && ReadPosition(horse, horsePos);
                const float distanceSq = positionsAvailable ? DistanceSquared(playerPos, horsePos) : 0.0f;
                const bool distantHorse = positionsAvailable && distanceSq > 140.0f * 140.0f;
                if (distantHorse)
                {
                    recentDistantWhistleUntil = now + horseDistantWhistleGraceMs;
                    recentWhistleHorse = horse;
                }
                else if (positionsAvailable && distanceSq < 35.0f * 35.0f)
                {
                    recentDistantWhistleUntil = 0;
                    recentWhistleHorse = 0;
                    helpSuppressionUntil = 0;
                }
                if (distantHorse || recentDistantWhistleUntil > now)
                {
                    if (helpSuppressionUntil <= now)
                        helpMessageBeforeWhistle = previousHelpMessage;
                    helpSuppressionUntil = now + horseWhistleHelpWindowMs;
                    nextHelpPoll = now + 50;
                }
                if (!pendingWhistle && !recallLanding.planning && !recallLanding.settleExpiresAt && now >= nextWhistleAt)
                {
                    nextWhistleAt = now + horseWhistleCooldownMs;
                    ResetRecall();
                    pendingWhistle = true;
                    pendingWhistleFiltered = distantHorse && SuppressHorseNoShow(player, now);
                    pendingWhistleHorse = horse;
                    pendingWhistleAt = now + 350;
                    if (Logger::IsDebugEnabled())
                    {
                        char message[140]{};
                        std::snprintf(message, sizeof(message),
                            "DisableHorseWhistleDistance: whistle horse=%u distance=%.1f dialogueFilter=%s.",
                            horse, positionsAvailable ? std::sqrt(distanceSq) : -1.0f,
                            pendingWhistleFiltered ? "true" : "false");
                        Logger::Debug(message);
                    }
                }
            }
        }
        if (pendingWhistle && now >= pendingWhistleAt)
        {
            pendingWhistle = false;
            const bool filtered = pendingWhistleFiltered;
            pendingWhistleFiltered = false;
            const std::uint32_t requestedHorse = pendingWhistleHorse;
            pendingWhistleHorse = 0;
            pendingWhistleAt = 0;
            const std::uint32_t horse = GetUsableHorse(player);
            if (horse != 0 && horse == requestedHorse)
            {
                Position playerPos = {}, horsePos = {};
                if (ReadPosition(player, playerPos) && ReadPosition(horse, horsePos))
                {
                    const float distanceSq = DistanceSquared(playerPos, horsePos);
                    if (distanceSq > 140.0f * 140.0f)
                    {
                        recallingHorse = horse;
                        recallLanding.playerStart = playerPos;
                        recallLanding.routeTarget = playerPos;
                        Position trail{};
                        if (ReadRecallNavmeshPoint(playerPos.x, playerPos.y, playerPos.z + 2.0f, trail) &&
                            DistanceSquared(playerPos, trail) <= 7.0f * 7.0f &&
                            std::fabs(playerPos.z - trail.z) <= 3.0f && ReadRecallGround(trail))
                            recallLanding.routeTarget = trail;
                        recallLanding.planning = true;
                        recallLanding.whistleFiltered = filtered;
                        nextRecallCheck = now;
                        lastRecallProgressAt = now;
                    }
                }
            }
            if (!recallLanding.planning)
                ReleaseHorseNoShow(filtered, player);
        }
        UpdateRecall(player, now);
        if (recallingHorse || !followActive || now < nextFollowCheck)
            return;
        nextFollowCheck = now + horseFollowRefreshMs;
        const std::uint32_t horse = GetUsableHorse(player);
        if (horse == 0 || horse != followHorse)
        {
            CancelFollow();
            return;
        }
        if (InvokeInt(isPedFleeing, horse))
            return;
        Position playerPos = {}, horsePos = {};
        if (!ReadPosition(player, playerPos) || !ReadPosition(horse, horsePos))
            return;
        const float distanceSq = DistanceSquared(playerPos, horsePos);
        const float distance = std::sqrt(distanceSq);
        Position forward = {};
        const bool isAhead = ReadForward(player, forward) &&
            (horsePos.x - playerPos.x) * forward.x +
            (horsePos.y - playerPos.y) * forward.y > 2.0f;
        if (distance < 8.0f && !isAhead)
        {
            lastFollowDistance = distance;
            lastFollowProgressAt = now;
            return;
        }
        if (!followTaskIssued || lastFollowDistance <= 0.0f || distance < lastFollowDistance - 2.0f)
        {
            lastFollowDistance = distance;
            lastFollowProgressAt = now;
        }
        if (!followTaskIssued || ((isAhead || distance > 18.0f) &&
            now - lastFollowProgressAt >= horseFollowRecoveryMs &&
            now - followTaskAt >= horseFollowRecoveryMs))
        {
            RequestFollow(horse, player);
            followTaskIssued = true;
            followTaskAt = now;
            lastFollowProgressAt = now;
            lastFollowDistance = distance;
            if (Logger::IsDebugEnabled())
                Logger::Debug("FixHorseFollowBehavior: applied native persistent follow task.");
        }
    }

    void LogState(const char* event, std::uint64_t ped, bool onMount)
    {
        if (!Logger::IsDebugEnabled())
            return;

        char message[256] = {};
        std::snprintf(message, sizeof(message), "Horse: %s ped=%llu onMount=%s noAutoEquip=%s noAutoHolster=%s",
            event, static_cast<unsigned long long>(ped), onMount ? "true" : "false",
            disableAutoEquip ? "true" : "false", disableAutoHolster ? "true" : "false");
        Logger::Debug(message);
    }

}

namespace Main::Horse
{
    void Initialize(bool noAutoHorseEquip, bool noAutoHorseHolster, bool noHorseAutoJump,
        bool noHorseWhistleDistance, bool horseFollowBehaviorFix)
    {
        ResetWeaponTracking();
        disableAutoEquip = noAutoHorseEquip;
        protectedAutoEquipPed.store(0);
        mountedPlayerAddress.store(0, std::memory_order_release);
        disableAutoHolster = noAutoHorseHolster;
        if (!disableAutoEquip && !disableAutoHolster)
            recentDismountUntil = 0;
        disableAutoJump = noHorseAutoJump;
        disableWhistleDistance = noHorseWhistleDistance;
        fixFollowBehavior = horseFollowBehaviorFix;
        CancelFollow();
        RestoreHorseBlip();
        ResetWhistleState();
        nextBlipRefresh = 0;
        nextHorseGameplayCheck = 0;
        horseGameplayReady = true;
        if (disableWhistleDistance)
        {
            InstallHorseNoShowHook();
            whistleControl = HashName("INPUT_WHISTLE");
            inRangeModifier = HashName("BLIP_MODIFIER_PLAYER_HORSE_IN_RANGE");
            recallPulseModifier = HashName("BLIP_MODIFIER_PULSE_FOREVER");
            outOfRangeModifier = HashName("BLIP_MODIFIER_PLAYER_HORSE_OUT_OF_RANGE");
        }
        if (fixFollowBehavior)
            followControl = HashName("INPUT_HORSE_COMMAND_FOLLOW");
        if (disableWhistleDistance || fixFollowBehavior)
        {
            stayControl = HashName("INPUT_HORSE_COMMAND_STAY");
            fleeControl = HashName("INPUT_HORSE_COMMAND_FLEE");
        }
        if (disableAutoHolster)
        {
            unarmedWeapon = HashName("WEAPON_UNARMED");
            bowWeapon = HashName("WEAPON_BOW");
            improvedBowWeapon = HashName("WEAPON_BOW_IMPROVED");
            wheelControl = HashName("INPUT_OPEN_WHEEL_MENU");
            holsterControl = HashName("INPUT_TOGGLE_HOLSTER");
        }
        if (disableAutoEquip || disableAutoHolster)
            Logger::Log("[INFO] Horse: weapon settings loaded.");
        if (disableAutoEquip)
            Logger::Log(InstallForceAutoEquipHook() ?
                "[INFO] DisableAutoHorseEquip: forced equip native hook installed." :
                "[WARNING] DisableAutoHorseEquip: forced equip native hook unavailable; using the per-frame reset.");
        if (disableAutoHolster)
            InstallMountedWeaponHooks();
        if (disableAutoJump)
            Logger::Log("[INFO] DisableHorseAutoJump: enabled.");
        if (disableWhistleDistance)
            Logger::Log("[INFO] DisableHorseWhistleDistance: recall enabled for loaded horses.");
        if (fixFollowBehavior)
            Logger::Log("[INFO] FixHorseFollowBehavior: enabled.");
    }

    void Update()
    {
        if (!disableAutoEquip && !disableAutoHolster && !disableAutoJump && !disableWhistleDistance && !fixFollowBehavior)
            return;

        nativeInit(playerPedId);
        const std::uint64_t ped = static_cast<std::uint32_t>(*nativeCall());
        if (ped == 0 || (ped != lastPlayerPed && !InvokeInt(doesEntityExist, ped)))
        {
            protectedAutoEquipPed.store(0);
            ResetWeaponTracking();
            mountedPlayerAddress.store(0, std::memory_order_release);
            lastPlayerPed = 0;
            mounted = false;
            recentDismountUntil = 0;
            CancelFollow();
            ResetWhistleState();
            RestoreHorseBlip();
            nextHorseGameplayCheck = 0;
            horseGameplayReady = false;
            return;
        }

        if (lastPlayerPed != ped)
        {
            protectedAutoEquipPed.store(0);
            ResetWeaponTracking();
            CancelFollow();
            ResetWhistleState();
            RestoreHorseBlip();
            lastPlayerPed = ped;
            nextHorseGameplayCheck = 0;
            mounted = false;
            recentDismountUntil = 0;
        }

        nativeInit(isPedOnMount);
        nativePush64(ped);
        const bool onMount = static_cast<std::uint32_t>(*nativeCall()) != 0;
        const auto playerAddress = disableAutoHolster && onMount && (timedSelectionCall.site || queuedFistsCall.site) ?
            reinterpret_cast<std::uintptr_t>(getScriptHandleBaseAddress(static_cast<int>(ped))) : 0;
        mountedPlayerAddress.store(playerAddress, std::memory_order_release);
        const ULONGLONG now = GetTickCount64();
        const bool mountChanged = mounted != onMount;
        if (mountChanged && !onMount)
            recentDismountUntil = now + 3000;
        protectedAutoEquipPed.store(disableAutoEquip && (onMount || now < recentDismountUntil) ?
            static_cast<std::uint32_t>(ped) : 0);
        if (disableWhistleDistance || fixFollowBehavior)
        {
            if (now >= nextHorseGameplayCheck)
            {
                nextHorseGameplayCheck = now + horseGameplayCheckMs;
                horseGameplayReady = !InvokeBoolean(getLoadingScreenActive) &&
                    InvokeBoolean(isScreenFadedIn) &&
                    !InvokeInt(isPedDeadOrDying, ped) &&
                    !Main::MissionState::IsActiveOrRecentlyEnded(1500);
            }
            if (horseGameplayReady)
            {
                UpdateHorseCommands(static_cast<std::uint32_t>(ped), onMount, now);
                UpdateHorseBlip(static_cast<std::uint32_t>(ped), onMount, now);
            }
            else
            {
                CancelFollow();
                ResetWhistleState();
                RestoreHorseBlip();
            }
        }
        if (onMount && disableAutoJump)
        {
            nativeInit(getMount);
            nativePush64(ped);
            const std::uint64_t mount = static_cast<std::uint32_t>(*nativeCall());
            if (mount != 0)
            {
                nativeInit(setPedResetFlag);
                nativePush64(mount);
                nativePush64(disableHorseAutoJumpFlag);
                nativePush64(1);
                nativeCall();
            }
        }

        if (mountChanged && onMount)
        {
            ResetWeaponTracking();
            recentDismountUntil = 0;
        }

        const bool protectWeapons = onMount || now < recentDismountUntil;
        if (protectWeapons && (disableAutoEquip || disableAutoHolster))
        {
            nativeInit(setForceAutoEquip);
            nativePush64(ped);
            nativePush64(0);
            nativeCall();
        }

        if (disableAutoHolster && protectWeapons)
        {
            nativeInit(setInstantlyStoreLongarmsOnDismount);
            nativePush64(ped);
            nativePush64(0);
            nativePush64(0);
            nativeCall();
            UpdateWeaponTracking(ped, now, onMount);
        }
        else if (weaponTrackingReady)
            ResetWeaponTracking();

        if (mountChanged && Logger::IsDebugEnabled())
            LogState(onMount ? "mounted" : "dismounted", ped, onMount);
        mounted = onMount;
    }

    void Shutdown()
    {
        protectedAutoEquipPed.store(0);
        if (forceAutoEquipEntry)
            ReplaceForceAutoEquipEntry(forceAutoEquipEntry, forceAutoEquipJump, forceAutoEquipPrologue);
        mountedPlayerAddress.store(0, std::memory_order_release);
        horseNoShowUntil.store(0);
        if (horseNoShowCall.site)
            ReplaceTimedSelectionCall(horseNoShowCall.site, horseNoShowCall.patch, horseNoShowBytes);
        if (timedSelectionCall.site)
            ReplaceTimedSelectionCall(timedSelectionCall.site, timedSelectionCall.patch, timedSelectionBytes);
        if (queuedFistsCall.site)
            ReplaceTimedSelectionCall(queuedFistsCall.site, queuedFistsCall.patch, queuedFistsBytes);
    }

    bool NeedsAutoJumpFrameUpdate()
    {
        return mounted && disableAutoJump;
    }

    bool NeedsFastUpdate()
    {
        return (disableAutoEquip || disableAutoHolster) && (mounted || GetTickCount64() < recentDismountUntil);
    }

    bool NeedsPerFrameUpdate()
    {
        return ((disableAutoEquip || disableAutoHolster) && (mounted || GetTickCount64() < recentDismountUntil)) ||
            (mounted && disableAutoJump) || disableWhistleDistance || fixFollowBehavior;
    }
}
