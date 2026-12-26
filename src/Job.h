#pragma once
#include <Windows.h>
#include <climits>
#include <string>
#include <vector>
#include "Utils.h"

enum class ServiceType
{
    NONE,
    JENKINS,
    GITLAB,
    APPVEYOR,
    GITHUB,
};

struct Job
{
    std::tstring name;
    DWORD iIcon;
    int iGroupId;
    std::tstring url;
    std::tstring status;
    SYSTEMTIME timestamp;
    bool noConnection;  // An error from not reaching the server, which may only be for now
};

struct Service
{
    std::tstring key;   // Name of the registry key
    std::tstring name;
    ServiceType type;
    std::tstring url;
    std::tstring authorization;
    std::tstring token;
    bool badToken = false;  // There is one, but it was encrypted by another user or computer
    int order = INT_MAX;    // Position in the list. Those without one are last, by key
    int days;   // GitHub only: skip repositories with nothing pushed for this long

    int iGroupId;
};

std::vector<Job> GetJobs(const Service& s);

// How often GetJobs will be called, used to share out the requests that GitHub allows
void SetRefreshInterval(int minutes);

struct TestResult
{
    bool ok;
    std::wstring message;
};

// Check that a service can be read, without affecting what GetJobs knows about it
TestResult TestService(const Service& s);
