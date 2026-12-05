#include "Language.h"
#include "../../../Headers/Logger.h"
#include "natives.h"

#include <windows.h>
#include <shlwapi.h>
#include <xmllite.h>
#include <wrl/client.h>
#include <array>
#include <map>
#include <string_view>
#include <utility>

#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "xmllite.lib")

namespace
{
    using Catalog = std::map<std::string, std::string, std::less<>>;
    Catalog catalog;

    constexpr std::size_t maxLocaleLength = 63;

    bool IsLocale(std::wstring_view locale)
    {
        constexpr std::wstring_view letters = L"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ";
        constexpr std::wstring_view alphanumeric = L"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
        if (locale.size() > maxLocaleLength)
            return false;

        auto separator = locale.find(L'-');
        const auto language = locale.substr(0, separator);
        if (language.size() < 2 || language.size() > 8 ||
            language.find_first_not_of(letters) != std::wstring_view::npos)
            return false;
        if (separator == std::wstring_view::npos)
        {
            const std::wstring name(language);
            return _wcsicmp(name.c_str(), L"con") != 0 && _wcsicmp(name.c_str(), L"prn") != 0 &&
                _wcsicmp(name.c_str(), L"aux") != 0 && _wcsicmp(name.c_str(), L"nul") != 0 &&
                _wcsicmp(name.c_str(), L"example") != 0;
        }

        while (separator != std::wstring_view::npos)
        {
            locale.remove_prefix(separator + 1);
            separator = locale.find(L'-');
            const auto subtag = locale.substr(0, separator);
            if (subtag.empty() || subtag.size() > 8 ||
                subtag.find_first_not_of(alphanumeric) != std::wstring_view::npos)
                return false;
        }
        return true;
    }

    std::string Utf8(std::wstring_view value)
    {
        if (value.empty())
            return {};
        const auto length = static_cast<int>(value.size());
        const int size = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS,
            value.data(), length, nullptr, 0, nullptr, nullptr);
        if (size <= 0)
            return {};
        std::string result(size, '\0');
        if (!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS,
            value.data(), length, result.data(), size, nullptr, nullptr))
            return {};
        return result;
    }

    bool ReadAttribute(IXmlReader& reader, const wchar_t* name, std::wstring& result)
    {
        if (reader.MoveToAttributeByName(name, nullptr) != S_OK)
            return false;
        const wchar_t* value = nullptr;
        UINT length = 0;
        if (reader.GetValue(&value, &length) != S_OK)
            return false;
        result.assign(value, length);
        return reader.MoveToElement() == S_OK;
    }

    bool ReadCatalog(const std::wstring& path, const std::wstring& locale, Catalog& result)
    {
        Microsoft::WRL::ComPtr<IStream> input;
        if (FAILED(SHCreateStreamOnFileEx(path.c_str(), STGM_READ | STGM_SHARE_DENY_WRITE,
            FILE_ATTRIBUTE_NORMAL, FALSE, nullptr, input.GetAddressOf())))
            return false;

        STATSTG info = {};
        if (FAILED(input->Stat(&info, STATFLAG_NONAME)) || info.cbSize.QuadPart > 1024 * 1024)
            return false;
        Microsoft::WRL::ComPtr<IXmlReader> reader;
        if (FAILED(CreateXmlReader(__uuidof(IXmlReader), reinterpret_cast<void**>(reader.GetAddressOf()), nullptr)) ||
            FAILED(reader->SetProperty(XmlReaderProperty_DtdProcessing, DtdProcessing_Prohibit)) ||
            FAILED(reader->SetProperty(XmlReaderProperty_MaxElementDepth, 2)) ||
            FAILED(reader->SetInput(input.Get())))
            return false;

        Catalog entries;
        bool rootSeen = false;
        bool stringOpen = false;
        std::string key;
        std::wstring text;
        XmlNodeType type;
        HRESULT status;
        while ((status = reader->Read(&type)) == S_OK)
        {
            UINT depth = 0;
            if (FAILED(reader->GetDepth(&depth)))
                return false;
            if (type == XmlNodeType_Element)
            {
                const wchar_t* name = nullptr;
                std::wstring attribute;
                if (reader->GetQualifiedName(&name, nullptr) != S_OK || reader->IsEmptyElement())
                    return false;
                if (depth == 0 && !rootSeen && std::wstring_view(name) == L"Language")
                {
                    rootSeen = ReadAttribute(*reader.Get(), L"locale", attribute) &&
                        _wcsicmp(attribute.c_str(), locale.c_str()) == 0;
                    if (!rootSeen)
                        return false;
                }
                else if (depth == 1 && rootSeen && !stringOpen && std::wstring_view(name) == L"String")
                {
                    if (!ReadAttribute(*reader.Get(), L"key", attribute) || attribute.empty())
                        return false;
                    key = Utf8(attribute);
                    text.clear();
                    stringOpen = !key.empty();
                    if (!stringOpen)
                        return false;
                }
                else
                    return false;
            }
            else if (stringOpen && (type == XmlNodeType_Text || type == XmlNodeType_CDATA ||
                type == XmlNodeType_Whitespace))
            {
                const wchar_t* value = nullptr;
                UINT length = 0;
                if (reader->GetValue(&value, &length) != S_OK)
                    return false;
                text.append(value, length);
            }
            else if (type == XmlNodeType_EndElement && depth == 2 && stringOpen)
            {
                const auto value = Utf8(text);
                if (!value.empty() && !entries.emplace(key, value).second)
                    return false;
                stringOpen = false;
            }
            else if (type == XmlNodeType_Text || type == XmlNodeType_CDATA)
                return false;
        }
        if (status != S_FALSE || !rootSeen || stringOpen)
            return false;
        result = std::move(entries);
        return true;
    }
}

namespace Main::Language
{
    const char* GetCurrentLocale()
    {
        constexpr std::array<const char*, 13> locales = {
            "en-US", "fr-FR", "de-DE", "it-IT", "es-ES", "pt-BR", "pl-PL",
            "ru-RU", "ko-KR", "zh-TW", "ja-JP", "es-MX", "zh-CN"
        };

        const auto language = static_cast<unsigned int>(LANGUAGE::_GET_CURRENT_LANGUAGE_ID());
        return language < locales.size() ? locales[language] : "und";
    }

    void LoadCatalog(const std::wstring& iniPath)
    {
        catalog.clear();
        const auto separator = iniPath.find_last_of(L"\\/");
        if (separator == std::wstring::npos)
            return;
        const std::wstring directory = iniPath.substr(0, separator + 1) + L"Languages\\";
        const std::string gameLocale = GetCurrentLocale();
        std::wstring locale(gameLocale.begin(), gameLocale.end());
        wchar_t overrideLocale[maxLocaleLength + 2] = {};
        const DWORD overrideLength = GetPrivateProfileStringW(L"General", L"Language", L"auto", overrideLocale,
            static_cast<DWORD>(std::size(overrideLocale)), iniPath.c_str());
        if (_wcsicmp(overrideLocale, L"auto") != 0)
        {
            if (overrideLength <= maxLocaleLength && IsLocale(overrideLocale))
                locale = overrideLocale;
            else
                Logger::Log("[WARNING] Language: invalid locale override; using the game language.");
        }

        if (IsLocale(locale) && (ReadCatalog(directory + locale + L".xml", locale, catalog) ||
            (_wcsicmp(locale.c_str(), L"es-MX") == 0 &&
                ReadCatalog(directory + L"es-ES.xml", L"es-ES", catalog))))
        {
            Logger::Debug(("Language: loaded catalog for " + Utf8(locale) + ".").c_str());
        }
        else if (_wcsicmp(locale.c_str(), L"en-US") != 0 && _wcsicmp(locale.c_str(), L"und") != 0)
            Logger::Debug(("Language: catalog unavailable for " + Utf8(locale) + "; using English.").c_str());
    }

    const char* Translate(const char* key, const char* fallback)
    {
        const auto entry = catalog.find(key);
        return entry == catalog.end() ? fallback : entry->second.c_str();
    }
}
