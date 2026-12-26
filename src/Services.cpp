#include "Services.h"

#include <algorithm>
#include <shlwapi.h>
#include <wincrypt.h>

#include "Rad/MemoryPlus.h"
#include "Rad/Log.h"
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

    // Encrypted so that only this user on this computer can read it. An empty value is removed.
    void SetSecret(HKEY hKey, LPCWSTR name, const std::wstring& value)
    {
        if (value.empty())
        {
            SetString(hKey, name, value);
            return;
        }

        DATA_BLOB in = { static_cast<DWORD>(value.size() * sizeof(WCHAR)), reinterpret_cast<BYTE*>(const_cast<WCHAR*>(value.data())) };
        DATA_BLOB out = {};
        if (!CryptProtectData(&in, L"RadBuildStatus", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out))
            throw_win32_error(GetLastError(), "Encrypt token");
        const LSTATUS status = RegSetValueEx(hKey, name, 0, REG_BINARY, out.pbData, out.cbData);
        LocalFree(out.pbData);
        Check(status, "Write token");
    }

    // bad is set if there is one that can't be decrypted
    std::wstring GetSecret(HKEY hKey, LPCWSTR name, bool& bad)
    {
        bad = false;
        // Older versions didn't encrypt it, and it may have been added by hand
        const std::wstring plain = RegGetString(hKey, name, L"");
        if (!plain.empty())
        {
            try
            {
                auto hKeyWrite = MakeUniqueHandle<HKEY>(NULL, RegCloseKey);
                Check(RegOpenKeyEx(hKey, nullptr, 0, KEY_SET_VALUE, OutPtr(hKeyWrite)), "Open service");
                SetSecret(hKeyWrite.get(), name, plain);
            }
            catch (const std::exception& e)
            {
                RadLogA(LogLevel::LOG_DEBUG, e.what(), SRC_LOC_A);  // Still usable as it is
            }
            return plain;
        }

        DWORD len = 0;
        if (RegGetValue(hKey, nullptr, name, RRF_RT_REG_BINARY, nullptr, nullptr, &len) != ERROR_SUCCESS || len == 0)
            return {};
        std::vector<BYTE> data(len);
        if (RegGetValue(hKey, nullptr, name, RRF_RT_REG_BINARY, nullptr, data.data(), &len) != ERROR_SUCCESS)
            return {};

        DATA_BLOB in = { len, data.data() };
        DATA_BLOB out = {};
        if (!CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out))
        {
            bad = true; // From another user or computer
            RadLog(LogLevel::LOG_DEBUG, L"Unable to decrypt token", SRC_LOC);
            return {};
        }
        const std::wstring value(reinterpret_cast<const WCHAR*>(out.pbData), out.cbData / sizeof(WCHAR));
        SecureZeroMemory(out.pbData, out.cbData);
        LocalFree(out.pbData);
        return value;
    }

    bool IsSame(const Service& a, const Service& b)
    {
        return a.name == b.name && a.type == b.type && a.url == b.url
            && a.authorization == b.authorization && a.token == b.token && a.badToken == b.badToken
            && a.days == b.days && a.order == b.order;
    }

    bool IsBefore(const Service& a, const Service& b)
    {
        // So that 10 is after 2
        return a.order != b.order ? a.order < b.order : StrCmpLogicalW(a.key.c_str(), b.key.c_str()) < 0;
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
        const bool secrets = all || (old.badToken && !s.badToken);
        if (secrets || old.authorization != s.authorization)
            SetSecret(hKey.get(), L"authorization", s.authorization);
        if (secrets || old.token != s.token)
            SetSecret(hKey.get(), L"token", s.token);
        if (all || old.name != s.name)
            SetString(hKey.get(), L"name", s.name);
        if (all || old.url != s.url)
            SetString(hKey.get(), L"url", s.url);
        if (s.type == ServiceType::GITHUB && (all || old.days != s.days))
        {
            const DWORD days = s.days;
            Check(RegSetValueEx(hKey.get(), L"days", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&days), sizeof(days)), "Write setting");
        }
        if (s.order != INT_MAX && (all || old.order != s.order))
        {
            const DWORD order = s.order;
            Check(RegSetValueEx(hKey.get(), L"order", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&order), sizeof(order)), "Write setting");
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
        bool badAuthorization = false;
        bool badToken = false;
        s.authorization = GetSecret(hKeyService.get(), L"authorization", badAuthorization);
        s.token = GetSecret(hKeyService.get(), L"token", badToken);
        s.badToken = s.type == ServiceType::APPVEYOR ? badAuthorization : s.type != ServiceType::JENKINS && badToken;
        s.order = RegGetDWORD(hKeyService.get(), L"order", INT_MAX);
        s.days = RegGetDWORD(hKeyService.get(), L"days", DEFAULT_DAYS);
        services.push_back(s);
    }

    std::sort(services.begin(), services.end(), IsBefore);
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

    // Keys start with a number, which sets the order unless they have been moved
    int number = 0;
    for (const Service& s : LoadServices())
        number = (std::max)(number, _wtoi(s.key.c_str()));
    for (const Service& s : services)    // One may not have been written the last time
        number = (std::max)(number, _wtoi(s.key.c_str()));

    for (Service& s : services)
    {
        if (s.key.empty())
        {
            std::wstring key = std::to_wstring(++number) + L"." + s.name.substr(0, 100);
            std::replace(key.begin(), key.end(), L'\\', L'_');
            s.key = key;
        }
    }

    if (!std::is_sorted(services.begin(), services.end(), IsBefore))
    {
        for (size_t i = 0; i < services.size(); ++i)
            services[i].order = static_cast<int>(i);
    }

    // Write before removing, so that a failure doesn't lose anything
    for (Service& s : services)
    {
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
