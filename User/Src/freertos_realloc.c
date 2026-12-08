/**
  ******************************************************************************
  * @file    freertos_realloc.c
  * @brief   pvPortRealloc() for the FreeRTOS heap_4 memory manager.
  *
  * The re library (src/mem/mem.c) takes its memory from the FreeRTOS heap and
  * calls pvPortRealloc(), which the standard heap_4.c does not provide.
  *
  * NOTE: this file reads the block header that heap_4.c writes in front of
  * every allocated block. The layout below copies heap_4.c, so it must be
  * checked again if the FreeRTOS version or the heap implementation changes.
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "FreeRTOS.h"
#include "task.h"
#include <stdint.h>
#include <string.h>

/* Private define ------------------------------------------------------------*/
/* Same layout as BlockLink_t in heap_4.c */
typedef struct HeapBlockLink
{
  struct HeapBlockLink *pxNextFreeBlock;
  size_t xBlockSize;
} HeapBlockLink_t;

/* Size of the header in front of every block, rounded to the heap alignment */
#define HEAP_STRUCT_SIZE \
  ((sizeof(HeapBlockLink_t) + (size_t)(portBYTE_ALIGNMENT - 1U)) & ~((size_t)portBYTE_ALIGNMENT_MASK))

/* heap_4.c marks an allocated block with the highest bit of xBlockSize */
#define HEAP_ALLOCATED_BIT \
  (((size_t)1U) << ((sizeof(size_t) * 8U) - 1U))

/* Public functions ----------------------------------------------------------*/
void *pvPortRealloc(void *pv, size_t xWantedSize)
{
  uint8_t *puc;
  HeapBlockLink_t *pxLink;
  size_t xOldSize;
  void *pvNew;

  /* realloc(NULL, n) behaves like malloc(n) */
  if (pv == NULL)
  {
    return pvPortMalloc(xWantedSize);
  }

  /* realloc(p, 0) behaves like free(p) */
  if (xWantedSize == 0U)
  {
    vPortFree(pv);
    return NULL;
  }

  /* Read the usable size of the old block from its header */
  puc = (uint8_t *)pv - HEAP_STRUCT_SIZE;
  pxLink = (HeapBlockLink_t *)puc;

  configASSERT((pxLink->xBlockSize & HEAP_ALLOCATED_BIT) != 0U);

  xOldSize = (pxLink->xBlockSize & ~HEAP_ALLOCATED_BIT) - HEAP_STRUCT_SIZE;

  /* The old block is already large enough: keep it */
  if (xWantedSize <= xOldSize)
  {
    return pv;
  }

  /* Allocate a bigger block, copy the old data and free the old block */
  pvNew = pvPortMalloc(xWantedSize);
  if (pvNew != NULL)
  {
    memcpy(pvNew, pv, xOldSize);
    vPortFree(pv);
  }

  return pvNew;
}
