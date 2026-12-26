<img src="res/RadBuildStatus.ico" width="32"/> RadBuildStatus
==========

Shows the status of your CI builds in the Windows notification area.

[![Build](https://github.com/RadAd/RadBuildStatus/actions/workflows/build.yml/badge.svg?branch=master)](https://github.com/RadAd/RadBuildStatus/actions/workflows/build.yml)
[![Downloads](https://img.shields.io/github/downloads/RadAd/RadBuildStatus/total.svg)](https://github.com/RadAd/RadBuildStatus/releases/latest)
[![Releases](https://img.shields.io/github/release/RadAd/RadBuildStatus.svg)](https://github.com/RadAd/RadBuildStatus/releases/latest)
[![commits-since](https://img.shields.io/github/commits-since/RadAd/RadBuildStatus/latest.svg)](https://github.com/RadAd/RadBuildStatus/commits/master)
![Platform](https://img.shields.io/badge/platform-Windows%2010%20%7C%2011-0078D4?logo=windows&logoColor=white)
![Architectures](https://img.shields.io/badge/arch-x64%20%7C%20x86-2F5C8F)
[![Visual Studio 2026](https://img.shields.io/badge/Visual%20Studio-2026-5C2D91)](#requirements)
![C++20](https://img.shields.io/badge/C%2B%2B-20-00599C?logo=cplusplus&logoColor=white)
![WinUI 3](https://img.shields.io/badge/WinUI%203-Windows%20App%20SDK%202.7-5B7CFA)

![Screenshot](docs/RadBuildStatus.png)

## Features
+ Watches Jenkins, GitLab, Appveyor and GitHub Actions together
+ The notification icon shows the most important status, and pointing at it shows a summary
+ Notifies you when a build fails or is fixed, or a service stops working
+ Can ignore the builds you don't care about, or show only the failures
+ Encrypts your access tokens

## Requirements
To run:

+ Windows 10 version 1809 or later
+ [Windows App Runtime 2](https://learn.microsoft.com/windows/apps/windows-app-sdk/downloads)

The installer offers to install the runtime if it is missing. Otherwise, install the x64 or x86 version to match the version of RadBuildStatus.

To build:

+ Visual Studio 2026 with the **Desktop development with C++** workload
+ Windows 10 or 11 SDK
+ [Windows App SDK 2.7](https://learn.microsoft.com/windows/apps/windows-app-sdk/) (WinUI 3)
+ [![json v3.12.0](https://img.shields.io/badge/json-v3.12.0-blue)](https://github.com/nlohmann/json) [![json Release](https://img.shields.io/github/v/release/nlohmann/json?label=Latest)](https://github.com/nlohmann/json/releases) [![commits-since](https://img.shields.io/github/commits-since/nlohmann/json/v3.12.0)](https://github.com/nlohmann/json/commits/master/)

The last two are downloaded when following the steps in [Building](#building).

## Installing
Download `RadBuildStatus-x64-setup.exe` from the latest [release](https://github.com/RadAd/RadBuildStatus/releases/latest), or `RadBuildStatus-x86-setup.exe` for 32-bit Windows, and run it. It installs for the current user, so it doesn't need an administrator. To upgrade, run the newer one. Uninstalling keeps your services in the registry.

### Without the installer
Download `RadBuildStatus-x64.zip` or `RadBuildStatus-x86.zip` from the release and extract it, or the latest [build](https://github.com/RadAd/RadBuildStatus/actions/workflows/build.yml?query=branch%3Amaster) of `master`: open the newest run and choose `RadBuildStatus-x64` or `RadBuildStatus-x86` under Artifacts. You need to be signed in to GitHub to download a build.

Keep all of the files together, as `RadBuildStatus.exe` needs the others beside it.

## Using
RadBuildStatus starts in the notification area. Double click the icon to show the list of builds, or right click it for the menu. Closing the list leaves it running, so use **Exit** in the menu to quit.

Builds are checked every 5 minutes, which can be changed in Settings. With a longer time than that, a service with an error is tried again after 5 minutes, then 10, 20 and so on until it works. Press F5 in the list to check now. The list shows when each service was last checked, and you are notified if one can't be read three times in a row.

To start it when you sign in, tick **Start with Windows** in Settings.

Double click a build to open it in your browser. To stop a build affecting the icon and showing notifications, right click it and choose **Ignore**. To hide everything except the failures, right click the list and choose **Failures only**.

## Adding services
Choose **Settings...** in the menu of the icon or the list, then **Add**. **Test** checks the URL and token before you save. The arrows change the order of the services in the list.

| Type | URL | Token |
|---|---|---|
| Jenkins | `https://SERVER/api/json` | Not supported, so it must be readable without signing in |
| GitLab | `https://SERVER/api/v4/projects/ID/pipelines` | Personal access token with the `read_api` scope. Optional for public projects |
| Appveyor | `https://ci.appveyor.com/api/account/NAME/projects` | API token |
| GitHub Actions | See below | Personal access token. Optional for public repositories, but recommended |

Services are stored in the registry under `HKEY_CURRENT_USER\SOFTWARE\RadSoft\RadBuildStatus\Services`. Tokens are encrypted so that only your Windows account on this computer can read them. On another computer they need to be entered again, and the list shows which ones.

### GitHub Actions
Use one of these for the URL:

| URL | Repositories |
|---|---|
| `https://api.github.com/users/NAME/repos` | A user's public repositories |
| `https://api.github.com/orgs/NAME/repos` | An organisation's repositories |
| `https://api.github.com/user/repos` | Everything the token can access, including private repositories |

A fine-grained token needs the **Actions: Read-only** repository permission. For public repositories only, choose public repository access and it doesn't need any permissions.

It shows the latest run of each active workflow on the default branch, for the 100 most recently pushed repositories. Skipped runs and pull requests from forks are left out, and so are repositories with no pushes for 90 days, which can be changed in Settings.

GitHub limits the number of requests, so a repository with no new pushes or active runs is only checked every 15 minutes, or every hour without a token. Without a token only 60 requests an hour are allowed, so it is never checked more often than every 5 minutes unless you press F5, and with many repositories it can take a few hours to load them all.

## Building
See [Requirements](#requirements) for what needs to be installed first.

    git clone --recurse-submodules https://github.com/RadAd/RadBuildStatus
    cd RadBuildStatus
    msbuild RadBuildStatus.sln -restore -p:RestorePackagesConfig=true -p:Configuration=Release -p:Platform=x64

Run `msbuild` from a Developer Command Prompt, or open `RadBuildStatus.sln` in Visual Studio, which restores the NuGet packages itself. The output is in `Bin\x64Release`.

This also builds the tests, which don't use your settings or the internet. GitHub Actions runs them on every push to `master`:

    Bin\Tests\x64Release\Tests.exe

### Installer
The installer needs [Inno Setup](https://jrsoftware.org/isinfo.php) 6.3 or later. After building Release:

    ISCC.exe installer\RadBuildStatus.iss /DPlatform=x64

This creates `Bin\Installer\RadBuildStatus-x64-setup.exe`.

## Releasing
Push a tag with the date, such as `v261226`, or `v261226.1` for another one on the same day:

    git tag v261226
    git push origin v261226

GitHub Actions sets the version of the app from the tag, builds and tests it, and publishes the release with the installers and zips.
