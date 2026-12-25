#include "Services.h"

#include <algorithm>
#include <shlwapi.h>

#include "Rad/MemoryPlus.h"
#include "Rad/WinError.h"

namespace
{
    constexpr struct { ServiceType type; LPCWSTR name; } TYPES[] = {
        { ServiceType::JENKINS,  L"jenkins" },
        { ServiceType::GITLAB,   L"gitlab" },
        { ServiceType::APPVEYOR, L"appveyor" },
        { ServiceType::GITHUB,   L"github" },
    };

    constexpr DWORD DEFAULT_DAYS = 90;

    void Check(LSTATUS status, const char* msg)
    {
        if (status != ERROR_SUCCESS)
            throw_win32_error(status, msg);
    }

    // An empty value is removed
    void SetString(HKEY hKey, LPCWSTR name, const std::wstring& value)
    {
        if (!value.empty())
            Check(RegSetValueEx(hKey, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()), static_cast<DWORD>((value.size() + 1) * sizeof(WCHAR))), "Write setting");
        else
        {
            const LSTATUS status = RegDeleteValue(hKey, name);
            if (status != ERROR_FILE_NOT_FOUND)
                Check(status, "Remove setting");
        }
    }

    bool IsSame(const Service& a, const Service& b)
    {
        return a.name == b.name && a.type == b.type && a.url == b.url
            && a.authorization == b.authorization && a.token == b.token && a.days == b.days;
    }

    const Service* Find(const std::vector<Service>& services, const std::wstring& key)
    {
        const auto it = std::find_if(services.begin(), services.end(), [&key](const Service& s) { return s.key == key; });
        return it != services.end() ? &*it : nullptr;
    }
}

std::wstring& GetToken(Service& s)
{
    return s.type == ServiceType::APPVEYOR ? s.authorization : s.token;
}

std::vector<Service> LoadServices()
{
    std::vector<Service> services;

    auto hKeyServices = MakeUniqueHandle<HKEY>(NULL, RegCloseKey);
    RegOpenKey(HKEY_CURRENT_USER, (std::wstring(REG_KEY) + L"\\Services").c_str(), OutPtr(hKeyServices));
    if (!hKeyServices)
        return services;

    WCHAR keyname[256];
    DWORD len;
    for (DWORD i = 0; len = ARRAYSIZE(keyname), RegEnumKeyEx(hKeyServices.get(), i, keyname, &len, nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS; ++i)
    {
        auto hKeyService = MakeUniqueHandle<HKEY>(NULL, RegCloseKey);
        RegOpenKey(hKeyServices.get(), keyname, OutPtr(hKeyService));
        if (!hKeyService)
            continue;

        Service s = {};
        s.key = keyname;
        s.name = RegGetString(hKeyService.get(), L"name", keyname);
        const std::wstring type = RegGetString(hKeyService.get(), L"type", L"");
        for (const auto& t : TYPES)
        {
            if (type == t.name)
                s.type = t.type;
        }
        s.url = RegGetString(hKeyService.get(), L"url", L"");
        s.authorization = RegGetString(hKeyService.get(), L"authorization", L"");
        s.token = RegGetString(hKeyService.get(), L"token", L"");
        s.days = RegGetDWORD(hKeyService.get(), L"days", DEFAULT_DAYS);
        services.push_back(s);
    }

    // So that 10 is after 2
    std::sort(services.begin(), services.end(), [](const Service& a, const Service& b) { return StrCmpLogicalW(a.key.c_str(), b.key.c_str()) < 0; });
    return services;
}

void SaveServices(const std::vector<Service>& original, const std::vector<Service>& services)
{
    auto hKeyServices = MakeUniqueHandle<HKEY>(NULL, RegCloseKey);
    Check(RegCreateKey(HKEY_CURRENT_USER, (std::wstring(REG_KEY) + L"\\Services").c_str(), OutPtr(hKeyServices)), "Open settings");

    // Keys start with a number, which sets the order
    int number = 0;
    for (const Service& s : LoadServices())
        number = (std::max)(number, _wtoi(s.key.c_str()));

    // Write before removing, so that a failure doesn't lose anything
    for (const Service& s : services)
    {
        const Service* const old = s.key.empty() ? nullptr : Find(original, s.key);
        if (old && IsSame(*old, s))
            continue;

        std::wstring key = s.key;
        if (key.empty())
        {
            key = std::to_wstring(++number) + L"." + s.name.substr(0, 100);
            std::replace(key.begin(), key.end(), L'\\', L'_');
        }

        auto hKeyService = MakeUniqueHandle<HKEY>(NULL, RegCloseKey);
        Check(RegCreateKey(hKeyServices.get(), key.c_str(), OutPtr(hKeyService)), "Create service");
        for (const auto& t : TYPES)
        {
            if (s.type == t.type)
                SetString(hKeyService.get(), L"type", t.name);
        }
        SetString(hKeyService.get(), L"name", s.name);
        SetString(hKeyService.get(), L"url", s.url);
        SetString(hKeyService.get(), L"authorization", s.authorization);
        SetString(hKeyService.get(), L"token", s.token);
        if (s.type == ServiceType::GITHUB)
        {
            const DWORD days = s.days;
            Check(RegSetValueEx(hKeyService.get(), L"days", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&days), sizeof(days)), "Write setting");
        }
    }

    for (const Service& s : original)
    {
        if (!Find(services, s.key))
            Check(RegDeleteTree(hKeyServices.get(), s.key.c_str()), "Remove service");
    }
}
