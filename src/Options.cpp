#include "Options.h"

#include <algorithm>
#include <Windows.h>

#include "Services.h"
#include "Rad/WinError.h"

#ifndef RUN_ROOT    // The tests use another one
#define RUN_ROOT L"Software\\Microsoft\\Windows\\CurrentVersion"
#endif

namespace
{
    constexpr LPCWSTR RUN_KEY = RUN_ROOT L"\\Run";
    // Where Task Manager keeps the startup items that have been turned off
    constexpr LPCWSTR APPROVED_KEY = RUN_ROOT L"\\Explorer\\StartupApproved\\Run";
    constexpr LPCWSTR RUN_NAME = L"RadBuildStatus";

    void CheckStatus(LSTATUS status, const char* msg)
    {
        if (status != ERROR_SUCCESS)
            throw_win32_error(status, msg);
    }

    std::wstring GetCommand()
    {
        std::wstring path(32768, L'\0');
        path.resize(GetModuleFileName(NULL, &path[0], static_cast<DWORD>(path.size())));
        return L"\"" + path + L"\"";
    }

    bool IsTurnedOff()
    {
        BYTE data[12] = {};
        DWORD len = sizeof(data);
        return RegGetValue(HKEY_CURRENT_USER, APPROVED_KEY, RUN_NAME, RRF_RT_REG_BINARY, nullptr, data, &len) == ERROR_SUCCESS && (data[0] & 1) != 0;
    }

    // False if it is for another copy
    bool IsStartup()
    {
        std::wstring command(32768, L'\0');
        DWORD len = static_cast<DWORD>(command.size() * sizeof(WCHAR));
        return RegGetValue(HKEY_CURRENT_USER, RUN_KEY, RUN_NAME, RRF_RT_REG_SZ, nullptr, &command[0], &len) == ERROR_SUCCESS
            && _wcsicmp(command.c_str(), GetCommand().c_str()) == 0 && !IsTurnedOff();
    }

    void RemoveValue(LPCWSTR key, const char* msg)
    {
        const LSTATUS status = RegDeleteKeyValue(HKEY_CURRENT_USER, key, RUN_NAME);
        if (status != ERROR_FILE_NOT_FOUND)
            CheckStatus(status, msg);
    }

    // Replaces another copy, so that only one is started
    void SetStartup(bool startup)
    {
        if (startup)
        {
            const std::wstring command = GetCommand();
            CheckStatus(RegSetKeyValue(HKEY_CURRENT_USER, RUN_KEY, RUN_NAME, REG_SZ, command.c_str(), static_cast<DWORD>((command.size() + 1) * sizeof(WCHAR))), "Start with Windows");
        }
        else
            RemoveValue(RUN_KEY, "Stop starting with Windows");
        RemoveValue(APPROVED_KEY, "Start with Windows");
    }

    void SetDWORD(LPCWSTR name, DWORD value)
    {
        CheckStatus(RegSetKeyValue(HKEY_CURRENT_USER, REG_KEY, name, REG_DWORD, &value, sizeof(value)), "Write setting");
    }

    DWORD GetDWORD(LPCWSTR name, DWORD def)
    {
        DWORD value = 0;
        DWORD len = sizeof(value);
        return RegGetValue(HKEY_CURRENT_USER, REG_KEY, name, RRF_RT_REG_DWORD, nullptr, &value, &len) == ERROR_SUCCESS ? value : def;
    }
}

Options LoadOptions()
{
    Options o;
    o.interval = static_cast<int>(std::clamp<DWORD>(GetDWORD(L"Interval", o.interval), MIN_INTERVAL, MAX_INTERVAL));
    o.startup = IsStartup();
    return o;
}

void SaveOptions(const Options& original, const Options& options)
{
    if (options.interval != original.interval)
        SetDWORD(L"Interval", options.interval);
    if (options.startup != original.startup)
        SetStartup(options.startup);
}

bool LoadFailuresOnly()
{
    return GetDWORD(L"FailuresOnly", 0) != 0;
}

void SaveFailuresOnly(bool failuresOnly)
{
    SetDWORD(L"FailuresOnly", failuresOnly);
}
