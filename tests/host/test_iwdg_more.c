/* Independent watchdog register sequence (drivers/iwdg.c): start key, unlock
 * key, prescaler, reload, then feed. The order is the interface (PR and RLR
 * ignore writes while KR has not unlocked them), and memory keeps only the
 * last value of KR, so the stores are logged by wlog.h. */
#include "sim.h"
#include "wdg.h"
#include "wlog.h"

int main(void)
{
    wlog_watch(&IWDG->KR);

    wlog_clear();
    wdg_setup(3u, 0x2A5u);
    CHECK(wlog_n == 5u);
    CHECK(wlog_buf[0].addr == (uintptr_t)&IWDG->KR && wlog_buf[0].val == 0xCCCCu);
    CHECK(wlog_buf[1].addr == (uintptr_t)&IWDG->KR && wlog_buf[1].val == 0x5555u);
    CHECK(wlog_buf[2].addr == (uintptr_t)&IWDG->PR && wlog_buf[2].val == 3u);
    CHECK(wlog_buf[3].addr == (uintptr_t)&IWDG->RLR && wlog_buf[3].val == 0x2A5u);
    CHECK(wlog_buf[4].addr == (uintptr_t)&IWDG->KR && wlog_buf[4].val == 0xAAAAu);

    wlog_clear();
    wdg_feed();
    CHECK(wlog_n == 1u);
    CHECK(wlog_buf[0].addr == (uintptr_t)&IWDG->KR && wlog_buf[0].val == 0xAAAAu);

    /* wdg_start(): the macro's period lands in PR and RLR. */
    wlog_clear();
    wdg_start(500u);
    CHECK(wlog_val(&IWDG->PR, 0) == WDG_PR(500u));
    CHECK(wlog_val(&IWDG->RLR, 0) == WDG_RELOAD(500u));
    return 0;
}
