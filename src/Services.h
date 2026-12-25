#pragma once
#include <vector>

#include "Job.h"

constexpr LPCWSTR REG_KEY = L"SOFTWARE\\RadSoft\\RadBuildStatus";

// The value that holds the credentials depends on the type
std::wstring& GetToken(Service& s);

std::vector<Service> LoadServices();

// Write the differences between original, from LoadServices, and services. New services have an empty key.
// Throws std::system_error
void SaveServices(const std::vector<Service>& original, const std::vector<Service>& services);
