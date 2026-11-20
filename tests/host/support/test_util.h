/*
 * Tiny C89 assertion helpers shared by the host-side test suites.
 *
 * The macros evaluate each value once and report a diagnostic instead of
 * aborting, so a single test binary reports every failure it can reach.
 */

#ifndef DN_TEST_UTIL_H
#define DN_TEST_UTIL_H

#include <stddef.h>
#include <string.h>

extern int dn_test_checks;
extern int dn_test_failures;
extern int dn_test_xfails;

void dn_test_reset(void);
void dn_test_fail(const char *file, int line, const char *expr);
void dn_test_eq_int(const char *file, int line, const char *expr,
    long got, long want);
void dn_test_eq_mem(const char *file, int line, const char *expr,
    const void *got, const void *want, size_t len);
int dn_test_summary(const char *suite);

/*
 * Expected-failure blocks document known defects without breaking the
 * suite.  Checks inside the block behave normally; if at least one
 * fails, dn_test_xfail_end() removes those failures from the global
 * count and reports an XFAIL.  If every check passes, it reports an
 * XPASS failure so a fixed defect is noticed and the block can be
 * promoted to a normal check.
 */
void dn_test_xfail_begin(const char *name);
int dn_test_xfail_end(void);

#define XFAIL_BEGIN(name) dn_test_xfail_begin(name)
#define XFAIL_END() dn_test_xfail_end()

#define CHECK(cond) do {                                              \
	dn_test_checks++;                                             \
	if (!(cond))                                                  \
		dn_test_fail(__FILE__, __LINE__, #cond);              \
} while (0)

#define CHECK_EQ_INT(got, want) do {                                  \
	dn_test_checks++;                                             \
	if ((long)(got) != (long)(want))                              \
		dn_test_eq_int(__FILE__, __LINE__, #got,              \
		    (long)(got), (long)(want));                       \
} while (0)

#define CHECK_EQ_MEM(got, want, len) do {                             \
	dn_test_checks++;                                             \
	if (memcmp((got), (want), (len)) != 0)                        \
		dn_test_eq_mem(__FILE__, __LINE__, #got,              \
		    (got), (want), (len));                            \
} while (0)

#endif /* DN_TEST_UTIL_H */
