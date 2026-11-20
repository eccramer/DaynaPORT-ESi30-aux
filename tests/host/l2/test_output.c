/*
 * L2: network output paths.
 *
 * Exercises ren_output() with scripted raw-socket and ifaddr mocks.  In
 * particular, a zero raw local address must be rejected without an
 * ifaddr lookup or an if_output dispatch; the driver used to dereference
 * an uninitialised `ifa` on that path.
 *
 * The tests are C89-clean so the same source can be built by A/UX
 * gcc 2.7.2 in L3.
 */

#include <stdio.h>
#include <string.h>

#include <aux_compat.h>
#include "if_dn.h"

#include "kernel_mock.h"
#include "mbuf_mock.h"
#include "test_util.h"

/* ------------------------------------------------------------------ */
/* Local output capture                                                */
/* ------------------------------------------------------------------ */

static int          mock_output_calls;
static struct mbuf *mock_output_last;

static int
capture_output(ifp, m, dst)
	struct ifnet *ifp;
	struct mbuf *m;
	struct sockaddr *dst;
{
	(void)ifp;
	(void)dst;

	mock_output_calls++;
	mock_output_last = m;
	/* The real if_output takes ownership of the packet. */
	m_freem(m);
	return 0;
}

/* ------------------------------------------------------------------ */
/* Fixtures                                                            */
/* ------------------------------------------------------------------ */

static struct sockaddr_in *
raw_local(rp)
	struct rawcb *rp;
{
	return (struct sockaddr_in *)(void *)&rp->rcb_laddr;
}

static struct mbuf *
new_packet(void)
{
	struct mbuf *m;

	m = dn_mbuf_alloc();
	CHECK(m != NULL);
	if (m != NULL) {
		m->m_len = 20;
		memset(mtod(m, unsigned char *), 0x5A, 20);
	}
	return m;
}

static void
setup_raw(struct socket *so, struct rawcb *rp, struct ifaddr *ifa,
    struct ifnet *ifp, unsigned long addr)
{
	struct sockaddr_in *sin;

	bzero(so, sizeof(*so));
	bzero(rp, sizeof(*rp));
	bzero(ifp, sizeof(*ifp));
	bzero(ifa, sizeof(*ifa));

	rp->rcb_proto.sp_family = AF_ETHERLINK;
	rp->rcb_flags = RAW_LADDR;
	sin = raw_local(rp);
	sin->sin_family = AF_INET;
	sin->sin_addr.s_addr = (unsigned int)addr;

	ifa->ifa_ifp = ifp;
	ifp->if_output = capture_output;

	dn_kernel_reset();
	dn_mock_rawcb_result = rp;
	dn_mock_ifa_result = ifa;

	mock_output_calls = 0;
	mock_output_last = NULL;
}

/* ------------------------------------------------------------------ */
/* Tests                                                               */
/* ------------------------------------------------------------------ */

static void
test_null_rp(void)
{
	struct mbuf *m;

	dn_kernel_reset();
	dn_mock_rawcb_result = NULL;

	m = new_packet();
	CHECK_EQ_INT(ren_output(m, (struct socket *)0x1), ENOPROTOOPT);
	CHECK_EQ_INT(dn_mock_sotorawcb_calls, 1);
	CHECK_EQ_INT(dn_mbuf_live(), 0);
}

static void
test_wrong_family(void)
{
	struct socket so;
	struct rawcb rp;
	struct ifaddr ifa;
	struct ifnet ifp;
	struct mbuf *m;

	setup_raw(&so, &rp, &ifa, &ifp, 0x0100000AU);
	rp.rcb_proto.sp_family = AF_INET;

	m = new_packet();
	CHECK_EQ_INT(ren_output(m, &so), EPROTOTYPE);
	CHECK_EQ_INT(dn_mock_ifa_ifwithaddr_calls, 0);
	CHECK_EQ_INT(dn_mbuf_live(), 0);
}

static void
test_no_laddr(void)
{
	struct socket so;
	struct rawcb rp;
	struct ifaddr ifa;
	struct ifnet ifp;
	struct mbuf *m;

	setup_raw(&so, &rp, &ifa, &ifp, 0x0100000AU);
	rp.rcb_flags = 0;

	m = new_packet();
	CHECK_EQ_INT(ren_output(m, &so), EADDRNOTAVAIL);
	CHECK_EQ_INT(dn_mock_ifa_ifwithaddr_calls, 0);
	CHECK_EQ_INT(mock_output_calls, 0);
	CHECK_EQ_INT(dn_mbuf_live(), 0);
}

static void
test_addr_unavailable(void)
{
	struct socket so;
	struct rawcb rp;
	struct ifaddr ifa;
	struct ifnet ifp;
	struct mbuf *m;

	setup_raw(&so, &rp, &ifa, &ifp, 0x0100000AU);
	dn_mock_ifa_result = NULL;

	m = new_packet();
	CHECK_EQ_INT(ren_output(m, &so), EADDRNOTAVAIL);
	CHECK_EQ_INT(dn_mock_ifa_ifwithaddr_calls, 1);
	CHECK_EQ_INT(mock_output_calls, 0);
	CHECK_EQ_INT(dn_mbuf_live(), 0);
}

static void
test_dispatch(void)
{
	struct socket so;
	struct rawcb rp;
	struct ifaddr ifa;
	struct ifnet ifp;
	struct mbuf *m;

	setup_raw(&so, &rp, &ifa, &ifp, 0x0100000AU);

	m = new_packet();
	CHECK_EQ_INT(ren_output(m, &so), 0);
	CHECK_EQ_INT(dn_mock_ifa_ifwithaddr_calls, 1);
	CHECK_EQ_INT(mock_output_calls, 1);
	CHECK_EQ_INT(mock_output_last, m);
	CHECK_EQ_INT(dn_mbuf_live(), 0);
}

static void
test_zero_addr(void)
{
	struct socket so;
	struct rawcb rp;
	struct ifaddr ifa;
	struct ifnet ifp;
	struct mbuf *m;

	setup_raw(&so, &rp, &ifa, &ifp, 0);

	m = new_packet();
	CHECK_EQ_INT(ren_output(m, &so), EADDRNOTAVAIL);
	CHECK_EQ_INT(dn_mock_ifa_ifwithaddr_calls, 0);
	CHECK_EQ_INT(mock_output_calls, 0);
	CHECK_EQ_INT(dn_mbuf_live(), 0);
}

static void
test_zero_addr_after_dispatch(void)
{
	struct socket so;
	struct rawcb rp;
	struct ifaddr ifa;
	struct ifnet ifp;
	struct mbuf *m;

	setup_raw(&so, &rp, &ifa, &ifp, 0x0100000AU);

	/* A successful call leaves a valid `ifa` in the driver's stack frame. */
	m = new_packet();
	CHECK_EQ_INT(ren_output(m, &so), 0);
	CHECK_EQ_INT(mock_output_calls, 1);
	CHECK_EQ_INT(dn_mock_ifa_ifwithaddr_calls, 1);

	/* The zero-address call must not reuse it. */
	m = new_packet();
	raw_local(&rp)->sin_addr.s_addr = 0;
	CHECK_EQ_INT(ren_output(m, &so), EADDRNOTAVAIL);
	CHECK_EQ_INT(dn_mock_ifa_ifwithaddr_calls, 1);
	CHECK_EQ_INT(mock_output_calls, 1);
	CHECK_EQ_INT(dn_mbuf_live(), 0);
}

int
main(void)
{
	dn_test_reset();
	dn_mbuf_reset();

	test_null_rp();
	test_wrong_family();
	test_no_laddr();
	test_addr_unavailable();
	test_dispatch();
	test_zero_addr();
	test_zero_addr_after_dispatch();

	return dn_test_summary("L2 output");
}
