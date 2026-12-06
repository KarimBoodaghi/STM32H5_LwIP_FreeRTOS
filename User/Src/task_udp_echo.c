/**
 ******************************************************************************
 * @file    task_udp_echo.c
 * @brief   UDP echo server on port 5000, built on the lwIP socket API.
 *          Every datagram that arrives is sent back to its sender.
 ******************************************************************************
 */

/* Includes ------------------------------------------------------------------*/
#include "task_udp_echo.h"
#include "main.h"
#include "cmsis_os2.h"
#include "lwip/sockets.h"
#include <stdio.h>
#include <string.h>

/* Private define ------------------------------------------------------------*/
#define UDP_ECHO_PORT           (5000U)

/* Stack size is in bytes, because the CMSIS-RTOS v2 API is used */
#define UDP_ECHO_STACK_SIZE     (2048U)

/* Largest datagram that is echoed; a longer one is cut by recvfrom() */
#define UDP_ECHO_BUF_SIZE       (512U)

/* Private function prototypes -----------------------------------------------*/
static void TaskUdpEcho_Entry(void *argument);

/* Private functions ---------------------------------------------------------*/
static void TaskUdpEcho_Entry(void *argument)
{
	int sock;
	int received;
	struct sockaddr_in local_addr;
	struct sockaddr_in remote_addr;
	socklen_t remote_len;
	char buffer[UDP_ECHO_BUF_SIZE];

	(void)argument;

	/* Step 1: create a UDP socket */
	sock = socket(AF_INET, SOCK_DGRAM, 0);
	if (sock < 0)
	{
		printf("UDP echo: socket() failed\r\n");
		osThreadExit();
	}

	/* Step 2: bind the socket to the echo port on every local address */
	memset(&local_addr, 0, sizeof(local_addr));
	local_addr.sin_family = AF_INET;
	local_addr.sin_port = htons(UDP_ECHO_PORT);
	local_addr.sin_addr.s_addr = htonl(INADDR_ANY);

	if (bind(sock, (struct sockaddr *)&local_addr, sizeof(local_addr)) < 0)
	{
		printf("UDP echo: bind() failed\r\n");
		close(sock);
		osThreadExit();
	}

	printf("UDP echo: listening on port %u\r\n", (unsigned int)UDP_ECHO_PORT);

	/* Step 3: receive a datagram and send the same bytes back to its sender */
	for (;;)
	{
		remote_len = sizeof(remote_addr);

		/* Blocks here until a datagram arrives; other threads keep running */
		received = recvfrom(sock, buffer, sizeof(buffer), 0,
				(struct sockaddr *)&remote_addr, &remote_len);

		if (received > 0)
		{
			printf("UDP echo: %d bytes from %s:%u\r\n",
					received,
					inet_ntoa(remote_addr.sin_addr),
					(unsigned int)ntohs(remote_addr.sin_port));

			sendto(sock, buffer, (size_t)received, 0,
					(struct sockaddr *)&remote_addr, remote_len);
		}
	}
}

/* Public functions ----------------------------------------------------------*/
void TaskUdpEcho_Init(void)
{
	osThreadAttr_t attributes;

	memset(&attributes, 0, sizeof(attributes));
	attributes.name = "udp_echo";
	attributes.stack_size = UDP_ECHO_STACK_SIZE;
	attributes.priority = osPriorityNormal;

	if (osThreadNew(TaskUdpEcho_Entry, NULL, &attributes) == NULL)
	{
		Error_Handler();
	}
}
