#include "check.h"
#include "../src/util/config.h"
#include <stdio.h>

int main(void) {
    config_t c;
    config_defaults(&c);
    CHECK(c.sleep_sec == 300);
    CHECK_STR(c.klipper_socket, "/tmp/uds");
    CHECK_STR(c.moonraker_host, "127.0.0.1");
    CHECK(c.moonraker_port == 7125);
    CHECK_STR(c.backend, "auto");

    config_parse(&c, "# comment\n[screen]\nsleep_sec = 60\n  klipper_socket=/tmp/x\n"
                     "moonraker_port: 8080\nunknown = 1\nmoonraker_host = 10.0.0.2\nbackend = moonraker\n");
    CHECK(c.sleep_sec == 60);
    CHECK_STR(c.klipper_socket, "/tmp/x");
    CHECK_STR(c.backend, "moonraker");
    CHECK(c.moonraker_port == 8080);
    CHECK_STR(c.moonraker_host, "10.0.0.2");

    config_t d;
    config_defaults(&d);
    CHECK(config_load(&d, "/nonexistent/c5screen.cfg") == -1);
    CHECK(d.sleep_sec == 300);

    CHECK(config_save(&c, "/tmp/c5screen-test.cfg") == 0);
    config_defaults(&d);
    CHECK(config_load(&d, "/tmp/c5screen-test.cfg") == 0);
    CHECK(d.sleep_sec == 60 && d.moonraker_port == 8080);
    CHECK_STR(d.klipper_socket, "/tmp/x");
    CHECK_STR(d.backend, "moonraker");
    remove("/tmp/c5screen-test.cfg");
    CHECK_DONE();
}
