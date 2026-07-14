#include "serial/serial_session.h"
#include "serial/virtual_port_pair.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>

#define CHECK(condition)                                                        \
    do {                                                                        \
        if (!(condition)) {                                                     \
            fprintf(stderr, "CHECK failed: %s (%s:%d), errno=%d\n",           \
                    #condition, __FILE__, __LINE__, errno);                     \
            abort();                                                            \
        }                                                                       \
    } while (0)

static int open_raw(const char *path) {
    const int descriptor = open(path, O_RDWR | O_NOCTTY | O_NONBLOCK);
    CHECK(descriptor >= 0);
    struct termios options;
    CHECK(tcgetattr(descriptor, &options) == 0);
    options.c_iflag &= (tcflag_t)~(IGNBRK | BRKINT | PARMRK | ISTRIP |
                                   INLCR | IGNCR | ICRNL | IXON);
    options.c_oflag &= (tcflag_t)~OPOST;
    options.c_lflag &= (tcflag_t)~(ECHO | ECHONL | ICANON | ISIG | IEXTEN);
    options.c_cflag &= (tcflag_t)~(CSIZE | PARENB);
    options.c_cflag |= CS8 | CLOCAL | CREAD;
    CHECK(tcsetattr(descriptor, TCSANOW, &options) == 0);
    return descriptor;
}

static gboolean port_list_contains(GPtrArray *ports, const char *path) {
    for (guint i = 0; i < ports->len; ++i) {
        if (strcmp(g_ptr_array_index(ports, i), path) == 0) {
            return TRUE;
        }
    }
    return FALSE;
}

int main(void) {
    char *error_message = NULL;
    SlVirtualPortPair *pair = sl_virtual_port_pair_create(&error_message);
    if (pair == NULL) {
        fprintf(stderr, "%s\n", error_message != NULL ? error_message : "创建失败");
        g_free(error_message);
        return 1;
    }

    char *path_a = g_strdup(sl_virtual_port_pair_endpoint_a(pair));
    char *path_b = g_strdup(sl_virtual_port_pair_endpoint_b(pair));
    GPtrArray *ports = sl_serial_list_ports();
    CHECK(port_list_contains(ports, path_a));
    CHECK(port_list_contains(ports, path_b));
    g_ptr_array_unref(ports);

    const int endpoint_a = open_raw(path_a);
    const int endpoint_b = open_raw(path_b);
    static const char message_a[] = "SerialLab A->B";
    static const char message_b[] = "SerialLab B->A";
    char received[64] = {0};

    CHECK(write(endpoint_a, message_a, sizeof(message_a)) == sizeof(message_a));
    struct pollfd wait_b = {.fd = endpoint_b, .events = POLLIN, .revents = 0};
    CHECK(poll(&wait_b, 1, 1000) == 1);
    CHECK(read(endpoint_b, received, sizeof(received)) == sizeof(message_a));
    CHECK(memcmp(received, message_a, sizeof(message_a)) == 0);

    memset(received, 0, sizeof(received));
    CHECK(write(endpoint_b, message_b, sizeof(message_b)) == sizeof(message_b));
    struct pollfd wait_a = {.fd = endpoint_a, .events = POLLIN, .revents = 0};
    CHECK(poll(&wait_a, 1, 1000) == 1);
    CHECK(read(endpoint_a, received, sizeof(received)) == sizeof(message_b));
    CHECK(memcmp(received, message_b, sizeof(message_b)) == 0);

    close(endpoint_a);
    close(endpoint_b);
    sl_virtual_port_pair_destroy(pair);
    ports = sl_serial_list_ports();
    CHECK(!port_list_contains(ports, path_a));
    CHECK(!port_list_contains(ports, path_b));
    g_ptr_array_unref(ports);
    g_free(path_a);
    g_free(path_b);
    puts("virtual_port_pair_test: OK");
    return 0;
}
