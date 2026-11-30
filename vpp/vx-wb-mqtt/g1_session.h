// SPDX-License-Identifier: GPL-3.0-only
#ifndef VX_WB_G1_SESSION_H
#define VX_WB_G1_SESSION_H

#include "input_image.h"
#include "output_image.h"
#include <stdatomic.h>

#define VX_G1_QUEUE_SIZE 4u
#define VX_G1_PACKET_MAX 65536u

typedef struct {
    vx_wb_input_image_t image;
    uint64_t produced_ms;
    uint64_t frame;
} vx_g1_input_t;

typedef struct {
    vx_wb_output_snapshot_t image;
    uint64_t produced_ms;
} vx_g1_output_t;

typedef struct {
    plugin_runtime_args_t args;
    pthread_t thread;
    bool thread_started;
    atomic_bool stopping, accepted, fault;
    atomic_uint input_write, input_read, output_write, output_read;
    vx_g1_input_t inputs[VX_G1_QUEUE_SIZE];
    vx_g1_output_t outputs[VX_G1_QUEUE_SIZE];
    vx_g1_input_t active; /* scan thread only */
    bool have_active;
    char path[108], boot[37], session[37];
    pid_t supervisor_pid;
    uint32_t epoch;
    uint64_t last_rx_seq, next_tx_seq, last_frame;
    uint64_t last_input_ms; /* worker only */
} vx_g1_session_t;

/* No env = inert STOP. A partial/invalid configuration fails init. */
int vx_g1_session_init(vx_g1_session_t *session, const plugin_runtime_args_t *args);
void vx_g1_session_cleanup(vx_g1_session_t *session);
bool vx_g1_session_ready(vx_g1_session_t *session);
int vx_g1_session_input(vx_g1_session_t *session, plugin_input_batch_sink_t reserve, void *context);
int vx_g1_session_output(vx_g1_session_t *session, vx_wb_output_image_t *image);
void vx_g1_session_fault(vx_g1_session_t *session);

#endif
