/* 测量此刻还能分配多少页、创建多少个队列。shell 活着时不动它已经占用的资源。 */
#ifndef OSLAB_INTEGRATION_CAPACITY_H
#define OSLAB_INTEGRATION_CAPACITY_H
#include "../../support/judge/protocol.h"
#include <oslab/core-services.h>
#include <oslab/framework.h>
#include <oslab/memory.h>
static int64_t page_capacity(void) {
  uint64_t *pages = oslab_heap_alloc(OSLAB_JUDGE_POOL_PAGES * sizeof(uint64_t), 16);
  uint8_t *seen = oslab_heap_alloc(OSLAB_JUDGE_POOL_PAGES, 16);
  if (!pages || !seen) {
    oslab_heap_free(pages);
    oslab_heap_free(seen);
    return -5;
  }
  memset(seen, 0, OSLAB_JUDGE_POOL_PAGES);
  unsigned count = 0;
  int32_t status = 0;
  int bad = 0;
  while (count < OSLAB_JUDGE_POOL_PAGES) {
    uint64_t pa = 0;
    status = oslab_page_alloc(&pa);
    if (status)
      break;
    if (pa < OSLAB_JUDGE_POOL_START || pa >= OSLAB_JUDGE_RAM_END || (pa & 4095)) {
      bad = 1;
      break;
    }
    unsigned slot = (pa - OSLAB_JUDGE_POOL_START) / 4096;
    if (seen[slot]) {
      bad = 1;
      break;
    }
    seen[slot] = 1;
    pages[count++] = pa;
  }
  if (count == OSLAB_JUDGE_POOL_PAGES) {
    uint64_t extra = 0;
    status = oslab_page_alloc(&extra);
    if (!status)
      bad = 1;
  }
  for (unsigned i = 0; i < count; i++)
    if (oslab_page_free(pages[i]))
      bad = 1;
  oslab_heap_free(pages);
  oslab_heap_free(seen);
  if (bad)
    return -5;
  return status == -12 ? (int64_t)count : status ? status : -5;
}
static int64_t queue_capacity(void) {
  uint64_t queues[16] = {0};
  unsigned count = 0;
  int32_t status = 0;
  int bad = 0;
  while (count < 16) {
    status = oslab_mq_create(0, &queues[count]);
    if (status)
      break;
    count++;
  }
  if (count == 16) {
    uint64_t extra = 0;
    status = oslab_mq_create(0, &extra);
    if (!status) {
      bad = 1;
      oslab_mq_destroy(0, extra);
    }
  }
  for (unsigned i = 0; i < count; i++)
    if (oslab_mq_destroy(0, queues[i]))
      bad = 1;
  if (bad)
    return -5;
  return status == -28 ? (int64_t)count : status ? status : -5;
}
#endif
