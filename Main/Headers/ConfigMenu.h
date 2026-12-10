#pragma once
#include <windows.h>
#include <string>
#include <vector>

namespace GameplayFixes
{
    struct Settings;
}

namespace Main::ConfigMenu
{
    struct NativeOption
    {
        enum class Type { Toggle, Slider, KeyBinding, ModifierBinding, RestoreDefaults, Save, Reload, Text };

        std::wstring section;
        std::wstring key;
        std::string label;
        std::string groupLabel;
        std::string subgroup;
        Type type;
        float value;
        float minimum;
        float maximum;
        float increment;
        bool restartRequired;
        std::wstring binding;
        std::string subheading{};
        std::string description{};
    };

    void PrepareNativeOptions(const std::wstring& iniPath);
    std::vector<NativeOption> ReadNativeOptions(const std::wstring& iniPath);

    bool SetNativeOption(const NativeOption& option, float value);
    bool SetNativeBinding(const NativeOption& option, int virtualKey);
    bool RunNativeAction(const NativeOption& option, bool& restartRequired);
    void BeginNativeBindingCapture();
    void CancelNativeBindingCapture();
    int PollNativeBindingCapture();

    void Initialize(const std::wstring& iniPath, const GameplayFixes::Settings& settings);
    void SetHotkey(int key, unsigned int modifier);
    void Update();
    bool IsOpen();
    bool IsFpsCounterEnabled();
    void Shutdown();
    void OnKeyboard(DWORD key, WORD repeats, BYTE scanCode, BOOL isExtended, BOOL isWithAlt, BOOL wasDownBefore, BOOL isUpNow);
}
