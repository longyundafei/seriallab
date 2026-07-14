#ifndef SERIALLAB_SERIAL_SESSION_H
#define SERIALLAB_SERIAL_SESSION_H

#include "core/ring_buffer.h"

#include <glib.h>
#include <libserialport.h>
#include <stdbool.h>
#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>

typedef void (*SlDataReadyCallback)(void *user_data);

typedef enum {
    SL_PARITY_NONE,
    SL_PARITY_EVEN,
    SL_PARITY_ODD
} SlParity;

typedef enum {
    SL_FLOW_CONTROL_NONE,
    SL_FLOW_CONTROL_RTS_CTS,
    SL_FLOW_CONTROL_XON_XOFF
} SlFlowControl;

typedef struct {
    int baud_rate;
    int data_bits;
    SlParity parity;
    int stop_bits;
    SlFlowControl flow_control;
} SlSerialConfig;

typedef struct {
    struct sp_port *port;
    int native_fd;
    bool use_native_fd;
    GThread *reader_thread;
    SlRingBuffer receive_buffer;
    atomic_bool stop_requested;
    atomic_bool notification_pending;
    SlDataReadyCallback data_ready;
    void *user_data;
} SlSerialSession;

GPtrArray *sl_serial_list_ports(void);
SlSerialConfig sl_serial_config_default(void);
int sl_serial_session_init(SlSerialSession *session,
                           size_t receive_capacity,
                           SlDataReadyCallback callback,
                           void *user_data);
void sl_serial_session_destroy(SlSerialSession *session);
int sl_serial_session_open(SlSerialSession *session,
                           const char *port_name,
                           const SlSerialConfig *config);
void sl_serial_session_close(SlSerialSession *session);
int sl_serial_session_write(SlSerialSession *session, const uint8_t *data, size_t length);
size_t sl_serial_session_read(SlSerialSession *session, uint8_t *output, size_t length);
void sl_serial_session_ack_notification(SlSerialSession *session);
gboolean sl_serial_session_is_open(const SlSerialSession *session);

#endif
