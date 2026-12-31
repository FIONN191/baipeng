#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
// All image buffers use top-left coordinates in the display orientation.
int bp_detail(uint8_t *rgba, const uint16_t *raw, int side, const float *boxes,
              float amount, const uint8_t *alternative, float *metrics);
float bp_plate(uint8_t *rgba, int width, int height);
// Matte R = subject protection, G = actual repair. Null guide is reserved
// for a verified, same-frame background-only result from an earlier job.
// gradeSubject: 0 background only, 1 auto, 2 standard, 3 highlights.
float bp_blend(uint8_t *rgba, uint8_t *mask, const uint8_t *plate,
               const uint8_t *guide, int gw, int gh, int w, int h,
               int automatic, int gradeSubject, const float *boxes,
               const float *fixes, int count, const float *repairs, int zones,
               float *stats);

#ifdef __cplusplus
}
#endif
