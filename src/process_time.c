/* FILETIME stores 100 ns intervals since 1601. Keep the fractional ticks when
 * translating between local-wall and UTC encodings, including DST changes. */
#ifndef _WIN32
#define _GNU_SOURCE
#endif
#include "platform_internal.h"
#include "pe_bytes.h"

#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

static uint32_t convert(R86PlatformCall *c, const uint8_t *in, uint8_t *out, uint8_t *extra)
{
    FILETIME ft, result;
    SYSTEMTIME st;
    WORD date, time;
    memcpy(&ft, in, sizeof ft);
    BOOL ok;
    switch (c->operation) {
    case R86P_FileTimeToSystemTime:
        ok = FileTimeToSystemTime(&ft, &st);
        if (ok) memcpy(out, &st, sizeof st);
        break;
    case R86P_FileTimeToDosDateTime:
        ok = FileTimeToDosDateTime(&ft, &date, &time);
        if (ok) { memcpy(out, &date, 2); memcpy(extra, &time, 2); }
        break;
    default:
        ok = c->operation == R86P_LocalFileTimeToFileTime
             ? LocalFileTimeToFileTime(&ft, &result) : FileTimeToLocalFileTime(&ft, &result);
        if (ok) memcpy(out, &result, sizeof result);
        break;
    }
    if (!ok) c->bridge->last_error = GetLastError();
    return ok != 0;
}
#else
#include <errno.h>
#include <time.h>

static void put16(uint8_t *p, unsigned word)
{
    p[0] = (uint8_t)word;
    p[1] = (uint8_t)(word >> 8);
}

static uint32_t convert(R86PlatformCall *c, const uint8_t *in, uint8_t *out, uint8_t *extra)
{
    uint64_t ticks = (uint64_t)pe_u32(in + 4) << 32 | pe_u32(in);
    if (ticks > INT64_MAX) return 0;
    const int64_t epoch = INT64_C(11644473600);
    time_t secs = (int64_t)(ticks / 10000000) - epoch;
    struct tm tm;
    if (c->operation == R86P_FileTimeToLocalFileTime) {
        if (!localtime_r(&secs, &tm)) return 0;
    } else if (!gmtime_r(&secs, &tm)) return 0;
    unsigned year = (unsigned)(tm.tm_year + 1900);
    if (c->operation == R86P_FileTimeToDosDateTime) {
        if (year < 1980 || year > 2107) return 0;
        put16(out, ((year - 1980) << 9) | ((tm.tm_mon + 1) << 5) | tm.tm_mday);
        put16(extra, (tm.tm_hour << 11) | (tm.tm_min << 5) | (tm.tm_sec / 2));
    } else if (c->operation == R86P_FileTimeToSystemTime) {
        unsigned fields[] = {year, (unsigned)tm.tm_mon + 1, (unsigned)tm.tm_wday,
                             (unsigned)tm.tm_mday, (unsigned)tm.tm_hour, (unsigned)tm.tm_min,
                             (unsigned)tm.tm_sec, (unsigned)(ticks % 10000000) / 10000};
        for (unsigned i = 0; i < 8; ++i) put16(out + 2*i, fields[i]);
    } else {
        tm.tm_isdst = -1;
        errno = 0;
        time_t shifted = c->operation == R86P_LocalFileTimeToFileTime ? mktime(&tm) : timegm(&tm);
        if ((shifted == (time_t)-1 && errno) || (int64_t)shifted < -epoch) return 0;
        uint64_t seconds = (uint64_t)((int64_t)shifted + epoch);
        if (seconds > (INT64_MAX - ticks % 10000000) / 10000000) return 0;
        uint64_t translated = seconds * 10000000 + ticks % 10000000;
        r86_put_u32(out, (uint32_t)translated);
        r86_put_u32(out + 4, (uint32_t)(translated >> 32));
    }
    return 1;
}
#endif

uint32_t r86_platform_time(R86PlatformCall *c)
{
    int dos = c->operation == R86P_FileTimeToDosDateTime;
    unsigned size = dos ? 2 : c->operation == R86P_FileTimeToSystemTime ? 16 : 8;
    const uint8_t *in = r86_platform_range(c, c->a[0], 8, false);
    if (!in) return 0;
    uint8_t *out = r86_platform_range(c, c->a[1], size, true);
    if (!out) return 0;
    uint8_t *extra = dos ? r86_platform_range(c, c->a[2], 2, true) : NULL;
    if (dos && !extra) return 0;
    uint32_t ok = convert(c, in, out, extra);
#ifndef _WIN32
    if (!ok) c->bridge->last_error = 87;
#endif
    return ok;
}
