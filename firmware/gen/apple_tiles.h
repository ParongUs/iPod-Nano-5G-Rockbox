#ifndef CLASSIC_APPLE_TILES_H
#define CLASSIC_APPLE_TILES_H
#include <stdint.h>
#define APPLE_TILE_SZ 96
#define APPLE_TILE_COUNT 11
typedef struct {
    uint16_t rgb565[9216];
    uint8_t  alpha[9216];
} AppleTileRGBA;
extern const AppleTileRGBA APPLE_TILES[APPLE_TILE_COUNT];
#endif
