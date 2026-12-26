#pragma once
#include <string>

struct Options
{
    int interval = 5;       // Minutes between refreshes
    bool startup = false;   // Start this copy of the app with Windows
};

constexpr int MIN_INTERVAL = 1;
constexpr int MAX_INTERVAL = 1440;

Options LoadOptions();
// Write the differences. Throws std::system_error.
void SaveOptions(const Options& original, const Options& options);

bool LoadFailuresOnly();
void SaveFailuresOnly(bool failuresOnly);
