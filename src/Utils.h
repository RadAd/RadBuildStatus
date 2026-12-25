#pragma once
#include <string>
#include <vector>

#ifdef _UNICODE
#define tstring wstring
#else
#define tstring string
#endif

inline DWORD RegGetDWORD(HKEY hKey, LPCTSTR lpValue, DWORD Value)
{
    DWORD DataSize = sizeof(DWORD);
    RegGetValue(hKey, nullptr, lpValue, REG_DWORD, nullptr, &Value, &DataSize);
    return Value;
}

inline void RegSetDWORD(HKEY hKey, LPCTSTR lpValue, DWORD Value)
{
    const DWORD DataSize = sizeof(DWORD);
    RegSetValueEx(hKey, lpValue, 0, REG_DWORD, (BYTE*) &Value, DataSize);
}

inline std::vector<std::tstring> RegGetStrings(HKEY hKey, LPCTSTR sValue)
{
    std::vector<std::tstring> ret;
    std::vector<TCHAR> buf(256);
    DWORD len = 0;
    LSTATUS status = ERROR_SUCCESS;
    while (len = static_cast<DWORD>(buf.size() * sizeof(TCHAR)), (status = RegGetValue(hKey, nullptr, sValue, RRF_RT_REG_MULTI_SZ, nullptr, buf.data(), &len)) == ERROR_MORE_DATA)
        buf.resize(len / sizeof(TCHAR) + 2);
    if (status == ERROR_SUCCESS)
    {
        for (LPCTSTR s = buf.data(); *s; s += ret.back().size() + 1)
            ret.push_back(s);
    }
    return ret;
}

inline std::tstring RegGetString(HKEY hKey, LPCTSTR sValue, const std::tstring& strDef)
{
    std::tstring buf(256, TEXT('\0'));
    for (;;)
    {
        DWORD len = static_cast<DWORD>(buf.size() * sizeof(TCHAR));
        const LSTATUS status = RegGetValue(hKey, nullptr, sValue, RRF_RT_REG_SZ, nullptr, &buf[0], &len);
        if (status == ERROR_SUCCESS)
            return buf.c_str(); // Up to the terminator
        if (status != ERROR_MORE_DATA)
            return strDef;
        buf.resize(len / sizeof(TCHAR) + 1);
    }
}
