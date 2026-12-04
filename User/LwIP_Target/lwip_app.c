/**
  ******************************************************************************
  * @file    lwip_app.c
  * @brief   lwIP initialization for the RTOS mode (static IPv4 address).
  *          Modeled on the ST generated MX_LWIP_Init() of other STM32 series.
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "main.h"
#include "lwip_app.h"
#include "lwip/tcpip.h"
#include "lwip/netif.h"
#include "ethernetif.h"
#include "cmsis_os2.h"
#include <string.h>

/* Private define ------------------------------------------------------------*/
/* Stack size is in bytes, because the CMSIS-RTOS v2 API is used */
#define LINK_THREAD_STACK_SIZE   (1024U)

/* Static IPv4 configuration (board connected directly to the PC) */
#define APP_IP_ADDR0        192U
#define APP_IP_ADDR1        168U
#define APP_IP_ADDR2        10U
#define APP_IP_ADDR3        2U

#define APP_NETMASK0        255U
#define APP_NETMASK1        255U
#define APP_NETMASK2        255U
#define APP_NETMASK3        0U

#define APP_GATEWAY0        0U
#define APP_GATEWAY1        0U
#define APP_GATEWAY2        0U
#define APP_GATEWAY3        0U

/* Private variables ---------------------------------------------------------*/
struct netif gnetif;

/* Public functions ----------------------------------------------------------*/
/**
  * @brief  Start the lwIP stack, add the Ethernet interface and create the
  *         link monitoring thread. Call it once, after the kernel has started
  *         (for example at the beginning of the default task).
  */
void LwipApp_Init(void)
{
  ip4_addr_t ipaddr;
  ip4_addr_t netmask;
  ip4_addr_t gw;
  osThreadAttr_t attributes;

  /* Start the lwIP core thread (tcpip_thread) */
  tcpip_init(NULL, NULL);

  IP4_ADDR(&ipaddr, APP_IP_ADDR0, APP_IP_ADDR1, APP_IP_ADDR2, APP_IP_ADDR3);
  IP4_ADDR(&netmask, APP_NETMASK0, APP_NETMASK1, APP_NETMASK2, APP_NETMASK3);
  IP4_ADDR(&gw, APP_GATEWAY0, APP_GATEWAY1, APP_GATEWAY2, APP_GATEWAY3);

  /* Add the network interface; received packets go to the tcpip thread */
  netif_add(&gnetif, &ipaddr, &netmask, &gw, NULL, &ethernetif_init, &tcpip_input);

  /* Register the default network interface */
  netif_set_default(&gnetif);

  if (netif_is_link_up(&gnetif))
  {
    netif_set_up(&gnetif);
  }
  else
  {
    netif_set_down(&gnetif);
  }

  /* Create the Ethernet link handler thread */
  memset(&attributes, 0, sizeof(attributes));
  attributes.name = "EthLink";
  attributes.stack_size = LINK_THREAD_STACK_SIZE;
  attributes.priority = osPriorityBelowNormal;
  if (osThreadNew(ethernet_link_thread, &gnetif, &attributes) == NULL)
  {
    Error_Handler();
  }
}
