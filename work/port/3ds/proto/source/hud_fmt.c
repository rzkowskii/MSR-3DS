#include "hud_fmt.h"
#include <string.h>

/* Port of FUN_8c07d0da (oracle: emu-call, see oracle/timefmt.json).
   Leading zero suppression: hours shown only if non-zero, as "H'";
   tens-of-minutes digit only if >=10 min or hours; minutes unit + ':' only if
   minutes or hours; tens-of-seconds digit only if >=10 s or minutes or hours;
   then seconds unit, '.', 3 millisecond digits. */
char *hud_fmt_time(char *out, size_t cap, long ms)
{
    char *p = out;
    if (cap < 16) { if (cap) out[0] = 0; return out; }
    if (ms < 0) ms = 0;
    if (ms >= 36000000L) { strcpy(out, "-:--.---"); return out; }
    long h = ms / 3600000L; ms -= h * 3600000L;
    long m = ms / 60000L;   ms -= m * 60000L;
    long s = ms / 1000L;    ms -= s * 1000L;
    if (h) { *p++ = (char)('0' + h); *p++ = '\''; }
    if (m >= 10 || h) *p++ = (char)('0' + m / 10);
    if (m || h) { *p++ = (char)('0' + m % 10); *p++ = ':'; }
    if (s >= 10 || m || h) *p++ = (char)('0' + s / 10);
    *p++ = (char)('0' + s % 10);
    *p++ = '.';
    *p++ = (char)('0' + ms / 100);
    *p++ = (char)('0' + (ms / 10) % 10);
    *p++ = (char)('0' + ms % 10);
    *p = 0;
    return out;
}

/* Port of FUN_8c07d33a (vectors: tools/hud_left_vectors.txt): as above with tenths, ':' after the minutes. */
char *hud_fmt_left(char *out, size_t cap, long ms)
{
    char *p = out;
    if (cap < 16) { if (cap) out[0] = 0; return out; }
    if (ms < 0) ms = 0;
    if (ms >= 36000000L) { strcpy(out, "-'--:--.-"); return out; }
    long h = ms / 3600000L; ms -= h * 3600000L;
    long m = ms / 60000L;   ms -= m * 60000L;
    long s = ms / 1000L;    ms -= s * 1000L;
    if (h) { *p++ = (char)('0' + h); *p++ = '\''; }
    if (m >= 10 || h) *p++ = (char)('0' + m / 10);
    if (m || h) { *p++ = (char)('0' + m % 10); *p++ = ':'; }
    if (s >= 10 || m || h) *p++ = (char)('0' + s / 10);
    *p++ = (char)('0' + s % 10);
    *p++ = '.';
    *p++ = (char)('0' + ms / 100);
    *p = 0;
    return out;
}

/* Port of FUN_8c07d550 (vectors: tools/hud_delta_vectors.txt): signed split delta, ':' after hours, '\'' after minutes. */
char *hud_fmt_delta(char *out, size_t cap, long ms)
{
    char *p = out;
    if (cap < 16) { if (cap) out[0] = 0; return out; }
    if (ms <= -36000000L || ms >= 36000000L) { strcpy(out, "-:--'--.---"); return out; }
    *p++ = ms < 0 ? '-' : '+';
    long a = ms < 0 ? -ms : ms;
    long h = a / 3600000L; a -= h * 3600000L;
    long m = a / 60000L;   a -= m * 60000L;
    long s = a / 1000L;    a -= s * 1000L;
    if (h) { *p++ = (char)('0' + h); *p++ = ':'; }
    if (m >= 10 || h) *p++ = (char)('0' + m / 10);
    if (m || h) { *p++ = (char)('0' + m % 10); *p++ = '\''; }
    if (s >= 10 || m || h) *p++ = (char)('0' + s / 10);
    *p++ = (char)('0' + s % 10);
    *p++ = '.';
    *p++ = (char)('0' + a / 100);
    *p++ = (char)('0' + (a / 10) % 10);
    *p++ = (char)('0' + a % 10);
    *p = 0;
    return out;
}
