/*
 * L2: transmit path against the SONIC simulator.
 *
 * Exercises dn_start(), descriptor programming, TX completion through
 * dn_tx_pump() and short-frame padding.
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
tda_entry(int i)
{
	return (unsigned short *)(void *)(fx.arena + DN_TDA_OFFSET +
	    (i * DN_TD_SIZE));
}

static void
fill_pattern(unsigned char *buf, int len, int seed)
{
	int i;

	for (i = 0; i < len; i++)
		buf[i] = (unsigned char)((i * 37 + seed * 11 + 3) & 0xFF);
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
enqueue(struct mbuf *m)
{
	IF_ENQUEUE(&fx.sc->dn_if.if_snd, m);
}

static void
test_start_empty_queue(void)
{
	int before;

	dn_fixture_init(&fx, DN_FIXTURE_UNIT);
	dn_fixture_init_card(&fx);
	before = sonic_sim_tx_count(&fx.sim);

	dn_start(DN_FIXTURE_UNIT);

	CHECK_EQ_INT(sonic_sim_tx_count(&fx.sim), before);
	CHECK_EQ_INT(fx.sc->tx_active, 0);
	CHECK_EQ_INT(fx.sc->tx_next, 0);
}

static void
test_start_single_frame(void)
{
	unsigned char want[100];
	struct mbuf *m;
	unsigned int tda_phys;
	unsigned short *tda;

	dn_fixture_init(&fx, DN_FIXTURE_UNIT);
	dn_fixture_init_card(&fx);

	fill_pattern(want, (int)sizeof(want), 1);
	m = make_frame((int)sizeof(want), 1);
	CHECK(m != NULL);
	enqueue(m);
	CHECK_EQ_INT(dn_mbuf_live(), 1);

	dn_start(DN_FIXTURE_UNIT);

	CHECK_EQ_INT(dn_mbuf_live(), 0);
	CHECK_EQ_INT(sonic_sim_tx_count(&fx.sim), 1);
	CHECK_EQ_INT(sonic_sim_tx_len(&fx.sim, 0), (int)sizeof(want));
	CHECK_EQ_MEM(sonic_sim_tx_frame(&fx.sim, 0), want, sizeof(want));

	CHECK_EQ_INT(fx.sc->tx_active, 1);
	CHECK_EQ_INT(fx.sc->tx_next, 1);

	tda = tda_entry(0);
	tda_phys = fx.arena_phys + DN_TDA_OFFSET;

	CHECK_EQ_INT(tda[DN_TD_STATUS], TCR_PTX);
	CHECK_EQ_INT(tda[DN_TD_CONFIG], 0);
	CHECK_EQ_INT(tda[DN_TD_PKTSIZE], (int)sizeof(want));
	CHECK_EQ_INT(tda[DN_TD_FRAGCOUNT], 1);
	CHECK_EQ_INT(tda[DN_TD_FRAGPTR_L],
	    (fx.arena_phys + DN_TXBUF_OFFSET) & 0xFFFF);
	CHECK_EQ_INT(tda[DN_TD_FRAGPTR_H],
	    (fx.arena_phys + DN_TXBUF_OFFSET) >> 16);
	CHECK_EQ_INT(tda[DN_TD_FRAGSIZE], (int)sizeof(want));
	CHECK_EQ_INT(tda[DN_TD_LINK], (tda_phys & 0xFFFF) | 0x0001);

	CHECK_EQ_INT(sonic_sim_reg_read(&fx.sim, SONIC_REG_CTDA),
	    tda_phys & 0xFFFF);
	CHECK_EQ_INT(sonic_sim_reg_read(&fx.sim, SONIC_REG_CR) & CR_TXP, 0);
}

static void
test_start_active_guard(void)
{
	struct mbuf *m, *got;
	int before;

	dn_fixture_init(&fx, DN_FIXTURE_UNIT);
	dn_fixture_init_card(&fx);

	fx.sc->tx_active = 1;
	m = make_frame(64, 2);
	CHECK(m != NULL);
	enqueue(m);
	before = sonic_sim_tx_count(&fx.sim);

	dn_start(DN_FIXTURE_UNIT);

	CHECK_EQ_INT(sonic_sim_tx_count(&fx.sim), before);
	CHECK_EQ_INT(fx.sc->dn_if.if_snd.ifq_len, 1);
	CHECK(fx.sc->dn_if.if_snd.ifq_head == m);

	IF_DEQUEUE(&fx.sc->dn_if.if_snd, got);
	m_freem(got);
	fx.sc->tx_active = 0;
}

static void
test_short_frame_padding(void)
{
	unsigned char frame[20];
	struct mbuf *m;

	dn_fixture_init(&fx, DN_FIXTURE_UNIT);
	dn_fixture_init_card(&fx);

	/* Poison the transmit buffer so any stale padding is visible. */
	bzero(fx.arena + DN_TXBUF_OFFSET, DN_TXBUF_SIZE);
	memset(fx.arena + DN_TXBUF_OFFSET, 0xA5, DN_TXBUF_SIZE);

	fill_pattern(frame, (int)sizeof(frame), 3);
	m = make_frame((int)sizeof(frame), 3);
	CHECK(m != NULL);
	enqueue(m);

	dn_start(DN_FIXTURE_UNIT);

	CHECK_EQ_INT(sonic_sim_tx_count(&fx.sim), 1);
	CHECK_EQ_INT(sonic_sim_tx_len(&fx.sim, 0), 60);
	CHECK_EQ_MEM(sonic_sim_tx_frame(&fx.sim, 0), frame, sizeof(frame));

	/*
	 * dn_start() raises the descriptor length to 60 to meet the
	 * Ethernet minimum.  The added padding must be zero, not whatever
	 * was left in TXBUF by an earlier packet.
	 */
	{
		const unsigned char *tx = sonic_sim_tx_frame(&fx.sim, 0);
		int i;

		for (i = (int)sizeof(frame); i < 60; i++)
			CHECK_EQ_INT(tx[i], 0);
	}
}

static void
test_short_frame_after_long_frame(void)
{
	unsigned char frame[20];
	struct mbuf *m;
	const unsigned char *tx;
	int i;

	dn_fixture_init(&fx, DN_FIXTURE_UNIT);
	dn_fixture_init_card(&fx);

	/* Poison the whole padding region with a real, longer packet. */
	m = make_frame(100, 7);
	CHECK(m != NULL);
	enqueue(m);
	dn_start(DN_FIXTURE_UNIT);
	CHECK_EQ_INT(dn_tx_pump(fx.sc), 1);

	/* Now send a short frame; none of the old bytes may leak out. */
	fill_pattern(frame, (int)sizeof(frame), 3);
	m = make_frame((int)sizeof(frame), 3);
	CHECK(m != NULL);
	enqueue(m);
	dn_start(DN_FIXTURE_UNIT);

	CHECK_EQ_INT(sonic_sim_tx_count(&fx.sim), 2);
	CHECK_EQ_INT(sonic_sim_tx_len(&fx.sim, 1), 60);
	tx = sonic_sim_tx_frame(&fx.sim, 1);
	CHECK_EQ_MEM(tx, frame, sizeof(frame));
	for (i = (int)sizeof(frame); i < 60; i++)
		CHECK_EQ_INT(tx[i], 0);
}

static void
test_tx_pump_success(void)
{
	struct mbuf *m;

	dn_fixture_init(&fx, DN_FIXTURE_UNIT);
	dn_fixture_init_card(&fx);

	m = make_frame(80, 4);
	CHECK(m != NULL);
	enqueue(m);
	dn_start(DN_FIXTURE_UNIT);
	CHECK_EQ_INT(fx.sc->tx_active, 1);

	CHECK_EQ_INT(dn_tx_pump(fx.sc), 1);
	CHECK_EQ_INT(fx.sc->tx_active, 0);
	CHECK_EQ_INT(fx.sc->dn_if.if_opackets, 1);
	CHECK_EQ_INT(fx.sc->dn_if.if_oerrors, 0);
}

static void
test_tx_pump_error(void)
{
	struct mbuf *m;
	unsigned short *tda;

	dn_fixture_init(&fx, DN_FIXTURE_UNIT);
	dn_fixture_init_card(&fx);

	m = make_frame(80, 5);
	CHECK(m != NULL);
	enqueue(m);
	dn_start(DN_FIXTURE_UNIT);

	tda = tda_entry(0);
	tda[DN_TD_STATUS] = TCR_EXC | TCR_FU;

	CHECK_EQ_INT(dn_tx_pump(fx.sc), 1);
	CHECK_EQ_INT(fx.sc->tx_active, 0);
	CHECK_EQ_INT(fx.sc->dn_if.if_opackets, 0);
	CHECK_EQ_INT(fx.sc->dn_if.if_oerrors, 1);
}

static void
test_tx_pump_not_finished(void)
{
	struct mbuf *m;
	unsigned short *tda;

	dn_fixture_init(&fx, DN_FIXTURE_UNIT);
	dn_fixture_init_card(&fx);

	m = make_frame(80, 6);
	CHECK(m != NULL);
	enqueue(m);
	dn_start(DN_FIXTURE_UNIT);

	tda = tda_entry(0);
	tda[DN_TD_STATUS] = 0;

	CHECK_EQ_INT(dn_tx_pump(fx.sc), 0);
	CHECK_EQ_INT(fx.sc->tx_active, 1);
	CHECK_EQ_INT(fx.sc->dn_if.if_opackets, 0);
	CHECK_EQ_INT(fx.sc->dn_if.if_oerrors, 0);
}

static void
test_tx_pump_starts_next(void)
{
	struct mbuf *m1, *m2;

	dn_fixture_init(&fx, DN_FIXTURE_UNIT);
	dn_fixture_init_card(&fx);

	m1 = make_frame(80, 7);
	m2 = make_frame(90, 8);
	CHECK(m1 != NULL && m2 != NULL);
	enqueue(m1);
	enqueue(m2);

	dn_start(DN_FIXTURE_UNIT);
	CHECK_EQ_INT(sonic_sim_tx_count(&fx.sim), 1);
	CHECK_EQ_INT(fx.sc->dn_if.if_snd.ifq_len, 1);

	CHECK_EQ_INT(dn_tx_pump(fx.sc), 1);
	CHECK_EQ_INT(fx.sc->dn_if.if_opackets, 1);
	CHECK_EQ_INT(sonic_sim_tx_count(&fx.sim), 2);
	CHECK_EQ_INT(fx.sc->tx_active, 1);
	CHECK_EQ_INT(fx.sc->dn_if.if_snd.ifq_len, 0);

	CHECK_EQ_INT(dn_tx_pump(fx.sc), 1);
	CHECK_EQ_INT(fx.sc->dn_if.if_opackets, 2);
	CHECK_EQ_INT(fx.sc->tx_active, 0);
	CHECK_EQ_INT(dn_mbuf_live(), 0);
}

static void
test_tx_ring_wrap(void)
{
	int i;

	dn_fixture_init(&fx, DN_FIXTURE_UNIT);
	dn_fixture_init_card(&fx);

	for (i = 0; i < DN_NUM_TDS + 1; i++) {
		struct mbuf *m = make_frame(70 + i, 9 + i);
		unsigned short *tda = tda_entry(i % DN_NUM_TDS);

		CHECK(m != NULL);
		enqueue(m);
		dn_start(DN_FIXTURE_UNIT);
		CHECK_EQ_INT(sonic_sim_tx_count(&fx.sim), i + 1);
		CHECK_EQ_INT(tda[DN_TD_STATUS], TCR_PTX);
		CHECK_EQ_INT(tda[DN_TD_LINK] & 0x0001, 1);
		CHECK_EQ_INT(tda[DN_TD_PKTSIZE], 70 + i);

		CHECK_EQ_INT(dn_tx_pump(fx.sc), 1);
	}

	CHECK_EQ_INT(fx.sc->tx_next, 1);
	CHECK_EQ_INT(fx.sc->dn_if.if_opackets, DN_NUM_TDS + 1);
}

int
main(void)
{
	dn_test_reset();

	test_start_empty_queue();
	test_start_single_frame();
	test_start_active_guard();
	test_short_frame_padding();
	test_short_frame_after_long_frame();
	test_tx_pump_success();
	test_tx_pump_error();
	test_tx_pump_not_finished();
	test_tx_pump_starts_next();
	test_tx_ring_wrap();

	return dn_test_summary("L2 start/TX");
}
