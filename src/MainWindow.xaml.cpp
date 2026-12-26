#include "pch.h"
#include "MainWindow.xaml.h"
#if __has_include("MainWindow.g.cpp")
#include "MainWindow.g.cpp"
#endif

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>

#include <commctrl.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <wininet.h>
#include <microsoft.ui.xaml.window.h>

#include "Options.h"
#include "Services.h"
#include "SettingsWindow.xaml.h"
#include "Rad/Format.h"
#include "Rad/Log.h"
#include "Rad/MemoryPlus.h"
#include "Rad/WindowsPlus.h"
#include "../resource.h"

using namespace winrt;
using namespace Microsoft::UI::Xaml;
using namespace Microsoft::UI::Xaml::Controls;
using winrt::Windows::Foundation::IInspectable;

namespace
{
    constexpr LPCWSTR APP_NAME = L"Rad Build Status";
    constexpr int UNAVAILABLE_FAILURES = 3;     // Before notifying that a service can't be read
    constexpr double WIDE_LAYOUT_WIDTH = 480;

    HINSTANCE GetInstance()
    {
        return GetModuleHandle(nullptr);
    }

    // Convert an icon resource to something that can be used in XAML
    Media::ImageSource CreateIconImage(DWORD id)
    {
        const int size = 32;    // Shown at 16 DIPs, so this is sharp up to 200%

        const auto hIcon = MakeUniqueHandle((HICON) LoadImage(GetInstance(), MAKEINTRESOURCE(id), IMAGE_ICON, size, size, 0), DestroyIcon);
        if (!hIcon)
            return nullptr;

        BITMAPINFO bmi = {};
        bmi.bmiHeader.biSize = sizeof(bmi.bmiHeader);
        bmi.bmiHeader.biWidth = size;
        bmi.bmiHeader.biHeight = -size; // top-down
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;

        const auto hDC = MakeUniqueHandle(CreateCompatibleDC(NULL), DeleteDC);
        void* bits = nullptr;
        const auto hBitmap = MakeUniqueHandle(CreateDIBSection(hDC.get(), &bmi, DIB_RGB_COLORS, &bits, NULL, 0), DeleteObject);
        if (!hDC || !hBitmap)
            return nullptr;

        {
            // Drawing on to transparent black leaves premultiplied BGRA, which is what WriteableBitmap uses
            const auto hOldBitmap = AutoSelectObject(hDC.get(), hBitmap.get());
            DrawIconEx(hDC.get(), 0, 0, hIcon.get(), size, size, 0, NULL, DI_NORMAL);
            GdiFlush();
        }

        Media::Imaging::WriteableBitmap bitmap(size, size);
        memcpy(bitmap.PixelBuffer().data(), bits, size * size * 4);
        bitmap.Invalidate();
        return bitmap;
    }

    ULONGLONG ToTicks(const SYSTEMTIME& st)
    {
        FILETIME ft = {};
        SystemTimeToFileTime(&st, &ft);
        return ULARGE_INTEGER{ ft.dwLowDateTime, ft.dwHighDateTime }.QuadPart;
    }

    void OpenUrl(const std::wstring& url)
    {
        if (!url.empty())
            ShellExecute(NULL, L"open", url.c_str(), NULL, NULL, SW_SHOWNORMAL);
    }

    // Jobs are counted by icon, as each service has its own names for the same status.
    // Most important first: this is the order in the popup, and the first one found sets the notification icon.
    constexpr struct { DWORD icon; LPCWSTR text; } SUMMARY_LINES[] = {
        { IDI_ICON_ERROR,     L"%d failed" },
        { IDI_MAIN,           L"%d unavailable" },  // The service could not be read
        { IDI_ICON_RUN,       L"%d running" },
        { IDI_ICON_PENDING,   L"%d pending" },
        { IDI_ICON_INFO,      L"%d other" },
        { IDI_ICON_CANCELLED, L"%d cancelled" },
        { IDI_ICON_OK,        L"%d passed" },
    };

    DWORD GetSummaryIcon(const std::map<DWORD, int>& counts)
    {
        for (const auto& line : SUMMARY_LINES)
        {
            // An old cancelled job shouldn't hide that everything else has passed
            if (line.icon != IDI_ICON_CANCELLED && counts.find(line.icon) != counts.end())
                return line.icon == IDI_MAIN ? IDI_ICON_INFO : line.icon;
        }
        return IDI_ICON_OK;
    }

    // Let native menus follow the Windows light/dark setting.
    // There is no documented way to do this, so these are only available by ordinal. Without them the menu stays light.
    void UpdateMenuTheme()
    {
        typedef int (WINAPI* SetPreferredAppModeT)(int);
        typedef void (WINAPI* FlushMenuThemesT)();
        constexpr int ALLOW_DARK = 1;

        static const HMODULE hUxTheme = LoadLibraryEx(L"uxtheme.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!hUxTheme)
            return;
        static const auto setPreferredAppMode = reinterpret_cast<SetPreferredAppModeT>(GetProcAddress(hUxTheme, MAKEINTRESOURCEA(135)));
        static const auto flushMenuThemes = reinterpret_cast<FlushMenuThemesT>(GetProcAddress(hUxTheme, MAKEINTRESOURCEA(136)));
        if (setPreferredAppMode && flushMenuThemes)
        {
            setPreferredAppMode(ALLOW_DARK);
            flushMenuThemes();  // The setting may have changed since the last time
        }
    }

    std::wstring GetFileVersion()
    {
        WCHAR filename[MAX_PATH] = L"";
        GetModuleFileName(NULL, filename, ARRAYSIZE(filename));

        DWORD dummy = 0;
        std::vector<BYTE> info(GetFileVersionInfoSize(filename, &dummy));
        LPWSTR version = nullptr;
        UINT length = 0;
        if (!info.empty()
            && GetFileVersionInfo(filename, 0, static_cast<DWORD>(info.size()), info.data())
            && VerQueryValue(info.data(), L"\\StringFileInfo\\0c0904b0\\FileVersion", (LPVOID*) &version, &length))
            return version;
        return L"Unknown";
    }
}

namespace winrt::RadBuildStatus::implementation
{
    void MainWindow::InitializeComponent()
    {
        MainWindowT::InitializeComponent();

        check_hresult(this->try_as<::IWindowNative>()->get_WindowHandle(&m_hWnd));
        RadLogInitWnd(m_hWnd, "Rad Build Status", APP_NAME);

        const auto appWindow = AppWindow();
        appWindow.IsShownInSwitchers(false);
        appWindow.TitleBar().PreferredTheme(Microsoft::UI::Windowing::TitleBarTheme::UseDefaultAppMode);
        if (const auto presenter = appWindow.Presenter().try_as<Microsoft::UI::Windowing::OverlappedPresenter>())
        {
            presenter.IsAlwaysOnTop(true);
            // There is no taskbar button to restore it from
            presenter.IsMinimizable(false);
            presenter.IsMaximizable(false);
        }
        // Closing only hides the window, use Exit on the notification icon to quit
        appWindow.Closing([](auto const& sender, Microsoft::UI::Windowing::AppWindowClosingEventArgs const& e)
        {
            e.Cancel(true);
            sender.Hide();
        });

        LoadPosition();
        m_failuresOnly = LoadFailuresOnly();
        ApplyFailuresOnly();
        ReloadServices();

        check_bool(SetWindowSubclass(m_hWnd, SubclassProc, 0, reinterpret_cast<DWORD_PTR>(this)));
        // The window already exists so the handler has missed this message, it adds the icon
        m_trayIcon.HandleMessage(m_hWnd, WM_CREATE, 0, 0);

        m_timer = DispatcherQueue().CreateTimer();
        m_timer.Tick([weak = get_weak()](auto&&, auto&&)
        {
            if (const auto self = weak.get())
                self->Refresh(true);
        });
        ApplyOptions();

        m_retryTimer = DispatcherQueue().CreateTimer();
        m_retryTimer.IsRepeating(false);
        m_retryTimer.Tick([weak = get_weak()](auto&&, auto&&)
        {
            if (const auto self = weak.get())
                self->RetryDue();
        });

        // Collects the changes from services that finish loading at about the same time
        m_notifyTimer = DispatcherQueue().CreateTimer();
        m_notifyTimer.Interval(std::chrono::seconds(3));
        m_notifyTimer.IsRepeating(false);
        m_notifyTimer.Tick([weak = get_weak()](auto&&, auto&&)
        {
            if (const auto self = weak.get())
                self->NotifyChanges();
        });

        Refresh();
    }

    LRESULT CALLBACK MainWindow::SubclassProc(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam, UINT_PTR uIdSubclass, DWORD_PTR dwRefData)
    {
        MainWindow* const self = reinterpret_cast<MainWindow*>(dwRefData);

        self->m_trayIcon.HandleMessage(hWnd, uMsg, wParam, lParam);

        switch (uMsg)
        {
        case WM_TRAY:
            switch (LOWORD(lParam))
            {
            case NIN_POPUPOPEN:
                self->DispatcherQueue().TryEnqueue([strong = self->get_strong()] { strong->ShowTip(); });
                break;
            case NIN_BALLOONUSERCLICK:
                self->DispatcherQueue().TryEnqueue([strong = self->get_strong()] { strong->OnNotificationClick(); });
                break;
            case NIN_BALLOONTIMEOUT:
            case NIN_BALLOONHIDE:
                self->m_notifyTime = 0;
                break;
            case NIN_POPUPCLOSE:
                self->DispatcherQueue().TryEnqueue([strong = self->get_strong()] { strong->HideTip(); });
                break;
            }
            break;

        case WM_CONTEXTMENU:
            if (wParam == 0)    // Sent by TrayIconHandler
            {
                self->OnTrayMenu(static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)));
                return 0;
            }
            break;

        case WM_COMMAND:
            if (lParam == 0)
            {
                self->OnTrayCommand(LOWORD(wParam));
                return 0;
            }
            break;

        case WM_SHOWWINDOW:
            // TrayIconHandler shows the window directly, but XAML needs it to be activated the first time
            if (wParam && !self->m_shown)
                self->DispatcherQueue().TryEnqueue([strong = self->get_strong()] { strong->ShowMain(); });
            break;

        case WM_DESTROY:
            self->m_closed = true;
            self->m_timer.Stop();
            self->m_notifyTimer.Stop();
            self->m_retryTimer.Stop();
            self->SavePosition();
            break;

        case WM_NCDESTROY:
            RemoveWindowSubclass(hWnd, SubclassProc, uIdSubclass);
            break;
        }

        return DefSubclassProc(hWnd, uMsg, wParam, lParam);
    }

    void MainWindow::OnTrayMenu(int x, int y)
    {
        HideTip();
        UpdateMenuTheme();

        // A native menu, as a XAML flyout can't be shown while the window is hidden
        const auto hMenu = MakeUniqueHandle(LoadPopupMenu(GetInstance(), IDR_MENU1), DestroyMenu);
        SetMenuDefaultItem(hMenu.get(), ID_FILE_OPEN, MF_BYCOMMAND);
        TrackPopupMenu(hMenu.get(), TPM_LEFTALIGN | TPM_TOPALIGN | TPM_RIGHTBUTTON, x, y, 0, m_hWnd, nullptr);
    }

    void MainWindow::OnTrayCommand(int id)
    {
        // Queued so that nothing here, closing in particular, runs inside the window procedure
        DispatcherQueue().TryEnqueue([strong = get_strong(), id]
        {
            if (strong->m_closed)
                return;

            switch (id)
            {
            case ID_FILE_OPEN:
                strong->ShowMain();
                break;
            case ID_FILE_SETTINGS:
                strong->ShowSettings();
                break;
            case ID_FILE_ABOUT:
                strong->ShowMain();
                strong->ShowAbout();
                break;
            case ID_FILE_EXIT:
                if (strong->m_tip)
                    strong->m_tip.Close();  // The app runs until every window is closed
                strong->m_tip = nullptr;
                if (const auto settings = strong->m_settings)
                    settings.Close();
                strong->Close();
                break;
            }
        });
    }

    // Read the services, keeping what is known about the ones that were already there
    void MainWindow::ReloadServices()
    {
        const std::vector<Service> oldServices = std::move(m_services);
        const auto oldGroups = std::move(m_groups);
        const std::vector<Job> oldJobs = std::move(m_jobs);
        const std::set<JobId> oldIgnored = std::move(m_ignored);
        const std::map<JobId, DWORD> oldResults = std::move(m_results);
        m_groups.clear();
        m_jobs.clear();
        m_ignored.clear();
        m_results.clear();

        m_services = LoadServices();
        const auto groups = single_threaded_observable_vector<IInspectable>();
        for (Service& s : m_services)
        {
            s.iGroupId = static_cast<int>(m_groups.size());
            const auto group = make_self<JobGroup>(hstring(s.name));

            const auto old = std::find_if(oldServices.begin(), oldServices.end(), [&s](const Service& o) { return o.key == s.key; });
            if (old == oldServices.end())
            {
                for (const std::wstring& name : LoadIgnored(s.key))
                    m_ignored.insert({ name, s.iGroupId });
            }
            else if (old->type == s.type && old->url == s.url)
            {
                if (oldGroups[old->iGroupId]->IsCollapsed())
                    group->ToggleCollapsed();
                group->SetReadTime(oldGroups[old->iGroupId]->GetReadTime(), false);
                for (Job j : oldJobs)
                {
                    if (j.iGroupId == old->iGroupId)
                    {
                        j.iGroupId = s.iGroupId;
                        m_jobs.push_back(j);
                    }
                }
                for (const JobId& id : oldIgnored)
                {
                    if (id.second == old->iGroupId)
                        m_ignored.insert({ id.first, s.iGroupId });
                }
                for (const auto& r : oldResults)
                {
                    if (r.first.second == old->iGroupId)
                        m_results[{ r.first.first, s.iGroupId }] = r.second;
                }
            }
            else
                SaveIgnored(s.key, {}); // It has different jobs now

            m_groups.push_back(group);
            groups.Append(*group);
        }
        JobsSource().Source(groups);
        JobList().ItemsSource(JobsSource().View());

        // Forget any refresh in progress
        ++m_generation;
        m_refreshing.clear();
        m_refreshed.clear();
        m_retries.clear();
        m_failures.clear();
        ScheduleRetry();
        RefreshProgress().Visibility(Visibility::Collapsed);

        UpdateList();
        UpdateIcon();
    }

    void MainWindow::ShowSettings()
    {
        if (m_closed)
            return;
        if (!m_settings)
        {
            const RadBuildStatus::SettingsWindow settings = make<SettingsWindow>();
            get_self<SettingsWindow>(settings)->SetOnSaved([weak = get_weak()]
            {
                const auto self = weak.get();
                if (self && !self->m_closed)
                {
                    self->ApplyOptions();
                    self->ReloadServices();
                    self->Refresh();
                }
            });
            m_settings = settings;
            m_settings.Closed([weak = get_weak()](auto&&, auto&&)
            {
                if (const auto self = weak.get())
                    self->m_settings = nullptr;
            });
        }
        m_settings.Activate();
        HWND hWnd = NULL;
        check_hresult(m_settings.try_as<::IWindowNative>()->get_WindowHandle(&hWnd));
        SetForegroundWindow(hWnd);
    }

    void MainWindow::LoadPosition()
    {
        RECT rc = {};
        GetWindowRect(m_hWnd, &rc);
        const UINT dpi = GetDpiForWindow(m_hWnd);
        int x = rc.left;
        int y = rc.top;
        int width = MulDiv(520, dpi, USER_DEFAULT_SCREEN_DPI);
        int height = MulDiv(480, dpi, USER_DEFAULT_SCREEN_DPI);

        auto hKey = MakeUniqueHandle<HKEY>(NULL, RegCloseKey);
        RegOpenKey(HKEY_CURRENT_USER, REG_KEY, OutPtr(hKey));
        if (hKey)
        {
            x = RegGetDWORD(hKey.get(), L"x", x);
            y = RegGetDWORD(hKey.get(), L"y", y);
            width = RegGetDWORD(hKey.get(), L"Width", width);
            height = RegGetDWORD(hKey.get(), L"Height", height);
        }

        SetWindowPos(m_hWnd, NULL, x, y, width, height, SWP_NOZORDER | SWP_NOACTIVATE);
    }

    void MainWindow::SavePosition() const
    {
        auto hKey = MakeUniqueHandle<HKEY>(NULL, RegCloseKey);
        RegCreateKey(HKEY_CURRENT_USER, REG_KEY, OutPtr(hKey));
        RECT rc = {};
        if (hKey && GetWindowRect(m_hWnd, &rc))
        {
            RegSetDWORD(hKey.get(), L"x", rc.left);
            RegSetDWORD(hKey.get(), L"y", rc.top);
            RegSetDWORD(hKey.get(), L"Width", rc.right - rc.left);
            RegSetDWORD(hKey.get(), L"Height", rc.bottom - rc.top);
        }
    }

    void MainWindow::ShowMain()
    {
        if (m_closed)
            return;
        m_shown = true;
        UpdateChecked();
        AppWindow().Show();
        Activate();
        SetForegroundWindow(m_hWnd);
    }

    fire_and_forget MainWindow::ShowAbout()
    {
        if (!Root().IsLoaded())
        {
            m_aboutPending = true;  // Continued in Root_Loaded
            co_return;
        }
        if (m_aboutOpen)
            co_return;

        const auto lifetime = get_strong();
        m_aboutOpen = true;

        const auto makeLink = [](LPCWSTR text, LPCWSTR url)
        {
            HyperlinkButton link;
            link.Content(box_value(text));
            link.NavigateUri(Windows::Foundation::Uri(url));
            link.Padding(ThicknessHelper::FromUniformLength(0));
            return link;
        };

        Image image;
        image.Source(CreateIconImage(IDI_MAIN));
        image.Width(32);
        image.Height(32);
        image.HorizontalAlignment(HorizontalAlignment::Left);
        TextBlock version;
        version.Text(L"Version: " + GetFileVersion());

        StackPanel panel;
        panel.Spacing(8);
        panel.Children().Append(image);
        panel.Children().Append(version);
        panel.Children().Append(makeLink(L"github.com/RadAd/RadBuildStatus", L"https://github.com/RadAd/RadBuildStatus"));
        panel.Children().Append(makeLink(L"adamgates84+software@gmail.com", L"mailto:adamgates84+software@gmail.com"));

        ContentDialog dialog;
        dialog.XamlRoot(Root().XamlRoot());
        dialog.Title(box_value(APP_NAME));
        dialog.Content(panel);
        dialog.CloseButtonText(L"Close");
        dialog.DefaultButton(ContentDialogButton::Close);

        try
        {
            co_await dialog.ShowAsync();
        }
        catch (const hresult_error&)
        {
            // The window was closed
        }
        m_aboutOpen = false;
    }

    void MainWindow::ApplyOptions()
    {
        m_interval = LoadOptions().interval;
        SetRefreshInterval(m_interval);
        m_timer.Stop();
        m_timer.Interval(std::chrono::minutes(m_interval));
        m_timer.Start();
    }

    void MainWindow::ApplyFailuresOnly()
    {
        FailuresItem().IsChecked(m_failuresOnly);
        Title(m_failuresOnly ? hstring(APP_NAME) + L" - Failures only" : hstring(APP_NAME));
    }

    bool MainWindow::IsShown(const Job& j) const
    {
        return !m_failuresOnly || (!IsIgnored(j) && (j.iIcon == IDI_ICON_ERROR || j.iIcon == IDI_MAIN));
    }

    void MainWindow::Refresh(bool scheduled)
    {
        if (m_closed || m_services.empty())
            return;

        for (const Service& s : m_services)
        {
            // Without a token GitHub doesn't allow enough requests to check more often than this. Allow for the timer being a little early.
            constexpr ULONGLONG MIN_GITHUB_MS = 5 * 60 * 1000 - 10 * 1000;
            const auto last = m_refreshed.find(s.iGroupId);
            if (scheduled && s.type == ServiceType::GITHUB && s.token.empty() && last != m_refreshed.end() && GetTickCount64() - last->second < MIN_GITHUB_MS)
                continue;

            StartRefresh(s);
        }
    }

    void MainWindow::RetryDue()
    {
        if (m_closed)
            return;
        for (const Service& s : m_services)
        {
            const auto retry = m_retries.find(s.iGroupId);
            if (retry != m_retries.end() && retry->second.IsDue(GetTickCount64()))
                StartRefresh(s);
        }
        ScheduleRetry();
    }

    void MainWindow::ScheduleRetry()
    {
        if (!m_retryTimer)
            return;
        const ULONGLONG next = GetNextRetry(m_retries, m_refreshing);
        m_retryTimer.Stop();
        if (next == 0)
            return;
        const ULONGLONG now = GetTickCount64();
        m_retryTimer.Interval(std::chrono::milliseconds((next > now ? next - now : 0) + 100));     // The clock may be behind the timer
        m_retryTimer.Start();
    }

    void MainWindow::StartRefresh(const Service& s)
    {
        // One that is stuck must not stop the others
        if (!m_refreshing.insert(s.iGroupId).second)
            return;
        m_refreshed[s.iGroupId] = GetTickCount64();
        RefreshProgress().Visibility(Visibility::Visible);
        RefreshService(s);
    }

    // Each service is loaded separately so that a slow one doesn't hold up the others
    fire_and_forget MainWindow::RefreshService(Service service)
    {
        const auto lifetime = get_strong();
        const auto dispatcher = DispatcherQueue();
        const int generation = m_generation;

        co_await resume_background();

        std::vector<Job> jobs = GetJobs(service);   // Reports errors as a job

        // If this fails the application is closing
        dispatcher.TryEnqueue([this, lifetime, generation, group = service.iGroupId, jobs = std::move(jobs)]
        {
            if (generation != m_generation)
                return;

            m_refreshing.erase(group);
            if (m_closed)
                return;

            if (m_refreshing.empty())
                RefreshProgress().Visibility(Visibility::Collapsed);
            const auto isError = [](const Job& j) { return j.iIcon == IDI_MAIN; };
            const bool unavailable = std::any_of(jobs.begin(), jobs.end(), [&isError](const Job& j) { return isError(j) && !j.partial; });
            if (std::any_of(jobs.begin(), jobs.end(), isError))
                m_retries[group].Failed(GetTickCount64(), m_interval, !unavailable);
            else
                m_retries.erase(group);
            ScheduleRetry();
            SYSTEMTIME readTime = m_groups[group]->GetReadTime();
            if (!unavailable)
                GetLocalTime(&readTime);
            m_groups[group]->SetReadTime(readTime, unavailable);
            UpdateChecked();
            FindUnavailable(group, jobs, unavailable);
            FindChanges(jobs);
            m_jobs.erase(std::remove_if(m_jobs.begin(), m_jobs.end(), [group](const Job& j) { return j.iGroupId == group; }), m_jobs.end());
            m_jobs.insert(m_jobs.end(), jobs.begin(), jobs.end());
            UpdateList();
            UpdateIcon();
        });
    }

    void MainWindow::UpdateChecked()
    {
        for (const auto& group : m_groups)
            group->UpdateChecked();
    }

    // Look for a service that has stopped working, once each time that it does
    void MainWindow::FindUnavailable(int group, const std::vector<Job>& jobs, bool unavailable)
    {
        if (!unavailable)
        {
            m_failures.erase(group);
            return;
        }

        // Nothing is wrong with the service when this computer is offline
        DWORD flags = 0;
        if (!InternetGetConnectedState(&flags, 0) || ++m_failures[group] != UNAVAILABLE_FAILURES)
            return;

        const auto error = std::find_if(jobs.begin(), jobs.end(), [](const Job& j) { return j.iIcon == IDI_MAIN && !j.partial; });
        if (IsIgnored(*error))
            return;
        m_changes.push_back({ Change::UNAVAILABLE, std::wstring(m_groups[group]->Name()) + L": " + error->name });
        if (!m_notifyTimer.IsRunning())
            m_notifyTimer.Start();
    }

    // Look for builds that have failed or been fixed since the last refresh
    void MainWindow::FindChanges(const std::vector<Job>& jobs)
    {
        // There may be several builds with the same name, newest first
        std::map<JobId, const Job*> latest; // Finished, or null
        for (const Job& j : jobs)
        {
            if (j.iIcon == IDI_MAIN)
                continue;
            const Job*& finished = latest[GetId(j)];
            if (!finished && (j.iIcon == IDI_ICON_OK || j.iIcon == IDI_ICON_ERROR))
                finished = &j;
        }

        for (const auto& it : latest)
        {
            const Job* const j = it.second;
            const auto known = m_results.find(it.first);
            if (known == m_results.end())
            {
                m_results[it.first] = j ? j->iIcon : 0; // It could have been like this for a while
                continue;
            }
            if (!j || known->second == j->iIcon)
                continue;

            const DWORD old = known->second;
            known->second = j->iIcon;
            const bool failed = j->iIcon == IDI_ICON_ERROR;
            if ((failed || old == IDI_ICON_ERROR) && !IsIgnored(*j))
                m_changes.push_back({ failed ? Change::FAILED : Change::FIXED, std::wstring(m_groups[j->iGroupId]->Name()) + L": " + j->name, j->url });
        }

        if (!m_changes.empty() && !m_notifyTimer.IsRunning())
            m_notifyTimer.Start();
    }

    void MainWindow::NotifyChanges()
    {
        const std::vector<Change> changes = std::move(m_changes);
        m_changes.clear();
        if (m_closed || changes.empty())
            return;

        const int count = static_cast<int>(changes.size());
        constexpr struct { Change::Kind kind; LPCWSTR one; LPCWSTR many; LPCWSTR mixed; LPCWSTR prefix; } KINDS[] = {
            { Change::UNAVAILABLE, L"Service unavailable", L"%d services unavailable", L"%d unavailable", L"Unavailable: " },
            { Change::FAILED,      L"Build failed",        L"%d builds failed",        L"%d failed",      L"Failed: " },
            { Change::FIXED,       L"Build fixed",         L"%d builds fixed",         L"%d fixed",       L"Fixed: " },
        };

        std::wstring title;
        bool mixed = false;
        for (const auto& k : KINDS)
        {
            const int n = static_cast<int>(std::count_if(changes.begin(), changes.end(), [&k](const Change& c) { return c.kind == k.kind; }));
            if (n == count)
                title = n == 1 ? std::wstring(k.one) : Format(k.many, n);
            else if (n > 0)
            {
                title += (mixed ? L", " : L"") + Format(k.mixed, n);
                mixed = true;
            }
        }

        // There is only room for 255 characters
        constexpr int MAX_LINES = 4;
        constexpr size_t MAX_LENGTH = 55;
        std::wstring text;
        int lines = 0;
        for (const auto& k : KINDS)
        {
            for (const Change& c : changes)
            {
                if (c.kind != k.kind || lines == MAX_LINES)
                    continue;
                std::wstring line = mixed ? k.prefix + c.name : c.name;
                if (count > 1 && line.size() > MAX_LENGTH)
                    line = line.substr(0, MAX_LENGTH - 1) + L"\u2026";
                text += (lines++ > 0 ? L"\n" : L"") + line;
            }
        }
        if (count > lines)
            text += Format(L"\nand %d more", count - lines);

        // A click doesn't say which notification it was for, so if the last one could still be there show the list instead
        const ULONGLONG now = GetTickCount64();
        const bool onlyOne = m_notifyTime == 0 || now - m_notifyTime > 30 * 1000;
        m_notifyUrl = count == 1 && onlyOne ? changes.front().url : L"";
        m_notifyTime = now;

        const bool allFixed = std::all_of(changes.begin(), changes.end(), [](const Change& c) { return c.kind == Change::FIXED; });
        m_trayIcon.Notify(title.c_str(), text.c_str(), LoadIconImage(GetInstance(), MAKEINTRESOURCE(allFixed ? IDI_ICON_OK : IDI_ICON_ERROR), ICON_BIG));
    }

    void MainWindow::OnNotificationClick()
    {
        m_notifyTime = 0;
        if (m_closed)
            return;
        if (m_notifyUrl.empty())
            ShowMain();
        else
            OpenUrl(m_notifyUrl);
    }

    void MainWindow::UpdateList()
    {
        std::vector<Job> jobs = m_jobs;
        std::stable_sort(jobs.begin(), jobs.end(), [this](const Job& a, const Job& b)
        {
            const Job& l = m_sortAscending ? a : b;
            const Job& r = m_sortAscending ? b : a;
            switch (m_sortColumn)
            {
            case SortColumn::NAME:      return lstrcmp(l.name.c_str(), r.name.c_str()) < 0;
            case SortColumn::STATUS:    return lstrcmp(l.status.c_str(), r.status.c_str()) < 0;
            case SortColumn::TIMESTAMP: return ToTicks(l.timestamp) < ToTicks(r.timestamp);
            default:                    return false;
            }
        });

        std::set<JobId> selected;
        for (const Job& j : GetSelectedJobs())
            selected.insert(GetId(j));

        // Replacing the focused row would move the focus out of the list
        const auto xamlRoot = Root().XamlRoot();
        const bool rowFocused = xamlRoot && Input::FocusManager::GetFocusedElement(xamlRoot).try_as<ListViewItem>();
        bool changed = false;

        for (int g = 0; g < static_cast<int>(m_groups.size()); ++g)
        {
            const auto items = m_groups[g]->Items();

            std::vector<IInspectable> newItems;
            if (!m_groups[g]->IsCollapsed())
            {
                for (const Job& j : jobs)
                {
                    if (j.iGroupId == g && IsShown(j))
                        newItems.push_back(make<JobItem>(j, IsIgnored(j), GetIcon(j.iIcon)));
                }
            }

            // Leave the group alone if nothing has changed, to keep the scroll position
            const bool same = std::equal(begin(items), end(items), newItems.begin(), newItems.end(), [](IInspectable const& a, IInspectable const& b)
            {
                return get_self<JobItem>(a.as<RadBuildStatus::JobItem>())->IsSame(*get_self<JobItem>(b.as<RadBuildStatus::JobItem>()));
            });
            if (same)
                continue;

            changed = true;
            items.ReplaceAll(newItems);
            for (const IInspectable& item : newItems)
            {
                if (selected.find(GetId(get_self<JobItem>(item.as<RadBuildStatus::JobItem>())->GetJob())) != selected.end())
                    JobList().SelectedItems().Append(item);
            }
        }

        if (changed && rowFocused)
        {
            JobList().UpdateLayout();
            JobList().Focus(FocusState::Programmatic);
        }
    }

    void MainWindow::UpdateIcon()
    {
        std::map<DWORD, int> counts;
        for (const Job& j : m_jobs)
        {
            if (IsIgnored(j))
                continue;
            ++counts[j.iIcon];
        }

        const DWORD icon = GetSummaryIcon(counts);
        for (const DWORD size : { ICON_SMALL, ICON_BIG })
            SendMessage(m_hWnd, WM_SETICON, size, (LPARAM) LoadIconImage(GetInstance(), MAKEINTRESOURCE(icon), size));

        m_trayTitle = APP_NAME;
        m_summary.clear();
        for (const auto& line : SUMMARY_LINES)
        {
            const auto it = counts.find(line.icon);
            if (it != counts.end())
                m_summary.emplace_back(line.icon, Format(line.text, it->second));
        }

        // Not shown, see ShowTip, but it is still what a screen reader reads
        for (const auto& line : m_summary)
            m_trayTitle += L"\n" + line.second;
        m_trayTitle.resize(std::min<size_t>(m_trayTitle.size(), ARRAYSIZE(NOTIFYICONDATA::szTip) - 1));
        m_trayIcon.SetTitle(m_trayTitle.c_str());
        m_trayIcon.Update();

        if (m_tip && m_tip.AppWindow().IsVisible())
            ShowTip();
    }

    // Shown in place of the standard tooltip, which can't have images
    void MainWindow::ShowTip()
    {
        if (m_closed)
            return;

        NOTIFYICONIDENTIFIER id = { sizeof(id) };
        id.hWnd = m_hWnd;
        RECT icon = {};
        if (FAILED(Shell_NotifyIconGetRect(&id, &icon)))
            return;

        HWND hWnd = NULL;
        if (!m_tip)
        {
            m_tip = Window();
            m_tip.SystemBackdrop(Media::DesktopAcrylicBackdrop());
            m_tip.AppWindow().IsShownInSwitchers(false);
            if (const auto presenter = m_tip.AppWindow().Presenter().try_as<Microsoft::UI::Windowing::OverlappedPresenter>())
            {
                presenter.IsAlwaysOnTop(true);
                presenter.IsResizable(false);
                presenter.SetBorderAndTitleBar(false, false);
            }
            check_hresult(m_tip.try_as<::IWindowNative>()->get_WindowHandle(&hWnd));
            SetWindowLongPtr(hWnd, GWL_EXSTYLE, GetWindowLongPtr(hWnd, GWL_EXSTYLE) | WS_EX_NOACTIVATE);
            // The presenter leaves a dialog frame behind
            SetWindowLongPtr(hWnd, GWL_STYLE, GetWindowLongPtr(hWnd, GWL_STYLE) & ~(WS_CAPTION | WS_THICKFRAME));
            SetWindowPos(hWnd, NULL, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
            const DWM_WINDOW_CORNER_PREFERENCE corners = DWMWCP_ROUNDSMALL; // Ignored by Windows 10
            DwmSetWindowAttribute(hWnd, DWMWA_WINDOW_CORNER_PREFERENCE, &corners, sizeof(corners));
        }
        else
            check_hresult(m_tip.try_as<::IWindowNative>()->get_WindowHandle(&hWnd));

        StackPanel panel;
        panel.Padding(ThicknessHelper::FromLengths(12, 8, 12, 10));
        panel.Spacing(4);
        TextBlock title;
        title.Text(APP_NAME);
        title.FontWeight({ 600 });
        panel.Children().Append(title);
        for (const auto& line : m_summary)
        {
            Image image;
            image.Source(GetIcon(line.first));
            image.Width(16);
            image.Height(16);
            TextBlock text;
            text.Text(line.second);
            StackPanel row;
            row.Orientation(Orientation::Horizontal);
            row.Spacing(8);
            row.Children().Append(image);
            row.Children().Append(text);
            panel.Children().Append(row);
        }
        m_tip.Content(panel);

        // Move to the right monitor first, for its DPI
        SetWindowPos(hWnd, NULL, icon.left, icon.top, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        const double scale = GetDpiForWindow(hWnd) / double(USER_DEFAULT_SCREEN_DPI);
        const float infinity = std::numeric_limits<float>::infinity();
        panel.Measure({ infinity, infinity });
        const auto desired = panel.DesiredSize();
        m_tip.AppWindow().Resize({ static_cast<int32_t>(std::ceil(desired.Width * scale)), static_cast<int32_t>(std::ceil(desired.Height * scale)) });

        // Centred above the icon, or below if there is no room
        const auto size = m_tip.AppWindow().Size();
        const int gap = static_cast<int>(8 * scale);
        MONITORINFO mi = { sizeof(mi) };
        GetMonitorInfo(MonitorFromRect(&icon, MONITOR_DEFAULTTONEAREST), &mi);
        const RECT& work = mi.rcWork;
        int y = icon.top - gap - size.Height;
        if (y < work.top)
            y = icon.bottom + gap;
        const int x = (icon.left + icon.right - size.Width) / 2;
        SetWindowPos(hWnd, HWND_TOPMOST,
            std::max<int>(work.left, std::min<int>(x, work.right - size.Width)),
            std::max<int>(work.top, std::min<int>(y, work.bottom - size.Height)),
            0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
        m_tip.AppWindow().Show(false);
    }

    void MainWindow::HideTip()
    {
        if (m_tip && !m_closed)
            m_tip.AppWindow().Hide();
    }

    void MainWindow::UpdateHeaders()
    {
        const auto update = [this](Button const& button, LPCWSTR text, SortColumn column)
        {
            std::wstring s = text;
            if (m_sortColumn == column)
                s += m_sortAscending ? L" \u25B2" : L" \u25BC";
            button.Content(box_value(s));
        };
        update(NameHeader(), L"Name", SortColumn::NAME);
        update(StatusHeader(), L"Status", SortColumn::STATUS);
        update(TimestampHeader(), L"Timestamp", SortColumn::TIMESTAMP);
    }

    std::vector<Job> MainWindow::GetSelectedJobs()
    {
        std::vector<Job> jobs;
        for (const auto& item : JobList().SelectedItems())
        {
            if (const auto job = item.try_as<RadBuildStatus::JobItem>())
                jobs.push_back(get_self<JobItem>(job)->GetJob());
        }
        return jobs;
    }

    Media::ImageSource MainWindow::GetIcon(DWORD id)
    {
        if (id == IDI_MAIN)
            id = IDI_ICON_INFO; // A service that could not be read

        const auto it = m_icons.find(id);
        if (it != m_icons.end())
            return it->second;
        return m_icons.emplace(id, CreateIconImage(id)).first->second;
    }

    void MainWindow::Root_Loaded(IInspectable const&, RoutedEventArgs const&)
    {
        JobList().Focus(FocusState::Programmatic);
        if (m_aboutPending)
        {
            m_aboutPending = false;
            ShowAbout();
        }
    }

    void MainWindow::Root_SizeChanged(IInspectable const&, SizeChangedEventArgs const& e)
    {
        const bool wide = e.NewSize().Width >= WIDE_LAYOUT_WIDTH;
        const auto itemTemplate = Root().Resources().Lookup(box_value(wide ? L"WideTemplate" : L"NarrowTemplate")).as<DataTemplate>();
        if (JobList().ItemTemplate() == itemTemplate)
            return;

        JobList().ItemTemplate(itemTemplate);
        TimestampColumn().Width(GridLengthHelper::FromPixels(wide ? 160 : 0));
        TimestampHeader().Visibility(wide ? Visibility::Visible : Visibility::Collapsed);
    }

    void MainWindow::Header_Click(IInspectable const& sender, RoutedEventArgs const&)
    {
        const SortColumn column = sender == NameHeader() ? SortColumn::NAME
            : sender == StatusHeader() ? SortColumn::STATUS
            : SortColumn::TIMESTAMP;
        m_sortAscending = m_sortColumn == column ? !m_sortAscending : true;
        m_sortColumn = column;
        UpdateHeaders();
        UpdateList();
    }

    void MainWindow::Group_Click(IInspectable const& sender, RoutedEventArgs const&)
    {
        get_self<JobGroup>(sender.as<Button>().Tag().as<RadBuildStatus::JobGroup>())->ToggleCollapsed();
        UpdateList();
    }

    void MainWindow::Goto_Click(IInspectable const&, RoutedEventArgs const&)
    {
        for (const Job& j : GetSelectedJobs())
            OpenUrl(j.url);
    }

    void MainWindow::Ignore_Click(IInspectable const&, RoutedEventArgs const&)
    {
        // The menu item has already been toggled
        const bool ignore = IgnoreItem().IsChecked();
        for (const Job& j : GetSelectedJobs())
        {
            if (ignore)
                m_ignored.insert(GetId(j));
            else
                m_ignored.erase(GetId(j));

            // Errors are only ignored until the app is closed, so that later ones aren't hidden
            if (j.iIcon != IDI_MAIN)
            {
                const std::wstring& key = m_services[j.iGroupId].key;
                std::set<std::wstring> names = LoadIgnored(key);
                if (ignore)
                    names.insert(j.name);
                else
                    names.erase(j.name);
                SaveIgnored(key, names);
            }
        }
        m_listChanged = true; // Continued in ItemMenu_Closed
    }

    void MainWindow::ItemMenu_Closed(IInspectable const&, IInspectable const&)
    {
        if (!m_listChanged)
            return;
        m_listChanged = false;

        // Queued so that the menu has returned the focus to the row before the row is replaced
        DispatcherQueue().TryEnqueue([strong = get_strong()]
        {
            if (strong->m_closed)
                return;
            strong->UpdateList();
            strong->UpdateIcon();
        });
    }

    void MainWindow::Failures_Click(IInspectable const&, RoutedEventArgs const&)
    {
        m_failuresOnly = FailuresItem().IsChecked();
        ApplyFailuresOnly();
        m_listChanged = true;   // Continued in ItemMenu_Closed
        try
        {
            SaveFailuresOnly(m_failuresOnly);
        }
        catch (const std::exception& e)
        {
            RadLogA(LogLevel::LOG_DEBUG, e.what(), SRC_LOC_A);  // Only until it is restarted
        }
    }

    void MainWindow::Settings_Click(IInspectable const&, RoutedEventArgs const&)
    {
        ShowSettings();
    }

    void MainWindow::Refresh_Click(IInspectable const&, RoutedEventArgs const&)
    {
        Refresh();
    }

    void MainWindow::Refresh_Invoked(Input::KeyboardAccelerator const&, Input::KeyboardAcceleratorInvokedEventArgs const& e)
    {
        e.Handled(true);
        Refresh();
    }

    void MainWindow::JobList_DoubleTapped(IInspectable const&, Input::DoubleTappedRoutedEventArgs const& e)
    {
        const auto element = e.OriginalSource().try_as<FrameworkElement>();
        const auto item = element ? element.DataContext().try_as<RadBuildStatus::JobItem>() : nullptr;
        if (item)
            OpenUrl(get_self<JobItem>(item)->GetJob().url);
    }

    void MainWindow::JobList_ContextRequested(UIElement const&, Input::ContextRequestedEventArgs const& e)
    {
        const auto list = JobList();
        Windows::Foundation::Point point = {};
        const bool hasPoint = e.TryGetPosition(list, point);

        // Right clicking outside of the selection selects just that item
        if (const auto element = e.OriginalSource().try_as<FrameworkElement>(); element && hasPoint)
        {
            const auto item = element.DataContext().try_as<RadBuildStatus::JobItem>();
            uint32_t index = 0;
            if (item && !list.SelectedItems().IndexOf(item, index))
                list.SelectedItem(item);
        }

        const std::vector<Job> selected = GetSelectedJobs();
        GotoItem().IsEnabled(!selected.empty());
        IgnoreItem().IsEnabled(!selected.empty());
        IgnoreItem().IsChecked(std::any_of(selected.begin(), selected.end(), [this](const Job& j) { return IsIgnored(j); }));

        if (hasPoint)
            ItemMenu().ShowAt(list, point);
        else
            ItemMenu().ShowAt(list);
        e.Handled(true);
    }
}
