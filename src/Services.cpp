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

    std::vector<Service>::iterator Find(std::vector<Service>& services, const std::wstring& key)
    {
        return std::find_if(services.begin(), services.end(), [&key](const Service& s) { return s.key == key; });
    }

    // Values that have not changed are left alone, as they may not have been readable
    void WriteService(HKEY hKeyServices, const Service& old, const Service& s)
    {
        auto hKey = MakeUniqueHandle<HKEY>(NULL, RegCloseKey);
        DWORD disposition = 0;
        Check(RegCreateKeyEx(hKeyServices, s.key.c_str(), 0, nullptr, 0, KEY_READ | KEY_WRITE, nullptr, OutPtr(hKey), &disposition), "Create service");
        const bool all = disposition == REG_CREATED_NEW_KEY || old.type != s.type;

        // Credentials first, so that they are never left with another type of service
        if (all || old.authorization != s.authorization)
            SetString(hKey.get(), L"authorization", s.authorization);
        if (all || old.token != s.token)
            SetString(hKey.get(), L"token", s.token);
        if (all || old.name != s.name)
            SetString(hKey.get(), L"name", s.name);
        if (all || old.url != s.url)
            SetString(hKey.get(), L"url", s.url);
        if (s.type == ServiceType::GITHUB && (all || old.days != s.days))
        {
            const DWORD days = s.days;
            Check(RegSetValueEx(hKey.get(), L"days", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&days), sizeof(days)), "Write setting");
        }
        for (const auto& t : TYPES)
        {
            if (all && s.type == t.type)
                SetString(hKey.get(), L"type", t.name);
        }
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

std::set<std::wstring> LoadIgnored(const std::wstring& key)
{
    auto hKey = MakeUniqueHandle<HKEY>(NULL, RegCloseKey);
    RegOpenKey(HKEY_CURRENT_USER, (std::wstring(REG_KEY) + L"\\Services\\" + key).c_str(), OutPtr(hKey));
    if (!hKey)
        return {};
    const std::vector<std::wstring> names = RegGetStrings(hKey.get(), L"ignored");
    return { names.begin(), names.end() };
}

void SaveIgnored(const std::wstring& key, const std::set<std::wstring>& names)
{
    // Not created, as the service may have been removed
    auto hKey = MakeUniqueHandle<HKEY>(NULL, RegCloseKey);
    RegOpenKeyEx(HKEY_CURRENT_USER, (std::wstring(REG_KEY) + L"\\Services\\" + key).c_str(), 0, KEY_SET_VALUE, OutPtr(hKey));
    if (!hKey)
        return;

    std::wstring value;
    for (const std::wstring& name : names)
    {
        if (!name.empty())  // Would end the list
            value.append(name.c_str(), name.size() + 1);
    }
    if (value.empty())
        RegDeleteValue(hKey.get(), L"ignored");
    else
        RegSetValueEx(hKey.get(), L"ignored", 0, REG_MULTI_SZ, reinterpret_cast<const BYTE*>(value.c_str()), static_cast<DWORD>((value.size() + 1) * sizeof(WCHAR)));
}

void SaveServices(std::vector<Service>& original, std::vector<Service>& services)
{
    auto hKeyServices = MakeUniqueHandle<HKEY>(NULL, RegCloseKey);
    Check(RegCreateKey(HKEY_CURRENT_USER, (std::wstring(REG_KEY) + L"\\Services").c_str(), OutPtr(hKeyServices)), "Open settings");

    // Keys start with a number, which sets the order
    int number = 0;
    for (const Service& s : LoadServices())
        number = (std::max)(number, _wtoi(s.key.c_str()));

    // Write before removing, so that a failure doesn't lose anything
    for (Service& s : services)
    {
        if (s.key.empty())
        {
            std::wstring key = std::to_wstring(++number) + L"." + s.name.substr(0, 100);
            std::replace(key.begin(), key.end(), L'\\', L'_');
            s.key = key;
        }

        auto old = Find(original, s.key);
        if (old == original.end())
        {
            Service empty = {};
            empty.key = s.key;
            old = original.insert(old, empty);
        }
        if (!IsSame(*old, s))
        {
            WriteService(hKeyServices.get(), *old, s);
            *old = s;
        }
    }

    for (auto it = original.begin(); it != original.end(); )
    {
        if (Find(services, it->key) != services.end())
            ++it;
        else
        {
            const LSTATUS status = RegDeleteTree(hKeyServices.get(), it->key.c_str());
            if (status != ERROR_FILE_NOT_FOUND)     // Already removed
                Check(status, "Remove service");
            it = original.erase(it);
        }
    }
}
