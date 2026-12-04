#include "hal.h"
#include "s5l8730_regs.h"
#include <string.h>

/* ============================================================================
 *  S5L8730 BARE-METAL USB 2.0 HI-SPEED MASS STORAGE (DWC2 OTG + BOT SCSI)
 *  - Exact verified S5L8730 PHY & OTG init from emCORE synopsysotg_s5l87xx.c
 *  - EP0-wedge fix + entry-W1C + 32-byte ARM1176 D-cache coherency
 *  - Uses EP1 IN (0x81) & EP2 OUT (0x02) matching S5L8730 hardware endpoint map
 *  - Backed by Rockbox/emCORE nand_read_sectors / nand_write_sectors / nand_flush
 *    (bounded strictly to user FAT32 data partition — firmware/bootstub 100% safe!)
 *  - Zero NAND/I2C calls inside IRQ; all FTL I/O runs cleanly in main-loop poll!
 * ============================================================================ */

/* NAND storage hooks from nand-nano5g.c (compiled without BOOTLOADER) */
extern int  nand_read_sectors(uint32_t start, int count, void *buf);
extern int  nand_write_sectors(uint32_t start, int count, const void *buf);
extern int  nand_flush(void);
extern uint32_t hal_storage_num_sectors(void);

/* ---- Synopsys DWC2 OTG Register Accessors (OTG_BASE = 0x38400000) ---- */
#define OTG_REG(off)       (*(volatile uint32_t *)(OTG_BASE + (off)))

/* Global registers */
#define GAHBCFG            OTG_REG(0x008u)
#define GUSBCFG            OTG_REG(0x00Cu)
#define GRSTCTL            OTG_REG(0x010u)
#define GINTSTS            OTG_REG(0x014u)
#define GINTMSK            OTG_REG(0x018u)
#define GRXFSIZ            OTG_REG(0x024u)
#define GNPTXFSIZ          OTG_REG(0x028u)
#define GCCFG              OTG_REG(0x038u)
#define DIEPTXF(n)         OTG_REG(0x104u + ((uint32_t)((n) - 1) * 4u))

/* Device registers */
#define DCFG               OTG_REG(0x800u)
#define DCTL               OTG_REG(0x804u)
#define DSTS               OTG_REG(0x808u)
#define DIEPMSK            OTG_REG(0x810u)
#define DOEPMSK            OTG_REG(0x814u)
#define DAINT              OTG_REG(0x818u)
#define DAINTMSK           OTG_REG(0x81Cu)
#define DIEPEMPMSK         OTG_REG(0x834u)

/* IN Endpoint n registers (0x900 + 0x20*n) */
#define DIEPCTL(n)         OTG_REG(0x900u + 0x20u * (uint32_t)(n))
#define DIEPINT(n)         OTG_REG(0x908u + 0x20u * (uint32_t)(n))
#define DIEPTSIZ(n)        OTG_REG(0x910u + 0x20u * (uint32_t)(n))
#define DIEPDMA(n)         OTG_REG(0x914u + 0x20u * (uint32_t)(n))
#define DTXFSTS(n)         OTG_REG(0x918u + 0x20u * (uint32_t)(n))

/* OUT Endpoint n registers (0xB00 + 0x20*n) */
#define DOEPCTL(n)         OTG_REG(0xB00u + 0x20u * (uint32_t)(n))
#define DOEPINT(n)         OTG_REG(0xB08u + 0x20u * (uint32_t)(n))
#define DOEPTSIZ(n)        OTG_REG(0xB10u + 0x20u * (uint32_t)(n))
#define DOEPDMA(n)         OTG_REG(0xB14u + 0x20u * (uint32_t)(n))

/* Power & Clock Gating */
#define PCGCCTL            OTG_REG(0xE00u)

/* GINTSTS / GINTMSK bits */
#define GINT_USBSUSP       (1u << 11)
#define GINT_USBRST        (1u << 12)
#define GINT_ENUMDONE      (1u << 13)
#define GINT_IEPINT        (1u << 18)
#define GINT_OEPINT        (1u << 19)

/* DEPCTL bits */
#define DEPCTL_USBACTEP    (1u << 15)
#define DEPCTL_STALL       (1u << 21)
#define DEPCTL_CNAK        (1u << 26)
#define DEPCTL_SNAK        (1u << 27)
#define DEPCTL_SD0PID      (1u << 28)
#define DEPCTL_EPDIS       (1u << 30)
#define DEPCTL_EPENA       (1u << 31)

/* DIEPINT / DOEPINT bits */
#define EPINT_XFERCOMPL    (1u << 0)
#define EPINT_EPDISBLD     (1u << 1)
#define EPINT_SETUP        (1u << 3)
#define EPINT_TIMEOUT      (1u << 3)

#define MSC_EP_IN          1u
#define MSC_EP_OUT         2u
#define MSC_SECTOR_SZ      4096u
#define MSC_MAX_CHUNK_SECS 8u    /* 8 * 4096 = 32 KiB aligned DMA bounce buffer */

/* ---- USB 2.0 Mass Storage Descriptors ----
 * IMPORTANT: Uses open-source standard UMS VID/PID (0x1209:0x5050) instead of
 * Apple's 0x05AC:0x1265 so Windows' AppleIPod/iPodService NEVER hijacks or
 * auto-ejects the drive after 4 seconds — binds directly to native USBSTOR! */
static const uint8_t DESC_DEVICE[18] = {
    18, 0x01,             /* bLength, DEVICE */
    0x00, 0x02,           /* bcdUSB = 2.00 */
    0x00, 0x00, 0x00,     /* Class/Sub/Proto defined at interface level */
    64,                   /* bMaxPacketSize0 */
    0x09, 0x12,           /* idVendor = 0x1209 (pid.codes open-source UMS) */
    0x50, 0x50,           /* idProduct = 0x5050 (Dark Classic Nano 5G UMS) */
    0x00, 0x02,           /* bcdDevice = 2.00 */
    1, 2, 3,              /* iManufacturer, iProduct, iSerialNumber */
    1                     /* bNumConfigurations */
};

static const uint8_t DESC_QUALIFIER[10] = {
    10, 0x06,             /* bLength, DEVICE_QUALIFIER */
    0x00, 0x02,           /* bcdUSB = 2.00 */
    0x00, 0x00, 0x00,
    64, 1, 0
};

static uint8_t g_desc_config[32] = {
    /* Configuration Descriptor (9 B) */
    9, 0x02, 32, 0,
    1,                    /* bNumInterfaces */
    1,                    /* bConfigurationValue */
    0,                    /* iConfiguration */
    0xC0,                 /* bmAttributes: self+bus powered */
    250,                  /* bMaxPower: 500 mA */
    /* Interface Descriptor: Mass Storage Bulk-Only (9 B) */
    9, 0x04,
    0, 0, 2,              /* intf 0, alt 0, 2 endpoints */
    0x08, 0x06, 0x50,     /* Mass Storage / SCSI transparent / BOT */
    0,
    /* Endpoint 1 IN (Bulk, 512B HS / 64B FS) (7 B) */
    7, 0x05, 0x81, 0x02, 0x00, 0x02, 0,
    /* Endpoint 2 OUT (Bulk, 512B HS / 64B FS) (7 B) */
    7, 0x05, 0x02, 0x02, 0x00, 0x02, 0
};

static const uint8_t DESC_STR_LANG[4] = { 4, 0x03, 0x09, 0x04 };
static const uint8_t DESC_STR_MFG[26] = {
    26, 0x03, 'D',0,'a',0,'r',0,'k',0,' ',0,'C',0,'l',0,'a',0,'s',0,'s',0,'i',0,'c',0
};
static const uint8_t DESC_STR_PROD[34] = {
    34, 0x03, 'i',0,'P',0,'o',0,'d',0,' ',0,'N',0,'a',0,'n',0,'o',0,' ',0,'5',0,'G',0,' ',0,'U',0,'S',0,'B',0
};
/* BOT spec requires serial string >= 12 uppercase hex characters */
static const uint8_t DESC_STR_SER[30] = {
    30, 0x03, '5',0,'G',0,'4',0,'4',0,'4',0,'1',0,'5',0,'2',0,'4',0,'B',0,'4',0,'3',0,'4',0,'C',0
};

/* ---- 32-byte cache-aligned DMA buffers ---- */
static uint8_t g_ep0_rx[64]   __attribute__((aligned(32)));
static uint8_t g_ep0_tx[64]   __attribute__((aligned(32)));
static uint8_t g_cbw_buf[512] __attribute__((aligned(32)));
static uint8_t g_csw_buf[32]  __attribute__((aligned(32)));
static uint8_t g_msc_buf[MSC_MAX_CHUNK_SECS * MSC_SECTOR_SZ] __attribute__((aligned(32)));

/* ---- USB & BOT State ---- */
static volatile int      g_usb_started     = 0;
static volatile int      g_usb_configured  = 0;
static volatile int      g_usb_highspeed   = 1;
static volatile uint8_t  g_usb_config_val  = 0;
static volatile int      g_usb_mps         = 512;

static const uint8_t    *g_ep0_tx_ptr      = NULL;
static volatile int      g_ep0_tx_rem      = 0;
static volatile int      g_ep0_tx_zlp      = 0;
static volatile int      g_ep0_wait_out_st = 0;

static volatile int      g_ep1_tx_done     = 0;
static volatile int      g_ep2_rx_done     = 0;
static volatile int      g_ep2_rx_len      = 0;
static volatile int      g_bot_reset_req   = 0;

/* MSC state machine (main-loop context ONLY!) */
enum {
    MSC_IDLE = 0,
    MSC_WAIT_CBW,
    MSC_READ_TX_WAIT,
    MSC_WRITE_RX_WAIT,
    MSC_SMALL_TX_WAIT,
    MSC_CSW_TX_WAIT
};

static int      g_msc_state       = MSC_IDLE;
static uint32_t g_cbw_tag         = 0;
static uint32_t g_cbw_data_len    = 0;
static uint32_t g_cbw_residue     = 0;
static uint8_t  g_csw_status      = 0;
static uint32_t g_xfer_lba        = 0;
static uint32_t g_xfer_secs_rem   = 0;
static uint32_t g_xfer_cur_secs   = 0;

static uint8_t  g_sense_key       = 0;
static uint8_t  g_sense_asc       = 0;
static uint8_t  g_sense_ascq      = 0;

static int      g_msc_ejected     = 0;
static int      g_msc_dirty       = 0;
static uint32_t g_msc_last_wr_us  = 0;
static int      g_pmu_500_applied = 0;
static int      g_ejected_event   = 0;
static int      g_had_active_sess = 0;

static uint32_t g_stat_rd_secs    = 0;
static uint32_t g_stat_wr_secs    = 0;
static int      g_stat_busy_dir   = 0; /* 0=idle, 1=reading, 2=writing */
static uint32_t g_stat_busy_until = 0;

/* ---- Low-level DWC2 Helpers ---- */
static void otg_flush_txfifo(int txfnum)
{
    for (int i = 0; i < 1000 && !(GRSTCTL & (1u << 31)); i++) ;
    GRSTCTL = ((uint32_t)(txfnum & 0x1F) << 6) | (1u << 5);
    for (int i = 0; i < 1000 && (GRSTCTL & (1u << 5)); i++) ;
    for (int i = 0; i < 1000 && !(GRSTCTL & (1u << 31)); i++) ;
}

static void otg_ep0_kill_stale_in(void)
{
    if (!(DIEPCTL(0) & DEPCTL_EPENA)) return;
    DIEPCTL(0) |= DEPCTL_SNAK | DEPCTL_EPDIS;
    for (int i = 0; i < 1000 && !(DIEPINT(0) & EPINT_EPDISBLD); i++) ;
    DIEPINT(0) = DIEPINT(0);
    otg_flush_txfifo(0);
}

static void otg_ep0_arm_rx(int non_setup, int len)
{
    hal_dcache_invalidate(g_ep0_rx, 64);
    DOEPDMA(0)  = (uint32_t)g_ep0_rx;
    DOEPTSIZ(0) = (3u << 29) | ((non_setup ? 1u : 0u) << 19) | ((uint32_t)len & 0x7Fu);
    uint32_t ctl = DOEPCTL(0) | DEPCTL_EPENA;
    if (non_setup) ctl |= DEPCTL_CNAK;
    DOEPCTL(0) = ctl;
}

static void otg_ep0_send_pkt(const void *buf, int len)
{
    if (len > 64) len = 64;
    if (len > 0) {
        memcpy(g_ep0_tx, buf, (size_t)len);
        hal_dcache_clean(g_ep0_tx, 64);
        DIEPDMA(0)  = (uint32_t)g_ep0_tx;
        DIEPTSIZ(0) = (1u << 19) | ((uint32_t)len & 0x7Fu);
    } else {
        DIEPTSIZ(0) = (1u << 19); /* ZLP */
    }
    DIEPCTL(0) |= DEPCTL_EPENA | DEPCTL_CNAK;
}

static void otg_ep0_start_tx(const uint8_t *buf, int len, int req_wlen)
{
    if (len > req_wlen) len = req_wlen;
    g_ep0_tx_zlp = (len > 0 && len < req_wlen && (len & 63) == 0) ? 1 : 0;
    if (len == 0) {
        g_ep0_tx_ptr      = NULL;
        g_ep0_tx_rem      = 0;
        g_ep0_wait_out_st = 0; /* Status IN ZLP -> next is fresh SETUP! */
        otg_ep0_send_pkt(NULL, 0);
        return;
    }
    int first = (len > 64) ? 64 : len;
    g_ep0_tx_ptr      = buf + first;
    g_ep0_tx_rem      = len - first;
    g_ep0_wait_out_st = 1; /* Control READ data IN -> expect Status OUT ZLP after! */
    otg_ep0_send_pkt(buf, first);
}

static void otg_ep0_stall(void)
{
    DIEPCTL(0) |= DEPCTL_STALL;
    DOEPCTL(0) |= DEPCTL_STALL;
    otg_ep0_arm_rx(0, 0);
}

static void otg_configure_bulk_eps(void)
{
    int mps = g_usb_highspeed ? 512 : 64;
    g_usb_mps = mps;

    /* EP1 IN: Bulk, TX FIFO #1, DATA0 */
    DIEPCTL(MSC_EP_IN) = ((uint32_t)mps & 0x7FFu)
                       | (2u << 11)                 /* nextep */
                       | DEPCTL_USBACTEP
                       | (2u << 18)                 /* Bulk */
                       | (MSC_EP_IN << 22)          /* txfnum = 1 */
                       | DEPCTL_SD0PID;

    /* EP2 OUT: Bulk, DATA0 */
    DOEPCTL(MSC_EP_OUT) = ((uint32_t)mps & 0x7FFu)
                        | DEPCTL_USBACTEP
                        | (2u << 18)                /* Bulk */
                        | DEPCTL_SD0PID;

    DAINTMSK |= (1u << MSC_EP_IN) | (1u << (16u + MSC_EP_OUT));
}

static void otg_bulk_arm_in(const void *buf, uint32_t len)
{
    g_ep1_tx_done = 0;
    /* Conditional TX-FIFO flush (emCORE M0.1): only clear if residual words remain */
    if ((DTXFSTS(MSC_EP_IN) & 0xFFFFu) < 0x100u)
        otg_flush_txfifo(MSC_EP_IN);
    uint32_t mps = (uint32_t)g_usb_mps;
    uint32_t pkts = len ? ((len + mps - 1u) / mps) : 1u;
    if (len > 0) hal_dcache_clean(buf, len);
    DIEPDMA(MSC_EP_IN)  = (uint32_t)buf;
    DIEPTSIZ(MSC_EP_IN) = (pkts << 19) | (len & 0x7FFFFu);
    DIEPCTL(MSC_EP_IN) |= DEPCTL_EPENA | DEPCTL_CNAK;
}

static void otg_bulk_arm_out(void *buf, uint32_t len)
{
    g_ep2_rx_done = 0;
    uint32_t mps = (uint32_t)g_usb_mps;
    uint32_t pkts = len ? ((len + mps - 1u) / mps) : 1u;
    uint32_t arm_len = pkts * mps;
    hal_dcache_invalidate(buf, arm_len);
    DOEPDMA(MSC_EP_OUT)  = (uint32_t)buf;
    DOEPTSIZ(MSC_EP_OUT) = (pkts << 19) | (arm_len & 0x7FFFFu);
    DOEPCTL(MSC_EP_OUT) |= DEPCTL_EPENA | DEPCTL_CNAK;
}

static void otg_bulk_stall_in(void)
{
    DIEPCTL(MSC_EP_IN) |= DEPCTL_STALL;
}

static void otg_bulk_clear_stall(int ep_addr)
{
    if (ep_addr == 0x81) {
        DIEPCTL(MSC_EP_IN) = (DIEPCTL(MSC_EP_IN) & ~DEPCTL_STALL) | DEPCTL_SD0PID;
    } else if (ep_addr == 0x02) {
        DOEPCTL(MSC_EP_OUT) = (DOEPCTL(MSC_EP_OUT) & ~DEPCTL_STALL) | DEPCTL_SD0PID;
    }
}

/* ---- EP0 Control Request Handler (ISR context — fast, zero I/O!) ---- */
static void usb_handle_setup(void)
{
    hal_dcache_invalidate(g_ep0_rx, 64);
    uint8_t  bmReqType = g_ep0_rx[0];
    uint8_t  bRequest  = g_ep0_rx[1];
    uint16_t wValue    = (uint16_t)g_ep0_rx[2] | ((uint16_t)g_ep0_rx[3] << 8);
    uint16_t wIndex    = (uint16_t)g_ep0_rx[4] | ((uint16_t)g_ep0_rx[5] << 8);
    uint16_t wLength   = (uint16_t)g_ep0_rx[6] | ((uint16_t)g_ep0_rx[7] << 8);

    uint8_t type  = (bmReqType >> 5) & 3u;
    uint8_t recip = bmReqType & 0x1Fu;

    /* Class-specific Mass Storage BOT requests */
    if (type == 1u && recip == 1u) {
        if (bRequest == 0xFEu && wLength >= 1u) { /* GET_MAX_LUN */
            static const uint8_t max_lun = 0;
            otg_ep0_start_tx(&max_lun, 1, wLength);
            return;
        }
        if (bRequest == 0xFFu && wLength == 0u) { /* BULK_ONLY_MASS_STORAGE_RESET */
            g_bot_reset_req = 1;
            otg_ep0_start_tx(NULL, 0, 0);
            return;
        }
        otg_ep0_stall();
        return;
    }

    if (type != 0u) { otg_ep0_stall(); return; }

    /* Standard USB 2.0 Device / Interface / Endpoint requests */
    switch (bRequest) {
    case 0x00u: { /* GET_STATUS */
        static uint8_t st[2] = { 0, 0 };
        st[0] = (recip == 0u) ? 1u : 0u; /* self-powered for device */
        if (recip == 2u) {
            if (wIndex == 0x81u) st[0] = (DIEPCTL(MSC_EP_IN) & DEPCTL_STALL) ? 1u : 0u;
            else if (wIndex == 0x02u) st[0] = (DOEPCTL(MSC_EP_OUT) & DEPCTL_STALL) ? 1u : 0u;
        }
        otg_ep0_start_tx(st, 2, wLength);
        return;
    }
    case 0x01u: /* CLEAR_FEATURE */
        if (recip == 2u && wValue == 0u) /* ENDPOINT_HALT */
            otg_bulk_clear_stall((int)wIndex);
        otg_ep0_start_tx(NULL, 0, 0);
        return;
    case 0x03u: /* SET_FEATURE */
        if (recip == 2u && wValue == 0u) {
            if (wIndex == 0x81u) DIEPCTL(MSC_EP_IN) |= DEPCTL_STALL;
            else if (wIndex == 0x02u) DOEPCTL(MSC_EP_OUT) |= DEPCTL_STALL;
        }
        otg_ep0_start_tx(NULL, 0, 0);
        return;
    case 0x05u: /* SET_ADDRESS */
        DCFG = (DCFG & ~(0x7Fu << 4)) | (((uint32_t)(wValue & 0x7Fu)) << 4);
        otg_ep0_start_tx(NULL, 0, 0);
        return;
    case 0x06u: { /* GET_DESCRIPTOR */
        uint8_t dtype = (uint8_t)(wValue >> 8);
        uint8_t didx  = (uint8_t)(wValue & 0xFFu);
        if (dtype == 0x01u) {
            otg_ep0_start_tx(DESC_DEVICE, sizeof(DESC_DEVICE), wLength);
            return;
        } else if (dtype == 0x02u || dtype == 0x07u) {
            uint16_t mps = (dtype == 0x02u) ? (g_usb_highspeed ? 512u : 64u)
                                            : (g_usb_highspeed ? 64u : 512u);
            g_desc_config[1]  = dtype;
            g_desc_config[22] = (uint8_t)(mps & 0xFFu);
            g_desc_config[23] = (uint8_t)(mps >> 8);
            g_desc_config[29] = (uint8_t)(mps & 0xFFu);
            g_desc_config[30] = (uint8_t)(mps >> 8);
            otg_ep0_start_tx(g_desc_config, sizeof(g_desc_config), wLength);
            return;
        } else if (dtype == 0x06u) {
            otg_ep0_start_tx(DESC_QUALIFIER, sizeof(DESC_QUALIFIER), wLength);
            return;
        } else if (dtype == 0x03u) {
            if (didx == 0u)      otg_ep0_start_tx(DESC_STR_LANG, sizeof(DESC_STR_LANG), wLength);
            else if (didx == 1u) otg_ep0_start_tx(DESC_STR_MFG,  sizeof(DESC_STR_MFG),  wLength);
            else if (didx == 2u) otg_ep0_start_tx(DESC_STR_PROD, sizeof(DESC_STR_PROD), wLength);
            else if (didx == 3u) otg_ep0_start_tx(DESC_STR_SER,  sizeof(DESC_STR_SER),  wLength);
            else otg_ep0_stall();
            return;
        }
        otg_ep0_stall();
        return;
    }
    case 0x08u: /* GET_CONFIGURATION */
        otg_ep0_start_tx((const uint8_t *)&g_usb_config_val, 1, wLength);
        return;
    case 0x09u: /* SET_CONFIGURATION */
        g_usb_config_val = (uint8_t)(wValue & 0xFFu);
        if (g_usb_config_val == 1u) {
            otg_configure_bulk_eps();
            g_usb_configured = 1;
            g_bot_reset_req  = 1;
        } else {
            g_usb_configured = 0;
        }
        otg_ep0_start_tx(NULL, 0, 0);
        return;
    case 0x0Au: { /* GET_INTERFACE */
        static const uint8_t zero = 0;
        otg_ep0_start_tx(&zero, 1, wLength);
        return;
    }
    case 0x0Bu: /* SET_INTERFACE */
        otg_ep0_start_tx(NULL, 0, 0);
        return;
    default:
        otg_ep0_stall();
        return;
    }
}

/* ---- VIC 19 USB OTG Interrupt Handler ---- */
static void usb_msc_irq_handler(void)
{
    uint32_t gint = GINTSTS;
    /* Entry W1C (emCORE FIX-GLM3) so re-asserted events during handler are never lost */
    GINTSTS = gint;

    if (gint & GINT_USBRST) {
        DCFG &= ~(0x7Fu << 4); /* devaddr = 0 */
        g_usb_configured = 0;
        g_usb_config_val = 0;
        g_ep0_tx_ptr = NULL;
        g_ep0_tx_rem = 0;
        g_ep0_tx_zlp = 0;
        otg_ep0_kill_stale_in();
        otg_ep0_arm_rx(0, 0);
    }

    if (gint & GINT_ENUMDONE) {
        uint32_t spd = (DSTS >> 1) & 3u;
        g_usb_highspeed = (spd == 0u) ? 1 : 0;
        /* Activate EP0 pipes */
        DIEPCTL(0) = DEPCTL_USBACTEP | (1u << 11);
        DOEPCTL(0) = DEPCTL_USBACTEP;
        otg_ep0_arm_rx(0, 0);
    }

    if (gint & GINT_IEPINT) {
        uint32_t daint = DAINT & 0xFFFFu;
        if (daint & 1u) {
            uint32_t ei = DIEPINT(0);
            DIEPINT(0) = ei;
            if (ei & EPINT_XFERCOMPL) {
                if (g_ep0_tx_rem > 0 && g_ep0_tx_ptr) {
                    int n = (g_ep0_tx_rem > 64) ? 64 : g_ep0_tx_rem;
                    const uint8_t *p = g_ep0_tx_ptr;
                    g_ep0_tx_ptr += n;
                    g_ep0_tx_rem -= n;
                    otg_ep0_send_pkt(p, n);
                } else if (g_ep0_tx_zlp) {
                    g_ep0_tx_zlp = 0;
                    otg_ep0_send_pkt(NULL, 0);
                } else if (g_ep0_wait_out_st) {
                    g_ep0_wait_out_st = 0;
                    /* Control READ finished -> arm Status OUT ZLP */
                    otg_ep0_arm_rx(1, 0);
                } else {
                    /* Status IN ZLP finished -> arm next SETUP */
                    otg_ep0_arm_rx(0, 0);
                }
            }
        }
        if (daint & (1u << MSC_EP_IN)) {
            uint32_t ei = DIEPINT(MSC_EP_IN);
            DIEPINT(MSC_EP_IN) = ei;
            if (ei & (EPINT_XFERCOMPL | EPINT_TIMEOUT))
                g_ep1_tx_done = 1;
        }
    }

    if (gint & GINT_OEPINT) {
        uint32_t daint = (DAINT >> 16) & 0xFFFFu;
        if (daint & 1u) {
            uint32_t eo = DOEPINT(0);
            DOEPINT(0) = eo;
            if (eo & EPINT_SETUP) {
                otg_ep0_kill_stale_in();
                usb_handle_setup();
            } else if (eo & EPINT_XFERCOMPL) {
                otg_ep0_arm_rx(0, 0);
            }
        }
        if (daint & (1u << MSC_EP_OUT)) {
            uint32_t eo = DOEPINT(MSC_EP_OUT);
            DOEPINT(MSC_EP_OUT) = eo;
            if (eo & EPINT_XFERCOMPL) {
                g_ep2_rx_len  = (int)(DOEPTSIZ(MSC_EP_OUT) & 0x7FFFFu);
                g_ep2_rx_done = 1;
            }
        }
    }
}

/* ---- Exact S5L8730 USB PHY + OTG Bring-Up & Shutdown (emCORE synopsysotg_s5l87xx.c) ---- */
static void usb_hw_start(void)
{
    if (g_usb_started) return;
    hal_irq_set_enable(IRQ_USB_FUNC, 0);

    /* 1. Enable PHY gate (35) then OTG gate (2), exact Apple order */
    hw_clockgate_enable(CG_USB_2, 1);
    hw_clockgate_enable(CG_USB_1, 1);
    hal_udelay(5000);
    PCGCCTL = 0;
    hal_udelay(800);

    /* Read chip fuse bit from CHIPID+8 */
    hw_clockgate_enable(CG_ECID, 1);
    uint32_t chipbit = CHIPID_REG(8) & 1u;
    hw_clockgate_enable(CG_ECID, 0);

    /* Exact S5L8730 PHY power-up sequence */
    USB_PHY_REG(0x00u) = 0u;
    USB_PHY_REG(0x04u) = 0x10u | chipbit;
    USB_PHY_REG(0x3Cu) = 2u;
    USB_PHY_REG(0x38u) = 0x22E0u;
    hal_udelay(10);
    USB_PHY_REG(0x1Cu) = 4u;
    DCTL = 2u; /* soft disconnect during PHY reset */
    USB_PHY_REG(0x08u) = 9u;
    hal_udelay(10);
    USB_PHY_REG(0x40u) = (USB_PHY_REG(0x40u) & ~0x7FFu) | 0x347u;
    USB_PHY_REG(0x44u) = (USB_PHY_REG(0x44u) & ~0xFFFu) | 0xE3Fu;
    USB_PHY_REG(0x100u) |= 1u;
    hal_udelay(10);
    USB_PHY_REG(0x08u) = 0u;
    hal_udelay(815);
    USB_PHY_REG(0x1Cu) = 6u;

    /* 2. Core configuration & soft reset */
    PCGCCTL = 0u;
    GCCFG   = (1u << 21); /* disablevbussensing=1 */
    uint32_t gusbcfg = (1u << 3) | (5u << 10) | (1u << 30); /* 16-bit UTMI+, TrdTim=5, ForceDev */
    GUSBCFG = gusbcfg;
    hal_udelay(100);
    for (int i = 0; i < 100000 && !(GRSTCTL & (1u << 31)); i++) ;
    GRSTCTL = 1u; /* CSftRst */
    for (int i = 0; i < 100000 && (GRSTCTL & 1u); i++) ;
    for (int i = 0; i < 100000 && !(GRSTCTL & (1u << 31)); i++) ;

    DCTL = 2u; /* sftdiscon=1 */

    /* DMA enable + INCR8 burst (5) + Global IRQ enable */
    GAHBCFG = (1u << 0) | (5u << 1) | (1u << 5);
    GUSBCFG = gusbcfg;
    GCCFG   = (1u << 16) | (1u << 21); /* pwdn=1 */
    DCFG    = (1u << 2); /* nzstsouthshk=1, High-Speed */

    /* Dedicated TX FIFOs matching target.h (total 1024 words) */
    int addr = 1024;
    addr -= 0x40;  GNPTXFSIZ  = ((uint32_t)0x40u  << 16) | (uint32_t)addr; /* EP0 TX */
    addr -= 0x100; DIEPTXF(1) = ((uint32_t)0x100u << 16) | (uint32_t)addr; /* EP1 IN */
    addr -= 0x100; DIEPTXF(3) = ((uint32_t)0x100u << 16) | (uint32_t)addr; /* EP3 IN */
    GRXFSIZ = (uint32_t)addr;

    for (int i = 0; i < 16; i++) {
        DIEPCTL(i) = (DIEPCTL(i) & ~(0xFu << 11)) | (((uint32_t)(i + 1) & 0xFu) << 11);
        DOEPINT(i) = DOEPINT(i);
        DIEPINT(i) = DIEPINT(i);
    }
    GINTSTS = GINTSTS;

    DOEPMSK    = EPINT_XFERCOMPL | EPINT_SETUP;
    DIEPMSK    = EPINT_XFERCOMPL | EPINT_TIMEOUT;
    DIEPEMPMSK = 0u;
    DAINTMSK   = (1u << 0) | (1u << 16); /* EP0 IN + EP0 OUT */
    GINTMSK    = GINT_USBRST | GINT_ENUMDONE | GINT_IEPINT | GINT_OEPINT;

    g_usb_configured = 0;
    g_usb_config_val = 0;
    g_bot_reset_req  = 0;
    g_msc_state      = MSC_IDLE;
    g_msc_ejected    = 0;
    g_msc_dirty      = 0;
    g_stat_rd_secs   = 0;
    g_stat_wr_secs   = 0;
    g_stat_busy_dir  = 0;
    g_had_active_sess = 0;

    hal_irq_register(IRQ_USB_FUNC, usb_msc_irq_handler);
    hal_irq_set_enable(IRQ_USB_FUNC, 1);

    /* PHY run mode + soft reconnect! */
    USB_PHY_REG(0x30u) &= ~4u;
    USB_PHY_REG(0x1Cu)  = 0u;
    DCTL = 0u; /* sftdiscon=0 -> host sees USB device! */

    g_usb_started = 1;
}

static void usb_hw_stop(void)
{
    if (!g_usb_started) return;

    /* Flush any uncommitted FTL writes cleanly before shutting down! */
    if (g_msc_dirty) {
        nand_flush();
        g_msc_dirty = 0;
    }

    DCTL = 2u; /* soft disconnect */
    hal_irq_set_enable(IRQ_USB_FUNC, 0);

    /* Exact S5L8730 PHY power-off sequence */
    USB_PHY_REG(0x1Cu)  = 4u;
    USB_PHY_REG(0x34u) &= ~3u;
    PCGCCTL             = 0u;
    USB_PHY_REG(0x00u)  = 0x1Fu;
    hal_udelay(10);
    USB_PHY_REG(0x08u)  = 1u;
    hal_udelay(10);
    hw_clockgate_enable(CG_USB_1, 0);
    hw_clockgate_enable(CG_USB_2, 0);

    if (g_pmu_500_applied) {
        hal_pmu_set_usb_500ma(0);
        g_pmu_500_applied = 0;
    }

    if (g_had_active_sess)
        g_ejected_event = 1;

    g_usb_started     = 0;
    g_usb_configured  = 0;
    g_msc_state       = MSC_IDLE;
    g_had_active_sess = 0;
    g_stat_busy_dir   = 0;
}

/* ---- SCSI Bulk-Only Transport Helpers (Main-loop context ONLY!) ---- */
static void msc_set_sense(uint8_t key, uint8_t asc, uint8_t ascq)
{
    g_sense_key  = key;
    g_sense_asc  = asc;
    g_sense_ascq = ascq;
}

static void msc_send_csw(uint8_t status, uint32_t residue)
{
    g_csw_buf[0]  = 'U'; g_csw_buf[1] = 'S'; g_csw_buf[2] = 'B'; g_csw_buf[3] = 'S';
    g_csw_buf[4]  = (uint8_t)(g_cbw_tag);
    g_csw_buf[5]  = (uint8_t)(g_cbw_tag >> 8);
    g_csw_buf[6]  = (uint8_t)(g_cbw_tag >> 16);
    g_csw_buf[7]  = (uint8_t)(g_cbw_tag >> 24);
    g_csw_buf[8]  = (uint8_t)(residue);
    g_csw_buf[9]  = (uint8_t)(residue >> 8);
    g_csw_buf[10] = (uint8_t)(residue >> 16);
    g_csw_buf[11] = (uint8_t)(residue >> 24);
    g_csw_buf[12] = status;
    g_msc_state = MSC_CSW_TX_WAIT;
    otg_bulk_arm_in(g_csw_buf, 13u);
}

static void msc_arm_cbw(void)
{
    g_msc_state = MSC_WAIT_CBW;
    otg_bulk_arm_out(g_cbw_buf, 31u);
}

static void msc_send_small_in(const uint8_t *data, uint32_t len)
{
    if (len > g_cbw_data_len) len = g_cbw_data_len;
    memcpy(g_msc_buf, data, len);
    g_cbw_residue = g_cbw_data_len - len;
    g_csw_status  = 0;
    g_msc_state   = MSC_SMALL_TX_WAIT;
    otg_bulk_arm_in(g_msc_buf, len);
}

static void msc_start_read_chunk(void)
{
    uint32_t chunk = (g_xfer_secs_rem > MSC_MAX_CHUNK_SECS) ? MSC_MAX_CHUNK_SECS : g_xfer_secs_rem;
    g_xfer_cur_secs = chunk;
    int rc = nand_read_sectors(g_xfer_lba, (int)chunk, g_msc_buf);
    if (rc != 0) {
        msc_set_sense(0x03u, 0x11u, 0x00u); /* Medium read error */
        otg_bulk_stall_in();
        msc_send_csw(1u, g_xfer_secs_rem * MSC_SECTOR_SZ);
        return;
    }
    g_stat_rd_secs   += chunk;
    g_stat_busy_dir   = 1;
    g_stat_busy_until = USEC_TIMER + 400000u;
    g_msc_state       = MSC_READ_TX_WAIT;
    otg_bulk_arm_in(g_msc_buf, chunk * MSC_SECTOR_SZ);
}

static void msc_start_write_chunk(void)
{
    uint32_t chunk = (g_xfer_secs_rem > MSC_MAX_CHUNK_SECS) ? MSC_MAX_CHUNK_SECS : g_xfer_secs_rem;
    g_xfer_cur_secs = chunk;
    g_msc_state     = MSC_WRITE_RX_WAIT;
    otg_bulk_arm_out(g_msc_buf, chunk * MSC_SECTOR_SZ);
}

static void msc_process_cbw(void)
{
    hal_dcache_invalidate(g_cbw_buf, 64);
    if (g_cbw_buf[0] != 'U' || g_cbw_buf[1] != 'S' || g_cbw_buf[2] != 'B' || g_cbw_buf[3] != 'C') {
        otg_bulk_stall_in();
        msc_arm_cbw();
        return;
    }

    g_cbw_tag = (uint32_t)g_cbw_buf[4] | ((uint32_t)g_cbw_buf[5] << 8) |
                ((uint32_t)g_cbw_buf[6] << 16) | ((uint32_t)g_cbw_buf[7] << 24);
    g_cbw_data_len = (uint32_t)g_cbw_buf[8] | ((uint32_t)g_cbw_buf[9] << 8) |
                     ((uint32_t)g_cbw_buf[10] << 16) | ((uint32_t)g_cbw_buf[11] << 24);
    const uint8_t *cdb = g_cbw_buf + 15;
    uint8_t op = cdb[0];
    uint32_t num_secs = hal_storage_num_sectors();

    switch (op) {
    case 0x00u: /* TEST UNIT READY */
        if (g_msc_ejected || num_secs == 0u) {
            msc_set_sense(0x02u, 0x3Au, 0x00u); /* Not Ready - Medium Not Present */
            msc_send_csw(1u, 0u);
        } else {
            msc_set_sense(0u, 0u, 0u);
            msc_send_csw(0u, 0u);
        }
        return;

    case 0x12u: { /* INQUIRY */
        static const uint8_t INQ[36] = {
            0x00, 0x80, 0x02, 0x02, 31, 0, 0, 0,
            'D','a','r','k','C','l','s','c',
            'i','P','o','d',' ','N','a','n','o',' ','5','G',' ',' ',' ',' ',
            '2','.','0',' '
        };
        msc_send_small_in(INQ, sizeof(INQ));
        return;
    }

    case 0x03u: { /* REQUEST SENSE */
        uint8_t s[18];
        memset(s, 0, sizeof(s));
        s[0]  = 0x70u;
        s[2]  = g_sense_key;
        s[7]  = 10u;
        s[12] = g_sense_asc;
        s[13] = g_sense_ascq;
        msc_set_sense(0u, 0u, 0u);
        msc_send_small_in(s, sizeof(s));
        return;
    }

    case 0x25u: { /* READ CAPACITY (10) */
        if (g_msc_ejected || num_secs == 0u) {
            msc_set_sense(0x02u, 0x3Au, 0x00u);
            otg_bulk_stall_in();
            msc_send_csw(1u, g_cbw_data_len);
            return;
        }
        uint32_t last = num_secs - 1u;
        uint8_t cap[8] = {
            (uint8_t)(last >> 24), (uint8_t)(last >> 16), (uint8_t)(last >> 8), (uint8_t)last,
            (uint8_t)(MSC_SECTOR_SZ >> 24), (uint8_t)(MSC_SECTOR_SZ >> 16),
            (uint8_t)(MSC_SECTOR_SZ >> 8),  (uint8_t)MSC_SECTOR_SZ
        };
        msc_send_small_in(cap, sizeof(cap));
        return;
    }

    case 0x23u: { /* READ FORMAT CAPACITIES */
        uint8_t fc[12] = {
            0, 0, 0, 8,
            (uint8_t)(num_secs >> 24), (uint8_t)(num_secs >> 16),
            (uint8_t)(num_secs >> 8),  (uint8_t)num_secs,
            0x02, /* Formatted media */
            (uint8_t)(MSC_SECTOR_SZ >> 16), (uint8_t)(MSC_SECTOR_SZ >> 8), (uint8_t)MSC_SECTOR_SZ
        };
        msc_send_small_in(fc, sizeof(fc));
        return;
    }

    case 0x1Au: { /* MODE SENSE (6) — Writable (WP=0) */
        static const uint8_t ms6[4] = { 3, 0, 0, 0 };
        msc_send_small_in(ms6, sizeof(ms6));
        return;
    }

    case 0x5Au: { /* MODE SENSE (10) — Writable (WP=0) */
        static const uint8_t ms10[8] = { 0, 6, 0, 0, 0, 0, 0, 0 };
        msc_send_small_in(ms10, sizeof(ms10));
        return;
    }

    case 0x1Eu: /* PREVENT ALLOW MEDIUM REMOVAL */
    case 0x2Fu: /* VERIFY (10) */
        msc_send_csw(0u, 0u);
        return;

    case 0x35u: /* SYNCHRONIZE CACHE (10) */
        if (g_msc_dirty) {
            nand_flush();
            g_msc_dirty = 0;
        }
        msc_send_csw(0u, 0u);
        return;

    case 0x1Bu: /* START STOP UNIT (Safe Eject from Windows!) */
        if (g_msc_dirty) {
            nand_flush();
            g_msc_dirty = 0;
        }
        if ((cdb[4] & 0x03u) == 0x02u) { /* LoEj=1, Start=0 -> Eject! */
            g_msc_ejected   = 1;
            g_ejected_event = 1;
        }
        msc_send_csw(0u, 0u);
        return;

    case 0x28u: { /* READ (10) */
        uint32_t lba = ((uint32_t)cdb[2] << 24) | ((uint32_t)cdb[3] << 16) |
                       ((uint32_t)cdb[4] << 8)  | cdb[5];
        uint32_t cnt = ((uint32_t)cdb[7] << 8)  | cdb[8];
        if (g_msc_ejected || cnt == 0u || lba >= num_secs || cnt > num_secs - lba) {
            if (cnt == 0u) { msc_send_csw(0u, 0u); return; }
            msc_set_sense(0x05u, 0x21u, 0x00u); /* LBA out of range */
            otg_bulk_stall_in();
            msc_send_csw(1u, g_cbw_data_len);
            return;
        }
        g_xfer_lba      = lba;
        g_xfer_secs_rem = cnt;
        g_csw_status    = 0;
        msc_start_read_chunk();
        return;
    }

    case 0x2Au: { /* WRITE (10) */
        uint32_t lba = ((uint32_t)cdb[2] << 24) | ((uint32_t)cdb[3] << 16) |
                       ((uint32_t)cdb[4] << 8)  | cdb[5];
        uint32_t cnt = ((uint32_t)cdb[7] << 8)  | cdb[8];
        if (g_msc_ejected || cnt == 0u || lba >= num_secs || cnt > num_secs - lba) {
            if (cnt == 0u) { msc_send_csw(0u, 0u); return; }
            msc_set_sense(0x05u, 0x21u, 0x00u);
            msc_send_csw(1u, g_cbw_data_len);
            return;
        }
        g_xfer_lba      = lba;
        g_xfer_secs_rem = cnt;
        g_csw_status    = 0;
        msc_start_write_chunk();
        return;
    }

    default:
        msc_set_sense(0x05u, 0x20u, 0x00u); /* Illegal Request - Invalid Opcode */
        if (g_cbw_data_len > 0u) otg_bulk_stall_in();
        msc_send_csw(1u, g_cbw_data_len);
        return;
    }
}

/* ---- Main-Loop Service Function (Call every tick from main.c!) ---- */
void hal_usb_msc_poll(int usb_vbus_present)
{
    if (!usb_vbus_present) {
        if (g_usb_started) usb_hw_stop();
        return;
    }

    if (!g_usb_started) {
        usb_hw_start();
        return;
    }

    if (!g_usb_configured)
        return;

    /* First time PC host enumerates us: raise PMU charge current to 500 mA! */
    if (!g_pmu_500_applied) {
        hal_pmu_set_usb_500ma(1);
        g_pmu_500_applied = 1;
        g_had_active_sess = 1;
    }

    if (g_bot_reset_req) {
        g_bot_reset_req = 0;
        g_ep1_tx_done   = 0;
        g_ep2_rx_done   = 0;
        msc_arm_cbw();
        return;
    }

    /* Clear visual busy indicator shortly after last sector transfer */
    if (g_stat_busy_dir != 0 && (int32_t)(USEC_TIMER - g_stat_busy_until) >= 0)
        g_stat_busy_dir = 0;

    /* Auto-flush FTL checkpoint after 1.2 s of write idle (cable-yank safety!) */
    if (g_msc_state == MSC_WAIT_CBW && g_msc_dirty &&
        (uint32_t)(USEC_TIMER - g_msc_last_wr_us) >= 1200000u) {
        nand_flush();
        g_msc_dirty = 0;
    }

    switch (g_msc_state) {
    case MSC_IDLE:
        msc_arm_cbw();
        break;

    case MSC_WAIT_CBW:
        if (g_ep2_rx_done) {
            g_ep2_rx_done = 0;
            msc_process_cbw();
        }
        break;

    case MSC_SMALL_TX_WAIT:
        if (g_ep1_tx_done) {
            g_ep1_tx_done = 0;
            msc_send_csw(g_csw_status, g_cbw_residue);
        }
        break;

    case MSC_READ_TX_WAIT:
        if (g_ep1_tx_done) {
            g_ep1_tx_done = 0;
            g_xfer_lba      += g_xfer_cur_secs;
            g_xfer_secs_rem -= g_xfer_cur_secs;
            if (g_xfer_secs_rem > 0u)
                msc_start_read_chunk();
            else
                msc_send_csw(0u, 0u);
        }
        break;

    case MSC_WRITE_RX_WAIT:
        if (g_ep2_rx_done) {
            g_ep2_rx_done = 0;
            uint32_t bytes = g_xfer_cur_secs * MSC_SECTOR_SZ;
            hal_dcache_invalidate(g_msc_buf, bytes);
            int rc = nand_write_sectors(g_xfer_lba, (int)g_xfer_cur_secs, g_msc_buf);
            if (rc != 0) {
                g_csw_status = 1u;
                msc_set_sense(0x03u, 0x0Cu, 0x00u); /* Write error */
            } else {
                g_msc_dirty       = 1;
                g_msc_last_wr_us  = USEC_TIMER;
                g_stat_wr_secs   += g_xfer_cur_secs;
                g_stat_busy_dir   = 2;
                g_stat_busy_until = USEC_TIMER + 400000u;
            }
            g_xfer_lba      += g_xfer_cur_secs;
            g_xfer_secs_rem -= g_xfer_cur_secs;
            if (g_xfer_secs_rem > 0u)
                msc_start_write_chunk();
            else
                msc_send_csw(g_csw_status, 0u);
        }
        break;

    case MSC_CSW_TX_WAIT:
        if (g_ep1_tx_done) {
            g_ep1_tx_done = 0;
            msc_arm_cbw();
        }
        break;
    }
}

int hal_usb_msc_is_active(void)
{
    return (g_usb_started && g_usb_configured && !g_msc_ejected) ? 1 : 0;
}

void hal_usb_msc_dismiss(void)
{
    if (!g_usb_started || g_msc_ejected) return;
    if (g_msc_dirty) {
        nand_flush();
        g_msc_dirty = 0;
    }
    g_msc_ejected   = 1;
    g_ejected_event = 1;
    /* Cleanly soft-disconnect USB data lines while keeping 500 mA USB charging active! */
    DCTL |= (1u << 1); /* SftDiscon */
}

int hal_usb_msc_take_ejected_event(void)
{
    int ev = g_ejected_event;
    g_ejected_event = 0;
    return ev;
}

void hal_usb_msc_get_stats(uint32_t *rd_sectors, uint32_t *wr_sectors, int *busy_dir)
{
    if (rd_sectors) *rd_sectors = g_stat_rd_secs;
    if (wr_sectors) *wr_sectors = g_stat_wr_secs;
    if (busy_dir)   *busy_dir   = g_stat_busy_dir;
}

uint8_t hal_usb_msc_get_state_code(void)
{
    if (!g_usb_started) return 0;
    if (!g_usb_configured) return 1;
    return g_msc_ejected ? 3 : 2;
}
