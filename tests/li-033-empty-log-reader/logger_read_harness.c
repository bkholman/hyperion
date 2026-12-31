/* SPDX-License-Identifier: QPL-1.0 */
/* Copyright (c) 2026 Dezota LLC. Adapted from the LittleIron Emulator logger read fixture. */

#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#define DLL_EXPORT

typedef struct { bool held; } LOCK;
typedef struct { unsigned publications; } COND;

static LOCK logger_lock;
static COND logger_cond;
static char sample[12];
static char sentinel;
static char *logger_buffer = sample;
static int logger_bufsize = sizeof(sample);
static int logger_currmsg;
static int logger_wrapped;
static int logger_active;

enum WaitEvent { SPURIOUS_WAKE, FIRST_MESSAGE, FIRST_FULL_BUFFER, SHUTDOWN };
static const enum WaitEvent *wait_events;
static size_t wait_count;
static size_t next_wait;

enum { LOG_NOBLOCK, LOG_BLOCK };

static void obtain_lock(LOCK *lock)
{
    assert(lock == &logger_lock && !lock->held);
    lock->held = true;
}

static void release_lock(LOCK *lock)
{
    assert(lock == &logger_lock && lock->held);
    lock->held = false;
}

static void broadcast_condition(COND *condition)
{
    assert(condition == &logger_cond && logger_lock.held);
    ++condition->publications;
}

static void append_message(const char *message)
{
    int bytes_read = (int)strlen(message);
    assert(bytes_read <= logger_bufsize - logger_currmsg);
    memcpy(logger_buffer + logger_currmsg, message, (size_t)bytes_read);

    obtain_lock(&logger_lock);
    logger_currmsg += bytes_read;
    if (logger_currmsg == logger_bufsize)
    {
        logger_currmsg = 0;
        logger_wrapped = true;
    }
    broadcast_condition(&logger_cond);
    release_lock(&logger_lock);
}

static void wait_condition(COND *condition, LOCK *lock)
{
    assert(condition == &logger_cond && lock->held && next_wait < wait_count);
    release_lock(lock);

    switch (wait_events[next_wait++])
    {
        case SPURIOUS_WAKE:
            break;
        case FIRST_MESSAGE:
            append_message("ready");
            break;
        case FIRST_FULL_BUFFER:
            append_message("ABCDEFGHIJKL");
            break;
        case SHUTDOWN:
            obtain_lock(lock);
            logger_active = false;
            broadcast_condition(condition);
            release_lock(lock);
            break;
    }

    obtain_lock(lock);
}

#include "logger_read.inc"

static void reset(const enum WaitEvent *events, size_t count)
{
    assert(!logger_lock.held);
    memset(sample, '.', sizeof(sample));
    logger_currmsg = 0;
    logger_wrapped = false;
    logger_active = true;
    logger_cond.publications = 0;
    wait_events = events;
    wait_count = count;
    next_wait = 0;
}

static void expect_message(int *cursor, int blocking, const char *expected, int offset, int next)
{
    char *message = NULL;
    const int length = log_read(&message, cursor, blocking);
    assert(!logger_lock.held);
    assert(length == (int)strlen(expected) && message == sample + offset && *cursor == next);
    assert(memcmp(message, expected, (size_t)length) == 0);
}

static void expect_no_message(int *cursor, int blocking, int expected_cursor, char *expected_pointer)
{
    char *message = &sentinel;
    assert(log_read(&message, cursor, blocking) == 0);
    assert(!logger_lock.held && *cursor == expected_cursor && message == expected_pointer);
}

static void nonblocking_first_message(void)
{
    reset(NULL, 0);
    int cursor = -1;
    expect_no_message(&cursor, LOG_NOBLOCK, -1, &sentinel);
    assert(next_wait == 0 && logger_cond.publications == 0);
    append_message("ready");
    expect_message(&cursor, LOG_NOBLOCK, "ready", 0, 5);
    expect_no_message(&cursor, LOG_NOBLOCK, 5, &sentinel);
}

static void blocking_first_message(void)
{
    const enum WaitEvent events[] = {SPURIOUS_WAKE, FIRST_MESSAGE};
    reset(events, sizeof(events) / sizeof(events[0]));
    int cursor = -1;
    expect_message(&cursor, LOG_BLOCK, "ready", 0, 5);
    assert(next_wait == 2 && logger_cond.publications == 1);
}

static void first_full_buffer(void)
{
    const enum WaitEvent events[] = {FIRST_FULL_BUFFER};
    reset(events, sizeof(events) / sizeof(events[0]));
    int cursor = -1;
    expect_message(&cursor, LOG_BLOCK, "ABCDEFGHIJKL", 0, 0);
    assert(next_wait == 1 && logger_wrapped && logger_cond.publications == 1);
    expect_no_message(&cursor, LOG_NOBLOCK, 0, &sentinel);
}

static void wrapped_history_and_follow_up(void)
{
    reset(NULL, 0);
    append_message("ABCDEFGH");
    append_message("IJKL");
    append_message("MNOP");
    assert(logger_currmsg == 4 && logger_wrapped && logger_cond.publications == 3);
    int cursor = -1;
    expect_message(&cursor, LOG_NOBLOCK, "EFGHIJKL", 4, 0);
    expect_message(&cursor, LOG_NOBLOCK, "MNOP", 0, 4);
    expect_no_message(&cursor, LOG_NOBLOCK, 4, &sentinel);
    append_message("QR");
    expect_message(&cursor, LOG_NOBLOCK, "QR", 4, 6);
}

static void shutdown_with_waiting_reader(void)
{
    const enum WaitEvent events[] = {SHUTDOWN};
    reset(events, sizeof(events) / sizeof(events[0]));
    int cursor = -1;
    expect_no_message(&cursor, LOG_BLOCK, 0, sample);
    assert(!logger_active && next_wait == 1 && logger_cond.publications == 1);
    expect_no_message(&cursor, LOG_BLOCK, 0, sample);
    expect_no_message(&cursor, LOG_NOBLOCK, 0, &sentinel);
}

int main(void)
{
    nonblocking_first_message();
    blocking_first_message();
    first_full_buffer();
    wrapped_history_and_follow_up();
    shutdown_with_waiting_reader();
    puts("PASS empty and first-message reads, spurious wake, exact first wrap, wrapped history, follow-up, shutdown");
    return 0;
}
