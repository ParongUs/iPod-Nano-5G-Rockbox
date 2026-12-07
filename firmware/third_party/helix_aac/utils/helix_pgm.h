#ifndef HELIX_PGM_H
#define HELIX_PGM_H
#include <stdint.h>
#include <string.h>
#ifndef PROGMEM
#define PROGMEM
#endif
#ifndef pgm_read_byte
#define pgm_read_byte(addr)  (*(const uint8_t *)(addr))
#define pgm_read_word(addr)  (*(const uint16_t *)(addr))
#define pgm_read_dword(addr) (*(const uint32_t *)(addr))
#endif
#ifndef memcpy_P
#define memcpy_P memcpy
#endif
#endif
