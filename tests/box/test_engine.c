// Stories of the voice engine (voice_engine.c) on the simulated box: what do you hear and see?
// Trace: pling = recording, plong = end, tock = dropped, gong, play:2.1 = answer 2, part 1 read out,
// front = voice app brought to the front.
#include "sim.h"
#include "box_power.h"
#include "../../box/firmware/components/VoiceApp/voice_engine.c"

static int s_fail, s_checks;
#define CHECK(cond, ...) do { s_checks++; if (!(cond)) { s_fail++; printf("  ERROR %s:%d: %s | ", __func__, __LINE__, #cond); \
    printf(__VA_ARGS__); printf("\n    trace: %s\n", S->trace); } } while (0)
#define HEARD(want) CHECK(strcmp(S->trace, want) == 0, "expected: %s", want)

// ---- building blocks
static void press(void) { S->press_at = S->now; S->presses++; ve_start_recording(); }
static void release(void) { ve_stop_and_send(); }
static void speak(double at, double secs) { sim_at(at, press); sim_at(at + secs, release); }
static void tap(void) { ve_read_late(); }
static void net_off(void) { S->wlan = false; }
static void net_on(void) { S->wlan = true; }
static void srv_off(void) { S->server_up = false; }
static void srv_on(void) { S->server_up = true; }
static void dark(void) { S->screen = BOX_SCREEN_OFF; ve_forget_shown(); }
static void dim(void) { S->screen = BOX_SCREEN_DIM; }
static void light(void) { S->screen = BOX_SCREEN_ON; }
static void as_owner(void) { strcpy(S->who, "owner"); S->delay = 3000000; }
static void as_kid(void) { strcpy(S->who, "kids"); S->delay = 3000000; }
static void as_unclear(void) { strcpy(S->who, "unclear"); S->delay = 500000; S->parts = 1; }
static void slow(void) { S->delay = 40000000; }
static void slower(void) { S->delay = 120000000; }
static void freeze(void) { S->frozen = true; }
static void thaw(void) { S->frozen = false; }
static void cancel(void) { ve_cancel(); }
static void front(void) { sim_trace("front"); S->screen = BOX_SCREEN_ON; }
static void boot(void)
{
    ve_init();
    ve_set_foreground_cb(front);
    ve_board_ready();
}
static int times(const char *what)
{
    int n = 0;
    for (const char *p = S->trace; (p = strstr(p, what)); p++) n++;
    return n;
}
static bool heard_all(int job)
{
    char a[24], b[24];
    snprintf(a, sizeof(a), "play:%d.1 ", job);
    snprintf(b, sizeof(b), "play:%d.2 ", job);
    return strstr(S->trace, a) && strstr(S->trace, b);
}
static bool shown(const char *t) { return strstr(s_st.answer, t) != NULL; }

// The results of a simulated start reach the test through shared memory (S) and the return value:
// so checks run in the child process, the exit code counts the errors.
#define STORY(name) static void name##_script(void); \
    static void name(void) { sim_boot(name##_run, false); } \
    static void name##_run(void) { boot(); name##_script(); fflush(stdout); if (s_fail) _exit(1); } \
    static void name##_script(void)

#define DECL(name) static void name##_run(void)

static void must_fail_run(void) { _exit(1); }
static void must_fail(void) { printf("expected: "); sim_boot(must_fail_run, false); }

DECL(woken_by_the_key);
static void woken_by_the_key_run(void)
{
    boot();
    speak(0.9, 3);   // the recording is done before Wi-Fi is up
    sim_run(40);
    HEARD("pling plong play:1.1 play:1.2 ");
    fflush(stdout);
    if (s_fail) _exit(1);
}
static void woken_by_the_key(void) { sim_boot(woken_by_the_key_run, true); }

// A short recording right after waking up can be over before the memory card is ready. It has to get onto the card
// later, otherwise it is lost as soon as the upload fails.
static void woken_card_late(double server_back, int jobs)
{
    ve_init();
    ve_set_foreground_cb(front);
    srv_off();
    speak(0.9, 2);
    sim_at(4.3, ve_board_ready);
    sim_at(server_back, srv_on);
    sim_run(200);
    CHECK(S->jobs_n == jobs, "%d jobs, the recording is lost", S->jobs_n);
    CHECK(!times("tock"), "says that it is dropped: %s", S->trace);
    fflush(stdout);
    if (s_fail) _exit(1);
}
DECL(card_ready_after_the_recording);
static void card_ready_after_the_recording_run(void) { woken_card_late(70, 1); }
static void card_ready_after_the_recording(void) { sim_boot(card_ready_after_the_recording_run, true); }

// The recording waits on the card for the Wi-Fi (in the simulation there after 4.5 s) and goes out at once. If the card
// takes longer than the Wi-Fi, the question waits for it, but not beyond 5.5 s.
static void woken_and_sent(double board, double from, double to)
{
    const int64_t start = S->now;
    ve_init();
    ve_set_foreground_cb(front);
    speak(0.9, 2);
    sim_at(board, ve_board_ready);
    sim_run(40);
    const double at = (S->jobs[0].at - start) / 1e6;
    CHECK(S->jobs_n == 1 && at >= from && at <= to, "%d jobs, the first one after %.2f s", S->jobs_n, at);
    HEARD("pling plong play:1.1 play:1.2 ");
    fflush(stdout);
    if (s_fail) _exit(1);
}
DECL(woken_and_sent_at_once);
static void woken_and_sent_at_once_run(void) { woken_and_sent(4.0, 4.5, 5.1); }
static void woken_and_sent_at_once(void) { sim_boot(woken_and_sent_at_once_run, true); }
DECL(woken_and_the_card_is_late);
static void woken_and_the_card_is_late_run(void) { woken_and_sent(5.0, 5.0, 5.45); }
static void woken_and_the_card_is_late(void) { sim_boot(woken_and_the_card_is_late_run, true); }
DECL(woken_and_no_card);
static void woken_and_no_card_run(void) { woken_and_sent(9.0, 5.5, 6.1); }
static void woken_and_no_card(void) { sim_boot(woken_and_no_card_run, true); }

DECL(question);
STORY(question)
{
    speak(10, 3);
    sim_run(40);
    HEARD("pling plong play:1.1 play:1.2 ");
    CHECK(s_st.state == VE_DONE && shown("Part 1.1\nPart 1.2") && strcmp(s_st.transcript, "Question 1") == 0, "%s", s_st.answer);
    CHECK(S->jobs[0].samples > 38000 && S->jobs[0].samples < 43000, "%d samples for 3 s minus pling and settling", S->jobs[0].samples);
    CHECK(rq_count() == 0, "queue %d", rq_count());
}
DECL(too_short);
STORY(too_short)
{
    speak(10, 0.6);   // 0.18 s of it pling and 0.25 s settling: less than 0.5 s of speech
    sim_run(20);
    HEARD("pling tock ");
    CHECK(S->jobs_n == 0 && s_st.state == VE_ERROR && rq_count() == 0, "%d jobs", S->jobs_n);
}
DECL(too_short_keeps_waiting_ones);
STORY(too_short_keeps_waiting_ones)
{
    sim_at(9, slow);
    speak(10, 3);
    speak(20, 0.6);
    sim_run(140);
    CHECK(strstr(S->trace, "play:1.1 play:1.2") != NULL, "answer 1 is missing");
    speak(141, 3);
    sim_run(200);
    CHECK(!strstr(strstr(S->trace, "play:1.2") + 8, "play:1"), "answer 1 comes twice");
}
DECL(key_works_at_once_while_waiting);
STORY(key_works_at_once_while_waiting)
{
    S->screen = BOX_SCREEN_OFF;
    sim_at(9, slow);
    speak(10, 3);
    speak(20, 3);
    sim_run(20.8);
    HEARD("pling plong pling ");
}
DECL(released_before_the_pling);
STORY(released_before_the_pling)
{
    // Two events in the same moment: the engine only sees the press when the key is released already
    sim_at(9, srv_off);
    speak(10, 3);
    speak(14, 0);
    sim_run(200);
    HEARD("pling plong tock ");
    CHECK(s_st.state != VE_RECORDING, "the recording never ends");
}
static void press_release(void) { press(); release(); }
DECL(released_too_early_with_a_late_answer);
STORY(released_too_early_with_a_late_answer)
{
    sim_at(9, net_off);
    speak(10, 3);
    sim_at(200, net_on);
    sim_run(270);
    CHECK(s_st.late, "the late answer is shown");
    sim_at(271, press_release);
    sim_run(272);
    CHECK(s_st.state == VE_ERROR && !s_st.late, "state %d", s_st.state);
    sim_run(400);
    CHECK(s_st.late && shown("Answer 1"), "the answer must be shown again: %s", s_st.answer);
}
DECL(child_interrupts_fetched_answer);
STORY(child_interrupts_fetched_answer)
{
    sim_at(9, as_kid);
    sim_at(9.1, slower);
    speak(10, 3);
    speak(20, 0.6);      // too short: answer 1 stays in the waiting list
    sim_at(99, as_kid);
    speak(100, 3);       // presses while check_missed waits for answer 1
    sim_run(300);
    CHECK(strstr(S->trace, "play:1.1 play:1.2") != NULL, "the answer to the child is missing");
    CHECK(s_late_n == 0, "wrongly counts as the owner's: %d", s_late_n);
}
DECL(pressed_while_a_part_loads);
STORY(pressed_while_a_part_loads)
{
    for (int i = 0; i < 40; i++) {   // some time around the first part: answer 1 must never disappear completely
        if (i == (int)(S->now / 1000000 % 40)) speak(16.3, 3);
    }
    speak(10, 3);
    sim_run(80);
    CHECK(strstr(S->trace, "play:1.1") != NULL || S->jobs[1].cut[0], "answer 1 is gone");
}
DECL(answer_lost_same_id);
STORY(answer_lost_same_id)
{
    S->lose_replies = 1;
    speak(10, 3);
    sim_run(60);
    CHECK(S->jobs_n == 1 && S->jobs[0].posts == 1, "%d jobs, %d uploads", S->jobs_n, S->jobs[0].posts);
    HEARD("pling plong play:1.1 play:1.2 ");
}
// On the way (25.12.2026): 60 s of recording were at the server, the key was pressed before its answer came. The box sent
// them again, 36 s through the hotspot of a phone, and the new question waited behind them.
static void answers_late(void) { S->latency = 4000000; }
static void answers_fast(void) { S->latency = 0; }
static void voice_not_checked_yet(void) { S->jobs[0].who[0] = 0; }
static void voice_checked(void) { strcpy(S->jobs[0].who, "owner"); }
DECL(pressed_before_the_receipt);
STORY(pressed_before_the_receipt)
{
    answers_late();
    speak(10, 3);
    speak(14.5, 3);   // the first one has arrived, its receipt is on the way
    sim_at(15, answers_fast);
    sim_at(15, voice_not_checked_yet);
    sim_at(18.2, voice_checked);
    sim_run(80);
    CHECK(S->jobs_n == 2 && S->jobs[0].posts == 1 && S->jobs[1].posts == 1, "%d jobs, uploaded %d and %d times", S->jobs_n,
          S->jobs[0].posts, S->jobs[1].posts);
    CHECK(heard_all(1) && heard_all(2), "%s", S->trace);
    CHECK(rq_count() == 0 && !s_foreign, "queue %d, foreign %d", rq_count(), s_foreign);
}
DECL(sent_but_never_arrived);
STORY(sent_but_never_arrived)   // everything is written, the server does not have it: send it again
{
    S->rate = 30000;
    speak(10, 3);
    sim_at(16, freeze);   // the last piece is written, but does not get through
    sim_at(29, thaw);
    sim_run(90);
    CHECK(S->jobs_n == 1 && S->jobs[0].posts == 1 && heard_all(1), "%d jobs, %s", S->jobs_n, S->trace);
    CHECK(rq_count() == 0, "queue %d", rq_count());
}
DECL(waiting_then_second_question);
STORY(waiting_then_second_question)
{
    sim_at(9, slow);
    speak(10, 3);
    sim_at(19, as_owner);
    speak(20, 3);
    sim_run(120);
    HEARD("pling plong pling plong play:1.1 play:1.2 play:2.1 play:2.2 ");
}
DECL(reading_interrupted);
STORY(reading_interrupted)
{
    S->parts = 5;
    speak(10, 3);
    speak(18.5, 3);   // in the middle of reading out
    sim_run(80);
    CHECK(S->jobs_n == 2 && strcmp(S->jobs[1].cut, S->jobs[0].id) == 0, "the note is missing: %s", S->jobs[1].cut);
    CHECK(S->jobs[1].heard >= 1 && S->jobs[1].heard < 5, "heard: %d", S->jobs[1].heard);
    CHECK(!strstr(S->trace, "play:1.5") && strstr(S->trace, "play:2.5"), "the rest of 1 must not come");
}

// ---- without a network
DECL(short_without_wifi);
STORY(short_without_wifi)
{
    sim_at(9, net_off);
    speak(10, 3);
    sim_at(60, net_on);
    sim_run(35);
    CHECK(s_st.state == VE_SAVED && rq_count() == 1, "state %d, %d waiting", s_st.state, rq_count());
    HEARD("pling plong ");
    sim_run(100);
    HEARD("pling plong front play:1.1 play:1.2 ");
    CHECK(rq_count() == 0 && s_late_n == 0, "%d waiting, %d late", rq_count(), s_late_n);
}
DECL(long_without_wifi);
STORY(long_without_wifi)
{
    sim_at(9, net_off);
    speak(10, 3);
    sim_at(200, net_on);
    sim_at(280, tap);
    sim_run(270);
    HEARD("pling plong front gong ");
    CHECK(s_st.late && shown("Answer 1"), "display: %s", s_st.answer);
    sim_run(300);
    HEARD("pling plong front gong play:1.1 play:1.2 ");
    CHECK(!s_st.late && s_late_n == 0, "%d left", s_late_n);
}
DECL(several_without_wifi_in_order);
STORY(several_without_wifi_in_order)
{
    sim_at(5, net_off);
    speak(10, 2);
    speak(40, 3);
    speak(70, 4);
    sim_at(99, net_on);
    speak(100, 2);
    sim_run(200);
    CHECK(S->jobs_n == 4, "%d jobs", S->jobs_n);
    CHECK(S->jobs[0].samples < S->jobs[1].samples && S->jobs[1].samples < S->jobs[2].samples, "wrong order");
    CHECK(strstr(S->trace, "play:1.1 play:1.2 play:2.1 play:2.2 play:3.1 play:3.2 play:4.1 play:4.2") != NULL, "reading out");
}
static void one_answer(void) { S->parts = 2; }
static bool take(void) { char what[24]; return ve_take_command(what, sizeof(what)) && strcmp(what, "meeting.start") == 0; }
static void do_it_once(void) { CHECK(take() && !take(), "the command has to come once"); }
static void wants_a_meeting(void) { strcpy(S->todo, "meeting.start"); }
static int s_carrier;
static void carrier_watch(void)   // the next upload gets the parts, or none
{
    S->parts = S->jobs_n == s_carrier - 1 ? 2 : 0;
    if (S->jobs_n < 4) sim_at((double)S->now / 1e6 + 0.01, carrier_watch);
}
// The server answers what was sent late together: one job has the answer, the others are done and have nothing to say
static void together(int carrier)
{
    sim_at(5, net_off);
    for (int i = 0; i < 4; i++) speak(10 + 30 * i, 2);
    sim_at(320, net_on);
    s_carrier = carrier;
    sim_at(320, carrier_watch);
    sim_at(420, tap);
}
static void check_one(int carrier)
{
    char want[60];
    snprintf(want, sizeof(want), "gong play:%d.1 play:%d.2 ", carrier, carrier);
    CHECK(S->jobs_n == 4 && strstr(S->trace, want), "%d jobs, %s", S->jobs_n, S->trace);
    CHECK(!strstr(strstr(S->trace, "gong") + 4, "gong"), "one gong is enough: %s", S->trace);
    CHECK(s_late_n == 0 && !s_st.late && s_st.state == VE_DONE, "%d left, state %d", s_late_n, s_st.state);
}
DECL(saved_ones_answered_together);
STORY(saved_ones_answered_together) { together(1); sim_run(600); check_one(1); }
DECL(answer_with_a_later_one);
STORY(answer_with_a_later_one) { together(3); sim_run(600); check_one(3); }
// 29.12.2026: 13 recordings from a walk. The answer was known after 200 s, but announced only when all of it had been voiced, 70 s later
static void six_parts(void)   // the other recording is answered with it, and is done at the same moment
{
    sim_job_t *a = &S->jobs[0], *b = &S->jobs[1];
    a->parts = 6;
    b->parts = 0;
    b->with_other = true;
    b->delay = a->at + a->delay + 6 * S->voice_us - b->at;
}
static void announced_early(void)
{
    CHECK(times("gong") == 1 && s_st.late && shown("Answer 1"), "%s", S->trace);
    CHECK(S->now < S->jobs[0].at + S->jobs[0].delay + 4 * S->voice_us, "too late to show anything");
}
static void while_it_is_voiced(void)
{
    S->voice_us = 10000000;
    S->part_s = 15;
    S->delay = 60000000;
    sim_at(5, net_off);
    speak(10, 2);
    speak(40, 2);
    sim_at(320, net_on);
    sim_at(340, six_parts);
}
DECL(late_answer_while_it_is_voiced);
STORY(late_answer_while_it_is_voiced)
{
    while_it_is_voiced();
    sim_at(412, announced_early);
    sim_at(413, tap);
    sim_run(700);
    CHECK(strstr(S->trace, "gong play:1.1 play:1.2 play:1.3 play:1.4 play:1.5 play:1.6 "), "%s", S->trace);
    CHECK(times("gong") == 1 && times("play:") == 6 && s_late_n == 0 && s_st.state == VE_DONE, "%d left, state %d", s_late_n, s_st.state);
}
DECL(late_answer_not_tapped);
STORY(late_answer_not_tapped)   // it stays, once, also when the rest has been voiced
{
    while_it_is_voiced();
    sim_run(700);
    CHECK(times("gong") == 1 && times("play:") == 0 && s_st.late && shown("Answer 1"), "%s", s_st.answer);
}
DECL(new_question_after_answered_together);
STORY(new_question_after_answered_together)
{
    together(1);
    sim_at(395, one_answer);
    speak(400, 2);   // before the tap: the new one first, then the waiting answer, nothing in between
    sim_run(600);
    CHECK(strstr(S->trace, "play:5.1 play:5.2 play:1.1 play:1.2"), "%s", S->trace);
    CHECK(s_late_n == 0 && s_st.state == VE_DONE && shown("Part 1.2"), "%d left, %s", s_late_n, s_st.answer);
}
// ---- 28.12.2026: 25 recordings from a run. The answer took 8 minutes, the box remembered only the last ten and was asleep
#define RUN 25
#define ANSWER_AFTER 480
static void first_has_the_answer(void)   // it belongs to the first of them, all are done at the same moment
{
    for (int i = 0; i < S->jobs_n && i < RUN; i++) {
        sim_job_t *j = &S->jobs[i];
        if (j->notice) continue;
        j->parts = i ? 0 : 2;
        j->with_other = i > 0;
        j->delay = (400 + ANSWER_AFTER) * 1000000LL - j->at;
    }
    if (S->jobs_n <= RUN) sim_at((double)S->now / 1e6 + 0.01, first_has_the_answer);
}
static void from_a_run(void)   // network back at 400 s, the answer is there 480 s later
{
    S->delay = 3600LL * 1000000;
    S->arrived_s = ANSWER_AFTER;
    sim_at(5, net_off);
    for (int i = 0; i < RUN; i++) speak(10 + 10 * i, 2);
    sim_at(400, net_on);
    sim_at(400, first_has_the_answer);
}
static void check_notice(void)
{
    CHECK(rq_count() == 0 && S->jobs_n == RUN + 1 && S->arrived_n == RUN, "%d waiting, %d jobs, %d open", rq_count(), S->jobs_n, S->arrived_n);
    CHECK(times("play:26.1") == 1 && times("gong") == 0, "the notice, once and without a gong");
    CHECK(shown("Part 26.1") && s_st.state == VE_DONE, "display: %s, state %d", s_st.answer, s_st.state);
}
static void check_awake(void) { CHECK(ve_hold_awake(), "asleep before the answer it has promised, %d open", s_late_n); }
DECL(many_have_arrived);
STORY(many_have_arrived)
{
    from_a_run();
    sim_at(480, check_notice);
    sim_at(500, dark);
    for (int t = 500; t < 880; t += 20) sim_at(t, check_awake);
    sim_at(919, light);
    sim_at(920, tap);
    sim_run(910);
    CHECK(times("gong") == 1 && s_st.late && shown("Answer 1"), "announced within 30 s: %s", s_st.answer);
    sim_run(1000);
    CHECK(heard_all(1) && times("gong") == 1 && times("play:") == 3, "the notice and the answer, each once");
    CHECK(s_late_n == 0 && !s_st.late, "%d left", s_late_n);
    CHECK(!ve_hold_awake(), "sleep afterwards");
}
DECL(many_asleep_a);
STORY(many_asleep_a) { from_a_run(); sim_run(700); CHECK(s_late_n == RUN, "remembers %d", s_late_n); }
DECL(many_asleep_b);
STORY(many_asleep_b)   // woken with a question, as on that day: first the new one, then what was waiting
{
    S->delay = 3000000;
    speak(10, 2);
    sim_run(100);
    CHECK(strstr(S->trace, "play:27.1 play:27.2 play:1.1 play:1.2 "), "the answer is lost");
    CHECK(s_late_n == 0 && s_pending_n == 0, "%d, %d left", s_late_n, s_pending_n);
}
static void many_asleep(void) { many_asleep_a(); S->now += 300000000; many_asleep_b(); }
DECL(many_woken_a);
STORY(many_woken_a) { from_a_run(); sim_run(700); }
DECL(many_woken_b);
STORY(many_woken_b)   // woken without a question: gong and display
{
    sim_run(100);
    CHECK(times("gong") == 1 && s_st.late && shown("Answer 1"), "%s, %d left", s_st.answer, s_late_n);
}
static void many_woken(void) { many_woken_a(); S->now += 300000000; many_woken_b(); }
static void other_questions(void)   // meanwhile so many others that the server does not list the old ones any more
{
    for (int i = 0; i < 20; i++) sim_other_box(), strcpy(S->jobs[S->jobs_n - 1].device, "a1b2c3"), strcpy(S->jobs[S->jobs_n - 1].created, "2026-01-01T00:00:00+00:00");
}
static void many_not_listed(void) { many_woken_a(); other_questions(); S->now += 300000000; many_woken_b(); }
DECL(old_server_says_nothing);
STORY(old_server_says_nothing)
{
    from_a_run();
    S->arrived_s = 0;
    sim_run(480);
    CHECK(S->arrived_asked == 1 && S->jobs_n == RUN && times("play:") == 0, "asked %d times", S->arrived_asked);
    sim_run(910);
    CHECK(times("gong") == 1 && shown("Answer 1"), "the answer itself comes all the same: %s", s_st.answer);
}
DECL(a_single_one_is_not_worth_it);
STORY(a_single_one_is_not_worth_it)
{
    S->arrived_s = 60;
    sim_at(9, net_off);
    speak(10, 3);
    sim_at(200, net_on);
    sim_run(280);
    CHECK(S->arrived_asked == 0 && s_st.late && shown("Answer 1"), "asked %d times", S->arrived_asked);
}
static void no_sound_but_text(void) { CHECK(times("play:") == 0 && shown("Part 26.1"), "%s", s_st.answer); }
DECL(arrived_muted);
STORY(arrived_muted) { ve_set_muted(true); from_a_run(); sim_run(480); no_sound_but_text(); }
DECL(arrived_muted_and_dark);
STORY(arrived_muted_and_dark)   // nobody would notice it, but the box still stays awake
{
    ve_set_muted(true);
    from_a_run();
    sim_at(399, dark);
    sim_at(800, check_awake);
    sim_run(805);
    CHECK(!strstr(S->trace, "play:") && !s_st.answer[0] && S->screen == BOX_SCREEN_OFF, "%s", s_st.answer);
}
DECL(arrived_in_the_dark);
STORY(arrived_in_the_dark) { from_a_run(); sim_at(399, dark); sim_run(480); CHECK(strstr(S->trace, "gong play:26.1 "), "%s", s_st.answer); }
static void press_into_it(void)
{
    if (times("play:26.1") && S->presses == RUN) {
        S->delay = 3000000;
        press();
        sim_at((double)S->now / 1e6 + 2, release);
    } else if (S->presses == RUN) sim_at((double)S->now / 1e6 + 0.1, press_into_it);
}
DECL(arrived_interrupted);
STORY(arrived_interrupted)   // it is no answer: the server is not told that something was not heard
{
    from_a_run();
    sim_at(401, press_into_it);
    sim_run(1000);
    CHECK(S->jobs_n == RUN + 2 && !S->jobs[RUN + 1].cut[0], "%d jobs, cut %s", S->jobs_n, S->jobs[RUN + 1].cut);
    CHECK(strstr(S->trace, "plong play:27.1 play:27.2 front gong ") && s_st.late && shown("Answer 1"), "the new one at once, the other one announced");
    CHECK(times("play:26.1") == 1, "the notice came twice");
    sim_at(1001, tap);
    sim_run(1050);
    CHECK(heard_all(1) && s_late_n == 0, "%d left", s_late_n);
}
static void answer_quickly(void)
{
    for (int i = 0; i < S->jobs_n; i++) if (!S->jobs[i].notice) S->jobs[i].delay = 60000000;
    sim_at((double)S->now / 1e6 + 0.01, answer_quickly);
}
DECL(arrived_with_a_new_question);
STORY(arrived_with_a_new_question)   // talked to at home: the old ones are sent first, but this one is answered first
{
    S->arrived_s = 120;
    sim_at(5, net_off);
    for (int i = 0; i < 15; i++) speak(10 + 10 * i, 2);
    speak(400, 3);
    sim_at(401, net_on);
    sim_at(401, answer_quickly);
    sim_run(560);
    CHECK(S->jobs_n == 16 && S->jobs[15].samples > S->jobs[0].samples, "all of them before the new one: %d jobs", S->jobs_n);
    CHECK(strstr(S->trace, "plong play:16.1 play:16.2 play:1.1 play:1.2 play:2.1"), "first the new one");
    CHECK(strstr(S->trace, "play:15.1 play:15.2 ") && s_pending_n == 0 && s_late_n == 0, "%d left", s_late_n);
}
// ---- Something else is asked while what was sent late is being worked on
static void quick(void) { S->delay = 3000000; }
static void second_is_done(void) { CHECK(heard_all(27) && times("play:1.") == 0 && s_st.state == VE_DONE, "state %d", s_st.state); }
static void question_in_between(void) { from_a_run(); sim_at(599, quick); speak(600, 2); }
DECL(question_in_between_comes_first);
STORY(question_in_between_comes_first)   // at once, and the others still come, whole and once
{
    question_in_between();
    sim_at(615, second_is_done);
    for (int t = 620; t < 880; t += 20) sim_at(t, check_awake);
    sim_run(910);
    CHECK(times("gong") == 1 && s_st.late && shown("Answer 1"), "announced: %s", s_st.answer);
    sim_at(920, tap);
    sim_run(1000);
    CHECK(heard_all(1) && times("play:1.1") == 1 && times("play:27.1") == 1 && s_late_n == 0, "%d left", s_late_n);
}
DECL(question_in_between_restart_a);
STORY(question_in_between_restart_a) { question_in_between(); sim_run(700); CHECK(s_late_n == RUN, "remembers %d", s_late_n); }
static void question_in_between_and_restart(void) { question_in_between_restart_a(); S->now += 300000000; many_woken_b(); }
static void quick_after_five(void) { if (S->jobs_n >= 5) quick(); else sim_at((double)S->now / 1e6 + 0.01, quick_after_five); }
DECL(notice_after_the_new_answer);
STORY(notice_after_the_new_answer)   // the old ones were still on the card
{
    S->arrived_s = 300;
    sim_at(5, net_off);
    for (int i = 0; i < 5; i++) speak(10 + 10 * i, 2);
    sim_at(300, slower);
    speak(400, 2);
    sim_at(401, net_on);
    sim_at(401, quick_after_five);
    sim_run(520);
    CHECK(S->jobs_n == 7 && S->jobs[6].notice && times("play:7.1") == 1 && strstr(S->trace, "play:6.2 "), "%d jobs", S->jobs_n);
    CHECK(strstr(S->trace, "play:6.2 ") < strstr(S->trace, "play:7.1 "), "first the new one, then that the others have arrived");
}
// ---- The server has an error with one of the answers
static void break_first(void) { S->broken = 1; S->broken_status = 500; }
static void second_in_time(void) { CHECK(heard_all(2), "a broken answer holds up the next question"); }
DECL(broken_answer_holds_nothing_up);
STORY(broken_answer_holds_nothing_up)   // each new question used to wait four minutes for it, for six hours
{
    break_first();
    speak(10, 3);
    sim_at(25, quick);
    sim_run(28);
    CHECK(s_st.state == VE_ERROR, "it is said: state %d", s_st.state);
    speak(30, 3);
    sim_at(45, second_in_time);
    speak(60, 3);
    sim_run(75);
    CHECK(heard_all(3) && s_pending_n == 0, "%d waiting", s_pending_n);
}
static void mend(void) { S->broken = 0; }
DECL(broken_answer_comes_when_mended);
STORY(broken_answer_comes_when_mended)
{
    break_first();
    speak(10, 3);
    sim_at(300, mend);
    sim_run(400);
    CHECK(times("gong") == 1 && s_st.late && shown("Answer 1"), "%s", s_st.answer);
}
DECL(broken_one_among_the_saved_ones);
STORY(broken_one_among_the_saved_ones)
{
    break_first();
    sim_at(5, net_off);
    speak(10, 2);
    speak(40, 2);
    sim_at(300, net_on);
    sim_run(420);
    CHECK(s_st.late && shown("Answer 2"), "the first one holds up the second: %s", s_st.answer);
}
DECL(server_restarts_behind_a_proxy);
STORY(server_restarts_behind_a_proxy)   // 502 is no error of the answer: wait for it
{
    S->broken = 1;
    S->broken_status = 502;
    speak(10, 3);
    sim_at(45, mend);
    sim_run(80);
    CHECK(heard_all(1), "given up too early");
}
static void second_is_a_kid(void) { if (S->jobs_n == 1) as_kid(); else sim_at((double)S->now / 1e6 + 0.01, second_is_a_kid); }
// ---- Who recorded it on the way does not say who is here now
DECL(stranger_on_the_way);
STORY(stranger_on_the_way)
{
    sim_at(5, net_off);
    speak(10, 2);
    speak(40, 2);
    sim_at(300, net_on);
    sim_at(300, second_is_a_kid);
    sim_run(420);
    CHECK(S->jobs_n == 2 && strcmp(S->jobs[1].who, "kids") == 0 && ve_held() == 0, "%d jobs, %d held back", S->jobs_n, ve_held());
    CHECK(s_st.late && shown("Answer 1"), "held back until the owner talks: %s", s_st.answer);
}
DECL(command_before_a_late_answer);
STORY(command_before_a_late_answer)   // "start a meeting" does not wait until an old answer has been read out
{
    together(1);
    sim_at(395, one_answer);
    sim_at(396, wants_a_meeting);
    speak(400, 2);
    sim_at(412, do_it_once);
    sim_run(415);
    CHECK(strstr(S->trace, "play:5.1 play:5.2 ") && times("play:1.1") == 0 && late_find(S->jobs[0].id) >= 0, "%s", S->trace);
}
DECL(only_real_answers_are_counted);
STORY(only_real_answers_are_counted)   // a child asks while the owner's answer waits: one, not 25
{
    from_a_run();
    sim_at(600, as_kid);
    speak(601, 2);
    sim_run(1000);
    CHECK(ve_held() == 1, "%d waiting", ve_held());
}
static int s_flips;
static void sample(void)
{
    if (s_st.state != VE_SAVED) s_flips++;
    if (S->now < 199000000) sim_at((double)S->now / 1e6 + 1, sample);
}
DECL(server_gone_display_calm);
STORY(server_gone_display_calm)
{
    sim_at(9, srv_off);
    speak(10, 3);
    sim_at(60, sample);   // three attempts are over: from here on look every second
    sim_at(200, srv_on);
    sim_run(330);
    CHECK(s_flips == 0, "the display changed %d times", s_flips);
    CHECK(S->jobs_n == 1 && rq_count() == 0, "%d jobs", S->jobs_n);
    CHECK(strstr(S->trace, "gong") || strstr(S->trace, "play:1.1"), "the answer does not come");
}
DECL(muted_and_dark_not_lost);
STORY(muted_and_dark_not_lost)
{
    ve_set_muted(true);
    sim_at(9, net_off);
    speak(10, 3);
    sim_at(35, dark);
    sim_at(50, net_on);
    sim_run(120);
    CHECK(!strstr(S->trace, "play"), "muted");
    CHECK(s_st.late && s_late_n == 1, "the answer must stay on the screen");
}
static void check_new(void)
{
    CHECK(s_st.late && s_st.hidden && ve_has_new() && S->screen == BOX_SCREEN_ON && shown("Answer"), "not announced");
}
static void check_kept(void) { CHECK(s_st.late && s_st.hidden && s_late_n == 1, "disappeared unseen"); }
static void check_text(void)
{
    CHECK(!s_st.late && !s_st.hidden && s_st.state == VE_DONE && shown("Answer 1") && s_late_n == 0, "%s", s_st.answer);
}
static void check_text1(void) { CHECK(!s_st.late && shown("Answer 1") && s_late_n == 1, "%s, %d", s_st.answer, s_late_n); }
DECL(muted_dark_lights_up);
STORY(muted_dark_lights_up)
{
    ve_set_muted(true);
    sim_at(9, slow);
    speak(10, 3);
    sim_at(20, dark);
    sim_at(60, check_new);
    sim_at(70, dark);          // did not look
    sim_at(700, check_kept);
    sim_at(701, light);
    sim_at(702, net_off);      // showing needs no network
    sim_at(703, tap);
    sim_at(704, check_text);
    sim_at(730, dark);
    sim_run(800);
    HEARD("pling plong front ");
    CHECK(!s_st.answer[0] && !ve_has_new(), "read: the text disappears again");
}
DECL(muted_dark_new_question);
STORY(muted_dark_new_question)   // two unseen ones: one after the other, neither overwrites the other while it is read
{
    ve_set_muted(true);
    sim_at(9, slow);
    speak(10, 3);
    sim_at(20, dark);
    sim_at(60, dark);
    speak(80, 3);
    sim_at(150, check_new);
    sim_at(151, tap);
    sim_at(200, check_text1);
    sim_at(201, dark);
    sim_at(290, check_new);
    sim_at(291, tap);
    sim_run(300);
    CHECK(shown("Answer 2") && s_late_n == 0, "%s, %d left", s_st.answer, s_late_n);
}
DECL(dark_done_sound);
STORY(dark_done_sound)   // switched dark while reading out: the sound comes once, after the last sentence
{
    S->parts = 5;
    speak(10, 3);
    sim_at(17, dark);
    speak(40, 3);
    sim_at(41, light);
    sim_run(80);
    HEARD("pling plong play:1.1 play:1.2 play:1.3 play:1.4 play:1.5 done "
          "pling plong play:2.1 play:2.2 play:2.3 play:2.4 play:2.5 ");
}
DECL(dark_done_only_after_the_last);
STORY(dark_done_only_after_the_last)
{
    S->screen = BOX_SCREEN_OFF;
    sim_at(9, slow);
    speak(10, 3);
    speak(20, 3);
    sim_run(120);
    CHECK(times("done") == 1 && heard_all(1) && heard_all(2) && strstr(S->trace, "play:2.2 done"), "once, at the very end");
}
DECL(dark_interrupted_no_done);
STORY(dark_interrupted_no_done)
{
    S->screen = BOX_SCREEN_OFF;
    S->parts = 5;
    speak(10, 3);
    speak(18, 3);
    sim_run(22);
    CHECK(times("pling") == 2 && !times("done"), "cancelled is not done");
}
DECL(bright_done_sound_if_wanted);
STORY(bright_done_sound_if_wanted)
{
    S->done_sound = true;
    speak(10, 3);
    sim_run(40);
    HEARD("pling plong play:1.1 play:1.2 done ");
}
static void again(void) { ve_read_again(S->jobs[0].id, false); }
static void being_read(void) { CHECK(s_st.state == VE_SPEAKING && s_st.again && !strcmp(s_st.transcript, "Question 1"), "state %d: %s", s_st.state, s_st.transcript); }
DECL(an_old_answer_again);
STORY(an_old_answer_again)   // as it was, and it is no answer to anything: nothing is done twice, the model hears nothing of it
{
    S->parts = 4;
    strcpy(S->todo, "meeting.start");
    speak(10, 3);
    sim_run(40);
    char todo[40];
    CHECK(ve_take_command(todo, sizeof(todo)), "after the answer itself it is done");
    sim_at(50, again);
    sim_at(52, being_read);
    sim_run(80);
    HEARD("pling plong play:1.1 play:1.2 play:1.3 play:1.4 play:1.1 play:1.2 play:1.3 play:1.4 ");
    CHECK(s_st.state == VE_DONE && shown("Part 1.1\nPart 1.2") && S->jobs_n == 1 && !ve_take_command(todo, sizeof(todo)), "state %d, %d jobs", s_st.state, S->jobs_n);
    S->todo[0] = 0;
    S->parts = 1;
    sim_at(90, again);
    speak(92.5, 3);   // into it
    sim_run(140);
    CHECK(S->jobs_n == 2 && !S->jobs[1].cut[0] && strstr(S->trace, "play:2.1"), "%d jobs, interrupted: %s", S->jobs_n, S->jobs[1].cut);
    CHECK(!strstr(strstr(S->trace, "play:2.1"), "play:1."), "it does not come back after that");
}
DECL(an_old_answer_instead_of_another);
STORY(an_old_answer_instead_of_another)   // tapped while one is read out, or awaited: at once, and the awaited one still comes
{
    speak(10, 3);
    sim_run(30);
    S->parts = 5;
    speak(40, 3);
    sim_at(47.5, again);
    sim_run(80);
    CHECK(!strstr(S->trace, "play:2.5") && times("play:1.2") == 2 && s_st.state == VE_DONE, "state %d", s_st.state);
    S->parts = 2;
    sim_at(99, slow);
    speak(100, 3);
    sim_at(115, again);
    sim_run(300);
    CHECK(times("play:1.2") == 3 && heard_all(3) && times("play:3.1") == 1, "the awaited one, once");
    CHECK(strstr(strstr(S->trace, "play:3.1") - 20, "play:1.2 "), "after the old one");
}
DECL(an_old_answer_is_gone);
STORY(an_old_answer_is_gone)
{
    speak(10, 3);
    sim_run(30);
    S->gone = true;
    sim_at(40, again);
    sim_run(60);
    CHECK(s_st.state == VE_ERROR && times("play:") == 2, "state %d", s_st.state);
}
DECL(a_late_answer_is_gone);
STORY(a_late_answer_is_gone)   // announced, but when somebody wants to hear it the server has forgotten it
{
    while_it_is_voiced();
    sim_run(700);
    CHECK(s_st.late, "it is announced");
    const int before = s_late_n;
    S->gone = true;
    sim_at(710, tap);
    sim_run(740);
    CHECK(s_st.state == VE_ERROR && s_late_n == before - 1 && times("play:") == 0, "state %d, %d of %d left", s_st.state, s_late_n, before);
}
// Parts of the program that no story reaches from outside
static void upload_twice(void)
{
    static char buf[8192];
    uint64_t pos = 0;
    S->log_refused = 1;
    log_upload(cfg_server(), &pos, buf, sizeof(buf));
    CHECK(pos == 0 && S->log_got == 0, "refused: again from there, not from %llu", (unsigned long long)pos);
    log_upload(cfg_server(), &pos, buf, sizeof(buf));
    CHECK(pos == 20000 && S->log_got == 20000 && S->log_reads == 4, "%d bytes, read %d times", S->log_got, S->log_reads);
}
DECL(the_log_arrives_whole);
STORY(the_log_arrives_whole)
{
    S->log_size = 20000;
    sim_run(5);
    upload_twice();
}
static void other_rates(void)
{
    static int16_t in[4000 * 2];
    static const struct { uint32_t rate; int ch; } kinds[] = {{16000, 1}, {16000, 2}, {48000, 1}, {22050, 2}};
    for (size_t k = 0; k < 4; k++) {
        for (int i = 0; i < 4000; i++) for (int c = 0; c < kinds[k].ch; c++) in[i * kinds[k].ch + c] = (int16_t)(i * 8);
        S->frames = S->steps_back = S->last_sample = 0;
        output_pcm(in, 4000, kinds[k].ch, kinds[k].rate);
        const int want = (int)(4000LL * RATE / kinds[k].rate);
        CHECK(abs((int)S->frames - want) <= 2 && !S->steps_back && S->last_sample > 3990 * 8, "%u Hz: %d frames, expected %d, %d steps back, up to %d", (unsigned)kinds[k].rate, (int)S->frames, want, S->steps_back, S->last_sample);
    }
}
DECL(voices_of_other_rates);
STORY(voices_of_other_rates)   // as long as it was, and without a crackle
{
    sim_run(5);
    other_rates();
}
static void unmute(void) { ve_set_muted(false); }
DECL(muted_dark_then_loud);
STORY(muted_dark_then_loud)
{
    ve_set_muted(true);
    sim_at(9, slow);
    speak(10, 3);
    sim_at(20, dark);
    sim_at(70, unmute);
    sim_at(71, tap);
    sim_run(100);
    HEARD("pling plong front play:1.1 play:1.2 ");
}
DECL(muted_bright_normal);
STORY(muted_bright_normal)
{
    ve_set_muted(true);
    speak(10, 3);
    sim_at(14, dim);
    sim_run(60);
    CHECK(S->screen == BOX_SCREEN_ON, "dimmed, it would go off right after the answer");
    CHECK(s_st.state == VE_DONE && !s_st.late && shown("Part 1.2") && s_late_n == 0, "is simply there: %s", s_st.answer);
}
DECL(muted_dark_stranger);
STORY(muted_dark_stranger)   // The owner's answer stays hidden, only the one to the child is announced
{
    ve_set_muted(true);
    sim_at(9, slow);
    speak(10, 3);
    sim_at(19, as_kid);
    speak(20, 3);
    sim_at(24, dark);
    sim_run(150);
    CHECK(s_st.late && shown("Answer 2") && ve_held() == 1, "%s, %d waiting", s_st.answer, ve_held());
}
DECL(muted_dark_restart_a);
STORY(muted_dark_restart_a) { ve_set_muted(true); sim_at(9, slow); speak(10, 3); sim_at(20, dark); sim_run(30); }
DECL(muted_dark_restart_b);
STORY(muted_dark_restart_b) { dark(); sim_run(75); check_new(); }   // the look at the start is before Wi-Fi, the next one after 60 s
static void muted_dark_restart(void) { muted_dark_restart_a(); S->now += 60000000; muted_dark_restart_b(); }
DECL(foreign_wifi_without_tunnel);
STORY(foreign_wifi_without_tunnel)
{
    S->tunnel_wanted = true;
    speak(10, 3);
    sim_run(200);
    CHECK(S->requests == 0, "%d requests to strangers' devices", S->requests);
    CHECK(rq_count() == 1 && s_st.state == VE_SAVED, "the recording must be saved");
}
DECL(saved_over_a_restart_a);
STORY(saved_over_a_restart_a)
{
    sim_at(9, net_off);
    speak(10, 3);
    sim_run(40);
}
DECL(saved_over_a_restart_b);
STORY(saved_over_a_restart_b)
{
    S->wlan = true;
    sim_run(60);
    CHECK(S->jobs_n == 1, "%d jobs", S->jobs_n);
    HEARD("pling plong front gong ");
}
static void saved_over_a_restart(void) { saved_over_a_restart_a(); S->now += 3600000000LL; saved_over_a_restart_b(); }

// ---- Restart while the answer is still open
DECL(missed_a);
STORY(missed_a) { sim_at(2, as_owner); speak(10, 3); sim_run(60); sim_at(61, slow); speak(62, 3); sim_run(75); }
DECL(missed_b);
STORY(missed_b)
{
    sim_run(100);
    CHECK(strstr(S->trace, "front play:2.1 play:2.2") != NULL, "missed answer");
    CHECK(!strstr(strstr(S->trace, "play:1.2") + 8, "play:1"), "answer 1 comes twice");
}
static void missed_answer(void) { missed_a(); S->now += 120000000; missed_b(); }

// ---- Two boxes at one server: each reads out only the answers to its own questions
DECL(other_box_asks);
STORY(other_box_asks)
{
    sim_at(2, as_owner);
    speak(10, 3);
    sim_at(60, sim_other_box);
    speak(300, 3);
    sim_run(360);
    CHECK(heard_all(1) && heard_all(3) && !strstr(S->trace, "play:2") && strcmp(S->jobs[2].device, "a1b2c3") == 0, "%s", S->trace);
}

// ---- The microSD fails while somebody is talking for a long time
static void card_hangs(void) { S->card_hangs = true; }
static void card_works(void) { S->card_hangs = false; }
static void check_long(void)
{
    CHECK(S->jobs_n == 1 && S->jobs[0].samples > 90 * RQ_RATE, "only %d s have arrived", S->jobs[0].samples / RQ_RATE);
}
DECL(card_fails_in_a_long_recording);
STORY(card_fails_in_a_long_recording)
{
    sim_at(2, as_owner);
    speak(10, 200);
    sim_at(110, card_hangs);
    sim_at(150, card_works);
    sim_at(200, check_long);
    sim_at(225, net_off);
    speak(230, 3);
    sim_run(270);
    CHECK(rq_count() == 1 && s_st.state == VE_SAVED, "the next recording is not on the card: %s", s_st.error);
}

// ---- Servers and voices that others have written
static void no_address(void) { S->part_no_address = true; }
static void with_address(void) { S->part_no_address = false; }
static void check_only_text(void)
{
    CHECK(s_st.state == VE_DONE && shown("Part 1.2") && !strstr(S->trace, "play:"), "%s, %s", s_st.answer, S->trace);
}
DECL(part_without_an_address);
STORY(part_without_an_address)
{
    sim_at(2, as_owner);
    sim_at(3, no_address);
    speak(10, 3);
    sim_at(50, check_only_text);
    sim_at(51, with_address);
    speak(60, 3);
    sim_run(120);
    CHECK(heard_all(2), "%s", S->trace);
}
DECL(wav_with_a_wrong_length);
STORY(wav_with_a_wrong_length)
{
    uint8_t wav[80] = "RIFF....WAVE";
    const uint16_t ch = 1, bits = 16;
    const uint32_t rate = 24000, lengths[] = {0xFFFFFFF8, 0xFFFFFFFF, 1000};
    for (int i = 0; i < 3; i++) {
        memcpy(wav + 12, "LIST", 4);
        memcpy(wav + 16, &lengths[i], 4);
        memcpy(wav + 22, &ch, 2);
        memcpy(wav + 24, &rate, 4);
        memcpy(wav + 34, &bits, 2);
        CHECK(!play_wav(wav, sizeof(wav)), "played a broken file (%u)", (unsigned)lengths[i]);
    }
}

// ---- Kids mode: other voices
DECL(child_does_not_hear_others_answer);
STORY(child_does_not_hear_others_answer)
{
    sim_at(9, slow);
    speak(10, 3);
    sim_at(19, as_kid);
    speak(20, 3);
    sim_at(150, as_owner);
    speak(151, 3);
    sim_run(145);
    HEARD("pling plong pling plong play:2.1 play:2.2 ");
    CHECK(!shown("1.") && !shown("Answer 1"), "the owner's answer is visible: %s", s_st.answer);
    CHECK(s_late_n == 1, "%d kept", s_late_n);
    sim_run(200);
    HEARD("pling plong pling plong play:2.1 play:2.2 pling plong play:3.1 play:3.2 play:1.1 play:1.2 ");
    CHECK(s_late_n == 0, "%d left", s_late_n);
}
static void check_held(void) { CHECK(ve_held() == 1 && s_st.state == VE_DONE && !shown("Answer 1"), "%d waiting", ve_held()); }
static void check_none_held(void) { CHECK(ve_held() == 0, "%d waiting", ve_held()); }
static void kid_after(void) { S->delay = 45000000; }
DECL(note_answer_waiting);
STORY(note_answer_waiting)
{
    sim_at(9, slow);
    speak(10, 3);
    sim_at(19, as_kid);
    sim_at(19.1, kid_after);       // the server works on one after the other: the child comes after the owner
    speak(20, 3);
    sim_at(45, check_none_held);   // the owner's answer is still being worked on
    sim_at(75, check_held);        // right after the answer to the child, not only at the next look
    sim_at(150, as_owner);
    speak(151, 3);
    sim_at(155, check_none_held);
    sim_run(200);
    CHECK(ve_held() == 0 && strstr(S->trace, "play:1.1"), "%d waiting", ve_held());
}
DECL(note_only_with_a_waiting_answer);
STORY(note_only_with_a_waiting_answer)
{
    speak(10, 3);
    sim_at(39, as_kid);
    speak(40, 3);
    sim_run(300);
    CHECK(ve_held() == 0, "the owner's answer had been read out already: %d", ve_held());
}
DECL(note_restart_a);
STORY(note_restart_a) { sim_at(9, slow); speak(10, 3); sim_at(19, as_kid); speak(20, 3); sim_run(30); }
DECL(note_restart_b);
STORY(note_restart_b) { sim_run(150); CHECK(ve_held() == 1, "after off/on: %d", ve_held()); }
static void note_restart(void) { note_restart_a(); S->now += 60000000; note_restart_b(); }

// ---- battery almost empty
static void bat_low(void) { S->bat = 14; S->charging = false; }
static void bat_mid(void) { S->bat = 18; }
static void plug(void) { S->charging = true; }
DECL(battery_warning_once);
STORY(battery_warning_once)
{
    S->bat = 40;
    speak(10, 3);
    sim_at(30, bat_low);
    speak(40, 3);
    sim_at(60, bat_mid);           // goes up and down: no new warning
    sim_at(65, bat_low);
    speak(70, 3);
    sim_at(100, plug);
    sim_at(200, bat_low);
    speak(210, 3);
    sim_run(240);
    HEARD("pling plong play:1.1 play:1.2 pling plong play:2.1 play:2.2 battery pling plong play:3.1 play:3.2 "
          "pling plong play:4.1 play:4.2 battery ");
    CHECK(s_st.bat_low && s_st.state == VE_DONE, "state %d", s_st.state);
}
DECL(battery_warning_restart_a);
STORY(battery_warning_restart_a) { bat_low(); speak(10, 3); sim_run(40); }
DECL(battery_warning_restart_b);
STORY(battery_warning_restart_b) { speak(10, 3); sim_run(40); CHECK(times("battery") == 1 && s_st.bat_low, "again after deep sleep"); }
static void battery_warning_restart(void) { battery_warning_restart_a(); S->now += 60000000; battery_warning_restart_b(); }
static void talk_over(void) { if (times("battery") == 1 && S->presses == 1) press(); }
DECL(battery_warning_interrupted);
STORY(battery_warning_interrupted)
{
    bat_low();
    speak(10, 3);
    for (int i = 0; i < 40; i++) sim_at(16 + i * 0.2, talk_over);
    sim_at(27, release);
    sim_run(60);
    HEARD("pling plong play:1.1 play:1.2 battery pling plong play:2.1 play:2.2 battery ");
    CHECK(S->worst_ms <= 400 && !S->jobs[1].cut[0], "pling after %d ms, answer 1 had been heard completely", S->worst_ms);
}
DECL(battery_muted_only_text);
STORY(battery_muted_only_text)
{
    ve_set_muted(true);
    bat_low();
    speak(10, 3);
    sim_run(40);
    CHECK(!times("battery") && s_st.bat_low && !s_bat_told, "muted: only text");
}
DECL(battery_on_the_cable);
STORY(battery_on_the_cable)
{
    bat_low();
    plug();
    speak(10, 3);
    sim_run(40);
    CHECK(!times("battery") && !s_st.bat_low, "charging already");
}
DECL(child_restart_a);
STORY(child_restart_a) { sim_at(9, slow); speak(10, 3); sim_at(19, as_kid); speak(20, 3); sim_run(60); }
DECL(child_restart_b);
STORY(child_restart_b)
{
    sim_run(300);
    CHECK(!strstr(S->trace, "gong") && !strstr(S->trace, "play:1") && !s_st.late, "off/on gives away the owner's answer");
    CHECK(!ve_hold_awake(), "an answer held back must not keep the box awake");
}
static void child_restart(void) { child_restart_a(); S->now += 60000000; child_restart_b(); }

static void many_jobs(void)   // the children ask a lot, the owner only comes back after hours
{
    for (int i = 0; i < 25; i++) {
        sim_job_t *j = &S->jobs[S->jobs_n++];
        *j = S->jobs[1];
        j->id[35] = (char)('a' + i % 6);
        j->id[34] = (char)('0' + i % 10);
        j->id[33] = (char)('0' + i / 10);
        j->at = 0;
    }
    S->now += 8LL * 3600 * 1000000;
}
DECL(kept_does_not_expire);
STORY(kept_does_not_expire)
{
    sim_at(9, slow);
    speak(10, 3);
    sim_at(19, as_kid);
    speak(20, 3);
    sim_run(60);
    many_jobs();
    s_ev->bits |= EV_CHECK;
    sim_run(9 * 3600);
    CHECK(s_late_n == 1, "kept: %d", s_late_n);
    as_owner();
    speak(9 * 3600 + 10, 3);
    sim_run(9 * 3600 + 60);
    CHECK(strstr(S->trace, "play:1.1 play:1.2") != NULL, "the owner's old answer is missing");
}
DECL(pressed_by_accident);
STORY(pressed_by_accident)
{
    sim_at(9, slow);
    speak(10, 3);
    sim_at(19, as_unclear);
    speak(20, 1.2);
    sim_run(120);
    CHECK(strstr(S->trace, "play:1.1") != NULL, "the owner's answer must not disappear");
    CHECK(!s_foreign, "too short is no other voice");
}
DECL(server_does_not_say);
STORY(server_does_not_say)
{
    sim_at(9, slow);
    speak(10, 3);
    S->who[0] = 0;
    sim_run(80);
    CHECK(s_foreign, "not told: a stranger, to be safe");
    CHECK(strstr(S->trace, "play:1.1") != NULL, "your own question is answered anyway");
}

// ---- Display
DECL(text_disappears);
STORY(text_disappears)
{
    speak(10, 3);
    sim_at(40, dark);
    sim_at(50, light);
    sim_run(55);
    CHECK(!s_st.answer[0] && !s_st.transcript[0] && s_st.state == VE_IDLE, "still there: %s", s_st.answer);
}
DECL(dark_read_out);
STORY(dark_read_out)
{
    S->screen = BOX_SCREEN_OFF;
    speak(10, 3);
    sim_run(40);
    HEARD("pling plong gong play:1.1 play:1.2 done ");
    CHECK(shown("1.2"), "can still be read shortly afterwards");
    sim_run(180);
    CHECK(!s_st.answer[0], "gone after a minute: %s", s_st.answer);
}
DECL(late_answer_stays_with_display_off);
STORY(late_answer_stays_with_display_off)
{
    sim_at(9, net_off);
    speak(10, 3);
    sim_at(200, net_on);
    sim_at(270, dark);
    sim_run(275);
    CHECK(s_st.late && shown("Answer 1"), "an answer nobody heard must not disappear");
}
DECL(stay_awake);
STORY(stay_awake)
{
    CHECK(!ve_hold_awake(), "nothing open");
    sim_at(9, srv_off);
    speak(10, 3);
    sim_run(60);
    CHECK(ve_hold_awake(), "the recording waits");
    sim_run(60 + 299);
    CHECK(ve_hold_awake(), "up to 5 min");
    sim_run(60 + 301);
    CHECK(!ve_hold_awake(), "sleep afterwards");
}
// On the way there is nobody to send it to: staying awake would only cost battery
DECL(sleeps_without_wifi);
STORY(sleeps_without_wifi)
{
    sim_at(9, net_off);
    speak(10, 3);
    sim_run(60);
    CHECK(s_st.state == VE_SAVED && rq_count() == 1, "not saved, state %d", s_st.state);
    CHECK(!ve_hold_awake(), "stays awake although there is no Wi-Fi");
    sim_at(61, net_on);
    sim_run(62);
    CHECK(rq_count() == 0 || ve_hold_awake(), "asleep before it is sent");
    sim_run(100);
    CHECK(rq_count() == 0 && heard_all(1), "the answer is missing");
}
// Deep sleep after 2 min of rest: waiting for a long answer (the model may take up to 4 min) counts as rest
DECL(waits_for_a_long_answer);
STORY(waits_for_a_long_answer)
{
    S->delay = 240000000;
    speak(10, 3);
    sim_at(80, dark);
    sim_run(130);
    CHECK(s_st.state == VE_THINKING && ve_hold_awake(), "falls asleep while waiting, state %d", s_st.state);
    sim_run(280);
    CHECK(heard_all(1), "the answer is missing");
    CHECK(!ve_hold_awake(), "sleep afterwards");
}
// The answer to the question "is there a part?" got lost in a gap of the Wi-Fi: ask again soon, not after 35 s
static void lose_next(void) { S->lose_next = 1; }
static void check_soon(void) { CHECK(times("play:1.1") == 1, "still waiting for a lost answer"); }
DECL(lost_while_waiting);
STORY(lost_while_waiting)
{
    lose_next();
    speak(10, 3);
    sim_at(27, check_soon);
    sim_run(60);
    HEARD("pling plong play:1.1 play:1.2 ");
}
// The log shares the Wi-Fi with question and answer: it has time until nobody waits any more
static void log_now(void) { static uint64_t pos; static char b[64]; log_upload(cfg_server(), &pos, b, sizeof(b)); }
static void log_waits(void) { const int n = S->log_reads; log_now(); CHECK(S->log_reads == n, "log in the way, state %d", s_st.state); }
static void log_goes(void) { const int n = S->log_reads; log_now(); CHECK(S->log_reads == n + 1, "log not sent, state %d", s_st.state); }
DECL(log_after_the_answer);
STORY(log_after_the_answer)
{
    S->rate = 15000;   // the upload takes ~6 s
    S->delay = 10000000;
    log_goes();
    speak(10, 3);
    sim_at(11, log_waits);
    sim_at(15, log_waits);
    sim_at(25, log_waits);
    sim_run(60);
    CHECK(heard_all(1), "answer missing");
    log_goes();
}
static void check_log_queue(void) { CHECK(rq_count() == 1, "not sending"); log_waits(); }
DECL(log_after_the_saved_ones);
STORY(log_after_the_saved_ones)
{
    S->rate = 15000;
    sim_at(9, net_off);
    speak(10, 3);
    sim_at(60, net_on);
    sim_at(64, check_log_queue);
    sim_run(200);
    log_goes();
}
// When may the idle picture cover the voice app?
static void rests(void) { CHECK(ve_resting(), "nothing to see, state %d", s_st.state); }
static void busy(void) { CHECK(!ve_resting(), "covered, state %d", s_st.state); }
DECL(idle_picture);
STORY(idle_picture)
{
    S->delay = 10000000;
    rests();
    speak(10, 3);
    sim_at(11, busy);
    sim_at(20, busy);      // waiting: "Thinking ..." stays
    sim_run(60);
    rests();               // read out
    ve_set_muted(true);
    busy();                // muted, it is read on the display
    sim_at(61, dark);
    sim_run(62);
    rests();
}
DECL(answer_never_comes);
STORY(answer_never_comes)
{
    S->delay = 3000000000LL;
    speak(10, 3);
    sim_run(130);
    CHECK(ve_hold_awake(), "still waiting");
    sim_run(130 + 301);
    CHECK(!ve_hold_awake(), "must not drain the battery");
}

// ---- "It takes very long until I can send the next message"
// A second question at any time after the first, with every disturbance: the microphone must listen at once, both
// questions must arrive exactly once, and no answer may disappear.
typedef enum { NET_OK, NET_SLOW, NET_LAGGY, NET_FROZEN, NET_SERVER_OFF, NET_NO_WLAN, NET_LOSSY, NET_N } net_t;
static net_t s_mode;
static double s_offset;
static void net_break(void)
{
    if (s_mode == NET_FROZEN) freeze();
    if (s_mode == NET_SERVER_OFF) srv_off();
    if (s_mode == NET_NO_WLAN) net_off();
}
static void net_heal(void) { thaw(); srv_on(); net_on(); S->rate = 0; S->latency = 0; }
static bool late_waits(int job) { return late_find(S->jobs[job - 1].id) >= 0; }
static void second_question_run(void)
{
    boot();
    S->rate = s_mode == NET_SLOW ? 15000 : 0;             // an upload takes ~6 s like this
    S->latency = s_mode == NET_LAGGY ? 4000000 : 0;
    S->lose_parts = s_mode == NET_LOSSY ? 3 : 0;
    S->lose_replies = s_mode == NET_LOSSY ? 1 : 0;
    speak(10, 3);
    // disturbance from the release on, or only while waiting for the answer
    sim_at((int)(s_offset * 10) % 2 ? 13.0 : 14.2, net_break);
    speak(s_offset, 2);
    sim_at(60, net_heal);
    sim_run(700);
    CHECK(S->plings == 2 && S->worst_ms <= 400, "mode %d, press at %.1f s: %d recordings, pling after %d ms", s_mode, s_offset, S->plings, S->worst_ms);
    CHECK(S->jobs_n == 2 && rq_count() == 0, "mode %d, %.1f s: %d jobs, %d waiting", s_mode, s_offset, S->jobs_n, rq_count());
    CHECK(S->jobs_n < 2 || S->jobs[0].samples > S->jobs[1].samples, "mode %d, %.1f s: order", s_mode, s_offset);
    const bool cut = strcmp(S->jobs[1].cut, S->jobs[0].id) == 0;   // interrupted while being read out: the model knows
    CHECK(heard_all(1) || cut || late_waits(1), "mode %d, %.1f s: answer 1 is gone", s_mode, s_offset);
    CHECK(heard_all(2) || late_waits(2), "mode %d, %.1f s: answer 2 is gone", s_mode, s_offset);
    CHECK(times("play:1.2") <= 1 && times("play:2.1") <= 1 && times("play:2.2") <= 1, "mode %d, %.1f s: twice", s_mode, s_offset);
    fflush(stdout);
    if (s_fail) _exit(1);
}
// ---- Two servers: switch without anything ending up at the wrong one or getting lost
static bool s_switched;
static void to_mac(void) { s_switched = ve_use_server(2); }
static void to_home(void) { s_switched = ve_use_server(1); }
static int jobs_at(int srv) { int n = 0; for (int i = 0; i < S->jobs_n; i++) n += S->jobs[i].srv == srv; return n; }
static void fast(void) { S->delay = 3000000; }
DECL(switch_while_waiting);
STORY(switch_while_waiting)   // asked at home, to the Mac while waiting, asked there, back: both answers come
{
    slow();
    speak(10, 3);
    sim_at(20, to_mac);
    sim_at(21, fast);
    speak(22, 3);
    sim_at(60, to_home);
    sim_at(80, tap);
    sim_run(120);
    CHECK(jobs_at(1) == 1 && jobs_at(2) == 1 && S->jobs[1].srv == 2, "%d/%d", jobs_at(1), jobs_at(2));
    HEARD("pling plong pling plong play:2.1 play:2.2 front gong play:1.1 play:1.2 ");
}
DECL(switch_without_repeating);
STORY(switch_without_repeating)   // what was heard stays heard on both
{
    speak(10, 3);
    sim_at(30, to_mac);
    speak(32, 3);
    sim_at(50, to_home);
    sim_at(120, to_mac);
    sim_run(300);
    HEARD("pling plong play:1.1 play:1.2 pling plong play:2.1 play:2.2 ");
}
DECL(switch_saved_ones_a);
STORY(switch_saved_ones_a)   // spoken for home without a network: never goes to the Mac, not even after a restart
{
    sim_at(9, net_off);
    speak(10, 3);
    sim_at(40, to_mac);
    sim_at(45, net_on);
    speak(50, 3);
    sim_run(200);
    CHECK(jobs_at(1) == 0 && jobs_at(2) == 1 && s_st.queued == 0, "%d/%d", jobs_at(1), jobs_at(2));
}
DECL(switch_saved_ones_b);
STORY(switch_saved_ones_b)
{
    CHECK(cfg_server_id() == 2, "choice forgotten");
    sim_run(60);
    CHECK(jobs_at(1) == 0, "to the wrong server");
    sim_at(61, to_home);
    sim_run(200);
    CHECK(jobs_at(1) == 1 && jobs_at(2) == 1 && s_st.late, "not fetched later");
}
static void switch_saved_ones(void) { switch_saved_ones_a(); S->now += 60000000; switch_saved_ones_b(); }
static void ask_for_mac(void) { ve_try_server(2); }
static void mac_off(void) { S->mac_off = true; }
static void still_here(void) { CHECK(cfg_server_id() == 1 && ve_server_silent(), "changed to a server that is off, or not said"); }
DECL(switch_by_voice);
STORY(switch_by_voice)   // the server knows what there is to choose from, and the other one never sees the token of this one
{
    speak(10, 3);
    sim_at(40, ask_for_mac);
    speak(50, 3);
    sim_run(90);
    CHECK(strcmp(S->jobs[0].servers, "[{\"id\":1,\"name\":\"Zuhause\",\"place\":\"home\",\"on\":true},{\"id\":2,\"name\":\"Mac\",\"place\":\"\"}]") == 0,
          "servers: %s", S->jobs[0].servers);
    CHECK(jobs_at(1) == 1 && jobs_at(2) == 1 && heard_all(2) && !ve_server_silent() && S->leaks == 0, "%d/%d, %d leaks", jobs_at(1), jobs_at(2), S->leaks);
}
DECL(switch_by_voice_to_nobody);
STORY(switch_by_voice_to_nobody)   // the lid is closed: stays here and says so
{
    mac_off();
    sim_at(10, ask_for_mac);
    sim_at(19, still_here);
    speak(50, 3);
    sim_run(90);
    CHECK(jobs_at(1) == 1 && heard_all(1) && !ve_server_silent(), "%d jobs here", jobs_at(1));
    HEARD("tock pling plong play:1.1 play:1.2 ");
}
DECL(key_while_looking_for_the_server);
STORY(key_while_looking_for_the_server)   // whoever talks now is heard at once, by the one in use
{
    mac_off();
    sim_at(10, ask_for_mac);
    speak(11, 3);
    sim_run(60);
    CHECK(S->worst_ms <= 400 && jobs_at(1) == 1 && heard_all(1), "pling after %d ms, %d jobs", S->worst_ms, jobs_at(1));
}
static void no_switch(void) { to_mac(); CHECK(!s_switched, "switched in the middle of the recording"); }
DECL(switch_while_recording);
STORY(switch_while_recording)
{
    speak(10, 4);
    sim_at(12, no_switch);
    sim_run(60);
    CHECK(jobs_at(1) == 1 && heard_all(1), "recording disturbed");
}
DECL(switch_while_sending);
STORY(switch_while_sending)   // stuck while uploading: the recording waits for its server
{
    sim_at(9, freeze);
    speak(10, 3);
    sim_at(16, to_mac);
    sim_at(18, thaw);
    sim_run(60);
    CHECK(s_switched && S->jobs_n == 0 && rq_count() == 0 && s_st.state == VE_IDLE, "%d jobs", S->jobs_n);
    sim_at(61, to_home);
    sim_run(160);
    CHECK(jobs_at(1) == 1, "%d jobs", S->jobs_n);
}
static void list_same(void) { S->next_server = S->server; S->setup_closed(); }
static void list_without_home(void) { S->next_server = 2; S->setup_closed(); }
DECL(server_list_while_reading);
STORY(server_list_while_reading)   // setup closed in the middle of the answer: nothing breaks off, afterwards the new list counts
{
    speak(10, 3);
    sim_at(17, list_same);
    sim_run(60);
    CHECK(S->next_server == 0 && heard_all(1) && s_st.state != VE_ERROR, "list not taken over, or answer disturbed");
    speak(62, 3);
    sim_run(120);
    CHECK(jobs_at(1) == 2 && heard_all(2), "disturbed afterwards");
}
DECL(server_in_use_removed);
STORY(server_in_use_removed)
{
    sim_at(5, list_without_home);
    speak(10, 3);
    sim_run(60);
    CHECK(cfg_server_id() == 2 && jobs_at(1) == 0 && jobs_at(2) == 1 && heard_all(1), "not at the server that is left");
}
DECL(mac_without_tunnel);
STORY(mac_without_tunnel)   // hotspot without a connection home: the Mac next to it works anyway
{
    S->tunnel_wanted = true;
    sim_at(5, to_mac);
    speak(10, 3);
    sim_run(60);
    CHECK(jobs_at(2) == 1 && heard_all(1), "Mac not reached");
}

static void cleanup_dir(void);
static void second_question(net_t mode)
{
    s_mode = mode;
    for (s_offset = 13.5; s_offset < 30; s_offset += 0.3) {
        cleanup_dir();
        sim_reset();
        sim_boot(second_question_run, false);
        if (strstr(S->trace, "CRASH")) return;
    }
}
static void second_question_ok(void) { second_question(NET_OK); }
static void second_question_slow(void) { second_question(NET_SLOW); }
static void second_question_laggy(void) { second_question(NET_LAGGY); }
static void second_question_stuck(void) { second_question(NET_FROZEN); }
static void second_question_server_gone(void) { second_question(NET_SERVER_OFF); }
static void second_question_no_wifi(void) { second_question(NET_NO_WLAN); }
static void second_question_lossy(void) { second_question(NET_LOSSY); }

// 26.12.2026: the upload broke off, Wi-Fi was there again, and the box did nothing for up to 5 s, several times in a row.
// Whoever has just asked is waiting: whenever the connection returns, the question goes out within 3 s.
static int64_t s_back_at;
static void back_again(void) { s_back_at = S->now; if (s_mode == NET_SERVER_OFF) srv_on(); else net_on(); }
static void sent_soon_run(void)
{
    boot();
    sim_at(9, s_mode == NET_SERVER_OFF ? srv_off : net_off);
    speak(10, 3);
    sim_at(s_offset, back_again);
    sim_run(80);
    CHECK(S->jobs_n == 1 && heard_all(1), "back at %.1f s: %d jobs", s_offset, S->jobs_n);
    CHECK(S->jobs_n < 1 || S->jobs[0].at - s_back_at < 3000000, "mode %d, back at %.1f s: sent %.1f s later", s_mode, s_offset,
          (double)(S->jobs[0].at - s_back_at) / 1e6);
    fflush(stdout);
    if (s_fail) _exit(1);
}
static void sent_soon(void)
{
    const net_t modes[] = {NET_SERVER_OFF, NET_NO_WLAN};
    for (int m = 0; m < 2; m++) {
        s_mode = modes[m];
        for (s_offset = 35; s_offset < 42; s_offset += 0.7) {
            cleanup_dir();
            sim_reset();
            sim_boot(sent_soon_run, false);
            if (S->failed_starts) return;
        }
    }
}

DECL(too_short_while_sending);
STORY(too_short_while_sending)
{
    S->rate = 15000;
    speak(10, 3);
    speak(15, 0.6);   // interrupts the upload, but does not become a question
    sim_run(120);
    CHECK(S->jobs_n == 1 && rq_count() == 0, "%d jobs, %d waiting", S->jobs_n, rq_count());
    CHECK(heard_all(1), "the answer to the interrupted question is missing");
}
DECL(pause_while_fetching);
STORY(pause_while_fetching)   // press while missed answers are looked for after waking up
{
    S->latency = 4000000;
    speak(9, 3);
    sim_run(60);
    CHECK(S->worst_ms <= 400 && heard_all(1), "pling after %d ms", S->worst_ms);
}

// ---- Disturbances while sending
DECL(refused_does_not_block);
STORY(refused_does_not_block)
{
    S->ask_status = 413;
    S->ask_status_n = 1;
    speak(10, 3);
    speak(30, 3);
    sim_run(80);
    CHECK(S->jobs_n == 1 && rq_count() == 0 && heard_all(1), "%d jobs, %d waiting", S->jobs_n, rq_count());
    CHECK(strstr(S->trace, "pling plong tock pling plong") != NULL, "you must hear that it was dropped");
}
DECL(overloaded_is_not_refused);
STORY(overloaded_is_not_refused)
{
    S->ask_status = 503;
    S->ask_status_n = 4;
    speak(10, 3);
    sim_run(200);
    CHECK(S->jobs_n == 1 && rq_count() == 0, "%d jobs, %d waiting", S->jobs_n, rq_count());
}
DECL(stuck_while_uploading);
STORY(stuck_while_uploading)
{
    S->rate = 30000;
    speak(10, 3);
    sim_at(14, freeze);
    sim_at(17, thaw);
    sim_run(80);
    CHECK(S->jobs_n == 1 && S->jobs[0].posts == 1 && heard_all(1), "%d uploads", S->jobs[0].posts);
}

// ---- Disturbances while reading out
DECL(part_breaks_off);
STORY(part_breaks_off)
{
    S->lose_parts = 2;
    speak(10, 3);
    sim_run(60);
    HEARD("pling plong play:1.1 play:1.2 ");
}
DECL(part_does_not_arrive);
STORY(part_does_not_arrive)
{
    S->parts_down = true;
    speak(10, 3);
    sim_run(130);
    CHECK(s_st.state != VE_DONE && !strstr(S->trace, "play"), "the answer wrongly counts as read out");
    S->parts_down = false;
    sim_run(1200);
    CHECK(times("play:1.1") == 1 && times("play:1.2") == 1, "is fetched later, exactly once");
}
static void parts_break(void) { S->parts_down = true; }
DECL(only_the_rest_comes_later);
STORY(only_the_rest_comes_later)
{
    S->parts = 4;
    speak(10, 3);
    sim_at(18.5, parts_break);
    sim_run(150);
    S->parts_down = false;
    sim_run(1500);
    CHECK(times("play:1.1") == 1 && times("play:1.4") == 1, "go on from the first part not heard");
    CHECK(times("Part") == 0 && strstr(s_st.answer, "Part 1.4"), "%s", s_st.answer);
}
DECL(part_broken_on_the_server);
STORY(part_broken_on_the_server)
{
    S->part_status = 404;
    speak(10, 3);
    sim_run(60);
    CHECK(s_st.state == VE_DONE && shown("Part 1.2"), "show the text and go on, do not try forever: %d", s_st.state);
}
DECL(part_never_arrives);
STORY(part_never_arrives)   // must not hold up later answers forever
{
    S->parts_down = true;
    speak(10, 3);
    sim_run(2400);
    CHECK(s_pending_n == 0 && s_st.state == VE_DONE, "%d open, state %d", s_pending_n, s_st.state);
    S->parts_down = false;
    speak(2410, 3);
    sim_run(2450);
    CHECK(heard_all(2) && !strstr(S->trace, "play:1"), "the new answer does not get through");
}
DECL(sent_later_not_twice);
STORY(sent_later_not_twice)
{
    sim_at(9, net_off);
    speak(10, 3);
    sim_at(200, net_on);
    sim_run(270);              // answer 1 is shown
    CHECK(s_st.late, "answer 1 shown");
    S->parts_down = true;      // new question: answer 1 does not load before it
    speak(280, 3);
    sim_run(400);
    S->parts_down = false;
    for (int t = 460; t < 1400; t += 60) sim_at(t, tap);
    sim_run(1500);
    speak(1510, 3);
    sim_run(1560);
    CHECK(times("play:1.1") == 1 && times("play:2.1") == 1 && heard_all(3), "read out exactly once");
}
DECL(refused_is_reported);
STORY(refused_is_reported)
{
    sim_at(9, net_off);
    speak(10, 3);
    S->ask_status = 413;
    S->ask_status_n = 1;
    sim_at(200, net_on);
    sim_run(300);
    CHECK(s_st.state == VE_ERROR && rq_count() == 0, "still shows 'Saved': %d", s_st.state);
}
DECL(too_old_does_not_come);
STORY(too_old_does_not_come)
{
    S->parts_down = true;
    speak(10, 3);
    sim_run(110);
    S->parts_down = false;
    S->now += (REPLAY_MAX_AGE_S + 60) * 1000000LL;
    const double t = (double)S->now / 1e6;
    sim_run(t + 700);
    speak(t + 710, 3);
    sim_run(t + 760);
    CHECK(!strstr(S->trace, "play:1") && heard_all(2), "very old answer read out");
}
static void lose_jobs(void) { S->gone = true; }
DECL(job_gone);
STORY(job_gone)
{
    sim_at(9, slow);
    speak(10, 3);
    sim_at(20, lose_jobs);
    sim_run(60);
    CHECK(s_st.state == VE_ERROR && s_pending_n == 0 && s_late_n == 0, "state %d, %d open", s_st.state, s_pending_n);
}
DECL(very_long_texts);
STORY(very_long_texts)
{
    S->text_len = 6000;   // 12 KB each: did not fit into the buffer once, the box waited forever
    speak(10, 3);
    sim_run(60);
    HEARD("pling plong play:1.1 play:1.2 ");
    for (int k = 0; k < 2; k++) {
        const char *t = k ? s_st.answer : s_st.transcript;
        size_t n = strlen(t);
        if (n && t[n - 1] == '\n') n--;   // paragraph before the next part, which does not fit any more
        CHECK(n > 400 && (uint8_t)t[n - 2] == 0xC3 && (uint8_t)t[n - 1] == 0xBC, "umlaut cut in two at the end (%zu)", n);
    }
}

// ---- Mikro, Abbruch
DECL(cancel_when_idle);
STORY(cancel_when_idle)
{
    sim_at(9, net_off);
    speak(10, 3);
    sim_at(40, cancel);
    sim_at(200, net_on);
    sim_run(300);
    CHECK(S->jobs_n == 1 && s_st.late, "the cancelling got stuck: nothing is fetched any more");
}
DECL(cancel_the_recording);
STORY(cancel_the_recording)
{
    sim_at(10, press);
    sim_at(12, cancel);
    sim_run(40);
    CHECK(S->jobs_n == 0 && rq_count() == 0 && s_st.state == VE_IDLE, "state %d", s_st.state);
}
DECL(microphone_fails);
STORY(microphone_fails)
{
    S->mic_broken = true;
    sim_at(10, press);
    sim_run(40);
    CHECK(s_st.state == VE_ERROR && S->jobs_n == 0, "records without an end: %d", s_st.state);
}
DECL(audio_in_use);
STORY(audio_in_use)
{
    S->audio_taken = true;
    speak(10, 3);
    sim_run(30);
    CHECK(s_st.state == VE_ERROR && !ve_recording(), "state %d", s_st.state);
    S->audio_taken = false;
    speak(40, 3);
    sim_run(80);
    CHECK(heard_all(1), "afterwards it works again");
}
static void check_paused(void)
{
    CHECK(s_st.state == VE_SPEAKING && !ve_busy() && ve_in_use(), "state %d", s_st.state);
    CHECK(ve_hold_awake(), "deep sleep would forget the position");
}
static void check_pause_over(void) { CHECK(!ve_hold_awake(), "a forgotten pause must not drain the battery"); }
DECL(pause_forgotten);
STORY(pause_forgotten)
{
    S->parts = 5;
    speak(10, 3);
    sim_at(17, ve_toggle_pause);
    sim_at(17 + 29 * 60, check_paused);
    sim_at(17 + 31 * 60, check_pause_over);
    sim_run(17 + 32 * 60);
}
DECL(pause_does_not_keep_awake);
STORY(pause_does_not_keep_awake)
{
    S->parts = 5;
    speak(10, 3);
    sim_at(17, ve_toggle_pause);
    sim_at(29, check_paused);
    sim_at(30, ve_toggle_pause);
    sim_run(60);
    CHECK(times("play:1.") == 5 && s_st.state == VE_DONE, "go on after the pause");
}

// ---- Rechnen
DECL(time_stamps);
STORY(time_stamps)
{
    CHECK(iso_to_epoch("2026-12-21T21:53:11+00:00") == 1797889991, "%lld", (long long)iso_to_epoch("2026-12-21T21:53:11+00:00"));
    CHECK(iso_to_epoch("2028-02-29T00:00:00+00:00") == 1835395200, "leap year");
    CHECK(iso_to_epoch("") == 0 && iso_to_epoch(NULL) == 0 && iso_to_epoch("quatsch") == 0, "nonsense");
}
DECL(shorten_umlauts);
STORY(shorten_umlauts)
{
    static const char *in[] = {"abc", "abcdefg", "abcdefgh", "abcdefü", "abcdeü", "abcde€", "abcdef€", "abcd😀x", "", "üüüü"};
    static const char *want[] = {"abc", "abcdefg", "abcdefg", "abcdef", "abcdeü", "abcde", "abcdef", "abcd", "", "üüü"};
    for (size_t i = 0; i < sizeof(in) / sizeof(in[0]); i++) {
        char out[8];
        text_copy(out, in[i], sizeof(out));
        CHECK(strcmp(out, want[i]) == 0, "%s -> %s", in[i], out);
    }
}

// ---- meeting: the microphone belongs to somebody else
static void meeting_on(void) { CHECK(ve_set_aside(true), "the meeting cannot start, state %d", s_st.state); }
static void meeting_off(void) { ve_set_aside(false); }
static void meeting_refused(void) { CHECK(!ve_set_aside(true) && !ve_aside(), "meeting in the middle of a question"); }
static void meeting_runs(void)
{
    CHECK(ve_hold_awake(), "deep sleep in the middle of a meeting");
    CHECK(S->no_restart, "an update would restart the box in the middle of a meeting");
    CHECK(!ve_recording() && times("pling") == 1, "a question in the middle of a meeting");
    CHECK(sim_wifi_ps_now() == WIFI_PS_MIN_MODEM, "Wi-Fi at full power for hours");
}

static void meeting_was_quiet(void) { HEARD("pling plong "); meeting_off(); }

DECL(meeting_in_peace);   // the key does nothing, the saved question gets out and is announced only afterwards
STORY(meeting_in_peace)
{
    net_off();
    speak(10, 3);
    sim_at(60, dark);
    sim_at(70, meeting_on);
    sim_at(80, net_on);
    sim_at(100, press);
    sim_at(101, release);
    sim_at(102, meeting_runs);
    sim_at(4000, meeting_runs);   // over an hour: longer than the box stays awake for anything else
    sim_at(4001, meeting_was_quiet);
    sim_run(4100);
    CHECK(times("gong") == 1, "the saved question got lost");
    CHECK(!S->no_restart, "no updates any more after the meeting");
    CHECK(sim_wifi_ps_now() == WIFI_PS_NONE, "power saving stays on after the meeting");
}
// Not switched with every question any more, see wifi_ps()
// The gong says "here is the answer": it sounded before the download, and then nothing came for a minute
static void parts_stuck(void) { S->parts_down = true; }
static void parts_come(void) { S->parts_down = false; }
static void no_gong_yet(void) { CHECK(times("gong") == 0, "gong, but the answer is not there yet"); }
DECL(gong_only_with_the_answer);
STORY(gong_only_with_the_answer)
{
    S->delay = 30000000;
    speak(10, 3);
    sim_at(20, dark);
    sim_at(21, parts_stuck);
    sim_at(80, no_gong_yet);
    sim_at(81, parts_come);
    sim_run(200);
    CHECK(heard_all(1), "the answer is missing: %s", S->trace);
    CHECK(times("gong") == 1 && strstr(S->trace, "gong play:1.1"), "the gong belongs right before the answer: %s", S->trace);
}
static void sound_from_here(void) { S->sound_at = S->worst_gap = 0; }
DECL(next_part_loaded_while_reading);   // each part takes 4 s to load, plus an outage: nobody should hear that
STORY(next_part_loaded_while_reading)
{
    S->parts = 4;
    S->part_s = 8;
    S->rate = 96000;
    speak(10, 3);
    sim_at(24, sound_from_here);
    sim_at(26, freeze);
    sim_at(28, thaw);
    sim_run(80);
    HEARD("pling plong play:1.1 play:1.2 play:1.3 play:1.4 ");
    CHECK(S->worst_gap < 500000, "%.1f s of silence in the middle of the answer", (double)S->worst_gap / 1e6);
    CHECK(s_ahead.state == AHEAD_IDLE && !s_ahead.data && !s_ahead.buf, "something is left over");
}
DECL(second_question_while_loading_ahead);
STORY(second_question_while_loading_ahead)
{
    S->parts = 4;
    S->part_s = 8;
    S->rate = 96000;
    speak(10, 3);
    speak(23, 3);   // part 1 is being read out, part 2 is on its way
    sim_run(120);
    CHECK(S->worst_ms < 400, "%d ms until the pling", S->worst_ms);
    CHECK(!strstr(S->trace, "play:1.2") && strstr(S->trace, "play:2.1 play:2.2 play:2.3 play:2.4"), "wrong answer: %s", S->trace);
    CHECK(!strcmp(S->jobs[1].cut, S->jobs[0].id) && S->jobs[1].heard == 0, "part %d counts as heard", S->jobs[1].heard);
    CHECK(s_ahead.state == AHEAD_IDLE && !s_ahead.data && !s_ahead.buf, "something is left over");
}
static void mute(void) { ve_set_muted(true); }
DECL(muted_while_loading_ahead);
STORY(muted_while_loading_ahead)
{
    S->parts = 3;
    S->part_s = 8;
    S->rate = 96000;
    speak(10, 3);
    sim_at(23, mute);
    sim_run(80);
    CHECK(times("play") == 1 && shown("Part 1.1\nPart 1.2\nPart 1.3"), "text: %s", s_st.answer);
    CHECK(s_ahead.state == AHEAD_IDLE && !s_ahead.data && !s_ahead.buf, "something is left over");
}
static void say_nothing(void) { S->say_nothing = true; }
static void long_answer(void) { S->parts = 4; S->part_s = 8; speak(10, 3); }   // part 2 is read out from about 25 to 33
DECL(nothing_said_goes_on_with_the_answer);   // pressed by accident in the middle of an answer: the rest of it was lost
STORY(nothing_said_goes_on_with_the_answer)
{
    long_answer();
    sim_at(27, say_nothing);
    speak(28, 1.2);
    sim_run(90);
    HEARD("pling plong play:1.1 play:1.2 pling plong play:2.1 play:1.2 play:1.3 play:1.4 ");
    CHECK(s_st.state == VE_DONE && !s_cut[0], "state %d, cut %s", s_st.state, s_cut);
}
DECL(too_short_goes_on_with_the_answer);
STORY(too_short_goes_on_with_the_answer)
{
    long_answer();
    speak(28, 0.6);
    sim_run(90);
    HEARD("pling plong play:1.1 play:1.2 pling tock play:1.2 play:1.3 play:1.4 ");
    CHECK(s_st.state == VE_DONE && S->jobs_n == 1, "state %d, %d jobs", s_st.state, S->jobs_n);
    speak(91, 3);
    sim_run(200);
    CHECK(!S->jobs[1].cut[0], "it was heard to the end, but counts as cut short");
}
DECL(tapped_goes_on_with_the_answer);
STORY(tapped_goes_on_with_the_answer)
{
    long_answer();
    sim_at(28, press_release);
    sim_run(90);
    HEARD("pling plong play:1.1 play:1.2 tock play:1.2 play:1.3 play:1.4 ");
}
DECL(real_question_ends_the_answer);
STORY(real_question_ends_the_answer)
{
    long_answer();
    speak(28, 3);
    sim_at(33, say_nothing);   // and once more by accident while waiting for the second answer
    speak(33.5, 1.2);
    sim_run(200);
    CHECK(!strstr(strstr(S->trace, "play:1.2") + 8, "play:1."), "the old answer comes back: %s", S->trace);
    CHECK(strstr(S->trace, "play:2.4"), "answer 2 is missing");
}
DECL(talking_looks_for_wifi_at_once);
STORY(talking_looks_for_wifi_at_once)
{
    speak(10, 3);
    sim_run(40);
    CHECK(S->searches == 0, "%d searches although it is connected", S->searches);
    sim_at(50, net_off);
    speak(60, 3);
    sim_run(100);
    CHECK(S->searches == 2, "%d searches, wanted: at the press and after the recording", S->searches);
}
DECL(wifi_power_saving_stays_off);
STORY(wifi_power_saving_stays_off)
{
    speak(10, 3);
    speak(60, 3);
    speak(120, 3);
    sim_run(200);
    CHECK(heard_all(3), "the answers are missing");
    CHECK(sim_wifi_ps_now() == WIFI_PS_NONE && sim_wifi_ps_changes <= 1, "power saving switched %d times", sim_wifi_ps_changes);
}

static void about_on(void) { ve_talk_about("meetings:1", "Budget"); }
static void about_off(void) { ve_talk_about(NULL, NULL); }
static void about_shown(void) { char t[20]; CHECK(ve_about(t, sizeof(t)) && !strcmp(t, "Budget"), "title %s", t); }
static void about_over(void) { char t[20]; CHECK(!ve_about(t, sizeof(t)) && !t[0], "still about %s", t); }
DECL(talks_about_a_meeting);   // until the app is left, or ten minutes after the last word
STORY(talks_about_a_meeting)
{
    sim_at(5, about_on);
    speak(10, 2);
    sim_at(500, about_shown);
    speak(600, 2);
    sim_at(700, about_off);
    sim_at(701, about_over);
    speak(710, 2);
    sim_at(800, about_on);
    sim_at(1390, about_shown);
    sim_at(1410, about_over);
    speak(1420, 2);
    sim_run(1600);
    CHECK(S->jobs_n == 4, "%d jobs", S->jobs_n);
    for (int i = 0; i < 4; i++) CHECK(!strcmp(S->jobs[i].about, i < 2 ? "meetings:1" : ""), "question %d about %s", i, S->jobs[i].about);
}

static void about_other(void) { ve_talk_about("meetings:2", "Roof"); }
static bool text_there(void) { static ve_status_t st; ve_get_status(&st); return st.transcript[0] || st.answer[0]; }
static void text_shown(void) { CHECK(text_there(), "the conversation is gone"); }
static void text_gone(void) { CHECK(!text_there(), "still the text of the conversation before"); }
DECL(every_topic_starts_empty);   // the last question about one meeting must not stand there with the next one
STORY(every_topic_starts_empty)
{
    speak(10, 2);
    sim_at(30, about_off);        // only left: the last conversation stays
    sim_at(31, text_shown);
    sim_at(32, about_on);
    sim_at(33, text_gone);
    speak(40, 2);
    sim_at(60, text_shown);
    sim_at(61, about_other);
    sim_at(62, text_gone);
    speak(70, 2);
    sim_at(90, about_off);
    sim_at(91, text_gone);
    sim_run(100);
    CHECK(S->jobs_n == 3 && !strcmp(S->jobs[2].about, "meetings:2"), "%d jobs", S->jobs_n);
}

static void gong(void) { ve_gong(); }
static void nobody(void) { S->alone = true; }
static void somebody(void) { S->alone = false; S->screen = BOX_SCREEN_ON; }
static void only_the_gong(void) { HEARD("pling plong gong "); }
static void stays_awake(void) { CHECK(ve_hold_awake(), "asleep before the gong"); }
static void may_sleep(void) { CHECK(!ve_hold_awake(), "stays awake although nobody is there"); }
DECL(gong_of_an_app);   // after the answer, not into it, and not while muted
STORY(gong_of_an_app)
{
    speak(10, 3);
    sim_at(16, gong);
    sim_at(16.1, stays_awake);
    sim_run(100);
    HEARD("pling plong play:1.1 play:1.2 gong ");
    ve_set_muted(true);
    gong();
    CHECK(times("gong") == 1 && !(xEventGroupGetBits(s_ev) & EV_GONG), "gong although muted");
}

DECL(alone_a);
STORY(alone_a)
{
    sim_at(9, slow);
    speak(10, 3);
    sim_run(20);
}
DECL(alone_b);
STORY(alone_b)
{
    nobody();
    S->screen = BOX_SCREEN_OFF;
    sim_at(5, may_sleep);
    sim_at(60, gong);
    sim_at(200, may_sleep);
    sim_at(209, only_the_gong);
    sim_at(210, somebody);
    sim_run(400);
    CHECK(times("play:1.1") == 1 && times("play:1.2") == 1, "the answer that was missed has to come when somebody is there");
}
static void nobody_is_there(void) { alone_a(); S->now += 120000000; alone_b(); }

DECL(meeting_waits_for_the_answer);
STORY(meeting_waits_for_the_answer)
{
    slow();
    speak(10, 3);
    sim_at(11, meeting_refused);   // recording
    sim_at(20, meeting_refused);   // waiting for the answer
    sim_at(120, meeting_on);
    sim_at(130, meeting_off);
    speak(140, 3);
    sim_run(250);
    HEARD("pling plong play:1.1 play:1.2 pling plong play:2.1 play:2.2 ");
}

static void nothing_to_do(void) { CHECK(!take(), "only after the answer has been read out"); }

static void wants_two(void) { strcpy(S->todo, "brightness.down meeting.start"); }
static void do_both(void)
{
    char what[24];
    CHECK(ve_take_command(what, sizeof(what)) && strcmp(what, "brightness.down") == 0, "the first: %s", what);
    do_it_once();
}

DECL(two_commands);
STORY(two_commands)
{
    S->part_s = 5;
    sim_at(1, wants_two);
    speak(10, 3);
    for (int t = 11; t <= 17; t++) sim_at(t, nothing_to_do);
    sim_at(35, do_both);
    sim_run(60);
}

DECL(command_after_the_answer);
STORY(command_after_the_answer)
{
    S->part_s = 5;
    sim_at(1, wants_a_meeting);
    speak(10, 3);
    for (int t = 11; t <= 17; t++) sim_at(t, nothing_to_do);
    sim_at(35, do_it_once);
    sim_run(60);
}

// In the dark only ve_command_waiting() says that the display is needed, otherwise nobody would do it
static void not_yet(void) { CHECK(!ve_command_waiting(), "light while the answer is still read out"); }
static void needs_light(void) { CHECK(ve_command_waiting() && ve_command_waiting(), "asked for in the dark, and nobody does it"); }
static void no_light(void) { CHECK(!ve_command_waiting(), "light for nothing"); }

DECL(command_in_the_dark);
STORY(command_in_the_dark)
{
    S->screen = BOX_SCREEN_OFF;
    S->part_s = 5;
    sim_at(1, wants_a_meeting);
    speak(10, 3);
    for (int t = 11; t <= 17; t++) sim_at(t, not_yet);
    sim_at(35, needs_light);
    sim_at(36, do_it_once);
    sim_at(37, no_light);
    sim_run(60);
}

DECL(command_is_forgotten);
STORY(command_is_forgotten)
{
    sim_at(1, wants_a_meeting);
    speak(10, 3);
    sim_at(60, no_light);
    sim_at(60, nothing_to_do);   // much later: forgotten
    sim_run(80);
}

static void cleanup_dir(void)
{
    char cmd[96];
    snprintf(cmd, sizeof(cmd), "rm -r -- '%s'", S->dir);   // own folder from mkdtemp
    if (chdir("/") != 0 || strncmp(S->dir, "/tmp/kiste-", 11) != 0 || system(cmd) != 0) printf("  left over: %s\n", S->dir);
}

// ---- the three modes
static void to_kids(void) { ve_set_mode(VE_KIDS); }
static void to_dictation(void) { ve_set_mode(VE_DICTATE); }
static void to_ask(void) { ve_set_mode(VE_ASK); }
DECL(kids_mode_whoever_speaks);
STORY(kids_mode_whoever_speaks)   // the owner tries it out: it goes to the path of the children, and the next question does not
{
    as_owner();
    sim_at(9, to_kids);
    speak(10, 3);
    sim_at(40, to_ask);
    speak(41, 3);
    sim_run(80);
    CHECK(S->jobs_n == 2 && S->jobs[0].kids && !S->jobs[1].kids, "%d jobs", S->jobs_n);
    HEARD("pling plong play:1.1 play:1.2 pling plong play:2.1 play:2.2 ");
}
DECL(kids_mode_unknown_to_the_server);
STORY(kids_mode_unknown_to_the_server)   // never answer a child as always, and do not try it for ever
{
    S->kids_status = 404;
    sim_at(9, to_kids);
    speak(10, 3);
    sim_run(200);
    CHECK(S->jobs_n == 0 && rq_count() == 0, "%d jobs, %d in the queue", S->jobs_n, rq_count());
    CHECK(s_st.state == VE_ERROR && strstr(s_st.error, "update"), "says: %s", s_st.error);
}
static void check_ask(void) { CHECK(ve_get_mode() == VE_ASK, "mode %d", ve_get_mode()); }
static void check_dictation(void) { CHECK(ve_get_mode() == VE_DICTATE, "mode %d", ve_get_mode()); }
DECL(mode_ends_by_itself);
STORY(mode_ends_by_itself)   // ten minutes after the last word
{
    sim_at(9, to_dictation);
    sim_at(500, check_dictation);
    speak(510, 3);
    sim_at(1080, check_dictation);
    sim_at(1200, check_ask);
    speak(1210, 3);
    sim_run(1240);
    CHECK(S->texts == 1 && S->jobs_n == 1, "%d texts, %d questions", S->texts, S->jobs_n);
}
static void asleep_after(void (*first)(void), int64_t gone_s, void (*then)(void), bool deepsleep)
{
    sim_boot(first, false);
    S->now += gone_s * 1000000;
    sim_boot(then, deepsleep);
}
static void left_in(ve_mode_t mode) { boot(); sim_at(9, mode == VE_KIDS ? to_kids : to_dictation); sim_run(130); }
static void left_in_dictation(void) { left_in(VE_DICTATE); }
static void left_in_kids(void) { left_in(VE_KIDS); }
static void left_with_a_topic(void) { boot(); ve_talk_about("meetings:abc", "Budget"); sim_run(130); }
static void woken_and_spoken(void) { boot(); speak(1, 3); sim_run(60); if (s_fail) _exit(1); }
static void woken_much_later(void) { boot(); sim_at(2, check_dictation); speak(3, 3); sim_at(700, check_ask); sim_run(710); if (s_fail) _exit(1); }
static void mode_survives_deep_sleep(void)   // it went to sleep after two minutes, and the dictation became a question
{
    asleep_after(left_in_dictation, 60, woken_and_spoken, true);
    CHECK(S->texts == 1 && !S->jobs_n, "%d texts, %d questions", S->texts, S->jobs_n);
}
static void kids_mode_survives_deep_sleep(void)
{
    asleep_after(left_in_kids, 60, woken_and_spoken, true);
    CHECK(S->jobs_n == 1 && S->jobs[0].kids, "%d questions", S->jobs_n);
}
static void topic_survives_deep_sleep(void)
{
    asleep_after(left_with_a_topic, 60, woken_and_spoken, true);
    CHECK(S->jobs_n == 1 && !strcmp(S->jobs[0].about, "meetings:abc"), "%d questions, about %s", S->jobs_n, S->jobs[0].about);
}
static void mode_ends_during_deep_sleep(void)   // ten minutes are ten minutes, asleep or not
{
    asleep_after(left_in_dictation, 500, woken_and_spoken, true);
    CHECK(!S->texts && S->jobs_n == 1, "%d texts, %d questions", S->texts, S->jobs_n);
}
static void mode_counts_on_after_deep_sleep(void) { asleep_after(left_in_dictation, 300, woken_much_later, true); CHECK(S->texts == 1, "%d texts", S->texts); }
static void mode_ends_with_a_real_start(void)
{
    asleep_after(left_in_dictation, 5, woken_and_spoken, false);
    CHECK(!S->texts && S->jobs_n == 1, "%d texts, %d questions", S->texts, S->jobs_n);
}
static void check_writing(void) { CHECK(s_st.state == VE_THINKING && s_st.mode == VE_DICTATE, "state %d", s_st.state); }
DECL(dictation);
STORY(dictation)   // the text is shown, nothing is read out, and it is no question
{
    S->dictate_us = 15000000;
    sim_at(9, to_dictation);
    speak(10, 3);
    sim_at(20, check_writing);
    sim_run(60);
    CHECK(S->texts == 1 && !S->texts_same && !S->jobs_n && !rq_count(), "%d texts, %d jobs, %d in the queue", S->texts, S->jobs_n, rq_count());
    CHECK(s_st.state == VE_DONE && shown("Text 1") && s_st.mode == VE_DICTATE, "state %d: %s", s_st.state, s_st.answer);
    CHECK(S->inserts == 1 && !s_st.inserted, "%d for a computer, inserted %d", S->inserts, s_st.inserted);
    HEARD("pling plong ");
    // For the button on the start screen: one line, no half letters, and gone as soon as it may not be shown any more
    char text[32];
    CHECK(ve_dictated(text, sizeof(text)) && strstr(text, "Text 1"), "%s", text);
    strcpy(s_st.answer, "Gr\xC3\xBC\xC3\x9F" "e\nan");
    CHECK(ve_dictated(text, sizeof(text)) && !strcmp(text, "Gr\xC3\xBC\xC3\x9F" "e an"), "%s", text);
    CHECK(ve_dictated(text, 4) && !strcmp(text, "Gr"), "%s", text);
    CHECK(ve_dictated(text, 5) && !strcmp(text, "Gr\xC3\xBC"), "%s", text);
    ve_forget_shown();
    CHECK(!ve_dictated(text, sizeof(text)) && !text[0], "%s", text);
}
static void check_inserted(void) { CHECK(s_st.state == VE_DONE && s_st.inserted, "state %d, inserted %d", s_st.state, s_st.inserted); }
static void no_computer(void) { S->computer = false; }
static void it_changes(void) { CHECK(!s_st.changed, "a new text"); S->change = "change"; }
DECL(dictation_into_the_computer);
STORY(dictation_into_the_computer)   // it says where the text is, each time anew
{
    S->computer = true;
    sim_at(9, to_dictation);
    speak(10, 3);
    sim_at(30, check_inserted);
    sim_at(31, no_computer);
    speak(35, 3);
    sim_run(60);
    CHECK(s_st.state == VE_DONE && !s_st.inserted && S->inserts == 2, "state %d, inserted %d", s_st.state, s_st.inserted);
}
DECL(dictation_changes_what_stands_there);
STORY(dictation_changes_what_stands_there)
{
    S->computer = true;
    sim_at(9, to_dictation);
    speak(10, 3);
    sim_at(31, it_changes);
    speak(35, 3);
    sim_run(60);
    CHECK(s_st.state == VE_DONE && s_st.inserted && s_st.changed, "inserted %d, changed %d", s_st.inserted, s_st.changed);
}
DECL(dictation_nothing_said);
STORY(dictation_nothing_said)
{
    S->say_nothing = true;
    sim_at(9, to_dictation);
    speak(10, 3);
    sim_run(60);
    CHECK(s_st.state == VE_ERROR && !s_st.answer[0], "state %d: %s", s_st.state, s_st.answer);
}
DECL(dictation_without_wifi);
STORY(dictation_without_wifi)   // it waits on the card and stays a dictation
{
    sim_at(5, net_off);
    sim_at(9, to_dictation);
    speak(10, 3);
    sim_at(200, to_ask);
    sim_at(300, net_on);
    sim_run(500);
    CHECK(S->texts == 1 && !S->jobs_n && !rq_count(), "%d texts, %d jobs, %d in the queue", S->texts, S->jobs_n, rq_count());
    CHECK(!S->inserts, "what was said five minutes ago must not be written into what is open now");
    HEARD("pling plong ");
}
DECL(dictation_does_not_hold_up_the_key);
STORY(dictation_does_not_hold_up_the_key)   // while it is written down the next question is heard at once, and nothing is sent twice
{
    S->dictate_us = 30000000;
    sim_at(9, to_dictation);
    speak(10, 3);
    sim_at(17, to_ask);
    speak(18, 3);
    sim_run(60);
    CHECK(S->worst_ms < 1000, "%d ms until the pling", S->worst_ms);
    CHECK(S->jobs_n == 1 && !rq_count() && heard_all(1), "%d jobs, %d in the queue", S->jobs_n, rq_count());
    CHECK(S->jobs[0].at < 24000000 + S->jobs[0].delay, "the question waited for the text");
}
DECL(dictation_while_an_answer_is_awaited);
STORY(dictation_while_an_answer_is_awaited)   // asked, then dictated: the answer still comes
{
    slow();
    speak(10, 3);
    sim_at(20, to_dictation);
    speak(21, 3);
    sim_run(100);
    CHECK(S->texts == 1 && S->jobs_n == 1 && heard_all(1), "%d texts, %d jobs", S->texts, S->jobs_n);
}
DECL(topic_wins_over_the_mode);
STORY(topic_wins_over_the_mode)   // something from an app is always asked about
{
    ve_set_mode(VE_DICTATE);
    ve_talk_about("meetings:abc", "Budget");
    speak(10, 3);
    sim_run(60);
    CHECK(S->jobs_n == 1 && !strcmp(S->jobs[0].about, "meetings:abc") && !S->texts, "%d jobs, %d texts", S->jobs_n, S->texts);
}

int main(int argc, char **argv)
{
#define T(n) {#n, n}
    static const struct { const char *name; void (*fn)(void); } tests[] = {
        T(kids_mode_whoever_speaks), T(kids_mode_unknown_to_the_server), T(mode_ends_by_itself), T(mode_survives_deep_sleep), T(kids_mode_survives_deep_sleep), T(topic_survives_deep_sleep), T(mode_ends_during_deep_sleep),
        T(mode_counts_on_after_deep_sleep), T(mode_ends_with_a_real_start), T(dictation), T(dictation_into_the_computer), T(dictation_changes_what_stands_there), T(dictation_nothing_said), T(dictation_without_wifi),
        T(dictation_does_not_hold_up_the_key), T(dictation_while_an_answer_is_awaited), T(topic_wins_over_the_mode),
        T(question), T(too_short), T(too_short_keeps_waiting_ones), T(answer_lost_same_id), T(waiting_then_second_question),
        T(reading_interrupted), T(key_works_at_once_while_waiting),
        T(released_before_the_pling), T(pressed_while_a_part_loads),
        T(released_too_early_with_a_late_answer), T(child_interrupts_fetched_answer), T(short_without_wifi), T(long_without_wifi), T(several_without_wifi_in_order),
        T(server_gone_display_calm), T(muted_and_dark_not_lost), T(muted_dark_lights_up),
        T(muted_dark_new_question), T(muted_dark_then_loud), T(muted_bright_normal), T(dark_done_sound), T(bright_done_sound_if_wanted), T(an_old_answer_again), T(an_old_answer_instead_of_another), T(an_old_answer_is_gone), T(a_late_answer_is_gone), T(the_log_arrives_whole), T(voices_of_other_rates),
        T(dark_done_only_after_the_last), T(dark_interrupted_no_done), T(muted_dark_stranger), T(muted_dark_restart), T(foreign_wifi_without_tunnel),
        T(saved_over_a_restart), T(missed_answer), T(child_does_not_hear_others_answer), T(child_restart),
        T(note_answer_waiting), T(note_only_with_a_waiting_answer), T(note_restart), T(battery_warning_once),
        T(battery_warning_restart), T(battery_warning_interrupted), T(battery_muted_only_text), T(battery_on_the_cable),
        T(kept_does_not_expire), T(pressed_by_accident), T(server_does_not_say), T(text_disappears),
        T(woken_by_the_key), T(dark_read_out), T(late_answer_stays_with_display_off), T(stay_awake), T(sleeps_without_wifi), T(waits_for_a_long_answer), T(answer_never_comes), T(lost_while_waiting), T(log_after_the_answer), T(log_after_the_saved_ones), T(idle_picture), T(time_stamps),
        T(shorten_umlauts), T(too_short_while_sending), T(pause_while_fetching), T(refused_does_not_block),
        T(overloaded_is_not_refused), T(stuck_while_uploading), T(part_breaks_off), T(part_does_not_arrive),
        T(only_the_rest_comes_later), T(part_broken_on_the_server), T(job_gone), T(very_long_texts),
        T(cancel_when_idle), T(cancel_the_recording), T(microphone_fails), T(audio_in_use), T(pause_does_not_keep_awake), T(pause_forgotten),
        T(part_never_arrives), T(sent_later_not_twice), T(refused_is_reported), T(too_old_does_not_come),
        T(switch_while_waiting), T(switch_without_repeating), T(switch_saved_ones), T(switch_while_recording),
        T(switch_while_sending), 
        T(server_list_while_reading), T(server_in_use_removed), T(mac_without_tunnel), T(second_question_ok), T(second_question_slow), T(second_question_laggy), T(second_question_stuck),
        T(second_question_server_gone), T(second_question_no_wifi), T(second_question_lossy),
        T(card_fails_in_a_long_recording), T(other_box_asks), T(part_without_an_address), T(wav_with_a_wrong_length),
        T(meeting_in_peace), T(wifi_power_saving_stays_off), T(gong_only_with_the_answer), T(next_part_loaded_while_reading), T(second_question_while_loading_ahead), T(muted_while_loading_ahead),
        T(nothing_said_goes_on_with_the_answer), T(too_short_goes_on_with_the_answer), T(tapped_goes_on_with_the_answer), T(real_question_ends_the_answer),
        T(talking_looks_for_wifi_at_once), T(talks_about_a_meeting), T(every_topic_starts_empty), T(gong_of_an_app), T(nobody_is_there), T(meeting_waits_for_the_answer), T(command_after_the_answer), T(two_commands), T(command_is_forgotten), T(command_in_the_dark), T(question_in_between_comes_first), T(question_in_between_and_restart), T(notice_after_the_new_answer), T(broken_answer_holds_nothing_up), T(broken_answer_comes_when_mended), T(broken_one_among_the_saved_ones), T(server_restarts_behind_a_proxy), T(stranger_on_the_way), T(command_before_a_late_answer), T(switch_by_voice), T(switch_by_voice_to_nobody), T(key_while_looking_for_the_server),
        T(card_ready_after_the_recording), T(woken_and_sent_at_once), T(woken_and_the_card_is_late), T(woken_and_no_card), T(pressed_before_the_receipt), T(sent_but_never_arrived), T(sent_soon),
        T(many_have_arrived), T(many_asleep), T(many_woken), T(many_not_listed), T(old_server_says_nothing), T(a_single_one_is_not_worth_it),
        T(arrived_muted), T(arrived_muted_and_dark), T(arrived_in_the_dark), T(arrived_interrupted), T(arrived_with_a_new_question),
        T(only_real_answers_are_counted), T(saved_ones_answered_together), T(answer_with_a_later_one), T(late_answer_while_it_is_voiced), T(late_answer_not_tapped), T(new_question_after_answered_together),
    };
    // An error in a story has to be counted. Once it was not, and every run was "ok".
    sim_reset();
    must_fail();
    const bool counted = S->failed_starts == 1;
    cleanup_dir();
    if (!counted) { printf("Voice engine: errors in stories are not noticed\n"); return 1; }
    // engine <name>: one, with its log. engine --part i n: every n-th, for parallel runs
    int part = 0, parts = 1, bad = 0, n = 0;
    const char *only = argc == 2 ? argv[1] : NULL;
    if (argc == 4) part = atoi(argv[2]), parts = atoi(argv[3]);
    const size_t count = sizeof(tests) / sizeof(tests[0]);
    for (size_t i = 0; i < count; i++) {
        if (only ? strcmp(only, tests[i].name) != 0 : (int)(i % (size_t)parts) != part) continue;
        sim_verbose = only != NULL;
        sim_reset();
        tests[i].fn();
        if (S->saving_uploads) printf("  ERROR %s: %d uploads with power saving on\n", tests[i].name, S->saving_uploads);
        const bool failed = S->failed_starts || S->saving_uploads;
        if (failed) printf("  -> %s\n", tests[i].name);
        bad += failed;
        n++;
        cleanup_dir();
    }
    printf("Voice engine: %d of %d stories ok\n", n - bad, n);
    return bad != 0 || n == 0;
}
