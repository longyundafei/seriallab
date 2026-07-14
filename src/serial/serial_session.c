#include "serial/serial_session.h"

#include <string.h>

#ifndef _WIN32
#include <errno.h>
#include <fcntl.h>
#include <glob.h>
#include <poll.h>
#include <termios.h>
#include <unistd.h>
#endif

SlSerialConfig sl_serial_config_default(void) {
    return (SlSerialConfig) {
        .baud_rate = 115200,
        .data_bits = 8,
        .parity = SL_PARITY_NONE,
        .stop_bits = 1,
        .flow_control = SL_FLOW_CONTROL_NONE
    };
}

static gboolean serial_config_is_valid(const SlSerialConfig *config) {
    return config != NULL && config->baud_rate > 0 &&
           config->data_bits >= 5 && config->data_bits <= 8 &&
           config->parity >= SL_PARITY_NONE && config->parity <= SL_PARITY_ODD &&
           (config->stop_bits == 1 || config->stop_bits == 2) &&
           config->flow_control >= SL_FLOW_CONTROL_NONE &&
           config->flow_control <= SL_FLOW_CONTROL_XON_XOFF;
}

static void add_port(GPtrArray *ports, GHashTable *seen, const char *name) {
    if (name == NULL || *name == '\0' || g_hash_table_contains(seen, name)) {
        return;
    }
    char *copy = g_strdup(name);
    g_ptr_array_add(ports, copy);
    g_hash_table_add(seen, copy);
}

#ifndef _WIN32
static void add_glob_matches(GPtrArray *ports, GHashTable *seen, const char *pattern) {
    glob_t matches;
    memset(&matches, 0, sizeof(matches));
    if (glob(pattern, GLOB_NOSORT, NULL, &matches) == 0) {
        for (size_t i = 0; i < matches.gl_pathc; ++i) {
            add_port(ports, seen, matches.gl_pathv[i]);
        }
    }
    globfree(&matches);
}
#endif

static gint compare_port_names(gconstpointer left, gconstpointer right) {
    const char *const *left_name = left;
    const char *const *right_name = right;
    return g_strcmp0(*left_name, *right_name);
}

GPtrArray *sl_serial_list_ports(void) {
    GPtrArray *ports = g_ptr_array_new_with_free_func(g_free);
    GHashTable *seen = g_hash_table_new(g_str_hash, g_str_equal);
    struct sp_port **hardware_ports = NULL;

    if (sp_list_ports(&hardware_ports) == SP_OK) {
        for (size_t i = 0; hardware_ports[i] != NULL; ++i) {
            add_port(ports, seen, sp_get_port_name(hardware_ports[i]));
        }
        sp_free_port_list(hardware_ports);
    }

#if defined(__APPLE__)
    /* IOKit does not enumerate BSD pseudo terminals created by tools like socat. */
    add_glob_matches(ports, seen, "/dev/cu.*");
    add_glob_matches(ports, seen, "/dev/tty.*");
    add_glob_matches(ports, seen, "/dev/ttys[0-9][0-9][0-9]");
#elif defined(__linux__)
    add_glob_matches(ports, seen, "/dev/ttyUSB*");
    add_glob_matches(ports, seen, "/dev/ttyACM*");
    add_glob_matches(ports, seen, "/dev/ttyS*");
    add_glob_matches(ports, seen, "/dev/rfcomm*");
    add_glob_matches(ports, seen, "/dev/pts/[0-9]*");
#elif !defined(_WIN32)
    add_glob_matches(ports, seen, "/dev/cua*");
    add_glob_matches(ports, seen, "/dev/ttyu*");
    add_glob_matches(ports, seen, "/dev/pts/[0-9]*");
#endif

    g_hash_table_destroy(seen);
    g_ptr_array_sort(ports, compare_port_names);
    return ports;
}

#ifndef _WIN32
static speed_t native_baud_rate(int baud_rate) {
    if (baud_rate == 50) return B50;
    if (baud_rate == 75) return B75;
    if (baud_rate == 110) return B110;
    if (baud_rate == 134) return B134;
    if (baud_rate == 150) return B150;
    if (baud_rate == 200) return B200;
    if (baud_rate == 300) return B300;
    if (baud_rate == 600) return B600;
    if (baud_rate == 1200) return B1200;
#ifdef B1800
    if (baud_rate == 1800) return B1800;
#endif
    if (baud_rate == 2400) return B2400;
    if (baud_rate == 4800) return B4800;
    if (baud_rate == 9600) return B9600;
#ifdef B14400
    if (baud_rate == 14400) return B14400;
#endif
    if (baud_rate == 19200) return B19200;
#ifdef B28800
    if (baud_rate == 28800) return B28800;
#endif
    if (baud_rate == 38400) return B38400;
#ifdef B56000
    if (baud_rate == 56000) return B56000;
#endif
    if (baud_rate == 57600) return B57600;
#ifdef B76800
    if (baud_rate == 76800) return B76800;
#endif
    if (baud_rate == 115200) return B115200;
#ifdef B128000
    if (baud_rate == 128000) return B128000;
#endif
#ifdef B230400
    if (baud_rate == 230400) return B230400;
#endif
#ifdef B256000
    if (baud_rate == 256000) return B256000;
#endif
#ifdef B460800
    if (baud_rate == 460800) return B460800;
#endif
#ifdef B500000
    if (baud_rate == 500000) return B500000;
#endif
#ifdef B576000
    if (baud_rate == 576000) return B576000;
#endif
#ifdef B921600
    if (baud_rate == 921600) return B921600;
#endif
#ifdef B1000000
    if (baud_rate == 1000000) return B1000000;
#endif
#ifdef B1152000
    if (baud_rate == 1152000) return B1152000;
#endif
#ifdef B1500000
    if (baud_rate == 1500000) return B1500000;
#endif
#ifdef B2000000
    if (baud_rate == 2000000) return B2000000;
#endif
    return (speed_t)0;
}

static int native_open_port(SlSerialSession *session,
                            const char *port_name,
                            const SlSerialConfig *serial_config) {
    const speed_t speed = native_baud_rate(serial_config->baud_rate);
    if (speed == (speed_t)0) {
        return -1;
    }

    const int fd = open(port_name, O_RDWR | O_NOCTTY | O_NONBLOCK);
    if (fd < 0) {
        return -1;
    }

    struct termios config;
    if (tcgetattr(fd, &config) != 0) {
        close(fd);
        return -1;
    }
    cfmakeraw(&config);
    config.c_cflag |= CLOCAL | CREAD;
    config.c_cflag &= ~CSIZE;
    switch (serial_config->data_bits) {
        case 5: config.c_cflag |= CS5; break;
        case 6: config.c_cflag |= CS6; break;
        case 7: config.c_cflag |= CS7; break;
        case 8: config.c_cflag |= CS8; break;
        default: close(fd); return -1;
    }

    config.c_cflag &= ~(PARENB | PARODD | CSTOPB);
    if (serial_config->parity == SL_PARITY_EVEN) {
        config.c_cflag |= PARENB;
    } else if (serial_config->parity == SL_PARITY_ODD) {
        config.c_cflag |= PARENB | PARODD;
    }
    if (serial_config->stop_bits == 2) {
        config.c_cflag |= CSTOPB;
    }

    config.c_iflag &= ~(IXON | IXOFF | IXANY);
#ifdef CRTSCTS
    config.c_cflag &= ~CRTSCTS;
#endif
    if (serial_config->flow_control == SL_FLOW_CONTROL_XON_XOFF) {
        config.c_iflag |= IXON | IXOFF;
    } else if (serial_config->flow_control == SL_FLOW_CONTROL_RTS_CTS) {
#ifdef CRTSCTS
        config.c_cflag |= CRTSCTS;
#else
        close(fd);
        return -1;
#endif
    }
    if (cfsetispeed(&config, speed) != 0 ||
        cfsetospeed(&config, speed) != 0 ||
        tcsetattr(fd, TCSANOW, &config) != 0) {
        close(fd);
        return -1;
    }

    tcflush(fd, TCIOFLUSH);
    session->native_fd = fd;
    session->use_native_fd = true;
    return 0;
}

static int native_read_next(SlSerialSession *session, uint8_t *data, size_t length) {
    struct pollfd descriptor = {
        .fd = session->native_fd,
        .events = POLLIN,
        .revents = 0
    };
    const int ready = poll(&descriptor, 1, 100);
    if (ready == 0 || (ready < 0 && errno == EINTR)) {
        return 0;
    }
    if (ready < 0 || (descriptor.revents & (POLLERR | POLLNVAL)) != 0) {
        return -1;
    }
    if ((descriptor.revents & POLLIN) == 0) {
        return 0;
    }

    const ssize_t count = read(session->native_fd, data, length);
    if (count < 0 && (errno == EAGAIN || errno == EINTR)) {
        return 0;
    }
    return count < 0 ? -1 : (int)count;
}

static int native_write_all(SlSerialSession *session, const uint8_t *data, size_t length) {
    size_t written = 0;
    while (written < length) {
        const ssize_t count = write(session->native_fd, data + written, length - written);
        if (count > 0) {
            written += (size_t)count;
            continue;
        }
        if (count < 0 && errno != EAGAIN && errno != EINTR) {
            return -1;
        }

        struct pollfd descriptor = {
            .fd = session->native_fd,
            .events = POLLOUT,
            .revents = 0
        };
        if (poll(&descriptor, 1, 1000) <= 0) {
            return -1;
        }
    }
    return (int)written;
}
#endif

static gpointer reader_main(gpointer data) {
    SlSerialSession *session = data;
    uint8_t chunk[4096];

    while (!atomic_load_explicit(&session->stop_requested, memory_order_acquire)) {
        int count;
#ifndef _WIN32
        if (session->use_native_fd) {
            count = native_read_next(session, chunk, sizeof(chunk));
        } else
#endif
        {
            count = sp_blocking_read_next(session->port, chunk, sizeof(chunk), 100);
        }
        if (count > 0) {
            sl_ring_buffer_write(&session->receive_buffer, chunk, (size_t)count);
            if (!atomic_exchange_explicit(&session->notification_pending, true,
                                          memory_order_acq_rel) &&
                session->data_ready != NULL) {
                session->data_ready(session->user_data);
            }
        } else if (count < 0) {
            break;
        }
    }
    return NULL;
}

int sl_serial_session_init(SlSerialSession *session,
                           size_t receive_capacity,
                           SlDataReadyCallback callback,
                           void *user_data) {
    if (session == NULL) {
        return -1;
    }

    memset(session, 0, sizeof(*session));
    if (sl_ring_buffer_init(&session->receive_buffer, receive_capacity) != 0) {
        return -1;
    }

    atomic_init(&session->stop_requested, false);
    atomic_init(&session->notification_pending, false);
    session->native_fd = -1;
    session->data_ready = callback;
    session->user_data = user_data;
    return 0;
}

void sl_serial_session_destroy(SlSerialSession *session) {
    if (session == NULL) {
        return;
    }
    sl_serial_session_close(session);
    sl_ring_buffer_destroy(&session->receive_buffer);
}

int sl_serial_session_open(SlSerialSession *session,
                           const char *port_name,
                           const SlSerialConfig *config) {
    if (session == NULL || port_name == NULL || session->port != NULL ||
        session->native_fd >= 0 || !serial_config_is_valid(config)) {
        return -1;
    }

    enum sp_parity parity = SP_PARITY_NONE;
    if (config->parity == SL_PARITY_EVEN) {
        parity = SP_PARITY_EVEN;
    } else if (config->parity == SL_PARITY_ODD) {
        parity = SP_PARITY_ODD;
    }
    enum sp_flowcontrol flow_control = SP_FLOWCONTROL_NONE;
    if (config->flow_control == SL_FLOW_CONTROL_RTS_CTS) {
        flow_control = SP_FLOWCONTROL_RTSCTS;
    } else if (config->flow_control == SL_FLOW_CONTROL_XON_XOFF) {
        flow_control = SP_FLOWCONTROL_XONXOFF;
    }

    if (sp_get_port_by_name(port_name, &session->port) != SP_OK ||
        sp_open(session->port, SP_MODE_READ_WRITE) != SP_OK ||
        sp_set_baudrate(session->port, config->baud_rate) != SP_OK ||
        sp_set_bits(session->port, config->data_bits) != SP_OK ||
        sp_set_parity(session->port, parity) != SP_OK ||
        sp_set_stopbits(session->port, config->stop_bits) != SP_OK ||
        sp_set_flowcontrol(session->port, flow_control) != SP_OK) {
        if (session->port != NULL) {
            sp_close(session->port);
            sp_free_port(session->port);
            session->port = NULL;
        }
#ifndef _WIN32
        if (native_open_port(session, port_name, config) != 0) {
            return -1;
        }
#else
        return -1;
#endif
    }

    atomic_store_explicit(&session->stop_requested, false, memory_order_release);
    atomic_store_explicit(&session->notification_pending, false, memory_order_release);
    session->reader_thread = g_thread_new("serial-reader", reader_main, session);
    if (session->reader_thread == NULL) {
        sl_serial_session_close(session);
        return -1;
    }
    return 0;
}

void sl_serial_session_close(SlSerialSession *session) {
    if (session == NULL) {
        return;
    }

    atomic_store_explicit(&session->stop_requested, true, memory_order_release);
    if (session->reader_thread != NULL) {
        g_thread_join(session->reader_thread);
        session->reader_thread = NULL;
    }
    if (session->port != NULL) {
        sp_close(session->port);
        sp_free_port(session->port);
        session->port = NULL;
    }
#ifndef _WIN32
    if (session->native_fd >= 0) {
        close(session->native_fd);
        session->native_fd = -1;
        session->use_native_fd = false;
    }
#endif
}

int sl_serial_session_write(SlSerialSession *session, const uint8_t *data, size_t length) {
    if (session == NULL || data == NULL ||
        (session->port == NULL && session->native_fd < 0)) {
        return -1;
    }
#ifndef _WIN32
    if (session->use_native_fd) {
        return native_write_all(session, data, length);
    }
#endif
    return sp_blocking_write(session->port, data, length, 1000);
}

size_t sl_serial_session_read(SlSerialSession *session, uint8_t *output, size_t length) {
    return sl_ring_buffer_read(&session->receive_buffer, output, length);
}

void sl_serial_session_ack_notification(SlSerialSession *session) {
    atomic_store_explicit(&session->notification_pending, false, memory_order_release);
    if (sl_ring_buffer_size(&session->receive_buffer) > 0 &&
        !atomic_exchange_explicit(&session->notification_pending, true, memory_order_acq_rel) &&
        session->data_ready != NULL) {
        session->data_ready(session->user_data);
    }
}

gboolean sl_serial_session_is_open(const SlSerialSession *session) {
    return session != NULL && (session->port != NULL || session->native_fd >= 0);
}
