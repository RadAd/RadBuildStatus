#pragma once
#include <cstdint>

// When to try again after an error, without waiting for the next refresh. The wait doubles each time, up to the time
// between refreshes, so that what clears up is soon noticed and what doesn't isn't asked for much more often.
class Retry
{
public:
    static constexpr uint64_t MINUTE = 60 * 1000;   // Times are in milliseconds
    static constexpr int FIRST = 5;                 // Minutes

    void Failed(uint64_t now, int refreshInterval)
    {
        // Refreshing for another reason only puts it off
        if (IsDue(now))
            m_delay *= 2;
        m_due = m_delay < refreshInterval ? now + m_delay * MINUTE : 0;
    }

    bool IsDue(uint64_t now) const { return m_due != 0 && now >= m_due; }
    uint64_t GetDue() const { return m_due; }   // 0 if it is left for the next refresh

private:
    int m_delay = FIRST;    // Minutes
    uint64_t m_due = 0;
};
