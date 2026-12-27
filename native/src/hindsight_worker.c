/* Hindsight: --mode 1 records the request iDrive sends when the driver opens the factory camera; --mode 0 sends
 * that recorded request again. It never sends anything that was not recorded on this car. The camera module
 * still applies its own conditions, such as the speed limit.
 *
 * The plugin shows whatever is written to stdout, up to 127 characters. */
#define _POSIX_C_SOURCE 200809L
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "camera_request.h"
#include "most/dsi_abi.h"
#include "most/dsi_client.h"

#define TICK_MS 50
#ifndef CONNECT_MS
#define CONNECT_MS 5000
#endif
#define SETTLE_MS 1500
#define STOP_MS 1000
#define SETUP_SECONDS 45
#define EVENTS_MAX 512
#define OTHERS_MAX 512
#define PAIRS_MAX 512

typedef struct {
    unsigned ms, repeats;
    uint32_t flags;
    uint16_t target, source, fkt;
    uint8_t fblock, inst, op, shown;
    unsigned len;
    uint8_t data[CAMERA_DATA_MAX];
} event_t;

typedef struct {
    uint16_t fkt;
    uint8_t fblock, inst, op;
    unsigned ms, count;
} other_t;

static volatile sig_atomic_t stopping;

/* iDrive is shutting the plugin down. Leave through the normal path, which unregisters the MOST client. */
static void on_stop(int sig)
{
    (void)sig;
    stopping = 1;
}

/* Shared with the DSI thread; every access holds g_mu. */
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static struct {
    unsigned ms;
    int connected, have_client, disconnected, exited, recording, refused;
    int n_pairs, n_events, n_others;
    unsigned messages;
    uint16_t pairs[2 * PAIRS_MAX];
    event_t events[EVENTS_MAX];
    other_t others[OTHERS_MAX];
    camera_requests_t captured, sent;
} g;

static void on_connected(void *u)
{
    (void)u;
    pthread_mutex_lock(&g_mu);
    g.connected = 1;
    pthread_mutex_unlock(&g_mu);
}

static void on_disconnected(void *u)
{
    (void)u;
    pthread_mutex_lock(&g_mu);
    g.disconnected = 1;
    pthread_mutex_unlock(&g_mu);
}

static void on_client(void *u, uint32_t client, uint16_t device)
{
    (void)u; (void)client; (void)device;
    pthread_mutex_lock(&g_mu);
    g.have_client = 1;
    pthread_mutex_unlock(&g_mu);
}

static void on_registry(void *u, const uint16_t *pairs, int n)
{
    int i, j;
    (void)u;
    pthread_mutex_lock(&g_mu);
    for (i = 0; i < n; ++i) {
        for (j = 0; j < g.n_pairs; ++j)
            if (!memcmp(&g.pairs[2 * j], &pairs[2 * i], 2 * sizeof pairs[0])) break;
        if (j < g.n_pairs) continue;
        if (g.n_pairs == PAIRS_MAX) break;
        memcpy(&g.pairs[2 * g.n_pairs++], &pairs[2 * i], 2 * sizeof pairs[0]);
    }
    pthread_mutex_unlock(&g_mu);
}

static void keep_event(const dsi_message_t *m)
{
    event_t e;
    memset(&e, 0, sizeof e);
    e.flags = m->flags;
    e.target = m->target;
    e.source = m->source;
    e.fkt = m->fkt;
    e.fblock = m->fblock;
    e.inst = m->inst;
    e.op = m->op;
    e.len = (unsigned)m->n;
    if (m->n <= CAMERA_DATA_MAX) {
        e.shown = 1;
        if (m->n) memcpy(e.data, m->p, m->n);
    }
    if (g.n_events) {
        event_t *last = &g.events[g.n_events - 1];
        e.ms = last->ms;
        e.repeats = last->repeats;
        if (!memcmp(last, &e, sizeof e)) { ++last->repeats; return; }
        e.repeats = 0;
    }
    e.ms = g.ms;
    /* Parking sensor reports arrive all the time. Half of the space stays free for commands. */
    if (g.n_events < (e.op <= 8 ? EVENTS_MAX : EVENTS_MAX / 2)) g.events[g.n_events++] = e;
}

static void keep_other(const dsi_message_t *m)
{
    int i;
    for (i = 0; i < g.n_others; ++i) {
        other_t *o = &g.others[i];
        if (o->fblock == m->fblock && o->inst == m->inst && o->fkt == m->fkt && o->op == m->op) {
            ++o->count;
            return;
        }
    }
    if (g.n_others == OTHERS_MAX) return;
    g.others[i].fblock = m->fblock;
    g.others[i].inst = m->inst;
    g.others[i].fkt = m->fkt;
    g.others[i].op = m->op;
    g.others[i].ms = g.ms;
    g.others[i].count = 1;
    ++g.n_others;
}

static void on_message(void *u, const dsi_message_t *m)
{
    const int transmission_status = m->kind == 2 &&
        ((m->flags >= 4 && m->flags <= 9) || (m->flags >= 0x13 && m->flags <= 0x15));
    int i;
    (void)u;
    pthread_mutex_lock(&g_mu);
    ++g.messages;
    if (camera_payload_logged(m->fblock, m->fkt)) keep_event(m);
    else if (m->op <= 8) keep_other(m);
    if (!transmission_status) {
        if (g.recording)
            camera_record(&g.captured, m->target, m->fblock, m->inst, m->fkt, m->op, m->p, m->n);
        /* Error and ErrorAck replies to what was just sent. */
        if (m->op == 0xF || m->op == 0x9)
            for (i = 0; i < g.sent.n; ++i)
                if (g.sent.item[i].fblock == m->fblock && g.sent.item[i].inst == m->inst &&
                    g.sent.item[i].fkt == m->fkt) g.refused = 1;
    }
    pthread_mutex_unlock(&g_mu);
}

static void *run_client(void *u)
{
    static const dsi_handlers_t handlers = {
        .connected = on_connected, .disconnected = on_disconnected, .most_client = on_client,
        .registry = on_registry, .message = on_message
    };
    (void)u;
    dsi_client_run(&handlers, NULL);
    pthread_mutex_lock(&g_mu);
    g.exited = 1;
    pthread_mutex_unlock(&g_mu);
    return NULL;
}

static void tick(void)
{
    const struct timespec t = { 0, TICK_MS * 1000000L };
    nanosleep(&t, NULL);
    pthread_mutex_lock(&g_mu);
    g.ms += TICK_MS;
    pthread_mutex_unlock(&g_mu);
}

/* The device for each request about to be sent. 0 while the registry lacks one. */
static int find_devices(int *device)
{
    int i;
    for (i = 0; i < g.sent.n; ++i)
        if ((device[i] = camera_device(&g.sent.item[i], g.pairs, g.n_pairs)) < 0) return 0;
    return 1;
}

enum { WAIT_CLIENT, WAIT_DEVICES, WAIT_EXIT, WAIT_TIME };

/* 1 when the condition was met, 0 on timeout or a lost connection. */
static int wait_for(int what, unsigned limit_ms)
{
    unsigned waited;
    for (waited = 0;; waited += TICK_MS) {
        int device[CAMERA_REQUESTS_MAX];
        int ready, lost;
        pthread_mutex_lock(&g_mu);
        ready = what == WAIT_EXIT ? g.exited : what == WAIT_CLIENT ? g.have_client :
                what == WAIT_DEVICES && find_devices(device);
        lost = what != WAIT_EXIT && (stopping || g.disconnected || g.exited);
        pthread_mutex_unlock(&g_mu);
        if (ready) return 1;
        if (lost) return 0;
        if (waited >= limit_ms) return what == WAIT_TIME;
        tick();
    }
}

static int write_file(const char *path, const char *text)
{
    char temporary[128];
    const size_t n = strlen(text);
    FILE *f;
    int ok;
    if (snprintf(temporary, sizeof temporary, "%s.new", path) >= (int)sizeof temporary) return -1;
    f = fopen(temporary, "w");
    if (!f) return -1;
    ok = fwrite(text, 1, n, f) == n;
    if (fclose(f) != 0) ok = 0;
    if (ok && rename(temporary, path) == 0) return 0;
    unlink(temporary);
    return -1;
}

static int read_request(const char *path, camera_requests_t *set)
{
    char text[CAMERA_FILE_MAX];
    size_t n;
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    n = fread(text, 1, sizeof text - 1, f);
    fclose(f);
    text[n] = 0;
    return camera_parse(set, text);
}

/* Best effort: the log explains a failed attempt, and losing it changes nothing else. */
static void write_log(const char *path, const char *mode)
{
    char line[192];
    FILE *f = fopen(path, "w");
    int i;
    unsigned j;
    if (!f) return;
    pthread_mutex_lock(&g_mu);
    snprintf(line, sizeof line,
             "Hindsight %s: connected=%d registered=%d messages=%u devices=%d requests=%d disconnected=%d ended=%d\n",
             mode, g.connected, g.have_client, g.messages, g.n_pairs, g.captured.n + g.sent.n, g.disconnected,
             g.exited);
    fwrite(line, 1, strlen(line), f);
    for (i = 0; i < g.n_pairs; ++i) {
        const unsigned key = g.pairs[2 * i + 1], fblock = key >> 8;
        if (fblock != 0xC0 && fblock != 0xE2 && fblock != 0xD9) continue;
        snprintf(line, sizeof line, "device %04x has %02x.%02x\n", (unsigned)g.pairs[2 * i], fblock, key & 0xFFu);
        fwrite(line, 1, strlen(line), f);
    }
    for (i = 0; i < g.n_events; ++i) {
        const event_t *e = &g.events[i];
        size_t used;
        snprintf(line, sizeof line, "%6u ms %04x>%04x %02x.%02x.%03x op=%x flags=%x len=%u x%u ", e->ms,
                 (unsigned)e->source, (unsigned)e->target, (unsigned)e->fblock, (unsigned)e->inst,
                 (unsigned)e->fkt, (unsigned)e->op, (unsigned)e->flags, e->len, e->repeats + 1);
        used = strlen(line);
        for (j = 0; e->shown && j < e->len; ++j, used += 2)
            snprintf(line + used, sizeof line - used, "%02x", (unsigned)e->data[j]);
        line[used++] = '\n';
        fwrite(line, 1, used, f);
    }
    for (i = 0; i < g.n_others; ++i) {
        const other_t *o = &g.others[i];
        snprintf(line, sizeof line, "other %02x.%02x.%03x op=%x x%u first at %u ms\n", (unsigned)o->fblock,
                 (unsigned)o->inst, (unsigned)o->fkt, (unsigned)o->op, o->count, o->ms);
        fwrite(line, 1, strlen(line), f);
    }
    pthread_mutex_unlock(&g_mu);
    fclose(f);
}

static const char *set_up(const char *path, unsigned seconds)
{
    char text[CAMERA_FILE_MAX];
    camera_requests_t found;
    unsigned messages;
    int whole;
    pthread_mutex_lock(&g_mu);
    g.recording = 1;
    pthread_mutex_unlock(&g_mu);
    whole = wait_for(WAIT_TIME, seconds * 1000u);
    pthread_mutex_lock(&g_mu);
    g.recording = 0;
    found = g.captured;
    messages = g.messages;
    pthread_mutex_unlock(&g_mu);
    if (!whole) return "Lost the car network. Run Setup again.";
    if (!messages) return "Setup heard nothing. Log saved.";
    if (!found.n) return "No camera request seen. Log saved.";
    if (!camera_format(&found, text, sizeof text) || write_file(path, text)) return "Could not save the camera request.";
    return "Camera request saved. Try Open camera.";
}

static const char *open_camera(const camera_requests_t *wanted)
{
    int device[CAMERA_REQUESTS_MAX];
    int i, found, refused;
    pthread_mutex_lock(&g_mu);
    g.sent = *wanted;
    pthread_mutex_unlock(&g_mu);
    wait_for(WAIT_DEVICES, CONNECT_MS);
    pthread_mutex_lock(&g_mu);
    found = find_devices(device);
    pthread_mutex_unlock(&g_mu);
    if (!found) return "Camera control is not available now.";
    for (i = 0; i < wanted->n; ++i) {
        const camera_request_t *r = &wanted->item[i];
        if (dsi_send_to((uint16_t)device[i], r->fblock, r->inst, r->fkt, r->op, r->data, r->len) != 0)
            return "Could not send the camera request.";
    }
    wait_for(WAIT_TIME, SETTLE_MS);
    pthread_mutex_lock(&g_mu);
    refused = g.refused;
    pthread_mutex_unlock(&g_mu);
    return refused ? "The car refused the camera request." : "Camera request sent.";
}

static const char *connection_failure(void)
{
    int connected, ended;
    pthread_mutex_lock(&g_mu);
    connected = g.connected;
    ended = g.disconnected || g.exited;
    pthread_mutex_unlock(&g_mu);
    return ended ? "Could not connect to the car network (3)." :
           connected ? "Could not connect to the car network (2)." : "Could not connect to the car network (1).";
}

/* The returned text is what the driver sees. */
const char *hindsight_run(int setup, unsigned seconds, const char *directory)
{
    char request[96], log[96];
    camera_requests_t wanted;
    pthread_t thread;
    const char *result;
    /* These files, like the plugin, keep the ID from before the app was named Hindsight. */
    if (snprintf(request, sizeof request, "%s/CamDeck.request", directory) >= (int)sizeof request ||
        snprintf(log, sizeof log, "%s/CamDeck%s.log", directory, setup ? "" : "-open") >= (int)sizeof log) return "Storage path is too long.";
    memset(&wanted, 0, sizeof wanted);
    if (!setup && read_request(request, &wanted) != 0) return "Run Setup first.";
    memset(&g, 0, sizeof g);
    stopping = 0;
    signal(SIGTERM, on_stop);
    if (most_dsi_bind() != 0) return "No car network access on this iDrive.";
    dsi_client_set_name("Hindsight");
    if (pthread_create(&thread, NULL, run_client, NULL) != 0) return "Could not start.";
    if (!wait_for(WAIT_CLIENT, CONNECT_MS)) result = connection_failure();
    else result = setup ? set_up(request, seconds) : open_camera(&wanted);
    write_log(log, setup ? "setup" : "open");
    dsi_unregister_client();
    dsi_client_stop();
    /* A stuck library thread is left to _exit in main. */
    if (wait_for(WAIT_EXIT, STOP_MS)) pthread_join(thread, NULL);
    return result;
}

#ifndef HINDSIGHT_TEST
static int number(const char *text, unsigned low, unsigned high, unsigned *value)
{
    char *end;
    const unsigned long v = strtoul(text, &end, 10);
    if (end == text || *end || v < low || v > high) return -1;
    *value = (unsigned)v;
    return 0;
}

int main(int argc, char **argv)
{
    const char *directory = "/var/opt/hmi/data/ID5", *result;
    unsigned mode = 2, seconds = SETUP_SECONDS;
    size_t n, done = 0;
    int i;
    for (i = 1; i + 1 < argc; i += 2) {
        if (!strcmp(argv[i], "--host")) continue;   /* the plugin always passes the gateway */
        if (!strcmp(argv[i], "--dir")) directory = argv[i + 1];
        else if (!strcmp(argv[i], "--mode")) { if (number(argv[i + 1], 0, 1, &mode)) return 2; }
        else if (!strcmp(argv[i], "--seconds")) { if (number(argv[i + 1], 1, 120, &seconds)) return 2; }
        else return 2;
    }
    if (i != argc || mode > 1) return 2;
    alarm(seconds + 20u);   /* a blocked library call cannot leave the worker behind */
    result = hindsight_run((int)mode, seconds, directory);
    n = strlen(result);
    while (done < n) {
        const ssize_t w = write(1, result + done, n - done);
        if (w <= 0) break;
        done += (size_t)w;
    }
    _exit(done == n ? 0 : 1);
}
#endif
