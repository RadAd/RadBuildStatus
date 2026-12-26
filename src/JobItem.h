#pragma once

#include "JobItem.g.h"
#include "JobGroup.g.h"
#include "Job.h"

namespace winrt::RadBuildStatus::implementation
{
    struct JobItem : JobItemT<JobItem>
    {
        JobItem(const Job& job, bool ignored, Microsoft::UI::Xaml::Media::ImageSource const& icon);

        hstring Name() const { return hstring(m_job.name); }
        hstring Status() const { return hstring(m_job.status); }
        hstring Timestamp() const { return m_timestamp; }
        hstring Description() const;
        double Opacity() const { return m_ignored ? 0.5 : 1.0; }
        Microsoft::UI::Xaml::Media::ImageSource Icon() const { return m_icon; }

        const Job& GetJob() const { return m_job; }
        bool IsSame(const JobItem& other) const;

    private:
        Job m_job;
        bool m_ignored;
        hstring m_timestamp;
        Microsoft::UI::Xaml::Media::ImageSource m_icon;
    };

    struct JobGroup : JobGroupT<JobGroup>
    {
        JobGroup(hstring const& name) : m_name(name) {}

        hstring Name() const { return m_name; }
        hstring Glyph() const { return m_collapsed ? L"\uE76C" : L"\uE70D"; }   // ChevronRight : ChevronDown
        Windows::Foundation::Collections::IObservableVector<Windows::Foundation::IInspectable> Items() const { return m_items; }

        hstring Checked() const { return m_checked; }

        event_token PropertyChanged(Microsoft::UI::Xaml::Data::PropertyChangedEventHandler const& handler) { return m_propertyChanged.add(handler); }
        void PropertyChanged(event_token const& token) noexcept { m_propertyChanged.remove(token); }

        bool IsCollapsed() const { return m_collapsed; }
        void ToggleCollapsed();

        const SYSTEMTIME& GetReadTime() const { return m_readTime; }
        // When it was last read, and whether it has failed since
        void SetReadTime(const SYSTEMTIME& readTime, bool failed);
        void UpdateChecked();   // The text depends on the current date

    private:
        hstring m_name;
        bool m_collapsed = false;
        SYSTEMTIME m_readTime = {};     // Local, or zero if it hasn't been
        bool m_failed = false;
        hstring m_checked;
        Windows::Foundation::Collections::IObservableVector<Windows::Foundation::IInspectable> m_items{ single_threaded_observable_vector<Windows::Foundation::IInspectable>() };
        event<Microsoft::UI::Xaml::Data::PropertyChangedEventHandler> m_propertyChanged;
    };
}
