#pragma once
#include <Windows.h>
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
};

struct Service
{
    std::tstring key;   // Name of the registry key
    std::tstring name;
    ServiceType type;
    std::tstring url;
    std::tstring authorization;
    std::tstring token;
    int days;   // GitHub only: skip repositories with nothing pushed for this long

    int iGroupId;
};

std::vector<Job> GetJobs(const Service& s);

struct TestResult
{
    bool ok;
    std::wstring message;
};

// Check that a service can be read, without affecting what GetJobs knows about it
TestResult TestService(const Service& s);
