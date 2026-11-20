/*
 * L1: multicast hash and multicast-enable tests.
 *
 * These are pure logic tests: they link against the production driver
 * built with -DDEBUG and never touch hardware.  The golden vectors come
 * from TESTING.md Appendix A and were cross-checked with an independent
 * implementation.
 */

#include <stdio.h>
#include <string.h>

#include <aux_compat.h>
#include "if_dn.h"

#include "test_util.h"

extern int dn_multicast_hash(unsigned char *addr);
extern void dn_update_multicast(struct dn_softc *sc);

struct hash_vector {
	const char *name;
	unsigned char addr[6];
	int bucket;
};

static struct hash_vector vectors[] = {
	{ "ipv4 all-hosts",  { 0x01, 0x00, 0x5e, 0x00, 0x00, 0x01 }, 63 },
	{ "ipv6 all-nodes",  { 0x33, 0x33, 0x00, 0x00, 0x00, 0x01 }, 51 },
	{ "broadcast",       { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff }, 62 },
	{ "unicast",         { 0x00, 0x80, 0x19, 0x0b, 0x4a, 0x3c }, 24 },
	{ "low bucket",      { 0x02, 0x00, 0x00, 0x00, 0x00, 0x09 }, 31 },
	{ "ipv4 low",        { 0x01, 0x00, 0x5e, 0x7f, 0xff, 0xfa }, 28 },
	{ "ipv6 low",        { 0x33, 0x33, 0xff, 0x00, 0x00, 0x01 }, 45 }
};

static void
test_vectors(void)
{
	int i;
	int bucket;

	for (i = 0; i < (int)(sizeof(vectors) / sizeof(vectors[0])); i++) {
		bucket = dn_multicast_hash(vectors[i].addr);
		if (bucket != vectors[i].bucket)
			printf("  vector %s: got %d, want %d\n",
			    vectors[i].name, bucket, vectors[i].bucket);
		CHECK_EQ_INT(bucket, vectors[i].bucket);
	}
}

static void
test_range(void)
{
	unsigned int seed = 0x12345678u;
	unsigned char addr[6];
	int i;
	int j;
	int bucket;

	for (i = 0; i < 10000; i++) {
		for (j = 0; j < 6; j++) {
			seed = seed * 1103515245u + 12345u;
			addr[j] = (unsigned char)((seed >> 16) & 0xFF);
		}

		bucket = dn_multicast_hash(addr);
		CHECK(bucket >= 0 && bucket < 64);
	}
}

static void
test_update_enable(void)
{
	struct dn_softc sc;
	union {
		unsigned long align;
		unsigned char bytes[(64 * 4) + 8];
	} regs;
	unsigned short rcr;

	bzero(&sc, sizeof(sc));
	bzero(&regs, sizeof(regs));
	sc.sonic = regs.bytes;

	/* No references: AMC must be clear, other bits preserved. */
	DN_WRITE_REG(sc.sonic, SONIC_REG_RCR, RCR_BRD | RCR_PRX);
	dn_update_multicast(&sc);
	rcr = DN_READ_REG(sc.sonic, SONIC_REG_RCR);
	CHECK_EQ_INT(rcr & RCR_AMC, 0);
	CHECK_EQ_INT(rcr & RCR_BRD, RCR_BRD);
	CHECK_EQ_INT(rcr & RCR_PRX, RCR_PRX);

	/* One reference anywhere in the table: AMC must be set. */
	sc.mcast_refcount[17] = 1;
	DN_WRITE_REG(sc.sonic, SONIC_REG_RCR, RCR_BRD);
	dn_update_multicast(&sc);
	rcr = DN_READ_REG(sc.sonic, SONIC_REG_RCR);
	CHECK_EQ_INT(rcr & RCR_AMC, RCR_AMC);
	CHECK_EQ_INT(rcr & RCR_BRD, RCR_BRD);

	/* Dropping the last reference clears AMC again. */
	sc.mcast_refcount[17] = 0;
	DN_WRITE_REG(sc.sonic, SONIC_REG_RCR, RCR_AMC | RCR_PRX);
	dn_update_multicast(&sc);
	rcr = DN_READ_REG(sc.sonic, SONIC_REG_RCR);
	CHECK_EQ_INT(rcr & RCR_AMC, 0);
	CHECK_EQ_INT(rcr & RCR_PRX, RCR_PRX);
}

static void
test_update_refcount_edge(void)
{
	struct dn_softc sc;
	union {
		unsigned long align;
		unsigned char bytes[(64 * 4) + 8];
	} regs;

	bzero(&sc, sizeof(sc));
	bzero(&regs, sizeof(regs));
	sc.sonic = regs.bytes;

	/* A zero refcount must not enable reception. */
	sc.mcast_refcount[0] = 0;
	dn_update_multicast(&sc);
	CHECK_EQ_INT(DN_READ_REG(sc.sonic, SONIC_REG_RCR) & RCR_AMC, 0);

	/* Only the last entry matters as much as the first. */
	sc.mcast_refcount[63] = 1;
	dn_update_multicast(&sc);
	CHECK_EQ_INT(DN_READ_REG(sc.sonic, SONIC_REG_RCR) & RCR_AMC, RCR_AMC);
}

int
main(void)
{
	dn_test_reset();

	test_vectors();
	test_range();
	test_update_enable();
	test_update_refcount_edge();

	return dn_test_summary("L1 multicast");
}
