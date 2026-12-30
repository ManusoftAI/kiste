// What the server says about earlier conversations and dictations
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "history_parse.h"

static hp_item_t s_items[HP_ITEMS];
static hp_turn_t s_turns[HP_TURNS];

int main(void)
{
    int n = hp_talks("{\"conversations\": [{\"id\": \"a-1\", \"t\": 1798480000, \"n\": 3, \"title\": \"Wie lang?\", \"summary\": \"Die\\nDachrinne\", \"on\": true},"
                     "{\"id\": \"b\", \"t\": 5, \"n\": 1, \"title\": \"Vulkane\", \"summary\": \"\", \"on\": false}]}", s_items, HP_ITEMS);
    assert(n == 2 && !strcmp(s_items[0].id, "a-1") && s_items[0].t == 1798480000 && s_items[0].n == 3 && s_items[0].on);
    assert(!strcmp(s_items[0].text, "Die Dachrinne"));   // what it was about, in one line
    assert(!strcmp(s_items[1].text, "Vulkane") && !s_items[1].on);   // not known yet: the first question
    assert(hp_talks("{\"conversations\": [{\"id\": \"a\"}, {\"id\": \"b\"}]}", s_items, 1) == 1);
    assert(hp_talks("{\"conversations\": []}", s_items, HP_ITEMS) == 0);
    // No list, or cut off
    assert(hp_talks("{\"detail\": \"Not Found\"}", s_items, HP_ITEMS) == -1 && hp_talks("", s_items, HP_ITEMS) == -1);
    assert(hp_talks("{\"conversations\": [{\"id\": \"a\"", s_items, HP_ITEMS) == -1);
    // The id becomes part of an address
    assert(hp_talks("{\"conversations\": [{\"id\": \"../x\"}, {\"id\": \"\"}, {\"id\": 7}, {\"id\": \"a?b\"}, {\"id\": \"good\"}]}", s_items, HP_ITEMS) == 1);
    assert(!strcmp(s_items[0].id, "good"));

    int days = -1;
    n = hp_texts("{\"days\": 7, \"dictations\": [{\"id\": \"d\", \"t\": 9, \"text\": \"Bitte Milch\", \"device\": \"mac\"}]}", s_items, HP_ITEMS, &days);
    assert(n == 1 && days == 7 && !strcmp(s_items[0].text, "Bitte Milch") && s_items[0].n == 0);
    char text[16];
    assert(hp_text("{\"id\": \"d\", \"text\": \"kurz\"}", text, sizeof(text)) && !strcmp(text, "kurz"));
    assert(hp_text("{\"text\": \"\xC3\xA4\xC3\xA4\xC3\xA4\xC3\xA4\xC3\xA4\xC3\xA4\xC3\xA4\xC3\xA4\xC3\xA4\"}", text, sizeof(text)));
    assert(!strcmp(text, "\xC3\xA4\xC3\xA4\xC3\xA4\xC3\xA4\xC3\xA4\xC3\xA4\xE2\x80\xA6"));   // cut between two letters
    assert(!hp_text("{}", text, sizeof(text)) && !hp_text("oops", text, sizeof(text)));

    assert(hp_inserted("{\"inserted\": \"mac\"}") && !hp_inserted("{\"inserted\": \"\"}") && !hp_inserted("{\"detail\": \"Not Found\"}") && !hp_inserted(""));

    // The last turns, the oldest of them first
    assert(hp_turns("{\"turns\": [{\"question\": \"1\", \"answer\": \"a\"}, {\"question\": \"2\", \"answer\": \"b\"}, {\"question\": \"3\"}]}", s_turns, 2) == 2);
    assert(!strcmp(s_turns[0].question, "2") && !strcmp(s_turns[0].answer, "b") && !strcmp(s_turns[1].question, "3") && !s_turns[1].answer[0]);
    assert(hp_turns("{}", s_turns, 2) == -1);
    // Which of them can be heard again. An older server does not say, and it becomes part of an address, too
    assert(hp_turns("{\"turns\": [{\"question\": \"1\", \"job\": \"0f-1\"}, {\"question\": \"2\", \"job\": \"../x\"}, {\"question\": \"3\", \"job\": \"\"}, {\"question\": \"4\"}]}", s_turns, 4) == 4);
    assert(!strcmp(s_turns[0].job, "0f-1") && !s_turns[1].job[0] && !s_turns[2].job[0] && !s_turns[3].job[0]);
    puts("history: ok");
    return 0;
}
