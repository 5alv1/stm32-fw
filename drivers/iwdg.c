/* iwdg.c - independent watchdog; KR/PR/RLR/SR are the same on every family. */
#include "wdg.h"

/* IWDG_KR keys. */
#define KEY_UNLOCK 0x5555u
#define KEY_FEED   0xAAAAu
#define KEY_START  0xCCCCu

enum fw_status wdg_setup(uint32_t pr, uint32_t reload)
{
    IWDG->KR = KEY_START; /* also turns LSI on */
    IWDG->KR = KEY_UNLOCK;
    IWDG->PR = pr;
    IWDG->RLR = reload;
    enum fw_status r = fw_wait_clear(&IWDG->SR, IWDG_SR_PVU | IWDG_SR_RVU);
    IWDG->KR = KEY_FEED;
    return r;
}

void wdg_feed(void)
{
    IWDG->KR = KEY_FEED;
}
