/*
 * L2: receive descriptor and buffer-management path.
 *
 * Covers RDA release/re-link, EOL chasing, RWP advancement, receive
 * length/pointer validation and the known same-entry EOL defect.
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

static unsigned short *
rda_entry(int i)
{
	return (unsigned short *)(void *)(fx.arena + DN_RDA_OFFSET +
	    (i * DN_RD_SIZE));
}

static void
fill_pattern(unsigned char *buf, int len, int seed)
{
	int i;

	for (i = 0; i < len; i++)
		buf[i] = (unsigned char)((i * 29 + seed * 13 + 5) & 0xFF);
}

static void
build_eth_frame(unsigned char *frame, int len, unsigned short type)
{
	unsigned short *tp;

	fill_pattern(frame, len, 19);
	frame[0] = 0x02;
	frame[1] = 0x00;
	frame[2] = 0x00;
	frame[3] = 0x00;
	frame[4] = 0x00;
	frame[5] = 0x03;
	tp = (unsigned short *)(void *)(frame + 12);
	*tp = type;
}

static void
setup(void)
{
	dn_fixture_init(&fx, DN_FIXTURE_UNIT);
	dn_fixture_init_card(&fx);
}

static int
count_eol(void)
{
	int i, count = 0;

	for (i = 0; i < DN_NUM_RDS; i++) {
		if (rda_entry(i)[DN_RD_LINK] & 0x0001)
			count++;
	}
	return count;
}

static int
eol_index(void)
{
	int i;

	for (i = 0; i < DN_NUM_RDS; i++) {
		if (rda_entry(i)[DN_RD_LINK] & 0x0001)
			return i;
	}
	return -1;
}

static unsigned short
rwp(void)
{
	return sonic_sim_reg_read(&fx.sim, SONIC_REG_RWP);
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

static void
test_rx_one_frame(void)
{
	unsigned char frame[64];
	unsigned short *rda0;
	unsigned short *rda7;
	unsigned int base;

	setup();

	rda0 = rda_entry(0);
	rda7 = rda_entry(7);
	base = fx.arena_phys + DN_RRA_OFFSET;

	build_eth_frame(frame, (int)sizeof(frame), ETHERTYPE_IP);
	CHECK_EQ_INT(sonic_sim_rx_frame(&fx.sim, frame, (int)sizeof(frame)),
	    0);
	CHECK_EQ_INT(rda0[DN_RD_STATUS] & RCR_PRX, RCR_PRX);
	CHECK_EQ_INT(rda0[DN_RD_PKTLEN], (int)sizeof(frame) + 4);
	CHECK_EQ_INT(rda0[DN_RD_INUSE], 0);

	dn_rpkt(fx.sc);

	CHECK_EQ_INT(fx.sc->dn_if.if_ipackets, 1);
	CHECK_EQ_INT(ipintrq.ifq_len, 1);
	CHECK_EQ_INT(fx.sc->rx_next, 1);
	CHECK_EQ_INT(fx.sc->eol_rx, 0);
	CHECK_EQ_INT(fx.sc->tx_active, 0);

	CHECK_EQ_INT(rda0[DN_RD_STATUS], 0);
	CHECK_EQ_INT(rda0[DN_RD_INUSE], 1);
	CHECK_EQ_INT(rda0[DN_RD_LINK] & 0x0001, 1);
	CHECK_EQ_INT(rda0[DN_RD_LINK] & 0xFFFE,
	    (fx.arena_phys + DN_RDA_OFFSET + DN_RD_SIZE) & 0xFFFE);

	/* EOL moved off the old tail descriptor. */
	CHECK_EQ_INT(rda7[DN_RD_LINK] & 0x0001, 0);

	/* RWP wrapped from the last RRA entry back to the base. */
	CHECK_EQ_INT(rwp(), base & 0xFFFF);
	CHECK_EQ_INT(count_eol(), 1);
	CHECK_EQ_INT(eol_index(), 0);

	drain_queue(&ipintrq);
	CHECK_EQ_INT(dn_mbuf_live(), 0);
}

static void
test_ring_cycle(void)
{
	unsigned char frame[64];
	unsigned int base;
	int i;

	setup();

	base = fx.arena_phys + DN_RRA_OFFSET;

	for (i = 0; i < DN_NUM_RDS; i++) {
		build_eth_frame(frame, (int)sizeof(frame), ETHERTYPE_IP);
		frame[20] = (unsigned char)i;
		CHECK_EQ_INT(sonic_sim_rx_frame(&fx.sim, frame,
		    (int)sizeof(frame)), 0);
		dn_rpkt(fx.sc);

		CHECK_EQ_INT(fx.sc->rx_next, (i + 1) % DN_NUM_RDS);
		CHECK_EQ_INT(fx.sc->eol_rx, i);
		CHECK_EQ_INT(count_eol(), 1);
		CHECK_EQ_INT(eol_index(), i);
		CHECK_EQ_INT(rwp(), (base + (i * DN_RR_SIZE)) & 0xFFFF);
	}

	CHECK_EQ_INT(fx.sc->dn_if.if_ipackets, DN_NUM_RDS);
	CHECK_EQ_INT(ipintrq.ifq_len, DN_NUM_RDS);

	drain_queue(&ipintrq);
	CHECK_EQ_INT(dn_mbuf_live(), 0);
}

static void
test_rx_length_errors(void)
{
	unsigned short *rda;
	unsigned int base;
	unsigned int buf_phys;

	setup();

	rda = rda_entry(0);
	base = fx.arena_phys + DN_RRA_OFFSET;
	buf_phys = fx.arena_phys + DN_RB_OFFSET;

	/* Too short: 17 is below header + FCS (18). */
	rda[DN_RD_STATUS] = RCR_PRX;
	rda[DN_RD_PKTLEN] = 17;
	rda[DN_RD_PKTPTR_L] = (unsigned short)(buf_phys & 0xFFFF);
	rda[DN_RD_PKTPTR_H] = (unsigned short)(buf_phys >> 16);
	rda[DN_RD_INUSE] = 0;

	dn_rpkt(fx.sc);

	CHECK_EQ_INT(fx.sc->dn_if.if_ipackets, 1);
	CHECK_EQ_INT(ipintrq.ifq_len, 0);
	CHECK_EQ_INT(dn_mbuf_live(), 0);
	CHECK_EQ_INT(rda[DN_RD_STATUS], 0);
	CHECK_EQ_INT(rda[DN_RD_INUSE], 1);
	CHECK_EQ_INT(fx.sc->rx_next, 1);
	CHECK_EQ_INT(rwp(), base & 0xFFFF);

	setup();

	/* Too long: maximum frame + FCS is 1518. */
	rda = rda_entry(0);
	rda[DN_RD_STATUS] = RCR_PRX;
	rda[DN_RD_PKTLEN] = 1523;
	rda[DN_RD_PKTPTR_L] = (unsigned short)(buf_phys & 0xFFFF);
	rda[DN_RD_PKTPTR_H] = (unsigned short)(buf_phys >> 16);
	rda[DN_RD_INUSE] = 0;

	dn_rpkt(fx.sc);

	CHECK_EQ_INT(fx.sc->dn_if.if_ipackets, 1);
	CHECK_EQ_INT(ipintrq.ifq_len, 0);
	CHECK_EQ_INT(dn_mbuf_live(), 0);
	CHECK_EQ_INT(fx.sc->rx_next, 1);
}

static void
test_rx_wild_pointer(void)
{
	unsigned short *rda;
	unsigned int bad_phys;

	setup();

	rda = rda_entry(0);
	bad_phys = fx.arena_phys + fx.arena_size + 0x1000;
	rda[DN_RD_STATUS] = RCR_PRX;
	rda[DN_RD_PKTLEN] = 64;
	rda[DN_RD_PKTPTR_L] = (unsigned short)(bad_phys & 0xFFFF);
	rda[DN_RD_PKTPTR_H] = (unsigned short)(bad_phys >> 16);
	rda[DN_RD_INUSE] = 0;

	dn_rpkt(fx.sc);

	CHECK_EQ_INT(fx.sc->dn_if.if_ipackets, 1);
	CHECK_EQ_INT(ipintrq.ifq_len, 0);
	CHECK_EQ_INT(dn_mbuf_live(), 0);
	CHECK_EQ_INT(rda[DN_RD_STATUS], 0);
	CHECK_EQ_INT(rda[DN_RD_INUSE], 1);
	CHECK_EQ_INT(fx.sc->rx_next, 1);
}

static void
test_rx_no_prx(void)
{
	unsigned short *rda;

	setup();
	rda = rda_entry(0);
	rda[DN_RD_STATUS] = 0;
	dn_rpkt(fx.sc);

	CHECK_EQ_INT(fx.sc->dn_if.if_ipackets, 0);
	CHECK_EQ_INT(ipintrq.ifq_len, 0);
	CHECK_EQ_INT(fx.sc->rx_next, 0);
	CHECK_EQ_INT(fx.sc->eol_rx, DN_NUM_RDS - 1);
}

static void
test_rx_eol_same_entry(void)
{
	unsigned char frame[64];
	unsigned short *rda;
	unsigned int buf_phys;

	setup();

	rda = rda_entry(DN_NUM_RDS - 1);
	buf_phys = fx.arena_phys + DN_RB_OFFSET;

	/*
	 * Force the driver to consume the descriptor that currently
	 * carries EOL.  The SONIC can do this when it starts at the tail
	 * of the ring.
	 */
	build_eth_frame(frame, (int)sizeof(frame), 0x1234);
	bcopy(frame, fx.arena + DN_RB_OFFSET, sizeof(frame));

	rda[DN_RD_STATUS] = RCR_PRX;
	rda[DN_RD_PKTLEN] = (unsigned short)(sizeof(frame) + 4);
	rda[DN_RD_PKTPTR_L] = (unsigned short)(buf_phys & 0xFFFF);
	rda[DN_RD_PKTPTR_H] = (unsigned short)(buf_phys >> 16);
	rda[DN_RD_INUSE] = 0;
	fx.sc->rx_next = DN_NUM_RDS - 1;

	dn_rpkt(fx.sc);

	/*
	 * When rx_entry == sc->eol_rx, EOL must stay on the descriptor
	 * we just recycled.  The link rewrite preserves the flag instead
	 * of silently dropping the ring's only terminator.
	 */
	CHECK_EQ_INT(count_eol(), 1);
	CHECK((rda[DN_RD_LINK] & 0x0001) != 0);
	CHECK_EQ_INT(fx.sc->eol_rx, DN_NUM_RDS - 1);

	/* The descriptor is still released cleanly. */
	CHECK_EQ_INT(rda[DN_RD_STATUS], 0);
	CHECK_EQ_INT(rda[DN_RD_INUSE], 1);
	CHECK_EQ_INT(dn_mbuf_live(), 0);
}

static void
test_sim_rejects_disabled(void)
{
	unsigned char frame[64];

	dn_fixture_init(&fx, DN_FIXTURE_UNIT);
	build_eth_frame(frame, (int)sizeof(frame), ETHERTYPE_IP);

	CHECK_EQ_INT(sonic_sim_rx_frame(&fx.sim, frame, (int)sizeof(frame)),
	    -2);
}

static void
test_sim_no_descriptor(void)
{
	unsigned char frame[64];
	unsigned short *rda0;

	setup();
	rda0 = rda_entry(0);
	build_eth_frame(frame, (int)sizeof(frame), ETHERTYPE_IP);
	rda0[DN_RD_INUSE] = 0;

	CHECK_EQ_INT(sonic_sim_rx_frame(&fx.sim, frame, (int)sizeof(frame)),
	    -5);
	CHECK((sonic_sim_reg_read(&fx.sim, SONIC_REG_ISR) & ISR_RDE) != 0);
}

static void
test_rx_broadcast_status(void)
{
	unsigned char frame[64];
	unsigned short *rda0;
	int i;

	setup();
	rda0 = rda_entry(0);
	build_eth_frame(frame, (int)sizeof(frame), ETHERTYPE_IP);
	for (i = 0; i < 6; i++)
		frame[i] = 0xFF;

	CHECK_EQ_INT(sonic_sim_rx_frame(&fx.sim, frame, (int)sizeof(frame)),
	    0);
	CHECK_EQ_INT(rda0[DN_RD_STATUS] & RCR_BC, RCR_BC);
	CHECK_EQ_INT(rda0[DN_RD_STATUS] & RCR_PRX, RCR_PRX);
}

int
main(void)
{
	dn_test_reset();

	test_rx_one_frame();
	test_ring_cycle();
	test_rx_length_errors();
	test_rx_wild_pointer();
	test_rx_no_prx();
	test_rx_eol_same_entry();
	test_sim_rejects_disabled();
	test_sim_no_descriptor();
	test_rx_broadcast_status();

	return dn_test_summary("L2 RX path");
}
