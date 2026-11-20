/*
 * L2: interrupt handling and receive demultiplexing.
 *
 * Raises simulator ISR bits and runs dnint() exactly as the kernel
 * would, checking transmit completion, packet delivery, error counters
 * and the write-to-clear handshake.
 */

#include <stdio.h>
#include <string.h>

#include <aux_compat.h>
#include "if_dn.h"

#include "kernel_mock.h"
#include "mbuf_mock.h"
#include "sim_fixture.h"
#include "sonic_sim.h"
#include "test_util.h"

static struct dn_sim_fixture fx;

static void
fill_pattern(unsigned char *buf, int len, int seed)
{
	int i;

	for (i = 0; i < len; i++)
		buf[i] = (unsigned char)((i * 53 + seed * 17 + 7) & 0xFF);
}

static struct mbuf *
make_frame(int len, int seed)
{
	struct mbuf *m;

	m = dn_mbuf_alloc();
	if (m == NULL)
		return NULL;
	fill_pattern(mtod(m, unsigned char *), len, seed);
	m->m_len = len;
	return m;
}

static void
build_eth_frame(unsigned char *frame, int len, unsigned short type)
{
	unsigned short *tp;

	fill_pattern(frame, len, 11);
	frame[0] = 0x02;		/* unicast */
	frame[1] = 0x00;
	frame[2] = 0x00;
	frame[3] = 0x00;
	frame[4] = 0x00;
	frame[5] = 0x02;
	tp = (unsigned short *)(void *)(frame + 12);
	*tp = type;			/* host byte order, like the driver */
}

static void
setup(void)
{
	dn_fixture_init(&fx, DN_FIXTURE_UNIT);
	dn_fixture_init_card(&fx);
}

static void
drain_queue(struct ifqueue *q)
{
	struct mbuf *m;

	while ((m = q->ifq_head) != NULL) {
		IF_DEQUEUE(q, m);
		m_freem(m);
	}
}

static int
flatten_skip(struct mbuf *m, int skip, unsigned char *out, int cap)
{
	int copied = 0;

	while (m != NULL) {
		unsigned char *p = mtod(m, unsigned char *);
		int len = m->m_len;

		while (skip > 0 && len > 0) {
			skip--;
			p++;
			len--;
		}
		if (len > 0) {
			if (copied + len > cap)
				return -1;
			bcopy(p, out + copied, len);
			copied += len;
		}
		m = m->m_next;
	}
	return copied;
}

static void
test_txdn(void)
{
	struct args args;
	struct mbuf *m;

	setup();
	m = make_frame(80, 1);
	CHECK(m != NULL);
	IF_ENQUEUE(&fx.sc->dn_if.if_snd, m);
	dn_start(DN_FIXTURE_UNIT);

	CHECK((sonic_sim_reg_read(&fx.sim, SONIC_REG_ISR) & ISR_TXDN) != 0);
	CHECK_EQ_INT(fx.sc->tx_active, 1);

	bzero(&args, sizeof(args));
	args.a_dev = fx.sc->slot;
	dnint(&args);

	CHECK_EQ_INT(fx.sc->tx_active, 0);
	CHECK_EQ_INT(fx.sc->dn_if.if_opackets, 1);
	CHECK_EQ_INT(fx.sc->dn_if.if_oerrors, 0);
	CHECK_EQ_INT(sonic_sim_reg_read(&fx.sim, SONIC_REG_ISR), 0);
}

static void
test_txdn_safety_net(void)
{
	struct args args;
	struct mbuf *m;
	unsigned char frame[64];
	int before;

	setup();
	m = make_frame(80, 2);
	CHECK(m != NULL);
	IF_ENQUEUE(&fx.sc->dn_if.if_snd, m);
	dn_start(DN_FIXTURE_UNIT);
	CHECK_EQ_INT(fx.sc->tx_active, 1);

	/* Lose the TXDN interrupt, as the driver's comment describes. */
	sonic_sim_reg_write(&fx.sim, SONIC_REG_ISR, ISR_ALL_INTS);
	CHECK_EQ_INT(sonic_sim_reg_read(&fx.sim, SONIC_REG_ISR), 0);

	build_eth_frame(frame, (int)sizeof(frame), ETHERTYPE_IP);
	before = sonic_sim_tx_count(&fx.sim);
	CHECK_EQ_INT(sonic_sim_rx_frame(&fx.sim, frame, (int)sizeof(frame)),
	    0);

	bzero(&args, sizeof(args));
	args.a_dev = fx.sc->slot;
	dnint(&args);

	/* RX is delivered, and the safety-net pump reaps the TX. */
	CHECK_EQ_INT(fx.sc->dn_if.if_ipackets, 1);
	CHECK_EQ_INT(fx.sc->dn_if.if_opackets, 1);
	CHECK_EQ_INT(fx.sc->tx_active, 0);
	CHECK_EQ_INT(sonic_sim_tx_count(&fx.sim), before);
	CHECK_EQ_INT(sonic_sim_reg_read(&fx.sim, SONIC_REG_ISR), 0);

	drain_queue(&ipintrq);
	CHECK_EQ_INT(dn_mbuf_live(), 0);
}

static void
test_rx_ip(void)
{
	struct args args;
	unsigned char frame[64];
	unsigned char got[64];
	struct mbuf *m;
	int n;

	setup();
	build_eth_frame(frame, (int)sizeof(frame), ETHERTYPE_IP);
	CHECK_EQ_INT(sonic_sim_rx_frame(&fx.sim, frame, (int)sizeof(frame)),
	    0);
	CHECK((sonic_sim_reg_read(&fx.sim, SONIC_REG_ISR) & ISR_PKTRX) != 0);

	bzero(&args, sizeof(args));
	args.a_dev = fx.sc->slot;
	dnint(&args);

	CHECK_EQ_INT(fx.sc->dn_if.if_ipackets, 1);
	CHECK_EQ_INT(fx.sc->dn_if.if_ierrors, 0);
	CHECK_EQ_INT(dn_mock_sched_ip_calls, 1);
	CHECK_EQ_INT(ipintrq.ifq_len, 1);

	m = ipintrq.ifq_head;
	CHECK(m != NULL);
	if (m != NULL) {
		n = flatten_skip(m, (int)sizeof(struct ifnet *),
		    got, (int)sizeof(got));
		CHECK_EQ_INT(n, (int)sizeof(frame) - 14);
		if (n == (int)sizeof(frame) - 14)
			CHECK_EQ_MEM(got, frame + 14, (size_t)n);
	}

	drain_queue(&ipintrq);
	CHECK_EQ_INT(dn_mbuf_live(), 0);
	CHECK_EQ_INT(sonic_sim_reg_read(&fx.sim, SONIC_REG_ISR), 0);
}

static void
test_rx_arp(void)
{
	struct args args;
	unsigned char frame[64];

	setup();
	build_eth_frame(frame, (int)sizeof(frame), ETHERTYPE_ARP);
	CHECK_EQ_INT(sonic_sim_rx_frame(&fx.sim, frame, (int)sizeof(frame)),
	    0);

	bzero(&args, sizeof(args));
	args.a_dev = fx.sc->slot;
	dnint(&args);

	CHECK_EQ_INT(fx.sc->dn_if.if_ipackets, 1);
	CHECK_EQ_INT(dn_mock_arpinput_calls, 1);
	CHECK_EQ_INT(ipintrq.ifq_len, 0);
	CHECK_EQ_INT(dn_mbuf_live(), 0);
}

static void
test_rx_revarp(void)
{
	struct args args;
	unsigned char frame[64];

	setup();
	build_eth_frame(frame, (int)sizeof(frame), ETHERTYPE_REVARP);
	CHECK_EQ_INT(sonic_sim_rx_frame(&fx.sim, frame, (int)sizeof(frame)),
	    0);

	bzero(&args, sizeof(args));
	args.a_dev = fx.sc->slot;
	dnint(&args);

	CHECK_EQ_INT(fx.sc->dn_if.if_ipackets, 1);
	CHECK_EQ_INT(dn_mock_revarpinput_calls, 1);
	CHECK_EQ_INT(dn_mbuf_live(), 0);
}

static void
test_rx_unknown(void)
{
	struct args args;
	unsigned char frame[64];

	setup();
	build_eth_frame(frame, (int)sizeof(frame), 0x1234);
	CHECK_EQ_INT(sonic_sim_rx_frame(&fx.sim, frame, (int)sizeof(frame)),
	    0);

	bzero(&args, sizeof(args));
	args.a_dev = fx.sc->slot;
	dnint(&args);

	CHECK_EQ_INT(fx.sc->dn_if.if_ipackets, 1);
	CHECK_EQ_INT(ipintrq.ifq_len, 0);
	CHECK_EQ_INT(etintrq.ifq_len, 0);
	CHECK_EQ_INT(dn_mbuf_live(), 0);
}

#ifdef APPLETALK
static void
test_rx_appletalk(void)
{
	struct args args;
	unsigned char frame[64];

	setup();
	/* 802.3 length field, so the driver takes the AppleTalk path. */
	build_eth_frame(frame, (int)sizeof(frame), 100);
	CHECK_EQ_INT(sonic_sim_rx_frame(&fx.sim, frame, (int)sizeof(frame)),
	    0);

	bzero(&args, sizeof(args));
	args.a_dev = fx.sc->slot;
	dnint(&args);

	CHECK_EQ_INT(fx.sc->dn_if.if_ipackets, 1);
	CHECK_EQ_INT(dn_mock_sched_et_calls, 1);
	CHECK_EQ_INT(etintrq.ifq_len, 1);

	drain_queue(&etintrq);
	CHECK_EQ_INT(dn_mbuf_live(), 0);
}
#endif

static void
test_rx_burst(void)
{
	struct args args;
	unsigned char frame[64];
	int i;

	setup();
	for (i = 0; i < 3; i++) {
		build_eth_frame(frame, (int)sizeof(frame), ETHERTYPE_IP);
		frame[20] = (unsigned char)i;
		CHECK_EQ_INT(sonic_sim_rx_frame(&fx.sim, frame,
		    (int)sizeof(frame)), 0);
	}

	bzero(&args, sizeof(args));
	args.a_dev = fx.sc->slot;
	dnint(&args);

	CHECK_EQ_INT(fx.sc->dn_if.if_ipackets, 3);
	CHECK_EQ_INT(dn_mock_sched_ip_calls, 3);
	CHECK_EQ_INT(ipintrq.ifq_len, 3);
	CHECK_EQ_INT(fx.sc->rx_next, 3);

	drain_queue(&ipintrq);
	CHECK_EQ_INT(dn_mbuf_live(), 0);
}

static void
test_rx_errors(void)
{
	struct args args;
	int rrra_before;

	setup();
	rrra_before = fx.sim.rrra_loads;

	/* Move RRP away from base so the RBA handler's reload is visible. */
	sonic_sim_reg_write(&fx.sim, SONIC_REG_RRP,
	    (unsigned short)((fx.arena_phys + DN_RRA_OFFSET +
	    DN_RR_SIZE) & 0xFFFF));
	sonic_sim_raise_isr(&fx.sim, ISR_RBA);

	bzero(&args, sizeof(args));
	args.a_dev = fx.sc->slot;
	dnint(&args);

	CHECK_EQ_INT(fx.sc->dn_if.if_ierrors, 1);
	CHECK_EQ_INT(sonic_sim_reg_read(&fx.sim, SONIC_REG_RRP),
	    (fx.arena_phys + DN_RRA_OFFSET) & 0xFFFF);
	CHECK_EQ_INT(fx.sim.rrra_loads, rrra_before + 1);
	CHECK_EQ_INT(sonic_sim_reg_read(&fx.sim, SONIC_REG_ISR), 0);

	sonic_sim_raise_isr(&fx.sim, ISR_RDE | ISR_RBE);
	dnint(&args);
	CHECK_EQ_INT(fx.sc->dn_if.if_ierrors, 3);
	CHECK_EQ_INT(sonic_sim_reg_read(&fx.sim, SONIC_REG_ISR), 0);
}

static void
test_unset_slot(void)
{
	struct args args;
	struct mbuf *m;

	setup();
	m = make_frame(80, 12);
	CHECK(m != NULL);
	IF_ENQUEUE(&fx.sc->dn_if.if_snd, m);
	dn_start(DN_FIXTURE_UNIT);
	CHECK_EQ_INT(fx.sc->tx_active, 1);
	CHECK_EQ_INT(dn_units[5], 0);	/* zero-initialised, unconfigured */

	/*
	 * dn_units[] is zero-initialised, so an unconfigured slot would
	 * alias unit 0.  dnint() must reject it instead of servicing the
	 * wrong card.  The pending TXDN proves the interrupt was ignored.
	 */
	bzero(&args, sizeof(args));
	args.a_dev = 5;
	dnint(&args);
	CHECK_EQ_INT(fx.sc->dn_if.if_opackets, 0);
	CHECK_EQ_INT(fx.sc->tx_active, 1);
	CHECK((sonic_sim_reg_read(&fx.sim, SONIC_REG_ISR) & ISR_TXDN) != 0);
}

static void
test_out_of_range_slot(void)
{
	struct args args;
	struct mbuf *m;

	setup();
	m = make_frame(80, 13);
	CHECK(m != NULL);
	IF_ENQUEUE(&fx.sc->dn_if.if_snd, m);
	dn_start(DN_FIXTURE_UNIT);
	CHECK_EQ_INT(fx.sc->tx_active, 1);

	/* Both ends of the slot index must be rejected before indexing. */
	bzero(&args, sizeof(args));
	args.a_dev = 100;
	dnint(&args);
	CHECK_EQ_INT(fx.sc->dn_if.if_opackets, 0);
	CHECK_EQ_INT(fx.sc->tx_active, 1);
	CHECK((sonic_sim_reg_read(&fx.sim, SONIC_REG_ISR) & ISR_TXDN) != 0);

	args.a_dev = -1;
	dnint(&args);
	CHECK_EQ_INT(fx.sc->dn_if.if_opackets, 0);
	CHECK_EQ_INT(fx.sc->tx_active, 1);
}

int
main(void)
{
	dn_test_reset();

	test_txdn();
	test_txdn_safety_net();
	test_rx_ip();
	test_rx_arp();
	test_rx_revarp();
	test_rx_unknown();
#ifdef APPLETALK
	test_rx_appletalk();
#endif
	test_rx_burst();
	test_rx_errors();
	test_unset_slot();
	test_out_of_range_slot();

	return dn_test_summary("L2 interrupts");
}
