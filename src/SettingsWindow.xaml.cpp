#include "pch.h"
#include "SettingsWindow.xaml.h"
#if __has_include("SettingsWindow.g.cpp")
#include "SettingsWindow.g.cpp"
#endif

#include <algorithm>
#include <cmath>
#include <microsoft.ui.xaml.window.h>
#include <winrt/Windows.Globalization.NumberFormatting.h>

#include "Services.h"
#include "Rad/WindowsPlus.h"
#include "../resource.h"

using namespace winrt;
using namespace Microsoft::UI::Xaml;
using namespace Microsoft::UI::Xaml::Controls;
using winrt::Windows::Foundation::IInspectable;

namespace
{
    // Same order as TypeBox
    constexpr struct { ServiceType type; LPCWSTR url; } TYPES[] = {
        { ServiceType::JENKINS,  L"https://SERVER/api/json" },
        { ServiceType::GITLAB,   L"https://SERVER/api/v4/projects/ID/pipelines" },
        { ServiceType::APPVEYOR, L"https://ci.appveyor.com/api/account/NAME/projects" },
        { ServiceType::GITHUB,   L"https://api.github.com/users/NAME/repos" },
    };

    std::wstring Trim(const std::wstring& s)
    {
        const size_t b = s.find_first_not_of(L" \t\r\n");
        return b == std::wstring::npos ? std::wstring() : s.substr(b, s.find_last_not_of(L" \t\r\n") - b + 1);
    }

    TextBox FindTextBox(DependencyObject const& parent)
    {
        const int count = Media::VisualTreeHelper::GetChildrenCount(parent);
        for (int i = 0; i < count; ++i)
        {
            const auto child = Media::VisualTreeHelper::GetChild(parent, i);
            const auto found = child.try_as<TextBox>();
            if (const auto box = found ? found : FindTextBox(child))
                return box;
        }
        return nullptr;
    }

    bool IsWebUrl(const std::wstring& url)
    {
        return _wcsnicmp(url.c_str(), L"https://", 8) == 0 || _wcsnicmp(url.c_str(), L"http://", 7) == 0;
    }
}

namespace winrt::RadBuildStatus::implementation
{
    void SettingsWindow::InitializeComponent()
    {
        SettingsWindowT::InitializeComponent();

        HWND hWnd = NULL;
        check_hresult(this->try_as<::IWindowNative>()->get_WindowHandle(&hWnd));
        for (const DWORD size : { ICON_SMALL, ICON_BIG })
            SendMessage(hWnd, WM_SETICON, size, (LPARAM) LoadIconImage(GetModuleHandle(nullptr), MAKEINTRESOURCE(IDI_MAIN), size));

        const auto appWindow = AppWindow();
        appWindow.TitleBar().PreferredTheme(Microsoft::UI::Windowing::TitleBarTheme::UseDefaultAppMode);
        if (const auto presenter = appWindow.Presenter().try_as<Microsoft::UI::Windowing::OverlappedPresenter>())
            presenter.IsAlwaysOnTop(true);  // As the main window is

        const auto work = Microsoft::UI::Windowing::DisplayArea::GetFromWindowId(appWindow.Id(), Microsoft::UI::Windowing::DisplayAreaFallback::Nearest).WorkArea();
        const UINT dpi = GetDpiForWindow(hWnd);
        const int width = std::min<int>(MulDiv(680, dpi, USER_DEFAULT_SCREEN_DPI), work.Width);
        const int height = std::min<int>(MulDiv(540, dpi, USER_DEFAULT_SCREEN_DPI), work.Height);
        appWindow.MoveAndResize({ work.X + (work.Width - width) / 2, work.Y + (work.Height - height) / 2, width, height });

        m_original = LoadServices();
        m_services = m_original;
        for (const Service& s : m_services)
            AddItem(s);
        if (!m_services.empty())
            ServiceList().SelectedIndex(0);
        UpdateForm();
    }

    Service* SettingsWindow::GetSelected()
    {
        const int index = ServiceList().SelectedIndex();
        return index >= 0 && index < static_cast<int>(m_services.size()) ? &m_services[index] : nullptr;
    }

    void SettingsWindow::AddItem(const Service& s)
    {
        TextBlock item;
        item.Text(s.name);
        item.TextTrimming(TextTrimming::CharacterEllipsis);
        ServiceList().Items().Append(item);
    }

    void SettingsWindow::UpdateForm()
    {
        CommitDays();
        Service* const s = GetSelected();
        m_formIndex = s ? ServiceList().SelectedIndex() : -1;
        RemoveButton().IsEnabled(s != nullptr);
        Form().Visibility(s ? Visibility::Visible : Visibility::Collapsed);
        if (!s)
            return;

        m_updating = true;
        NameBox().Text(s->name);
        int type = -1;
        for (int i = 0; i < static_cast<int>(ARRAYSIZE(TYPES)); ++i)
        {
            if (TYPES[i].type == s->type)
                type = i;
        }
        TypeBox().SelectedIndex(type);
        UrlBox().Text(s->url);
        TokenBox().Password(GetToken(*s));
        DaysBox().Value(std::nan(""));   // Discard any text, even if the value is the same
        DaysBox().Value(s->days);
        UpdateType(s->type);
        m_updating = false;
    }

    void SettingsWindow::UpdateType(ServiceType type)
    {
        std::wstring hint;
        for (const auto& t : TYPES)
        {
            if (t.type == type)
                hint = std::wstring(L"For example ") + t.url;
        }
        if (type == ServiceType::GITHUB)
            hint += L"\nor https://api.github.com/user/repos for everything the token can access";
        UrlHint().Text(hint);

        TokenBox().Visibility(type == ServiceType::JENKINS ? Visibility::Collapsed : Visibility::Visible);
        TokenBox().PlaceholderText(type == ServiceType::GITHUB ? L"Recommended, as GitHub limits requests without one" : L"");
        DaysBox().Visibility(type == ServiceType::GITHUB ? Visibility::Visible : Visibility::Collapsed);
    }

    // NumberBox only updates its value when it loses the focus, which can be after another service is selected
    void SettingsWindow::CommitDays()
    {
        if (m_formIndex < 0 || m_formIndex >= static_cast<int>(m_services.size()) || m_services[m_formIndex].type != ServiceType::GITHUB)
            return;
        const auto input = FindTextBox(DaysBox());
        const auto parser = DaysBox().NumberFormatter().try_as<winrt::Windows::Globalization::NumberFormatting::INumberParser>();
        if (!input || !parser)
            return;
        const auto value = parser.ParseDouble(Trim(std::wstring(input.Text())));
        if (value)
            m_services[m_formIndex].days = static_cast<int>(std::clamp(value.Value(), DaysBox().Minimum(), DaysBox().Maximum()));
    }

    void SettingsWindow::ShowError(hstring const& message)
    {
        ErrorBar().Message(message);
        ErrorBar().IsOpen(true);
    }

    void SettingsWindow::ServiceList_SelectionChanged(IInspectable const&, SelectionChangedEventArgs const&)
    {
        UpdateForm();
    }

    void SettingsWindow::Add_Click(IInspectable const&, RoutedEventArgs const&)
    {
        Service s = {};
        s.name = L"New service";
        s.type = ServiceType::JENKINS;
        s.days = 90;
        m_services.push_back(s);
        AddItem(s);
        ServiceList().SelectedIndex(static_cast<int>(m_services.size()) - 1);
        NameBox().Focus(FocusState::Programmatic);
        NameBox().SelectAll();
    }

    void SettingsWindow::Remove_Click(IInspectable const&, RoutedEventArgs const&)
    {
        const int index = ServiceList().SelectedIndex();
        if (!GetSelected())
            return;
        m_formIndex = -1;
        m_services.erase(m_services.begin() + index);
        ServiceList().Items().RemoveAt(index);
        ServiceList().SelectedIndex(std::min(index, static_cast<int>(m_services.size()) - 1));
        UpdateForm();
    }

    void SettingsWindow::NameBox_TextChanged(IInspectable const&, TextChangedEventArgs const&)
    {
        Service* const s = GetSelected();
        if (m_updating || !s)
            return;
        s->name = NameBox().Text();
        ServiceList().Items().GetAt(ServiceList().SelectedIndex()).as<TextBlock>().Text(s->name);
    }

    void SettingsWindow::TypeBox_SelectionChanged(IInspectable const&, SelectionChangedEventArgs const&)
    {
        Service* const s = GetSelected();
        const int index = TypeBox().SelectedIndex();
        if (m_updating || !s || index < 0 || TYPES[index].type == s->type)
            return;

        // A token for one type of service must not be sent to another
        s->type = TYPES[index].type;
        s->authorization.clear();
        s->token.clear();
        TokenBox().Password(L"");
        UpdateType(s->type);
    }

    void SettingsWindow::UrlBox_TextChanged(IInspectable const&, TextChangedEventArgs const&)
    {
        Service* const s = GetSelected();
        if (!m_updating && s)
            s->url = UrlBox().Text();
    }

    void SettingsWindow::TokenBox_PasswordChanged(IInspectable const&, RoutedEventArgs const&)
    {
        Service* const s = GetSelected();
        if (!m_updating && s)
            GetToken(*s) = TokenBox().Password();
    }

    void SettingsWindow::DaysBox_ValueChanged(NumberBox const&, NumberBoxValueChangedEventArgs const& e)
    {
        if (m_updating || m_formIndex < 0)
            return;
        Service* const s = &m_services[m_formIndex];
        if (std::isnan(e.NewValue()))
            DaysBox().Value(s->days);   // It was cleared
        else
            s->days = static_cast<int>(e.NewValue());
    }

    void SettingsWindow::Save_Click(IInspectable const&, RoutedEventArgs const&)
    {
        ErrorBar().IsOpen(false);
        CommitDays();

        for (size_t i = 0; i < m_services.size(); ++i)
        {
            Service& s = m_services[i];
            s.name = Trim(s.name);
            s.url = Trim(s.url);
            GetToken(s) = Trim(GetToken(s));

            LPCWSTR error = nullptr;
            if (s.name.empty())
                error = L"Enter a name.";
            else if (s.type == ServiceType::NONE)
                error = L"Choose a type.";
            else if (!IsWebUrl(s.url))
                error = L"Enter a URL starting with https:// or http://";
            if (error)
            {
                ServiceList().SelectedIndex(static_cast<int>(i));
                UpdateForm();
                ShowError(hstring(s.name.empty() ? error : s.name + L": " + error));
                return;
            }
        }

        try
        {
            SaveServices(m_original, m_services);
        }
        catch (const std::exception& e)
        {
            ShowError(L"The settings could not all be saved. " + to_hstring(e.what()));
            if (m_onSaved)
                m_onSaved();    // Some may have been
            return;
        }

        const auto lifetime = get_strong();
        if (m_onSaved)
            m_onSaved();
        Close();
    }

    void SettingsWindow::Cancel_Click(IInspectable const&, RoutedEventArgs const&)
    {
        Close();
    }
}
