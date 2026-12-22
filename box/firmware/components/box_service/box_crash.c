// Kiste: crash recorder. Uses the linker (--wrap) to run before the panic handler of ESP-IDF and
// stores reason, task, program counter and backtrace in RTC memory, which survives a restart.
// Read it: GET /lastlog (at the top), resolve addresses with addr2line and build/kiste.elf.
#include <stdio.h>
#include <string.h>
#include "esp_attr.h"
#include "esp_cpu.h"
#include "esp_debug_helpers.h"
#include "esp_private/panic_internal.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "xtensa_context.h"

#define CRASH_MAGIC 0x43524153u
#define CRASH_BT 24

typedef struct {
    uint32_t magic;
    uint32_t pc, exccause, excvaddr, n;
    uint32_t bt[CRASH_BT];
    char reason[64];
    char details[128];
    char task[20];
} box_crash_t;

static RTC_NOINIT_ATTR box_crash_t s_crash;
static char s_report[640];

extern char *g_panic_abort_details;
void __real_esp_panic_handler(panic_info_t *info);

// Turn a return address from the stack into a real code address (Xtensa: upper 2 bits = window size, -3 = call)
static uint32_t stack_pc(uint32_t pc)
{
    if (pc & 0x80000000u) pc = (pc & 0x3fffffffu) | 0x40000000u;
    return pc - 3;
}

static void copy(char *d, const char *s, size_t n)
{
    size_t i = 0;
    if (s) {
        for (; i + 1 < n && s[i]; i++) d[i] = s[i];
    }
    d[i] = '\0';
}

void __wrap_esp_panic_handler(panic_info_t *info)
{
    s_crash.magic = 0;
    s_crash.pc = s_crash.exccause = s_crash.excvaddr = s_crash.n = 0;
    copy(s_crash.reason, info ? info->reason : NULL, sizeof(s_crash.reason));
    copy(s_crash.details, g_panic_abort_details ? g_panic_abort_details : (info ? info->description : NULL),
         sizeof(s_crash.details));
    TaskHandle_t t = info ? xTaskGetCurrentTaskHandleForCore(info->core) : NULL;
    copy(s_crash.task, t ? pcTaskGetName(t) : "?", sizeof(s_crash.task));
    const XtExcFrame *f = info ? (const XtExcFrame *)info->frame : NULL;
    if (f) {
        s_crash.pc = f->pc;
        s_crash.exccause = f->exccause;
        s_crash.excvaddr = f->excvaddr;
        esp_backtrace_frame_t fr = {.pc = f->pc, .sp = f->a1, .next_pc = f->a0, .exc_frame = (void *)f};
        s_crash.bt[s_crash.n++] = fr.pc;   // first entry = the place of the crash itself
        while (s_crash.n < CRASH_BT && fr.next_pc != 0 && esp_backtrace_get_next_frame(&fr)) {
            s_crash.bt[s_crash.n++] = stack_pc(fr.pc);
        }
    }
    s_crash.magic = CRASH_MAGIC;
    __real_esp_panic_handler(info);
}

// Call once at the start: returns a saved crash (and deletes it), otherwise NULL
const char *box_crash_report(void)
{
    static bool done;
    if (!done) {
        done = true;
        if (s_crash.magic == CRASH_MAGIC && s_crash.n <= CRASH_BT) {
            s_crash.reason[sizeof(s_crash.reason) - 1] = s_crash.details[sizeof(s_crash.details) - 1] = 0;
            s_crash.task[sizeof(s_crash.task) - 1] = 0;
            int len = snprintf(s_report, sizeof(s_report),
                               "CRASH: %s (%s) in task \"%s\"\nPC 0x%08lx EXCCAUSE %lu EXCVADDR 0x%08lx\nBacktrace:",
                               s_crash.reason, s_crash.details, s_crash.task, (unsigned long)s_crash.pc,
                               (unsigned long)s_crash.exccause, (unsigned long)s_crash.excvaddr);
            for (uint32_t i = 0; i < s_crash.n && len > 0 && len < (int)sizeof(s_report) - 12; i++) {
                len += snprintf(s_report + len, sizeof(s_report) - len, " 0x%08lx", (unsigned long)s_crash.bt[i]);
            }
            if (len > 0 && len < (int)sizeof(s_report) - 2) strcat(s_report, "\n");
        }
        s_crash.magic = 0;
    }
    return s_report[0] ? s_report : NULL;
}
