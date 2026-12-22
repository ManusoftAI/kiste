// The real C code behind the setup page as a program: one request per line in, one answer out (see server.py)
#define main config_tests
#include "../box/test_config.c"
#undef main

int main(void)
{
    factory();
    cfg_net_forget("alexiphone");
    cfg_server_remove(0);
    reboot();
    char *line = NULL;
    size_t cap = 0;
    while (getline(&line, &cap, stdin) > 0) {
        cJSON *in = cJSON_Parse(line), *out = NULL;
        const char *op = cJSON_GetStringValue(cJSON_GetObjectItem(in, "op")), *err = NULL;
        char url[128], token[129];
        if (!op) err = "request";
        else if (strcmp(op, "state") == 0) out = setup_state();
        else if (strcmp(op, "finish") == 0) err = NULL;
        else if (strcmp(op, "server_test") == 0) {   // the box asks the server; here one token is right
            err = setup_server_from(in, url, 81, token, sizeof(token));
            if (!err && strcmp(token, "richtig") != 0) err = "refused";
        } else err = setup_change(in);
        if (!out) out = cJSON_CreateObject();
        if (err) cJSON_AddStringToObject(out, "error", err);
        char *text = cJSON_PrintUnformatted(out);
        puts(text);
        fflush(stdout);
        free(text);
        cJSON_Delete(in);
        cJSON_Delete(out);
    }
    return 0;
}
