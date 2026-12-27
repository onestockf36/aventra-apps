/* A DSI library for the ARM worker under qemu-arm. Unlike fake_dsi.c it reads the callbacks from their real
 * offsets in the client block and sets the stream error at its real offset. During Setup the scripted driver
 * opens the camera; every command the worker sends is appended to $HINDSIGHT_TRACE. */
#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "most/dsi_abi.h"

static uint8_t rd[256], wr[512];
static size_t rd_n, rd_at, wr_n;
static int stopped, known_service, subscribed;

static void *callback(void *app, unsigned offset) { void *f; memcpy(&f, (char *)app + offset, sizeof f); return f; }
static void set_error(void *stream) { const int one = 1; memcpy((char *)stream + DSI_STREAM_ERROR, &one, sizeof one); }
static void wait_ms(long ms) { const struct timespec t = { 0, ms * 1000000L }; nanosleep(&t, NULL); }
static void add(uint32_t v, size_t size) { memcpy(rd + rd_n, &v, size); rd_n += size; }

static void deliver(void *app, uint32_t id)
{
    uint8_t stream[DSI_STREAM_BYTES] = { 0 };
    const uint32_t event[4] = { 0, 0, id, 0 };
    void *f = callback(app, DSI_APP_ON_RESPONSE);
    rd_at = 0;
    if (f) ((void (*)(void *, void *, const void *))f)(app, stream, event);
    rd_n = 0;
}

static void command(void *app, uint8_t fb, uint16_t fkt, const char *data, size_t n)
{
    add(0, 4); add(2, 4); add(0, 4); add(0x0123, 2); add(0x0101, 2);
    add(fb, 1); add(3, 1); add(fkt, 2); add(2, 1); add(0, 4); add((uint32_t)n, 4);
    memcpy(rd + rd_n, data, n);
    rd_n += n;
    deliver(app, 0x80000001u);
}

void DSIInit(void) {}
int DSIClientInit(void *app, const char *ifname, const char *role, int major, int minor)
{
    (void)major; (void)minor;
    known_service = !strcmp(ifname, "DSYSMOSTServer") && !strcmp(role, "MOSTSubSystem");
    memset(app, 0, DSI_APP_BYTES);
    return 0;
}
int DSIClientRun(void *app)
{
    void *f = callback(app, DSI_APP_ON_CONNECTED);
    if (!f) return -1;
    if (!known_service) goto wait;
    ((void (*)(void *))f)(app);
    add(0x50001, 4); add(0x0101, 2);
    deliver(app, 0x80000000u);
    add(1, 4); add(0x0123, 2); add(0xC003, 2);
    deliver(app, 0xC0000001u);
    wait_ms(300);
    if (subscribed) {
        command(app, 0xC0, 0xC05, "\x01\x01", 2);
        command(app, 0xC0, 0xC61, "\x01", 1);
        command(app, 0xC0, 0xC05, "\x01\x05", 2);
    }
wait:
    while (!__atomic_load_n(&stopped, __ATOMIC_ACQUIRE)) wait_ms(5);
    return 0;
}
int DSIClientStop(void *app, int unused) { (void)app; (void)unused; __atomic_store_n(&stopped, 1, __ATOMIC_RELEASE); return 0; }
void DSIClientFree(void *app) { (void)app; }
int DSIClientSendRegister(void *app, const uint32_t *ids, int n, uint32_t session)
{
    (void)app; (void)ids; (void)n; (void)session;
    return 0;
}
int DSIClientSetNotification(void *app, uint32_t attribute) { (void)app; subscribed |= attribute == 0x80000001u; return 0; }
int DSIClientSendRequest(void *app, uint32_t id, uint32_t session, void *stream)
{
    const char *path = getenv("HINDSIGHT_TRACE");
    FILE *f = id == 2 && path ? fopen(path, "a") : NULL;
    size_t i;
    (void)app; (void)session; (void)stream;
    if (f) {
        for (i = 0; i < wr_n; ++i) fprintf(f, "%02x", wr[i]);
        fputc('\n', f);
        fclose(f);
    }
    return 0;
}
uint32_t DSICreateId(void) { static uint32_t id = 100; return id++; }
void DSIOpen(void *stream) { memset(stream, 0, DSI_STREAM_BYTES); wr_n = 0; }
void DSIClose(void *stream) { (void)stream; }
int DSIWrite(void *stream, const void *p, int size, int align)
{
    (void)align;
    if (wr_n + (size_t)size > sizeof wr) { set_error(stream); return -1; }
    memcpy(wr + wr_n, p, (size_t)size);
    wr_n += (size_t)size;
    return 0;
}
int DSIRead(void *stream, void *p, int size, int align)
{
    (void)align;
    if (rd_at + (size_t)size > rd_n) { set_error(stream); return -1; }
    memcpy(p, rd + rd_at, (size_t)size);
    rd_at += (size_t)size;
    return 0;
}
int DSIWriteString2(void *stream, const char **s) { return DSIWrite(stream, *s, (int)strlen(*s), 1); }
