#include "Job.h"
#include <wininet.h>
#include <algorithm>
#include <atomic>
#include <climits>
#include <cstdint>
#include <ctime>
#include <map>
#include <mutex>
#include <set>
#include <tchar.h>
#include <tuple>
#include <nlohmann/json.hpp>
#include "..\resource.h"
#include "Rad/Log.h"
#include "Rad/Format.h"
#include "Rad/MemoryPlus.h"
#include "Rad/WinError.h"

using json = nlohmann::json;

namespace
{

    constexpr const char* UNEXPECTED = "Unexpected response";
    constexpr const char* BAD_TOKEN = "The token can't be read on this computer. Enter it again in Settings.";
    // Without a token there are only enough requests to list the repositories this often
    constexpr int MIN_MINUTES_NO_TOKEN = 5;

    std::atomic<int> s_refreshInterval = 5; // Minutes

    struct HttpError : public std::runtime_error
    {
        HttpError(const std::string& msg, bool limited) : std::runtime_error(msg), limited(limited) {}
        bool limited;   // Too many requests
    };

    std::string get_or(const json& a, const std::string& def)
    {
        return a.is_null() ? def : a.get<std::string>();
    }

    // JSON is always UTF-8, whatever the current locale
    std::wstring FromUtf8(const std::string& s)
    {
        const int len = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
        std::wstring ret(len, L'\0');
        MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), &ret[0], len);
        return ret;
    }

    // Note: use json::at to read the values, as operator[] is undefined for a missing key or index
    std::tstring GetHeader(HINTERNET hURL, LPCTSTR name)
    {
        TCHAR buf[256] = TEXT("");  // In: header name, out: value
        _tcscpy_s(buf, name);
        DWORD len = sizeof(buf);
        return HttpQueryInfo(hURL, HTTP_QUERY_CUSTOM, buf, &len, nullptr) ? buf : TEXT("");
    }

    // How many more requests the server will accept
    struct RequestLimit
    {
        int remaining = INT_MAX;
        int64_t reset = 0;  // Unix time
    };

    std::string LoadUrl(LPCTSTR strUrl, const std::map<std::tstring, std::tstring>& headers = {}, RequestLimit* limit = nullptr)
    {
        std::tstring strHeader;
        for (const auto& h : headers)
            strHeader += h.first + TEXT(": ") + h.second + TEXT("\n");

        const auto hInternetSession = MakeUniqueHandle(InternetOpen(TEXT("RadBuildStatus"), INTERNET_OPEN_TYPE_PRECONFIG, nullptr, nullptr, 0), InternetCloseHandle);
        const auto hURL = MakeUniqueHandle(InternetOpenUrl(hInternetSession.get(), strUrl, strHeader.c_str(), DWORD(strHeader.size()), INTERNET_FLAG_RELOAD, 0), InternetCloseHandle);

        std::string ret;
        if (hURL)
        {
            DWORD status = 0;
            DWORD statuslen = sizeof(status);
            CHECK_LE_THROW(HttpQueryInfo(hURL.get(), HTTP_QUERY_STATUS_CODE | HTTP_QUERY_FLAG_NUMBER, &status, &statuslen, nullptr));

            if (limit)
            {
                const std::tstring remaining = GetHeader(hURL.get(), TEXT("X-RateLimit-Remaining"));
                const std::tstring reset = GetHeader(hURL.get(), TEXT("X-RateLimit-Reset"));
                if (!remaining.empty() && !reset.empty())
                    *limit = { _tstoi(remaining.c_str()), _tstoi64(reset.c_str()) };
            }

            if (status != 200)
            {
                TCHAR buf[1024] = TEXT("");
                DWORD len = ARRAYSIZE(buf);
                CHECK_LE_THROW(HttpQueryInfo(hURL.get(), HTTP_QUERY_STATUS_TEXT, buf, &len, nullptr));
                //RadLog(LogLevel::LOG_ERROR, Format(TEXT("%d: %s"), status, buf), SRC_LOC);
                const bool limited = status == 429 || GetHeader(hURL.get(), TEXT("X-RateLimit-Remaining")) == TEXT("0") || !GetHeader(hURL.get(), TEXT("Retry-After")).empty();
                throw HttpError(Format("%d: %S", status, buf), limited);    // TODO Use a wstring exception. Here we are converting bu(WCHAR) to Format(ASCII).
            }
            else
            {
                DWORD dwBytesRead = 0;
                char buf[1024];
                while (InternetReadFile(hURL.get(), buf, (DWORD) sizeof(buf), &dwBytesRead), dwBytesRead > 0)
                    ret.append(buf, dwBytesRead);
            }
        }
        else
        {
            DWORD dwError = GetLastError();
            if (dwError == ERROR_SUCCESS)
            {
                TCHAR buf[1024] = TEXT("");
                DWORD len = ARRAYSIZE(buf);
                InternetGetLastResponseInfo(&dwError, buf, &len);
                //RadLog(LogLevel::LOG_ERROR, Format(TEXT("%d: %s"), dwError, buf), SRC_LOC);
                throw std::runtime_error(Format("%d: %S", dwError, buf));    // TODO Use a wstring exception. Here we are converting bu(WCHAR) to Format(ASCII).
            }
            else if (dwError >= INTERNET_ERROR_BASE && dwError < INTERNET_ERROR_LAST)
                throw WinError({ dwError, TEXT("Wininet.dll"), __FUNCTIONW__ });
            else
                throw WinError({ dwError, nullptr, __FUNCTIONW__ });
        }

        return ret;
    }

    // Others, such as a bad certificate or URL, won't fix themselves
    bool IsNoConnection(const WinError& e)
    {
        switch (e.dwError)
        {
        case ERROR_INTERNET_TIMEOUT:
        case ERROR_INTERNET_NAME_NOT_RESOLVED:
        case ERROR_INTERNET_CANNOT_CONNECT:
        case ERROR_INTERNET_CONNECTION_ABORTED:
        case ERROR_INTERNET_CONNECTION_RESET:
        case ERROR_INTERNET_DISCONNECTED:
        case ERROR_INTERNET_SERVER_UNREACHABLE:
        case ERROR_INTERNET_PROXY_SERVER_UNREACHABLE:
            return true;
        default:
            return false;
        }
    }

    SYSTEMTIME ConvertFromISO8601(const std::string& strTimestamp)
    {
        SYSTEMTIME timestamp_utc = {};
        timestamp_utc.wYear = (WORD) strtol(strTimestamp.substr(0, 4).c_str(), nullptr, 10);
        timestamp_utc.wMonth = (WORD) strtol(strTimestamp.substr(5, 2).c_str(), nullptr, 10);
        timestamp_utc.wDay = (WORD) strtol(strTimestamp.substr(8, 2).c_str(), nullptr, 10);
        timestamp_utc.wHour = (WORD) strtol(strTimestamp.substr(11, 2).c_str(), nullptr, 10);
        timestamp_utc.wMinute = (WORD) strtol(strTimestamp.substr(14, 2).c_str(), nullptr, 10);
        timestamp_utc.wSecond = (WORD) strtol(strTimestamp.substr(17, 2).c_str(), nullptr, 10);
        return timestamp_utc;
    }

    SYSTEMTIME ConvertFromUnixTime(int64_t time)
    {
        ULARGE_INTEGER    li;
        li.QuadPart = time;
        li.QuadPart *= 10000;
        li.QuadPart += 116444736000000000;
        FILETIME ft = { li.LowPart, li.HighPart };
        SYSTEMTIME timestamp_utc = {};
        CHECK_LE_THROW(FileTimeToSystemTime(&ft, &timestamp_utc));
        return timestamp_utc;
    }

    ULONGLONG ToTicks(const SYSTEMTIME& st)
    {
        FILETIME ft = {};
        SystemTimeToFileTime(&st, &ft);
        return ULARGE_INTEGER{ ft.dwLowDateTime, ft.dwHighDateTime }.QuadPart;
    }

    constexpr ULONGLONG TICKS_PER_MINUTE = 60ULL * 10000000;

    // Age in minutes of a UTC time
    ULONGLONG GetAge(const SYSTEMTIME& timestamp_utc)
    {
        SYSTEMTIME now = {};
        GetSystemTime(&now);
        const ULONGLONG n = ToTicks(now);
        const ULONGLONG t = ToTicks(timestamp_utc);
        return n > t ? (n - t) / TICKS_PER_MINUTE : 0;
    }

    DWORD GetGitHubIcon(const std::string& status)
    {
        if (status == "success" || status == "neutral")
            return IDI_ICON_OK;
        else if (status == "failure" || status == "timed_out" || status == "startup_failure")
            return IDI_ICON_ERROR;
        else if (status == "in_progress")
            return IDI_ICON_RUN;
        else if (status == "queued" || status == "waiting" || status == "pending" || status == "requested")
            return IDI_ICON_PENDING;
        else if (status == "cancelled")
            return IDI_ICON_CANCELLED;
        else
            return IDI_ICON_INFO;
    }

    std::string UrlEncode(const std::string& s)
    {
        std::string ret;
        for (const unsigned char c : s)
        {
            if (c < 0x80 && (isalnum(c) || strchr("-._~", c)))
                ret += c;
            else
                ret += Format("%%%02X", c);
        }
        return ret;
    }

    // Reads the GitHub Actions status for the default branch of each repository of an account.
    //
    // GitHub can only list the runs for one repository at a time, and limits the number of requests: 60 an hour without
    // a token, 5000 with one. So what is known about each repository is kept, and it is only asked about again when it
    // is likely to have changed or has not been checked for a while.
    class GitHub
    {
    public:
        std::vector<Job> GetJobs(const Service& s)
        {
            m_headers = GetHeaders(s);
            m_interval = s.token.empty() ? 60 : 15;
            m_refreshInterval = s.token.empty() ? (std::max)(MIN_MINUTES_NO_TOKEN, s_refreshInterval.load()) : s_refreshInterval.load();

            std::wstring error; // For the whole account
            m_noConnection = false;
            try
            {
                LoadRepos(s);
            }
            catch (const HttpError& e)
            {
                if (m_repos.empty())
                    throw;
                error = e.limited ? L"Too many requests to GitHub" : FromUtf8(e.what());
            }
            catch (const WinError& e)
            {
                if (m_repos.empty())
                    throw;
                error = e.getMessage();
                m_noConnection = IsNoConnection(e);
            }
            catch (const std::exception& e)
            {
                if (m_repos.empty())
                    throw;
                error = FromUtf8(e.what());
            }

            if (error.empty())
                error = LoadRuns();

            std::vector<Job> jobs;
            int unchecked = 0;
            for (const auto& it : m_repos)
            {
                const Repo& r = it.second;
                const std::wstring name = FromUtf8(m_names[r.name] > 1 ? r.fullName : r.name);
                for (const auto& run : r.runs)
                {
                    jobs.push_back(run.second);
                    jobs.back().name = name + L": " + run.second.name;
                    jobs.back().iGroupId = s.iGroupId;
                }
                if (!r.error.empty())
                    jobs.push_back(MakeError(s, name + L": " + r.error));
                else if (!r.complete || GetAge(r.fetched) > 2ULL * m_interval)
                    ++unchecked;
            }
            if (unchecked > 0)
                error += Format(L"%s%d %s not up to date", error.empty() ? L"" : L". ", unchecked, unchecked == 1 ? L"repository is" : L"repositories are");
            if (!error.empty())
            {
                jobs.push_back(MakeError(s, error));
                jobs.back().noConnection = m_noConnection;
            }
            return jobs;
        }

        // Only uses two requests, as there may not be many left
        static TestResult Test(const Service& s)
        {
            const auto headers = GetHeaders(s);
            const json data = json::parse(LoadUrl(GetReposUrl(s).c_str(), headers));
            if (!data.is_array())
                return { false, L"The reply was not a list of repositories. Check the URL." };

            int active = 0;
            const json* check = nullptr;    // A private one if possible, as that needs the token to have permission
            for (const auto& repo : data)
            {
                if (!IsWanted(repo, s))
                    continue;
                ++active;
                if (!check || (repo.at("private").get<bool>() && !check->at("private").get<bool>()))
                    check = &repo;
            }
            if (!check)
                return { true, Format(L"Connected, but no repositories have been pushed to in the last %d days.", s.days) };

            try
            {
                LoadUrl(FromUtf8(check->at("url").get<std::string>() + "/actions/runs?per_page=1").c_str(), headers);
            }
            catch (const HttpError& e)
            {
                if (e.limited)
                    throw;
                return { false, L"Found the repositories, but not the builds of " + FromUtf8(check->at("name").get<std::string>()) + L". Check that the token can read Actions. " + FromUtf8(e.what()) };
            }
            return { true, active == 1 ? std::wstring(L"Connected. Found 1 active repository.") : Format(L"Connected. Found %d active repositories.", active) };
        }

        std::mutex m_mutex;     // Held while calling GetJobs

    private:
        struct Repo
        {
            // From the list of repositories
            std::string name;
            std::string fullName;
            std::string branch;
            std::string pushed;
            // From its workflows
            std::string workflowsPushed;    // Value of pushed when workflows was read
            SYSTEMTIME workflowsFetched = {};
            std::map<int64_t, std::string> workflows;
            // From its runs
            SYSTEMTIME fetched = {};
            bool complete = false;
            std::string runsPushed;
            std::map<int64_t, Job> runs;    // Latest for each workflow
            std::set<int64_t> noRuns;       // Workflows that have not run on this branch
            std::set<int64_t> recheck;      // Workflows that may have run since without being seen
            int64_t newestRun = 0;          // Id of the last run seen, of any workflow
            SYSTEMTIME rechecked = {};
            std::wstring error;

            bool IsActive() const
            {
                return std::any_of(runs.begin(), runs.end(), [](const auto& r) { return GitHub::IsActive(r.second); });
            }
        };

        static std::map<std::tstring, std::tstring> GetHeaders(const Service& s)
        {
            std::map<std::tstring, std::tstring> headers;
            headers[TEXT("Accept")] = TEXT("application/vnd.github+json");
            headers[TEXT("X-GitHub-Api-Version")] = TEXT("2022-11-28");
            if (!s.token.empty())
                headers[TEXT("Authorization")] = TEXT("Bearer ") + s.token;
            return headers;
        }

        static std::tstring GetReposUrl(const Service& s)
        {
            return s.url + (s.url.find(TEXT('?')) == std::tstring::npos ? TEXT("?") : TEXT("&")) + TEXT("sort=pushed&direction=desc&per_page=100");
        }

        static bool IsWanted(const json& repo, const Service& s)
        {
            return !repo.at("archived").get<bool>() && !repo.at("pushed_at").is_null()
                && GetAge(ConvertFromISO8601(repo.at("pushed_at").get<std::string>())) <= s.days * 24ULL * 60;
        }

        static bool IsActive(const Job& j) { return j.iIcon == IDI_ICON_RUN || j.iIcon == IDI_ICON_PENDING; }

        static Job MakeError(const Service& s, const std::wstring& msg)
        {
            RadLog(LogLevel::LOG_DEBUG, msg, SRC_LOC);
            Job j = {};
            j.iGroupId = s.iGroupId;
            j.name = msg;
            j.status = TEXT("Error");
            j.iIcon = IDI_MAIN;
            return j;
        }

        // Refreshes until the request limit is reset, including this one
        int GetRefreshesLeft() const
        {
            const int64_t seconds = m_limit.reset - _time64(nullptr);
            return seconds > 0 ? static_cast<int>(seconds / (m_refreshInterval * 60LL)) + 1 : 1;
        }

        // Requests that can be used now, leaving enough to list the repositories for the rest of the period
        int GetSpare() const { return m_limit.remaining - (GetRefreshesLeft() - 1); }

        json Load(const std::string& url)
        {
            if (GetSpare() <= 0)
                throw HttpError("Too many requests", true);
            return json::parse(LoadUrl(FromUtf8(url).c_str(), m_headers, &m_limit));
        }

        void LoadRepos(const Service& s)
        {
            const json data = json::parse(LoadUrl(GetReposUrl(s).c_str(), m_headers, &m_limit));
            if (!data.is_array())
                throw std::runtime_error(UNEXPECTED);

            std::map<std::string, Repo> repos;
            m_names.clear();
            for (const auto& repo : data)
            {
                try
                {
                    const std::string name = repo.at("name").get<std::string>();
                    ++m_names[name];
                    if (!IsWanted(repo, s))
                        continue;
                    const std::string pushed = repo.at("pushed_at").get<std::string>();

                    const std::string url = repo.at("url").get<std::string>();
                    const std::string branch = repo.at("default_branch").get<std::string>();
                    Repo r;
                    const auto it = m_repos.find(url);
                    if (it != m_repos.end() && it->second.branch == branch)
                        r = it->second;
                    r.name = name;
                    r.fullName = repo.at("full_name").get<std::string>();
                    r.branch = branch;
                    r.pushed = pushed;
                    repos[url] = r;
                }
                catch (const std::exception& e)
                {
                    RadLogA(LogLevel::LOG_DEBUG, e.what(), SRC_LOC_A);
                }
            }
            m_repos.swap(repos);
        }

        // Update the repositories that need it. Returns an error if they could not all be done.
        std::wstring LoadRuns()
        {
            std::vector<std::pair<const std::string, Repo>*> missing;
            std::vector<std::pair<const std::string, Repo>*> due;
            for (auto& it : m_repos)
            {
                const Repo& r = it.second;
                const ULONGLONG age = GetAge(r.fetched);
                if (!r.complete && r.error.empty())
                    missing.push_back(&it);
                else if (!r.error.empty() ? age >= 15
                    : r.runsPushed != r.pushed || r.IsActive() || age >= m_interval
                        || GetAge(ConvertFromISO8601(r.pushed)) < 30)   // Runs may take a while to appear after a push
                    due.push_back(&it);
            }
            // Longest since checked first, so that they all get a turn if there aren't enough requests
            std::stable_sort(due.begin(), due.end(), [](const auto* a, const auto* b) { return ToTicks(a->second.fetched) < ToTicks(b->second.fetched); });

            // Spread the updates over the period
            const int allowed = (std::max)(1, GetSpare() / GetRefreshesLeft());
            const int start = m_limit.remaining;
            try
            {
                for (auto* it : due)
                {
                    if (start - m_limit.remaining >= allowed)
                        break;
                    LoadRepo(it->first, it->second);
                }
                for (auto* it : missing)
                    LoadRepo(it->first, it->second);
            }
            catch (const HttpError&)    // Only when limited, the rest would fail too
            {
                return L"Too many requests to GitHub";
            }
            catch (const WinError& e)   // No connection
            {
                m_noConnection = IsNoConnection(e);
                return e.getMessage();
            }
            return {};
        }

        void LoadRepo(const std::string& url, Repo& r)
        {
            try
            {
                r.complete = false;
                LoadWorkflows(url, r);
                LoadRuns(url, r);
                r.error.clear();
                r.runsPushed = r.pushed;
                r.complete = true;
            }
            catch (const HttpError& e)
            {
                if (e.limited)
                    throw;
                r.error = FromUtf8(e.what());
            }
            catch (const std::exception& e)
            {
                r.error = FromUtf8(e.what());
            }
            GetSystemTime(&r.fetched);
        }

        void LoadWorkflows(const std::string& url, Repo& r)
        {
            if (r.workflowsPushed == r.pushed && GetAge(r.workflowsFetched) < 24 * 60)
                return;

            const json data = Load(url + "/actions/workflows?per_page=100");
            r.workflows.clear();
            for (const auto& w : data.at("workflows"))
            {
                // Not deleted or disabled
                if (w.at("state").get<std::string>() == "active")
                    r.workflows[w.at("id").get<int64_t>()] = w.at("name").get<std::string>();
            }
            r.workflowsPushed = r.pushed;
            GetSystemTime(&r.workflowsFetched);

            for (auto it = r.runs.begin(); it != r.runs.end(); )
                it = r.workflows.find(it->first) == r.workflows.end() ? r.runs.erase(it) : std::next(it);
        }

        void LoadRuns(const std::string& url, Repo& r)
        {
            if (r.workflows.empty())
                return;

            const std::string query = "/runs?exclude_pull_requests=true&branch=" + UrlEncode(r.branch) + "&per_page=";
            const json data = Load(url + "/actions" + query + "30");
            std::map<int64_t, Job> latest;
            AddLatest(data, r, latest);

            // Ids only go up, so if there is nothing here as old as the last one seen then some have been missed.
            // Running an old one again keeps its id, so also check now and then.
            int64_t oldest = INT64_MAX;
            int64_t newest = r.newestRun;
            for (const auto& run : data.at("workflow_runs"))
            {
                const int64_t id = run.at("id").get<int64_t>();
                oldest = (std::min)(oldest, id);
                newest = (std::max)(newest, id);
            }
            if (oldest > r.newestRun || GetAge(r.rechecked) >= 24 * 60)
            {
                for (const auto& w : r.workflows)
                    r.recheck.insert(w.first);
                GetSystemTime(&r.rechecked);
            }
            r.newestRun = newest;

            const bool all = data.at("total_count").get<int64_t>() <= static_cast<int64_t>(data.at("workflow_runs").size());
            if (all)
                r.runs.clear();
            for (const auto& it : latest)
            {
                r.runs[it.first] = it.second;
                r.noRuns.erase(it.first);
                r.recheck.erase(it.first);
            }
            if (all)
            {
                r.recheck.clear();
                return;
            }

            // The others have been pushed out by workflows that run more often
            for (const auto& w : r.workflows)
            {
                if (latest.find(w.first) != latest.end())
                    continue;
                const auto it = r.runs.find(w.first);
                const bool known = it != r.runs.end() ? !IsActive(it->second) : r.noRuns.find(w.first) != r.noRuns.end();
                if (known && r.recheck.find(w.first) == r.recheck.end())
                    continue;

                std::map<int64_t, Job> found;
                AddLatest(Load(url + "/actions/workflows/" + std::to_string(w.first) + query + "20"), r, found);
                if (found.empty())
                {
                    r.runs.erase(w.first);
                    r.noRuns.insert(w.first);
                }
                else
                {
                    r.runs[w.first] = found.begin()->second;
                    r.noRuns.erase(w.first);
                }
                r.recheck.erase(w.first);
            }
        }

        static void AddLatest(const json& data, const Repo& r, std::map<int64_t, Job>& latest)
        {
            for (const auto& run : data.at("workflow_runs"))   // Newest first
            {
                try
                {
                    const int64_t workflow = run.at("workflow_id").get<int64_t>();
                    const auto it = r.workflows.find(workflow);
                    if (it == r.workflows.end() || latest.find(workflow) != latest.end())
                        continue;

                    // A pull request from a fork can have the same branch name
                    const json& head = run.at("head_repository");
                    if (head.is_null() || head.at("full_name").get<std::string>() != r.fullName)
                        continue;

                    // There is no conclusion until the run has completed
                    const std::string status = get_or(run.at("conclusion"), run.at("status").get<std::string>());
                    if (status == "skipped")
                        continue;

                    Job j = {};
                    j.name = FromUtf8(it->second);
                    j.url = FromUtf8(run.at("html_url").get<std::string>());
                    j.status = FromUtf8(status);
                    j.iIcon = GetGitHubIcon(status);
                    const SYSTEMTIME timestamp_utc = ConvertFromISO8601(run.at("updated_at"));
                    CHECK_LE_THROW(SystemTimeToTzSpecificLocalTime(nullptr, &timestamp_utc, &j.timestamp));
                    latest[workflow] = j;
                }
                catch (const std::exception& e)
                {
                    RadLogA(LogLevel::LOG_DEBUG, e.what(), SRC_LOC_A);
                }
            }
        }

        std::map<std::tstring, std::tstring> m_headers;
        ULONGLONG m_interval = 60;  // Minutes between checks of a repository that doesn't seem to have changed
        int m_refreshInterval = 5;  // Minutes between calls to GetJobs
        bool m_noConnection = false;
        RequestLimit m_limit;
        std::map<std::string, Repo> m_repos;    // By API url
        std::map<std::string, int> m_names;     // Number of repositories with each name
    };

    std::vector<Job> GetGitHubJobs(const Service& s)
    {
        static std::mutex s_mutex;
        static std::map<std::tuple<std::tstring, std::tstring, int>, GitHub> s_accounts;    // By everything that affects the results

        // Only hold s_mutex to find the account, so that a slow one doesn't hold up the others. They are never removed.
        std::unique_lock<std::mutex> lock(s_mutex);
        GitHub& account = s_accounts[{ s.url, s.token, s.days }];
        lock.unlock();

        const std::lock_guard<std::mutex> accountLock(account.m_mutex);
        return account.GetJobs(s);
    }
}

std::vector<Job> GetJobs(const Service& s)
{
    std::vector<Job> jobs;
    try
    {
        if (s.badToken)
            throw std::runtime_error(BAD_TOKEN);

        switch (s.type)
        {
        case ServiceType::JENKINS:
        {
            const std::string str = LoadUrl((s.url + TEXT("?tree=jobs[name,buildable,url,lastBuild[number,duration,timestamp,result,changeSet[items[msg,author[fullName]]]]]")).c_str());
            if (str.empty())
                throw std::runtime_error(UNEXPECTED);

            const json data = json::parse(str);

            for (const auto& job : data.at("jobs"))
            {
                Job j = {};
                j.iGroupId = s.iGroupId;
                try
                {
                    j.name = FromUtf8(job.at("name").get<std::string>());
                }
                catch (const std::exception& e)
                {
                    RadLogA(LogLevel::LOG_DEBUG, e.what(), SRC_LOC_A);
                }
                try
                {
                    j.url = FromUtf8(job.at("url").get<std::string>());
                }
                catch (const std::exception& e)
                {
                    RadLogA(LogLevel::LOG_DEBUG, e.what(), SRC_LOC_A);
                }
                try
                {
                    const json lastbuild = job.at("lastBuild");
                    if (!lastbuild.is_null())
                    {
                        try
                        {
                            j.status = FromUtf8(get_or(lastbuild.at("result"), "PROCESS"));
                        }
                        catch (const std::exception& e)
                        {
                            RadLogA(LogLevel::LOG_DEBUG, e.what(), SRC_LOC_A);
                        }
                        try
                        {
                            const SYSTEMTIME timestamp_utc = ConvertFromUnixTime(lastbuild.at("timestamp"));
                            CHECK_LE_THROW(SystemTimeToTzSpecificLocalTime(nullptr, &timestamp_utc, &j.timestamp));
                        }
                        catch (const std::exception& e)
                        {
                            RadLogA(LogLevel::LOG_DEBUG, e.what(), SRC_LOC_A);
                        }
                    }
                }
                catch (const std::exception& e)
                {
                    RadLogA(LogLevel::LOG_DEBUG, e.what(), SRC_LOC_A);
                }
                j.iIcon = IDI_ICON_INFO;
                if (j.status == TEXT("SUCCESS"))
                    j.iIcon = IDI_ICON_OK;
                else if (j.status == TEXT("FAILURE"))
                    j.iIcon = IDI_ICON_ERROR;
                else if (j.status == TEXT("PROCESS"))
                    j.iIcon = IDI_ICON_RUN;
                else if (j.status == TEXT("ABORTED"))
                    j.iIcon = IDI_ICON_CANCELLED;
                jobs.push_back(j);
            }
            break;
        }

        case ServiceType::GITLAB:
        {
            std::map<std::tstring, std::tstring> headers;
            if (!s.token.empty())
                headers[TEXT("PRIVATE-TOKEN")] = s.token;
            const std::string str = LoadUrl(s.url.c_str(), headers);
            if (str.empty())
                throw std::runtime_error(UNEXPECTED);

            const json data = json::parse(str);

            if (!data.is_array())
                throw std::runtime_error(UNEXPECTED);

            for (const auto& job : data)
            {
                Job j = {};
                j.iGroupId = s.iGroupId;
                try
                {
                    j.name = FromUtf8(job.at("ref").get<std::string>());
                }
                catch (const std::exception& e)
                {
                    RadLogA(LogLevel::LOG_DEBUG, e.what(), SRC_LOC_A);
                }
                try
                {
                    j.url = FromUtf8(job.at("web_url").get<std::string>());
                }
                catch (const std::exception& e)
                {
                    RadLogA(LogLevel::LOG_DEBUG, e.what(), SRC_LOC_A);
                }
                try
                {
                    j.status = FromUtf8(job.at("status").get<std::string>());
                }
                catch (const std::exception& e)
                {
                    RadLogA(LogLevel::LOG_DEBUG, e.what(), SRC_LOC_A);
                }
                try
                {
                    const SYSTEMTIME timestamp_utc = ConvertFromISO8601(job.at("updated_at"));
                    CHECK_LE_THROW(SystemTimeToTzSpecificLocalTime(nullptr, &timestamp_utc, &j.timestamp));
                }
                catch (const std::exception& e)
                {
                    RadLogA(LogLevel::LOG_DEBUG, e.what(), SRC_LOC_A);
                }

                j.iIcon = IDI_ICON_INFO;
                if (j.status == TEXT("success"))
                    j.iIcon = IDI_ICON_OK;
                else if (j.status == TEXT("failed"))
                    j.iIcon = IDI_ICON_ERROR;
                else if (j.status == TEXT("running"))
                    j.iIcon = IDI_ICON_RUN;
                else if (j.status == TEXT("pending"))
                    j.iIcon = IDI_ICON_PENDING;
                else if (j.status == TEXT("canceled"))
                    j.iIcon = IDI_ICON_CANCELLED;
                jobs.push_back(j);
            }
            break;
        }

        case ServiceType::APPVEYOR:
        {
            std::map<std::tstring, std::tstring> headers;
            if (!s.authorization.empty())
                headers[TEXT("Authorization")] = TEXT("Bearer ") + s.authorization;
            headers[TEXT("Content-Type")] = TEXT("application/json");
            const std::string str = LoadUrl(s.url.c_str(), headers);
            if (str.empty())
                throw std::runtime_error(UNEXPECTED);

            const json data = json::parse(str);

            if (!data.is_array())
                throw std::runtime_error(UNEXPECTED);

            for (const auto& job : data)
            {
                Job j = {};
                j.iGroupId = s.iGroupId;
                try
                {
                    j.name = FromUtf8(job.at("name").get<std::string>());
                }
                catch (const std::exception& e)
                {
                    RadLogA(LogLevel::LOG_DEBUG, e.what(), SRC_LOC_A);
                }
                try
                {
                    const std::tstring accountName = FromUtf8(job.at("accountName").get<std::string>());
                    const std::tstring slug = FromUtf8(job.at("slug").get<std::string>());
                    j.url = TEXT("https://ci.appveyor.com/project/") + accountName + TEXT("/") + slug;
                }
                catch (const std::exception& e)
                {
                    RadLogA(LogLevel::LOG_DEBUG, e.what(), SRC_LOC_A);
                }
                try
                {
                    j.status = FromUtf8(job.at("builds").at(0).at("status").get<std::string>());
                }
                catch (const std::exception& e)
                {
                    RadLogA(LogLevel::LOG_DEBUG, e.what(), SRC_LOC_A);
                }
                try
                {
                    const SYSTEMTIME timestamp_utc = ConvertFromISO8601(job.at("builds").at(0).at("committed"));
                    CHECK_LE_THROW(SystemTimeToTzSpecificLocalTime(nullptr, &timestamp_utc, &j.timestamp));
                }
                catch (const std::exception& e)
                {
                    RadLogA(LogLevel::LOG_DEBUG, e.what(), SRC_LOC_A);
                }
                j.iIcon = IDI_ICON_INFO;
                if (j.status == TEXT("success"))
                    j.iIcon = IDI_ICON_OK;
                else if (j.status == TEXT("failure") || j.status == TEXT("failed"))
                    j.iIcon = IDI_ICON_ERROR;
                else if (j.status == TEXT("starting"))
                    j.iIcon = IDI_ICON_RUN;
                else if (j.status == TEXT("running"))
                    j.iIcon = IDI_ICON_RUN;
                jobs.push_back(j);
            }
            break;
        }

        case ServiceType::GITHUB:
            jobs = GetGitHubJobs(s);
            break;

        default:
            _ASSERT(false);
            break;
        }
    }
#if 0
    catch (const json::exception& e)
    {
        Job j = {};
        j.iGroupId = s.iGroupId;
        j.name = e.what();
        j.status = TEXT("Error");
        j.iIcon = IDI_MAIN;
        jobs.push_back(j);
        RadLogA(LogLevel::LOG_DEBUG, e.what(), SRC_LOC_A);
    }
#endif
    catch (const WinError& e)
    {
        Job j = {};
        j.iGroupId = s.iGroupId;
        j.name = e.getMessage();
        j.noConnection = IsNoConnection(e);
        j.status = TEXT("Error");
        j.iIcon = IDI_MAIN;
        jobs.push_back(j);
        RadLog(LogLevel::LOG_DEBUG, e.getMessage(), SRC_LOC);
    }
    catch (const std::exception& e)
    {
        Job j = {};
        j.iGroupId = s.iGroupId;
        j.name = Format(TEXT("%S"), e.what());  // TODO Convert to WCHAR
        j.status = TEXT("Error");
        j.iIcon = IDI_MAIN;
        jobs.push_back(j);
        RadLogA(LogLevel::LOG_DEBUG, e.what(), SRC_LOC_A);
    }
    return jobs;
}

void SetRefreshInterval(int minutes)
{
    s_refreshInterval = minutes;
}

// WinError messages start with the function and code: "function -> 0x00000000 message"
static std::wstring RemoveContext(const std::wstring& msg)
{
    const size_t arrow = msg.find(L" -> 0x");
    const size_t text = arrow == std::wstring::npos ? arrow : msg.find(L' ', arrow + 4);
    return text == std::wstring::npos ? msg : msg.substr(text + 1);
}

// GetJobs leaves out what is missing, so a list of something else gives jobs without these
static bool IsBuild(const Service& s, const Job& j)
{
    switch (s.type)
    {
    case ServiceType::GITLAB:   return !j.name.empty() && !j.status.empty();
    case ServiceType::APPVEYOR: return !j.name.empty() && !j.url.empty();
    default:                    return !j.name.empty();
    }
}

TestResult TestService(const Service& s)
{
    const TestResult notBuilds = { false, L"The reply was not a list of builds. Check the URL." };
    try
    {
        if (s.badToken)
            throw std::runtime_error(BAD_TOKEN);
        if (s.type == ServiceType::GITHUB)
            return GitHub::Test(s);

        const std::vector<Job> jobs = GetJobs(s);
        for (const Job& j : jobs)
        {
            if (j.iIcon != IDI_MAIN)
                continue;
            if (j.name.find(TEXT("json.exception")) != std::tstring::npos || j.name == FromUtf8(UNEXPECTED))
                return notBuilds;
            return { false, RemoveContext(j.name) };
        }
        if (jobs.empty())
            return { true, L"Connected, but there are no builds yet." };
        if (std::none_of(jobs.begin(), jobs.end(), [&s](const Job& j) { return IsBuild(s, j); }))
            return notBuilds;
        return { true, jobs.size() == 1 ? std::wstring(L"Connected. Found 1 build.") : Format(L"Connected. Found %d builds.", static_cast<int>(jobs.size())) };
    }
    catch (const json::exception&)
    {
        return { false, L"The reply was not a list of repositories. Check the URL." };
    }
    catch (const HttpError& e)
    {
        return { false, e.limited ? L"Too many requests to GitHub. Try again later, or add a token." : FromUtf8(e.what()) };
    }
    catch (const WinError& e)
    {
        return { false, RemoveContext(e.getMessage()) };
    }
    catch (const std::exception& e)
    {
        return { false, FromUtf8(e.what()) };
    }
}
