// A task that runs for ever, step by step: steps_go() lets it run until it waits, steps_pause() is where it waits
#pragma once
#include <stdbool.h>
#include <stdlib.h>
#include <ucontext.h>

typedef struct { ucontext_t task, test; void (*fn)(void *); bool begun, over; } steps_t;
static steps_t *s_begins;

static void steps_begin(void)
{
    steps_t *s = s_begins;
    s->fn(NULL);
    s->over = true;
    for (;;) swapcontext(&s->task, &s->test);
}

static void steps_go(steps_t *s, void (*fn)(void *))
{
    if (!s->begun) {
        s->begun = true;
        s->fn = fn;
        getcontext(&s->task);
        s->task.uc_stack.ss_size = 1 << 20;
        s->task.uc_stack.ss_sp = malloc(s->task.uc_stack.ss_size);
        makecontext(&s->task, steps_begin, 0);
        s_begins = s;
    }
    swapcontext(&s->test, &s->task);
}

static void steps_pause(steps_t *s) { swapcontext(&s->task, &s->test); }
