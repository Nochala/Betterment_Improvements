#pragma once
#include <map>
#include <string>
#include <utility>

namespace GameplayFixes
{
    inline constexpr int defaultFramerateLimit = 60;
    inline constexpr int maximumFramerateLimit = 1000;

    struct Settings
    {
        bool enabled = true;
        bool scriptHookV2CrashFix = true;
        bool settingsMenu = true;
        bool notification = true;
        bool framerateCap = false;
        int framerateLimit = defaultFramerateLimit;
        int menuKey = 0x77;
        unsigned int menuModifier = 0;
        bool textureCrashFix = true;
        bool extendHeapLimits = true;
        bool extendPackfileLimits = true;
        bool extendPedMemoryLimits = true;
        bool extendWeaponLimits = true;
        bool crashDiagnostics = false;
        bool crashDiagnosticsGraphicsHooks = false;
        bool extendStreamingPools = true;
        bool optimizeStreamingMemory = true;
        bool extendAssetPools = true;
        bool screenSpaceShadowFix = false;
        bool textureStreamingStutterFix = false;
        bool improveTextureStreaming = true;
        bool improveShaderCaching = true;
        bool improvePopulationStreaming = false;
        bool noAutoHorseEquip = true;
        bool noAutoHorseHolster = true;
        bool disableHorseAutoJump = false;
        bool disableHorseWhistleDistance = false;
        bool fixHorseFollowBehavior = false;
        bool noAutoAmmoPickup = false;
        bool disableAutoReload = true;
        bool disableDeadEyeAutoReload = true;
        bool disableEmptyAutoReload = true;
        bool disableArrowTrails = false;
        bool disableReticleSpread = false;
        bool disableReticleSway = false;
        bool disableForcedScope = true;
        bool disableWeaponDegradation = false;
        bool disableHitmarkers = false;
        bool disableReticleHighlighting = false;
        bool disableFirstPersonAutoRun = false;
        bool quickLootBodies = false;
        bool quickLootAnimals = false;
        bool disableHonorLossWhenMasked = true;
        bool disableBountyWhenMasked = true;
        bool disableBounties = false;
        bool fixSelfDefenseHonorLoss = true;
        bool fixSelfDefenseBounties = true;
        bool disableHonorSystem = false;
        bool disableBodySearchHonorLoss = true;
        bool disableAntagonizeHonorLoss = false;
        bool disableOutOfBoundSnipers = false;
        bool disableSpecialEditionContent = false;
        bool skipIntroSplashes = true;
        bool skipLegal = true;
        bool straightToStoryMode = false;
        bool removeBlackBars = false;
        bool disableVignette = false;
        bool disableBloom = false;
        bool disableChromaticAberration = false;
        int reduceColorCorrection = 60;
        bool disableFilmGrain = false;
        bool disableScreenSpaceShadows = false;
        bool disableScreenSpaceReflections = false;
        bool increaseWaterReflectionResolution = false;
        bool improveWaterReflectionDetail = false;
        bool useDetailedCubemapTrees = false;
        bool disableWaterReflectionHeightField = false;
        bool extendWaterCubemapFallback = false;
        bool enableVulkanWaterRayTracing = false;
        bool disableCompositeDithering = false;
        float cameraFovOffset = 0.0f;
        bool enableDLSSAutoExposure = false;
        bool disableInteriorLighting = false;
        bool disableDistantLights = false;
        bool disableIdleCamera = false;
        bool fixFullscreenTabOut = false;
        bool minimizeOnTabOut = false;
        bool disableDrunkFilter = false;
        bool disablePauseMenuFilter = false;
        bool disableEagleEyeFilter = false;
        bool disableDeadEyeFilter = false;
        bool disableWeaponWheelFilter = false;
        bool disableLowHealthFilter = false;
        bool disableCameraSmoothing = false;
        bool disableHeadBob = false;
        bool reduceCameraShake = false;
        bool reduceCameraSway = false;
        bool disableAmbientMusic = false;
        bool disableCombatMusic = false;
        bool disableWantedMusic = false;
    };

    int ParseColorCorrectionReduction(const std::wstring& value);
    void InitializeEarly();
    void Initialize();
    void ApplyMenuSetting(const wchar_t* section, const wchar_t* key, const std::wstring& value);
    using MenuSettingChanges = std::map<std::pair<std::wstring, std::wstring>, std::wstring>;
    bool Reload(bool* restartRequired = nullptr, const MenuSettingChanges* unsaved = nullptr);
    void Update();
    unsigned int GetUpdateDelay();
}
