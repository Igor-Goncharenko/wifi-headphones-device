#ifndef BLUETOOTH_H
#define BLUETOOTH_H

#include <stdbool.h>
#include <stdint.h>

bool bth_init(void);
bool bth_destroy(void);
uint16_t bth_get_sample_rate(void);

/* 0 <= volume <= 100 */
void bth_set_abs_volume(uint8_t volume);

#endif /* BLUETOOTH_H */
