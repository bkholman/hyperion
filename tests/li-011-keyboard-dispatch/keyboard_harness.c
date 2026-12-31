/* SPDX-License-Identifier: QPL-1.0 */
/* Copyright (c) 2026 Dezota LLC */

#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#define PANEL_REFRESH_RATE_FAST 1

static int kb_read_cond;
static int kb_data_cond;
static bool kb_lock;
static bool kb_data_ready;
static bool hercules_has_exited;
static char input[] = "gpr 1=12345678";
static char *cmdbuf = input;
static char *cmd = input;
static unsigned waits;
static unsigned processed;

static void obtain_lock(bool *lock)
{
    assert(lock == &kb_lock && !*lock);
    *lock = true;
}

static void release_lock(bool *lock)
{
    assert(lock == &kb_lock && *lock);
    *lock = false;
}

static void broadcast_condition(int *condition)
{
    assert(condition == &kb_read_cond && kb_lock);
}

static int timed_wait_condition_relative_usecs(int *condition, bool *lock,
                                               int usecs, void *unused)
{
    assert(condition == &kb_data_cond && lock == &kb_lock && *lock);
    assert(usecs == 1000 && unused == NULL);
    if (++waits == 1)
        kb_data_ready = true;
    else
        hercules_has_exited = true;

    /* The producer published a command as the first timed wait expired. */
    return ETIMEDOUT;
}

static void process_command(const char *command)
{
    assert(kb_lock && strcmp(command, input) == 0);
    ++processed;
}

int main(void)
{
    (void)cmdbuf;
    (void)cmd;
    #include "keyboard_dispatch.inc"
    assert(processed == 1 && waits == 2 && !kb_data_ready && !kb_lock);
    puts("PASS a command published at the timeout was dispatched once");
}
