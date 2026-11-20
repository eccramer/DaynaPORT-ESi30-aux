/*
 * Mock kernel services for host-side tests.
 *
 * Everything here exists to satisfy the extern references in if_dn.c
 * when it is linked into a user-space test binary.  None of these
 * routines touch hardware.  Tests can script return values and inspect
 * call counters through kernel_mock.h.
 */

#include <aux_compat.h>

#include "kernel_mock.h"

/*
 * The driver expects these to be supplied by autoconfiguration.
 */
int dncnt;
int dnaddr[16];

/*
 * Kernel protocol tables and queues.
 */
struct ifnet loif;
struct protosw ensw[1];
struct ifqueue ipintrq;
struct ifqueue etintrq;

/*
 * NETISR_ET is a pointer on A/UX.  Point it at a valid int so code that
 * dereferences it cannot crash, even though the tests never dispatch.
 */
static int dn_mock_netisr_et = 5;
int *dn_test_netisr_et = &dn_mock_netisr_et;

/* Scriptable results. */
int            dn_mock_iocheck_result;
char          *dn_mock_kmem_result;
struct ifaddr *dn_mock_ifa_result;
struct rawcb  *dn_mock_rawcb_result;

/* Call counters. */
int dn_mock_ifattach_calls;
int dn_mock_arpwhohas_calls;
int dn_mock_arpinput_calls;
int dn_mock_revarpinput_calls;
int dn_mock_looutput_calls;
int dn_mock_sched_ip_calls;
int dn_mock_sched_et_calls;
int dn_mock_sched_other_calls;
int dn_mock_sched_last;
int dn_mock_splimp_calls;
int dn_mock_kmem_calls;
int dn_mock_ifa_ifwithaddr_calls;
int dn_mock_sotorawcb_calls;

void
dn_kernel_reset(void)
{
	dn_mock_iocheck_result = 0;
	dn_mock_kmem_result = NULL;
	dn_mock_ifa_result = NULL;
	dn_mock_rawcb_result = NULL;

	dn_mock_ifattach_calls = 0;
	dn_mock_arpwhohas_calls = 0;
	dn_mock_arpinput_calls = 0;
	dn_mock_revarpinput_calls = 0;
	dn_mock_looutput_calls = 0;
	dn_mock_sched_ip_calls = 0;
	dn_mock_sched_et_calls = 0;
	dn_mock_sched_other_calls = 0;
	dn_mock_sched_last = -1;
	dn_mock_splimp_calls = 0;
	dn_mock_kmem_calls = 0;
	dn_mock_ifa_ifwithaddr_calls = 0;
	dn_mock_sotorawcb_calls = 0;
}

int
splimp(void)
{
	dn_mock_splimp_calls++;
	return 0;
}

int
splx(int s)
{
	return s;
}

/*
 * The real kmem_alloc() returns A/UX kernel virtual addresses.  L2
 * tests that exercise dn_init() can script a result; the rest get NULL,
 * which makes dn_init() fail cleanly instead of handing back a 64-bit
 * host pointer the driver would truncate.
 */
char *
kmem_alloc(size)
	unsigned int size;
{
	(void)size;
	dn_mock_kmem_calls++;
	return dn_mock_kmem_result;
}

int
iocheck(unsigned char *addr)
{
	(void)addr;
	return dn_mock_iocheck_result;
}

void
if_attach(struct ifnet *ifp)
{
	(void)ifp;
	dn_mock_ifattach_calls++;
}

int
arpresolve(struct arpcom *ac, struct mbuf *m, struct in_addr *dest,
    u_char *edst, int *usetrailers)
{
	(void)ac;
	(void)m;
	(void)dest;
	(void)usetrailers;

	edst[0] = 0x02;
	edst[1] = 0x00;
	edst[2] = 0x00;
	edst[3] = 0x00;
	edst[4] = 0x00;
	edst[5] = 0x01;
	return 1;
}

void
arpwhohas(struct arpcom *ac, struct in_addr *addr)
{
	(void)ac;
	(void)addr;
	dn_mock_arpwhohas_calls++;
}

void
arpinput(struct arpcom *ac, struct mbuf *m)
{
	(void)ac;
	dn_mock_arpinput_calls++;
	m_freem(m);
}

void
revarpinput(struct arpcom *ac, struct mbuf *m)
{
	(void)ac;
	dn_mock_revarpinput_calls++;
	m_freem(m);
}

int
looutput(struct ifnet *ifp, struct mbuf *m, struct sockaddr *dst)
{
	(void)ifp;
	(void)dst;
	dn_mock_looutput_calls++;
	m_freem(m);
	return 0;
}

void
schednetisr(int which)
{
	dn_mock_sched_last = which;
	if (which == NETISR_IP)
		dn_mock_sched_ip_calls++;
	else if (NETISR_ET != NULL && which == *NETISR_ET)
		dn_mock_sched_et_calls++;
	else
		dn_mock_sched_other_calls++;
}

struct ifaddr *
ifa_ifwithaddr(struct sockaddr *addr)
{
	(void)addr;
	dn_mock_ifa_ifwithaddr_calls++;
	return dn_mock_ifa_result;
}

u_long
in_lnaof(struct in_addr in)
{
	return (u_long)(in.s_addr & 0x00FFFFFFUL);
}

int
in_broadcast(struct in_addr in, struct ifnet *ifp)
{
	(void)in;
	(void)ifp;
	return 0;
}

struct rawcb *
sotorawcb(struct socket *so)
{
	(void)so;
	dn_mock_sotorawcb_calls++;
	return dn_mock_rawcb_result;
}
