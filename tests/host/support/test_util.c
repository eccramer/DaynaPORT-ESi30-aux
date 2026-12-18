/*
 * Tiny C89 assertion helpers shared by the host-side test suites.
 */

#include <stdio.h>

#include "test_util.h"

int dn_test_checks;
int dn_test_failures;
int dn_test_xfails;

static int dn_xfail_active;
static int dn_xfail_start;
static const char *dn_xfail_name;

void
dn_test_reset(void)
{
	dn_test_checks = 0;
	dn_test_failures = 0;
	dn_test_xfails = 0;
	dn_xfail_active = 0;
	dn_xfail_start = 0;
	dn_xfail_name = NULL;
}

/*
 * Individual failures inside an XFAIL block are counted but not printed;
 * dn_test_xfail_end() reports the block as a single line instead.
 */
static void
dn_report_failure(const char *file, int line, const char *detail)
{
	if (!dn_xfail_active)
		printf("FAIL %s:%d: %s\n", file, line, detail);
}

void
dn_test_fail(const char *file, int line, const char *expr)
{
	dn_test_failures++;
	dn_report_failure(file, line, expr);
}

void
dn_test_eq_int(const char *file, int line, const char *expr,
    long got, long want)
{
	char buf[256];

	dn_test_failures++;
	if (!dn_xfail_active) {
		sprintf(buf, "%s: got %ld, want %ld", expr, got, want);
		dn_report_failure(file, line, buf);
	}
}

void
dn_test_eq_mem(const char *file, int line, const char *expr,
    const void *got, const void *want, size_t len)
{
	const unsigned char *g = (const unsigned char *)got;
	const unsigned char *w = (const unsigned char *)want;
	size_t i;

	char buf[256];

	dn_test_failures++;
	if (dn_xfail_active)
		return;

	for (i = 0; i < len; i++) {
		if (g[i] != w[i]) {
			sprintf(buf, "%s: byte mismatch at offset %lu "
			    "(got 0x%02X, want 0x%02X)", expr,
			    (unsigned long)i, g[i], w[i]);
			dn_report_failure(file, line, buf);
			return;
		}
	}
	sprintf(buf, "%s: byte mismatch (length %lu)", expr,
	    (unsigned long)len);
	dn_report_failure(file, line, buf);
}

int
dn_test_summary(const char *suite)
{
	if (dn_test_failures != 0) {
		printf("%s: %d of %d checks FAILED", suite,
		    dn_test_failures, dn_test_checks);
		if (dn_test_xfails != 0)
			printf(" (%d expected failures)", dn_test_xfails);
		printf("\n");
		return 1;
	}

	printf("%s: %d checks passed", suite, dn_test_checks);
	if (dn_test_xfails != 0)
		printf(" (%d expected failures)", dn_test_xfails);
	printf("\n");
	return 0;
}

void
dn_test_xfail_begin(const char *name)
{
	dn_xfail_active = 1;
	dn_xfail_start = dn_test_failures;
	dn_xfail_name = name;
}

int
dn_test_xfail_end(void)
{
	int failed;

	if (!dn_xfail_active)
		return 0;

	failed = dn_test_failures - dn_xfail_start;
	dn_xfail_active = 0;

	if (failed > 0) {
		dn_test_failures -= failed;
		dn_test_xfails++;
		printf("XFAIL %s: %d check(s) failed as expected\n",
		    dn_xfail_name ? dn_xfail_name : "(unnamed)", failed);
		return 0;
	}

	printf("XPASS %s: expected failure did not occur\n",
	    dn_xfail_name ? dn_xfail_name : "(unnamed)");
	dn_test_failures++;
	return 1;
}
