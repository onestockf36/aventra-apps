/* Records the request iDrive sends when the driver opens a factory camera view, and stores it for replay. */
#ifndef CAMERA_REQUEST_H
#define CAMERA_REQUEST_H

#include <stddef.h>
#include <stdint.h>

#define CAMERA_DATA_MAX 32
#define CAMERA_REQUESTS_MAX 8
#define CAMERA_FILE_MAX 704

typedef struct {
    uint16_t target, fkt;
    uint8_t fblock, inst, op;
    uint8_t len;
    uint8_t data[CAMERA_DATA_MAX];
} camera_request_t;

/* The last request seen for each function, oldest first. */
typedef struct {
    int n;
    camera_request_t item[CAMERA_REQUESTS_MAX];
} camera_requests_t;

/* Only the parking-view and camera-view selectors, and only commands. Self-parking functions
 * (ParkingSystemActivation and similar) share FBlock 0xC0 and must never be accepted here. */
int camera_replayable(uint8_t fblock, uint8_t inst, uint16_t fkt, uint8_t op);
/* Payloads that may go in the diagnostic log. Other functions are logged by number only. */
int camera_payload_logged(uint8_t fblock, uint16_t fkt);

/* 1 when stored, 0 when the message is not a replayable request. */
int camera_record(camera_requests_t *set, uint16_t target, uint8_t fblock, uint8_t inst, uint16_t fkt,
                  uint8_t op, const uint8_t *data, size_t n);

size_t camera_format(const camera_requests_t *set, char *out, size_t cap);   /* 0 when it does not fit */
int camera_parse(camera_requests_t *set, const char *text);                  /* 0 when valid */

/* The device to address, from the registry's (device, FBlock << 8 | instance) pairs. The recorded device
 * wins while it still provides the function block. -1 when no device does. */
int camera_device(const camera_request_t *r, const uint16_t *pairs, int n_pairs);

#endif
