#pragma once
#include <string>
#include <sstream>
#include <vector>

namespace manager::boot
{
// Temporary diagnostics. Only fixed result codes and unsigned counters cross the export boundary.
enum class Outcome { healthy, deferred, notReady, invalidPolicy, blocked, busy, skipped, restored,
    rolledBack, uncertain, restartFailed, verificationFailed, internalError };
struct Sample
{
    unsigned long long utc{}, uptime{}, elapsed{}, cpuUs{}, peakKiB{};
    unsigned approved{}, healthy{}, skipped{}, candidates{}, committed{}, restarts{};
    unsigned long long restartMs{};
    Outcome result{Outcome::internalError};

    std::wstring row() const
    {
        std::wostringstream s;
        s << utc << ',' << uptime << ',' << elapsed << ',' << cpuUs << ',' << peakKiB << ','
          << approved << ',' << healthy << ',' << skipped << ',' << candidates << ',' << committed << ','
          << restarts << ',' << restartMs << ',' << static_cast<unsigned>(result) << '\n';
        return s.str();
    }
};
inline constexpr wchar_t Header[] =
    L"utc_s,uptime_ms,elapsed_ms,cpu_us,peak_kib,approved,healthy,skipped,candidates,committed,restarts,restart_ms,result\n";

inline bool validLog(const std::wstring& text)
{
    if (text.size() > 32768 || text.empty() || text.back() != L'\n') return false;
    std::wistringstream lines(text);
    std::wstring line;
    if (!std::getline(lines, line) || line + L"\n" != Header) return false;
    unsigned count{};
    while (std::getline(lines, line))
    {
        if (++count > 32 || line.empty() || line.size() > 300 ||
            line.find_first_not_of(L"0123456789,") != std::wstring::npos) return false;
        unsigned columns = 1, digits = 0;
        for (auto c : line)
        {
            if (c == L',')
            {
                if (!digits) return false;
                ++columns;
                digits = 0;
            }
            else if (++digits > 20) return false;
        }
        if (!digits || columns != 13) return false;
    }
    return count > 0;
}

inline std::wstring append(const std::wstring& previous, const Sample& sample)
{
    std::wstring text = Header;
    if (validLog(previous)) text = previous;
    const auto start = std::wstring(Header).size();
    unsigned count{};
    for (auto c : text) if (c == L'\n') ++count;
    if (count > 32) text.erase(start, text.find(L'\n', start) + 1 - start);
    return text + sample.row();
}
}
