#ifndef DISCOVERY_H
#define DISCOVERY_H

#include <stdbool.h>

#define DISCOVERY_PORT 5555
#define MULTICAST_GROUP "224.1.1.1"

#define HANDSHAKE_PORT 12345

bool discovery_start(void);

bool discovery_stop(void);

#endif /* DISCOVERY_H */
