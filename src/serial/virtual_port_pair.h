#ifndef SERIALLAB_VIRTUAL_PORT_PAIR_H
#define SERIALLAB_VIRTUAL_PORT_PAIR_H

#include <glib.h>

typedef struct SlVirtualPortPair SlVirtualPortPair;

gboolean sl_virtual_port_pair_backend_available(char **reason);
SlVirtualPortPair *sl_virtual_port_pair_create(char **error_message);
gboolean sl_virtual_port_pair_remove(SlVirtualPortPair *pair, char **error_message);
void sl_virtual_port_pair_destroy(SlVirtualPortPair *pair);
const char *sl_virtual_port_pair_endpoint_a(const SlVirtualPortPair *pair);
const char *sl_virtual_port_pair_endpoint_b(const SlVirtualPortPair *pair);
const char *sl_virtual_port_pair_identifier(const SlVirtualPortPair *pair);

#endif
