/* tz_irq.h - which interrupts the TrustZone non-secure image owns.
 *
 * Every NVIC line resets to secure: written from the non-secure world, its
 * enable and priority are ignored and the handler never runs. The secure image
 * hands over the lines named by BOARD_TZ_NS_IRQS (board.h) and CFG_TZ_NS_IRQS
 * (config.h):
 *
 *   #define CFG_TZ_NS_IRQS(X) X(TIM3_IRQn) X(EXTI13_IRQn)
 *
 * The driver calls that enable an interrupt use FW_CHECK_NS_IRQ, so a line
 * missing from the list stops the non-secure build. */
#ifndef FW_TZ_IRQ_H
#define FW_TZ_IRQ_H

#include "fw_base.h"

#ifndef BOARD_TZ_NS_IRQS
#define BOARD_TZ_NS_IRQS(X)
#endif
#ifndef CFG_TZ_NS_IRQS
#define CFG_TZ_NS_IRQS(X)
#endif
#define FW_TZ_NS_IRQS(X) BOARD_TZ_NS_IRQS(X) CFG_TZ_NS_IRQS(X)

/* The list as 32-bit words, so that membership is a constant expression. */
#define FW_TZ_BIT_(q, w) | ((uint32_t)(q) / 32u == (w) ? 1u << ((uint32_t)(q) % 32u) : 0u)
#define FW_TZ_W0_(q) FW_TZ_BIT_(q, 0u)
#define FW_TZ_W1_(q) FW_TZ_BIT_(q, 1u)
#define FW_TZ_W2_(q) FW_TZ_BIT_(q, 2u)
#define FW_TZ_W3_(q) FW_TZ_BIT_(q, 3u)
#define FW_TZ_W4_(q) FW_TZ_BIT_(q, 4u)
#define FW_TZ_W5_(q) FW_TZ_BIT_(q, 5u)
#define FW_TZ_W6_(q) FW_TZ_BIT_(q, 6u)
#define FW_TZ_W7_(q) FW_TZ_BIT_(q, 7u)
#define FW_TZ_WORD_(w) (0u FW_TZ_NS_IRQS(FW_TZ_W##w##_))
#define FW_TZ_IRQ_LISTED(irqn)                                               \
    ((((uint32_t)(irqn) / 32u == 0u   ? FW_TZ_WORD_(0)                       \
       : (uint32_t)(irqn) / 32u == 1u ? FW_TZ_WORD_(1)                       \
       : (uint32_t)(irqn) / 32u == 2u ? FW_TZ_WORD_(2)                       \
       : (uint32_t)(irqn) / 32u == 3u ? FW_TZ_WORD_(3)                       \
       : (uint32_t)(irqn) / 32u == 4u ? FW_TZ_WORD_(4)                       \
       : (uint32_t)(irqn) / 32u == 5u ? FW_TZ_WORD_(5)                       \
       : (uint32_t)(irqn) / 32u == 6u ? FW_TZ_WORD_(6)                       \
                                      : FW_TZ_WORD_(7)) >>                   \
      ((uint32_t)(irqn) % 32u)) &                                            \
     1u)

#define FW_TZ_IRQ_MSG \
    "TrustZone: this interrupt is secure; add it to CFG_TZ_NS_IRQS (config.h)"

#if FW_WORLD == FW_WORLD_NS
#define FW_CHECK_NS_IRQ(irqn) FW_STATIC_ASSERT(FW_TZ_IRQ_LISTED(irqn), FW_TZ_IRQ_MSG)
/* For calls whose argument may be a variable: checked when `cond` holds, which
 * it does only if the argument is a compile-time constant. */
#define FW_CHECK_NS_IRQ_IF(cond, irqn)                                        \
    FW_STATIC_ASSERT(__builtin_choose_expr(cond,                              \
                                           FW_TZ_IRQ_LISTED(irqn), 1),        \
                     FW_TZ_IRQ_MSG)
#else
#define FW_CHECK_NS_IRQ(irqn)               FW_STATIC_ASSERT(1, "")
#define FW_CHECK_NS_IRQ_IF(cond, irqn)      FW_STATIC_ASSERT(1, "")
#endif

#endif
