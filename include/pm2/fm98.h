#pragma once
#include <stdint.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct pm2_fm98 pm2_fm98;
pm2_fm98 *pm2_fm98_open(const uint8_t *data, size_t size, unsigned rate, int effect);
void pm2_fm98_close(pm2_fm98 *p);
int pm2_fm98_active(const pm2_fm98 *p);
int pm2_fm98_effect_busy(const pm2_fm98 *p);
void pm2_fm98_render(pm2_fm98 *p, int16_t *out, size_t frames);
void pm2_fm98_mask_fm6(pm2_fm98 *p, int mask);
pm2_fm98 *pm2_fm98_effect(const uint8_t *data, size_t size, unsigned number, unsigned rate);
#ifdef __cplusplus
}
#endif
