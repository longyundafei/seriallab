#ifndef _WIN32
#define _XOPEN_SOURCE 600
#endif

#include "serial/virtual_port_pair.h"

#include <gio/gio.h>
#include <errno.h>
#include <stdbool.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <poll.h>
#include <termios.h>
#include <unistd.h>
#endif

struct SlVirtualPortPair {
    char *endpoint_a;
    char *endpoint_b;
    char *identifier;
    gboolean removed;
#ifdef _WIN32
    char *setupc_path;
#else
    int master_a;
    int master_b;
    int slave_a;
    int slave_b;
    GThread *bridge_thread;
    atomic_bool stop_requested;
#endif
};

const char *sl_virtual_port_pair_endpoint_a(const SlVirtualPortPair *pair) {
    return pair == NULL ? NULL : pair->endpoint_a;
}

const char *sl_virtual_port_pair_endpoint_b(const SlVirtualPortPair *pair) {
    return pair == NULL ? NULL : pair->endpoint_b;
}

const char *sl_virtual_port_pair_identifier(const SlVirtualPortPair *pair) {
    return pair == NULL ? NULL : pair->identifier;
}

#ifdef _WIN32

static char *find_setupc(void) {
    char *path = g_find_program_in_path("setupc.exe");
    if (path != NULL) {
        return path;
    }

    const char *roots[] = {
        g_getenv("ProgramFiles"),
        g_getenv("ProgramFiles(x86)"),
        NULL
    };
    for (size_t i = 0; roots[i] != NULL; ++i) {
        const char *relative_paths[] = {
            "com0com\\setupc.exe",
            "com0com\\x64\\setupc.exe",
            NULL
        };
        for (size_t j = 0; relative_paths[j] != NULL; ++j) {
            path = g_build_filename(roots[i], relative_paths[j], NULL);
            if (g_file_test(path, G_FILE_TEST_IS_EXECUTABLE)) {
                return path;
            }
            g_free(path);
        }
    }
    return NULL;
}

typedef struct {
    GMutex mutex;
    GCond condition;
    gboolean finished;
    GCancellable *cancellable;
} SetupTimeout;

static gpointer setup_timeout_thread(gpointer data) {
    SetupTimeout *watch = data;
    const gint64 deadline = g_get_monotonic_time() + 15 * G_TIME_SPAN_SECOND;
    g_mutex_lock(&watch->mutex);
    while (!watch->finished) {
        if (!g_cond_wait_until(&watch->condition, &watch->mutex, deadline)) {
            g_cancellable_cancel(watch->cancellable);
            break;
        }
    }
    g_mutex_unlock(&watch->mutex);
    return NULL;
}

static gboolean run_setupc(const char *setupc_path,
                           const char *const *arguments,
                           char **standard_output,
                           char **error_message) {
    GPtrArray *argv = g_ptr_array_new();
    g_ptr_array_add(argv, (gpointer)setupc_path);
    for (size_t i = 0; arguments[i] != NULL; ++i) {
        g_ptr_array_add(argv, (gpointer)arguments[i]);
    }
    g_ptr_array_add(argv, NULL);

    GError *error = NULL;
    GSubprocess *process = g_subprocess_newv(
        (const char *const *)argv->pdata,
        G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_PIPE,
        &error);
    g_ptr_array_unref(argv);
    if (process == NULL) {
        if (error_message != NULL) {
            *error_message = g_strdup_printf(
                "无法启动 com0com：%s。请确认驱动已安装，并以管理员身份运行 SerialLab。",
                error != NULL ? error->message : "未知错误");
        }
        g_clear_error(&error);
        return FALSE;
    }

    char *output = NULL;
    char *standard_error = NULL;
    GCancellable *cancellable = g_cancellable_new();
    SetupTimeout timeout;
    g_mutex_init(&timeout.mutex);
    g_cond_init(&timeout.condition);
    timeout.finished = FALSE;
    timeout.cancellable = cancellable;

    GThread *timeout_thread = g_thread_new("setupc-timeout",
                                           setup_timeout_thread, &timeout);
    const gboolean communicated = g_subprocess_communicate_utf8(
        process, NULL, cancellable, &output, &standard_error, &error);
    g_mutex_lock(&timeout.mutex);
    timeout.finished = TRUE;
    g_cond_signal(&timeout.condition);
    g_mutex_unlock(&timeout.mutex);
    g_thread_join(timeout_thread);
    const gboolean timed_out = g_cancellable_is_cancelled(cancellable);
    if (timed_out) {
        g_subprocess_force_exit(process);
    }
    g_object_unref(cancellable);
    g_cond_clear(&timeout.condition);
    g_mutex_clear(&timeout.mutex);

    const gboolean succeeded = communicated && !timed_out &&
        g_subprocess_get_successful(process);
    if (!succeeded) {
        if (error_message != NULL) {
            const char *detail = timed_out ? "操作超过 15 秒，已终止"
                : (standard_error != NULL && *standard_error != '\0'
                    ? standard_error
                    : (error != NULL ? error->message : "未知错误"));
            *error_message = g_strdup_printf(
                "com0com 操作失败：%s。请确认驱动已安装，并以管理员身份运行 SerialLab。",
                detail);
        }
        g_clear_error(&error);
        g_free(output);
        g_free(standard_error);
        g_object_unref(process);
        return FALSE;
    }
    g_clear_error(&error);
    g_free(standard_error);
    g_object_unref(process);
    if (standard_output != NULL) {
        *standard_output = output;
    } else {
        g_free(output);
    }
    return TRUE;
}

static GHashTable *collect_pair_indices(const char *list_output) {
    GHashTable *indices = g_hash_table_new(g_direct_hash, g_direct_equal);
    if (list_output == NULL) {
        return indices;
    }
    char **lines = g_strsplit(list_output, "\n", -1);
    for (size_t i = 0; lines[i] != NULL; ++i) {
        unsigned int index = 0;
        char *line = g_strstrip(lines[i]);
        if (sscanf(line, "CNCA%u", &index) == 1) {
            g_hash_table_add(indices, GUINT_TO_POINTER(index + 1));
        }
    }
    g_strfreev(lines);
    return indices;
}

static char *port_name_for(const char *list_output, char side, unsigned int index) {
    if (list_output == NULL) {
        return NULL;
    }
    char prefix[32];
    g_snprintf(prefix, sizeof(prefix), "CNC%c%u", side, index);
    char **lines = g_strsplit(list_output, "\n", -1);
    char *result = NULL;
    for (size_t i = 0; lines[i] != NULL && result == NULL; ++i) {
        char *line = g_strstrip(lines[i]);
        if (!g_str_has_prefix(line, prefix)) {
            continue;
        }
        char *value = strstr(line, "RealPortName=");
        size_t key_length = strlen("RealPortName=");
        if (value == NULL) {
            value = strstr(line, "PortName=");
            key_length = strlen("PortName=");
        }
        if (value != NULL) {
            value += key_length;
            size_t length = strcspn(value, ", \r\n");
            if (length > 0 && strncmp(value, "COM#", length) != 0) {
                result = g_strndup(value, length);
            }
        }
    }
    g_strfreev(lines);
    return result;
}

gboolean sl_virtual_port_pair_backend_available(char **reason) {
    char *setupc = find_setupc();
    if (setupc != NULL) {
        g_free(setupc);
        return TRUE;
    }
    if (reason != NULL) {
        *reason = g_strdup("Windows 创建虚拟 COM 口需要先安装 com0com 驱动；SerialLab 会直接调用其 setupc.exe，不使用脚本。");
    }
    return FALSE;
}

SlVirtualPortPair *sl_virtual_port_pair_create(char **error_message) {
    char *setupc = find_setupc();
    if (setupc == NULL) {
        if (error_message != NULL) {
            *error_message = g_strdup("未找到 com0com 的 setupc.exe。请先安装 com0com 虚拟串口驱动。");
        }
        return NULL;
    }

    const char *list_arguments[] = {"list", NULL};
    char *before_output = NULL;
    if (!run_setupc(setupc, list_arguments, &before_output, error_message)) {
        g_free(setupc);
        return NULL;
    }
    GHashTable *before_indices = collect_pair_indices(before_output);
    g_free(before_output);

    const char *install_arguments[] = {
        "install", "PortName=COM#", "PortName=COM#", NULL
    };
    if (!run_setupc(setupc, install_arguments, NULL, error_message)) {
        g_hash_table_unref(before_indices);
        g_free(setupc);
        return NULL;
    }

    char *after_output = NULL;
    if (!run_setupc(setupc, list_arguments, &after_output, error_message)) {
        g_hash_table_unref(before_indices);
        g_free(setupc);
        return NULL;
    }
    GHashTable *after_indices = collect_pair_indices(after_output);
    GHashTableIter iterator;
    gpointer key = NULL;
    unsigned int new_index = G_MAXUINT;
    g_hash_table_iter_init(&iterator, after_indices);
    while (g_hash_table_iter_next(&iterator, &key, NULL)) {
        if (!g_hash_table_contains(before_indices, key)) {
            new_index = GPOINTER_TO_UINT(key) - 1;
            break;
        }
    }

    SlVirtualPortPair *pair = NULL;
    if (new_index != G_MAXUINT) {
        char *endpoint_a = port_name_for(after_output, 'A', new_index);
        char *endpoint_b = port_name_for(after_output, 'B', new_index);
        if (endpoint_a != NULL && endpoint_b != NULL) {
            pair = g_new0(SlVirtualPortPair, 1);
            pair->endpoint_a = endpoint_a;
            pair->endpoint_b = endpoint_b;
            pair->identifier = g_strdup_printf("com0com-%u", new_index);
            pair->setupc_path = setupc;
        } else {
            g_free(endpoint_a);
            g_free(endpoint_b);
        }
    }
    g_hash_table_unref(after_indices);
    g_hash_table_unref(before_indices);
    g_free(after_output);

    if (pair == NULL) {
        if (new_index != G_MAXUINT) {
            char index_text[16];
            g_snprintf(index_text, sizeof(index_text), "%u", new_index);
            const char *remove_arguments[] = {"remove", index_text, NULL};
            run_setupc(setupc, remove_arguments, NULL, NULL);
        }
        if (error_message != NULL) {
            *error_message = g_strdup("com0com 已执行，但无法识别新生成的 COM 端口。");
        }
        g_free(setupc);
    }
    return pair;
}

gboolean sl_virtual_port_pair_remove(SlVirtualPortPair *pair, char **error_message) {
    if (pair == NULL || pair->removed) {
        return TRUE;
    }
    unsigned int index = 0;
    if (pair->identifier != NULL &&
        sscanf(pair->identifier, "com0com-%u", &index) == 1) {
        char index_text[16];
        g_snprintf(index_text, sizeof(index_text), "%u", index);
        const char *arguments[] = {"remove", index_text, NULL};
        if (!run_setupc(pair->setupc_path, arguments, NULL, error_message)) {
            return FALSE;
        }
    }
    pair->removed = TRUE;
    return TRUE;
}

void sl_virtual_port_pair_destroy(SlVirtualPortPair *pair) {
    if (pair == NULL) {
        return;
    }
    sl_virtual_port_pair_remove(pair, NULL);
    g_free(pair->setupc_path);
    g_free(pair->endpoint_a);
    g_free(pair->endpoint_b);
    g_free(pair->identifier);
    g_free(pair);
}

#else

static void set_error(char **error_message, const char *operation) {
    if (error_message != NULL) {
        *error_message = g_strdup_printf("%s失败：%s", operation, g_strerror(errno));
    }
}

static int open_pty_endpoint(int *master_fd, int *slave_fd,
                             char **path, char **error_message) {
    int master = posix_openpt(O_RDWR | O_NOCTTY | O_NONBLOCK);
    if (master < 0) {
        set_error(error_message, "创建 PTY 主端");
        return -1;
    }
    if (grantpt(master) != 0 || unlockpt(master) != 0) {
        set_error(error_message, "初始化 PTY");
        close(master);
        return -1;
    }
    const char *slave_name = ptsname(master);
    if (slave_name == NULL) {
        set_error(error_message, "获取 PTY 路径");
        close(master);
        return -1;
    }
    char *name = g_strdup(slave_name);
    int slave = open(name, O_RDWR | O_NOCTTY | O_NONBLOCK);
    if (slave < 0) {
        set_error(error_message, "打开 PTY 从端");
        g_free(name);
        close(master);
        return -1;
    }

    struct termios options;
    if (tcgetattr(slave, &options) == 0) {
        options.c_iflag &= (tcflag_t)~(IGNBRK | BRKINT | PARMRK | ISTRIP |
                                       INLCR | IGNCR | ICRNL | IXON);
        options.c_oflag &= (tcflag_t)~OPOST;
        options.c_lflag &= (tcflag_t)~(ECHO | ECHONL | ICANON | ISIG | IEXTEN);
        options.c_cflag &= (tcflag_t)~(CSIZE | PARENB);
        options.c_cflag |= CS8 | CLOCAL | CREAD;
        options.c_cc[VMIN] = 0;
        options.c_cc[VTIME] = 0;
        tcsetattr(slave, TCSANOW, &options);
    }

    *master_fd = master;
    *slave_fd = slave;
    *path = name;
    return 0;
}

static void relay_available_data(int source, int destination) {
    unsigned char buffer[4096];
    for (;;) {
        const ssize_t count = read(source, buffer, sizeof(buffer));
        if (count <= 0) {
            return;
        }
        ssize_t offset = 0;
        while (offset < count) {
            const ssize_t written = write(destination, buffer + offset,
                                           (size_t)(count - offset));
            if (written > 0) {
                offset += written;
            } else if (written < 0 && errno == EINTR) {
                continue;
            } else {
                return;
            }
        }
    }
}

static gpointer bridge_thread_main(gpointer user_data) {
    SlVirtualPortPair *pair = user_data;
    struct pollfd descriptors[2] = {
        {.fd = pair->master_a, .events = POLLIN, .revents = 0},
        {.fd = pair->master_b, .events = POLLIN, .revents = 0}
    };
    while (!atomic_load_explicit(&pair->stop_requested, memory_order_acquire)) {
        const int ready = poll(descriptors, 2, 100);
        if (ready < 0 && errno == EINTR) {
            continue;
        }
        if (ready <= 0) {
            continue;
        }
        if ((descriptors[0].revents & POLLIN) != 0) {
            relay_available_data(pair->master_a, pair->master_b);
        }
        if ((descriptors[1].revents & POLLIN) != 0) {
            relay_available_data(pair->master_b, pair->master_a);
        }
    }
    return NULL;
}

gboolean sl_virtual_port_pair_backend_available(char **reason) {
    (void)reason;
    return TRUE;
}

SlVirtualPortPair *sl_virtual_port_pair_create(char **error_message) {
    SlVirtualPortPair *pair = g_new0(SlVirtualPortPair, 1);
    pair->master_a = -1;
    pair->master_b = -1;
    pair->slave_a = -1;
    pair->slave_b = -1;
    atomic_init(&pair->stop_requested, false);
    if (open_pty_endpoint(&pair->master_a, &pair->slave_a,
                          &pair->endpoint_a, error_message) != 0 ||
        open_pty_endpoint(&pair->master_b, &pair->slave_b,
                          &pair->endpoint_b, error_message) != 0) {
        sl_virtual_port_pair_destroy(pair);
        return NULL;
    }

    static atomic_uint next_identifier = 1;
    const unsigned int identifier = atomic_fetch_add_explicit(
        &next_identifier, 1, memory_order_relaxed);
    pair->identifier = g_strdup_printf("pty-%u", identifier);
    pair->bridge_thread = g_thread_new("virtual-serial-bridge",
                                       bridge_thread_main, pair);
    return pair;
}

gboolean sl_virtual_port_pair_remove(SlVirtualPortPair *pair, char **error_message) {
    (void)error_message;
    if (pair == NULL || pair->removed) {
        return TRUE;
    }
    atomic_store_explicit(&pair->stop_requested, true, memory_order_release);
    if (pair->bridge_thread != NULL) {
        g_thread_join(pair->bridge_thread);
    }
    if (pair->slave_a >= 0) {
        close(pair->slave_a);
    }
    if (pair->slave_b >= 0) {
        close(pair->slave_b);
    }
    if (pair->master_a >= 0) {
        close(pair->master_a);
    }
    if (pair->master_b >= 0) {
        close(pair->master_b);
    }
    pair->slave_a = -1;
    pair->slave_b = -1;
    pair->master_a = -1;
    pair->master_b = -1;
    pair->bridge_thread = NULL;
    pair->removed = TRUE;
    return TRUE;
}

void sl_virtual_port_pair_destroy(SlVirtualPortPair *pair) {
    if (pair == NULL) {
        return;
    }
    sl_virtual_port_pair_remove(pair, NULL);
    g_free(pair->endpoint_a);
    g_free(pair->endpoint_b);
    g_free(pair->identifier);
    g_free(pair);
}

#endif
