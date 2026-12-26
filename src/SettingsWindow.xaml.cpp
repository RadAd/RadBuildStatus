#include "pch.h"
#include "SettingsWindow.xaml.h"
#if __has_include("SettingsWindow.g.cpp")
#include "SettingsWindow.g.cpp"
#endif

#include <algorithm>
#include <cmath>
#include <optional>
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

    // NumberBox only updates its value when it loses the focus, so read what has been typed
    std::optional<int> ReadNumber(NumberBox const& box)
    {
        const auto input = FindTextBox(box);
        const auto parser = box.NumberFormatter().try_as<winrt::Windows::Globalization::NumberFormatting::INumberParser>();
        if (!input || !parser)
            return {};
        const auto value = parser.ParseDouble(Trim(std::wstring(input.Text())));
        if (!value)
            return {};
        return static_cast<int>(std::clamp(value.Value(), box.Minimum(), box.Maximum()));
    }

    bool IsWebUrl(const std::wstring& url)
    {
        return _wcsnicmp(url.c_str(), L"https://", 8) == 0 || _wcsnicmp(url.c_str(), L"http://", 7) == 0;
    }

    void TrimService(Service& s)
    {
        s.name = Trim(s.name);
        s.url = Trim(s.url);
        GetToken(s) = Trim(GetToken(s));
    }

    // Returns null if there is nothing wrong
    LPCWSTR GetError(const Service& s)
    {
        if (s.name.empty())
            return L"Enter a name.";
        if (s.type == ServiceType::NONE)
            return L"Choose a type.";
        if (!IsWebUrl(s.url))
            return L"Enter a URL starting with https:// or http://";
        return nullptr;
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
        const int height = std::min<int>(MulDiv(650, dpi, USER_DEFAULT_SCREEN_DPI), work.Height);
        appWindow.MoveAndResize({ work.X + (work.Width - width) / 2, work.Y + (work.Height - height) / 2, width, height });

        Closed([weak = get_weak()](auto&&, auto&&)
        {
            if (const auto self = weak.get())
                self->m_closed = true;
        });

        m_options = LoadOptions();
        StartupBox().IsChecked(m_options.startup);
        IntervalBox().Minimum(MIN_INTERVAL);
        IntervalBox().Maximum(MAX_INTERVAL);
        IntervalBox().Value(m_options.interval);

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
        ClearTest();
        Service* const s = GetSelected();
        m_formIndex = s ? ServiceList().SelectedIndex() : -1;
        RemoveButton().IsEnabled(s != nullptr);
        UpButton().IsEnabled(m_formIndex > 0);
        DownButton().IsEnabled(s && m_formIndex + 1 < static_cast<int>(m_services.size()));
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
        UpdateType(*s);
        m_updating = false;
    }

    void SettingsWindow::UpdateType(const Service& s)
    {
        const ServiceType type = s.type;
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
        TokenBox().PlaceholderText(s.badToken ? L"Enter it again, as it can't be read on this computer" : type == ServiceType::GITHUB ? L"Recommended, as GitHub limits requests without one" : L"");
        DaysBox().Visibility(type == ServiceType::GITHUB ? Visibility::Visible : Visibility::Collapsed);
    }

    // The box can lose the focus after another service has been selected
    void SettingsWindow::CommitDays()
    {
        if (m_formIndex < 0 || m_formIndex >= static_cast<int>(m_services.size()) || m_services[m_formIndex].type != ServiceType::GITHUB)
            return;
        if (const auto value = ReadNumber(DaysBox()))
            m_services[m_formIndex].days = *value;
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

    void SettingsWindow::MoveSelected(int offset)
    {
        const int from = ServiceList().SelectedIndex();
        const int to = from + offset;
        if (!GetSelected() || to < 0 || to >= static_cast<int>(m_services.size()))
            return;

        CommitDays();
        std::swap(m_services[from], m_services[to]);
        for (const int i : { from, to })
            ServiceList().Items().GetAt(i).as<TextBlock>().Text(m_services[i].name);
        m_formIndex = to;   // The form still shows the same service
        ServiceList().SelectedIndex(to);
        ServiceList().ScrollIntoView(ServiceList().SelectedItem());
    }

    void SettingsWindow::Up_Click(IInspectable const&, RoutedEventArgs const&)
    {
        MoveSelected(-1);
    }

    void SettingsWindow::Down_Click(IInspectable const&, RoutedEventArgs const&)
    {
        MoveSelected(1);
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
        s->badToken = false;
        TokenBox().Password(L"");
        ClearTest();
        UpdateType(*s);
    }

    void SettingsWindow::UrlBox_TextChanged(IInspectable const&, TextChangedEventArgs const&)
    {
        Service* const s = GetSelected();
        if (m_updating || !s || s->url == UrlBox().Text())
            return;
        s->url = UrlBox().Text();
        ClearTest();
    }

    void SettingsWindow::TokenBox_PasswordChanged(IInspectable const&, RoutedEventArgs const&)
    {
        Service* const s = GetSelected();
        if (m_updating || !s || GetToken(*s) == TokenBox().Password())
            return;
        GetToken(*s) = TokenBox().Password();
        s->badToken = false;
        UpdateType(*s);
        ClearTest();
    }

    void SettingsWindow::DaysBox_ValueChanged(NumberBox const&, NumberBoxValueChangedEventArgs const& e)
    {
        if (m_updating || m_formIndex < 0)
            return;
        Service* const s = &m_services[m_formIndex];
        if (std::isnan(e.NewValue()))
            DaysBox().Value(s->days);   // It was cleared
        else if (s->days != static_cast<int>(e.NewValue()))
        {
            s->days = static_cast<int>(e.NewValue());
            ClearTest();
        }
    }

    void SettingsWindow::ClearTest()
    {
        ++m_test;
        TestProgress().IsActive(false);
        TestBar().IsOpen(false);
    }

    // Tries the service as it is in the form, without saving it
    fire_and_forget SettingsWindow::Test_Click(IInspectable const&, RoutedEventArgs const&)
    {
        if (TestProgress().IsActive())  // Not disabled, as that would move the focus to Save
            co_return;

        const auto lifetime = get_strong();
        CommitDays();
        ClearTest();
        if (!GetSelected())
            co_return;

        const auto showResult = [this](const TestResult& result)
        {
            TestBar().Severity(result.ok ? InfoBarSeverity::Success : InfoBarSeverity::Error);
            TestBar().Message(result.message);
            TestBar().IsOpen(true);
            TestBar().UpdateLayout();
            TestBar().StartBringIntoView();
        };

        Service service = *GetSelected();
        TrimService(service);
        if (const LPCWSTR error = GetError(service))
        {
            showResult({ false, error });
            co_return;
        }

        TestProgress().IsActive(true);
        const int test = m_test;
        const auto dispatcher = DispatcherQueue();

        co_await resume_background();

        const TestResult result = TestService(service);

        // If this fails the application is closing
        dispatcher.TryEnqueue([this, lifetime, test, showResult, result]
        {
            if (m_closed || test != m_test)
                return;
            ClearTest();
            showResult(result);
        });
    }

    void SettingsWindow::Save_Click(IInspectable const&, RoutedEventArgs const&)
    {
        ErrorBar().IsOpen(false);
        CommitDays();

        for (size_t i = 0; i < m_services.size(); ++i)
        {
            Service& s = m_services[i];
            TrimService(s);
            const LPCWSTR error = GetError(s);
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

            Options options = m_options;
            options.startup = StartupBox().IsChecked().GetBoolean();
            options.interval = ReadNumber(IntervalBox()).value_or(m_options.interval);
            SaveOptions(m_options, options);
            m_options = options;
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
