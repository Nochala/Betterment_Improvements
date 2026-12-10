    using CatalogOption = Main::ConfigMenu::NativeOption;
    using CatalogType = CatalogOption::Type;

    constexpr std::size_t catalogRows = 12;
    constexpr std::size_t catalogSlots = catalogRows + 3;
    constexpr std::size_t noCatalogIndex = static_cast<std::size_t>(-1);
    constexpr UiCommand clearCatalogOptions{ 0xF600AC,
        { 0x48, 0x8B, 0x41, 0x10, 0x8B, 0x08, 0xE9, 0x49, 0x58, 0x00, 0x00, 0xCC, 0x40, 0x53, 0x48, 0x83 } };
    constexpr UiCommand writeCatalogBool{ 0xF60444,
        { 0x48, 0x8B, 0x41, 0x10, 0x83, 0x78, 0x10, 0x00, 0x48, 0x8B, 0x50, 0x08, 0x8B, 0x08, 0x41, 0x0F } };
    constexpr UiCommand writeCatalogString{ 0xF60560,
        { 0x48, 0x8B, 0x41, 0x10, 0x4C, 0x8B, 0x40, 0x10, 0x48, 0x8B, 0x50, 0x08, 0x8B, 0x08, 0xE9, 0x65 } };
    constexpr UiCommand catalogEventPending{ 0x106C0B8,
        { 0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0x41, 0x10, 0x48, 0x8B, 0xD9, 0x48, 0x8B, 0x0D } };
    constexpr UiCommand peekCatalogEvent{ 0x106C0EC,
        { 0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0x51, 0x10, 0x48, 0x8B, 0xD9, 0x8B, 0x0A, 0x48 } };
    constexpr UiCommand popCatalogEvent{ 0x106C114,
        { 0x48, 0x83, 0xEC, 0x28, 0x48, 0x8B, 0x41, 0x10, 0x48, 0x8D, 0x54, 0x24, 0x30, 0x8B, 0x08, 0x89 } };

    bool VerifyCatalogCommands(const std::uint8_t* image)
    {
        const UiCommand* commands[] = { &clearCatalogOptions, &writeCatalogBool, &writeCatalogString,
            &catalogEventPending, &peekCatalogEvent, &popCatalogEvent };
        return std::all_of(std::begin(commands), std::end(commands), [image](const UiCommand* command)
        {
            return MatchesGameBytes(image, command->offset, command->entry);
        });
    }

    struct CatalogSection
    {
        std::string label;
        std::size_t parent;
        std::vector<std::size_t> sections;
        std::vector<std::size_t> options;
    };

    enum class CatalogRowKind { Empty, Section, Option, Parent, Previous, Next };

    struct CatalogRow
    {
        std::uint32_t binding = 0;
        std::uint32_t choices = 0;
        std::uint32_t event = 0;
        CatalogRowKind kind = CatalogRowKind::Empty;
        std::size_t index = noCatalogIndex;
        int lastValue = 0;
    };

    struct CatalogMenu
    {
        std::vector<CatalogOption> options;
        std::vector<CatalogSection> sections;
        CatalogRow rows[catalogSlots];
        std::vector<std::uint32_t> fractionalLabels;
        std::uint32_t root = 0;
        std::uint32_t eventChannel = 0;
        std::uint32_t off = 0;
        std::uint32_t on = 0;
        bool restartPending = false;
        std::size_t section = 0;
        std::size_t page = 0;
        std::size_t capturing = noCatalogIndex;
        ULONGLONG captureDeadline = 0;
        std::string status;
    };

    std::uintptr_t CatalogAddress(const char* text)
    {
        return reinterpret_cast<std::uintptr_t>(text);
    }

    std::string CatalogUtf8(const std::wstring& value)
    {
        if (value.empty())
            return {};
        const int length = WideCharToMultiByte(CP_UTF8, 0, value.data(), static_cast<int>(value.size()),
            nullptr, 0, nullptr, nullptr);
        if (length <= 0)
            return {};
        std::string text(length, '\0');
        WideCharToMultiByte(CP_UTF8, 0, value.data(), static_cast<int>(value.size()),
            text.data(), length, nullptr, nullptr);
        return text;
    }

    std::size_t FindCatalogSection(CatalogMenu& menu, std::size_t parent, const std::string& label)
    {
        auto& children = menu.sections[parent].sections;
        for (const auto index : children)
            if (menu.sections[index].label == label)
                return index;
        const auto index = menu.sections.size();
        children.push_back(index);
        menu.sections.push_back({ label, parent, {}, {} });
        return index;
    }

    void ReadCatalog(CatalogMenu& menu)
    {
        menu.options = Main::ConfigMenu::ReadNativeOptions(previewIniPath);
        menu.sections = { { "Betterment Improvements", noCatalogIndex, {}, {} } };
        for (std::size_t index = 0; index < menu.options.size(); ++index)
        {
            const auto& option = menu.options[index];
            std::size_t section = 0;
            if (!option.groupLabel.empty())
                section = FindCatalogSection(menu, section, option.groupLabel);
            if (!option.subgroup.empty())
                section = FindCatalogSection(menu, section, option.subgroup);
            if (!option.subheading.empty())
                section = FindCatalogSection(menu, section, option.subheading);
            menu.sections[section].options.push_back(index);
        }
        if (menu.section >= menu.sections.size())
        {
            menu.section = 0;
            menu.page = 0;
        }
    }

    bool CreateCatalogBindings(CatalogMenu& menu)
    {
        using namespace UiCommands;
        menu.root = CallUiCommand(createRoot, CatalogAddress(""), CatalogAddress("BettermentSettingsCatalog"));
        if (!menu.root)
            return false;
        const auto createText = [](std::uint32_t row, const char* name)
        {
            return CallUiCommand(createString, row, CatalogAddress(name), CatalogAddress(""));
        };
        const auto createFlag = [](std::uint32_t row, const char* name)
        {
            return CallUiCommand(createBool, row, CatalogAddress(name), 0);
        };
        const auto createNumber = [](std::uint32_t row, const char* name, int value)
        {
            return CallUiCommand(createInt, row, CatalogAddress(name), value);
        };
        bool ready = createText(menu.root, "section") && createText(menu.root, "details") &&
            createFlag(menu.root, "restartPending");
        for (std::size_t i = 0; ready && i < catalogSlots; ++i)
        {
            auto& row = menu.rows[i];
            const auto name = "row" + std::to_string(i);
            const auto event = "bi_catalog_action_" + std::to_string(i);
            row.event = CallUiCommand(hashLabel, CatalogAddress(event.c_str()));
            row.binding = CallUiCommand(createContainer, menu.root, CatalogAddress(name.c_str()));
            if (!row.binding)
            {
                ready = false;
                break;
            }
            row.choices = CallUiCommand(createHashArray, row.binding, CatalogAddress("options"));
            ready = row.choices && createNumber(row.binding, "value", 0) &&
                createNumber(row.binding, "minimum", 0) && createNumber(row.binding, "maximum", 1) &&
                createNumber(row.binding, "step", 1) && createText(row.binding, "label") &&
                createText(row.binding, "summary") && createText(row.binding, "prompt") &&
                createFlag(row.binding, "action") && createFlag(row.binding, "optionsVisible") &&
                createFlag(row.binding, "numberVisible") && createFlag(row.binding, "plainLabel") &&
                CallUiCommand(createBool, row.binding, CatalogAddress("enabled"), 1);
        }
        if (!ready)
        {
            CallUiCommand(removeEntry, menu.root);
            menu.root = 0;
            return false;
        }
        menu.eventChannel = CallUiCommand(hashLabel, CatalogAddress("BETTERMENT_SETTINGS"));
        menu.off = CallUiCommand(hashLabel, CatalogAddress("bi_option_off"));
        menu.on = CallUiCommand(hashLabel, CatalogAddress("bi_option_on"));
        return true;
    }

    void SetCatalogChoices(CatalogRow& row, const std::vector<std::uint32_t>& options)
    {
        CallUiCommand(clearCatalogOptions, row.choices);
        for (const auto hash : options)
            CallUiCommand(UiCommands::appendHash, row.choices, hash, -1);
    }

    bool FractionalCatalogOption(const CatalogOption& option)
    {
        return option.type == CatalogType::Slider && option.increment < 1.0f;
    }

    void SetCatalogRow(CatalogMenu& menu, std::size_t slot, CatalogRowKind kind,
        std::size_t index, const std::string& label)
    {
        using namespace UiCommands;
        auto& row = menu.rows[slot];
        const auto flag = [&](const char* key, bool value)
        {
            CallUiCommand(writeCatalogBool, row.binding, CatalogAddress(key), value);
        };
        const auto number = [&](const char* key, int value)
        {
            CallUiCommand(writeInt, row.binding, CatalogAddress(key), value);
        };
        const auto write = [&](const char* key, const std::string& value)
        {
            CallUiCommand(writeCatalogString, row.binding, CatalogAddress(key), CatalogAddress(value.c_str()));
        };
        row.kind = kind;
        row.index = index;
        if (kind == CatalogRowKind::Empty)
        {
            flag("action", false);
            flag("plainLabel", false);
            return;
        }
        const auto* option = kind == CatalogRowKind::Option ? &menu.options[index] : nullptr;
        const bool toggle = option && option->type == CatalogType::Toggle;
        const bool fractional = option && FractionalCatalogOption(*option);
        const bool numeric = option && option->type == CatalogType::Slider && !fractional;
        const bool action = !toggle && !numeric && !fractional && (!option || option->type != CatalogType::Text);
        flag("action", action);
        flag("plainLabel", !action);
        flag("optionsVisible", toggle || fractional);
        flag("numberVisible", numeric);
        write("label", label);
        write("summary", option ? CatalogUtf8(option->binding) : "");
        const std::string prompt = option ? option->description : "";
        write("prompt", option && option->restartRequired ?
            prompt + (prompt.empty() ? "" : " ") + "Requires a game restart." : prompt);
        if (toggle || fractional)
        {
            if (toggle)
                SetCatalogChoices(row, { menu.off, menu.on });
            else
            {
                if (menu.fractionalLabels.empty())
                {
                    const int count = static_cast<int>(std::lround((option->maximum - option->minimum) / option->increment));
                    for (int step = 0; step <= count; ++step)
                    {
                        const auto id = "bi_catalog_fraction_" + std::to_string(step);
                        char value[32]{};
                        std::snprintf(value, sizeof(value), "%.2f", option->minimum + step * option->increment);
                        addNativeLabel(id.c_str(), value);
                        menu.fractionalLabels.push_back(CallUiCommand(hashLabel, CatalogAddress(id.c_str())));
                    }
                }
                SetCatalogChoices(row, menu.fractionalLabels);
            }
            row.lastValue = toggle ? (option->value != 0.0f) :
                static_cast<int>(std::lround((option->value - option->minimum) / option->increment));
            number("value", row.lastValue);
        }
        if (numeric)
        {
            row.lastValue = static_cast<int>(std::lround(option->value));
            number("minimum", static_cast<int>(option->minimum));
            number("maximum", static_cast<int>(option->maximum));
            number("step", static_cast<int>(option->increment));
            number("value", row.lastValue);
        }
    }

    void DisplayCatalog(CatalogMenu& menu)
    {
        const auto& section = menu.sections[menu.section];
        const auto total = section.sections.size() + section.options.size();
        const auto pages = (std::max)(std::size_t{1}, (total + catalogRows - 1) / catalogRows);
        menu.page = (std::min)(menu.page, pages - 1);
        const auto sectionLabel = section.label + (pages > 1 ?
            " (" + std::to_string(menu.page + 1) + "/" + std::to_string(pages) + ")" : "");
        CallUiCommand(writeCatalogString, menu.root, CatalogAddress("section"), CatalogAddress(sectionLabel.c_str()));
        CallUiCommand(writeCatalogString, menu.root, CatalogAddress("details"), CatalogAddress(menu.status.c_str()));
        CallUiCommand(writeCatalogBool, menu.root, CatalogAddress("restartPending"), menu.restartPending && menu.section == 0);
        for (std::size_t i = 0; i < catalogRows; ++i)
        {
            const auto index = menu.page * catalogRows + i;
            if (index < section.sections.size())
            {
                const auto child = section.sections[index];
                SetCatalogRow(menu, i, CatalogRowKind::Section, child, menu.sections[child].label);
            }
            else if (index < total)
            {
                const auto option = section.options[index - section.sections.size()];
                SetCatalogRow(menu, i, CatalogRowKind::Option, option, menu.options[option].label);
            }
            else
                SetCatalogRow(menu, i, CatalogRowKind::Empty, noCatalogIndex, "");
        }
        SetCatalogRow(menu, catalogRows, menu.page ? CatalogRowKind::Previous : CatalogRowKind::Empty,
            noCatalogIndex, "Previous page");
        SetCatalogRow(menu, catalogRows + 1, menu.page + 1 < pages ? CatalogRowKind::Next : CatalogRowKind::Empty,
            noCatalogIndex, "Next page");
        SetCatalogRow(menu, catalogRows + 2, section.parent != noCatalogIndex ? CatalogRowKind::Parent : CatalogRowKind::Empty,
            section.parent, "Back to " + (section.parent == noCatalogIndex ? std::string{} : menu.sections[section.parent].label));
    }

    void RunCatalogRow(CatalogMenu& menu, const CatalogRow& row)
    {
        using namespace Main::ConfigMenu;
        switch (row.kind)
        {
        case CatalogRowKind::Section:
        case CatalogRowKind::Parent:
            menu.section = row.index;
            menu.page = 0;
            menu.status.clear();
            break;
        case CatalogRowKind::Previous:
            --menu.page;
            break;
        case CatalogRowKind::Next:
            ++menu.page;
            break;
        case CatalogRowKind::Option:
        {
            const auto& option = menu.options[row.index];
            if (option.type == CatalogType::KeyBinding || option.type == CatalogType::ModifierBinding)
            {
                menu.capturing = row.index;
                menu.captureDeadline = GetTickCount64() + 15000;
                BeginNativeBindingCapture();
                menu.status = "Press a key. Delete clears the binding. Backspace or Esc cancels.";
            }
            else if (option.type == CatalogType::RestoreDefaults || option.type == CatalogType::Save ||
                option.type == CatalogType::Reload)
            {
                bool restart = false;
                if (!RunNativeAction(option, restart))
                    menu.status = "Could not complete the action. Check the mod log.";
                else if (option.type == CatalogType::RestoreDefaults)
                    menu.status = "Defaults selected. Save Settings to .ini to keep them.";
                else if (option.type == CatalogType::Save)
                {
                    menu.restartPending = restart;
                    menu.status = restart ? "Settings saved. Select Restart to apply startup changes." : "Settings saved.";
                }
                else
                    menu.status = "Reload requested. Runtime changes will apply when gameplay resumes.";
                ReadCatalog(menu);
            }
            else
                return;
            break;
        }
        default:
            return;
        }
        DisplayCatalog(menu);
    }

    void UpdateNativeCatalog()
    {
        using namespace UiCommands;
        static CatalogMenu menu;
        if (!menu.root || !CallUiCommand(validEntry, menu.root))
        {
            static ULONGLONG retry = 0;
            const auto now = GetTickCount64();
            if (now < retry)
                return;
            retry = now + 1000;
            if (!CreateCatalogBindings(menu))
            {
                Logger::Debug("GeneralSettings: could not initialize native catalog bindings.");
                return;
            }
            ReadCatalog(menu);
            DisplayCatalog(menu);
            char message[160]{};
            std::snprintf(message, sizeof(message), "[SUCCESS] GeneralSettings: native catalog initialized with %zu settings and actions in %zu views.",
                menu.options.size(), menu.sections.size());
            Logger::Log(message);
        }

        if (menu.capturing != noCatalogIndex)
        {
            const auto key = Main::ConfigMenu::PollNativeBindingCapture();
            if (key || GetTickCount64() >= menu.captureDeadline)
            {
                Main::ConfigMenu::CancelNativeBindingCapture();
                if (key > 0 || key == -2)
                {
                    const bool updated = Main::ConfigMenu::SetNativeBinding(menu.options[menu.capturing], key == -2 ? 0 : key);
                    menu.status = updated ? "Binding updated." : "Could not update the binding.";
                    ReadCatalog(menu);
                }
                else
                    menu.status = "Binding capture canceled.";
                menu.capturing = noCatalogIndex;
                DisplayCatalog(menu);
            }
        }

        for (auto& row : menu.rows)
        {
            if (row.kind != CatalogRowKind::Option)
                continue;
            auto& option = menu.options[row.index];
            if (option.type != CatalogType::Toggle && option.type != CatalogType::Slider)
                continue;
            const auto index = static_cast<int>(CallUiCommand(readInt, row.binding, CatalogAddress("value")));
            if (index == row.lastValue)
                continue;
            const auto value = FractionalCatalogOption(option) ? option.minimum + index * option.increment :
                static_cast<float>(index);
            if (value >= option.minimum && value <= option.maximum && Main::ConfigMenu::SetNativeOption(option, value))
            {
                row.lastValue = index;
                option.value = value;
            }
            else
                CallUiCommand(writeInt, row.binding, CatalogAddress("value"), row.lastValue);
        }

        for (int i = 0; i < static_cast<int>(catalogSlots) && CallUiCommand(catalogEventPending, menu.eventChannel); ++i)
        {
            std::uint64_t event[12]{};
            if (!CallUiCommand(peekCatalogEvent, menu.eventChannel, reinterpret_cast<std::uintptr_t>(event)))
                break;
            CallUiCommand(popCatalogEvent, menu.eventChannel);
            const auto found = std::find_if(std::begin(menu.rows), std::end(menu.rows), [&](const CatalogRow& row)
            {
                return row.event == static_cast<std::uint32_t>(event[2]);
            });
            if (found != std::end(menu.rows) && menu.capturing == noCatalogIndex)
                RunCatalogRow(menu, *found);
        }
    }
