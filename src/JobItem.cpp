#include "pch.h"
#include "JobItem.h"
#if __has_include("JobItem.g.cpp")
#include "JobItem.g.cpp"
#endif
#if __has_include("JobGroup.g.cpp")
#include "JobGroup.g.cpp"
#endif

using namespace winrt;
using namespace Microsoft::UI::Xaml;

namespace
{
    std::wstring FormatTimestamp(const SYSTEMTIME& timestamp)
    {
        if (timestamp.wYear == 0)
            return {};

        WCHAR date[100] = L"";
        WCHAR time[100] = L"";
        GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, DATE_SHORTDATE, &timestamp, nullptr, date, ARRAYSIZE(date), nullptr);
        GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, 0, &timestamp, nullptr, time, ARRAYSIZE(time));
        return std::wstring(date) + L' ' + time;
    }
}

namespace winrt::RadBuildStatus::implementation
{
    JobItem::JobItem(const Job& job, bool ignored, Media::ImageSource const& icon)
        : m_job(job), m_ignored(ignored), m_timestamp(FormatTimestamp(job.timestamp)), m_icon(icon)
    {
    }

    hstring JobItem::Description() const
    {
        std::wstring s = m_job.name;
        if (!m_job.status.empty())
            s += L"\n" + m_job.status;
        if (!m_timestamp.empty())
            s += L"\n" + m_timestamp;
        return hstring(s);
    }

    bool JobItem::IsSame(const JobItem& other) const
    {
        return m_job.name == other.m_job.name
            && m_job.status == other.m_job.status
            && m_job.url == other.m_job.url
            && m_job.iIcon == other.m_job.iIcon
            && m_ignored == other.m_ignored
            && m_timestamp == other.m_timestamp;
    }

    void JobGroup::SetReadTime(const SYSTEMTIME& readTime, bool failed)
    {
        m_readTime = readTime;
        m_failed = failed;
        UpdateChecked();
    }

    void JobGroup::UpdateChecked()
    {
        std::wstring checked;
        if (m_readTime.wYear != 0)
        {
            SYSTEMTIME now = {};
            GetLocalTime(&now);
            WCHAR date[100] = L"";
            WCHAR time[100] = L"";
            if (now.wYear != m_readTime.wYear || now.wMonth != m_readTime.wMonth || now.wDay != m_readTime.wDay)
                GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, DATE_SHORTDATE, &m_readTime, nullptr, date, ARRAYSIZE(date), nullptr);
            GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, &m_readTime, nullptr, time, ARRAYSIZE(time));
            checked = std::wstring(m_failed ? L"Not updated since " : L"Checked ") + date + (date[0] ? L" " : L"") + time;
        }
        if (m_checked == checked)
            return;
        m_checked = checked;
        m_propertyChanged(*this, Data::PropertyChangedEventArgs{ L"Checked" });
    }

    void JobGroup::ToggleCollapsed()
    {
        m_collapsed = !m_collapsed;
        m_propertyChanged(*this, Data::PropertyChangedEventArgs{ L"Glyph" });
    }
}
