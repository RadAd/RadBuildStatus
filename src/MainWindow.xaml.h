#pragma once

#include "MainWindow.g.h"

#include <map>
#include <set>
#include <string>
#include <vector>

#include "Job.h"
#include "Retry.h"
#include "JobItem.h"
#include "Rad/TrayIconHandler.h"

namespace winrt::RadBuildStatus::implementation
{
    struct MainWindow : MainWindowT<MainWindow>
    {
        MainWindow() = default;

        void InitializeComponent();

        void Root_Loaded(Windows::Foundation::IInspectable const& sender, Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void Root_SizeChanged(Windows::Foundation::IInspectable const& sender, Microsoft::UI::Xaml::SizeChangedEventArgs const& e);
        void Header_Click(Windows::Foundation::IInspectable const& sender, Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void Group_Click(Windows::Foundation::IInspectable const& sender, Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void ItemMenu_Closed(Windows::Foundation::IInspectable const& sender, Windows::Foundation::IInspectable const& e);
        void Goto_Click(Windows::Foundation::IInspectable const& sender, Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void Ignore_Click(Windows::Foundation::IInspectable const& sender, Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void Failures_Click(Windows::Foundation::IInspectable const& sender, Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void Settings_Click(Windows::Foundation::IInspectable const& sender, Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void Refresh_Click(Windows::Foundation::IInspectable const& sender, Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void Refresh_Invoked(Microsoft::UI::Xaml::Input::KeyboardAccelerator const& sender, Microsoft::UI::Xaml::Input::KeyboardAcceleratorInvokedEventArgs const& e);
        void JobList_DoubleTapped(Windows::Foundation::IInspectable const& sender, Microsoft::UI::Xaml::Input::DoubleTappedRoutedEventArgs const& e);
        void JobList_ContextRequested(Microsoft::UI::Xaml::UIElement const& sender, Microsoft::UI::Xaml::Input::ContextRequestedEventArgs const& e);

    private:
        enum class SortColumn { NONE, NAME, STATUS, TIMESTAMP };

        typedef std::pair<std::wstring, int> JobId;
        static JobId GetId(const Job& j) { return { j.name, j.iGroupId }; }
        bool IsIgnored(const Job& j) const { return m_ignored.find(GetId(j)) != m_ignored.end(); }

        static LRESULT CALLBACK SubclassProc(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam, UINT_PTR uIdSubclass, DWORD_PTR dwRefData);
        void OnTrayMenu(int x, int y);
        void OnTrayCommand(int id);

        void LoadPosition();
        void ReloadServices();
        void SavePosition() const;
        void ShowMain();
        fire_and_forget ShowAbout();
        void ShowSettings();
        void ApplyOptions();
        void ApplyFailuresOnly();
        bool IsShown(const Job& j) const;
        void Refresh(bool scheduled = false);
        void RetryDue();
        void ScheduleRetry();
        void StartRefresh(const Service& s);
        fire_and_forget RefreshService(Service service);
        void UpdateChecked();
        void FindUnavailable(int group, const std::vector<Job>& jobs, bool unavailable);
        void FindChanges(const std::vector<Job>& jobs);
        void NotifyChanges();
        void OnNotificationClick();
        void UpdateList();
        void UpdateIcon();
        void UpdateHeaders();
        void ShowTip();
        void HideTip();
        std::vector<Job> GetSelectedJobs();
        Microsoft::UI::Xaml::Media::ImageSource GetIcon(DWORD id);

        HWND m_hWnd = NULL;
        bool m_shown = false;
        bool m_closed = false;
        std::set<int> m_refreshing; // Groups still loading
        std::map<int, Retry> m_retries; // Groups that have failed
        std::map<int, int> m_failures;  // How many times in a row each group couldn't be read
        std::map<int, ULONGLONG> m_refreshed;   // When each group last started loading
        int m_generation = 0;       // Changes when the services are reloaded
        bool m_aboutPending = false;
        bool m_aboutOpen = false;
        bool m_listChanged = false; // By a menu that is still open
        bool m_failuresOnly = false;
        int m_interval = 5;         // Minutes between refreshes

        std::vector<Service> m_services;
        std::vector<Job> m_jobs;
        std::set<JobId> m_ignored;
        std::map<JobId, DWORD> m_results;   // Icon of the last finished build, or 0 if there hasn't been one

        struct Change
        {
            enum Kind { UNAVAILABLE, FAILED, FIXED } kind;  // The first is a service, and the others are builds
            std::wstring name;
            std::wstring url;
        };
        std::vector<Change> m_changes;  // Not notified yet
        std::wstring m_notifyUrl;       // Opened by clicking the notification, or empty to show the list
        ULONGLONG m_notifyTime = 0;     // When the notification on screen was shown, or 0
        std::vector<com_ptr<JobGroup>> m_groups;
        std::map<DWORD, Microsoft::UI::Xaml::Media::ImageSource> m_icons;
        SortColumn m_sortColumn = SortColumn::NONE;
        bool m_sortAscending = true;

        TrayIconHandler m_trayIcon{ TEXT("Rad Build Status") };
        std::wstring m_trayTitle;
        std::vector<std::pair<DWORD, std::wstring>> m_summary;  // Icon and text
        Microsoft::UI::Xaml::Window m_tip{ nullptr };
        Microsoft::UI::Xaml::Window m_settings{ nullptr };
        Microsoft::UI::Dispatching::DispatcherQueueTimer m_timer{ nullptr };
        Microsoft::UI::Dispatching::DispatcherQueueTimer m_notifyTimer{ nullptr };
        Microsoft::UI::Dispatching::DispatcherQueueTimer m_retryTimer{ nullptr };
    };
}

namespace winrt::RadBuildStatus::factory_implementation
{
    struct MainWindow : MainWindowT<MainWindow, implementation::MainWindow>
    {
    };
}
