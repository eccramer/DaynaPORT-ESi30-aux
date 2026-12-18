/*
 * Bounded mbuf allocator for host-side L1/L2 tests.
 *
 * The mock hands out mbufs from a fixed pool so tests can assert that
 * every allocation is balanced with a matching free, and can inject
 * allocation failures at a precise point in a code path.
 *
 * This header and its implementation are C89-clean; the same sources are
 * intended to build on A/UX with gcc 2.7.2.
 */

#ifndef DN_MBUF_MOCK_H
#define DN_MBUF_MOCK_H

#include <aux_compat.h>

/*
 * Reset the pool to its initial state.  Any outstanding allocations are
 * discarded, so call this at the start of each test, not in the middle
 * of one.
 */
void dn_mbuf_reset(void);

/* Number of mbufs currently checked out. */
int dn_mbuf_live(void);

/* Highest number of simultaneously live mbufs since the last reset. */
int dn_mbuf_peak(void);

/* Number of allocations that were failed by the injector. */
int dn_mbuf_failures(void);

/*
 * Allow `successes` more allocations, then fail every allocation until
 * the next reset.  A negative value disables injection.
 */
void dn_mbuf_fail_after(int successes);

/*
 * Test-side allocation helpers.  They use the same pool and failure
 * injector as the driver, so test-created chains count against the
 * leak check.
 */
struct mbuf *dn_mbuf_alloc(void);
void dn_mbuf_free(struct mbuf *m);

#endif /* DN_MBUF_MOCK_H */
