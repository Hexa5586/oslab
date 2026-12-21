#ifndef OSLAB_GRAPHICS_DIRECT_H
#define OSLAB_GRAPHICS_DIRECT_H
#include "../../support/course-resources/course-resources.h"
#include "../../support/judge/protocol.h"
#include "../dma/graphics_api.h"
#include "result.h"
#include <oslab/core-services.h>
#include <oslab/framework.h>
#include <oslab/memory.h>

void graphics_step(const char *);
int graphics_check(const char *, const char *, int64_t, int64_t);
void graphics_begin(unsigned);
void graphics_end(void);
uint64_t graphics_capacity(void);
unsigned graphics_hold(void);
void graphics_restore(unsigned);
void graphics_capture(const char *, unsigned, unsigned);
struct graphics_task {
  uint64_t id;
  void *space;
  uint64_t result;
};
int graphics_create(struct graphics_task *, unsigned);
int graphics_read(struct graphics_task *, struct graphics_result *);
int graphics_command(struct graphics_task *, uint64_t);
void graphics_join(struct graphics_task *);
void graphics_display(unsigned);
void graphics_dma_alignment(void);
void graphics_dma_device(void);
#endif
