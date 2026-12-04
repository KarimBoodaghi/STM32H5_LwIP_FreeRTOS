#ifndef ETHERNETIF_H
#define ETHERNETIF_H

#ifdef __cplusplus
extern "C" {
#endif

#include "lwip/err.h"
#include "lwip/netif.h"

/* Passed to netif_add() */
err_t ethernetif_init(struct netif *netif);

/* Thread: moves received packets from the ETH driver into lwIP */
void ethernetif_input(void *argument);

/* Thread: checks the PHY link state and starts/stops the ETH driver */
void ethernet_link_thread(void *argument);

/* Time functions required by lwIP (milliseconds) */
u32_t sys_jiffies(void);
u32_t sys_now(void);

#ifdef __cplusplus
}
#endif

#endif /* ETHERNETIF_H */
