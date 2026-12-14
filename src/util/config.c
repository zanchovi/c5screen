#include "config.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void config_defaults(config_t *c) {
    c->sleep_sec = 300;
    snprintf(c->klipper_socket, sizeof c->klipper_socket, "%s", "/tmp/uds");
    snprintf(c->backend, sizeof c->backend, "%s", "auto");
    snprintf(c->moonraker_host, sizeof c->moonraker_host, "%s", "127.0.0.1");
    c->moonraker_port = 7125;
}

static char *trim(char *s) {
    while (isspace((unsigned char)*s)) s++;
    char *e = s + strlen(s);
    while (e > s && isspace((unsigned char)e[-1])) *--e = 0;
    return s;
}

int config_parse(config_t *c, const char *text) {
    char *copy = strdup(text), *save = NULL;
    if (!copy) return 0;
    for (char *line = strtok_r(copy, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        char *l = trim(line);
        if (!*l || *l == '#' || *l == ';' || *l == '[') continue;
        char *sep = strpbrk(l, "=:");
        if (!sep) continue;
        *sep = 0;
        char *k = trim(l), *v = trim(sep + 1);
        if (!strcmp(k, "sleep_sec")) c->sleep_sec = atoi(v);
        else if (!strcmp(k, "klipper_socket")) snprintf(c->klipper_socket, sizeof c->klipper_socket, "%s", v);
        else if (!strcmp(k, "backend")) snprintf(c->backend, sizeof c->backend, "%s", v);
        else if (!strcmp(k, "moonraker_host")) snprintf(c->moonraker_host, sizeof c->moonraker_host, "%s", v);
        else if (!strcmp(k, "moonraker_port")) c->moonraker_port = atoi(v);
    }
    free(copy);
    return 0;
}

int config_load(config_t *c, const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    char text[4096];
    size_t n = fread(text, 1, sizeof text - 1, f);
    fclose(f);
    text[n] = 0;
    return config_parse(c, text);
}

int config_save(const config_t *c, const char *path) {
    char tmp[512];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "w");
    if (!f) return -1;
    fprintf(f, "[screen]\nsleep_sec = %d\nklipper_socket = %s\nbackend = %s\nmoonraker_host = %s\nmoonraker_port = %d\n",
            c->sleep_sec, c->klipper_socket, c->backend, c->moonraker_host, c->moonraker_port);
    if (fclose(f) != 0) return -1;
    return rename(tmp, path) == 0 ? 0 : -1;
}
