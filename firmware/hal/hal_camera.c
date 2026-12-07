#include "hal.h"
#include "s5l8730_regs.h"
#include <string.h>

/*
 * S5L8730 Real Hardware Camera Driver (iPod Nano 5G)
 * Follows vikrapivin/nano5g_hw_docs/camera-interface.md & camera-sensors.md:
 *  - PMU LDO4 = 2800 mV (reg 0x1C = 0x10, reg 0x10 |= 0x20)
 *  - Clocks: PWRCON0 &= ~0x00060000, PWRCON3 &= ~0x00008000, CLKCON5 sensor clock
 *  - GPIOs: Port 1.2/1.3, 15.0..6, 16.0/16.1/16.5 -> fn 2; 16.2/16.3 power/reset pair
 *  - Sensor probe on I2C0 7-bit 0x3C (wire 0x78): OV7692 (0x0A/0x0B) & OV7739 (0x300A/0x300B)
 *  - CAMIF 0x39900000 (input mode 0x1E MIPI, format 1 planar Y + interleaved UV, 640x480)
 *  - AUX/MIPI 0x39A00000 + VIC IRQ 57 double-buffered capture in DRAM
 */

#define CAM_I2C_BUS  0
#define CAM_I2C_ADDR 0x78u
#define CAM_W        640
#define CAM_H        480
#define CAM_Y_SIZE   (CAM_W * CAM_H)         /* 307,200 bytes */
#define CAM_BUF_SIZE (CAM_W * CAM_H * 2)     /* 614,400 bytes */

/* Double-buffered 4 KiB-aligned capture buffers in DRAM */
static uint8_t cam_buf[2][CAM_BUF_SIZE] __attribute__((aligned(4096)));

static volatile int      g_cam_active      = 0;
static volatile int      g_cam_write_slot  = 0;
static volatile int      g_cam_ready_slot  = -1;
static volatile uint32_t g_cam_frames      = 0;
static volatile uint32_t g_cam_overflows   = 0;
static uint16_t          g_sensor_id       = 0;
static uint32_t          g_camif_id        = 0;
static uint32_t          g_aux_id          = 0;
static uint32_t          g_cam_inval_frame = 0xFFFFFFFFu;
static int               g_cam_inval_slot  = -1;

/* ---- Sensor I2C Helpers ---- */
static int s7692_wr(uint8_t reg, uint8_t val)
{
    return hal_i2c_write_byte(CAM_I2C_BUS, CAM_I2C_ADDR, reg, val);
}

static int s7692_rd(uint8_t reg, uint8_t *val)
{
    return hal_i2c_read_byte(CAM_I2C_BUS, CAM_I2C_ADDR, reg, val);
}

static int s7739_wr(uint16_t reg, uint8_t val)
{
    uint8_t buf[3] = { (uint8_t)(reg >> 8), (uint8_t)(reg & 0xFFu), val };
    return hal_i2c_send_raw(CAM_I2C_BUS, CAM_I2C_ADDR, buf, 3);
}

static int s7739_rd(uint16_t reg, uint8_t *val)
{
    uint8_t idx[2] = { (uint8_t)(reg >> 8), (uint8_t)(reg & 0xFFu) };
    if (hal_i2c_send_raw(CAM_I2C_BUS, CAM_I2C_ADDR, idx, 2) < 0) {
        *val = 0xFF;
        return -1;
    }
    return hal_i2c_read(CAM_I2C_BUS, CAM_I2C_ADDR, -1, val, 1);
}

/* ---- Apple Diagnostic OV7739 123-Entry Init Table (camera-sensors.md) ---- */
static const struct { uint16_t reg; uint8_t val; } OV7739_INIT[] = {
    {0x3008,0x42},{0x3011,0x08},{0x3015,0x28},{0x3104,0x03},{0x3017,0x7f},{0x3018,0xfc},
    {0x3602,0x14},{0x3611,0x44},{0x3631,0x22},{0x3622,0x00},{0x3633,0x25},{0x370d,0x04},
    {0x3620,0x32},{0x3714,0x2c},{0x401c,0x00},{0x401e,0x11},{0x4702,0x01},{0x5000,0x0e},
    {0x5001,0x01},{0x3a00,0x7a},{0x3a18,0x00},{0x3a19,0x3f},{0x300f,0x88},{0x3011,0x08},
    {0x4303,0xff},{0x4307,0xff},{0x430b,0xff},{0x4305,0x00},{0x4309,0x00},{0x430d,0x00},
    {0x5000,0x4f},{0x5001,0x47},{0x4300,0x32},{0x4301,0x80},{0x501f,0x01},{0x3017,0x00},
    {0x3018,0x00},{0x300e,0x04},{0x4801,0x0f},{0x4601,0x02},{0x300f,0x8a},{0x3010,0x00},
    {0x3103,0x40},{0x3618,0x04},{0x4837,0x28},{0x300f,0x8a},{0x4605,0x00},{0x4608,0x02},
    {0x4609,0xba},{0x3820,0x00},{0x3821,0x2a},{0x381c,0x00},{0x381d,0x0e},{0x381e,0x01},
    {0x381f,0xe8},{0x380d,0x20},{0x380f,0xf4},{0x3811,0x04},{0x3834,0x02},{0x3a0f,0x35},
    {0x3a10,0x2c},{0x3a1b,0x36},{0x3a1e,0x2d},{0x3a11,0x90},{0x3a1f,0x10},{0x5000,0xcf},
    {0x5481,0x0a},{0x5482,0x13},{0x5483,0x23},{0x5484,0x40},{0x5485,0x4d},{0x5486,0x58},
    {0x5487,0x64},{0x5488,0x6e},{0x5489,0x78},{0x548a,0x81},{0x548b,0x92},{0x548c,0xa1},
    {0x548d,0xbb},{0x548e,0xcf},{0x548f,0xe3},{0x5490,0x26},{0x5380,0x42},{0x5381,0x33},
    {0x5382,0x0f},{0x5383,0x0b},{0x5384,0x42},{0x5385,0x4d},{0x5392,0x1e},{0x5801,0x00},
    {0x5802,0x12},{0x5803,0x0a},{0x5804,0x48},{0x5805,0x2a},{0x5806,0x25},{0x5001,0xc7},
    {0x5580,0x02},{0x5583,0x40},{0x5584,0x26},{0x5589,0x10},{0x558a,0x00},{0x558b,0x3e},
    {0x5300,0x0f},{0x5301,0x30},{0x5302,0x0d},{0x5303,0x02},{0x3504,0x0e},{0x3505,0x30},
    {0x3506,0x06},{0x3507,0x40},{0x3c00,0x80},{0x3c01,0x32},{0x3c04,0x12},{0x3c05,0x60},
    {0x3c06,0x00},{0x3c07,0x20},{0x3c08,0x00},{0x3c09,0xc2},{0x300d,0x21},{0x3c0a,0x4e},
    {0x3c0b,0x1f},{0x3a0b,0x7d},{0x3a09,0x96}
};

/* ---- OmniVision OV7692 MIPI CSI-2 640x480 YUV422 Init Table (Nano 5G orientation 0x0c=0xd0) ---- */
static const uint8_t OV7692_INIT[][2] = {
    {0x0e,0x08},{0x69,0x52},{0x1e,0xb3},{0x48,0x42},{0xff,0x01},{0xae,0xa0},{0xa8,0x26},
    {0xb4,0xc0},{0xb5,0x40},{0xff,0x00},{0x0c,0xd0},{0x62,0x10},{0x12,0x00},{0x17,0x65},
    {0x18,0xa4},{0x19,0x0a},{0x1a,0xf6},{0x3e,0x30},{0x64,0x0a},{0xff,0x01},{0xb4,0xc0},
    {0xff,0x00},{0x67,0x20},{0x81,0x3f},{0xcc,0x02},{0xcd,0x80},{0xce,0x01},{0xcf,0xe0},
    {0xc8,0x02},{0xc9,0x80},{0xca,0x01},{0xcb,0xe0},{0xd0,0x48},{0x82,0x03},{0x0e,0x08},
    {0x70,0x00},{0x71,0x34},{0x74,0x28},{0x75,0x98},{0x76,0x00},{0x77,0x64},{0x78,0x01},
    {0x79,0xc2},{0x7a,0x4e},{0x7b,0x1f},{0x7c,0x00},{0x11,0x00},{0x20,0x00},{0x21,0x23},
    {0x50,0x9a},{0x51,0x80},{0x4c,0x7d},{0x80,0x7f},{0x85,0x10},{0x86,0x00},{0x87,0x00},
    {0x88,0x00},{0x89,0x2a},{0x8a,0x26},{0x8b,0x22},{0xbb,0x7a},{0xbc,0x69},{0xbd,0x11},
    {0xbe,0x13},{0xbf,0x81},{0xc0,0x96},{0xc1,0x1e},{0xb7,0x05},{0xb8,0x09},{0xb9,0x00},
    {0xba,0x18},{0x5a,0x1f},{0x5b,0x9f},{0x5c,0x6a},{0x5d,0x42},{0x24,0x78},{0x25,0x68},
    {0x26,0xb3},{0xa3,0x0b},{0xa4,0x15},{0xa5,0x2a},{0xa6,0x51},{0xa7,0x63},{0xa8,0x74},
    {0xa9,0x83},{0xaa,0x91},{0xab,0x9e},{0xac,0xaa},{0xad,0xbe},{0xae,0xce},{0xaf,0xe5},
    {0xb0,0xf3},{0xb1,0xfb},{0xb2,0x06},{0x8c,0x5c},{0x8d,0x11},{0x8e,0x12},{0x8f,0x19},
    {0x90,0x50},{0x91,0x20},{0x92,0x96},{0x93,0x80},{0x94,0x13},{0x95,0x1b},{0x96,0xff},
    {0x97,0x00},{0x98,0x3d},{0x99,0x36},{0x9a,0x51},{0x9b,0x43},{0x9c,0xf0},{0x9d,0xf0},
    {0x9e,0xf0},{0x9f,0xff},{0xa0,0x68},{0xa1,0x62},{0xa2,0x0e}
};

static void cam_program_slot(int slot)
{
    uint32_t p0 = ((uint32_t)&cam_buf[slot][0]) & 0x7FFFFFFFu;
    uint32_t p1 = ((uint32_t)&cam_buf[slot][CAM_Y_SIZE]) & 0x7FFFFFFFu;
    CAMIF_REG(0x30) = p0;
    CAMIF_REG(0x34) = p1;
}

/* VIC 57 CAMIF Completion ISR */
static void cam_irq_handler(void)
{
    uint32_t st40 = CAMIF_REG(0x40);
    uint32_t st44 = CAMIF_REG(0x44);

    if ((st40 & 0x40u) && (st40 & 0x700u)) {
        g_cam_overflows++;
    }
    if ((st40 & 0x10u) || (st44 & 0x01u) || (st40 & 0x01u)) {
        g_cam_ready_slot = g_cam_write_slot;
        g_cam_frames++;
        g_cam_write_slot ^= 1;
        cam_program_slot(g_cam_write_slot);
    }

    CAMIF_REG(0x44) = 0;
    CAMIF_REG(0x40) = 0;
}

static void cam_sensor_power(int on, uint32_t clk5_val)
{
    if (on) {
        CLKCON5 = clk5_val;
        GPIOCMD = GPIO_PIN(16, 2) | 0xEu; /* 16.2 low */
        GPIOCMD = GPIO_PIN(16, 3) | 0xFu; /* 16.3 high */
        hal_udelay(100000);               /* 100 ms sensor settle */
    } else {
        GPIOCMD = GPIO_PIN(16, 2) | 0xFu; /* 16.2 high */
        GPIOCMD = GPIO_PIN(16, 3) | 0xEu; /* 16.3 low */
        CLKCON5 |= 0x80000000u;
        hal_udelay(20000);
    }
}

int hal_camera_start(void)
{
    if (g_cam_active) return 0;

    g_sensor_id     = 0;
    g_cam_frames    = 0;
    g_cam_overflows = 0;
    g_cam_ready_slot = -1;
    g_cam_write_slot = 0;
    g_cam_inval_frame = 0xFFFFFFFFu;
    g_cam_inval_slot  = -1;

    /* 1. Power LDO4 to 2800 mV (PMU reg 0x1C = 0x10, reg 0x10 bit 5) */
    hal_pmu_wr(0x1C, 0x10u);
    hal_pmu_wr(0x10, (uint8_t)(hal_pmu_rd(0x10) | 0x20u));
    hal_udelay(50000);

    /* 2. Enable CAMIF + ISP clock gates (camera-interface.md: IDs 0x46 & 0x48) */
    PWRCON0 &= ~(0x00020000u | 0x00040000u);
    PWRCON3 &= ~0x00008000u;

    /* 3. Camera interface pads to function 2 */
    GPIOCMD = GPIO_PIN(1, 2) | 2u;
    GPIOCMD = GPIO_PIN(1, 3) | 2u;
    for (int p = 0; p <= 6; p++)
        GPIOCMD = GPIO_PIN(15, p) | 2u;
    GPIOCMD = GPIO_PIN(16, 0) | 2u;
    GPIOCMD = GPIO_PIN(16, 1) | 2u;
    GPIOCMD = GPIO_PIN(16, 5) | 2u;

    /* 4. Probe sensor: OV7692 first (div 1), then OV7739 (div 4) */
    cam_sensor_power(1, 0x00008000u);
    uint8_t pid = 0, ver = 0;
    if (s7692_rd(0x0A, &pid) == 0 && s7692_rd(0x0B, &ver) == 0 && pid == 0x76 && ver == 0x92) {
        g_sensor_id = 0x7692;
    } else {
        cam_sensor_power(0, 0);
        cam_sensor_power(1, 0x0003FFFFu);
        if (s7739_rd(0x300A, &pid) == 0 && s7739_rd(0x300B, &ver) == 0 && pid == 0x77 && ver == 0x39) {
            g_sensor_id = 0x7739;
        }
    }

    if (g_sensor_id == 0) {
        cam_sensor_power(0, 0);
        return -1;
    }

    /* 5. Pre-fill frame buffers so uncaptured memory is clean dark neutral YUV */
    memset(cam_buf[0], 0x10, CAM_Y_SIZE);
    memset(cam_buf[0] + CAM_Y_SIZE, 0x80, CAM_Y_SIZE);
    memset(cam_buf[1], 0x10, CAM_Y_SIZE);
    memset(cam_buf[1] + CAM_Y_SIZE, 0x80, CAM_Y_SIZE);
    hal_dcache_clean_inv(cam_buf, sizeof(cam_buf));

    /* 6. Reset & Configure CAMIF (0x39900000) */
    CAMIF_REG(0x00) &= ~0xF1u;
    CAMIF_REG(0x10) &= ~1u;
    CAMIF_REG(0x40)  = 0;
    CAMIF_REG(0x44)  = 0;
    CAMIF_REG(0x00) |= 0x1000u;
    hal_udelay(30000);
    for (int t = 0; t < 100 && (CAMIF_REG(0x00) & 0x2000u); t++)
        hal_udelay(1000);
    CAMIF_REG(0x00) &= ~0x1000u;
    hal_udelay(20000);

    /* Input mode 2 = 0x1E (MIPI CSI-2), Output format 1 = planar Y + interleaved UV */
    CAMIF_REG(0x00) |= 0x02u;
    CAMIF_REG(0x10)  = (CAMIF_REG(0x10) & ~0x1Fu) | 0x1Eu;
    CAMIF_REG(0x18)  = (CAMIF_REG(0x18) & ~0x303u) | 0x01u;
    CAMIF_REG(0x20)  = (CAMIF_REG(0x20) & 0xC000C000u) | ((uint32_t)CAM_H << 16) | (uint32_t)CAM_W;
    CAMIF_REG(0x24)  = CAM_W;
    cam_program_slot(0);

    /* 7. Reset & Start Auxiliary MIPI Receiver (0x39A00000) */
    CAMAUX_REG(0x00) |= 0x10u;
    hal_udelay(10000);
    CAMAUX_REG(0x00) &= ~0x10u;
    hal_udelay(10000);
    CAMAUX_REG(0x00) |= 0x02u;
    CAMAUX_REG(0x00) |= 0x01u;
    CAMAUX_REG(0x04)  = 0x98000001u;
    CAMAUX_REG(0x08) &= ~1u;
    CAMAUX_REG(0x14)  = 0xFFFFFFFFu;
    CAMAUX_REG(0x10)  = 0xFFFFFFFFu;

    /* 8. CAMIF interrupt flags & VIC 57 */
    CAMIF_REG(0x00) |= (0x10u | 0x80u | 0x40u | 0x20u | 0x02u);
    hal_irq_register(IRQ_CAMIF, cam_irq_handler);
    hal_irq_set_enable(IRQ_CAMIF, 1);

    /* 9. Initialize & Start Sensor Streaming */
    if (g_sensor_id == 0x7692) {
        s7692_wr(0x12, 0x80); hal_udelay(70000);
        s7692_wr(0x12, 0x80); hal_udelay(70000);
        for (size_t i = 0; i < sizeof(OV7692_INIT) / sizeof(OV7692_INIT[0]); i++)
            s7692_wr(OV7692_INIT[i][0], OV7692_INIT[i][1]);
        hal_udelay(15000);
        s7692_wr(0x0C, 0xD0); /* Nano 5G orientation */
        s7692_wr(0x0E, 0x00); /* Clear sleep bit 3 -> stream start! */
        uint8_t dummy = 0;
        s7692_rd(0x82, &dummy);
        s7692_rd(0x38, &dummy);
    } else {
        s7739_wr(0x3008, 0x82); hal_udelay(100000);
        s7739_wr(0x3008, 0x82); hal_udelay(100000);
        for (size_t i = 0; i < sizeof(OV7739_INIT) / sizeof(OV7739_INIT[0]); i++)
            s7739_wr(OV7739_INIT[i].reg, OV7739_INIT[i].val);
        s7739_wr(0x3818, 0xE0);
        hal_udelay(15000);
        /* Stream start (camera-sensors.md line 98) */
        s7739_wr(0x3212, 0x00);
        s7739_wr(0x4805, 0x10);
        s7739_wr(0x3212, 0x10);
        s7739_wr(0x3212, 0xA0);
        s7739_wr(0x3008, 0x02);
    }

    /* 10. Start CAMIF Capture */
    CAMIF_REG(0x40) &= ~1u;
    CAMIF_REG(0x44) &= ~3u;
    CAMIF_REG(0x00) |= 1u;

    g_camif_id = CAMIF_REG(0x50);
    g_aux_id   = CAMAUX_REG(0x18);
    g_cam_active = 1;
    return 0;
}

void hal_camera_stop(void)
{
    if (!g_cam_active) return;

    hal_irq_set_enable(IRQ_CAMIF, 0);
    CAMIF_REG(0x00) &= ~1u;
    CAMIF_REG(0x40)  = 0;
    CAMIF_REG(0x44)  = 0;
    hal_udelay(10000);

    CAMAUX_REG(0x10) = 0;
    CAMAUX_REG(0x14) = 0;
    CAMAUX_REG(0x04) &= ~1u;
    CAMAUX_REG(0x00) = 0;

    cam_sensor_power(0, 0);

    /* Gate clocks & camera LDO4 back off to save battery (hw_docs/pmu.md line 146) */
    PWRCON0 |= (0x00020000u | 0x00040000u);
    PWRCON3 |= 0x00008000u;
    hal_pmu_wr(0x10u, (uint8_t)(hal_pmu_rd(0x10u) & ~0x20u));

    g_cam_active = 0;
}

void hal_camera_get_status(CameraStatus *st)
{
    st->active    = g_cam_active;
    st->sensor_id = g_sensor_id;
    st->camif_id  = g_camif_id;
    st->aux_id    = g_aux_id;
    st->frames    = g_cam_frames;
    st->overflows = g_cam_overflows;
}

static inline uint16_t yuv_to_rgb565_fx(int Y, int U, int V, int effect)
{
    int c = Y - 16;
    if (c < 0) c = 0;
    int d = U - 128;
    int e = V - 128;

    int r = (298 * c + 409 * e + 128) >> 8;
    int g = (298 * c - 100 * d - 208 * e + 128) >> 8;
    int b = (298 * c + 516 * d + 128) >> 8;
    if (r < 0) r = 0; else if (r > 255) r = 255;
    if (g < 0) g = 0; else if (g > 255) g = 255;
    if (b < 0) b = 0; else if (b > 255) b = 255;

    switch (effect) {
    case CAM_EFFECT_MONO: {
        int l = (r * 77 + g * 150 + b * 29) >> 8;
        r = g = b = l;
        break;
    }
    case CAM_EFFECT_SEPIA: {
        int l = (r * 77 + g * 150 + b * 29) >> 8;
        r = l + 36; if (r > 255) r = 255;
        g = l + 12; if (g > 255) g = 255;
        b = l - 24; if (b < 0) b = 0;
        break;
    }
    case CAM_EFFECT_VINTAGE: {
        /* Warm 2009 iPod Nano film tone */
        r = (r * 275) >> 8; if (r > 255) r = 255;
        g = (g * 250 + 1800) >> 8; if (g > 255) g = 255;
        b = (b * 210 + 3800) >> 8; if (b > 255) b = 255;
        break;
    }
    case CAM_EFFECT_THERMAL: {
        int l = (r * 77 + g * 150 + b * 29) >> 8;
        if (l < 64)       { r = 0;              g = 0;              b = l * 4; }
        else if (l < 128) { r = (l - 64) * 4;   g = 0;              b = 255 - (l - 64) * 2; }
        else if (l < 192) { r = 255;            g = (l - 128) * 4;  b = 0; }
        else              { r = 255;            g = 255;            b = (l - 192) * 4; }
        break;
    }
    case CAM_EFFECT_NEGATIVE:
        r = 255 - r; g = 255 - g; b = 255 - b;
        break;
    default:
        break;
    }

    return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

static inline uint16_t yuv_to_rgb565_fast(int Y, int U, int V)
{
    int c = Y - 16;
    if (c < 0) c = 0;
    int d = U - 128;
    int e = V - 128;

    int y298 = 298 * c + 128;
    int r = (y298 + 409 * e) >> 8;
    int g = (y298 - 100 * d - 208 * e) >> 8;
    int b = (y298 + 516 * d) >> 8;
    if ((unsigned)r > 255u) r = (r < 0) ? 0 : 255;
    if ((unsigned)g > 255u) g = (g < 0) ? 0 : 255;
    if ((unsigned)b > 255u) b = (b < 0) ? 0 : 255;
    return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

static void render_cam_rect(uint16_t *dst_row_base, int dst_stride, int dst_w, int dst_h,
                            int effect, int zoom_idx)
{
    int slot = g_cam_ready_slot;
    if (slot < 0) slot = g_cam_write_slot; /* fallback live peek even before 1st IRQ */

    const uint8_t *y_plane  = &cam_buf[slot][0];
    const uint8_t *uv_plane = &cam_buf[slot][CAM_Y_SIZE];
    uint32_t cur_fr = g_cam_frames;
    if (cur_fr != g_cam_inval_frame || slot != g_cam_inval_slot) {
        hal_dcache_invalidate(cam_buf[slot], CAM_BUF_SIZE);
        g_cam_inval_frame = cur_fr;
        g_cam_inval_slot  = slot;
    }

    /* Hardware camera sensor (640x480) is physically mounted 90 deg CCW inside iPod Nano 5G:
     *   - Sensor X (0..639) runs TOP -> BOTTOM along portrait Y (dy)
     *   - Sensor Y (479..0) runs LEFT -> RIGHT along portrait X (dx)
     * Rotating 90 deg CW yields upright, non-mirrored 480x640 portrait geometry
     * that naturally matches the 240x376 LCD! */
    int crop_sx = CAM_W;
    int crop_sy = (CAM_W * dst_w) / (dst_h ? dst_h : 1);
    if (crop_sy > CAM_H) {
        crop_sy = CAM_H;
        crop_sx = (CAM_H * dst_h) / (dst_w ? dst_w : 1);
    }
    if (zoom_idx == 1) { crop_sx = (crop_sx * 2) / 3; crop_sy = (crop_sy * 2) / 3; }
    else if (zoom_idx == 2) { crop_sx /= 2; crop_sy /= 2; }
    if (crop_sx < 16) crop_sx = 16;
    if (crop_sy < 16) crop_sy = 16;

    int sx0 = (CAM_W - crop_sx) / 2;
    int sy0 = (CAM_H - crop_sy) / 2;

    /* Precompute row/column lookup tables ONCE (eliminates 72,000 software divisions/frame!) */
    int sy_row_off[LCD_W];
    uint16_t sx_map[LCD_H];
    if (dst_w > LCD_W) dst_w = LCD_W;
    if (dst_h > LCD_H) dst_h = LCD_H;
    for (int dx = 0; dx < dst_w; dx++) {
        int sy = sy0 + ((dst_w - 1 - dx) * crop_sy) / dst_w;
        if (sy < 0) sy = 0;
        else if (sy >= CAM_H) sy = CAM_H - 1;
        sy_row_off[dx] = sy * CAM_W;
    }
    for (int dy = 0; dy < dst_h; dy++) {
        int sx = sx0 + (dy * crop_sx) / dst_h;
        if (sx >= CAM_W) sx = CAM_W - 1;
        sx_map[dy] = (uint16_t)sx;
    }

    /* Cache-tiled 16-row 90-deg CW rotation:
     *   - 16 rows of dst = 7.68 KiB (stays 100% hot in ARM11 16 KiB L1 D-cache!)
     *   - Inner loop walks sx sequentially along one contiguous Y/UV sensor line! */
    for (int dy0 = 0; dy0 < dst_h; dy0 += 16) {
        int dy1 = dy0 + 16;
        if (dy1 > dst_h) dy1 = dst_h;
        if (effect == CAM_EFFECT_NORMAL) {
            for (int dx = 0; dx < dst_w; dx++) {
                int off = sy_row_off[dx];
                const uint8_t *yrow  = y_plane + off;
                const uint8_t *uvrow = uv_plane + off;
                uint16_t *col = dst_row_base + dy0 * dst_stride + dx;
                for (int dy = dy0; dy < dy1; dy++) {
                    int sx = sx_map[dy];
                    int uvi = sx & ~1;
                    *col = yuv_to_rgb565_fast(yrow[sx], uvrow[uvi], uvrow[uvi + 1]);
                    col += dst_stride;
                }
            }
        } else {
            for (int dx = 0; dx < dst_w; dx++) {
                int off = sy_row_off[dx];
                const uint8_t *yrow  = y_plane + off;
                const uint8_t *uvrow = uv_plane + off;
                uint16_t *col = dst_row_base + dy0 * dst_stride + dx;
                for (int dy = dy0; dy < dy1; dy++) {
                    int sx = sx_map[dy];
                    int uvi = sx & ~1;
                    *col = yuv_to_rgb565_fx(yrow[sx], uvrow[uvi], uvrow[uvi + 1], effect);
                    col += dst_stride;
                }
            }
        }
    }
}

int hal_camera_render_viewfinder(uint16_t dst[LCD_H][LCD_W], int y_top, int y_bot,
                                 int effect, int zoom_idx)
{
    if (!g_cam_active) return -1;
    /* Poll fallback in case CAMIF frame-ready flag asserted between IRQs */
    uint32_t st40 = CAMIF_REG(0x40);
    if ((st40 & 0x11u) || (CAMIF_REG(0x44) & 0x01u)) {
        hal_irq_disable();
        cam_irq_handler();
        hal_irq_enable();
    }

    if (y_top < 0) y_top = 0;
    if (y_bot > LCD_H) y_bot = LCD_H;
    int h = y_bot - y_top;
    if (h <= 0) return 0;

    render_cam_rect(&dst[y_top][0], LCD_W, LCD_W, h, effect, zoom_idx);
    return (g_cam_frames > 0) ? 1 : 0;
}

int hal_camera_capture_to_buf(uint16_t *dst_240x376, int effect, int zoom_idx)
{
    if (!g_cam_active) return -1;
    render_cam_rect(dst_240x376, LCD_W, LCD_W, LCD_H, effect, zoom_idx);
    return 0;
}
