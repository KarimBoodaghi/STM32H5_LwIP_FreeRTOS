#ifndef LWIP_APP_H
#define LWIP_APP_H

#ifdef __cplusplus
extern "C" {
#endif

#include "lwip/netif.h"

/* The single Ethernet network interface of the application */
extern struct netif gnetif;

/* Start lwIP, add the Ethernet interface, create the link thread */
void LwipApp_Init(void);

#ifdef __cplusplus
}
#endif

#endif /* LWIP_APP_H */
