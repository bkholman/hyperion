/* SPDX-License-Identifier: QPL-1.0 */
/* Copyright (c) 2026 Dezota LLC */

#include <assert.h>
#include <stdbool.h>
#include <stdio.h>

static bool logger_lock;
static int logger_cond;
static int cursor;
static int wrapped;
static int logger_bufsize = 12;

static void obtain_lock(bool *lock)
{
    assert(lock == &logger_lock && !*lock);
    *lock = true;
}

static void release_lock(bool *lock)
{
    assert(lock == &logger_lock && *lock);
    *lock = false;
}

static void broadcast_condition(int *condition)
{
    assert(condition == &logger_cond && logger_lock);
    ++*condition;
}

static int *protected_field(int *field)
{
    assert(logger_lock && "logger cursor and wrap must be published under the logger lock");
    return field;
}

#define logger_currmsg (*protected_field(&cursor))
#define logger_wrapped (*protected_field(&wrapped))
static void publish(int bytes_read)
{
    #include "logger_publish.inc"
}

int main(void)
{
    publish(5);
    assert(cursor == 5 && !wrapped && logger_cond == 1 && !logger_lock);
    publish(7);
    assert(cursor == 0 && wrapped && logger_cond == 2 && !logger_lock);
    publish(3);
    assert(cursor == 3 && wrapped && logger_cond == 3 && !logger_lock);
    puts("PASS non-wrapping and wrapping cursor publication under the logger lock");
}
