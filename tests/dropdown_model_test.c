#include <gtk/gtk.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(condition)                                                        \
    do {                                                                        \
        if (!(condition)) {                                                     \
            fprintf(stderr, "CHECK failed: %s (%s:%d)\n",                    \
                    #condition, __FILE__, __LINE__);                            \
            abort();                                                            \
        }                                                                       \
    } while (0)

int main(void) {
    gtk_init();
    static const char *initial[] = {"未发现串口", NULL};
    GtkStringList *model = gtk_string_list_new(initial);
    GtkWidget *dropdown = gtk_drop_down_new(G_LIST_MODEL(g_object_ref(model)), NULL);
    g_object_ref_sink(dropdown);

    for (guint iteration = 0; iteration < 2000; ++iteration) {
        char first[32];
        char second[32];
        g_snprintf(first, sizeof(first), "/dev/tty-test-%u", iteration);
        g_snprintf(second, sizeof(second), "/dev/tty-peer-%u", iteration);
        const char *ports[] = {first, second, NULL};
        gtk_string_list_splice(model, 0,
            g_list_model_get_n_items(G_LIST_MODEL(model)), ports);
        gtk_drop_down_set_selected(GTK_DROP_DOWN(dropdown), iteration % 2);
        const char *selected = gtk_string_list_get_string(
            model, gtk_drop_down_get_selected(GTK_DROP_DOWN(dropdown)));
        CHECK(selected != NULL);
        CHECK(strcmp(selected, iteration % 2 == 0 ? first : second) == 0);
    }

    g_object_unref(dropdown);
    g_object_unref(model);
    puts("dropdown_model_test: OK");
    return 0;
}
