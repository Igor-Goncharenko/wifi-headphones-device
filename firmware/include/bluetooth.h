#ifndef BLUETOOTH_H
#define BLUETOOTH_H

#include <stdbool.h>
#include <stdint.h>

bool bth_init(void);
bool bth_destroy(void);
uint16_t bth_get_sample_rate(void);

#endif /* BLUETOOTH_H */
