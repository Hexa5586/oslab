/* SPDX-License-Identifier: MIT */
#ifndef OSLAB_MGBA_ASSERT_H
#define OSLAB_MGBA_ASSERT_H
#ifdef NDEBUG
#define assert(expression) ((void)0)
#else
_Noreturn void __oslab_mgba_assert_fail(const char *, const char *, unsigned);
#define assert(expression) \
  ((expression) ? (void)0 : __oslab_mgba_assert_fail(#expression, __FILE__, __LINE__))
#endif
#endif
