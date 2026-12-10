#include "GeneralSettings.h"
#include "ConfigMenu.h"
#include "main.h"
#include <algorithm>
#include <cmath>
#include "Logger.h"
#include <Windows.h>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <intrin.h>
#include <mutex>
#include <new>
#include <utility>
#include <string_view>

namespace
{
    bool ReadGameMemory(const void* address, void* buffer, std::size_t size)
    {
        SIZE_T bytesRead = 0;
        return ReadProcessMemory(GetCurrentProcess(), address, buffer, size, &bytesRead) &&
            bytesRead == size;
    }

    template <std::size_t Size>
    bool MatchesGameBytes(const std::uint8_t* image, std::size_t offset,
        const std::uint8_t (&expected)[Size])
    {
        std::uint8_t actual[Size] = {};
        return ReadGameMemory(image + offset, actual, Size) &&
            std::memcmp(actual, expected, Size) == 0;
    }

    constexpr std::size_t parserOffset = 0x25D4578;
    constexpr std::size_t generalParseReturn = 0x2C62411;
    constexpr std::size_t flowParseReturn = 0x2C58E52;
    constexpr std::size_t stockSize = 4293;
    constexpr std::uint64_t stockFingerprint = 0xB6EBC6621561CE06ULL;
    constexpr std::uint8_t parserEntry[] = {
        0x48, 0x83, 0xEC, 0x38, 0x48, 0x8B, 0x44, 0x24, 0x60, 0xC6, 0x44, 0x24, 0x28, 0x01,
        0x48, 0x89, 0x44, 0x24, 0x20, 0xE8, 0x08, 0, 0, 0, 0x48, 0x83, 0xC4, 0x38, 0xC3
    };

    using ParseResource = bool (*)(void*, const char*, const char*, void*, void**);
    ParseResource originalParser = nullptr;
    std::uint8_t* gameImage = nullptr;
    bool previewRow = false;
    bool previewNavigation = false;
    std::atomic<bool> previewPage{ false };
    bool previewCatalog = false;
    std::wstring previewIniPath;
    std::atomic<bool> previewSceneLoaded{ false };
    bool inspectStreamOnly = false;
    using AddNativeLabel = void (*)(const char*, const char*);
    AddNativeLabel addNativeLabel = nullptr;
    std::once_flag navigationLabels;
    std::atomic<bool> flowLoaded{ false };
    std::atomic<bool> passThroughInstalled{ false };
    std::atomic<unsigned> confirmedLoads{ 0 };

    struct UiCommand
    {
        std::size_t offset;
        std::uint8_t entry[16];
    };

    namespace UiCommands
    {
        constexpr UiCommand labelExists{ 0x10426F4, { 0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0x41, 0x10, 0x48, 0x8B, 0xD9, 0x48, 0x8D, 0x0D } };
        constexpr UiCommand hashLabel{ 0x1042F78, { 0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0x41, 0x10, 0x48, 0x8B, 0xD9, 0x33, 0xD2, 0x48 } };
        constexpr UiCommand createRoot{ 0xF5FD94, { 0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0x51, 0x10, 0x48, 0x8B, 0xD9, 0x48, 0x8B, 0x0A } };
        constexpr UiCommand createContainer{ 0xF5FD3C, { 0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0x51, 0x10, 0x48, 0x8B, 0xD9, 0x8B, 0x0A, 0x48 } };
        constexpr UiCommand validEntry{ 0xF601D8, { 0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0x41, 0x10, 0x48, 0x8B, 0xD9, 0x48, 0x8D, 0x0D } };
        constexpr UiCommand createHashArray{ 0xF5FE7C, { 0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0x51, 0x10, 0x48, 0x8B, 0xD9, 0x8B, 0x0A, 0x48 } };
        constexpr UiCommand appendHash{ 0xF60140, { 0x48, 0x8B, 0x41, 0x10, 0x44, 0x8B, 0x40, 0x10, 0x8B, 0x50, 0x08, 0x8B, 0x08, 0xE9, 0x0A, 0xA6 } };
        constexpr UiCommand arraySize{ 0xF600B8, { 0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0x41, 0x10, 0x48, 0x8B, 0xD9, 0x8B, 0x08, 0xE8 } };
        constexpr UiCommand createInt{ 0xF5FED8, { 0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0x41, 0x10, 0x48, 0x8B, 0xD9, 0x44, 0x8B, 0x40 } };
        constexpr UiCommand createString{ 0xF5FF84, { 0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x4C, 0x8B, 0x41, 0x10, 0x48, 0x8B, 0xD9, 0x41, 0x8B, 0x08 } };
        constexpr UiCommand createBool{ 0xF5FCA4, { 0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0x41, 0x10, 0x48, 0x8B, 0xD9, 0x83, 0x78, 0x10 } };
        constexpr UiCommand removeEntry{ 0xF603BC, { 0x48, 0x8B, 0x41, 0x10, 0x48, 0x8D, 0x0D, 0xF9, 0xDD, 0xB3, 0x03, 0x8B, 0x10, 0xE9, 0x4A, 0xD3 } };
        constexpr UiCommand readInt{ 0xF602F8, { 0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0x51, 0x10, 0x48, 0x8B, 0xD9, 0x8B, 0x0A, 0x48 } };
        constexpr UiCommand writeInt{ 0xF604F4, { 0x48, 0x8B, 0x41, 0x10, 0x44, 0x8B, 0x40, 0x10, 0x48, 0x8B, 0x50, 0x08, 0x8B, 0x08, 0xE9, 0x25 } };
    }

    bool VerifyUiCommands(const std::uint8_t* image)
    {
        using namespace UiCommands;
        const UiCommand* commands[] = { &labelExists, &hashLabel, &createRoot, &createContainer, &validEntry,
            &createHashArray, &appendHash, &arraySize, &createInt, &createString, &createBool, &removeEntry,
            &readInt, &writeInt };
        return std::all_of(std::begin(commands), std::end(commands), [image](const UiCommand* command)
        {
            return MatchesGameBytes(image, command->offset, command->entry);
        });
    }

    template <typename... Args>
    std::uint32_t CallUiCommand(const UiCommand& command, Args... args)
    {
        struct Context
        {
            std::uint64_t* result;
            std::uint32_t argumentCount;
            const std::uint64_t* arguments;
        };
        static_assert(offsetof(Context, arguments) == 0x10);
        const std::uint64_t arguments[] = { static_cast<std::uint64_t>(args)... };
        std::uint64_t result = 0;
        Context context{ &result, sizeof...(args), arguments };
        reinterpret_cast<void (*)(Context*)>(gameImage + command.offset)(&context);
        return static_cast<std::uint32_t>(result);
    }

    std::uint64_t ResourceFingerprint(const std::uint8_t* bytes, std::size_t size)
    {
        std::uint64_t fingerprint = 0xCBF29CE484222325ULL;
        for (std::size_t index = 0; index < size; ++index)
        {
            fingerprint ^= bytes[index];
            fingerprint *= 0x100000001B3ULL;
        }
        return fingerprint;
    }

    bool IsStockGeneral(const std::uint8_t* stock, std::size_t size)
    {
        return stock && size == stockSize && ResourceFingerprint(stock, size) == stockFingerprint;
    }

    std::uint8_t* GetSupportedImage()
    {
        auto* image = reinterpret_cast<std::uint8_t*>(GetModuleHandleW(L"RDR2.exe"));
        IMAGE_DOS_HEADER dos = {};
        IMAGE_NT_HEADERS64 nt = {};
        if (!image || !ReadGameMemory(image, &dos, sizeof(dos)) || dos.e_magic != IMAGE_DOS_SIGNATURE ||
            dos.e_lfanew < static_cast<LONG>(sizeof(dos)) || dos.e_lfanew > 0x1000 - static_cast<LONG>(sizeof(nt)) ||
            !ReadGameMemory(image + dos.e_lfanew, &nt, sizeof(nt)) ||
            nt.Signature != IMAGE_NT_SIGNATURE || nt.OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC ||
            nt.FileHeader.TimeDateStamp != 0x65EEC92E || nt.OptionalHeader.SizeOfImage != 0x7397600)
            return nullptr;
        return image;
    }

    bool BuildGeneralRow(const std::uint8_t* stock, std::size_t size,
        bool defaultValue, std::string_view label, std::string_view description, std::vector<std::uint8_t>& output)
    {
        constexpr std::size_t creditsStart = 2955;
        constexpr std::size_t itemHeaderSize = 43;
        if (!IsStockGeneral(stock, size))
            return false;

        std::vector<std::uint8_t> patched;
        patched.reserve(size + 300);
        patched.insert(patched.end(), stock, stock + creditsStart);
        patched.insert(patched.end(), stock + creditsStart,
            stock + creditsStart + itemHeaderSize);

        const auto appendText = [&patched](std::uint8_t nameIndex, std::string_view value)
        {
            patched.insert(patched.end(), { nameIndex, 0, 0, 0, 0, 0, 0, 0, 0xFD, 0xFF });
            const auto length = static_cast<std::uint32_t>(value.size() + 1);
            for (unsigned shift = 0; shift < 32; shift += 8)
                patched.push_back(static_cast<std::uint8_t>(length >> shift));
            patched.insert(patched.end(), value.begin(), value.end());
            patched.insert(patched.end(), { 0, 0xFF, 0xFF });
        };

        appendText(1, "bettermentDisableFirstPersonAutoRun");
        appendText(6, "kSettingDisplay_Stepper");
        appendText(4, label);
        if (!description.empty())
            appendText(5, description);
        patched.insert(patched.end(), { 0x0C, static_cast<std::uint8_t>(defaultValue ? 0x20 : 0x30), 0xFF, 0xFF });
        patched.insert(patched.end(), stock + creditsStart, stock + size);
        output.swap(patched);
        return true;
    }

    class SettingsRbf
    {
    public:
        explicit SettingsRbf(std::vector<std::uint8_t>& bytes) : bytes(bytes)
        {
        }

        void Open(std::string_view name, std::string_view type = {})
        {
            Token(name, 0);
            bytes.insert(bytes.end(), { 0, 0, 0, 0, static_cast<std::uint8_t>(!type.empty()), 0 });
            if (!type.empty())
            {
                Token("type", 0x60);
                Encode(static_cast<std::uint32_t>(type.size()), 2);
                bytes.insert(bytes.end(), type.begin(), type.end());
            }
        }

        void Close()
        {
            bytes.insert(bytes.end(), { 0xFF, 0xFF });
        }

        void Text(std::string_view name, std::string_view text)
        {
            Open(name);
            bytes.insert(bytes.end(), { 0xFD, 0xFF });
            Encode(static_cast<std::uint32_t>(text.size() + 1), 4);
            bytes.insert(bytes.end(), text.begin(), text.end());
            bytes.push_back(0);
            Close();
        }

        void Toggle(std::string_view name, bool value)
        {
            Token(name, value ? 0x20 : 0x30);
        }

        void UInt(std::string_view name, std::uint32_t value)
        {
            Token(name, 0x10);
            Encode(value, 4);
        }

        void Float(std::string_view name, float value)
        {
            Token(name, 0x40);
            std::uint32_t bits = 0;
            std::memcpy(&bits, &value, sizeof(bits));
            Encode(bits, 4);
        }

    private:
        void Token(std::string_view name, std::uint8_t type)
        {
            const auto known = std::find(names.begin(), names.end(), name);
            const auto index = static_cast<std::uint8_t>(known - names.begin());
            bytes.push_back(index);
            bytes.push_back(type);
            if (known == names.end())
            {
                Encode(static_cast<std::uint32_t>(name.size()), 2);
                bytes.insert(bytes.end(), name.begin(), name.end());
                names.push_back(name);
            }
        }

        void Encode(std::uint32_t value, unsigned count)
        {
            for (unsigned index = 0; index < count; ++index)
                bytes.push_back(static_cast<std::uint8_t>(value >> (index * 8)));
        }

        std::vector<std::uint8_t>& bytes;
        std::vector<std::string_view> names;
    };

    struct SettingsGroup
    {
        std::string label;
        std::string id;
        std::vector<const Main::ConfigMenu::NativeOption*> options;
        std::vector<SettingsGroup> groups;
    };

    using NativeLabels = std::vector<std::pair<std::string, std::string>>;

    template <typename Text>
    std::string SettingId(const Text& label)
    {
        std::string id;
        for (const auto letter : label)
        {
            if (letter >= 'A' && letter <= 'Z')
                id += static_cast<char>(letter + 'a' - 'A');
            else if ((letter >= 'a' && letter <= 'z') || (letter >= '0' && letter <= '9'))
                id += static_cast<char>(letter);
            else if (letter == ' ')
                id += '_';
        }
        return id;
    }

    SettingsGroup& FindOrAddGroup(SettingsGroup& parent, const std::string& label)
    {
        const auto group = std::find_if(parent.groups.begin(), parent.groups.end(), [&label](const auto& item)
        {
            return item.label == label;
        });
        if (group != parent.groups.end())
            return *group;
        parent.groups.push_back({ label, parent.id + "_" + SettingId(label), {}, {} });
        return parent.groups.back();
    }

    void WriteGroup(SettingsRbf& rbf, const SettingsGroup& group, NativeLabels& labels, bool root = false)
    {
        const auto labelId = group.id + "_label";
        labels.emplace_back(labelId, group.label);
        if (root)
            rbf.Open("uiSettingsDynamicGroupRoot");
        else
            rbf.Open("Item", "uiSettingsDynamicSubGroup");
        rbf.Text("id", group.id);
        if (root)
            rbf.UInt("version", 1);
        rbf.Open("groupMetaData");
        rbf.Text("displayName", labelId);
        rbf.Text("displayStyle", "kSettingDisplay_StandardGroup");
        rbf.Close();
        rbf.Open("Settings");
        for (const auto* option : group.options)
        {
            using Type = Main::ConfigMenu::NativeOption::Type;
            const bool toggle = option->type == Type::Toggle;
            const bool slider = option->type == Type::Slider;
            const auto settingId = "bi_setting_" + SettingId(option->section) + "_" + SettingId(option->key);
            const auto settingLabel = settingId + "_label";
            std::string label = option->label;
            if (!option->binding.empty())
            {
                const auto count = WideCharToMultiByte(CP_UTF8, 0, option->binding.data(),
                    static_cast<int>(option->binding.size()), nullptr, 0, nullptr, nullptr);
                if (count > 0)
                {
                    std::string binding(count, '\0');
                    WideCharToMultiByte(CP_UTF8, 0, option->binding.data(), static_cast<int>(option->binding.size()),
                        binding.data(), count, nullptr, nullptr);
                    label += " (" + binding + ")";
                }
            }
            labels.emplace_back(settingLabel, std::move(label));
            rbf.Open("Item", slider ? "rage__fwuiSettingsItemInfo_Float" : "rage__fwuiSettingsItemInfo_Bool");
            rbf.Text("id", settingId);
            rbf.Text("displayName", settingLabel);
            rbf.Text("displayStyle", toggle ? "kSettingDisplay_Stepper" : slider ? "kSettingDisplay_Slider" : "kSettingDisplay_Button");
            if (option->restartRequired)
            {
                rbf.Text("description", "bi_restart_required");
            }
            if (toggle)
                rbf.Toggle("default", option->value != 0.0f);
            else if (slider)
            {
                rbf.Float("default", option->value);
                rbf.Float("minimum", option->minimum);
                rbf.Float("maximum", option->maximum);
                rbf.Float("step", option->increment);
            }
            else
                rbf.Toggle("default", true);
            rbf.Close();
        }
        rbf.Close();
        if (!group.groups.empty())
        {
            rbf.Open("SubGroups");
            for (const auto& subgroup : group.groups)
                WriteGroup(rbf, subgroup, labels);
            rbf.Close();
        }
        rbf.Close();
    }

    void BuildBettermentDocument(const std::vector<Main::ConfigMenu::NativeOption>& options,
        std::vector<std::uint8_t>& output, NativeLabels& labels)
    {
        SettingsGroup betterment{ "Betterment Improvements", "bi_settings", {}, {} };
        for (const auto& option : options)
        {
            auto& group = option.groupLabel.empty() ? betterment : FindOrAddGroup(betterment, option.groupLabel);
            auto& category = option.subgroup.empty() ? group : FindOrAddGroup(group, option.subgroup);
            auto& heading = option.subheading.empty() ? category : FindOrAddGroup(category, option.subheading);
            heading.options.push_back(&option);
        }

        output = { 'R', 'B', 'F', '0' };
        labels = { { "bi_restart_required", "Restart Red Dead Redemption 2 to apply this setting." } };
        SettingsRbf writer(output);
        WriteGroup(writer, betterment, labels, true);
    }

    bool ReadAsset(const char* path, std::uint8_t* buffer, int length)
    {
        const auto fileManager = reinterpret_cast<void* (*)()>(gameImage + 0x25AE790);
        const auto open = reinterpret_cast<void* (*)(void*, const char*, const char*, unsigned, bool)>(gameImage + 0x25B147C);
        const auto size = reinterpret_cast<int (*)(void*)>(gameImage + 0x25B4270);
        const auto read = reinterpret_cast<int (*)(void*, void*, int)>(gameImage + 0x25B324C);
        const auto close = reinterpret_cast<void (*)(void*)>(gameImage + 0x25AB9C4);
        auto* manager = fileManager();
        if (!manager)
            return false;
        auto* file = open(manager, path, "", 0, true);
        if (!file)
            return false;
        const bool loaded = size(file) == length && read(file, buffer, length) == length;
        close(file);
        return loaded;
    }

    constexpr std::size_t settingsFlowSize = 16693;
    constexpr std::uint64_t settingsFlowFingerprint = 0xF49B99C0FAD9C269ULL;
    struct RbfChange { std::size_t offset; std::size_t removed; std::size_t inserted; };
    constexpr RbfChange settingsFlowChanges[] = {
        { 3155, 0, 107 }, { 16573, 0, 631 },
    };
    constexpr std::uint8_t settingsFlowBytes[] = {
        0x00, 0xFF, 0xFF, 0x1D, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x09, 0x60, 0x19, 0x00, 0x72,
        0x61, 0x67, 0x65, 0x5F, 0x5F, 0x66, 0x77, 0x75, 0x69, 0x4C, 0x69, 0x6E, 0x6B, 0x54, 0x79, 0x70,
        0x65, 0x46, 0x6F, 0x72, 0x77, 0x61, 0x72, 0x64, 0xFF, 0xFF, 0xFF, 0xFF, 0x03, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x01, 0x00, 0x1B, 0x60, 0x10, 0x00, 0x62, 0x69, 0x5F, 0x6F, 0x70, 0x65, 0x6E, 0x5F,
        0x73, 0x65, 0x74, 0x74, 0x69, 0x6E, 0x67, 0x73, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0xFD, 0xFF, 0x16, 0x00, 0x00, 0x00, 0x62, 0x69, 0x5F, 0x6E, 0x61, 0x76, 0x69, 0x67, 0x61, 0x74,
        0x69, 0x6F, 0x6E, 0x5F, 0x70, 0x72, 0x65, 0x76, 0x69, 0x65, 0x77, 0x03, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xFD, 0xFF, 0x16, 0x00, 0x00,
        0x00, 0x62, 0x69, 0x5F, 0x6E, 0x61, 0x76, 0x69, 0x67, 0x61, 0x74, 0x69, 0x6F, 0x6E, 0x5F, 0x70,
        0x72, 0x65, 0x76, 0x69, 0x65, 0x77, 0x00, 0xFF, 0xFF, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01,
        0x00, 0x09, 0x60, 0x19, 0x00, 0x53, 0x74, 0x61, 0x74, 0x65, 0x47, 0x65, 0x6E, 0x65, 0x72, 0x69,
        0x63, 0x57, 0x61, 0x72, 0x6E, 0x69, 0x6E, 0x67, 0x53, 0x63, 0x72, 0x65, 0x65, 0x6E, 0x31, 0x00,
        0x07, 0x00, 0x48, 0x65, 0x61, 0x64, 0x69, 0x6E, 0x67, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xFD,
        0xFF, 0x12, 0x00, 0x00, 0x00, 0x62, 0x69, 0x5F, 0x73, 0x65, 0x74, 0x74, 0x69, 0x6E, 0x67, 0x73,
        0x5F, 0x6C, 0x61, 0x62, 0x65, 0x6C, 0x00, 0xFF, 0xFF, 0x23, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0xFD, 0xFF, 0x18, 0x00, 0x00, 0x00, 0x62, 0x69, 0x5F, 0x6E, 0x61, 0x76, 0x69, 0x67, 0x61,
        0x74, 0x69, 0x6F, 0x6E, 0x5F, 0x74, 0x65, 0x73, 0x74, 0x5F, 0x62, 0x6F, 0x64, 0x79, 0x00, 0xFF,
        0xFF, 0x32, 0x20, 0x0B, 0x00, 0x43, 0x6C, 0x65, 0x61, 0x72, 0x4F, 0x6E, 0x45, 0x78, 0x69, 0x74,
        0x20, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x21, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x1B, 0x60, 0x21, 0x00, 0x55, 0x49, 0x5F, 0x53,
        0x54, 0x49, 0x43, 0x4B, 0x59, 0x5F, 0x46, 0x45, 0x45, 0x44, 0x5F, 0x42, 0x55, 0x54, 0x54, 0x4F,
        0x4E, 0x5F, 0x54, 0x59, 0x50, 0x45, 0x5F, 0x41, 0x43, 0x43, 0x45, 0x50, 0x54, 0x22, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0xFD, 0xFF, 0x06, 0x00, 0x00, 0x00, 0x49, 0x42, 0x5F, 0x4F, 0x4B,
        0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x1B, 0x60, 0x1F,
        0x00, 0x55, 0x49, 0x5F, 0x53, 0x54, 0x49, 0x43, 0x4B, 0x59, 0x5F, 0x46, 0x45, 0x45, 0x44, 0x5F,
        0x42, 0x55, 0x54, 0x54, 0x4F, 0x4E, 0x5F, 0x54, 0x59, 0x50, 0x45, 0x5F, 0x42, 0x41, 0x43, 0x4B,
        0x22, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xFD, 0xFF, 0x08, 0x00, 0x00, 0x00, 0x49, 0x42,
        0x5F, 0x42, 0x41, 0x43, 0x4B, 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
        0x1A, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00,
        0x1B, 0x60, 0x03, 0x00, 0x79, 0x65, 0x73, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xFD,
        0xFF, 0x02, 0x00, 0x00, 0x00, 0x5E, 0x00, 0xFF, 0xFF, 0x1D, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01,
        0x00, 0x09, 0x60, 0x1A, 0x00, 0x72, 0x61, 0x67, 0x65, 0x5F, 0x5F, 0x66, 0x77, 0x75, 0x69, 0x4C,
        0x69, 0x6E, 0x6B, 0x54, 0x79, 0x70, 0x65, 0x42, 0x61, 0x63, 0x6B, 0x77, 0x61, 0x72, 0x64, 0xFF,
        0xFF, 0xFF, 0xFF, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x1B, 0x60, 0x02, 0x00, 0x6E,
        0x6F, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xFD, 0xFF, 0x02, 0x00, 0x00, 0x00, 0x5E,
        0x00, 0xFF, 0xFF, 0x1D, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x09, 0x60, 0x1A, 0x00, 0x72,
        0x61, 0x67, 0x65, 0x5F, 0x5F, 0x66, 0x77, 0x75, 0x69, 0x4C, 0x69, 0x6E, 0x6B, 0x54, 0x79, 0x70,
        0x65, 0x42, 0x61, 0x63, 0x6B, 0x77, 0x61, 0x72, 0x64, 0xFF, 0xFF, 0xFF, 0xFF, 0x03, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x01, 0x00, 0x1B, 0x60, 0x04, 0x00, 0x62, 0x61, 0x63, 0x6B, 0x04, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0xFD, 0xFF, 0x02, 0x00, 0x00, 0x00, 0x5E, 0x00, 0xFF, 0xFF, 0x1D,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x09, 0x60, 0x1A, 0x00, 0x72, 0x61, 0x67, 0x65, 0x5F,
        0x5F, 0x66, 0x77, 0x75, 0x69, 0x4C, 0x69, 0x6E, 0x6B, 0x54, 0x79, 0x70, 0x65, 0x42, 0x61, 0x63,
        0x6B, 0x77, 0x61, 0x72, 0x64, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x05, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0xFD, 0xFF, 0x25, 0x00, 0x00, 0x00, 0x37, 0x64, 0x64, 0x30, 0x39, 0x30, 0x61,
        0x37, 0x2D, 0x31, 0x36, 0x33, 0x33, 0x2D, 0x35, 0x37, 0x39, 0x65, 0x2D, 0x62, 0x37, 0x34, 0x65,
        0x2D, 0x66, 0x62, 0x62, 0x66, 0x31, 0x36, 0x64, 0x31, 0x64, 0x66, 0x34, 0x65, 0x00, 0xFF, 0xFF,
        0xFF, 0xFF,
    };

#include "GeneralSettingsPreview.inc"
#include "GeneralSettingsCatalogResources.inc"
#include "GeneralSettingsCatalog.inc"

    template <std::size_t ChangeCount, std::size_t ByteCount>
    void ApplyFlowEdits(const std::uint8_t* stock, std::size_t size, const RbfChange (&changes)[ChangeCount],
        const std::uint8_t (&bytes)[ByteCount], std::vector<std::uint8_t>& output)
    {
        output.reserve(size + ByteCount);
        std::size_t offset = 0;
        std::size_t patchOffset = 0;
        for (const auto& edit : changes)
        {
            output.insert(output.end(), stock + offset, stock + edit.offset);
            output.insert(output.end(), bytes + patchOffset, bytes + patchOffset + edit.inserted);
            offset = edit.offset + edit.removed;
            patchOffset += edit.inserted;
        }
        output.insert(output.end(), stock + offset, stock + size);
    }

    bool BuildGeneralEntry(const std::uint8_t* stock, std::size_t size, std::vector<std::uint8_t>& output)
    {
        if (!IsStockGeneral(stock, size))
            return false;

        std::vector<std::uint8_t> next;
        ApplyFlowEdits(stock, size, generalEntryChanges, generalEntryBytes, next);
        output.swap(next);
        return true;
    }

    bool BuildNavigationFlow(const std::uint8_t* stock, std::size_t size, std::vector<std::uint8_t>& output)
    {
        if (!stock || size != settingsFlowSize || ResourceFingerprint(stock, size) != settingsFlowFingerprint)
            return false;

        std::vector<std::uint8_t> next;
        if (previewCatalog)
            ApplyFlowEdits(stock, size, catalogFlowChanges, catalogFlowBytes, next);
        else if (previewPage)
            ApplyFlowEdits(stock, size, pageFlowChanges, pageFlowBytes, next);
        else
            ApplyFlowEdits(stock, size, settingsFlowChanges, settingsFlowBytes, next);
        output.swap(next);
        return true;
    }

    bool ParseMemoryResource(void* parser, const char* path, const char* extension, void* type,
        void** result, std::uint8_t* data, int size, bool flow)
    {
        char memoryPath[256] = {};
        const int written = std::snprintf(memoryPath, sizeof(memoryPath), "memory:$%p,%d,0:%s",
            static_cast<void*>(data), size, path);
        if (written < 0 || static_cast<std::size_t>(written) >= sizeof(memoryPath))
            return originalParser(parser, path, extension, type, result);

        if (originalParser(parser, memoryPath, extension, type, result) && *result)
        {
            if (flow && !flowLoaded.exchange(true, std::memory_order_relaxed))
                Logger::Log("[SUCCESS] GeneralSettings: native navigation flow parsed from memory.");
            if (!flow && confirmedLoads.fetch_add(1, std::memory_order_relaxed) == 0)
                Logger::Log(previewNavigation ? "[SUCCESS] GeneralSettings: Betterment navigation button loaded." :
                    previewRow ? "[SUCCESS] GeneralSettings: native row preview parsed from memory." :
                    "[SUCCESS] GeneralSettings: stock General parsed from memory.");
            return true;
        }
        if (*result)
        {
            Logger::Log("[WARNING] GeneralSettings: memory parser returned a partial result.");
            return false;
        }
        Logger::Log(flow ? "[WARNING] GeneralSettings: memory parser rejected the navigation flow; using archive." :
            "[WARNING] GeneralSettings: memory parser rejected General; using archive.");
        return originalParser(parser, path, extension, type, result);
    }

    __declspec(noinline) bool ParseGeneralFromMemory(void* parser, const char* path, const char* extension,
        void* type, void** result)
    {
        static_cast<void>(passThroughInstalled.load(std::memory_order_acquire));
        const auto* caller = _ReturnAddress();
        if (!path || !result || *result)
            return originalParser(parser, path, extension, type, result);

        if (previewPage)
        {
            const std::string_view resourcePath(path);
            constexpr std::string_view sceneName = "settings/screens/gamepad_map";
            constexpr std::string_view sceneFile = "settings/screens/gamepad_map.ymt";
            const auto endsWith = [resourcePath](std::string_view suffix)
            {
                return resourcePath.size() >= suffix.size() &&
                    resourcePath.substr(resourcePath.size() - suffix.size()) == suffix;
            };
            if (endsWith(sceneName) || endsWith(sceneFile))
            {
                char assetPath[256] = {};
                const int written = std::snprintf(assetPath, sizeof(assetPath), "%s%s",
                    path, endsWith(sceneFile) ? "" : ".ymt");
                std::uint8_t stock[previewSceneStockSize] = {};
                if (written > 0 && written < static_cast<int>(sizeof(assetPath)) &&
                    ReadAsset(assetPath, stock, static_cast<int>(sizeof(stock))) &&
                    ResourceFingerprint(stock, sizeof(stock)) == previewSceneStockFingerprint)
                {
                    const auto* scene = previewCatalog ? catalogScene : previewScene;
                    const auto sceneSize = previewCatalog ? sizeof(catalogScene) : sizeof(previewScene);
                    char uri[128] = {};
                    const int uriSize = std::snprintf(uri, sizeof(uri), "memory:$%p,%d,0:gamepad_map.ymt",
                        static_cast<const void*>(scene), static_cast<int>(sceneSize));
                    if (uriSize > 0 && uriSize < static_cast<int>(sizeof(uri)))
                    {
                        const bool parsed = originalParser(parser, uri, extension, type, result);
                        if (parsed && *result)
                        {
                            previewSceneLoaded.store(true, std::memory_order_release);
                            Logger::Log("[SUCCESS] GeneralSettings: Betterment preview scene opened from memory.");
                            return true;
                        }
                        if (*result)
                            return false;
                    }
                }
                Logger::Log("[WARNING] GeneralSettings: native preview scene file could not be replaced.");
            }
        }

        if (previewNavigation && caller == gameImage + flowParseReturn)
        {
            const char* fileName = std::strrchr(path, '/');
            if (!fileName || std::strcmp(fileName + 1, "settings_group_flow.ymt") != 0)
                return originalParser(parser, path, extension, type, result);

            std::uint8_t stock[settingsFlowSize] = {};
            std::vector<std::uint8_t> flow;
            try
            {
                if (ReadAsset(path, stock, static_cast<int>(sizeof(stock))) &&
                    BuildNavigationFlow(stock, sizeof(stock), flow))
                {
                    Logger::Debug("GeneralSettings: matched the stock Settings group flow entry.");
                    return ParseMemoryResource(parser, path, extension, type, result,
                        flow.data(), static_cast<int>(flow.size()), true);
                }
            }
            catch (const std::bad_alloc&)
            {
                Logger::Debug("GeneralSettings: could not allocate the navigation flow buffer.");
            }
            Logger::Log("[WARNING] GeneralSettings: stock Settings group flow could not be verified.");
            return originalParser(parser, path, extension, type, result);
        }

        if (caller != gameImage + generalParseReturn ||
            std::strcmp(path, "platform:/data/ui/settings/general.ymt") != 0)
            return originalParser(parser, path, extension, type, result);

        std::uint8_t buffer[stockSize] = {};
        if (!ReadAsset(path, buffer, static_cast<int>(sizeof(buffer))) || !IsStockGeneral(buffer, sizeof(buffer)))
        {
            Logger::Log("[WARNING] GeneralSettings: stock General RBF could not be verified; using archive.");
            return originalParser(parser, path, extension, type, result);
        }

        std::vector<std::uint8_t> preview;
        if (previewNavigation || previewRow)
        {
            try
            {
                const bool built = previewNavigation ? BuildGeneralEntry(buffer, sizeof(buffer), preview) :
                    BuildGeneralRow(buffer, sizeof(buffer), false, "MO_FIRST_PERSON", "", preview);
                if (!built)
                    return originalParser(parser, path, extension, type, result);
                if (previewNavigation)
                    std::call_once(navigationLabels, []()
                    {
                        addNativeLabel("bi_settings_label", "Betterment Improvements");
                        addNativeLabel("bi_general_entry_label", "Betterment Improvements");
                        addNativeLabel("bi_general_entry_description",
                            "Open ~COLOR_RED~Betterment Improvements~s~ to adjust mod settings such as the FPS counter.");
                        addNativeLabel("bi_navigation_test_body", "Native menu navigation test. Select Back or OK to return to General.");
                        if (previewPage)
                        {
                            addNativeLabel("bi_fps_counter", "FPS Counter");
                            addNativeLabel("bi_option_off", "Off");
                            addNativeLabel("bi_option_on", "On");
                        }
                    });
            }
            catch (const std::bad_alloc&)
            {
                Logger::Log("[WARNING] GeneralSettings: could not allocate the preview buffer; using archive.");
                return originalParser(parser, path, extension, type, result);
            }
        }

        return ParseMemoryResource(parser, path, extension, type, result, preview.empty() ? buffer : preview.data(),
            static_cast<int>(preview.empty() ? sizeof(buffer) : preview.size()), false);
    }

    std::uint8_t* AllocateNearParser(std::uint8_t* address)
    {
        SYSTEM_INFO system = {};
        GetSystemInfo(&system);
        const auto granularity = static_cast<std::uintptr_t>(system.dwAllocationGranularity);
        if (!granularity)
            return nullptr;
        const auto origin = reinterpret_cast<std::uintptr_t>(address) & ~(granularity - 1);
        for (std::uintptr_t distance = granularity; distance < 0x40000000; distance += granularity)
        {
            const std::uintptr_t candidates[] = { origin + distance, origin - distance };
            for (auto candidate : candidates)
            {
                MEMORY_BASIC_INFORMATION region = {};
                if (VirtualQuery(reinterpret_cast<void*>(candidate), &region, sizeof(region)) != sizeof(region) ||
                    region.State != MEM_FREE)
                    continue;
                auto* page = static_cast<std::uint8_t*>(VirtualAlloc(reinterpret_cast<void*>(candidate),
                    system.dwPageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
                if (page)
                    return page;
            }
        }
        return nullptr;
    }

    void WriteJump(std::uint8_t* code, const void* destination)
    {
        const std::uint8_t opcode[] = { 0xFF, 0x25, 0, 0, 0, 0 };
        std::memcpy(code, opcode, sizeof(opcode));
        std::memcpy(code + sizeof(opcode), &destination, sizeof(destination));
    }

    using FlowUpdate = std::uint8_t (*)(void*, float, void**, void*);
    constexpr std::size_t flowUpdateOffset = 0x2C87A28;

    std::uint8_t UpdateSettingsFlow(void* context, float elapsed, void** transition, void* manager)
    {
        const auto original = reinterpret_cast<FlowUpdate>(gameImage + flowUpdateOffset);
        const auto* flow = static_cast<const std::uint8_t*>(context) - 0x118;
        std::uint32_t flowId = 0;
        std::memcpy(&flowId, flow + 0x18, sizeof(flowId));
        if (flowId == 0x13E853F0)
            Main::GeneralSettings::UpdatePagePreview();
        return original(context, elapsed, transition, manager);
    }

    bool InstallPreviewFlowUpdate(std::uint8_t* image)
    {
        constexpr std::size_t callOffset = 0x2C8B8E0;
        constexpr std::uint8_t originalCall[] = { 0xE8, 0x43, 0xC1, 0xFF, 0xFF, 0x40, 0x8A, 0xE8 };
        constexpr std::uint8_t originalUpdate[] = { 0x48, 0x8B, 0xC4, 0x48, 0x89, 0x58, 0x10, 0x4C, 0x89, 0x40, 0x18 };
        if (!MatchesGameBytes(image, callOffset, originalCall) || !MatchesGameBytes(image, flowUpdateOffset, originalUpdate))
            return false;

        auto* site = image + callOffset;
        auto* relay = AllocateNearParser(site);
        if (!relay)
            return false;
        WriteJump(relay, reinterpret_cast<const void*>(&UpdateSettingsFlow));
        DWORD protection = 0;
        if (!VirtualProtect(relay, 14, PAGE_EXECUTE_READ, &protection) ||
            !FlushInstructionCache(GetCurrentProcess(), relay, 14) ||
            !VirtualProtect(site, sizeof(LONG64), PAGE_EXECUTE_READWRITE, &protection))
        {
            VirtualFree(relay, 0, MEM_RELEASE);
            return false;
        }

        LONG64 expected = 0;
        std::memcpy(&expected, originalCall, sizeof(expected));
        LONG64 replacement = expected;
        const auto displacement = static_cast<std::int32_t>(reinterpret_cast<std::intptr_t>(relay) -
            reinterpret_cast<std::intptr_t>(site + 5));
        std::memcpy(reinterpret_cast<std::uint8_t*>(&replacement) + 1, &displacement, sizeof(displacement));
        const bool installed = InterlockedCompareExchange64(reinterpret_cast<volatile LONG64*>(site),
            replacement, expected) == expected;
        if (installed)
            FlushInstructionCache(GetCurrentProcess(), site, sizeof(replacement));
        else
            VirtualFree(relay, 0, MEM_RELEASE);
        DWORD ignored = 0;
        VirtualProtect(site, sizeof(replacement), protection, &ignored);
        return installed;
    }

    using FlowConstructor = void* (*)(void*);
    std::atomic<FlowConstructor> originalFlowConstructor{ nullptr };
    std::atomic<unsigned> flowTraceCount{ 0 };

    void* TraceFlowConstruction(void* flow)
    {
        const auto original = originalFlowConstructor.load(std::memory_order_acquire);
        if (flowTraceCount.fetch_add(1, std::memory_order_relaxed) < 16)
        {
            void* frames[12] = {};
            const auto count = CaptureStackBackTrace(1, 12, frames, nullptr);
            char message[256] = "GeneralSettings: streamed flow constructor callers";
            std::size_t used = std::strlen(message);
            const auto base = reinterpret_cast<std::uintptr_t>(gameImage);
            for (unsigned index = 0; index < count; ++index)
            {
                const auto frame = reinterpret_cast<std::uintptr_t>(frames[index]);
                if (frame < base || frame - base >= 0x7397600)
                    continue;
                const int written = std::snprintf(message + used, sizeof(message) - used, " +0x%llX",
                    static_cast<unsigned long long>(frame - base));
                if (written <= 0 || static_cast<std::size_t>(written) >= sizeof(message) - used)
                    break;
                used += static_cast<std::size_t>(written);
            }
            Logger::Debug(message);
        }
        return original(flow);
    }

    bool InstallFlowConstructorTrace(std::uint8_t* image)
    {
        constexpr std::size_t patchOffset = 0x2C5DD40;
        constexpr std::uint8_t expected[] = {
            0x5B, 0xC3, 0xCC, 0xA0, 0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x57, 0x48
        };
        if (!MatchesGameBytes(image, patchOffset, expected))
            return false;
        auto* aligned = image + patchOffset;
        auto* entry = aligned + 4;
        auto* relay = AllocateNearParser(entry);
        if (!relay)
            return false;
        auto* trampoline = relay + 32;
        WriteJump(relay, reinterpret_cast<const void*>(&TraceFlowConstruction));
        std::memcpy(trampoline, entry, 5);
        WriteJump(trampoline + 5, entry + 5);
        DWORD protection = 0;
        if (!VirtualProtect(relay, 64, PAGE_EXECUTE_READ, &protection) ||
            !VirtualProtect(aligned, 16, PAGE_EXECUTE_READWRITE, &protection))
        {
            VirtualFree(relay, 0, MEM_RELEASE);
            return false;
        }
        FlushInstructionCache(GetCurrentProcess(), relay, 64);
        HMODULE pinned = nullptr;
        bool installed = false;
        if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
            reinterpret_cast<LPCWSTR>(&TraceFlowConstruction), &pinned))
        {
            alignas(16) LONG64 before[2] = {};
            alignas(16) LONG64 after[2] = {};
            std::memcpy(before, expected, sizeof(before));
            std::memcpy(after, expected, sizeof(after));
            auto* bytes = reinterpret_cast<std::uint8_t*>(after);
            bytes[4] = 0xE9;
            const auto displacement = static_cast<std::int32_t>(
                reinterpret_cast<std::intptr_t>(relay) - reinterpret_cast<std::intptr_t>(entry + 5));
            std::memcpy(bytes + 5, &displacement, sizeof(displacement));
            gameImage = image;
            originalFlowConstructor.store(reinterpret_cast<FlowConstructor>(trampoline), std::memory_order_release);
            installed = _InterlockedCompareExchange128(reinterpret_cast<volatile LONG64*>(aligned),
                after[1], after[0], before) != 0;
            if (installed)
                FlushInstructionCache(GetCurrentProcess(), aligned, 16);
        }
        DWORD ignored = 0;
        VirtualProtect(aligned, 16, protection, &ignored);
        if (!installed)
            VirtualFree(relay, 0, MEM_RELEASE);
        return installed;
    }

    using StreamParser = bool (*)(void*, void*, void**, void**);
    std::atomic<StreamParser> originalStreamParser{ nullptr };
    constexpr std::size_t streamParserOffset = 0x25D4390;

    __declspec(noinline) bool ParseSettingsStream(void* context, void* stream, void** type, void** result)
    {
        const auto original = originalStreamParser.load(std::memory_order_acquire);
        if (inspectStreamOnly && _ReturnAddress() == gameImage + 0x2BAA70A && stream && result)
        {
            const auto getSize = reinterpret_cast<int (*)(void*)>(gameImage + 0x25B4270);
            const int length = getSize(stream);
            std::uint64_t streamBase = 0;
            std::uint32_t bufferedPosition = 0;
            const auto* streamBytes = static_cast<const std::uint8_t*>(stream);
            ReadGameMemory(streamBytes + 0x18, &streamBase, sizeof(streamBase));
            ReadGameMemory(streamBytes + 0x20, &bufferedPosition, sizeof(bufferedPosition));
            void* registeredType = nullptr;
            ReadGameMemory(gameImage + 0x3CED618, &registeredType, sizeof(registeredType));
            const bool typeMatched = type && *type == registeredType;
            const bool parsed = original(context, stream, type, result);
            const auto* object = parsed ? static_cast<const std::uint8_t*>(*result) : nullptr;
            const void* vtable = nullptr;
            std::uint32_t id = 0;
            if (object && ReadGameMemory(object, &vtable, sizeof(vtable)) && vtable == gameImage + 0x367EF90 &&
                ReadGameMemory(object + 0x18, &id, sizeof(id)) && id == 0x13E853F0)
            {
                char message[200] = {};
                std::snprintf(message, sizeof(message),
                    "GeneralSettings: streamed Settings flow bytes=%d cursor=%llu typeMatch=%d.",
                    length, static_cast<unsigned long long>(streamBase + bufferedPosition), typeMatched);
                Logger::Log(message);
            }
            return parsed;
        }
        if (_ReturnAddress() != gameImage + 0x2BAA70A || !stream || !type || !result || *result)
            return original(context, stream, type, result);

        const auto* streamBytes = static_cast<const std::uint8_t*>(stream);
        std::uint64_t streamBase = 0;
        std::uint32_t bufferedPosition = 0;
        if (!ReadGameMemory(streamBytes + 0x18, &streamBase, sizeof(streamBase)) ||
            !ReadGameMemory(streamBytes + 0x20, &bufferedPosition, sizeof(bufferedPosition)) ||
            streamBase != 0 || bufferedPosition != 0)
            return original(context, stream, type, result);

        const auto manager = reinterpret_cast<void* (*)()>(gameImage + 0x25AE790);
        const auto open = reinterpret_cast<void* (*)(void*, const char*, const char*, unsigned, bool)>(gameImage + 0x25B147C);
        const auto size = reinterpret_cast<int (*)(void*)>(gameImage + 0x25B4270);
        const auto read = reinterpret_cast<int (*)(void*, void*, int)>(gameImage + 0x25B324C);
        const auto seek = reinterpret_cast<int (*)(void*, int)>(gameImage + 0x25B3D48);
        const auto close = reinterpret_cast<void (*)(void*)>(gameImage + 0x25AB9C4);
        const int streamSize = size(stream);
        const bool candidateScene = previewPage && streamSize == static_cast<int>(previewSceneStockSize);
        const bool candidateButton = previewPage && streamSize == static_cast<int>(stockButtonSize);
        if (!candidateScene && !candidateButton && streamSize != static_cast<int>(settingsFlowSize))
            return original(context, stream, type, result);

        std::uint8_t stock[settingsFlowSize] = {};
        static_assert(previewSceneStockSize < sizeof(stock) && stockButtonSize < sizeof(stock));
        const int readBytes = read(stream, stock, streamSize);
        if (seek(stream, 0) != 0)
        {
            Logger::Log("[WARNING] GeneralSettings: could not rewind the stock flow stream.");
            return false;
        }
        if (readBytes != streamSize)
            return original(context, stream, type, result);
        std::vector<std::uint8_t> patched;
        try
        {
            if (candidateScene)
            {
                if (ResourceFingerprint(stock, streamSize) != previewSceneStockFingerprint)
                    return original(context, stream, type, result);
                Logger::Debug("GeneralSettings: matched the registered native preview scene stream.");
                if (previewCatalog)
                    patched.assign(std::begin(catalogScene), std::end(catalogScene));
                else
                    patched.assign(std::begin(previewScene), std::end(previewScene));
            }
            else if (candidateButton)
            {
                if (ResourceFingerprint(stock, streamSize) != stockButtonFingerprint)
                    return original(context, stream, type, result);
                patched.assign(std::begin(coloredSettingsButton), std::end(coloredSettingsButton));
            }
            else if (!BuildNavigationFlow(stock, streamSize, patched))
                return original(context, stream, type, result);
        }
        catch (const std::bad_alloc&)
        {
            return original(context, stream, type, result);
        }
        char uri[128] = {};
        const int written = std::snprintf(uri, sizeof(uri), "memory:$%p,%d,0:%s",
            static_cast<void*>(patched.data()), static_cast<int>(patched.size()),
            candidateScene ? "gamepad_map.ymt" : candidateButton ? "settings_button_item.ymt" : "settings_group_flow.ymt");
        auto* files = manager();
        auto* replacement = files && written > 0 && written < static_cast<int>(sizeof(uri)) ?
            open(files, uri, "", 0, true) : nullptr;
        if (!replacement)
            return original(context, stream, type, result);

        void* previewType = *type;
        void* previewResult = nullptr;
        const bool parsed = original(context, replacement, &previewType, &previewResult);
        close(replacement);
        if (parsed && previewResult)
        {
            *type = previewType;
            *result = previewResult;
            if (candidateScene)
            {
                if (!previewSceneLoaded.exchange(true, std::memory_order_release))
                    Logger::Log("[SUCCESS] GeneralSettings: Betterment preview scene loaded from memory.");
            }
            else if (candidateButton)
                Logger::Debug("GeneralSettings: native Settings button color loaded from memory.");
            else if (!flowLoaded.exchange(true, std::memory_order_relaxed))
                Logger::Log("[SUCCESS] GeneralSettings: native navigation parsed through the streaming loader.");
            return true;
        }
        if (previewResult)
        {
            *result = previewResult;
            return false;
        }
        Logger::Log("[WARNING] GeneralSettings: streamed navigation was rejected; using stock flow.");
        return original(context, stream, type, result);
    }

    bool InstallStreamParser(std::uint8_t* image)
    {
        constexpr std::uint8_t parserBytes[] = { 0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10 };
        constexpr std::uint8_t parserCall[] = { 0xE8, 0x86, 0x9C, 0xA2, 0xFF };
        constexpr std::uint8_t seekBytes[] = { 0x48, 0x89, 0x5C, 0x24, 0x08, 0x57, 0x48, 0x83, 0xEC, 0x20 };
        if (!MatchesGameBytes(image, streamParserOffset, parserBytes) ||
            !MatchesGameBytes(image, 0x2BAA705, parserCall) || !MatchesGameBytes(image, 0x25B3D48, seekBytes))
            return false;
        auto* entry = image + streamParserOffset;
        auto* relay = AllocateNearParser(entry);
        if (!relay)
            return false;
        auto* trampoline = relay + 32;
        WriteJump(relay, reinterpret_cast<const void*>(&ParseSettingsStream));
        std::memcpy(trampoline, parserBytes, 5);
        WriteJump(trampoline + 5, entry + 5);
        DWORD protection = 0;
        if (!VirtualProtect(relay, 64, PAGE_EXECUTE_READ, &protection) ||
            !VirtualProtect(entry, sizeof(LONG64), PAGE_EXECUTE_READWRITE, &protection))
        {
            VirtualFree(relay, 0, MEM_RELEASE);
            return false;
        }
        FlushInstructionCache(GetCurrentProcess(), relay, 64);
        std::uint8_t patch[sizeof(LONG64)] = {};
        std::memcpy(patch, parserBytes, sizeof(patch));
        patch[0] = 0xE9;
        const auto displacement = static_cast<std::int32_t>(
            reinterpret_cast<std::intptr_t>(relay) - reinterpret_cast<std::intptr_t>(entry + 5));
        std::memcpy(patch + 1, &displacement, sizeof(displacement));
        LONG64 before = 0;
        LONG64 after = 0;
        std::memcpy(&before, parserBytes, sizeof(before));
        std::memcpy(&after, patch, sizeof(after));
        originalStreamParser.store(reinterpret_cast<StreamParser>(trampoline), std::memory_order_release);
        const bool installed = InterlockedCompareExchange64(reinterpret_cast<volatile LONG64*>(entry),
            after, before) == before;
        if (installed)
            FlushInstructionCache(GetCurrentProcess(), entry, sizeof(patch));
        DWORD ignored = 0;
        VirtualProtect(entry, sizeof(LONG64), protection, &ignored);
        if (!installed)
            VirtualFree(relay, 0, MEM_RELEASE);
        return installed;
    }

    bool InstallPassThrough(std::uint8_t* image)
    {
        constexpr std::uint8_t groupParseCall[] = { 0xE8, 0x67, 0x21, 0x97, 0xFF };
        constexpr std::uint8_t flowParseCall[] = { 0xE8, 0x26, 0xB7, 0x97, 0xFF };
        constexpr std::uint8_t managerEntry[] = { 0x65, 0x48, 0x8B, 0x0C, 0x25, 0x58, 0, 0, 0 };
        constexpr std::uint8_t openEntry[] = { 0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C, 0x24, 0x10 };
        constexpr std::uint8_t sizeEntry[] = { 0x48, 0x8B, 0x51, 0x08, 0x48, 0x8B, 0x09, 0x48, 0x8B, 0x01 };
        constexpr std::uint8_t readEntry[] = { 0x48, 0x8B, 0xC4, 0x48, 0x89, 0x58, 0x08, 0x48, 0x89, 0x68, 0x10 };
        constexpr std::uint8_t closeEntry[] = { 0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x83, 0x79, 0x24, 0 };
        if (!MatchesGameBytes(image, parserOffset, parserEntry) ||
            !MatchesGameBytes(image, generalParseReturn - 5, groupParseCall) ||
            (previewNavigation && !MatchesGameBytes(image, flowParseReturn - 5, flowParseCall)) ||
            !MatchesGameBytes(image, 0x25AE790, managerEntry) || !MatchesGameBytes(image, 0x25B147C, openEntry) ||
            !MatchesGameBytes(image, 0x25B4270, sizeEntry) || !MatchesGameBytes(image, 0x25B324C, readEntry) ||
            !MatchesGameBytes(image, 0x25AB9C4, closeEntry))
            return false;

        auto* entry = image + parserOffset;
        auto* relay = AllocateNearParser(entry);
        if (!relay)
            return false;

        constexpr std::size_t copiedBytes = 9;
        auto* trampoline = relay + 32;
        WriteJump(relay, reinterpret_cast<const void*>(&ParseGeneralFromMemory));
        std::memcpy(trampoline, parserEntry, copiedBytes);
        WriteJump(trampoline + copiedBytes, entry + copiedBytes);
        DWORD protection = 0;
        if (!VirtualProtect(relay, 64, PAGE_EXECUTE_READ, &protection))
        {
            VirtualFree(relay, 0, MEM_RELEASE);
            return false;
        }
        FlushInstructionCache(GetCurrentProcess(), relay, 64);

        if (!VirtualProtect(entry, sizeof(LONG64), PAGE_EXECUTE_READWRITE, &protection))
        {
            VirtualFree(relay, 0, MEM_RELEASE);
            return false;
        }
        HMODULE pinned = nullptr;
        const bool pinOk = GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
            reinterpret_cast<LPCWSTR>(&ParseGeneralFromMemory), &pinned) != FALSE;
        bool installed = false;
        if (pinOk)
        {
            std::uint8_t patch[sizeof(LONG64)] = {};
            std::memcpy(patch, parserEntry, sizeof(patch));
            patch[0] = 0xE9;
            const auto displacement = static_cast<std::int32_t>(
                reinterpret_cast<std::intptr_t>(relay) - reinterpret_cast<std::intptr_t>(entry + 5));
            std::memcpy(patch + 1, &displacement, sizeof(displacement));
            LONG64 expected = 0;
            LONG64 replacement = 0;
            std::memcpy(&expected, parserEntry, sizeof(expected));
            std::memcpy(&replacement, patch, sizeof(replacement));
            gameImage = image;
            originalParser = reinterpret_cast<ParseResource>(trampoline);
            passThroughInstalled.store(true, std::memory_order_release);
            installed = InterlockedCompareExchange64(reinterpret_cast<volatile LONG64*>(entry),
                replacement, expected) == expected;
            if (installed)
                FlushInstructionCache(GetCurrentProcess(), entry, sizeof(patch));
            else
                passThroughInstalled.store(false, std::memory_order_release);
        }
        DWORD ignored = 0;
        VirtualProtect(entry, sizeof(LONG64), protection, &ignored);
        if (!installed)
            VirtualFree(relay, 0, MEM_RELEASE);
        return installed;
    }
}

namespace Main::GeneralSettings
{
    bool MakeGeneralPrototype(const std::uint8_t* stock, std::size_t size,
        bool defaultValue, std::vector<std::uint8_t>& output)
    {
        return BuildGeneralRow(stock, size, defaultValue, "BI_DISABLE_FIRST_PERSON_AUTO_RUN",
            "BI_DISABLE_FIRST_PERSON_AUTO_RUN_DESC", output);
    }

    bool BuildNativeDocuments(const std::uint8_t* stock, std::size_t size, const std::wstring& iniPath,
        NativeDocuments& output)
    {
        const auto options = ConfigMenu::ReadNativeOptions(iniPath);
        NativeDocuments next;
        if (options.empty() || !BuildGeneralEntry(stock, size, next.general))
            return false;
        BuildBettermentDocument(options, next.betterment, next.labels);
        output = std::move(next);
        return true;
    }

    void InitializePassThroughTest(const wchar_t* ini)
    {
        const auto mode = ini ? GetPrivateProfileIntW(L"Diagnostics", L"NativeGeneralSettingsPassThrough", 0, ini) : 0;
        if (mode == 4)
        {
            auto* image = GetSupportedImage();
            Logger::Log(image && InstallFlowConstructorTrace(image) ?
                "[INFO] GeneralSettings: streamed flow constructor trace armed." :
                "[WARNING] GeneralSettings: could not arm the streamed flow constructor trace.");
            return;
        }
        if (mode == 5)
        {
            HMODULE pinned = nullptr;
            auto* image = GetSupportedImage();
            inspectStreamOnly = true;
            gameImage = image;
            const bool armed = image && GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                GET_MODULE_HANDLE_EX_FLAG_PIN, reinterpret_cast<LPCWSTR>(&ParseSettingsStream), &pinned) &&
                InstallStreamParser(image);
            Logger::Log(armed ? "[INFO] GeneralSettings: streamed Settings resource trace armed." :
                "[WARNING] GeneralSettings: streamed Settings resource trace could not be armed.");
            return;
        }
        if ((mode < 1 || mode > 3) && mode != 6 && mode != 7)
            return;
        previewRow = mode == 2;
        previewCatalog = mode == 7;
        previewPage = mode == 6 || previewCatalog;
        previewNavigation = mode == 3 || previewPage;
        if (previewPage)
            previewIniPath = ini;
        if (previewNavigation)
        {
            const auto scriptHook = GetModuleHandleW(L"ScriptHookRDR2.dll");
            if (scriptHook)
                addNativeLabel = reinterpret_cast<AddNativeLabel>(GetProcAddress(scriptHook, "?addCustomLabel@@YAXPEBD0@Z"));
            if (!addNativeLabel)
            {
                previewPage = false;
                Logger::Log("[WARNING] GeneralSettings: ScriptHook label registration is unavailable.");
                return;
            }
        }

        auto* image = GetSupportedImage();
        if (previewPage && (!image || !VerifyUiCommands(image) || (previewCatalog && !VerifyCatalogCommands(image))))
        {
            previewPage = false;
            Logger::Log("[WARNING] GeneralSettings: game UI commands differ from the supported build.");
            return;
        }
        if (previewPage)
            ConfigMenu::PrepareNativeOptions(previewIniPath);
        if (!image || !InstallPassThrough(image))
        {
            previewPage = false;
            Logger::Log("[WARNING] GeneralSettings: could not arm the native pass-through test.");
            return;
        }
        if (previewNavigation && !InstallStreamParser(image))
        {
            previewPage = false;
            Logger::Log("[WARNING] GeneralSettings: streamed navigation hook could not be installed.");
        }
        if (previewPage)
        {
            if (InstallPreviewFlowUpdate(image))
                Logger::Log("[INFO] GeneralSettings: native Settings flow update installed.");
            else
            {
                previewPage = false;
                Logger::Log("[WARNING] GeneralSettings: native Settings flow update did not install.");
            }
        }
        Logger::Log(previewNavigation ? "[INFO] GeneralSettings: Key Mapping-style native navigation test armed." :
            previewRow ? "[INFO] GeneralSettings: native row preview armed." :
            "[INFO] GeneralSettings: native pass-through test armed.");
    }

    void UpdatePagePreview()
    {
        if (!previewPage.load(std::memory_order_acquire) || !previewSceneLoaded.load(std::memory_order_acquire))
            return;
        if (previewCatalog)
        {
            UpdateNativeCatalog();
            return;
        }

        static ConfigMenu::NativeOption fpsOption{};
        static std::uint32_t bindingRow = 0;
        static int lastValue = 0;
        static const char* lastBindingFailure = nullptr;
        const auto reportFailure = [](const char* failure)
        {
            if (lastBindingFailure != failure)
            {
                Logger::Log(failure);
                lastBindingFailure = failure;
            }
        };
        using namespace UiCommands;
        const auto address = [](const char* text)
        {
            return reinterpret_cast<std::uintptr_t>(text);
        };

        if (!bindingRow || !CallUiCommand(validEntry, bindingRow))
        {
            static ULONGLONG retryAfter = 0;
            const auto now = GetTickCount64();
            if (now < retryAfter)
                return;
            retryAfter = now + 1000;
            const auto options = ConfigMenu::ReadNativeOptions(previewIniPath);
            const auto found = std::find_if(options.begin(), options.end(), [](const auto& option)
            {
                return option.section.empty() && option.key == L"FPSCounter";
            });
            if (found == options.end())
            {
                reportFailure("[WARNING] GeneralSettings: FPS Counter is missing from the settings catalog.");
                return;
            }
            const auto root = CallUiCommand(createRoot, address(""), address("BettermentSettingsPreview"));
            if (!root)
            {
                reportFailure("[WARNING] GeneralSettings: could not create the BettermentSettingsPreview data store.");
                return;
            }
            const auto row = CallUiCommand(createContainer, root, address("fps"));
            lastValue = found->value != 0.0f;
            const auto choices = row ? CallUiCommand(createHashArray, row, address("options")) : 0;
            if (choices)
            {
                for (const auto* label : { "bi_option_off", "bi_option_on" })
                {
                    const auto hash = CallUiCommand(hashLabel, address(label));
                    CallUiCommand(appendHash, choices, hash, -1);
                }
            }
            const auto count = choices ? CallUiCommand(arraySize, choices) : 0;
            const bool created = row && CallUiCommand(createInt, row, address("value"), lastValue) &&
                CallUiCommand(createString, row, address("prompt"), address("")) &&
                CallUiCommand(createBool, row, address("enabled"), 1) &&
                CallUiCommand(createBool, row, address("visible"), 1);
            if (!created || count != 2)
            {
                reportFailure(!row ? "[WARNING] GeneralSettings: could not create the fps data store." :
                    count != 2 ? "[WARNING] GeneralSettings: the FPS options array does not contain two entries." :
                    "[WARNING] GeneralSettings: could not create the FPS row properties.");
                CallUiCommand(removeEntry, root);
                return;
            }
            fpsOption = *found;
            bindingRow = row;
            lastBindingFailure = nullptr;
            Logger::Log(lastValue ? "[SUCCESS] GeneralSettings: FPS Counter preview binding is ready (Off/On, initial On)." :
                "[SUCCESS] GeneralSettings: FPS Counter preview binding is ready (Off/On, initial Off).");
        }
        static bool labelsChecked = false;
        if (!labelsChecked)
        {
            const bool offExists = CallUiCommand(labelExists, address("bi_option_off")) != 0;
            const bool onExists = CallUiCommand(labelExists, address("bi_option_on")) != 0;
            Logger::Log(offExists && onExists ? "[SUCCESS] GeneralSettings: FPS Off and On labels resolved." :
                "[WARNING] GeneralSettings: the game text lookup did not resolve both FPS labels.");
            labelsChecked = true;
        }

        const auto value = CallUiCommand(readInt, bindingRow, address("value"));
        const int backendValue = ConfigMenu::IsFpsCounterEnabled();
        if (value == static_cast<unsigned>(lastValue) && backendValue != lastValue)
        {
            CallUiCommand(writeInt, bindingRow, address("value"), backendValue);
            lastValue = backendValue;
        }
        else if (value <= 1 && value != static_cast<unsigned>(lastValue) &&
            ConfigMenu::SetNativeOption(fpsOption, static_cast<float>(value)))
        {
            lastValue = static_cast<int>(value);
            Logger::Log(value ? "[SUCCESS] GeneralSettings: native FPS Counter switched on." :
                "[SUCCESS] GeneralSettings: native FPS Counter switched off.");
        }
    }

    void VerifyLoadedGame()
    {
        if (!Logger::IsDebugEnabled())
            return;

        if (passThroughInstalled.load(std::memory_order_acquire))
        {
            if (confirmedLoads.load(std::memory_order_relaxed) == 0)
                Logger::Debug("GeneralSettings: no memory-backed General load observed by ScriptMain startup.");
            return;
        }

        constexpr std::uint8_t loadGroupCall[] = { 0xE8, 0xBD, 0x77, 0xA3, 0x02 };
        constexpr std::uint8_t registerGroupCall[] = { 0xE8, 0x5D, 0xFE, 0xFF, 0xFF };
        constexpr std::uint8_t parseResourceCall[] = { 0xE8, 0x67, 0x21, 0x97, 0xFF };
        constexpr std::uint32_t memoryResourceFlag = 1u << 22;
        const auto* image = GetSupportedImage();
        if (!image)
        {
            Logger::Debug("GeneralSettings: verification skipped, unsupported RDR2 image.");
            return;
        }

        if (!MatchesGameBytes(image, 0x22AC9E, loadGroupCall) ||
            !MatchesGameBytes(image, 0x2C62536, registerGroupCall) ||
            !MatchesGameBytes(image, 0x2C6240C, parseResourceCall) ||
            !MatchesGameBytes(image, parserOffset, parserEntry))
        {
            Logger::Debug("GeneralSettings: verification failed, settings loader bytes differ or are unreadable.");
            return;
        }

        std::uint32_t parserFlags = 0;
        if (!ReadGameMemory(image + 0x3C6A3AC, &parserFlags, sizeof(parserFlags)) ||
            (parserFlags & memoryResourceFlag) == 0)
        {
            Logger::Debug("GeneralSettings: verification failed, parser memory resource flag is unavailable.");
            return;
        }

        Logger::Debug("GeneralSettings: verified the native settings loader and memory resource flag.");
    }
}
