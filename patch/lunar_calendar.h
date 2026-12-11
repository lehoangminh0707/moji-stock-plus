#pragma once

#include <cmath>
#include <cstdio>
#include <ctime>
#include <cstring>
namespace moji_lunar {

struct LunarInfo {
    int solar_day = 1;
    int solar_month = 1;
    int solar_year = 2026;
    int solar_wday = 0;  // 0=Sun..6=Sat
    int solar_hour = 0;

    int day = 1;
    int month = 1;
    int year = 2026;
    bool leap = false;
    int jd = 0;

    int year_can = 0;
    int year_chi = 0;
    int month_can = 0;
    int month_chi = 0;
    int day_can = 0;
    int day_chi = 0;
    int hour_can = 0;
    int hour_chi = 0;

    bool is_good_day = false;
    bool is_good_hour = false;
    unsigned auspicious_hours_mask = 0;
};

inline constexpr const char* kCanNames[10] = {
    "Giáp", "Ất", "Bính", "Đinh", "Mậu", "Kỷ", "Canh", "Tân", "Nhâm", "Quý"
};

inline constexpr const char* kChiNames[12] = {
    "Tý", "Sửu", "Dần", "Mão", "Thìn", "Tỵ",
    "Ngọ", "Mùi", "Thân", "Dậu", "Tuất", "Hợi"
};

inline constexpr const char* kWeekdaysFull[7] = {
    "Chủ nhật", "Thứ hai", "Thứ ba", "Thứ tư", "Thứ năm", "Thứ sáu", "Thứ bảy"
};

inline constexpr const char* kWeekdaysShort[7] = {
    "CN", "T2", "T3", "T4", "T5", "T6", "T7"
};

inline constexpr const char* kHourRanges[12] = {
    "23-1", "1-3", "3-5", "5-7", "7-9", "9-11",
    "11-13", "13-15", "15-17", "17-19", "19-21", "21-23"
};

namespace detail {

inline int JdFromDate(int dd, int mm, int yy) {
    const int a = (14 - mm) / 12;
    const int y = yy + 4800 - a;
    const int m = mm + 12 * a - 3;
    int jd = dd + (153 * m + 2) / 5 + 365 * y + y / 4 - y / 100 + y / 400 - 32045;
    if (jd < 2299161) {
        jd = dd + (153 * m + 2) / 5 + 365 * y + y / 4 - 32083;
    }
    return jd;
}

inline double NewMoon(int k) {
    constexpr double kPi = 3.14159265358979323846;
    constexpr double kDr = kPi / 180.0;
    const double t = static_cast<double>(k) / 1236.85;
    const double t2 = t * t;
    const double t3 = t2 * t;
    double jd1 = 2415020.75933 + 29.53058868 * k + 0.0001178 * t2 - 0.000000155 * t3;
    jd1 += 0.00033 * std::sin((166.56 + 132.87 * t - 0.009173 * t2) * kDr);
    const double m = 359.2242 + 29.10535608 * k - 0.0000333 * t2 - 0.00000347 * t3;
    const double mpr = 306.0253 + 385.81691806 * k + 0.0107306 * t2 + 0.00001236 * t3;
    const double f = 21.2964 + 390.67050646 * k - 0.0016528 * t2 - 0.00000239 * t3;
    double c1 = (0.1734 - 0.000393 * t) * std::sin(m * kDr) + 0.0021 * std::sin(2 * kDr * m);
    c1 -= 0.4068 * std::sin(mpr * kDr) + 0.0161 * std::sin(kDr * 2 * mpr);
    c1 -= 0.0004 * std::sin(kDr * 3 * mpr);
    c1 += 0.0104 * std::sin(kDr * 2 * f) - 0.0051 * std::sin(kDr * (m + mpr));
    c1 -= 0.0074 * std::sin(kDr * (m - mpr)) + 0.0004 * std::sin(kDr * (2 * f + m));
    c1 -= 0.0004 * std::sin(kDr * (2 * f - m)) - 0.0006 * std::sin(kDr * (2 * f + mpr));
    c1 += 0.0010 * std::sin(kDr * (2 * f - mpr)) + 0.0005 * std::sin(kDr * (2 * mpr + m));
    const double deltat = (t < -11.0)
        ? (0.001 + 0.000839 * t + 0.0002261 * t2 - 0.00000845 * t3 - 0.000000081 * t * t3)
        : (-0.000278 + 0.000265 * t + 0.000262 * t2);
    return jd1 + c1 - deltat;
}

inline double SunLongitude(double jdn) {
    constexpr double kPi = 3.14159265358979323846;
    constexpr double kDr = kPi / 180.0;
    const double t = (jdn - 2451545.0) / 36525.0;
    const double t2 = t * t;
    const double m = 357.52910 + 35999.05030 * t - 0.0001559 * t2 - 0.00000048 * t * t2;
    const double l0 = 280.46645 + 36000.76983 * t + 0.0003032 * t2;
    double dl = (1.914600 - 0.004817 * t - 0.000014 * t2) * std::sin(kDr * m);
    dl += (0.019993 - 0.000101 * t) * std::sin(kDr * 2 * m) + 0.000290 * std::sin(kDr * 3 * m);
    double l = (l0 + dl) * kDr;
    l -= kPi * 2.0 * std::floor(l / (kPi * 2.0));
    return l;
}

inline int GetNewMoonDay(int k, double tz) {
    return static_cast<int>(std::floor(NewMoon(k) + 0.5 + tz / 24.0));
}

inline int GetSunLongitudeSegment(int day_number, double tz) {
    constexpr double kPi = 3.14159265358979323846;
    return static_cast<int>(std::floor(SunLongitude(day_number - 0.5 - tz / 24.0) / kPi * 6.0));
}

inline int GetLunarMonth11(int yy, double tz) {
    const int off = JdFromDate(31, 12, yy) - 2415021;
    const int k = static_cast<int>(std::floor(off / 29.530588853));
    int nm = GetNewMoonDay(k, tz);
    if (GetSunLongitudeSegment(nm, tz) >= 9) {
        nm = GetNewMoonDay(k - 1, tz);
    }
    return nm;
}

inline int GetLeapMonthOffset(int a11, double tz) {
    const int k = static_cast<int>(std::floor((a11 - 2415021.076998695) / 29.530588853 + 0.5));
    int last = 0;
    int i = 1;
    int arc = GetSunLongitudeSegment(GetNewMoonDay(k + i, tz), tz);
    do {
        last = arc;
        ++i;
        arc = GetSunLongitudeSegment(GetNewMoonDay(k + i, tz), tz);
    } while (arc != last && i < 14);
    return i - 1;
}

inline bool IsThanhLongGoodOffset(int offset) {
    // Thanh Long (0), Minh Duong (1), Kim Quy (4), Thien Duc (5), Ngoc Duong (7), Tu Menh (10)
    return offset == 0 || offset == 1 || offset == 4 || offset == 5 || offset == 7 || offset == 10;
}

inline unsigned AuspiciousHourMaskForDayChi(int day_chi) {
    // Starting chi for Thanh Long hour by day chi pair:
    // Dan/Than (2,8)->Ty(0); Mao/Dau (3,9)->Dan(2); Thin/Tuat (4,10)->Thin(4);
    // Ty/Hoi (5,11)->Ngo(6); Ty0/Ngo (0,6)->Than(8); Suu/Mui (1,7)->Tuat(10)
    static constexpr int kStartByPair[6] = {8, 10, 0, 2, 4, 6};
    const int start_chi = kStartByPair[day_chi % 6];
    unsigned mask = 0;
    for (int chi = 0; chi < 12; ++chi) {
        const int off = (chi - start_chi + 12) % 12;
        if (IsThanhLongGoodOffset(off)) {
            mask |= (1u << chi);
        }
    }
    return mask;
}

}  // namespace detail

inline LunarInfo ComputeLunarInfo(const std::tm& local, double tz = 7.0) {
    LunarInfo info;
    info.solar_day = local.tm_mday;
    info.solar_month = local.tm_mon + 1;
    info.solar_year = local.tm_year + 1900;
    info.solar_wday = (local.tm_wday >= 0 && local.tm_wday < 7) ? local.tm_wday : 0;
    info.solar_hour = local.tm_hour;

    const int day_number = detail::JdFromDate(info.solar_day, info.solar_month, info.solar_year);
    info.jd = day_number;

    const int k = static_cast<int>(std::floor((day_number - 2415021.076998695) / 29.530588853));
    int month_start = detail::GetNewMoonDay(k + 1, tz);
    if (month_start > day_number) {
        month_start = detail::GetNewMoonDay(k, tz);
    }

    int a11 = detail::GetLunarMonth11(info.solar_year, tz);
    int b11 = a11;
    int lunar_year = info.solar_year;
    if (a11 >= month_start) {
        a11 = detail::GetLunarMonth11(info.solar_year - 1, tz);
    } else {
        lunar_year = info.solar_year + 1;
        b11 = detail::GetLunarMonth11(info.solar_year + 1, tz);
    }

    const int lunar_day = day_number - month_start + 1;
    const int diff = (month_start - a11) / 29;
    bool lunar_leap = false;
    int lunar_month = diff + 11;
    if (b11 - a11 > 365) {
        const int leap_month_diff = detail::GetLeapMonthOffset(a11, tz);
        if (diff >= leap_month_diff) {
            lunar_month = diff + 10;
            if (diff == leap_month_diff) {
                lunar_leap = true;
            }
        }
    }
    if (lunar_month > 12) {
        lunar_month -= 12;
    }
    if (lunar_month >= 11 && diff < 4) {
        --lunar_year;
    }

    info.day = lunar_day;
    info.month = lunar_month;
    info.year = lunar_year;
    info.leap = lunar_leap;

    info.year_can = (lunar_year + 6) % 10;
    info.year_chi = (lunar_year + 8) % 12;
    info.month_can = (lunar_year * 12 + lunar_month + 3) % 10;
    info.month_chi = (lunar_month + 1) % 12;
    info.day_can = (day_number + 9) % 10;
    info.day_chi = (day_number + 1) % 12;

    info.hour_chi = ((info.solar_hour + 1) / 2) % 12;
    info.hour_can = ((info.day_can % 5) * 2 + info.hour_chi) % 10;

    // Day auspiciousness (Thanh Long Hoang Dao by lunar month)
    const int day_start_chi = ((lunar_month - 1) % 6) * 2;
    const int day_off = (info.day_chi - day_start_chi + 12) % 12;
    info.is_good_day = detail::IsThanhLongGoodOffset(day_off);

    info.auspicious_hours_mask = detail::AuspiciousHourMaskForDayChi(info.day_chi);
    info.is_good_hour = (info.auspicious_hours_mask & (1u << info.hour_chi)) != 0;
    return info;
}
inline void AppendText(
    char* buf,
    size_t buf_size,
    size_t& used,
    const char* text
) {
    if (buf == nullptr || text == nullptr || buf_size == 0) {
        return;
    }

    if (used >= buf_size) {
        return;
    }

    if (used == buf_size - 1) {
        buf[used] = '\0';
        return;
    }

    const size_t available = buf_size - used - 1;
    const size_t text_len = std::strlen(text);

    size_t copy_len =
        (text_len < available) ? text_len : available;

    // Avoid cutting a UTF-8 character in the middle.
    if (copy_len < text_len) {
        while (copy_len > 0 &&
               (static_cast<unsigned char>(text[copy_len]) & 0xC0) == 0x80) {
            --copy_len;
        }
    }

    if (copy_len > 0) {
        std::memcpy(buf + used, text, copy_len);
        used += copy_len;
    }

    buf[used] = '\0';
}
inline void FormatGoodHoursTwoLines(
    unsigned mask,
    char* buf,
    size_t buf_size
) {
    if (buf == nullptr || buf_size == 0) {
        return;
    }

    buf[0] = '\0';

    char items[6][16]{};
    int count = 0;

    for (int chi = 0; chi < 12 && count < 6; ++chi) {
        if (mask & (1u << chi)) {
            std::snprintf(
                items[count],
                sizeof(items[count]),
                "%s(%s)",
                kChiNames[chi],
                kHourRanges[chi]
            );

            ++count;
        }
    }

    if (count != 6) {
        return;
    }

    size_t used = 0;

    for (int i = 0; i < 6; ++i) {
        if (i == 3) {
            AppendText(buf, buf_size, used, "\n");
        } else if (i > 0) {
            AppendText(buf, buf_size, used, " · ");
        }

        AppendText(buf, buf_size, used, items[i]);
    }
}
}  // namespace moji_lunar
