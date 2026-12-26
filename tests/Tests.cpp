// Tests for reading the services and for the settings. Returns the number of checks that failed.
#include "Server.h"     // Before Windows.h

#include <algorithm>
#include <cstdio>
#include <ctime>

#include "../src/Job.h"
#include "../src/Options.h"
#include "../src/Retry.h"
#include "../src/Services.h"
#include "../resource.h"

namespace
{
    int s_checks = 0;
    int s_failed = 0;

    void Check(bool ok, const char* text, int line)
    {
        ++s_checks;
        if (ok)
            return;
        ++s_failed;
        printf("  FAILED line %d: %s\n", line, text);
    }
#define CHECK_TRUE(x) Check((x), #x, __LINE__)

    std::wstring Widen(const std::string& s)
    {
        return std::wstring(s.begin(), s.end());
    }

    Service MakeService(ServiceType type, const std::string& url, const std::wstring& token = {})
    {
        Service s = {};
        s.name = L"Test";
        s.type = type;
        s.url = Widen(url);
        GetToken(s) = token;
        s.days = 90;
        return s;
    }

    const Job* Find(const std::vector<Job>& jobs, const std::wstring& name)
    {
        const auto it = std::find_if(jobs.begin(), jobs.end(), [&name](const Job& j) { return j.name == name; });
        return it != jobs.end() ? &*it : nullptr;
    }

    // Icon of a job, or 0 if it isn't there
    DWORD Icon(const std::vector<Job>& jobs, const std::wstring& name)
    {
        const Job* const j = Find(jobs, name);
        return j ? j->iIcon : 0;
    }

    bool IsError(const std::vector<Job>& jobs)
    {
        return jobs.size() == 1 && jobs[0].iIcon == IDI_MAIN;
    }

    std::string HoursAgo(int hours)
    {
        const time_t t = time(nullptr) - hours * 3600;
        tm utc = {};
        gmtime_s(&utc, &t);
        char buf[32];
        strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &utc);
        return buf;
    }

    void TestJenkins()
    {
        Server server([](const Request& r) -> Response
        {
            if (r.path == "/jobs")
                return { R"({"jobs":[
                    {"name":"good","url":"u","lastBuild":{"result":"SUCCESS","timestamp":1700000000000}},
                    {"name":"bad","url":"u","lastBuild":{"result":"FAILURE","timestamp":1700000000000}},
                    {"name":"stopped","url":"u","lastBuild":{"result":"ABORTED","timestamp":null}},
                    {"name":"running","url":"u","lastBuild":{"result":null,"timestamp":1700000000000}},
                    {"name":"never","url":"u","lastBuild":null},
                    {"url":"u"}]})" };
            if (r.path == "/error")
                return { R"({"message":"denied"})" };
            if (r.path == "/html")
                return { "<html>Sign in</html>" };
            return { "", 401 };
        });

        const auto jobs = GetJobs(MakeService(ServiceType::JENKINS, server.Url() + "/jobs"));
        CHECK_TRUE(jobs.size() == 6);
        CHECK_TRUE(Icon(jobs, L"good") == IDI_ICON_OK);
        CHECK_TRUE(Icon(jobs, L"bad") == IDI_ICON_ERROR);
        CHECK_TRUE(Icon(jobs, L"stopped") == IDI_ICON_CANCELLED);
        CHECK_TRUE(Icon(jobs, L"running") == IDI_ICON_RUN);
        CHECK_TRUE(Icon(jobs, L"never") == IDI_ICON_INFO);
        CHECK_TRUE(IsError(GetJobs(MakeService(ServiceType::JENKINS, server.Url() + "/error"))));
        CHECK_TRUE(IsError(GetJobs(MakeService(ServiceType::JENKINS, server.Url() + "/html"))));
        CHECK_TRUE(IsError(GetJobs(MakeService(ServiceType::JENKINS, server.Url() + "/denied"))));

        CHECK_TRUE(TestService(MakeService(ServiceType::JENKINS, server.Url() + "/jobs")).ok);
        CHECK_TRUE(!TestService(MakeService(ServiceType::JENKINS, server.Url() + "/html")).ok);
        CHECK_TRUE(TestService(MakeService(ServiceType::JENKINS, server.Url() + "/denied")).message.find(L"401") == 0);
    }

    void TestGitlab()
    {
        Server server([](const Request&) -> Response
        {
            return { "[{\"ref\":\"caf\xC3\xA9\",\"web_url\":\"u\",\"status\":\"failed\",\"updated_at\":\"2026-12-25T03:00:00Z\"},"
                "{\"ref\":\"notime\",\"web_url\":\"u\",\"status\":\"success\",\"updated_at\":\"\"}]" };
        });

        const auto jobs = GetJobs(MakeService(ServiceType::GITLAB, server.Url() + "/p", L"SECRET"));
        CHECK_TRUE(jobs.size() == 2);
        CHECK_TRUE(Icon(jobs, L"caf\u00E9") == IDI_ICON_ERROR);
        CHECK_TRUE(Icon(jobs, L"notime") == IDI_ICON_OK);
        CHECK_TRUE(server.Headers("/p").find("PRIVATE-TOKEN: SECRET") != std::string::npos);
    }

    void TestAppveyor()
    {
        Server server([](const Request&) -> Response
        {
            return { R"([{"name":"empty","accountName":"a","slug":"s","builds":[]},
                {"name":"good","accountName":"a","slug":"s","builds":[{"status":"success","committed":"2026-12-25T03:00:00Z"}]}])" };
        });

        const auto jobs = GetJobs(MakeService(ServiceType::APPVEYOR, server.Url() + "/p", L"SECRET"));
        CHECK_TRUE(Icon(jobs, L"empty") == IDI_ICON_INFO);
        CHECK_TRUE(Icon(jobs, L"good") == IDI_ICON_OK);
        CHECK_TRUE(server.Headers("/p").find("Authorization: Bearer SECRET") != std::string::npos);
    }

    // Replies that can be read, but aren't builds
    void TestWrongUrl()
    {
        Server server([](const Request& r) -> Response
        {
            if (r.path == "/projects")
                return { R"([{"id":1,"name":"app","web_url":"u"},{"id":2,"name":"lib","web_url":"u"}])" };
            if (r.path == "/schedules")
                return { R"([{"id":1,"ref":"main","active":true}])" };
            if (r.path == "/numbers")
                return { "[1,2]" };
            if (r.path == "/jobs")
                return { R"({"jobs":[{"id":1}]})" };
            if (r.path == "/none")
                return { "[]" };
            if (r.path == "/mixed")
                return { R"([{"id":1},{"ref":"main","status":"success"}])" };
            return {};
        });
        const auto test = [&server](ServiceType type, const char* path) { return TestService(MakeService(type, server.Url() + path)); };
        const auto isWrong = [](const TestResult& r) { return !r.ok && r.message.find(L"not a list of builds") != std::wstring::npos; };

        CHECK_TRUE(isWrong(test(ServiceType::GITLAB, "/projects")));
        CHECK_TRUE(isWrong(test(ServiceType::GITLAB, "/schedules")));
        CHECK_TRUE(isWrong(test(ServiceType::GITLAB, "/numbers")));
        CHECK_TRUE(isWrong(test(ServiceType::APPVEYOR, "/projects")));
        CHECK_TRUE(isWrong(test(ServiceType::JENKINS, "/jobs")));
        for (const ServiceType type : { ServiceType::JENKINS, ServiceType::GITLAB, ServiceType::APPVEYOR })
            CHECK_TRUE(isWrong(test(type, "/empty")));
        CHECK_TRUE(test(ServiceType::GITLAB, "/none").ok);
        CHECK_TRUE(test(ServiceType::GITLAB, "/mixed").ok);
    }

    std::string Run(int id, int workflow, const char* conclusion, const char* repo = "me/app")
    {
        return "{\"id\":" + std::to_string(id) + ",\"workflow_id\":" + std::to_string(workflow) + ",\"status\":\"completed\",\"conclusion\":\"" + conclusion
            + "\",\"html_url\":\"u\",\"updated_at\":\"" + HoursAgo(1) + "\",\"head_repository\":{\"full_name\":\"" + repo + "\"}}";
    }

    std::string Runs(int total, const std::string& runs)
    {
        return "{\"total_count\":" + std::to_string(total) + ",\"workflow_runs\":[" + runs + "]}";
    }

    std::string Repo(const std::string& server, const std::string& url, const char* name, int hours, bool isPrivate = false)
    {
        return std::string("{\"name\":\"") + name + "\",\"full_name\":\"me/" + name + "\",\"url\":\"" + server + url + "\",\"default_branch\":\"main\",\"archived\":false,\"private\":"
            + (isPrivate ? "true" : "false") + ",\"pushed_at\":\"" + HoursAgo(hours) + "\"}";
    }

    const char* const WORKFLOWS = R"({"workflows":[{"id":1,"name":"CI","state":"active"},{"id":2,"name":"Nightly","state":"active"},{"id":9,"name":"Old","state":"disabled_manually"}]})";

    void TestGitHub()
    {
        std::string url;
        Server server([&url](const Request& r) -> Response
        {
            if (r.path == "/repos")
                return { "[" + Repo(url, "/app", "app", 0) + "," + Repo(url, "/stale", "stale", 24 * 200) + "]" };
            if (r.path == "/app/actions/workflows")
                return { WORKFLOWS };
            // The newest is from a fork, and Nightly is pushed off the page by CI
            if (r.path == "/app/actions/runs")
                return { r.count == 1 ? Runs(500, Run(101, 1, "failure", "evil/app") + "," + Run(100, 1, "success"))
                    : r.count == 2 ? Runs(501, Run(102, 1, "success") + "," + Run(100, 1, "success"))
                    : Runs(900, Run(301, 1, "success") + "," + Run(300, 1, "success")) };
            if (r.path == "/app/actions/workflows/2/runs")
                return { Runs(9, r.count == 1 ? Run(50, 2, "success") : Run(200, 2, "failure")) };
            return { "", 404 };
        });
        url = server.Url();

        const Service s = MakeService(ServiceType::GITHUB, url + "/repos", L"SECRET");
        auto jobs = GetJobs(s);
        CHECK_TRUE(jobs.size() == 2);
        CHECK_TRUE(Icon(jobs, L"app: CI") == IDI_ICON_OK);
        CHECK_TRUE(Icon(jobs, L"app: Nightly") == IDI_ICON_OK);
        CHECK_TRUE(server.Headers("/repos").find("Authorization: Bearer SECRET") != std::string::npos);

        // Nothing has been missed, so Nightly isn't asked for again
        jobs = GetJobs(s);
        CHECK_TRUE(server.Count("/app/actions/workflows/2/runs") == 1);
        CHECK_TRUE(Icon(jobs, L"app: Nightly") == IDI_ICON_OK);

        // Some have been missed
        jobs = GetJobs(s);
        CHECK_TRUE(server.Count("/app/actions/workflows/2/runs") == 2);
        CHECK_TRUE(Icon(jobs, L"app: Nightly") == IDI_ICON_ERROR);
        CHECK_TRUE(server.Count("/stale/actions/workflows") == 0);
    }

    void TestNoConnection()
    {
        const std::string app = R"([{"ref":"main","web_url":"u","status":"success","updated_at":""}])";
        std::string url;
        Service github = {};
        {
            Server server([&](const Request& r) -> Response
            {
                Response response = { app };
                response.cut = r.path == "/cut" ? 10 : r.path == "/none" ? app.size() : 0;
                if (r.path == "/repos")
                    response.body = "[" + Repo(url, "/app", "app", 0) + "]";
                else if (r.path == "/app/actions/workflows")
                    response.body = R"({"workflows":[{"id":1,"name":"CI","state":"active"}]})";
                else if (r.path == "/app/actions/runs")
                    response.body = Runs(1, Run(100, 1, "success"));
                return response;
            });
            url = server.Url();

            CHECK_TRUE(Icon(GetJobs(MakeService(ServiceType::GITLAB, url + "/all")), L"main") == IDI_ICON_OK);
            // The connection was lost part way through the reply
            for (const char* path : { "/cut", "/none" })
            {
                const auto jobs = GetJobs(MakeService(ServiceType::GITLAB, url + path));
                CHECK_TRUE(IsError(jobs) && jobs[0].name.find(L"connection") != std::wstring::npos);
            }
            github = MakeService(ServiceType::GITHUB, url + "/repos");
            CHECK_TRUE(Icon(GetJobs(github), L"app: CI") == IDI_ICON_OK);
        }

        // The server has gone. The message is only the text, and GitHub still shows what it knew.
        const auto jobs = GetJobs(MakeService(ServiceType::GITLAB, url + "/all"));
        CHECK_TRUE(IsError(jobs) && jobs[0].name.find(L"connection") != std::wstring::npos && jobs[0].name.find(L"->") == std::wstring::npos);
        const auto known = GetJobs(github);
        CHECK_TRUE(Icon(known, L"app: CI") == IDI_ICON_OK && known.size() == 2 && known[1].iIcon == IDI_MAIN);
        CHECK_TRUE(known.size() == 2 && known[1].name.find(L"->") == std::wstring::npos);
    }

    // Whether each error is only for some of the account
    void TestGitHubErrors()
    {
        std::string url;
        Service s = {};
        {
            // One reply is always cut off, and another repository is refused
            Server server([&url](const Request& r) -> Response
            {
                if (r.path == "/repos")
                    return { "[" + Repo(url, "/a", "a", 0) + "," + Repo(url, "/b", "b", 0) + "," + Repo(url, "/c", "c", 0) + "]" };
                if (r.path == "/b/actions/workflows")
                    return { "", 403 };
                if (r.path.find("/workflows") != std::string::npos)
                    return { R"({"workflows":[{"id":1,"name":"CI","state":"active"}]})" };
                Response response = { Runs(1, Run(100, 1, "success", "me/c")) };
                response.cut = r.path == "/a/actions/runs" ? 10 : 0;
                return response;
            });
            url = server.Url();
            s = MakeService(ServiceType::GITHUB, url + "/repos");

            const auto jobs = GetJobs(s);
            CHECK_TRUE(jobs.size() == 3 && Icon(jobs, L"c: CI") == IDI_ICON_OK);
            CHECK_TRUE(std::count_if(jobs.begin(), jobs.end(), [](const Job& j) { return j.iIcon == IDI_MAIN && j.partial; }) == 2);
            CHECK_TRUE(std::any_of(jobs.begin(), jobs.end(), [](const Job& j) { return j.name.find(L"a: The connection was lost") == 0; }));
        }

        // Now none of it can be reached
        const auto jobs = GetJobs(s);
        CHECK_TRUE(Icon(jobs, L"c: CI") == IDI_ICON_OK);
        CHECK_TRUE(std::count_if(jobs.begin(), jobs.end(), [](const Job& j) { return j.iIcon == IDI_MAIN && !j.partial; }) == 1);
    }

    void TestRetry()
    {
        const uint64_t start = 1000;
        const auto minutes = [](uint64_t ms) { return static_cast<int>(ms / Retry::MINUTE); };

        // Once a day: 5, 10, 20... until it would be later than the refresh
        Retry daily;
        uint64_t now = start;
        int count = 0;
        int last = 0;
        for (daily.Failed(now, 1440); daily.GetDue() != 0; daily.Failed(now, 1440))
        {
            const int wait = minutes(daily.GetDue() - now);
            CHECK_TRUE(wait == (count == 0 ? 5 : last * 2));
            CHECK_TRUE(!daily.IsDue(daily.GetDue() - 1) && daily.IsDue(daily.GetDue()));
            last = wait;
            now = daily.GetDue();
            ++count;
        }
        CHECK_TRUE(count == 9 && last == 1280);
        daily.Failed(now + 1440 * Retry::MINUTE, 1440);
        CHECK_TRUE(daily.GetDue() == 0);    // Doesn't start again until it works

        // Refreshed for another reason before it is due
        Retry early;
        early.Failed(start, 60);
        early.Failed(start + Retry::MINUTE, 60);
        CHECK_TRUE(early.GetDue() == start + 6 * Retry::MINUTE);

        // Part of it stays broken for long enough to stop retrying, then none of it can be reached
        Retry partial;
        for (int i = 0; i < 10; ++i)
            partial.Failed(start + i * 1440 * Retry::MINUTE, 1440, true);
        CHECK_TRUE(partial.GetDue() == 0);
        now = start + 20 * 1440 * Retry::MINUTE;
        partial.Failed(now, 1440);
        CHECK_TRUE(partial.GetDue() == now + 5 * Retry::MINUTE);
        partial.Failed(partial.GetDue(), 1440);
        CHECK_TRUE(partial.GetDue() == now + 15 * Retry::MINUTE);

        // The first is loading, and the second became due without being started
        std::map<int, Retry> retries;
        CHECK_TRUE(GetNextRetry(retries, {}) == 0);
        retries[1].Failed(start, 60);
        retries[2].Failed(start + 150, 60);
        retries[3].Failed(start, 5);
        CHECK_TRUE(GetNextRetry(retries, {}) == start + 5 * Retry::MINUTE);
        CHECK_TRUE(GetNextRetry(retries, { 1 }) == start + 150 + 5 * Retry::MINUTE);
        CHECK_TRUE(GetNextRetry(retries, { 1, 2 }) == 0);

        Retry frequent;
        frequent.Failed(start, 5);
        CHECK_TRUE(frequent.GetDue() == 0);
    }

    void TestGitHubLimit()
    {
        std::string url;
        const std::string reset = std::to_string(time(nullptr) + 3600);
        Server server([&](const Request& r) -> Response
        {
            // There are 12 refreshes left in the hour, so only listing the repositories can be afforded
            const std::string headers = "X-RateLimit-Remaining: 12\r\nX-RateLimit-Reset: " + reset + "\r\n";
            if (r.path == "/repos")
                return { "[" + Repo(url, "/app", "app", 0) + "]", 200, headers };
            return { WORKFLOWS, 200, headers };
        });
        url = server.Url();

        // Checking more often must not use them up, as there is no token
        SetRefreshInterval(1);
        const auto jobs = GetJobs(MakeService(ServiceType::GITHUB, url + "/repos"));
        CHECK_TRUE(server.Count("/repos") == 1);
        CHECK_TRUE(IsError(jobs));

        // With a token every refresh has to be allowed for
        const auto jobs2 = GetJobs(MakeService(ServiceType::GITHUB, url + "/repos", L"SECRET"));
        CHECK_TRUE(IsError(jobs2));
        CHECK_TRUE(server.Count("/app/actions/workflows") <= 1);
        SetRefreshInterval(5);
    }

    void TestGitHubTest()
    {
        std::string url;
        Server server([&url](const Request& r) -> Response
        {
            if (r.path == "/public")
                return { "[" + Repo(url, "/app", "app", 0) + "]" };
            if (r.path == "/private")
                return { "[" + Repo(url, "/app", "app", 0) + "," + Repo(url, "/secret", "secret", 1, true) + "]" };
            if (r.path == "/limited")
                return { "", 403, "X-RateLimit-Remaining: 0\r\n" };
            if (r.path == "/app/actions/runs")
                return { Runs(0, "") };
            if (r.path == "/object")
                return { "{}" };
            return { "", 403 };
        });
        url = server.Url();

        CHECK_TRUE(TestService(MakeService(ServiceType::GITHUB, url + "/public")).ok);
        const TestResult hidden = TestService(MakeService(ServiceType::GITHUB, url + "/private"));
        CHECK_TRUE(!hidden.ok && hidden.message.find(L"secret") != std::wstring::npos);
        CHECK_TRUE(TestService(MakeService(ServiceType::GITHUB, url + "/limited")).message.find(L"Too many requests") == 0);
        CHECK_TRUE(!TestService(MakeService(ServiceType::GITHUB, url + "/object")).ok);
    }

    std::wstring ServiceKey(const std::wstring& key)
    {
        return std::wstring(REG_KEY) + L"\\Services\\" + key;
    }

    void SetValue(const std::wstring& key, LPCWSTR name, DWORD type, const void* data, DWORD size)
    {
        CHECK_TRUE(RegSetKeyValue(HKEY_CURRENT_USER, ServiceKey(key).c_str(), name, type, data, size) == ERROR_SUCCESS);
    }

    void SetText(const std::wstring& key, LPCWSTR name, const std::wstring& value)
    {
        SetValue(key, name, REG_SZ, value.c_str(), static_cast<DWORD>((value.size() + 1) * sizeof(WCHAR)));
    }

    // Returns the type, or REG_NONE if there isn't one
    DWORD GetValue(const std::wstring& key, LPCWSTR name, std::wstring* text = nullptr)
    {
        BYTE data[4096] = {};
        DWORD size = sizeof(data);
        DWORD type = REG_NONE;
        if (RegGetValue(HKEY_CURRENT_USER, ServiceKey(key).c_str(), name, RRF_RT_ANY, &type, data, &size) != ERROR_SUCCESS)
            return REG_NONE;
        if (text)
            text->assign(reinterpret_cast<const WCHAR*>(data), size / sizeof(WCHAR));
        return type;
    }

    std::wstring Names(const std::vector<Service>& services)
    {
        std::wstring names;
        for (const Service& s : services)
            names += s.name + L",";
        return names;
    }

    void TestServices()
    {
        RegDeleteTree(HKEY_CURRENT_USER, REG_KEY);
        CHECK_TRUE(LoadServices().empty());

        // Added by hand, with a token that isn't encrypted
        const std::wstring token(600, L'T');
        for (const std::wstring key : { L"10.C", L"1.A", L"2.B" })
        {
            SetText(key, L"name", key.substr(key.size() - 1));
            SetText(key, L"type", L"gitlab");
            SetText(key, L"url", L"http://" + key);
        }
        SetText(L"1.A", L"token", token);
        SetText(L"1.A", L"custom", L"keep");
        auto original = LoadServices();
        CHECK_TRUE(Names(original) == L"A,B,C,");
        CHECK_TRUE(original[0].token == token);
        std::wstring stored;
        CHECK_TRUE(GetValue(L"1.A", L"token", &stored) == REG_BINARY);
        CHECK_TRUE(stored.find(L"TTTT") == std::wstring::npos);
        CHECK_TRUE(LoadServices()[0].token == token);

        // Add, rename and remove
        auto services = original;
        services[0].name = L"A2";
        services.erase(services.begin() + 1);
        services.push_back(MakeService(ServiceType::APPVEYOR, "http://d", L"SECRET"));
        services.back().name = L"D\\E";
        SaveServices(original, services);
        original = LoadServices();
        CHECK_TRUE(Names(original) == L"A2,C,D\\E,");
        CHECK_TRUE(original[0].token == token);
        CHECK_TRUE(original[2].authorization == L"SECRET" && original[2].key == L"11.D_E");
        CHECK_TRUE(GetValue(L"1.A", L"custom") == REG_SZ);
        CHECK_TRUE(GetValue(L"1.A", L"order") == REG_NONE);     // Not needed
        CHECK_TRUE(GetValue(L"2.B", L"name") == REG_NONE);

        // Move, then add another at the end
        services = original;
        std::swap(services[0], services[2]);
        SaveServices(original, services);
        original = LoadServices();
        CHECK_TRUE(Names(original) == L"D\\E,C,A2,");
        services = original;
        services.push_back(MakeService(ServiceType::JENKINS, "http://f"));
        services.back().name = L"F";
        SaveServices(original, services);
        original = LoadServices();
        CHECK_TRUE(Names(original) == L"D\\E,C,A2,F,");
        CHECK_TRUE(original[2].token == token);

        SaveIgnored(L"1.A", { L"main", L"caf\u00E9" });
        CHECK_TRUE((LoadIgnored(L"1.A") == std::set<std::wstring>{ L"main", L"caf\u00E9" }));
        SaveIgnored(L"1.A", {});
        CHECK_TRUE(LoadIgnored(L"1.A").empty() && GetValue(L"1.A", L"ignored") == REG_NONE);
        SaveIgnored(L"gone", { L"main" });
        CHECK_TRUE(GetValue(L"gone", L"ignored") == REG_NONE);
    }

    void TestBadToken()
    {
        RegDeleteTree(HKEY_CURRENT_USER, REG_KEY);
        const BYTE data[40] = { 1, 2, 3 };  // As if from another computer
        SetText(L"1.A", L"name", L"A");
        SetText(L"1.A", L"type", L"gitlab");
        SetText(L"1.A", L"url", L"http://127.0.0.1:1/");
        SetValue(L"1.A", L"token", REG_BINARY, data, sizeof(data));

        auto original = LoadServices();
        CHECK_TRUE(original[0].badToken && original[0].token.empty());
        const auto jobs = GetJobs(original[0]);
        CHECK_TRUE(IsError(jobs) && jobs[0].name.find(L"token") != std::wstring::npos);
        CHECK_TRUE(!TestService(original[0]).ok);

        // Kept until it is replaced or cleared
        auto services = original;
        services[0].name = L"A2";
        SaveServices(original, services);
        original = LoadServices();
        CHECK_TRUE(original[0].name == L"A2" && original[0].badToken);
        services = original;
        services[0].badToken = false;
        SaveServices(original, services);
        CHECK_TRUE(!LoadServices()[0].badToken && GetValue(L"1.A", L"token") == REG_NONE);
    }

    void TestOptions()
    {
        RegDeleteTree(HKEY_CURRENT_USER, REG_KEY);
        const Options original = LoadOptions();
        CHECK_TRUE(original.interval == 5);
        Options options = original;
        options.interval = 12;
        SaveOptions(original, options);
        CHECK_TRUE(LoadOptions().interval == 12);
        DWORD silly = 0;
        RegSetKeyValue(HKEY_CURRENT_USER, REG_KEY, L"Interval", REG_DWORD, &silly, sizeof(silly));
        CHECK_TRUE(LoadOptions().interval == MIN_INTERVAL);

        CHECK_TRUE(!LoadFailuresOnly());
        SaveFailuresOnly(true);
        CHECK_TRUE(LoadFailuresOnly());

        // RUN_ROOT is not the real one
        const LPCWSTR runKey = RUN_ROOT L"\\Run";
        const LPCWSTR approvedKey = RUN_ROOT L"\\Explorer\\StartupApproved\\Run";
        options = LoadOptions();
        CHECK_TRUE(!options.startup);
        Options startup = options;
        startup.startup = true;
        SaveOptions(options, startup);
        WCHAR exe[MAX_PATH] = L"";
        GetModuleFileName(NULL, exe, ARRAYSIZE(exe));
        WCHAR command[MAX_PATH + 2] = L"";
        DWORD len = sizeof(command);
        CHECK_TRUE(RegGetValue(HKEY_CURRENT_USER, runKey, L"RadBuildStatus", RRF_RT_REG_SZ, nullptr, command, &len) == ERROR_SUCCESS);
        CHECK_TRUE(command == L"\"" + std::wstring(exe) + L"\"");
        CHECK_TRUE(LoadOptions().startup);

        // Turned off in Task Manager, then on again here
        const BYTE off[12] = { 3 };
        RegSetKeyValue(HKEY_CURRENT_USER, approvedKey, L"RadBuildStatus", REG_BINARY, off, sizeof(off));
        CHECK_TRUE(!LoadOptions().startup);
        SaveOptions(options, startup);
        CHECK_TRUE(LoadOptions().startup);

        SaveOptions(startup, options);
        CHECK_TRUE(RegGetValue(HKEY_CURRENT_USER, runKey, L"RadBuildStatus", RRF_RT_REG_SZ, nullptr, nullptr, nullptr) == ERROR_FILE_NOT_FOUND);
        RegSetKeyValue(HKEY_CURRENT_USER, runKey, L"RadBuildStatus", REG_SZ, L"\"C:\\other.exe\"", 30);
        CHECK_TRUE(!LoadOptions().startup);     // Another copy
    }
}

int main()
{
    const struct { const char* name; void (*test)(); } tests[] = {
        { "Jenkins", TestJenkins },
        { "GitLab", TestGitlab },
        { "Appveyor", TestAppveyor },
        { "Wrong URL", TestWrongUrl },
        { "No connection", TestNoConnection },
        { "GitHub errors", TestGitHubErrors },
        { "Retry", TestRetry },
        { "GitHub", TestGitHub },
        { "GitHub request limit", TestGitHubLimit },
        { "GitHub test button", TestGitHubTest },
        { "Services", TestServices },
        { "Token that can't be read", TestBadToken },
        { "Options", TestOptions },
    };
    for (const auto& t : tests)
    {
        printf("%s\n", t.name);
        fflush(stdout);
        try
        {
            t.test();
        }
        catch (const std::exception& e)
        {
            ++s_failed;
            printf("  FAILED: %s\n", e.what());
        }
    }

    RegDeleteTree(HKEY_CURRENT_USER, REG_KEY);
    printf("%d checks, %d failed\n", s_checks, s_failed);
    return s_failed;
}
