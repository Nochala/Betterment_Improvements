#include "ConfigMenu.h"
#include "../../Headers/GameplayFixes.h"
#include "../../Headers/Logger.h"
#include "../Headers/Helpers/ModReload.h"
#include "../Headers/Helpers/Language.h"
#include "../Headers/NotifStats.h"
#include "main.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <map>
#include <cwchar>
#include <cwctype>
#include <string>
#include <vector>
#include <utility>

namespace
{
    const char* MenuText(const char* text)
    {
        return Main::Language::Translate(text, text);
    }

    constexpr std::uint64_t drawRect = 0x405224591DF02025ULL;
    constexpr std::uint64_t setScriptGfxDrawOrder = 0xCFCC78391C8B3814ULL;
    constexpr std::uint64_t createVarString = 0xFA925AC00EB830B9ULL;
    constexpr std::uint64_t bgDisplayText = 0x16794E044C9EFB58ULL;
    constexpr std::uint64_t bgSetTextScale = 0xA1253A3C870B6843ULL;
    constexpr std::uint64_t bgSetTextColor = 0x16FA5CE47F184F1EULL;
    constexpr std::uint64_t drawSprite = 0xC9884ECADE94CB34ULL;
    constexpr std::uint64_t requestStreamedTextureDict = 0xC1BA29DF5631B0F8ULL;
    constexpr std::uint64_t hasStreamedTextureDictLoaded = 0x54D6900929CCF162ULL;
    constexpr std::uint64_t isPauseMenuActive = 0x535384D6067BA42EULL;
    constexpr std::uint64_t isPlayerPlaying = 0xBFFB35986CAAE58CULL;
    constexpr std::uint64_t playerId = 0x217E9DC48139933DULL;
    constexpr std::uint64_t isLoadingScreenActive = 0x71D4BF5890659B0CULL;
    constexpr std::uint64_t playerPedId = 0x096275889B8E0EE0ULL;
    constexpr std::uint64_t doesEntityExist = 0xD42BD6EB2E0F1677ULL;
    constexpr std::uint64_t isScreenFadedIn = 0x37F9A426FBCF4AF2ULL;
    constexpr std::uint64_t playSoundFrontend = 0x67C540AA08E4A6F5ULL;

    enum Input : unsigned
    {
        Toggle = 1,
        Up = 2,
        Down = 4,
        Left = 8,
        Right = 16,
        Select = 32,
        Back = 64
    };

    enum class Page
    {
        Root,
        MenuSettings,
        GeneralSettings,
        IniSections,
        IniEntries
    };

    enum class ValueType
    {
        Boolean,
        Number,
        MenuKey,
        Modifier,
        Text
    };

    struct Entry
    {
        std::wstring key;
        std::wstring value;
        std::wstring savedValue;
        ValueType type = ValueType::Text;
        float minValue = 0.0f;
        float maxValue = 0.0f;
        float increment = 0.0f;
    };

    struct MenuRow
    {
        int entryIndex = -1;
        const char* heading = nullptr;
    };

    struct Section
    {
        std::wstring name;
        std::vector<Entry> entries;
        std::vector<MenuRow> menuRows;
        std::vector<int> entryRows;
    };

    std::wstring configPath;
    std::wstring cachePath;
    std::vector<Section> sections;
    Section generalSection;
    Page page = Page::Root;
    int menuPositionX = 3;
    int menuPositionY = 5;
    int menuSize = 100;
    int menuOpacity = 100;
    constexpr int fpsCounterRow = 4;
    constexpr int menuAudioRow = fpsCounterRow + 1;
    constexpr int menuDefaultsRow = menuAudioRow + 1;
    constexpr std::uint64_t getFrameCount = 0x77DFA958FCF100C1ULL;
    bool fpsCounterEnabled = false;
    bool savedFpsCounterEnabled = false;
    bool menuAudioEnabled = true;
    int savedMenuPositionX = 3;
    int savedMenuPositionY = 5;
    int savedMenuSize = 100;
    int savedMenuOpacity = 100;
    bool savedMenuAudioEnabled = true;
    bool menuPreferencesDirty = false;
    GameplayFixes::MenuSettingChanges pendingChanges;
    std::map<std::pair<std::wstring, std::wstring>, std::wstring> originalRestartValues;
    bool restartPendingFromDisk = false;
    std::string actionStatus;
    std::atomic<unsigned> pendingInput{ 0 };
    std::atomic<int> captureMode{ 0 };
    std::atomic<int> capturedKey{ 0 };
    std::atomic<bool> configured{ false };
    std::atomic<bool> menuOpen{ false };
    std::atomic<int> menuKey{ VK_F8 };
    std::atomic<unsigned> menuModifier{ 0 };
    int currentSection = -1;
    int selected = 0;
    ULONGLONG lastNavigationSoundAt = 0;
    float menuReveal = 0.0f;
    float menuRevealStart = 0.0f;
    float menuRevealTarget = 0.0f;
    ULONGLONG menuTransitionStartedAt = 0;
    bool menuTransitionActive = false;

    std::uint64_t FloatArgument(float value)
    {
        std::uint32_t bits = 0;
        std::memcpy(&bits, &value, sizeof(bits));
        return bits;
    }

    bool Same(const std::wstring& left, const wchar_t* right)
    {
        return CompareStringOrdinal(left.c_str(), -1, right, -1, TRUE) == CSTR_EQUAL;
    }

    std::string Narrow(const std::wstring& value)
    {
        if (value.empty())
            return {};
        const int required = WideCharToMultiByte(CP_UTF8, 0, value.c_str(), static_cast<int>(value.size()), nullptr, 0, nullptr, nullptr);
        if (required <= 0)
            return {};
        std::string result(required, '\0');
        WideCharToMultiByte(CP_UTF8, 0, value.c_str(), static_cast<int>(value.size()), result.data(), required, nullptr, nullptr);
        for (char& character : result)
            if (character == '<' || character == '>' || character == '&')
                character = ' ';
        return result;
    }

    bool ParseNumber(const std::wstring& value, float& result)
    {
        wchar_t* end = nullptr;
        const float parsed = std::wcstof(value.c_str(), &end);
        if (end == value.c_str() || *end != L'\0' || !std::isfinite(parsed))
            return false;
        result = parsed;
        return true;
    }

    std::wstring CacheFilePath(const std::wstring& iniPath)
    {
        const size_t separator = iniPath.find_last_of(L"\\/");
        if (separator == std::wstring::npos)
            return {};
        std::wstring directory = iniPath.substr(0, separator);
        const size_t folderStart = directory.find_last_of(L"\\/");
        if (!Same(directory.substr(folderStart == std::wstring::npos ? 0 : folderStart + 1), L"BettermentImprovements"))
        {
            directory += L"\\BettermentImprovements";
            if (!CreateDirectoryW(directory.c_str(), nullptr))
            {
                const DWORD attributes = GetFileAttributesW(directory.c_str());
                if (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_DIRECTORY))
                    return {};
            }
        }
        return directory + L"\\MenuSettings.cache";
    }

    int ReadCacheNumber(const wchar_t* key, int fallback, int minimum, int maximum, int step = 1)
    {
        wchar_t buffer[32] = {};
        const std::wstring defaultValue = std::to_wstring(fallback);
        GetPrivateProfileStringW(L"Menu", key, defaultValue.c_str(), buffer, 32, cachePath.c_str());
        wchar_t* end = nullptr;
        const long value = std::wcstol(buffer, &end, 10);
        if (end == buffer || *end != L'\0' || value < minimum || value > maximum || value % step != 0)
            return fallback;
        return static_cast<int>(value);
    }

    void RecordSavedMenuPreferences()
    {
        savedMenuPositionX = menuPositionX;
        savedMenuPositionY = menuPositionY;
        savedMenuSize = menuSize;
        savedMenuOpacity = menuOpacity;
        savedFpsCounterEnabled = fpsCounterEnabled;
        savedMenuAudioEnabled = menuAudioEnabled;
        menuPreferencesDirty = false;
    }

    void RefreshMenuPreferencesDirty()
    {
        menuPreferencesDirty = menuPositionX != savedMenuPositionX || menuPositionY != savedMenuPositionY ||
            menuSize != savedMenuSize || menuOpacity != savedMenuOpacity ||
            fpsCounterEnabled != savedFpsCounterEnabled || menuAudioEnabled != savedMenuAudioEnabled;
    }

    bool SaveMenuPreferences()
    {
        if (cachePath.empty())
        {
            Logger::FileWriteFailure(L"MenuSettings.cache", "resolve the cache path for writing", ERROR_PATH_NOT_FOUND);
            return false;
        }
        const std::wstring xValue = std::to_wstring(menuPositionX);
        const std::wstring yValue = std::to_wstring(menuPositionY);
        const std::wstring sizeValue = std::to_wstring(menuSize);
        const std::wstring opacityValue = std::to_wstring(menuOpacity);
        const wchar_t* fpsValue = fpsCounterEnabled ? L"true" : L"false";
        const wchar_t* audioValue = menuAudioEnabled ? L"true" : L"false";
        return Logger::WriteProfileValue(L"Menu", L"PositionX", xValue.c_str(), cachePath.c_str()) &&
            Logger::WriteProfileValue(L"Menu", L"PositionY", yValue.c_str(), cachePath.c_str()) &&
            Logger::WriteProfileValue(L"Menu", L"Size", sizeValue.c_str(), cachePath.c_str()) &&
            Logger::WriteProfileValue(L"Menu", L"Opacity", opacityValue.c_str(), cachePath.c_str()) &&
            Logger::WriteProfileValue(L"Menu", L"FpsCounter", fpsValue, cachePath.c_str()) &&
            Logger::WriteProfileValue(L"Menu", L"MenuAudio", audioValue, cachePath.c_str()) &&
            Logger::WriteProfileValue(L"Menu", L"Orientation", nullptr, cachePath.c_str());
    }

    void LoadMenuPreferences()
    {
        menuPositionX = 3;
        menuPositionY = 5;
        menuSize = 100;
        menuOpacity = 100;
        fpsCounterEnabled = false;
        menuAudioEnabled = true;
        if (cachePath.empty())
        {
            RecordSavedMenuPreferences();
            return;
        }
        menuPositionX = ReadCacheNumber(L"PositionX", -1, 0, 100);
        const bool migratePosition = menuPositionX < 0;
        if (migratePosition)
        {
            wchar_t position[32] = {};
            GetPrivateProfileStringW(L"Menu", L"Orientation", L"", position, 32, cachePath.c_str());
            menuPositionX = Same(position, L"Center") ? 50 : Same(position, L"Right") ? 96 : Same(position, L"Left") ? 4 : 3;
        }
        menuPositionY = ReadCacheNumber(L"PositionY", 5, 0, 100);
        menuSize = ReadCacheNumber(L"Size", 100, 70, 130, 10);
        menuOpacity = ReadCacheNumber(L"Opacity", 100, 30, 100, 10);
        wchar_t fps[16] = {};
        GetPrivateProfileStringW(L"Menu", L"FpsCounter", L"false", fps, 16, cachePath.c_str());
        fpsCounterEnabled = Same(fps, L"true") || Same(fps, L"1");
        wchar_t audio[16] = {};
        GetPrivateProfileStringW(L"Menu", L"MenuAudio", L"true", audio, 16, cachePath.c_str());
        menuAudioEnabled = !Same(audio, L"false") && !Same(audio, L"0");
        RecordSavedMenuPreferences();
    }

    void UpdateMenuTransitions(ULONGLONG now)
    {
        if (menuTransitionActive)
        {
            const float t = (std::min)(1.0f,
                static_cast<float>(now - menuTransitionStartedAt) / 175.0f);
            const float eased = t * t * (3.0f - 2.0f * t);
            menuReveal = menuRevealStart + (menuRevealTarget - menuRevealStart) * eased;
            if (t >= 1.0f)
            {
                menuReveal = menuRevealTarget;
                menuTransitionActive = false;
            }
        }
    }

    void BeginMenuTransition(bool opening, ULONGLONG now)
    {
        UpdateMenuTransitions(now);
        menuRevealStart = menuReveal;
        menuRevealTarget = opening ? 1.0f : 0.0f;
        menuTransitionStartedAt = now;
        menuTransitionActive = menuRevealStart != menuRevealTarget;
    }

    float MenuScale()
    {
        return static_cast<float>(menuSize) / 100.0f;
    }

    float MenuX(float x)
    {
        const float scale = MenuScale();
        const float left = static_cast<float>(menuPositionX) / 100.0f * (1.0f - 0.312f * scale);
        return left + (x - 0.026f) * scale;
    }

    float MenuY(float y)
    {
        const float scale = MenuScale();
        const float top = static_cast<float>(menuPositionY) / 100.0f * (1.0f - 0.513f * scale);
        return top + (y - 0.100f + (1.0f - menuReveal) * 0.010f) * scale;
    }

    int MenuAlpha(int alpha)
    {
        return static_cast<int>((static_cast<float>(alpha * menuOpacity) * menuReveal + 50.0f) / 100.0f);
    }

    Entry MakeEntry(const std::wstring& key, const std::wstring& value)
    {
        Entry result;
        result.key = key;
        result.value = value;
        result.savedValue = value;
        if (Same(key, L"MenuKey"))
            result.type = ValueType::MenuKey;
        else if (Same(key, L"MenuModifier"))
            result.type = ValueType::Modifier;
        else if (Same(key, L"FramerateLimit"))
        {
            result.type = ValueType::Number;
            result.minValue = 1.0f;
            result.maxValue = GameplayFixes::maximumFramerateLimit;
            result.increment = 1.0f;
        }
        else if (Same(key, L"ReduceColorCorrection"))
        {
            result.type = ValueType::Number;
            result.maxValue = 100.0f;
            result.increment = 10.0f;
            result.value = std::to_wstring(GameplayFixes::ParseColorCorrectionReduction(value));
            result.savedValue = result.value;
        }
        else if (Same(value, L"true") || Same(value, L"false"))
            result.type = ValueType::Boolean;
        else
        {
            float number = 0.0f;
            if (ParseNumber(value, number))
            {
                if (Same(key, L"CameraFOVOffset"))
                {
                    result.type = ValueType::Number;
                    result.minValue = -3.0f;
                    result.maxValue = 5.0f;
                    result.increment = 0.25f;
                }
            }
        }
        return result;
    }

    const wchar_t* DefaultSettingValue(const std::wstring& section, const std::wstring& key)
    {
        struct SettingDefault { const wchar_t* section; const wchar_t* key; const wchar_t* value; };
        static constexpr SettingDefault defaults[] =
        {
            { L"General", L"ScriptHookV2CrashFix", L"true" },
            { L"General", L"Logging", L"true" },
            { L"General", L"DebugLogging", L"true" },
            { L"General", L"FramerateCap", L"false" },
            { L"General", L"FramerateLimit", L"60" },
            { L"General", L"Notification", L"true" },
            { L"General", L"MenuKey", L"F8" },
            { L"General", L"MenuModifier", L"none" },
            { L"Startup", L"SkipIntroSplashes", L"false" },
            { L"Startup", L"SkipLegal", L"false" },
            { L"Startup", L"StraightToStoryMode", L"false" },
            { L"Engine", L"TextureCrashFix", L"true" },
            { L"Engine", L"ExtendHeapLimits", L"true" },
            { L"Engine", L"ExtendPackfileLimits", L"true" },
            { L"Engine", L"ExtendStreamingPools", L"true" },
            { L"Engine", L"ExtendAssetPools", L"true" },
            { L"Engine", L"OptimizeStreamingMemory", L"true" },
            { L"Engine", L"TextureStreamingStutterFix", L"true" },
            { L"Engine", L"ImproveTextureStreaming", L"true" },
            { L"Engine", L"ScreenSpaceShadowFix", L"true" },
            { L"Engine", L"ImproveShaderCaching", L"true" },
            { L"Engine", L"ImprovePopulationStreaming", L"true" },
            { L"Engine", L"ExtendPedMemoryLimits", L"true" },
            { L"Engine", L"ExtendWeaponLimits", L"true" },
            { L"Gameplay", L"DisableAutoAmmoPickup", L"true" },
            { L"Gameplay", L"DisableAutoHorseEquip", L"true" },
            { L"Gameplay", L"DisableAutoHorseHolster", L"true" },
            { L"Gameplay", L"DisableOutOfBoundSnipers", L"false" },
            { L"Gameplay", L"DisableSpecialEditionContent", L"false" },
            { L"Gameplay", L"DisableHonorLossWhenMasked", L"true" },
            { L"Gameplay", L"DisableBodySearchHonorLoss", L"false" },
            { L"Gameplay", L"DisableAntagonizeHonorLoss", L"false" },
            { L"Gameplay", L"FixSelfDefenseHonorLoss", L"true" },
            { L"Gameplay", L"DisableHonorSystem", L"false" },
            { L"Gameplay", L"DisableBountyWhenMasked", L"true" },
            { L"Gameplay", L"FixSelfDefenseBounties", L"true" },
            { L"Gameplay", L"DisableBounties", L"false" },
            { L"Gameplay", L"FixHorseFollowBehavior", L"true" },
            { L"Gameplay", L"DisableHorseAutoJump", L"true" },
            { L"Gameplay", L"DisableHorseWhistleDistance", L"false" },
            { L"Player", L"DisableFirstPersonAutoRun", L"true" },
            { L"Player", L"QuickLootBodies", L"false" },
            { L"Player", L"QuickLootAnimals", L"false" },
            { L"Weapons", L"DisableEmptyAutoReload", L"true" },
            { L"Weapons", L"DisableAutoReload", L"true" },
            { L"Weapons", L"DisableDeadEyeAutoReload", L"false" },
            { L"Weapons", L"DisableForcedScope", L"true" },
            { L"Weapons", L"DisableHitmarkers", L"false" },
            { L"Weapons", L"DisableReticleHighlighting", L"false" },
            { L"Weapons", L"DisableArrowTrails", L"false" },
            { L"Weapons", L"DisableReticleSpread", L"false" },
            { L"Weapons", L"DisableReticleSway", L"false" },
            { L"Weapons", L"DisableWeaponDegradation", L"false" },
            { L"Visual", L"RemoveBlackBars", L"true" },
            { L"Visual", L"DisableVignette", L"false" },
            { L"Visual", L"DisableBloom", L"false" },
            { L"Visual", L"DisableChromaticAberration", L"false" },
            { L"Visual", L"ReduceColorCorrection", L"60" },
            { L"Visual", L"DisableFilmGrain", L"false" },
            { L"Visual", L"DisableScreenSpaceShadows", L"false" },
            { L"Visual", L"DisableScreenSpaceReflections", L"false" },
            { L"Visual", L"IncreaseWaterReflectionResolution", L"false" },
            { L"Visual", L"ImproveWaterReflectionDetail", L"false" },
            { L"Visual", L"UseDetailedCubemapTrees", L"false" },
            { L"Visual", L"ExtendWaterCubemapFallback", L"false" },
            { L"Visual", L"EnableVulkanWaterRayTracing", L"false" },
            { L"Visual", L"DisableWaterReflectionHeightField", L"false" },
            { L"Visual", L"DisableCompositeDithering", L"false" },
            { L"Visual", L"EnableDLSSAutoExposure", L"false" },
            { L"Visual", L"FixFullscreenTabOut", L"true" },
            { L"Visual", L"MinimizeOnTabOut", L"true" },
            { L"Visual", L"DisableIdleCamera", L"true" },
            { L"Visual", L"ReduceCameraShake", L"false" },
            { L"Visual", L"ReduceCameraSway", L"false" },
            { L"Visual", L"DisableCameraSmoothing", L"false" },
            { L"Visual", L"DisableHeadBob", L"false" },
            { L"Visual", L"CameraFOVOffset", L"0.0" },
            { L"Visual", L"DisableInteriorLighting", L"false" },
            { L"Visual", L"DisableDistantLights", L"false" },
            { L"Visual", L"DisableDrunkFilter", L"false" },
            { L"Visual", L"DisablePauseMenuFilter", L"false" },
            { L"Visual", L"DisableEagleEyeFilter", L"false" },
            { L"Visual", L"DisableDeadEyeFilter", L"false" },
            { L"Visual", L"DisableWeaponWheelFilter", L"false" },
            { L"Visual", L"DisableLowHealthFilter", L"false" },
            { L"Ambience", L"DisableAmbientMusic", L"false" },
            { L"Ambience", L"DisableCombatMusic", L"false" },
            { L"Ambience", L"DisableWantedMusic", L"false" },
            { L"Diagnostics", L"CrashDiagnostics", L"false" },
            { L"Diagnostics", L"CrashDiagnosticsGraphicsHooks", L"false" },
            { L"Weapons", L"DisableEmptyClipAutoReload", L"false" },
        };
        for (const auto& item : defaults)
            if (Same(section, item.section) && Same(key, item.key))
                return item.value;
        return nullptr;
    }

    const char* SubcategoryName(const std::wstring& section, const std::wstring& key)
    {
        if (Same(section, L"Engine"))
            return "MEMORY";
        struct GroupSetting { const wchar_t* section; const wchar_t* key; const char* heading; };
        static constexpr GroupSetting groups[] =
        {
            { L"Gameplay", L"DisableAutoAmmoPickup", "GENERAL" },
            { L"Gameplay", L"DisableAutoHorseEquip", "GENERAL" },
            { L"Gameplay", L"DisableAutoHorseHolster", "GENERAL" },
            { L"Gameplay", L"DisableOutOfBoundSnipers", "GENERAL" },
            { L"Gameplay", L"DisableSpecialEditionContent", "GENERAL" },
            { L"Gameplay", L"DisableHonorLossWhenMasked", "HONOR" },
            { L"Gameplay", L"DisableBodySearchHonorLoss", "HONOR" },
            { L"Gameplay", L"DisableAntagonizeHonorLoss", "HONOR" },
            { L"Gameplay", L"DisableAntagonizehHonorLoss", "HONOR" },
            { L"Gameplay", L"FixSelfDefenseHonorLoss", "HONOR" },
            { L"Gameplay", L"DisableHonorSystem", "HONOR" },
            { L"Gameplay", L"DisableBountyWhenMasked", "BOUNTY" },
            { L"Gameplay", L"FixSelfDefenseBounties", "BOUNTY" },
            { L"Gameplay", L"DisableBounties", "BOUNTY" },
            { L"Gameplay", L"FixHorseFollowBehavior", "HORSE" },
            { L"Gameplay", L"DisableHorseAutoJump", "HORSE" },
            { L"Gameplay", L"DisableHorseWhistleDistance", "HORSE" },
            { L"Engine", L"ScreenSpaceShadowFix", "SHADER" },
            { L"Engine", L"ImproveShaderCaching", "SHADER" },
            { L"Player", L"DisableFirstPersonAutoRun", "MOVEMENT" },
            { L"Player", L"QuickLootBodies", "LOOTING" },
            { L"Player", L"QuickLootAnimals", "LOOTING" },
            { L"Weapons", L"DisableEmptyAutoReload", "RELOADING" },
            { L"Weapons", L"DisableEmptyClipAutoReload", "RELOADING" },
            { L"Weapons", L"DisableAutoReload", "RELOADING" },
            { L"Weapons", L"DisableDeadEyeAutoReload", "RELOADING" },
            { L"Weapons", L"DisableForcedScope", "AIMING & EFFECTS" },
            { L"Weapons", L"DisableHitmarkers", "AIMING & EFFECTS" },
            { L"Weapons", L"DisableReticleHighlighting", "AIMING & EFFECTS" },
            { L"Weapons", L"DisableArrowTrails", "AIMING & EFFECTS" },
            { L"Weapons", L"DisableReticleSpread", "AIMING & EFFECTS" },
            { L"Weapons", L"DisableReticleSway", "AIMING & EFFECTS" },
            { L"Weapons", L"DisableWeaponDegradation", "MAINTENANCE" },
            { L"Visual", L"RemoveBlackBars", "DISPLAY" },
            { L"Visual", L"DisableVignette", "Graphics" },
            { L"Visual", L"DisableBloom", "Graphics" },
            { L"Visual", L"DisableChromaticAberration", "Graphics" },
            { L"Visual", L"ReduceColorCorrection", "Graphics" },
            { L"Visual", L"DisableFilmGrain", "Graphics" },
            { L"Visual", L"DisableScreenSpaceShadows", "Graphics" },
            { L"Visual", L"DisableScreenSpaceReflections", "Graphics" },
            { L"Visual", L"IncreaseWaterReflectionResolution", "Graphics" },
            { L"Visual", L"ImproveWaterReflectionDetail", "Graphics" },
            { L"Visual", L"UseDetailedCubemapTrees", "Graphics" },
            { L"Visual", L"ExtendWaterCubemapFallback", "Graphics" },
            { L"Visual", L"EnableVulkanWaterRayTracing", "Graphics" },
            { L"Visual", L"DisableWaterReflectionHeightField", "Graphics" },
            { L"Visual", L"DisableCompositeDithering", "Graphics" },
            { L"Visual", L"EnableDLSSAutoExposure", "DISPLAY" },
            { L"Visual", L"FixFullscreenTabOut", "DISPLAY" },
            { L"Visual", L"MinimizeOnTabOut", "DISPLAY" },
            { L"Visual", L"DisableIdleCamera", "CAMERA" },
            { L"Visual", L"ReduceCameraShake", "CAMERA" },
            { L"Visual", L"ReduceCameraSway", "CAMERA" },
            { L"Visual", L"DisableCameraSmoothing", "CAMERA" },
            { L"Visual", L"DisableHeadBob", "CAMERA" },
            { L"Visual", L"CameraFOVOffset", "CAMERA" },
            { L"Visual", L"DisableInteriorLighting", "WORLD" },
            { L"Visual", L"DisableDistantLights", "WORLD" },
            { L"Visual", L"DisableDrunkFilter", "FILTERS" },
            { L"Visual", L"DisablePauseMenuFilter", "FILTERS" },
            { L"Visual", L"DisableEagleEyeFilter", "FILTERS" },
            { L"Visual", L"DisableDeadEyeFilter", "FILTERS" },
            { L"Visual", L"DisableWeaponWheelFilter", "FILTERS" },
            { L"Visual", L"DisableLowHealthFilter", "FILTERS" },
        };
        for (const auto& group : groups)
            if (Same(section, group.section) && Same(key, group.key))
                return group.heading;
        return nullptr;
    }

    void ReadSections(const std::wstring& path, Section& general, std::vector<Section>& categories)
    {
        categories.clear();
        general = Section{};
        general.name = L"General";
        if (path.empty())
            return;
        std::vector<wchar_t> names(32768, L'\0');
        const DWORD nameLength = GetPrivateProfileSectionNamesW(names.data(), static_cast<DWORD>(names.size()), path.c_str());
        if (!nameLength || nameLength >= names.size() - 2)
            return;
        for (const wchar_t* name = names.data(); *name; name += std::wcslen(name) + 1)
        {
            if (Same(name, L"Experimental") || Same(name, L"Experimental Features"))
                continue;
            Section section;
            section.name = name;
            std::vector<wchar_t> data(65536, L'\0');
            const DWORD sectionLength = GetPrivateProfileSectionW(name, data.data(), static_cast<DWORD>(data.size()), path.c_str());
            if (sectionLength && sectionLength < data.size() - 2)
            {
                for (const wchar_t* line = data.data(); *line; line += std::wcslen(line) + 1)
                {
                    const std::wstring setting = line;
                    const size_t separator = setting.find(L'=');
                    if (separator == std::wstring::npos || separator == 0)
                        continue;
                    const std::wstring key = setting.substr(0, separator);
                    if (Same(section.name, L"General") &&
                        (Same(key, L"Enabled") || Same(key, L"SettingsMenu") || Same(key, L"Language")))
                        continue;
                    if (!Same(section.name, L"Visual") || DefaultSettingValue(section.name, key) != nullptr)
                        section.entries.push_back(MakeEntry(key, setting.substr(separator + 1)));
                }
            }
            if (Same(section.name, L"General"))
                general = std::move(section);
            else if (!section.entries.empty())
                categories.push_back(std::move(section));
        }
    }

    void ReloadSections()
    {
        ReadSections(configPath, generalSection, sections);
        for (auto& section : sections)
            for (auto& entry : section.entries)
            {
                const auto found = pendingChanges.find({ section.name, entry.key });
                if (found != pendingChanges.end())
                    entry.value = found->second;
            }
        for (auto& entry : generalSection.entries)
        {
            const auto found = pendingChanges.find({ generalSection.name, entry.key });
            if (found != pendingChanges.end())
                entry.value = found->second;
        }
        for (auto& section : sections)
        {
            if (Same(section.name, L"Visual"))
            {
                std::stable_partition(section.entries.begin(), section.entries.end(), [&](const Entry& entry)
                {
                    const char* heading = SubcategoryName(section.name, entry.key);
                    return heading && std::strcmp(heading, "Graphics") == 0;
                });
            }
            if (Same(section.name, L"Engine"))
            {
                std::stable_partition(section.entries.begin(), section.entries.end(), [&](const Entry& entry)
                {
                    const char* heading = SubcategoryName(section.name, entry.key);
                    return !heading || std::strcmp(heading, "SHADER") != 0;
                });
            }
            section.menuRows.reserve(section.entries.size() + 5);
            section.entryRows.reserve(section.entries.size());
            const char* previousHeading = nullptr;
            for (size_t index = 0; index < section.entries.size(); ++index)
            {
                const char* heading = SubcategoryName(section.name, section.entries[index].key);
                if (heading && (!previousHeading || std::strcmp(previousHeading, heading) != 0))
                    section.menuRows.push_back({ -1, heading });
                if (heading)
                    previousHeading = heading;
                section.entryRows.push_back(static_cast<int>(section.menuRows.size()));
                section.menuRows.push_back({ static_cast<int>(index), nullptr });
            }
            section.menuRows.push_back({ -2, nullptr });
        }
    }

    Section* SelectedSection()
    {
        if (page == Page::GeneralSettings)
            return &generalSection;
        return page == Page::IniEntries && currentSection >= 0 && currentSection < static_cast<int>(sections.size()) ?
            &sections[currentSection] : nullptr;
    }

    bool EngineReady()
    {
        nativeInit(isPauseMenuActive);
        const auto pause = nativeCall();
        if (!pause || static_cast<std::uint32_t>(*pause) != 0)
            return false;
        nativeInit(playerId);
        const auto player = nativeCall();
        if (!player)
            return false;
        const auto playerHandle = static_cast<std::uint32_t>(*player);
        nativeInit(isPlayerPlaying);
        nativePush64(playerHandle);
        const auto playing = nativeCall();
        if (!playing || static_cast<std::uint32_t>(*playing) == 0)
            return false;
        nativeInit(isLoadingScreenActive);
        const auto loading = nativeCall();
        if (!loading)
            return false;
        if (static_cast<std::uint32_t>(*loading) == 0)
            return true;
        nativeInit(playerPedId);
        const auto pedResult = nativeCall();
        if (!pedResult)
            return false;
        const auto ped = static_cast<std::uint32_t>(*pedResult);
        if (ped == 0)
            return false;
        nativeInit(doesEntityExist);
        nativePush64(ped);
        const auto exists = nativeCall();
        if (!exists || static_cast<std::uint32_t>(*exists) == 0)
            return false;
        nativeInit(isScreenFadedIn);
        const auto visible = nativeCall();
        const bool ready = visible && static_cast<std::uint32_t>(*visible) != 0;
        if (ready)
        {
            static bool fallbackLogged = false;
            if (!fallbackLogged)
            {
                Logger::Debug("Settings menu: loading state remains active during visible gameplay; using validated player state.");
                fallbackLogged = true;
            }
        }
        return ready;
    }

    void PlayMenuSound(const char* name, bool navigation = false)
    {
        if (!menuAudioEnabled)
            return;
        if (navigation)
        {
            const ULONGLONG now = GetTickCount64();
            if (lastNavigationSoundAt && now - lastNavigationSoundAt < 65)
                return;
            lastNavigationSoundAt = now;
        }
        static constexpr const char* soundset = "HUD_PLAYER_MENU";
        nativeInit(playSoundFrontend);
        nativePush64(reinterpret_cast<std::uint64_t>(name));
        nativePush64(reinterpret_cast<std::uint64_t>(soundset));
        nativePush64(1);
        nativePush64(0);
        nativeCall();
    }

    void NativeRect(float x, float y, float width, float height, int red, int green, int blue, int alpha)
    {
        nativeInit(drawRect);
        nativePush64(FloatArgument(MenuX(x)));
        nativePush64(FloatArgument(MenuY(y)));
        nativePush64(FloatArgument(width * MenuScale()));
        nativePush64(FloatArgument(height * MenuScale()));
        nativePush64(red);
        nativePush64(green);
        nativePush64(blue);
        nativePush64(MenuAlpha(alpha));
        nativePush64(1);
        nativePush64(0);
        nativeCall();
    }

    bool HasTextureDictionary(const char* dictionary)
    {
        nativeInit(hasStreamedTextureDictLoaded);
        nativePush64(reinterpret_cast<std::uint64_t>(dictionary));
        const auto result = nativeCall();
        return result && static_cast<std::uint32_t>(*result) != 0;
    }

    void RequestTextureDictionary(const char* dictionary)
    {
        nativeInit(requestStreamedTextureDict);
        nativePush64(reinterpret_cast<std::uint64_t>(dictionary));
        nativePush64(0);
        nativeCall();
    }

    void NativeSprite(const char* dictionary, const char* texture, float x, float y, float width, float height, int red, int green, int blue, int alpha)
    {
        nativeInit(drawSprite);
        nativePush64(reinterpret_cast<std::uint64_t>(dictionary));
        nativePush64(reinterpret_cast<std::uint64_t>(texture));
        nativePush64(FloatArgument(MenuX(x)));
        nativePush64(FloatArgument(MenuY(y)));
        nativePush64(FloatArgument(width * MenuScale()));
        nativePush64(FloatArgument(height * MenuScale()));
        nativePush64(FloatArgument(0.0f));
        nativePush64(red);
        nativePush64(green);
        nativePush64(blue);
        nativePush64(MenuAlpha(alpha));
        nativePush64(1);
        nativeCall();
    }

    void DrawFormattedText(const std::string& text, float x, float y, bool titleFont)
    {
        const std::string formatted = std::string(titleFont ? "<FONT FACE='$title'>" : "<FONT FACE='$body'>") + text + "</FONT>";
        nativeInit(createVarString);
        nativePush64(10);
        nativePush64(reinterpret_cast<std::uint64_t>("LITERAL_STRING"));
        nativePush64(reinterpret_cast<std::uint64_t>(formatted.c_str()));
        const auto innerResult = nativeCall();
        std::uint64_t scriptText = 0;
        if (innerResult && *innerResult)
        {
            const std::uint64_t innerText = *innerResult;
            nativeInit(createVarString);
            nativePush64(42);
            nativePush64(reinterpret_cast<std::uint64_t>("COLOR_STRING"));
            nativePush64(0);
            nativePush64(innerText);
            const auto outerResult = nativeCall();
            if (outerResult)
                scriptText = *outerResult;
        }
        if (!scriptText)
        {
            nativeInit(createVarString);
            nativePush64(10);
            nativePush64(reinterpret_cast<std::uint64_t>("LITERAL_STRING"));
            nativePush64(reinterpret_cast<std::uint64_t>(text.c_str()));
            const auto fallbackResult = nativeCall();
            if (!fallbackResult || !*fallbackResult)
                return;
            scriptText = *fallbackResult;
        }
        nativeInit(bgDisplayText);
        nativePush64(scriptText);
        nativePush64(FloatArgument(x));
        nativePush64(FloatArgument(y));
        nativeCall();
    }

    void NativeText(const std::string& text, float x, float y, int size, int red, int green, int blue, bool titleFont = false)
    {
        const float scale = size >= 30 ? 0.44f : size >= 22 ? 0.32f : size >= 20 ? 0.30f : size >= 19 ? 0.28f : 0.26f;
        nativeInit(bgSetTextScale);
        nativePush64(FloatArgument(scale * MenuScale()));
        nativePush64(FloatArgument(scale * MenuScale()));
        nativeCall();
        nativeInit(bgSetTextColor);
        nativePush64(red);
        nativePush64(green);
        nativePush64(blue);
        nativePush64(MenuAlpha(255));
        nativeCall();
        DrawFormattedText(text, MenuX(x), MenuY(y), titleFont);
    }

    void ScreenRect(float x, float y, float width, float height, int red, int green, int blue, int alpha)
    {
        nativeInit(drawRect);
        nativePush64(FloatArgument(x));
        nativePush64(FloatArgument(y));
        nativePush64(FloatArgument(width));
        nativePush64(FloatArgument(height));
        nativePush64(red);
        nativePush64(green);
        nativePush64(blue);
        nativePush64(static_cast<std::uint64_t>(static_cast<float>(alpha) * menuReveal + 0.5f));
        nativePush64(1);
        nativePush64(0);
        nativeCall();
    }

    void ScreenText(const std::string& text, float x, float y, float scale, int red, int green, int blue, bool titleFont = false, bool fadeWithMenu = true)
    {
        nativeInit(bgSetTextScale);
        nativePush64(FloatArgument(scale));
        nativePush64(FloatArgument(scale));
        nativeCall();
        nativeInit(bgSetTextColor);
        nativePush64(red);
        nativePush64(green);
        nativePush64(blue);
        nativePush64(static_cast<std::uint64_t>(255.0f * (fadeWithMenu ? menuReveal : 1.0f) + 0.5f));
        nativeCall();
        DrawFormattedText(text, x, y, titleFont);
    }

    void DrawFpsCounter()
    {
        using Clock = std::chrono::steady_clock;
        static Clock::time_point sampleStart{};
        static std::uint32_t sampleFrame = 0;
        static std::string label;

        if (!fpsCounterEnabled)
        {
            sampleStart = {};
            return;
        }

        nativeInit(isLoadingScreenActive);
        const auto loading = nativeCall();
        if (!loading || static_cast<std::uint32_t>(*loading))
        {
            sampleStart = {};
            return;
        }

        nativeInit(getFrameCount);
        const auto frame = nativeCall();
        if (!frame)
            return;
        const auto currentFrame = static_cast<std::uint32_t>(*frame);
        const auto now = Clock::now();
        const auto elapsed = now - sampleStart;
        if (sampleStart == Clock::time_point{} || elapsed > std::chrono::seconds(3))
        {
            sampleStart = now;
            sampleFrame = currentFrame;
            label.clear();
        }
        else if (elapsed >= std::chrono::seconds(1))
        {
            const auto fps = (currentFrame - sampleFrame) / std::chrono::duration<double>(elapsed).count();
            label = std::to_string(static_cast<unsigned int>(fps + 0.5)) + " FPS";
            sampleStart = now;
            sampleFrame = currentFrame;
        }

        if (!label.empty())
        {
            ScreenText(label, 0.013f, 0.019f, 0.19f, 18, 18, 18, false, false);
            ScreenText(label, 0.012f, 0.018f, 0.19f, 245, 245, 245, false, false);
        }
    }

    std::string Abbreviate(const std::wstring& value, size_t maxLength)
    {
        std::string result = Narrow(value);
        if (result.size() > maxLength)
            result = result.substr(0, maxLength - 3) + "...";
        return result;
    }

    std::wstring SettingsLabel(const std::wstring& key)
    {
        std::wstring label;
        label.reserve(key.size() + 8);
        for (size_t index = 0; index < key.size(); ++index)
        {
            const wchar_t character = key[index];
            if (index > 0 && std::iswupper(character) &&
                (std::iswlower(key[index - 1]) || std::iswdigit(key[index - 1]) ||
                (std::iswupper(key[index - 1]) && index + 1 < key.size() && std::iswlower(key[index + 1]))))
                label += L' ';
            label += character;
        }
        return label;
    }

    std::wstring KeyName(DWORD key)
    {
        if (key >= VK_F1 && key <= VK_F24)
            return L"F" + std::to_wstring(key - VK_F1 + 1);
        if ((key >= 'A' && key <= 'Z') || (key >= '0' && key <= '9'))
            return std::wstring(1, static_cast<wchar_t>(key));
        switch (key)
        {
        case VK_CONTROL: case VK_LCONTROL: case VK_RCONTROL: return L"Ctrl";
        case VK_SHIFT: case VK_LSHIFT: case VK_RSHIFT: return L"Shift";
        case VK_MENU: case VK_LMENU: case VK_RMENU: return L"Alt";
        case VK_INSERT: return L"Insert";
        case VK_DELETE: return L"Delete";
        case VK_HOME: return L"Home";
        case VK_END: return L"End";
        case VK_PRIOR: return L"PageUp";
        case VK_NEXT: return L"PageDown";
        case VK_SPACE: return L"Space";
        case VK_TAB: return L"Tab";
        case VK_ESCAPE: return L"Escape";
        case VK_RETURN: return L"Enter";
        case VK_UP: return L"Up";
        case VK_DOWN: return L"Down";
        case VK_LEFT: return L"Left";
        case VK_RIGHT: return L"Right";
        default: return L"VK" + std::to_wstring(key);
        }
    }

    std::string DisplayValue(const Entry& entry)
    {
        if (entry.type == ValueType::Boolean)
            return Same(entry.value, L"true") ? MenuText("On") : MenuText("Off");
        return Abbreviate(entry.value, 17);
    }

    std::string SettingDescription(const Entry& setting);

    std::string HoverDescription()
    {
        if (page == Page::Root)
        {
            if (!actionStatus.empty() && selected >= 4)
                return actionStatus;
            switch (selected)
            {
            case 0: return MenuText("Adjust the menu position, size, and opacity.");
            case 1: return MenuText("Configure general options and menu hotkeys.");
            case 2: return MenuText("Browse the mod features and edit their INI settings.");
            case 3: return MenuText("Save your changes to the INI and menu cache.");
            case 4: return MenuText("Reload saved settings and supported fixes.");
            default: return {};
            }
        }
        if (page == Page::MenuSettings)
        {
            switch (selected)
            {
            case 0: return MenuText("Move the menu left or right.");
            case 1: return MenuText("Move the menu up or down.");
            case 2: return MenuText("Adjust the menu scale.");
            case 3: return MenuText("Adjust the menu transparency.");
            case fpsCounterRow: return MenuText("Show the FPS counter in the top-left corner.");
            case menuAudioRow: return MenuText("Enable or disable native menu sounds.");
            case menuDefaultsRow: return !actionStatus.empty() ? actionStatus :
                MenuText("Restore the menu defaults.");
            default: return {};
            }
        }
        if (page == Page::IniSections)
        {
            if (selected < 0 || selected >= static_cast<int>(sections.size()))
                return {};
            const auto& name = sections[selected].name;
            if (Same(name, L"General")) return MenuText("General preferences, logging, and menu hotkeys.");
            if (Same(name, L"Engine")) return MenuText("Engine limits, memory, streaming, and rendering fixes.");
            if (Same(name, L"Visual")) return MenuText("Camera, lighting, and screen-effect settings.");
            if (Same(name, L"Player")) return MenuText("Player movement and interaction settings.");
            if (Same(name, L"Horse")) return MenuText("Horse behavior and riding options.");
            if (Same(name, L"Gameplay")) return MenuText("Gameplay behavior, Honor, and bounty settings.");
            if (Same(name, L"Weapons")) return MenuText("Weapon behavior and reticle settings.");
            if (Same(name, L"Ambient") || Same(name, L"Ambience")) return MenuText("Ambient, combat, and wanted music options.");
            if (Same(name, L"Startup")) return Main::Language::Translate(
                "Menu.Startup.Description", "Startup and loading-screen options.");
            if (Same(name, L"Diagnostics")) return MenuText("Diagnostic options used to investigate problems.");
            if (Same(name, L"Debug")) return MenuText("Debugging and troubleshooting settings.");
            return MenuText("Open this category to configure its features.");
        }
        const Section* section = SelectedSection();
        if (!section)
            return {};
        const auto& options = section->entries;
        if (selected == static_cast<int>(options.size()))
            return !actionStatus.empty() ? actionStatus :
                MenuText("Restore this category's defaults. Save from the main menu to keep them.");
        if (selected < 0 || selected >= static_cast<int>(options.size()))
            return {};
        return SettingDescription(options[selected]);
    }

    std::string SettingDescription(const Entry& setting)
    {
        struct HelpText { const wchar_t* key; const char* description; };
        static constexpr HelpText help[] =
        {
            { L"ScriptHookV2CrashFix", "Disables ScriptHookRDR2 V2's broken INI features. This does nothing when AB's ScriptHook is installed." },
            { L"Logging", "Writes general mod activity to the log file." },
            { L"DebugLogging", "Adds detailed debug information to the log." },
            { L"FramerateCap", "Limit the gameplay frame rate using Framerate Limit. Changes take effect immediately." },
            { L"FramerateLimit", "Set the target frames per second when Framerate Cap is enabled." },
            { L"Notification", "Shows a native notification when Betterment Improvements initializes and warns about errors." },
            { L"SettingsMenu", "Enables the Betterment Improvements in-game configuration menu." },
            { L"MenuKey", "Choose the menu hotkey. Delete clears it; Backspace cancels." },
            { L"MenuModifier", "Choose a modifier key. Delete removes it; Backspace cancels." },
            { L"UpdateIntervalMs", "Sets the update interval for features that do not require per-frame work." },
            { L"Enabled", "Enables or disables the main mod features." },
            { L"TextureCrashFix", "Applies a fix for crashes involving streamed texture dictionaries." },
            { L"ExtendHeapLimits", "Raises engine heap limits to help prevent allocation failures." },
            { L"ExtendPackfileLimits", "Raises limits associated with loaded packfiles." },
            { L"ExtendPedMemoryLimits", "Expands memory limits used for pedestrian data." },
            { L"ExtendWeaponLimits", "Raises weapon, component, and weapon model archetype capacities." },
            { L"ExtendStreamingPools", "Expands streaming request pools to reduce limit exhaustion." },
            { L"OptimizeStreamingMemory", "Enables streaming-memory optimizations." },
            { L"ExtendAssetPools", "Raises asset pool limits to help avoid exhaustion." },
            { L"TextureStreamingStutterFix", "Applies a fix targeting texture-streaming stutter." },
            { L"ImproveTextureStreaming", "Improves how textures are requested and streamed." },
            { L"ScreenSpaceShadowFix", "Reduces shadow shimmering and popping near the edges of the screen." },
            { L"ImproveShaderCaching", "Prefetches the active graphics API pipeline cache at startup." },
            { L"ImprovePopulationStreaming", "Gives Story Mode population streaming a small budget increase." },
            { L"SkipIntroSplashes", "Skips the introductory splash screens at startup." },
            { L"SkipLegal", "Skips the legal splash screen at startup." },
            { L"SkipIntroSplashesAndLegal", "Skips introductory splash and legal screens." },
            { L"StraightToStoryMode", "Attempts to continue directly into Story Mode on launch." },
            { L"FastStoryModeLoading", "Enables changes intended to shorten Story Mode loading." },
            { L"RemoveOnlineTab", "Hides the Online tab from the front end." },
            { L"RemoveBlackBars", "Removes cinematic black bars where supported." },
            { L"DisableVignette", "Disables vignette from weather and timecycle modifiers." },
            { L"DisableBloom", "Disables bloom from visual settings, weather, and timecycle modifiers." },
            { L"DisableChromaticAberration", "Disables color fringing from weather and timecycle modifiers." },
            { L"ReduceColorCorrection", "Reduces weather and timecycle color correction. 0 keeps the original strength, 100 disables all color correction. Default is 60 for better visuals." },
            { L"DisableFilmGrain", "Disables film grain from weather and timecycle modifiers. Visual difference is minimal due to visual preservation." },
            { L"DisableScreenSpaceShadows", "Turns off directional screen-space shadow opacity live. Turn this off to restore the game values." },
            { L"DisableScreenSpaceReflections", "Turns off screen-space reflections on water live. Turn this off to restore the game setting." },
            { L"IncreaseWaterReflectionResolution", "Doubles the width and height of the water reflection buffer on Vulkan. At High Water Reflection Quality, the buffer is 2048 x 1024." },
            { L"ImproveWaterReflectionDetail", "Preserves finer detail by reducing water reflection blur and history blending on Vulkan. Requires a game restart." },
            { L"UseDetailedCubemapTrees", "Draws detailed tree meshes in the Vulkan reflection cubemap. Requires a game restart." },
            { L"ExtendWaterCubemapFallback", "Extends the reach of the Vulkan water cubemap when screen-space reflections lose coverage. Requires a game restart." },
            { L"EnableVulkanWaterRayTracing", "Requests hardware ray tracing during Vulkan startup and logs the result. Diagnostic only. Requires a game restart." },
            { L"DisableWaterReflectionHeightField", "Bypasses the simplified terrain and scenery reflection trace on Vulkan. Requires a game restart." },
            { L"DisableCompositeDithering", "Disables blue-noise dithering in the final composite. This may make color banding visible." },
            { L"CameraFOVOffset", "Adjusts the camera field-of-view offset." },
            { L"EnableDLSSAutoExposure", "Enables automatic exposure handling for DLSS." },
            { L"DisableInteriorLighting", "Disables interior lighting effects." },
            { L"DisableDistantLights", "Disables distant light rendering. This causes bloom artifacts." },
            { L"DisableDrunkFilter", "Removes the screen filter used while the player is drunk." },
            { L"DisablePauseMenuFilter", "Removes the screen filter used by the pause menu." },
            { L"DisableEagleEyeFilter", "Removes the Eagle Eye screen color filter." },
            { L"DisableDeadEyeFilter", "Removes the Dead Eye screen color filter." },
            { L"DisableWeaponWheelFilter", "Removes the filter shown when opening the weapon wheel." },
            { L"DisableLowHealthFilter", "Removes the low-health screen filter." },
            { L"DisableIdleCamera", "Prevents the automatic idle camera from activating." },
            { L"FixFullscreenTabOut", "Fixes fullscreen behavior when switching out of the game." },
            { L"MinimizeOnTabOut", "Minimizes the game when tabbing out." },
            { L"DisableCameraSmoothing", "Disables movement-based camera smoothing when looking around in third person." },
            { L"DisableHeadBob", "Suppresses camera bob from first-person locomotion and third-person running." },
            { L"ReduceCameraShake", "Reduces gameplay camera shake, including visual recoil and explosions." },
            { L"ReduceCameraSway", "Reduces first-person idle and aiming sway and third-person sway under fire." },
            { L"DisableFirstPersonAutoRun", "Disables automatic running in first-person view." },
            { L"QuickLootBodies", "Shortens looting interactions with bodies." },
            { L"QuickLootAnimals", "Shortens looting interactions with animals." },
            { L"DisableAutoHorseEquip", "Prevents the game from automatically equipping horse weapons." },
            { L"DisableAutoHorseHolster", "Prevents automatic weapon holstering while riding." },
            { L"DisableAutoAmmoPickup", "Prevents automatically picking up nearby ammunition." },
            { L"DisableHorseAutoJump", "Disables automatic jumps when riding a horse." },
            { L"DisableHorseWhistleDistance", "Removes the usual distance restriction on horse whistles." },
            { L"FixHorseFollowBehavior", "Improves horse follow behavior." },
            { L"DisableHonorLossWhenMasked", "Prevents masked actions from lowering Honor." },
            { L"DisableBountyWhenMasked", "Prevents certain bounty penalties when masked." },
            { L"DisableBounties", "Disables the bounty system." },
            { L"FixSelfDefenseHonorLoss", "Prevents unfair Honor penalties for self-defense." },
            { L"FixSelfDefenseBounties", "Prevents unfair bounty penalties for self-defense." },
            { L"DisableHonorSystem", "Disables the Honor system." },
            { L"DisableBodySearchHonorLoss", "Prevents Honor loss when searching bodies." },
            { L"DisableAntagonizeHonorLoss", "Prevents Honor loss from antagonizing characters." },
            { L"DisableOutOfBoundSnipers", "Disables snipers used to enforce restricted map areas." },
            { L"DisableSpecialEditionContent", "Disables Special Edition content and bonuses in Story Mode. Previously claimed items stay in your save." },
            { L"DisableAutoReload", "Stops weapons from automatically reloading." },
            { L"DisableDeadEyeAutoReload", "Stops Dead Eye from automatically reloading weapons." },
            { L"DisableEmptyAutoReload", "Stops automatic reloads when ammunition runs out." },
            { L"DisableEmptyClipAutoReload", "Stops automatic reloads when a weapon is empty." },
            { L"DisableArrowTrails", "Removes visible projectile trails from arrows." },
            { L"DisableReticleSpread", "Removes reticle expansion from weapon handling." },
            { L"DisableReticleSway", "Disables reticle sway." },
            { L"DisableForcedScope", "Prevents forced scope view for supported weapons." },
            { L"DisableWeaponDegradation", "Prevents weapons from degrading through use." },
            { L"DisableHitmarkers", "Hides the hitmarker feedback when shots connect." },
            { L"DisableReticleHighlighting", "Stops the reticle from highlighting targets." },
            { L"ProbeWeaponSignatures", "Enables diagnostic probing of weapon-related signatures." },
            { L"DisableAmbientMusic", "Turns off ambient background music." },
            { L"DisableCombatMusic", "Turns off music that plays during combat." },
            { L"DisableWantedMusic", "Turns off music played during wanted situations." },
            { L"CrashDiagnostics", "Records startup, exceptions, and possible hangs. Requires a restart." },
            { L"CrashDiagnosticsGraphicsHooks", "Adds graphics hooks to crash diagnostics. Enable for graphics tracing only. Requires a restart." },
            { L"DumpNativeHashes", "Outputs native-hash data for debugging." }
        };
        for (const auto& item : help)
            if (Same(setting.key, item.key))
                return Main::Language::Translate(
                    ("Menu." + Narrow(setting.key) + ".Description").c_str(), item.description);
        return setting.type == ValueType::Text ?
            MenuText("This option is displayed as text and cannot be edited here.") :
            MenuText("Changes apply immediately when supported. Save from the main menu to keep them.");
    }

    bool RequiresGameRestart(const Entry& entry)
    {
        const Section* section = SelectedSection();
        return Main::ModReload::RequiresGameRestart(section ? section->name.c_str() : L"", entry.key.c_str());
    }

    const std::vector<std::string>& DescriptionLines(const std::string& description)
    {
        constexpr size_t maxLine = 43;
        static std::string cachedDescription;
        static std::vector<std::string> lines;
        if (cachedDescription == description && !lines.empty())
            return lines;
        cachedDescription = description;
        lines.clear();
        size_t start = 0;
        while (start < description.size())
        {
            size_t end = (std::min)(start + maxLine, description.size());
            if (end < description.size())
            {
                const size_t split = description.rfind(' ', end);
                if (split != std::string::npos && split > start)
                    end = split;
                while ((static_cast<unsigned char>(description[end]) & 0xC0) == 0x80)
                    --end;
            }
            lines.emplace_back(description.substr(start, end - start));
            start = end;
            while (start < description.size() && description[start] == ' ')
                ++start;
        }
        if (lines.empty())
            lines.emplace_back();
        return lines;
    }

    void DrawMenu()
    {
        nativeInit(setScriptGfxDrawOrder);
        nativePush64(3);
        nativeCall();

        constexpr float centreX = 0.182f;
        constexpr float leftX = 0.044f;
        constexpr float rightX = 0.320f;
        constexpr float labelX = leftX + 0.002f;
        constexpr float contentRightX = rightX - 0.008f;
        constexpr float innerWidth = 0.276f;
        constexpr float firstY = 0.231f;
        constexpr float rowStep = 0.040f;
        constexpr float rowHeight = 0.035f;
        constexpr float actionGap = 0.013f;
        constexpr float resetGap = 0.010f;
        constexpr int visibleRows = 7;

        const bool genericLoaded = HasTextureDictionary("generic_textures");
        if (!genericLoaded)
            RequestTextureDictionary("generic_textures");
        const bool menuLoaded = HasTextureDictionary("menu_textures");
        if (!menuLoaded)
            RequestTextureDictionary("menu_textures");

        const Section* section = SelectedSection();
        const bool folders = page == Page::IniSections;
        const bool grouped = page == Page::IniEntries && section && !section->menuRows.empty();
        const int count = page == Page::Root ? 5 : page == Page::MenuSettings ? menuDefaultsRow + 1 :
            page == Page::IniSections ? static_cast<int>(sections.size()) :
            section ? static_cast<int>(grouped ? section->menuRows.size() : section->entries.size() + 1) : 0;
        const int selectedRow = grouped && selected >= 0 ?
            (selected < static_cast<int>(section->entryRows.size()) ? section->entryRows[selected] :
                static_cast<int>(section->menuRows.size()) - 1) : selected;
        const int shownRows = (std::max)(2, (std::min)(visibleRows, count));
        const float listBottomY = firstY + static_cast<float>(shownRows) * rowStep +
            (page == Page::Root ? actionGap : 0.0f) + 0.018f;
        const auto& description = DescriptionLines(HoverDescription());
        const bool saved = page == Page::Root && selected == 3 && actionStatus == MenuText("Settings saved.");
        const bool reloadSelected = page == Page::Root && selected == 4;
        const bool reloadSuccess = reloadSelected && actionStatus == Main::Language::Translate(
            "Menu.ReloadSettings.Success", "Runtime settings reloaded from INI.");
        const bool restart = section && page != Page::IniSections &&
            selected >= 0 && selected < static_cast<int>(section->entries.size()) &&
            RequiresGameRestart(section->entries[selected]);
        const bool restartPending = restartPendingFromDisk || !originalRestartValues.empty();
        const bool restartWarning = restartPending || restart;
        const int footerLines = static_cast<int>(description.size()) + (restartWarning ? 1 : 0);
        const bool unsaved = !pendingChanges.empty() || menuPreferencesDirty;
        const float unsavedY = 0.058f + static_cast<float>((std::max)(0, footerLines - 2)) * 0.023f;
        const float footerEndY = 0.014f + static_cast<float>(footerLines - 1) * 0.023f;
        const float bottomY = listBottomY + (std::max)(0.077f, unsaved ? unsavedY + 0.019f : footerEndY + 0.040f);
        constexpr float topY = 0.100f;

        if (genericLoaded)
        {
            NativeSprite("generic_textures", "inkroller_1a", centreX, (topY + bottomY) * 0.5f,
                0.344f, bottomY - topY + 0.026f, 0, 0, 0, 245);
        }
        else
            NativeRect(centreX, (topY + bottomY) * 0.5f, 0.304f, bottomY - topY - 0.018f, 0, 0, 0, 240);

        NativeText("BETTERMENT IMPROVEMENTS", 0.084f, 0.119f, 30, 250, 241, 221, true);
        NativeText(Main::NotifStats::Version, 0.167f, 0.151f, 18, 223, 211, 192);

        const std::string subtitle = page == Page::Root ? MenuText("MAIN MENU") :
            page == Page::MenuSettings ? MenuText("MENU SETTINGS") :
            page == Page::GeneralSettings ? MenuText("GENERAL SETTINGS") :
            page == Page::IniSections ? MenuText("FEATURE SETTINGS") :
            section ? Main::Language::Translate(("Menu." + Narrow(section->name)).c_str(),
                Abbreviate(section->name, 26).c_str()) : MenuText("FEATURE SETTINGS");
        constexpr float categoryHeadingY = 0.1934f;
        NativeText(subtitle, labelX, categoryHeadingY, 19, 238, 226, 205, true);
        if (count > 0)
        {
            const bool restoring = (page == Page::MenuSettings && selected == menuDefaultsRow) ||
                ((page == Page::GeneralSettings || page == Page::IniEntries) && section &&
                    selected == static_cast<int>(section->entries.size()));
            const std::string counter = restoring ? MenuText("DEFAULTS") : std::to_string(selected + 1) + " / " +
                std::to_string(grouped ? section->entries.size() :
                    page == Page::GeneralSettings || page == Page::MenuSettings ? count - 1 : count);
            const float counterWidth = static_cast<float>(counter.size()) * 0.0036f;
            NativeText(counter, contentRightX - counterWidth, categoryHeadingY,
                17, 206, 187, 158);
        }

        static int firstVisibleRow = 0;
        static Page previousPage = Page::Root;
        static int previousSection = -1;
        if (page != previousPage || currentSection != previousSection)
            firstVisibleRow = 0;
        previousPage = page;
        previousSection = currentSection;
        const int maxFirstRow = (std::max)(0, count - visibleRows);
        firstVisibleRow = (std::max)(0, (std::min)(firstVisibleRow, maxFirstRow));
        if (selectedRow < firstVisibleRow)
            firstVisibleRow = selectedRow;
        else if (selectedRow >= firstVisibleRow + visibleRows)
            firstVisibleRow = (std::min)(maxFirstRow, selectedRow - visibleRows + 1);
        if (grouped && selected == 0)
            firstVisibleRow = 0;
        if (grouped && Same(section->name, L"Engine") && selected >= 0 &&
            selected < static_cast<int>(section->entries.size()))
        {
            const char* heading = SubcategoryName(section->name, section->entries[selected].key);
            if (heading && std::strcmp(heading, "SHADER") == 0)
                firstVisibleRow = maxFirstRow;
        }
        const int first = firstVisibleRow;
        const int last = (std::min)(count, first + visibleRows);
        if (!count)
            NativeText(MenuText("No configuration entries found"), labelX, 0.254f, 18, 219, 208, 194);

        for (int index = first; index < last; ++index)
        {
            const bool saveAction = page == Page::Root && index == 3;
            const bool reloadAction = page == Page::Root && index == 4;
            const int entryIndex = grouped ? section->menuRows[index].entryIndex : index;
            const bool headingRow = grouped && entryIndex == -1;
            const bool resetRow = (page == Page::MenuSettings && index == menuDefaultsRow) ||
                ((page == Page::GeneralSettings || page == Page::IniEntries) && section &&
                    (grouped ? entryIndex == -2 : index == static_cast<int>(section->entries.size())));
            const float y = firstY + static_cast<float>(index - first) * rowStep +
                (page == Page::Root && index >= 3 ? actionGap : resetRow ? resetGap : 0.0f);
            const float rowCentre = y + rowHeight * 0.5f;
            const float rowTextY = rowCentre - 0.013f;
            const bool active = !headingRow && (resetRow ?
                (page == Page::MenuSettings ? selected == menuDefaultsRow : selected == static_cast<int>(section->entries.size())) :
                selected == entryIndex);

            if (headingRow)
            {
                NativeText(MenuText(section->menuRows[index].heading), labelX + 0.005f, rowTextY, 19, 238, 226, 205);
                NativeRect(centreX, y + rowHeight - 0.001f, innerWidth - 0.012f, 0.001f, 206, 187, 158, 175);
                continue;
            }

            if (reloadAction || resetRow)
                NativeRect(centreX, rowCentre, innerWidth, rowHeight,
                    active ? 107 : 69, active ? 35 : 28, active ? 32 : 27, active ? 244 : 215);
            else
                NativeRect(centreX, rowCentre, innerWidth, rowHeight,
                    active ? 38 : 17, active ? 35 : 17, active ? 32 : 16, active ? 250 : 235);

            if (genericLoaded)
            {
                if (reloadAction || resetRow)
                    NativeSprite("generic_textures", "selection_box_bg_1c", centreX, rowCentre,
                        innerWidth, rowHeight, 140, 140, 140, active ? 96 : 54);
                else
                    NativeSprite("generic_textures", "selection_box_bg_1c", centreX, rowCentre,
                        innerWidth, rowHeight, active ? 155 : 137, active ? 142 : 124,
                        active ? 129 : 113, active ? 62 : 30);
            }

            if (saveAction || resetRow)
                NativeRect(centreX, y - (resetRow ? 0.005f : 0.007f), innerWidth, 0.0013f, 116, 116, 116, 155);
            if (active)
            {
                NativeRect(centreX, y - 0.0003f, innerWidth + 0.004f, 0.0038f, 48, 15, 13, 215);
                NativeRect(centreX, y + rowHeight + 0.0003f, innerWidth + 0.004f, 0.0038f, 48, 15, 13, 215);
                NativeRect(leftX - 0.0003f, rowCentre, 0.0038f, rowHeight + 0.005f, 48, 15, 13, 215);
                NativeRect(rightX + 0.0003f, rowCentre, 0.0038f, rowHeight + 0.005f, 48, 15, 13, 215);

                NativeRect(centreX, y, innerWidth + 0.001f, 0.0022f, 211, 42, 34, 255);
                NativeRect(centreX, y + rowHeight, innerWidth + 0.001f, 0.0022f, 211, 42, 34, 255);
                NativeRect(leftX, rowCentre, 0.0022f, rowHeight + 0.001f, 211, 42, 34, 255);
                NativeRect(rightX, rowCentre, 0.0022f, rowHeight + 0.001f, 211, 42, 34, 255);
            }

            std::wstring label;
            if (page == Page::Root)
                label = index == 0 ? L"Menu Settings" : index == 1 ? L"General Settings" :
                    index == 2 ? L"Feature Settings" : index == 3 ? L"Save Settings to .ini" : L"Reload Mod";
            else if (resetRow)
                label = L"Restore Defaults";
            else if (page == Page::MenuSettings)
                label = index == 0 ? L"Position X" : index == 1 ? L"Position Y" :
                    index == 2 ? L"Size" : index == 3 ? L"Opacity" :
                    index == fpsCounterRow ? L"FPS Counter" : L"Menu Audio";
            else if (page == Page::IniSections)
                label = sections[index].name;
            else if (section)
                label = SettingsLabel(section->entries[entryIndex].key);

            const std::string englishLabel = Narrow(label);
            std::string rowLabel = MenuText(englishLabel.c_str());
            if (page == Page::IniSections)
                rowLabel = Main::Language::Translate(("Menu." + englishLabel).c_str(), englishLabel.c_str());
            else if (section && !resetRow && (page == Page::IniEntries || page == Page::GeneralSettings))
                rowLabel = Main::Language::Translate(
                    ("Menu." + Narrow(section->entries[entryIndex].key)).c_str(), englishLabel.c_str());
            const int labelSize = rowLabel.size() > 34 ? 18 : 20;
            NativeText(rowLabel, labelX, rowTextY, labelSize,
                active ? 250 : reloadAction || resetRow ? 249 : 229,
                active ? 243 : reloadAction || resetRow ? 208 : 217,
                active ? 226 : reloadAction || resetRow ? 197 : 199);

            if (folders || (page == Page::Root && index < 3))
            {
                if (menuLoaded)
                    NativeSprite("menu_textures", "selection_arrow_right", contentRightX - 0.005f, rowCentre,
                        0.010f, 0.016f, active ? 248 : 230, active ? 233 : 220, active ? 204 : 201, 245);
                else
                    NativeText(">", contentRightX - 0.007f, rowTextY + 0.001f, 18, active ? 248 : 237,
                        active ? 233 : 220, active ? 204 : 196);
            }
            else if (page != Page::Root && !resetRow)
            {
                if ((page == Page::MenuSettings && (index == fpsCounterRow || index == menuAudioRow)) ||
                    (section && section->entries[entryIndex].type == ValueType::Boolean))
                {
                    if (genericLoaded)
                    {
                        NativeSprite("generic_textures", "tick_box", contentRightX - 0.0085f, rowCentre,
                            0.017f, 0.030f, active ? 238 : 218, active ? 223 : 205,
                            active ? 196 : 184, 245);
                        if (page == Page::MenuSettings ? (index == fpsCounterRow ? fpsCounterEnabled : menuAudioEnabled) :
                            Same(section->entries[entryIndex].value, L"true"))
                            NativeSprite("generic_textures", "tick", contentRightX - 0.0085f, rowCentre,
                                0.017f, 0.030f, 235, 36, 31, 255);
                    }
                    else
                        NativeRect(contentRightX - 0.0075f, rowCentre, 0.015f, 0.027f, 62, 56, 50, 235);
                }
                else
                {
                    std::string value;
                    if (page == Page::MenuSettings)
                        value = std::to_string(index == 0 ? menuPositionX : index == 1 ? menuPositionY :
                            index == 2 ? menuSize : menuOpacity) + "%";
                    else if (section)
                        value = DisplayValue(section->entries[entryIndex]);
                    const float valueWidth = (std::min)(0.088f, static_cast<float>(value.size()) * 0.0046f);
                    const float valueX = contentRightX - 0.002f - valueWidth;
                    NativeText(value, valueX, rowTextY, 20,
                        active ? 250 : 233, active ? 228 : 216, active ? 198 : 184);
                }
            }
        }

        NativeRect(centreX, listBottomY + 0.001f, innerWidth, 0.0018f, 184, 156, 117, 205);
        if (genericLoaded)
            NativeSprite("generic_textures", "menu_bar", centreX, listBottomY + 0.001f,
                innerWidth, 0.004f, 211, 193, 163, 185);
        for (size_t index = 0; index < description.size(); ++index)
            NativeText(description[index], labelX, listBottomY + 0.014f + static_cast<float>(index) * 0.023f, 19,
                saved || reloadSuccess ? 133 : 243, saved || reloadSuccess ? 207 : 232, saved || reloadSuccess ? 139 : 215);
        const float nextLineY = listBottomY + 0.014f + static_cast<float>(description.size()) * 0.023f;
        if (restartWarning)
            NativeText(restartPending ? MenuText("Some Changes Require Restart") : MenuText("Requires Game Restart"),
                labelX, nextLineY, 19, 226, 64, 58);
        if (unsaved)
            NativeText(MenuText("UNSAVED CHANGES"), labelX, listBottomY + unsavedY, 17, 226, 64, 58);

        if (count > visibleRows)
        {
            const float trackHeight = rowStep * visibleRows - 0.007f;
            const float thumbHeight = trackHeight * static_cast<float>(visibleRows) / static_cast<float>(count);
            const float position = static_cast<float>(first) / static_cast<float>(count - visibleRows);
            NativeRect(0.328f, firstY + trackHeight * 0.5f, 0.002f, trackHeight, 85, 85, 85, 215);
            NativeRect(0.328f, firstY + thumbHeight * 0.5f + position * (trackHeight - thumbHeight),
                0.003f, thumbHeight, 250, 241, 221, 207);
        }
    }

    void DrawKeySelector()
    {
        nativeInit(setScriptGfxDrawOrder);
        nativePush64(3);
        nativeCall();

        ScreenRect(0.158f, 0.103f, 0.280f, 0.116f, 0, 0, 0, 179);
        ScreenRect(0.019f, 0.103f, 0.001f, 0.116f, 66, 62, 56, 179);
        ScreenRect(0.297f, 0.103f, 0.001f, 0.116f, 66, 62, 56, 179);
        ScreenText(MenuText("SELECT ANY KEY"), 0.033f, 0.061f, 0.27f, 239, 236, 226, true);
        ScreenText(captureMode.load(std::memory_order_acquire) == 1 ? MenuText("Menu Key") : MenuText("Menu Modifier"), 0.033f, 0.096f, 0.22f, 226, 220, 211);
        ScreenText(MenuText("Delete: None   Backspace: Cancel"), 0.033f, 0.132f, 0.19f, 213, 207, 198);
    }

    decltype(pendingChanges) nativeRuntimeChanges;
    bool nativeReloadRequested = false;
    std::atomic<bool> nativeBindingCapture{ false };
    std::atomic<int> nativeCapturedKey{ 0 };

    void StageEntryValue(Section& section, Entry& entry, const std::wstring& next, bool deferRuntime = false);

    bool SaveCapturedBinding(int mode, int key)
    {
        if (page != Page::GeneralSettings || selected < 0 || selected >= static_cast<int>(generalSection.entries.size()))
            return false;
        Entry& entry = generalSection.entries[selected];
        if ((mode == 1 && entry.type != ValueType::MenuKey) ||
            (mode == 2 && entry.type != ValueType::Modifier))
            return false;
        const std::wstring value = key == -2 ? L"none" : KeyName(static_cast<DWORD>(key));
        StageEntryValue(generalSection, entry, value);
        Logger::Log("[INFO] Settings menu: hotkey updated.");
        return true;
    }

    bool ChangeMenuPreference(int direction)
    {
        int* value = selected == 0 ? &menuPositionX : selected == 1 ? &menuPositionY :
            selected == 2 ? &menuSize : selected == 3 ? &menuOpacity : nullptr;
        if (!value)
            return false;
        const int minimum = selected <= 1 ? 0 : selected == 2 ? 70 : 30;
        const int maximum = selected <= 1 ? 100 : selected == 2 ? 130 : 100;
        const int increment = selected <= 1 ? 1 : 10;
        const int next = (std::max)(minimum, (std::min)(maximum, *value + direction * increment));
        if (next == *value)
            return false;
        *value = next;
        RefreshMenuPreferencesDirty();
        actionStatus.clear();
        return true;
    }

    bool MatchesEntryValue(const Entry& entry, const std::wstring& left, const std::wstring& right)
    {
        if (entry.type == ValueType::Number)
        {
            float leftNumber = 0.0f;
            float rightNumber = 0.0f;
            return ParseNumber(left, leftNumber) && ParseNumber(right, rightNumber) &&
                std::fabs(leftNumber - rightNumber) < 0.0001f;
        }
        if (entry.type == ValueType::Boolean || entry.type == ValueType::MenuKey || entry.type == ValueType::Modifier)
            return Same(left, right.c_str());
        return left == right;
    }

    void StageEntryValue(Section& section, Entry& entry, const std::wstring& next, bool deferRuntime)
    {
        if (MatchesEntryValue(entry, next, entry.value))
            return;
        const auto key = std::make_pair(section.name, entry.key);
        if (Main::ModReload::RequiresGameRestart(section.name.c_str(), entry.key.c_str()))
        {
            const auto original = originalRestartValues.find(key);
            if (original == originalRestartValues.end())
                originalRestartValues.emplace(key, entry.value);
            else if (MatchesEntryValue(entry, next, original->second) &&
                MatchesEntryValue(entry, entry.savedValue, original->second))
                originalRestartValues.erase(original);
        }
        const bool matchesSaved = MatchesEntryValue(entry, next, entry.savedValue);
        entry.value = matchesSaved ? entry.savedValue : next;
        if (matchesSaved)
            pendingChanges.erase(key);
        else
            pendingChanges[key] = next;
        if (deferRuntime)
            nativeRuntimeChanges[key] = next;
        else
        {
            nativeRuntimeChanges.erase(key);
            GameplayFixes::ApplyMenuSetting(section.name.c_str(), entry.key.c_str(), next);
        }
        actionStatus.clear();
    }

    void RestoreSectionDefaults(Section& section, bool deferRuntime = false)
    {
        for (auto& entry : section.entries)
        {
            const wchar_t* defaultValue = DefaultSettingValue(section.name, entry.key);
            if (defaultValue)
                StageEntryValue(section, entry, defaultValue, deferRuntime);
        }
        actionStatus = MenuText("Category defaults selected. Save settings to keep them.");
    }

    void RestoreMenuDefaults()
    {
        menuPositionX = 3;
        menuPositionY = 5;
        menuSize = 100;
        menuOpacity = 100;
        fpsCounterEnabled = false;
        menuAudioEnabled = true;
        RefreshMenuPreferencesDirty();
        actionStatus = MenuText("Menu defaults selected. Save settings to keep them.");
    }

    bool ChangeEntry(int direction)
    {
        Section* section = SelectedSection();
        if (!section)
            return false;
        auto& entries = section->entries;
        if (selected < 0 || selected >= static_cast<int>(entries.size()))
            return false;
        Entry& entry = entries[selected];
        std::wstring next = entry.value;
        switch (entry.type)
        {
        case ValueType::Boolean:
            next = Same(entry.value, L"true") ? L"false" : L"true";
            break;
        case ValueType::Number:
        {
            float value = 0.0f;
            if (!ParseNumber(entry.value, value))
            {
                if (!Same(entry.key, L"FramerateLimit"))
                    return false;
                value = GameplayFixes::defaultFramerateLimit;
            }
            if (Same(entry.key, L"ReduceColorCorrection"))
            {
                const float steps = value / entry.increment;
                value = (direction > 0 ? std::floor(steps) : std::ceil(steps)) * entry.increment;
            }
            value = (std::max)(entry.minValue, (std::min)(entry.maxValue, value + direction * entry.increment));
            if (entry.increment >= 1.0f)
                next = std::to_wstring(static_cast<int>(std::round(value)));
            else
            {
                wchar_t number[32] = {};
                swprintf_s(number, L"%.2f", static_cast<double>(value));
                next = number;
            }
            break;
        }
        default:
            return false;
        }
        if (MatchesEntryValue(entry, next, entry.value))
            return false;
        StageEntryValue(*section, entry, next);
        return true;
    }

    bool ReloadMenuSettings(bool& restartNeeded)
    {
        const bool reloaded = GameplayFixes::Reload(&restartNeeded, &pendingChanges);
        if (reloaded)
        {
            restartPendingFromDisk = restartNeeded;
            ReloadSections();
        }
        return reloaded;
    }

    bool SaveAllSettings()
    {
        if (configPath.empty())
            return false;
        bool success = true;
        for (auto it = pendingChanges.begin(); it != pendingChanges.end();)
        {
            if (Logger::WriteProfileValue(it->first.first.c_str(), it->first.second.c_str(),
                it->second.c_str(), configPath.c_str()))
            {
                Section* target = Same(it->first.first, L"General") ? &generalSection : nullptr;
                if (!target)
                    for (auto& section : sections)
                        if (Same(section.name, it->first.first.c_str()))
                        {
                            target = &section;
                            break;
                        }
                if (target)
                    for (auto& entry : target->entries)
                        if (Same(entry.key, it->first.second.c_str()))
                        {
                            entry.savedValue = it->second;
                            const auto original = originalRestartValues.find(it->first);
                            if (original != originalRestartValues.end() &&
                                MatchesEntryValue(entry, entry.savedValue, original->second))
                                originalRestartValues.erase(original);
                            break;
                        }
                it = pendingChanges.erase(it);
            }
            else
                success = false, ++it;
        }
        if (menuPreferencesDirty)
        {
            if (SaveMenuPreferences())
                RecordSavedMenuPreferences();
            else
                success = false;
        }
        Logger::Log(success ? "[SUCCESS] Settings menu: saved." :
            "[WARNING] Settings menu: some options could not be saved.");
        return success;
    }
}

namespace Main::ConfigMenu
{
    namespace
    {
        struct MenuPreference
        {
            const wchar_t* key;
            const char* label;
            int* number;
            bool* toggle;
            int minimum;
            int maximum;
            int step;
        };

        const MenuPreference preferences[] = {
            { L"PositionX", "Position X", &menuPositionX, nullptr, 0, 100, 1 },
            { L"PositionY", "Position Y", &menuPositionY, nullptr, 0, 100, 1 },
            { L"Size", "Size", &menuSize, nullptr, 70, 130, 10 },
            { L"Opacity", "Opacity", &menuOpacity, nullptr, 30, 100, 10 },
            { L"FPSCounter", "FPS Counter", nullptr, &fpsCounterEnabled, 0, 1, 1 },
            { L"MenuAudio", "Menu Audio", nullptr, &menuAudioEnabled, 0, 1, 1 },
        };

        Section* FindNativeSection(const std::wstring& name)
        {
            if (Same(name, L"General"))
                return &generalSection;
            const auto found = std::find_if(sections.begin(), sections.end(), [&](const Section& section)
            {
                return Same(section.name, name.c_str());
            });
            return found == sections.end() ? nullptr : &*found;
        }

        Entry* FindNativeEntry(Section* section, const std::wstring& key)
        {
            if (!section)
                return nullptr;
            const auto found = std::find_if(section->entries.begin(), section->entries.end(), [&](const Entry& entry)
            {
                return Same(entry.key, key.c_str());
            });
            return found == section->entries.end() ? nullptr : &*found;
        }
    }

    std::vector<NativeOption> ReadNativeOptions(const std::wstring& iniPath)
    {
        using Type = NativeOption::Type;
        Section general;
        std::vector<Section> categories;
        ReadSections(iniPath, general, categories);

        std::vector<NativeOption> options;
        const auto addAction = [&](const std::wstring& section, const wchar_t* key, const char* label,
            const std::string& group, const std::string& subgroup, Type type)
        {
            options.push_back({ section, key, MenuText(label), group, subgroup, type, 0, 0, 0, 0, false, {} });
        };
        const auto menu = MenuText("Menu Settings");
        for (const auto& pref : preferences)
        {
            options.push_back({ L"", pref.key, MenuText(pref.label), menu, "",
                pref.toggle ? Type::Toggle : Type::Slider,
                static_cast<float>(pref.toggle ? *pref.toggle : *pref.number),
                static_cast<float>(pref.minimum), static_cast<float>(pref.maximum),
                static_cast<float>(pref.step), false, {} });
        }
        addAction(L"", L"RestoreDefaults", "Restore Defaults", menu, "", Type::RestoreDefaults);

        const auto append = [&](const Section& section, const std::string& group, const std::string& category)
        {
            for (const auto& entry : section.entries)
            {
                const auto change = pendingChanges.find({ section.name, entry.key });
                const auto& current = change == pendingChanges.end() ? entry.value : change->second;
                Type type;
                float value = 0.0f;
                switch (entry.type)
                {
                case ValueType::Boolean:
                    type = Type::Toggle;
                    value = Same(current, L"true") ? 1.0f : 0.0f;
                    break;
                case ValueType::Number:
                    type = Type::Slider;
                    if (!ParseNumber(current, value))
                        value = GameplayFixes::defaultFramerateLimit;
                    value = std::clamp(value, entry.minValue, entry.maxValue);
                    break;
                case ValueType::MenuKey:
                    type = Type::KeyBinding;
                    break;
                case ValueType::Modifier:
                    type = Type::ModifierBinding;
                    break;
                default:
                    type = Type::Text;
                    break;
                }
                const auto label = Narrow(SettingsLabel(entry.key));
                options.push_back({ section.name, entry.key, MenuText(label.c_str()), group, category, type,
                    value, entry.minValue, entry.maxValue, entry.increment,
                    Main::ModReload::RequiresGameRestart(section.name.c_str(), entry.key.c_str()),
                    type == Type::KeyBinding || type == Type::ModifierBinding || type == Type::Text ? current : std::wstring{},
                    {}, SettingDescription(entry) });
                const char* heading = SubcategoryName(section.name, entry.key);
                if (heading)
                    options.back().subheading = MenuText(heading);
            }
            addAction(section.name, L"RestoreDefaults", "Restore Defaults", group, category, Type::RestoreDefaults);
        };

        append(general, MenuText("General Settings"), "");
        const auto features = MenuText("Feature Settings");
        for (const auto& section : categories)
            append(section, features, Narrow(section.name));
        addAction(L"", L"Save", "Save Settings to .ini", "", "", Type::Save);
        addAction(L"", L"Reload", "Reload Mod", "", "", Type::Reload);
        return options;
    }

    bool SetNativeOption(const NativeOption& option, float value)
    {
        using Type = NativeOption::Type;
        if (configPath.empty() || !std::isfinite(value))
            return false;
        if (option.section.empty())
        {
            for (const auto& pref : preferences)
            {
                if (!Same(option.key, pref.key))
                    continue;
                if (pref.toggle && option.type == Type::Toggle)
                    *pref.toggle = value != 0.0f;
                else if (pref.number && option.type == Type::Slider && value >= pref.minimum && value <= pref.maximum)
                    *pref.number = static_cast<int>(std::round(value));
                else
                    return false;
                RefreshMenuPreferencesDirty();
                return true;
            }
            return false;
        }
        ReloadSections();
        auto* section = FindNativeSection(option.section);
        auto* entry = FindNativeEntry(section, option.key);
        if (!entry)
            return false;
        if (entry->type == ValueType::Boolean && option.type == Type::Toggle)
            StageEntryValue(*section, *entry, value != 0.0f ? L"true" : L"false", true);
        else if (entry->type == ValueType::Number && option.type == Type::Slider &&
            value >= entry->minValue && value <= entry->maxValue)
        {
            wchar_t number[32] = {};
            swprintf_s(number, entry->increment >= 1.0f ? L"%.0f" : L"%.2f", static_cast<double>(value));
            StageEntryValue(*section, *entry, number, true);
        }
        else
            return false;
        return true;
    }

    bool SetNativeBinding(const NativeOption& option, int virtualKey)
    {
        if (configPath.empty() || virtualKey < 0 || virtualKey > 255)
            return false;
        ReloadSections();
        auto* section = FindNativeSection(option.section);
        auto* entry = FindNativeEntry(section, option.key);
        if (!entry || (entry->type != ValueType::MenuKey && entry->type != ValueType::Modifier))
            return false;
        StageEntryValue(*section, *entry, virtualKey == 0 ? L"none" : KeyName(static_cast<DWORD>(virtualKey)), true);
        return true;
    }

    bool RunNativeAction(const NativeOption& option, bool& restartRequired)
    {
        using Type = NativeOption::Type;
        restartRequired = false;
        if (configPath.empty())
            return false;
        ReloadSections();
        switch (option.type)
        {
        case Type::RestoreDefaults:
            if (option.section.empty())
                RestoreMenuDefaults();
            else if (auto* section = FindNativeSection(option.section))
                RestoreSectionDefaults(*section, true);
            else
                return false;
            return true;
        case Type::Save:
        {
            const bool saved = SaveAllSettings();
            restartRequired = restartPendingFromDisk || !originalRestartValues.empty();
            return saved;
        }
        case Type::Reload:
            nativeReloadRequested = true;
            return true;
        default:
            return false;
        }
    }

    void BeginNativeBindingCapture()
    {
        nativeCapturedKey.store(0, std::memory_order_relaxed);
        nativeBindingCapture.store(true, std::memory_order_release);
    }

    void CancelNativeBindingCapture()
    {
        nativeBindingCapture.store(false, std::memory_order_release);
        nativeCapturedKey.store(0, std::memory_order_relaxed);
    }

    int PollNativeBindingCapture()
    {
        return nativeCapturedKey.exchange(0, std::memory_order_acq_rel);
    }

    void PrepareNativeOptions(const std::wstring& iniPath)
    {
        configPath = iniPath;
        cachePath = CacheFilePath(iniPath);
        if (!menuPreferencesDirty)
            LoadMenuPreferences();
    }

    void Initialize(const std::wstring& iniPath, const GameplayFixes::Settings& settings)
    {
        PrepareNativeOptions(iniPath);
        if (!settings.settingsMenu)
        {
            menuOpen.store(false, std::memory_order_release);
            menuReveal = 0.0f;
            menuTransitionActive = false;
        }
        SetHotkey(settings.menuKey, settings.menuModifier);
        configured.store(settings.settingsMenu && !configPath.empty(), std::memory_order_release);
    }

    void SetHotkey(int key, unsigned int modifier)
    {
        menuKey.store(key, std::memory_order_release);
        menuModifier.store(modifier, std::memory_order_release);
    }

    void Shutdown()
    {
        configured.store(false, std::memory_order_release);
        menuOpen.store(false, std::memory_order_release);
        pendingInput.store(0, std::memory_order_release);
        capturedKey.store(0, std::memory_order_release);
        captureMode.store(0, std::memory_order_release);
        pendingChanges.clear();
        nativeRuntimeChanges.clear();
        nativeReloadRequested = false;
        CancelNativeBindingCapture();
        originalRestartValues.clear();
        restartPendingFromDisk = false;
        menuPreferencesDirty = false;
        lastNavigationSoundAt = 0;
        menuReveal = 0.0f;
        menuRevealStart = 0.0f;
        menuRevealTarget = 0.0f;
        menuTransitionStartedAt = 0;
        menuTransitionActive = false;
        actionStatus.clear();
    }

    bool IsOpen()
    {
        return menuOpen.load(std::memory_order_acquire) || menuTransitionActive;
    }

    void OnKeyboard(DWORD key, WORD, BYTE scanCode, BOOL isExtended, BOOL, BOOL wasDownBefore, BOOL isUpNow)
    {
        if (nativeBindingCapture.load(std::memory_order_acquire))
        {
            if (!isUpNow && !wasDownBefore && key > 0 && key < 256)
                nativeCapturedKey.store(key == VK_BACK || key == VK_ESCAPE ? -1 :
                    key == VK_DELETE ? -2 : static_cast<int>(key), std::memory_order_release);
            return;
        }
        if (!configured.load(std::memory_order_acquire) || isUpNow || (isExtended && key == VK_RETURN))
            return;

        const bool keypadSelect = !isExtended && (key == VK_NUMPAD5 || (key == VK_CLEAR && scanCode == 0x4C));
        if (!keypadSelect && (GetKeyState(VK_NUMLOCK) & 1) == 0 &&
            ((!isExtended && (scanCode == 0x37 || (scanCode >= 0x47 && scanCode <= 0x53))) ||
                (isExtended && scanCode == 0x35)))
            return;
        if (keypadSelect)
            key = VK_NUMPAD5;
        if (captureMode.load(std::memory_order_acquire) != 0)
        {
            if (!wasDownBefore && key > 0 && key < 256)
                capturedKey.store(key == VK_BACK || key == VK_NUMPAD0 ? -1 :
                    key == VK_DELETE ? -2 : static_cast<int>(key), std::memory_order_release);
            return;
        }
        if (menuKey.load(std::memory_order_acquire) != 0 &&
            key == static_cast<DWORD>(menuKey.load(std::memory_order_acquire)) && !wasDownBefore)
        {
            const unsigned modifiers = menuModifier.load(std::memory_order_acquire);
            const bool control = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
            const bool shift = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
            const bool alt = (GetAsyncKeyState(VK_MENU) & 0x8000) != 0;
            if ((modifiers & 0x10000U) ?
                ((GetAsyncKeyState(static_cast<int>(modifiers & 0xFFU)) & 0x8000) != 0) :
                (!((modifiers & 1U) != 0) || control) &&
                (!((modifiers & 2U) != 0) || shift) &&
                (!((modifiers & 4U) != 0) || alt))
            {
                pendingInput.fetch_or(Toggle, std::memory_order_release);
                Logger::Debug("Settings menu: toggle key received.");
            }
            return;
        }
        if (!menuOpen.load(std::memory_order_acquire))
            return;
        unsigned action = 0;
        if (key == VK_UP || key == VK_NUMPAD8)
            action = Up;
        else if (key == VK_DOWN || key == VK_NUMPAD2)
            action = Down;
        else if (key == VK_LEFT || key == VK_NUMPAD4)
            action = Left;
        else if (key == VK_RIGHT || key == VK_NUMPAD6)
            action = Right;
        else if ((key == VK_RETURN || keypadSelect) && !wasDownBefore)
            action = Select;
        else if ((key == VK_BACK || key == VK_ESCAPE || key == VK_NUMPAD0) && !wasDownBefore)
            action = Back;
        if (action)
            pendingInput.fetch_or(action, std::memory_order_release);
    }

    bool IsFpsCounterEnabled()
    {
        return fpsCounterEnabled;
    }

    void Update()
    {
        if ((!nativeRuntimeChanges.empty() || nativeReloadRequested) && EngineReady())
        {
            if (nativeReloadRequested)
            {
                bool restartNeeded = false;
                ReloadMenuSettings(restartNeeded);
                nativeReloadRequested = false;
            }
            for (const auto& [setting, value] : nativeRuntimeChanges)
                GameplayFixes::ApplyMenuSetting(setting.first.c_str(), setting.second.c_str(), value);
            nativeRuntimeChanges.clear();
        }
        DrawFpsCounter();
        if (!configured.load(std::memory_order_acquire))
            return;
        const unsigned actions = pendingInput.exchange(0, std::memory_order_acq_rel);
        bool open = menuOpen.load(std::memory_order_acquire);
        if (!open && !(actions & Toggle) && !menuTransitionActive)
            return;
        const ULONGLONG now = GetTickCount64();
        UpdateMenuTransitions(now);
        if (!EngineReady())
        {
            if (actions & Toggle)
                Logger::Debug("Settings menu: toggle blocked; game is loading, paused or player is not ready.");
            if (open)
                menuOpen.store(false, std::memory_order_release);
            menuReveal = 0.0f;
            menuTransitionActive = false;
            captureMode.store(0, std::memory_order_release);
            capturedKey.store(0, std::memory_order_release);
            return;
        }
        const int bindingMode = captureMode.load(std::memory_order_acquire);
        if (bindingMode != 0)
        {
            const int key = capturedKey.exchange(0, std::memory_order_acq_rel);
            if (key != 0)
            {
                captureMode.store(0, std::memory_order_release);
                if (key == -1)
                    PlayMenuSound("BACK");
                else if (SaveCapturedBinding(bindingMode, key))
                    PlayMenuSound("SELECT");
            }
            if (captureMode.load(std::memory_order_acquire) != 0)
                DrawKeySelector();
            else
                DrawMenu();
            return;
        }
        if (actions & Toggle)
        {
            open = !open;
            menuOpen.store(open, std::memory_order_release);
            BeginMenuTransition(open, now);
            PlayMenuSound(open ? "MENU_ENTER" : "MENU_CLOSE");
            if (open)
            {
                Main::NotifStats::Dismiss();
                ReloadSections();
                page = Page::Root;
                currentSection = -1;
                selected = 0;
                actionStatus.clear();
                capturedKey.store(0, std::memory_order_release);
                captureMode.store(0, std::memory_order_release);
            }
        }
        if (!open)
        {
            if (menuReveal > 0.0f)
                DrawMenu();
            return;
        }
        if (actions & Back)
        {
            if (page == Page::Root)
            {
                PlayMenuSound("MENU_CLOSE");
                menuOpen.store(false, std::memory_order_release);
                BeginMenuTransition(false, now);
                DrawMenu();
                return;
            }
            PlayMenuSound("BACK");
            if (page == Page::IniEntries)
            {
                page = Page::IniSections;
                selected = currentSection;
            }
            else
            {
                const Page previous = page;
                page = Page::Root;
                selected = previous == Page::MenuSettings ? 0 : previous == Page::GeneralSettings ? 1 : 2;
            }
        }
        else
        {
            Section* section = SelectedSection();
            const int count = page == Page::Root ? 5 : page == Page::MenuSettings ? menuDefaultsRow + 1 :
                page == Page::IniSections ? static_cast<int>(sections.size()) :
                section ? static_cast<int>(section->entries.size()) + 1 : 0;
            if (count > 0)
            {
                const int previousSelected = selected;
                if (actions & Up)
                    selected = (selected + count - 1) % count;
                else if (actions & Down)
                    selected = (selected + 1) % count;
                if (selected != previousSelected)
                {
                    PlayMenuSound((actions & Up) ? "NAV_UP" : "NAV_DOWN", true);
                    if (page == Page::Root)
                        actionStatus.clear();
                }
                if (page == Page::Root && (actions & Select))
                {
                    PlayMenuSound("SELECT");
                    if (selected < 3)
                    {
                        page = selected == 0 ? Page::MenuSettings : selected == 1 ? Page::GeneralSettings : Page::IniSections;
                        selected = 0;
                        actionStatus.clear();
                    }
                    else if (selected == 3)
                        actionStatus = SaveAllSettings() ? MenuText("Settings saved.") : MenuText("Unable to save some settings. Check log.");
                    else
                    {
                        bool restartNeeded = false;
                        const bool reloaded = ReloadMenuSettings(restartNeeded);
                        actionStatus = !reloaded ? MenuText("Reload failed. Check log.") : restartNeeded ?
                            Main::Language::Translate("Menu.ReloadSettings.RestartRequired",
                                "Runtime reloaded. Restart RDR2 for startup fixes.") :
                            Main::Language::Translate("Menu.ReloadSettings.Success", "Runtime settings reloaded from INI.");
                    }
                }
                else if (page == Page::IniSections && (actions & Select))
                {
                    PlayMenuSound("SELECT");
                    currentSection = selected;
                    page = Page::IniEntries;
                    selected = 0;
                    actionStatus.clear();
                }
                else if (page == Page::MenuSettings && (actions & Select) && selected == menuDefaultsRow)
                {
                    RestoreMenuDefaults();
                    PlayMenuSound("SELECT");
                }
                else if (page == Page::MenuSettings && selected == fpsCounterRow && (actions & (Select | Left | Right)))
                {
                    fpsCounterEnabled = !fpsCounterEnabled;
                    RefreshMenuPreferencesDirty();
                    actionStatus.clear();
                    PlayMenuSound("SELECT");
                }
                else if (page == Page::MenuSettings && selected == menuAudioRow && (actions & (Select | Left | Right)))
                {
                    if (menuAudioEnabled)
                        PlayMenuSound("SELECT");
                    menuAudioEnabled = !menuAudioEnabled;
                    RefreshMenuPreferencesDirty();
                    actionStatus.clear();
                    if (menuAudioEnabled)
                        PlayMenuSound("SELECT");
                }
                else if (page == Page::MenuSettings && selected < fpsCounterRow && (actions & (Select | Left | Right)))
                {
                    if (ChangeMenuPreference((actions & Left) ? -1 : 1))
                        PlayMenuSound((actions & Left) ? "NAV_LEFT" : "NAV_RIGHT", true);
                }
                else if ((page == Page::GeneralSettings || page == Page::IniEntries) &&
                    (actions & (Select | Left | Right)) && section)
                {
                    if (selected == static_cast<int>(section->entries.size()))
                    {
                        if (actions & Select)
                        {
                            RestoreSectionDefaults(*section);
                            PlayMenuSound("SELECT");
                        }
                    }
                    else
                    {
                        Entry& entry = section->entries[selected];
                        if (entry.type == ValueType::MenuKey || entry.type == ValueType::Modifier)
                        {
                            if (actions & Select)
                            {
                                capturedKey.store(0, std::memory_order_release);
                                captureMode.store(entry.type == ValueType::MenuKey ? 1 : 2, std::memory_order_release);
                                PlayMenuSound("SELECT");
                            }
                        }
                        else if (ChangeEntry((actions & Left) ? -1 : 1))
                            PlayMenuSound((actions & Select) ? "SELECT" : (actions & Left) ? "NAV_LEFT" : "NAV_RIGHT", !(actions & Select));
                    }
                }
            }
        }
        if (captureMode.load(std::memory_order_acquire) != 0)
            DrawKeySelector();
        else
            DrawMenu();
    }
}
