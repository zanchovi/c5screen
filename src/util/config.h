#ifndef CONFIG_H
#define CONFIG_H
typedef struct {
    int  sleep_sec;            /* 0 = never */
    char klipper_socket[108];
    char backend[16];          /* auto | socket | moonraker */
    char moonraker_host[64];
    int  moonraker_port;
} config_t;
void config_defaults(config_t *c);
int  config_parse(config_t *c, const char *text);
int  config_load(config_t *c, const char *path);
int  config_save(const config_t *c, const char *path);
#endif
