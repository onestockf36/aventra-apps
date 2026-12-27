#include "camera_request.h"
#include <stdio.h>
#include <string.h>

static const char kHeader[] = "camdeck1\n";
static const char kFooter[] = "end\n";

/* Function numbers move between firmware versions, and other modules reuse them: E2.00.6A0 is night vision
 * and C0.08.C23 is Active Sound. The instance tells the modules apart. */
static const struct { uint8_t fblock, inst; uint16_t fkt; } kViews[] = {
    { 0xC0, 3, 0xC05 }, { 0xC0, 3, 0xC23 },     /* ParkingFunctionsRequest */
    { 0xE2, 2, 0x674 }, { 0xE2, 2, 0x6A0 },     /* RearViewControl */
    { 0xE2, 5, 0x6A0 }, { 0xE2, 5, 0xC18 },     /* TopViewControl */
    { 0xE2, 6, 0x690 }, { 0xE2, 6, 0xC18 }      /* SideViewControl */
};

int camera_replayable(uint8_t fblock, uint8_t inst, uint16_t fkt, uint8_t op)
{
    unsigned i;
    /* Set, SetGet or Start, StartResultAck, StartAck. Get and Abort never open a view. */
    if (op != 0 && op != 2 && op != 6 && op != 8) return 0;
    for (i = 0; i < sizeof kViews / sizeof kViews[0]; ++i)
        if (kViews[i].fblock == fblock && kViews[i].inst == inst && kViews[i].fkt == fkt) return 1;
    return 0;
}

int camera_payload_logged(uint8_t fblock, uint16_t fkt)
{
    if (fblock == 0xC0)
        return fkt == 0xC05 || fkt == 0xC06 || fkt == 0xC22 || fkt == 0xC23 || fkt == 0xC27 || fkt == 0xC60;
    return (fblock == 0xE2 || fblock == 0xD9) && fkt > 2;
}

int camera_record(camera_requests_t *set, uint16_t target, uint8_t fblock, uint8_t inst, uint16_t fkt,
                  uint8_t op, const uint8_t *data, size_t n)
{
    camera_request_t *r;
    int i;
    if (!camera_replayable(fblock, inst, fkt, op) || n > CAMERA_DATA_MAX) return 0;
    for (i = 0; i < set->n; ++i)
        if (set->item[i].fblock == fblock && set->item[i].inst == inst && set->item[i].fkt == fkt) {
            memmove(&set->item[i], &set->item[i + 1], (size_t)(set->n - i - 1) * sizeof set->item[0]);
            --set->n;
            break;
        }
    if (set->n == CAMERA_REQUESTS_MAX) return 0;
    r = &set->item[set->n++];
    memset(r, 0, sizeof *r);
    r->target = target;
    r->fblock = fblock;
    r->inst = inst;
    r->fkt = fkt;
    r->op = op;
    r->len = (uint8_t)n;
    if (n) memcpy(r->data, data, n);
    return 1;
}

static int put(char *out, size_t cap, size_t *used, const char *text)
{
    size_t n = strlen(text);
    if (*used + n >= cap) return -1;
    memcpy(out + *used, text, n + 1);
    *used += n;
    return 0;
}

size_t camera_format(const camera_requests_t *set, char *out, size_t cap)
{
    char part[32];
    size_t used = 0;
    int i, j;
    if (put(out, cap, &used, kHeader)) return 0;
    for (i = 0; i < set->n; ++i) {
        const camera_request_t *r = &set->item[i];
        snprintf(part, sizeof part, "%04x %02x %02x %03x %x ", (unsigned)r->target, (unsigned)r->fblock,
                 (unsigned)r->inst, (unsigned)r->fkt, (unsigned)r->op);
        if (put(out, cap, &used, part)) return 0;
        for (j = 0; j < r->len; ++j) {
            snprintf(part, sizeof part, "%02x", (unsigned)r->data[j]);
            if (put(out, cap, &used, part)) return 0;
        }
        if (put(out, cap, &used, "\n")) return 0;
    }
    return put(out, cap, &used, kFooter) ? 0 : used;
}

static int nibble(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

static int hex(const char **p, int digits, char end, unsigned *value)
{
    *value = 0;
    while (digits--) {
        int v = nibble(**p);
        if (v < 0) return -1;
        *value = *value << 4 | (unsigned)v;
        ++*p;
    }
    if (**p != end) return -1;
    ++*p;
    return 0;
}

int camera_parse(camera_requests_t *set, const char *p)
{
    set->n = 0;
    if (strncmp(p, kHeader, sizeof kHeader - 1)) return -1;
    p += sizeof kHeader - 1;
    while (strcmp(p, kFooter)) {
        unsigned target, fblock, inst, fkt, op;
        uint8_t data[CAMERA_DATA_MAX];
        size_t n = 0;
        int before = set->n;
        if (hex(&p, 4, ' ', &target) || hex(&p, 2, ' ', &fblock) || hex(&p, 2, ' ', &inst) ||
            hex(&p, 3, ' ', &fkt) || hex(&p, 1, ' ', &op)) return -1;
        while (*p != '\n') {
            int hi = nibble(p[0]), lo = hi < 0 ? -1 : nibble(p[1]);
            if (lo < 0 || n == sizeof data) return -1;
            data[n++] = (uint8_t)(hi << 4 | lo);
            p += 2;
        }
        ++p;
        /* The allowlist applies to the file too, so an edited file cannot send anything else. */
        if (!camera_record(set, (uint16_t)target, (uint8_t)fblock, (uint8_t)inst, (uint16_t)fkt, (uint8_t)op,
                           data, n) || set->n != before + 1) return -1;
    }
    return set->n ? 0 : -1;
}

int camera_device(const camera_request_t *r, const uint16_t *pairs, int n_pairs)
{
    const uint16_t key = (uint16_t)(r->fblock << 8 | r->inst);
    int i, found = -1;
    for (i = 0; i < n_pairs; ++i) {
        if (pairs[2 * i + 1] != key) continue;
        if (pairs[2 * i] == r->target) return r->target;
        if (found < 0) found = pairs[2 * i];
    }
    return found;
}
