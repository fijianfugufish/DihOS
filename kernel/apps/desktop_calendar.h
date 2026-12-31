#pragma once
struct CalendarMonth
{
    int year, month, days, first, today;
};

static int days_in_month(int y,int m)
{
    static const int lengths[]={31,28,31,30,31,30,31,31,30,31,30,31};
    return lengths[m]+(m==1 && !(y%4) && (y%100 || !(y%400)));
}

// Years 1970-9999, Monday in column zero. Only the displayed civil date is offset.
static CalendarMonth calendar_month(uint64_t seconds,int offset,int shift)
{
    if (seconds>=253402300800ull || shift < -1200 || shift > 1200) return {};
    int64_t local=(int64_t)seconds+offset*60;
    int d=(int)(local/86400)-(local<0 && local%86400!=0);
    int y=1970,m=0,first=((d%7)+10)%7;
    if (d<0) { y=1969;m=11;d+=31; }
    while (d>=days_in_month(y,m)) {
        d-=days_in_month(y,m);
        if (++m==12) { m=0; ++y; }
    }
    first=(first-d%7+7)%7;
    int today=shift ? 0 : d+1;
    while (shift>0) {
        first=(first+days_in_month(y,m))%7;
        if (++m==12) { m=0; ++y; }
        --shift;
    }
    while (shift<0) {
        if (--m<0) { m=11; --y; }
        first=(first+35-days_in_month(y,m))%7;
        ++shift;
    }
    return {y,m,days_in_month(y,m),first,today};
}
