#pragma once
#include <algorithm>
#include <cstdint>
#include <map>
#include <set>

// When to try again after an error, without waiting for the next refresh. The wait doubles each time, up to the time
// between refreshes, so that what clears up is soon noticed and what doesn't isn't asked for much more often.
class Retry
{
public:
    static constexpr uint64_t MINUTE = 60 * 1000;   // Times are in milliseconds
    static constexpr int FIRST = 5;                 // Minutes

    // partial if only some of the service has an error
    void Failed(uint64_t now, int refreshInterval, bool partial = false)
    {
        if (m_partial && !partial)
            m_delay = FIRST;    // A new problem
        else if (IsDue(now))    // Refreshing for another reason only puts it off
            m_delay *= 2;
        m_partial = partial;
        m_due = m_delay < refreshInterval ? now + m_delay * MINUTE : 0;
    }

    bool IsDue(uint64_t now) const { return m_due != 0 && now >= m_due; }
    uint64_t GetDue() const { return m_due; }   // 0 if it is left for the next refresh

private:
    int m_delay = FIRST;    // Minutes
    uint64_t m_due = 0;
    bool m_partial = false;
};

// When the next group should be tried, or 0 if there isn't one. It may already have passed. Those loading are left out,
// as they will be added again if they fail.
inline uint64_t GetNextRetry(const std::map<int, Retry>& retries, const std::set<int>& loading)
{
    uint64_t next = 0;
    for (const auto& r : retries)
    {
        const uint64_t due = r.second.GetDue();
        if (due != 0 && loading.find(r.first) == loading.end() && (next == 0 || due < next))
            next = due;
    }
    return next;
}
