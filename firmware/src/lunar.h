#pragma once
#include <Arduino.h>
#include <math.h>

namespace LunarCal {

struct LunarDate {
    int day;
    int month;
    int year;
    bool leap;
};

static inline int jdFromDate(int dd, int mm, int yy) {
    int a = (14 - mm) / 12;
    int y = yy + 4800 - a;
    int m = mm + 12 * a - 3;
    int jd = dd + (153 * m + 2) / 5 + 365 * y + y / 4 - y / 100 + y / 400 - 32045;
    if (jd < 2299161) {
        jd = dd + (153 * m + 2) / 5 + 365 * y + y / 4 - 32083;
    }
    return jd;
}

static inline int newMoonDay(int k) {
    const double PI_V = 3.14159265358979323846;
    const double dr = PI_V / 180.0;
    double T = k / 1236.85;
    double T2 = T * T;
    double T3 = T2 * T;
    double jd1 = 2415020.75933 + 29.53058868 * k + 0.0001178 * T2 - 0.000000155 * T3;
    jd1 += 0.00033 * sin((166.56 + 132.87 * T - 0.009173 * T2) * dr);
    double M = 359.2242 + 29.10535608 * k - 0.0000333 * T2 - 0.00000347 * T3;
    double Mpr = 306.0253 + 385.81691806 * k + 0.0107306 * T2 + 0.00001236 * T3;
    double F = 21.2964 + 390.67050646 * k - 0.0016528 * T2 - 0.00000239 * T3;
    double C1 = (0.1734 - 0.000393 * T) * sin(M * dr) + 0.0021 * sin(2 * dr * M);
    C1 -= 0.4068 * sin(Mpr * dr) + 0.0161 * sin(dr * 2 * Mpr) - 0.0004 * sin(dr * 3 * Mpr);
    C1 += 0.0104 * sin(dr * 2 * F) - 0.0051 * sin(dr * (M + Mpr)) - 0.0074 * sin(dr * (M - Mpr));
    C1 += 0.0004 * sin(dr * (2 * F + M)) - 0.0004 * sin(dr * (2 * F - M)) - 0.0006 * sin(dr * (2 * F + Mpr));
    C1 += 0.0010 * sin(dr * (2 * F - Mpr)) + 0.0005 * sin(dr * (2 * Mpr + M));
    double dt = (T < -11.0)
        ? (0.001 + 0.000839 * T + 0.0002261 * T2 - 0.00000845 * T3 - 0.000000081 * T * T3)
        : (-0.000278 + 0.000265 * T + 0.000262 * T2);
    return (int)floor(jd1 + C1 - dt + 0.5 + 7.0 / 24.0);
}

static inline int sunSector(int jdn) {
    const double PI_V = 3.14159265358979323846;
    const double dr = PI_V / 180.0;
    double T = (jdn - 2451545.5 - 7.0 / 24.0) / 36525.0;
    double T2 = T * T;
    double M = 357.52910 + 35999.05030 * T - 0.0001559 * T2 - 0.00000048 * T * T2;
    double L0 = 280.46645 + 36000.76983 * T + 0.0003032 * T2;
    double DL = (1.914600 - 0.004817 * T - 0.000014 * T2) * sin(dr * M);
    DL += (0.019993 - 0.000101 * T) * sin(dr * 2 * M) + 0.000290 * sin(dr * 3 * M);
    double L = (L0 + DL) * dr;
    L -= PI_V * 2.0 * floor(L / (PI_V * 2.0));
    return (int)floor(L / PI_V * 6.0);
}

static inline int month11(int yy) {
    int off = jdFromDate(31, 12, yy) - 2415021;
    int k = (int)floor(off / 29.530588853);
    int nm = newMoonDay(k);
    if (sunSector(nm) >= 9) nm = newMoonDay(k - 1);
    return nm;
}

static inline int leapOffset(int a11) {
    int k = (int)floor((a11 - 2415021.076998695) / 29.530588853 + 0.5);
    int last = 0;
    int i = 1;
    int arc = sunSector(newMoonDay(k + i));
    while (arc != last && i < 14) {
        last = arc;
        i++;
        arc = sunSector(newMoonDay(k + i));
    }
    return i - 1;
}

static inline LunarDate solar2lunar(int dd, int mm, int yy) {
    int dayNum = jdFromDate(dd, mm, yy);
    int k = (int)floor((dayNum - 2415021.076998695) / 29.530588853);
    int monthStart = newMoonDay(k + 1);
    if (monthStart > dayNum) monthStart = newMoonDay(k);
    int a11 = month11(yy);
    int b11 = a11;
    int lunarYear = yy;
    if (a11 >= monthStart) {
        a11 = month11(yy - 1);
    } else {
        lunarYear = yy + 1;
        b11 = month11(yy + 1);
    }
    int lunarDay = dayNum - monthStart + 1;
    int diff = (int)floor((monthStart - a11) / 29.0);
    bool lunarLeap = false;
    int lunarMonth = diff + 11;
    if (b11 - a11 > 365) {
        int lOff = leapOffset(a11);
        if (diff >= lOff) {
            lunarMonth = diff + 10;
            if (diff == lOff) lunarLeap = true;
        }
    }
    if (lunarMonth > 12) lunarMonth -= 12;
    if (lunarMonth >= 11 && diff < 4) lunarYear -= 1;
    return {lunarDay, lunarMonth, lunarYear, lunarLeap};
}

static inline String yearName(int ly) {
    static const char* CAN[10] = {"Canh", "Tân", "Nhâm", "Quý", "Giáp", "Ất", "Bính", "Đinh", "Mậu", "Kỷ"};
    static const char* CHI[12] = {"Thân", "Dậu", "Tuất", "Hợi", "Tý", "Sửu", "Dần", "Mão", "Thìn", "Tỵ", "Ngọ", "Mùi"};
    int c = ((ly % 10) + 10) % 10;
    int ch = ((ly % 12) + 12) % 12;
    return String(CAN[c]) + " " + String(CHI[ch]);
}

static inline const char* holidayOf(int d, int m, const LunarDate& l) {
    if (d == 1 && m == 1) return "Tết Dương";
    if (d == 30 && m == 4) return "Giải phóng";
    if (d == 1 && m == 5) return "Quốc tế LĐ";
    if (d == 2 && m == 9) return "Quốc khánh";
    if (!l.leap) {
        if (l.month == 1 && l.day == 1) return "Mùng 1 Tết";
        if (l.month == 1 && l.day == 2) return "Mùng 2 Tết";
        if (l.month == 1 && l.day == 3) return "Mùng 3 Tết";
        if (l.month == 3 && l.day == 10) return "Giỗ Tổ";
        if (l.month == 8 && l.day == 15) return "Trung thu";
    }
    if (l.day == 1) return "Mùng 1";
    if (l.day == 15) return "Rằm";
    return "";
}

} // namespace LunarCal
