#ifndef LIQUID27_FONTS_H
#define LIQUID27_FONTS_H
#include <stdint.h>
typedef struct {
    uint16_t codepoint;
    uint8_t  w, h;
    int8_t   xoff, yoff;
    uint8_t  advance;
    uint32_t offset;
} GlyphInfo;
typedef struct {
    uint8_t          line_h;
    uint16_t         glyph_count;
    const GlyphInfo *glyphs;
    const uint8_t   *data;
} FontDef;
extern const FontDef font_micro;
extern const FontDef font_ui_sm_reg;
extern const FontDef font_ui_sm_bold;
extern const FontDef font_ui_md_reg;
extern const FontDef font_ui_md_bold;
extern const FontDef font_ui_lg_reg;
extern const FontDef font_ui_lg_bold;
extern const FontDef font_topbar;
extern const FontDef font_title;
extern const FontDef font_body;
#endif
