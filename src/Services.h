#pragma once
#include <set>
#include <string>
#include <vector>

#include "Job.h"

#ifndef REG_ROOT    // The tests use another one
#define REG_ROOT L"SOFTWARE\\RadSoft\\RadBuildStatus"
#endif
constexpr LPCWSTR REG_KEY = REG_ROOT;

// The value that holds the credentials depends on the type
std::wstring& GetToken(Service& s);

std::vector<Service> LoadServices();

// Names of the jobs that are ignored, kept with the service. key is from LoadServices.
std::set<std::wstring> LoadIgnored(const std::wstring& key);
void SaveIgnored(const std::wstring& key, const std::set<std::wstring>& names);

// Write the differences between original, from LoadServices, and services. New services have an empty key.
// Throws std::system_error. Both are updated with what has been written, so that it can be tried again.
void SaveServices(std::vector<Service>& original, std::vector<Service>& services);
