#ifndef OSLAB_PHYSICAL_PAGES_H
#define OSLAB_PHYSICAL_PAGES_H
#include <stdint.h>
/* 申请成功后，调用者独占一页，*physical 得到页首物理地址。
 * 页池用完时返回 -12，保留 *physical 的原值。
 * 只能归还自己持有的普通页。地址未对齐、重复归还或归还保留页都返回 -22。 */
int32_t oslab_page_alloc(uint64_t *physical);
int32_t oslab_page_free(uint64_t physical);
#endif
