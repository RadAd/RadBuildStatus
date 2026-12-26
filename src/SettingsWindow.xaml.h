#pragma once

#include "SettingsWindow.g.h"

#include <functional>
#include <vector>

#include "Job.h"
#include "Options.h"

namespace winrt::RadBuildStatus::implementation
{
    // Edits the list of services. Nothing is changed until Save is clicked.
    struct SettingsWindow : SettingsWindowT<SettingsWindow>
    {
        SettingsWindow() = default;

        void InitializeComponent();
        void SetOnSaved(std::function<void()> onSaved) { m_onSaved = std::move(onSaved); }

        void ServiceList_SelectionChanged(Windows::Foundation::IInspectable const& sender, Microsoft::UI::Xaml::Controls::SelectionChangedEventArgs const& e);
        void Add_Click(Windows::Foundation::IInspectable const& sender, Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void Remove_Click(Windows::Foundation::IInspectable const& sender, Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void Up_Click(Windows::Foundation::IInspectable const& sender, Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void Down_Click(Windows::Foundation::IInspectable const& sender, Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void NameBox_TextChanged(Windows::Foundation::IInspectable const& sender, Microsoft::UI::Xaml::Controls::TextChangedEventArgs const& e);
        void TypeBox_SelectionChanged(Windows::Foundation::IInspectable const& sender, Microsoft::UI::Xaml::Controls::SelectionChangedEventArgs const& e);
        void UrlBox_TextChanged(Windows::Foundation::IInspectable const& sender, Microsoft::UI::Xaml::Controls::TextChangedEventArgs const& e);
        void TokenBox_PasswordChanged(Windows::Foundation::IInspectable const& sender, Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void DaysBox_ValueChanged(Microsoft::UI::Xaml::Controls::NumberBox const& sender, Microsoft::UI::Xaml::Controls::NumberBoxValueChangedEventArgs const& e);
        fire_and_forget Test_Click(Windows::Foundation::IInspectable const& sender, Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void Save_Click(Windows::Foundation::IInspectable const& sender, Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void Cancel_Click(Windows::Foundation::IInspectable const& sender, Microsoft::UI::Xaml::RoutedEventArgs const& e);

    private:
        Service* GetSelected();
        void AddItem(const Service& s);
        void MoveSelected(int offset);
        void UpdateForm();
        void CommitDays();
        void ClearTest();
        void UpdateType(const Service& s);
        void ShowError(hstring const& message);

        std::vector<Service> m_original;
        std::vector<Service> m_services;    // Same order as ServiceList
        Options m_options;          // As saved
        std::function<void()> m_onSaved;
        int m_formIndex = -1;       // Service that the form is showing
        int m_test = 0;             // Changes when the result of a test is no longer wanted
        bool m_closed = false;
        bool m_updating = false;    // The form is being filled in, so ignore its events
    };
}

namespace winrt::RadBuildStatus::factory_implementation
{
    struct SettingsWindow : SettingsWindowT<SettingsWindow, implementation::SettingsWindow>
    {
    };
}
