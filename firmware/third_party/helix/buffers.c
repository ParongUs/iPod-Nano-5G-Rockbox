/* Static zero-malloc buffer pool for Helix MP3 decoder (freestanding ARM) */
#include <stddef.h>
#include "coder.h"

static MP3DecInfo      s_mp3DecInfo;
static FrameHeader     s_fh;
static SideInfo        s_si;
static ScaleFactorInfo s_sfi;
static HuffmanInfo     s_hi;
static DequantInfo     s_di;
static IMDCTInfo       s_mi;
static SubbandInfo     s_sbi;

static void ClearBuffer(void *buf, int nBytes)
{
    unsigned char *cbuf = (unsigned char *)buf;
    for (int i = 0; i < nBytes; i++)
        cbuf[i] = 0;
}

MP3DecInfo *AllocateBuffers(void)
{
    ClearBuffer(&s_mp3DecInfo, (int)sizeof(s_mp3DecInfo));
    ClearBuffer(&s_fh,  (int)sizeof(s_fh));
    ClearBuffer(&s_si,  (int)sizeof(s_si));
    ClearBuffer(&s_sfi, (int)sizeof(s_sfi));
    ClearBuffer(&s_hi,  (int)sizeof(s_hi));
    ClearBuffer(&s_di,  (int)sizeof(s_di));
    ClearBuffer(&s_mi,  (int)sizeof(s_mi));
    ClearBuffer(&s_sbi, (int)sizeof(s_sbi));

    s_mp3DecInfo.FrameHeaderPS     = (void *)&s_fh;
    s_mp3DecInfo.SideInfoPS        = (void *)&s_si;
    s_mp3DecInfo.ScaleFactorInfoPS = (void *)&s_sfi;
    s_mp3DecInfo.HuffmanInfoPS     = (void *)&s_hi;
    s_mp3DecInfo.DequantInfoPS     = (void *)&s_di;
    s_mp3DecInfo.IMDCTInfoPS       = (void *)&s_mi;
    s_mp3DecInfo.SubbandInfoPS     = (void *)&s_sbi;
    return &s_mp3DecInfo;
}

void FreeBuffers(MP3DecInfo *mp3DecInfo)
{
    (void)mp3DecInfo;
}
