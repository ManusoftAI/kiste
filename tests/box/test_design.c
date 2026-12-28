// Designs: the ones built in, and texts as they may be on a microSD (docs/designs.md)
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../../box/firmware/components/box_ui/ui_theme.c"

static bool rejects(const char *json, const char *why)
{
    const char *w = ui_theme_add(json);
    if (!w || !strstr(w, why)) printf("%s: %s, expected %s\n", json, w ? w : "taken", why);
    return w && strstr(w, why);
}

int main(int argc, char **argv)
{
    assert(ui_theme() == ui_theme_at(0) && strcmp(ui_theme()->id, "sunset") == 0);
    int n = 0;
    for (const ui_theme_t *t; (t = ui_theme_at(n)); n++) {
        assert(t->fg != t->bg && t->dim != t->bg && t->ink != t->accent && t->ring[0] != t->ring[1]);
        assert(t->ring[0] != t->bad && t->ring[1] != t->bad && t->palette[3] && t->listen[UI_SHADES - 1] && t->speak[UI_SHADES - 1]);
        for (int i = 0; i < 6; i++) assert(t->font[i]);
    }
    const int built_in = n;
    assert(n == 5 && !ui_theme_at(-1));

    // the examples in docs/designs
    for (int i = 1; i < argc; i++) {
        static char text[8192];
        FILE *f = fopen(argv[i], "rb");
        text[fread(text, 1, sizeof(text) - 1, f)] = 0;
        fclose(f);
        const char *w = ui_theme_add(text);
        if (w) printf("%s: %s\n", argv[i], w);
        assert(!w);
    }
    n += argc - 1;

    assert(!ui_theme_add("{\"id\":\"a\",\"base\":\"terminal\",\"fg\":\"#010203\",\"listen\":[\"#0000aa\",\"#0000BB\"],\"font\":\"round\",\"border\":0}"));
    ui_theme_use("a");
    assert(ui_theme() == ui_theme_at(n) && ui_theme()->fg == 0x010203 && !ui_theme()->border && !ui_theme()->look[0][0]);
    assert(ui_theme()->listen[0] == 0xAA && ui_theme()->listen[2] == 0xAA && ui_theme()->listen[4] == 0xBB);
    assert(ui_theme()->bg == find("terminal")->bg && strcmp(ui_theme()->name, "a") == 0 && ui_font(24) == &ui_font_24);
    ui_theme_use("gone");   // the card is not there
    assert(ui_theme() == ui_theme_at(0));

    assert(rejects("", "JSON") && rejects("[1]", "JSON") && rejects("{\"id\":", "JSON"));
    assert(rejects("{}", "id") && rejects("{\"id\":5}", "id") && rejects("{\"id\":\"123456789012345678901234\"}", "id"));
    assert(rejects("{\"id\":\"sunset\"}", "already") && rejects("{\"id\":\"a\"}", "already"));
    assert(rejects("{\"id\":\"b\",\"base\":\"none\"}", "base") && rejects("{\"id\":\"b\",\"base\":1}", "base"));
    assert(rejects("{\"id\":\"b\",\"name\":7}", "name"));
    const char *const bad[] = {"\"fg\":\"red\"", "\"fg\":\"#12345\"", "\"fg\":\"#12345g\"", "\"fg\":\"#+12345\"", "\"fg\":1", "\"ring\":\"#111111\"", "\"ring\":[]",
                               "\"ring\":[\"#111111\",\"#111111\",\"#111111\"]", "\"ring\":[3]", "\"border\":9", "\"border\":-1", "\"round\":1", "\"wave\":\"x\"",
                               "\"home\":0", "\"colour\":\"#111111\""};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        char json[128], key[16];
        snprintf(json, sizeof(json), "{\"id\":\"b\",%s}", bad[i]);
        snprintf(key, sizeof(key), "%.*s", (int)(strchr(bad[i] + 1, '"') - bad[i] + 1), bad[i]);
        assert(rejects(json, key));
    }
    assert(!ui_theme_at(n + 1));   // nothing half done is left over
    for (int i = 0; n + 1 + i < built_in + MAX_OWN; i++) {
        char json[32];
        snprintf(json, sizeof(json), "{\"id\":\"x%d\"}", i);
        assert(!ui_theme_add(json));
    }
    assert(rejects("{\"id\":\"y\"}", "too many"));
    puts("Designs: ok");
    return 0;
}
