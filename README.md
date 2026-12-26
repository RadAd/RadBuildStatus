<!-- ![Icon](res/RadBuildStatus.ico) RadBuildStatus -->
<img src="res/RadBuildStatus.ico" width=32/> RadBuildStatus
==========

Monitor C/I build status

![Windows](https://img.shields.io/badge/platform-Windows-blue.svg)
[![Downloads](https://img.shields.io/github/downloads/RadAd/RadBuildStatus/total.svg)](https://github.com/RadAd/RadBuildStatus/releases/latest)
[![Releases](https://img.shields.io/github/release/RadAd/RadBuildStatus.svg)](https://github.com/RadAd/RadBuildStatus/releases/latest)
[![commits-since](https://img.shields.io/github/commits-since/RadAd/RadBuildStatus/latest.svg)](commits/master)
[![Build](https://github.com/RadAd/RadBuildStatus/actions/workflows/build.yml/badge.svg?branch=master)](https://github.com/RadAd/RadBuildStatus/actions/workflows/build.yml)
[![Build](https://img.shields.io/appveyor/ci/RadAd/RadBuildStatus.svg)](https://ci.appveyor.com/project/RadAd/RadBuildStatus)


![Screenshot](docs/RadBuildStatus.png)

## Dependencies
+ [![json v3.12.0](https://img.shields.io/badge/json-v3.12.0-blue)](https://github.com/nlohmann/json) [![json Release](https://img.shields.io/github/v/release/nlohmann/json?label=Latest)](https://github.com/nlohmann/json/releases) [![commits-since](https://img.shields.io/github/commits-since/nlohmann/json/v3.12.0)](https://github.com/nlohmann/json/commits/master/)
+ [Windows App SDK 2.7](https://learn.microsoft.com/windows/apps/windows-app-sdk/) (WinUI 3)

## Building
Requires Visual Studio 2026 or later with the C++ desktop workload and a Windows 10/11 SDK.
NuGet packages are restored by Visual Studio, or on the command line with:

    msbuild RadBuildStatus.sln -restore -p:RestorePackagesConfig=true -p:Configuration=Release -p:Platform=x64

## Installing
Requires Windows 10 1809 or later and the [Windows App Runtime 2](https://learn.microsoft.com/windows/apps/windows-app-sdk/downloads).
`RadBuildStatus.exe` needs the other files from the output folder (`RadBuildStatus.pri`, `src\*.xbf` and the DLLs) beside it.

## Supports:
 + Jenkins
 + Gitlab
 + Appveyor
 + GitHub Actions

Add services with **Settings...** in the menu of the notification icon or the list.
They are stored in the registry under `HKEY_CURRENT_USER\SOFTWARE\RadSoft\RadBuildStatus\Services`. Tokens are encrypted so that only your Windows account on this computer can read them, so they need to be entered again on another one.

A notification is shown when a build fails or is fixed. Click it to open the build. To stop them for a build, right click it in the list and choose **Ignore**.

### GitHub Actions
In Settings, add a service of type GitHub Actions. Its registry values are:

| Name | Type | Value |
|---|---|---|
| `type` | String | `github` |
| `name` | String | Title to show |
| `url` | String | `https://api.github.com/users/NAME/repos` for a user's public repositories, `https://api.github.com/orgs/NAME/repos` for an organisation, or `https://api.github.com/user/repos` for everything the token can access |
| `token` | Binary | Encrypted by the app. If it is added by hand as a String then it is encrypted the next time the app starts. Personal access token with read access to Actions. Optional for public repositories |
| `days` | DWORD | Skip repositories with nothing pushed for this many days. Optional, default 90 |

It shows the latest run of each active workflow on the default branch, for the 100 most recently pushed repositories. Skipped runs and pull requests from forks are left out.

GitHub limits the number of requests, so a repository with no new pushes or active runs is only checked every 15 minutes, or every hour without a token. Without a token only 60 requests an hour are allowed, so with many repositories it can take a few hours to load them all.
