#include "serial/serial_session.h"

#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    atomic_bool ready;
} TestSignal;

static void mark_data_ready(void *user_data) {
    TestSignal *signal = user_data;
    atomic_store_explicit(&signal->ready, true, memory_order_release);
}

int main(int argc, char **argv) {
    GPtrArray *ports = sl_serial_list_ports();
    gboolean found_expected = argc < 2;

    for (guint i = 0; i < ports->len; ++i) {
        const char *name = g_ptr_array_index(ports, i);
        puts(name);
        if (argc >= 2 && strcmp(name, argv[1]) == 0) {
            found_expected = TRUE;
        }
    }

    g_ptr_array_unref(ports);
    if (!found_expected) {
        fprintf(stderr, "Expected port was not discovered: %s\n", argv[1]);
        return 1;
    }

    if (argc >= 2) {
        SlSerialSession session;
        SlSerialConfig config = sl_serial_config_default();
        TestSignal signal;
        atomic_init(&signal.ready, false);
        if (sl_serial_session_init(&session, 4096, mark_data_ready, &signal) != 0) {
            fputs("Unable to initialize serial session\n", stderr);
            return 1;
        }
        if (sl_serial_session_open(&session, argv[1], &config) != 0) {
            fprintf(stderr, "Discovered port could not be opened: %s\n", argv[1]);
            sl_serial_session_destroy(&session);
            return 1;
        }
        printf("Opened successfully: %s\n", argv[1]);

        if (argc >= 3) {
            static const uint8_t message[] = "SerialLab PTY test";
            SlSerialSession peer;
            if (sl_serial_session_init(&peer, 4096, NULL, NULL) != 0) {
                fputs("Unable to initialize peer PTY session\n", stderr);
                sl_serial_session_destroy(&session);
                return 1;
            }
            if (sl_serial_session_open(&peer, argv[2], &config) != 0 ||
                sl_serial_session_write(&peer, message, sizeof(message)) < 0) {
                fputs("Unable to open or write to peer PTY\n", stderr);
                sl_serial_session_destroy(&peer);
                sl_serial_session_destroy(&session);
                return 1;
            }

            for (int i = 0; i < 100 &&
                 !atomic_load_explicit(&signal.ready, memory_order_acquire); ++i) {
                g_usleep(10000);
            }
            uint8_t received[64] = {0};
            const size_t count = sl_serial_session_read(&session, received, sizeof(received));
            sl_serial_session_destroy(&peer);
            if (count != sizeof(message) || memcmp(received, message, sizeof(message)) != 0) {
                fputs("PTY data did not cross the socat pair\n", stderr);
                sl_serial_session_destroy(&session);
                return 1;
            }
            puts("Bidirectional PTY path verified");
        }
        sl_serial_session_destroy(&session);
    }
    return 0;
}
