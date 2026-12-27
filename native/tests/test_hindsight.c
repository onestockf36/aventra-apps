/* Hindsight's record and replay against the fake DSI library. */
#define _POSIX_C_SOURCE 200809L
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "camera_request.h"
#include "fake_dsi.h"
#include "most/dsi_abi.h"

const char *hindsight_run(int setup, unsigned seconds, const char *directory);

enum { ANSWERS, SILENT, NOT_REGISTERED, ENDS };
static int failed, bind_ok = 1, refuse, parking_device = 0x0123, server = ANSWERS;
static void (*script)(void);
static char dir[] = "/tmp/hindsight-test-XXXXXX";

int most_fake_bind(void) { return bind_ok ? 0 : -1; }

#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __func__, __LINE__, #c); failed = 1; } } while (0)

static size_t put(uint8_t *b, size_t at, uint32_t v, int size) { memcpy(b + at, &v, (size_t)size); return at + (size_t)size; }

static void message(uint32_t flags, uint8_t fb, uint8_t inst, uint16_t fkt, uint8_t op, const void *p, size_t len)
{
    uint8_t b[256];
    size_t n = put(b, 0, 0, 4);
    n = put(b, n, 2, 4);
    n = put(b, n, flags, 4);
    n = put(b, n, (uint32_t)parking_device, 2);
    n = put(b, n, 0x0101, 2);
    b[n++] = fb;
    b[n++] = inst;
    n = put(b, n, fkt, 2);
    b[n++] = op;
    n = put(b, n, 0, 4);
    n = put(b, n, (uint32_t)len, 4);
    memcpy(b + n, p, len);
    fake_dsi_deliver(0, 0x80000001u, b, n + len);
}

/* The server passes on messages between other clients and modules only after a subscription. */
static void overheard(uint32_t flags, uint8_t fb, uint8_t inst, uint16_t fkt, uint8_t op, const void *p, size_t len)
{
    int i;
    for (i = 0; i < fake_nnotify; ++i)
        if (fake_notify[i] == 0x80000001u) { message(flags, fb, inst, fkt, op, p, len); return; }
}

static void pause_ms(long ms)
{
    const struct timespec t = { 0, ms * 1000000L };
    nanosleep(&t, NULL);
}

static void car(void *app)
{
    uint8_t b[64];
    size_t n;
    int answered = 0;
    (void)app;
    if (server == ENDS) return;
    if (server == SILENT || strcmp(fake_role, "MOSTSubSystem")) goto wait;   /* no other service answers here */
    fake_dsi_connect();
    if (server == NOT_REGISTERED) goto wait;
    n = put(b, put(b, 0, 0x50001, 4), 0x0101, 2);
    fake_dsi_deliver(0, 0x80000000u, b, n);
    /* The registry arrives in pieces, after the client is up. */
    pause_ms(100);
    n = put(b, 0, 2, 4);
    n = put(b, put(b, n, 0x0222, 2), 0x06F0, 2);
    n = put(b, put(b, n, (uint32_t)parking_device, 2), 0xC003, 2);
    fake_dsi_deliver(0, 0xC0000001u, b, n);
    pause_ms(100);
    n = put(b, put(b, put(b, 0, 1, 4), 0x0444, 2), 0xE202, 2);
    fake_dsi_deliver(0, 0xC0000001u, b, n);
    if (script) script();
wait:
    while (!__atomic_load_n(&fake_stop_calls, __ATOMIC_ACQUIRE)) {
        if (refuse && !answered && fake_dsi_req_count(0x02)) {
            message(0, 0xC0, 3, 0xC05, 0xF, "\x06", 1);
            answered = 1;
        }
        pause_ms(2);
    }
}

static const char *run(int setup, void (*s)(void))
{
    const char *r;
    fake_dsi_reset();
    fake_dsi_set_run_hook(car);
    script = s;
    r = hindsight_run(setup, 1, dir);
    CHECK(!bind_ok || !fake_client_inits || fake_free_calls == 1);
    return r;
}

static char *slurp(const char *name)
{
    static char text[8192];
    char path[128];
    size_t n = 0;
    FILE *f;
    snprintf(path, sizeof path, "%s/%s", dir, name);
    f = fopen(path, "r");
    if (f) { n = fread(text, 1, sizeof text - 1, f); fclose(f); }
    text[n] = 0;
    return text;
}

static void store(const char *text)
{
    char path[128];
    FILE *f;
    snprintf(path, sizeof path, "%s/CamDeck.request", dir);
    f = fopen(path, "w");
    fputs(text, f);
    fclose(f);
}

static void unlink_request(void)
{
    char path[128];
    snprintf(path, sizeof path, "%s/CamDeck.request", dir);
    unlink(path);
}

/* What a driver's Setup looks like: the parking screen, then the camera icon, among unrelated traffic. */
static void driver_opens_camera(void)
{
    overheard(0, 0x05, 0, 0x621, 0xC, "\x00\x10", 2);
    overheard(0, 0xC0, 3, 0xC05, 2, "\x01\x01", 2);      /* sensors only */
    overheard(0, 0xC0, 3, 0xC05, 2, "\x01\x05", 2);      /* camera */
    overheard(0, 0xC0, 3, 0xC05, 0xC, "\x01\x05", 2);    /* the module's status is not a request */
    overheard(0, 0xC0, 3, 0xC05, 1, "", 0);              /* Get */
    overheard(0, 0xC0, 3, 0xC61, 0, "\x01", 1);          /* self-parking activation */
    overheard(0, 0xC0, 3, 0xD19, 0, "\xAB\xCD\xEF", 3);  /* wireless charging key */
    overheard(5, 0xC0, 3, 0xC05, 2, "\x09\x09", 2);      /* transmission status record */
    overheard(0, 0xE2, 2, 0x674, 0, "\x02", 1);
    overheard(0, 0xE2, 0, 0x6A0, 0, "\x03", 1);          /* night vision, where 6A0 is not a camera view */
    overheard(0, 0xC0, 8, 0xC23, 0, "\x04", 1);          /* Active Sound */
}

/* The other known numbering. Side and top view differ only by instance. */
static void other_firmware_opens_camera(void)
{
    overheard(0, 0xC0, 3, 0xC23, 0, "\x05", 1);
    overheard(0, 0xE2, 2, 0x6A0, 0, "\x01", 1);
    overheard(0, 0xE2, 0, 0x6A0, 0, "\x03", 1);
    overheard(0, 0xE2, 6, 0xC18, 0, "\x02", 1);
    overheard(0, 0xE2, 5, 0xC18, 0, "\x03", 1);
}

static void sensors_then_camera(void)
{
    int i;
    for (i = 0; i < 1200; ++i) overheard(0, 0xC0, 3, 0xC06, 0xC, i & 1 ? "\x01" : "\x02", 1);
    overheard(0, 0xC0, 3, 0xC05, 2, "\x01\x05", 2);
}

static void stopped_by_idrive(void) { raise(SIGTERM); }

static void parking_only_commands(void)
{
    overheard(0, 0xC0, 3, 0xC61, 0, "\x01", 1);
    overheard(0, 0xC0, 3, 0xC34, 0, "\x01", 1);
}

static void test_setup_then_open(void)
{
    int i, n = 0;
    const fake_req_t *first = NULL, *second = NULL;
    CHECK(!strcmp(run(0, NULL), "Run Setup first."));
    CHECK(fake_client_inits == 0);

    CHECK(!strcmp(run(1, driver_opens_camera), "Camera request saved. Try Open camera."));
    CHECK(fake_dsi_req_count(0x02) == 0);              /* Setup only listens */
    CHECK(!strcmp(slurp("CamDeck.request"), "camdeck1\n0123 c0 03 c05 2 0105\n0123 e2 02 674 0 02\nend\n"));
    CHECK(strstr(slurp("CamDeck.log"), "c0.03.c05 op=2 flags=0 len=2 x1 0105"));
    CHECK(strstr(slurp("CamDeck.log"), "other c0.03.d19 op=0 x1"));
    CHECK(!strstr(slurp("CamDeck.log"), "abcdef"));

    CHECK(!strcmp(run(0, NULL), "Camera request sent."));
    for (i = 0; i < fake_nreq; ++i)
        if (fake_req[i].id == 0x02) { if (!n++) first = &fake_req[i]; else second = &fake_req[i]; }
    CHECK(n == 2);
    if (n == 2) {
        uint16_t v;
        memcpy(&v, first->w[4].bytes, 2);  CHECK(v == 0x0123);
        CHECK(first->w[6].bytes[0] == 0xC0 && first->w[7].bytes[0] == 3);
        memcpy(&v, first->w[8].bytes, 2);  CHECK(v == 0xC05);
        CHECK(first->w[9].bytes[0] == 2);
        CHECK(first->w[12].size == 2 && !memcmp(first->w[12].bytes, "\x01\x05", 2));
        /* The recorded device no longer provides the camera block; the registry's current one is used. */
        memcpy(&v, second->w[4].bytes, 2); CHECK(v == 0x0444);
    }
}

static void test_open_keeps_setup_log(void)
{
    CHECK(!strncmp(slurp("CamDeck.log"), "Hindsight setup:", 16));
    CHECK(!strncmp(slurp("CamDeck-open.log"), "Hindsight open:", 15));
}

static void test_open_failures(void)
{
    refuse = 1;
    CHECK(!strcmp(run(0, NULL), "The car refused the camera request."));
    refuse = 0;

    parking_device = 0x0999;                           /* a new address after a restart is followed */
    CHECK(!strcmp(run(0, NULL), "Camera request sent."));
    parking_device = 0x0123;

    store("camdeck1\n0123 e2 06 690 0 01\nend\n");          /* no such module in this car */
    CHECK(!strcmp(run(0, NULL), "Camera control is not available now."));
    CHECK(fake_dsi_req_count(0x02) == 0);
}

static void test_setup_without_request(void)
{
    store("camdeck1\n0123 c0 03 c05 2 0105\nend\n");
    CHECK(!strcmp(run(1, parking_only_commands), "No camera request seen. Log saved."));
    CHECK(!strcmp(slurp("CamDeck.request"), "camdeck1\n0123 c0 03 c05 2 0105\nend\n"));   /* the old one stays */
    CHECK(!strcmp(run(1, NULL), "Setup heard nothing. Log saved."));
    CHECK(!strcmp(run(1, fake_dsi_disconnect), "Lost the car network. Run Setup again."));
}

static void test_other_firmware(void)
{
    CHECK(!strcmp(run(1, other_firmware_opens_camera), "Camera request saved. Try Open camera."));
    CHECK(!strcmp(slurp("CamDeck.request"), "camdeck1\n0123 c0 03 c23 0 05\n0123 e2 02 6a0 0 01\n"
                                            "0123 e2 06 c18 0 02\n0123 e2 05 c18 0 03\nend\n"));
}

static void test_sensor_reports_leave_room(void)
{
    static char log[65536];
    char path[128];
    size_t n = 0;
    FILE *f;
    CHECK(!strcmp(run(1, sensors_then_camera), "Camera request saved. Try Open camera."));
    snprintf(path, sizeof path, "%s/CamDeck.log", dir);
    f = fopen(path, "r");
    if (f) { n = fread(log, 1, sizeof log - 1, f); fclose(f); }
    log[n] = 0;
    CHECK(strstr(log, "c0.03.c05 op=2 flags=0 len=2 x1 0105"));
}

static void test_stop_signal_unregisters(void)
{
    unlink_request();
    run(1, stopped_by_idrive);
    CHECK(fake_dsi_req_count(0x10) == 1);
    CHECK(!*slurp("CamDeck.request"));
}

static void test_rejected_files(void)
{
    static const char *const bad[] = {
        "", "camdeck1\nend\n", "camdeck1\n0123 c0 03 c05 2 0105\n",
        "camdeck1\n0123 c0 03 c61 0 01\nend\n",        /* self-parking */
        "camdeck1\n0123 06 f0 050 0 01\nend\n",        /* diagnostics */
        "camdeck1\n0123 c0 08 c23 0 01\nend\n",        /* Active Sound */
        "camdeck1\n0123 e2 00 6a0 0 01\nend\n",        /* night vision */
        "camdeck1\n0123 c0 03 c05 c 01\nend\n",        /* a status, not a command */
        "camdeck1\n0123 c0 03 c05 2 010\nend\n", "camdeck1\n0123 c0 03 c05 2 01zz\nend\n",
        "camdeck1\n0123 c0 03 c05 2 01\n0123 c0 03 c05 2 02\nend\n"
    };
    unsigned i;
    for (i = 0; i < sizeof bad / sizeof bad[0]; ++i) {
        store(bad[i]);
        CHECK(!strcmp(run(0, NULL), "Run Setup first."));
    }
}

/* The number tells a reader of the screen which step failed. */
static void test_connection_failures(void)
{
    store("camdeck1\n0123 c0 03 c05 2 0105\nend\n");
    server = SILENT;
    CHECK(!strcmp(run(1, NULL), "Could not connect to the car network (1)."));
    server = NOT_REGISTERED;
    CHECK(!strcmp(run(0, NULL), "Could not connect to the car network (2)."));
    CHECK(strstr(slurp("CamDeck-open.log"), "connected=1 registered=0"));
    server = ENDS;
    CHECK(!strcmp(run(1, NULL), "Could not connect to the car network (3)."));
    server = ANSWERS;
}

int main(void)
{
    char path[128];
    if (!mkdtemp(dir)) return 1;
    store("camdeck1\n0123 c0 03 c05 2 0105\nend\n");
    bind_ok = 0;                                       /* first: a successful binding is kept */
    CHECK(!strcmp(run(0, NULL), "No car network access on this iDrive."));
    bind_ok = 1;
    unlink_request();
    test_setup_then_open();
    test_open_keeps_setup_log();
    test_open_failures();
    test_setup_without_request();
    test_other_firmware();
    test_sensor_reports_leave_room();
    test_stop_signal_unregisters();
    test_rejected_files();
    test_connection_failures();
    unlink_request();
    snprintf(path, sizeof path, "%s/CamDeck.log", dir); unlink(path);
    snprintf(path, sizeof path, "%s/CamDeck-open.log", dir); unlink(path);
    if (rmdir(dir)) { puts("FAIL leftover files"); failed = 1; }
    if (!failed) puts("PASS Hindsight");
    return failed;
}
