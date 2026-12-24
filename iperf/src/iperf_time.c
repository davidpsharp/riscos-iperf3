/*
 * iperf, Copyright (c) 2014-2018, The Regents of the University of
 * California, through Lawrence Berkeley National Laboratory (subject
 * to receipt of any required approvals from the U.S. Dept. of
 * Energy).  All rights reserved.
 *
 * If you have questions about your rights to use or distribute this
 * software, please contact Berkeley Lab's Technology Transfer
 * Department at TTD@lbl.gov.
 *
 * NOTICE.  This software is owned by the U.S. Department of Energy.
 * As such, the U.S. Government has been granted for itself and others
 * acting on its behalf a paid-up, nonexclusive, irrevocable,
 * worldwide license in the Software to reproduce, prepare derivative
 * works, and perform publicly and display publicly.  Beginning five
 * (5) years after the date permission to assert copyright is obtained
 * from the U.S. Department of Energy, and subject to any subsequent
 * five (5) year renewals, the U.S. Government is granted for itself
 * and others acting on its behalf a paid-up, nonexclusive,
 * irrevocable, worldwide license in the Software to reproduce,
 * prepare derivative works, distribute copies to the public, perform
 * publicly and display publicly, and to permit others to do so.
 *
 * This code is distributed under a BSD style license, see the LICENSE
 * file for complete information.
 */


#include <stddef.h>

#include "iperf_config.h"
#include "iperf_time.h"

#if defined(__riscos__)

/*
 * RISC OS port: UnixLib's clocks count centiseconds. The HAL's counter 0 counts
 * down once a centisecond, so the monotonic time plus how far it has got gives
 * microseconds. A machine without that counter keeps centiseconds.
 */
#include <stdint.h>
#include <sys/time.h>
#include <kernel.h>
#include <swis.h>

static uint64_t
riscos_now_us(void)
{
    static unsigned int rate, period, last_cs, wraps;
    static uint64_t last;
    unsigned int cs, cs2, count;
    uint64_t us;

    if (rate == 0) {
        if (_swix(OS_Hardware, _IN(0)|_INR(8,9)|_OUT(0), 0, 0, 19, &rate) != NULL ||
            _swix(OS_Hardware, _IN(0)|_INR(8,9)|_OUT(0), 0, 0, 20, &period) != NULL ||
            rate == 0 || period == 0) {
            rate = 1;
            period = 0;
        }
    }
    do {
        _swix(OS_ReadMonotonicTime, _OUT(0), &cs);
        count = period;
        if (period != 0)
            _swix(OS_Hardware, _IN(0)|_INR(8,9)|_OUT(0), 0, 0, 21, &count);
        _swix(OS_ReadMonotonicTime, _OUT(0), &cs2);
    } while (cs != cs2);
    if (cs < last_cs)
        wraps++;
    last_cs = cs;
    us = (((uint64_t) wraps << 32) | cs) * 10000;
    if (period != 0 && count <= period)
        us += (uint64_t) (period - count) * 1000000 / rate;
    if (us < last)		/* the counter reloads just before the tick */
        us = last;
    last = us;
    return us;
}

int
iperf_time_now(struct iperf_time *now)
{
    uint64_t us = riscos_now_us();

    now->secs = (uint32_t) (us / 1000000);
    now->usecs = (uint32_t) (us % 1000000);
    return 0;
}

int
iperf_time_now_wallclock(struct iperf_time *now)
{
    static uint64_t base;	/* wall clock less monotonic time, so it's as fine */
    uint64_t us = riscos_now_us();

    if (base == 0) {
        struct timeval tv;
        int result = gettimeofday(&tv, NULL);
        if (result != 0)
            return result;
        base = (uint64_t) tv.tv_sec * 1000000 + tv.tv_usec - us;
    }
    us += base;
    now->secs = (uint32_t) (us / 1000000);
    now->usecs = (uint32_t) (us % 1000000);
    return 0;
}

#elif defined(HAVE_CLOCK_GETTIME)

#include <time.h>

int
clock_gettime_helper(struct iperf_time *now, clockid_t clk_id)
{
    struct timespec ts;
    int result;
    result = clock_gettime(clk_id, &ts);
    if (result == 0) {
        now->secs = (uint32_t) ts.tv_sec;
        now->usecs = (uint32_t) ts.tv_nsec / 1000;
    }
    return result;
}

int
iperf_time_now(struct iperf_time *now)
{
    return clock_gettime_helper(now, CLOCK_MONOTONIC);
}

int
iperf_time_now_wallclock(struct iperf_time *now)
{
    return clock_gettime_helper(now, CLOCK_REALTIME);
}

#else

#include <sys/time.h>

int
iperf_time_now_wallclock(struct iperf_time *now)
{
    struct timeval tv;
    int result;
    // Returns the non monotonic local wallclock time.
    result = gettimeofday(&tv, NULL);
    now->secs = (uint32_t) tv.tv_sec;
    now->usecs = (uint32_t) tv.tv_usec;
    return result;
}

int
iperf_time_now(struct iperf_time *now)
{
    return iperf_time_now_wallclock(now);
}

#endif

/* iperf_time_add_usecs
 *
 * Add a number of microseconds to a iperf_time.
 */
void
iperf_time_add_usecs(struct iperf_time *time1, uint64_t usecs)
{
    uint64_t total_usecs;

    total_usecs = time1->usecs + usecs;
    time1->secs += total_usecs / 1000000L;
    time1->usecs = total_usecs % 1000000L;
}

uint64_t
iperf_time_in_usecs(struct iperf_time *time)
{
    return time->secs * 1000000LL + time->usecs;
}

double
iperf_time_in_secs(struct iperf_time *time)
{
    return time->secs + time->usecs / 1000000.0;
}

/* iperf_time_compare
 *
 * Compare two timestamps
 *
 * Returns -1 if time1 is earlier, 1 if time1 is later,
 * or 0 if the timestamps are equal.
 */
int
iperf_time_compare(struct iperf_time *time1, struct iperf_time *time2)
{
    if (time1->secs < time2->secs)
        return -1;
    if (time1->secs > time2->secs)
        return 1;
    if (time1->usecs < time2->usecs)
        return -1;
    if (time1->usecs > time2->usecs)
        return 1;
    return 0;
}

/* iperf_time_diff
 *
 * Calculates the time from time2 to time1, assuming time1 is later than time2.
 * The diff will always be positive, so the return value should be checked
 * to determine if time1 was earlier than time2.
 *
 * Returns 1 if the time1 is less than or equal to time2, otherwise 0.
 */
int
iperf_time_diff(struct iperf_time *time1, struct iperf_time *time2, struct iperf_time *diff)
{
    int past = 0;
    int cmp = 0;

    cmp = iperf_time_compare(time1, time2);
    if (cmp == 0) {
        diff->secs = 0;
        diff->usecs = 0;
        past = 1;
    }
    else if (cmp == 1) {
        diff->secs = time1->secs - time2->secs;
        diff->usecs = time1->usecs;
        if (diff->usecs < time2->usecs) {
            diff->secs -= 1;
            diff->usecs += 1000000;
        }
        diff->usecs = diff->usecs - time2->usecs;
    } else {
        diff->secs = time2->secs - time1->secs;
        diff->usecs = time2->usecs;
        if (diff->usecs < time1->usecs) {
            diff->secs -= 1;
            diff->usecs += 1000000;
        }
        diff->usecs = diff->usecs - time1->usecs;
        past = 1;
    }

    return past;
}
