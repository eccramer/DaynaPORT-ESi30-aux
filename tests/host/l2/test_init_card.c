/*
 * L2: SONIC initialisation sequence.
 *
 * Runs the production dn_init_card() against the active simulator and
 * checks the descriptor rings, register programming, CAM load and
 * command handshake.  No real hardware is touched.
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

extern int dncnt;
extern int dnaddr[];

static struct dn_sim_fixture fx;

static unsigned short *
tda_entry(int i)
{
	return (unsigned short *)(void *)(fx.arena + DN_TDA_OFFSET +
	    (i * DN_TD_SIZE));
}

static unsigned short *
rda_entry(int i)
{
	return (unsigned short *)(void *)(fx.arena + DN_RDA_OFFSET +
	    (i * DN_RD_SIZE));
}

static unsigned short *
rra_entry(int i)
{
	return (unsigned short *)(void *)(fx.arena + DN_RRA_OFFSET +
	    (i * DN_RR_SIZE));
}

static unsigned short *
cda_entry(int i)
{
	return (unsigned short *)(void *)(fx.arena + DN_CDA_OFFSET +
	    (i * DN_CD_SIZE));
}

static void
test_ring_layout(void)
{
	unsigned int rda_phys;
	unsigned int tda_phys;
	unsigned int rra_phys;
	int i;

	dn_fixture_init(&fx, DN_FIXTURE_UNIT);
	dn_fixture_init_card(&fx);

	rda_phys = fx.arena_phys + DN_RDA_OFFSET;
	tda_phys = fx.arena_phys + DN_TDA_OFFSET;
	rra_phys = fx.arena_phys + DN_RRA_OFFSET;

	for (i = 0; i < DN_NUM_TDS; i++) {
		unsigned short *tda = tda_entry(i);

		CHECK_EQ_INT(tda[DN_TD_STATUS], 0);
		CHECK_EQ_INT(tda[DN_TD_LINK], 0x0001);
	}

	for (i = 0; i < DN_NUM_RDS; i++) {
		unsigned short *rda = rda_entry(i);
		int next = (i + 1) % DN_NUM_RDS;
		unsigned int next_phys = rda_phys + (next * DN_RD_SIZE);
		unsigned short want_link;

		want_link = (unsigned short)(next_phys & 0xFFFF);
		if (next == 0)
			want_link |= 0x0001;

		CHECK_EQ_INT(rda[DN_RD_STATUS], 0);
		CHECK_EQ_INT(rda[DN_RD_INUSE], 1);
		CHECK_EQ_INT(rda[DN_RD_LINK], want_link);
	}

	for (i = 0; i < DN_NUM_RRS; i++) {
		unsigned short *rra = rra_entry(i);
		unsigned int buf_phys = fx.arena_phys + DN_RB_OFFSET +
		    (i * DN_RBSIZE * 2);

		CHECK_EQ_INT(rra[DN_RR_BUFPTR_L], buf_phys & 0xFFFF);
		CHECK_EQ_INT(rra[DN_RR_BUFPTR_H], (buf_phys >> 16) & 0xFFFF);
		CHECK_EQ_INT(rra[DN_RR_BUFSIZE_L], DN_RBSIZE);
		CHECK_EQ_INT(rra[DN_RR_BUFSIZE_H], 0);
	}

	CHECK_EQ_INT(tda_phys, fx.arena_phys);
	CHECK_EQ_INT(rda_phys, fx.arena_phys + 0x80);
	CHECK_EQ_INT(rra_phys, fx.arena_phys + 0x160);
}

static void
test_registers(void)
{
	unsigned short want_dcr;
	unsigned short want_imr;
	int i;

	dn_fixture_init(&fx, DN_FIXTURE_UNIT);
	dn_fixture_init_card(&fx);

	want_dcr = DCR_EXBUS | DCR_DW32 | DCR_BMS | DCR_RFT1 | DCR_TFT0;
	want_imr = IMR_PKTRXEN | IMR_TXDNEN | IMR_RDEEN |
	    IMR_RBEEN | IMR_RBAEN;

	CHECK_EQ_INT(sonic_sim_reg_read(&fx.sim, SONIC_REG_UTDA),
	    (fx.arena_phys + DN_TDA_OFFSET) >> 16);
	CHECK_EQ_INT(sonic_sim_reg_read(&fx.sim, SONIC_REG_CTDA),
	    (fx.arena_phys + DN_TDA_OFFSET) & 0xFFFF);
	CHECK_EQ_INT(sonic_sim_reg_read(&fx.sim, SONIC_REG_URDA),
	    (fx.arena_phys + DN_RDA_OFFSET) >> 16);
	CHECK_EQ_INT(sonic_sim_reg_read(&fx.sim, SONIC_REG_CRDA),
	    (fx.arena_phys + DN_RDA_OFFSET) & 0xFFFF);
	CHECK_EQ_INT(sonic_sim_reg_read(&fx.sim, SONIC_REG_URRA),
	    (fx.arena_phys + DN_RRA_OFFSET) >> 16);
	CHECK_EQ_INT(sonic_sim_reg_read(&fx.sim, SONIC_REG_RSA),
	    (fx.arena_phys + DN_RRA_OFFSET) & 0xFFFF);
	CHECK_EQ_INT(sonic_sim_reg_read(&fx.sim, SONIC_REG_REA),
	    (fx.arena_phys + DN_RRA_OFFSET +
	    DN_NUM_RRS * DN_RR_SIZE) & 0xFFFF);
	CHECK_EQ_INT(sonic_sim_reg_read(&fx.sim, SONIC_REG_RRP),
	    (fx.arena_phys + DN_RRA_OFFSET) & 0xFFFF);
	CHECK_EQ_INT(sonic_sim_reg_read(&fx.sim, SONIC_REG_RWP),
	    (fx.arena_phys + DN_RRA_OFFSET +
	    (DN_NUM_RRS - 1) * DN_RR_SIZE) & 0xFFFF);
	CHECK_EQ_INT(sonic_sim_reg_read(&fx.sim, SONIC_REG_EOBC),
	    DN_RBSIZE - 2);

	CHECK_EQ_INT(sonic_sim_reg_read(&fx.sim, SONIC_REG_DCR), want_dcr);
	CHECK_EQ_INT(sonic_sim_reg_read(&fx.sim, SONIC_REG_DCR2), 0);
	CHECK_EQ_INT(sonic_sim_reg_read(&fx.sim, SONIC_REG_RCR), RCR_BRD);
	CHECK_EQ_INT(sonic_sim_reg_read(&fx.sim, SONIC_REG_TCR), 0);
	CHECK_EQ_INT(sonic_sim_reg_read(&fx.sim, SONIC_REG_IMR), want_imr);
	CHECK_EQ_INT(sonic_sim_reg_read(&fx.sim, SONIC_REG_ISR), 0);
	CHECK_EQ_INT(sonic_sim_reg_read(&fx.sim, SONIC_REG_SR), 0x0101);

	CHECK(fx.sim.rxen == 1);
	CHECK_EQ_INT(fx.sim.lcam_loads, 1);
	CHECK_EQ_INT(fx.sim.rrra_loads, 1);
	CHECK_EQ_INT(fx.sc->tx_next, 0);
	CHECK_EQ_INT(fx.sc->tx_active, 0);
	CHECK_EQ_INT(fx.sc->rx_next, 0);
	CHECK_EQ_INT(fx.sc->eol_rx, DN_NUM_RDS - 1);

	CHECK_EQ_MEM(fx.sc->dn_addr, dn_fixture_mac, 6);

	for (i = 0; i < DN_NUM_CAM; i++)
		CHECK_EQ_INT(cda_entry(i)[1], i);
	CHECK_EQ_INT(cda_entry(DN_NUM_CAM)[1], 0x0001);
}

static void
test_cam(void)
{
	unsigned char addr[6];
	int i;

	dn_fixture_init(&fx, DN_FIXTURE_UNIT);
	dn_fixture_init_card(&fx);

	CHECK_EQ_INT(sonic_sim_cam_count(&fx.sim), DN_NUM_CAM);
	CHECK(sonic_sim_cam_enabled(&fx.sim, 0) != 0);
	for (i = 1; i < DN_NUM_CAM; i++)
		CHECK(sonic_sim_cam_enabled(&fx.sim, i) == 0);

	CHECK(sonic_sim_cam_addr(&fx.sim, 0, addr) != 0);
	CHECK_EQ_MEM(addr, dn_fixture_mac, 6);
}

static void
test_command_order(void)
{
	int i, lcam = -1, rrra = -1, dcw = -1, reset = -1;
	int seen_reset = 0;
	int n;

	dn_fixture_init(&fx, DN_FIXTURE_UNIT);
	dn_fixture_init_card(&fx);

	n = sonic_sim_event_count(&fx.sim);
	for (i = 0; i < n; i++) {
		const struct sonic_sim_event *ev = sonic_sim_event(&fx.sim, i);

		if (ev == NULL)
			continue;
		if (ev->type == DN_SIM_EV_CMD && ev->value == CR_RST &&
		    reset < 0)
			reset = i;
		if (ev->type == DN_SIM_EV_WRITE &&
		    ev->reg == SONIC_REG_DCR && dcw < 0)
			dcw = i;
		if (ev->type == DN_SIM_EV_CMD && ev->value == CR_LCAM &&
		    lcam < 0)
			lcam = i;
		if (ev->type == DN_SIM_EV_CMD && ev->value == CR_RRRA &&
		    rrra < 0)
			rrra = i;
		if (ev->type == DN_SIM_EV_CMD && ev->value == CR_RST)
			seen_reset = 1;
	}

	CHECK(seen_reset != 0);
	CHECK(reset >= 0);
	CHECK(dcw >= 0);
	CHECK(lcam >= 0);
	CHECK(rrra >= 0);
	CHECK(reset < dcw);
	CHECK(dcw < lcam);
	CHECK(lcam < rrra);
}

static void
test_lcam_timeout(void)
{
	dn_fixture_init(&fx, DN_FIXTURE_UNIT);
	sonic_sim_set_cmd_stuck(&fx.sim, CR_LCAM);
	dn_test_poll_limit = 10;

	dn_fixture_init_card(&fx);

	CHECK_EQ_INT(fx.sim.lcam_loads, 0);
	/* RRRA must still be attempted after the LCAM timeout. */
	CHECK_EQ_INT(fx.sim.rrra_loads, 1);
	CHECK(fx.sim.rxen == 1);
}

static void
test_rrra_timeout(void)
{
	dn_fixture_init(&fx, DN_FIXTURE_UNIT);
	sonic_sim_set_cmd_stuck(&fx.sim, CR_RRRA);
	dn_test_poll_limit = 10;

	dn_fixture_init_card(&fx);

	CHECK_EQ_INT(fx.sim.lcam_loads, 1);
	CHECK_EQ_INT(fx.sim.rrra_loads, 0);
	CHECK(fx.sim.rxen == 1);
}

static void
test_probe(void)
{
	struct uba_device ui;

	dn_fixture_init(&fx, DN_FIXTURE_UNIT);
	sonic_sim_set_sr(&fx.sim, 0x0101);
	dncnt = 1;
	dnaddr[0] = DN_FIXTURE_SLOT;
	dn_mock_iocheck_result = 1;

	bzero(&ui, sizeof(ui));
	ui.ui_unit = DN_FIXTURE_UNIT;

	CHECK_EQ_INT(dn_probe(&ui), 1);
	CHECK(fx.sc->base != NULL);
	CHECK_EQ_INT(fx.sc->slot, DN_FIXTURE_SLOT);
	CHECK(fx.sc->sonic == fx.sc->base + DN_SONIC_BASE);
	CHECK_EQ_INT(dn_units[DN_FIXTURE_SLOT], DN_FIXTURE_UNIT);
}

static void
test_probe_bad_revision(void)
{
	struct uba_device ui;

	dn_fixture_init(&fx, DN_FIXTURE_UNIT);
	sonic_sim_set_sr(&fx.sim, 0x0202);
	dncnt = 1;
	dnaddr[0] = DN_FIXTURE_SLOT;
	dn_mock_iocheck_result = 1;

	bzero(&ui, sizeof(ui));
	ui.ui_unit = DN_FIXTURE_UNIT;

	CHECK_EQ_INT(dn_probe(&ui), 0);
	CHECK(fx.sc->base == NULL);
}

int
main(void)
{
	dn_test_reset();

	test_ring_layout();
	test_registers();
	test_cam();
	test_command_order();
	test_lcam_timeout();
	test_rrra_timeout();
	test_probe();
	test_probe_bad_revision();

	return dn_test_summary("L2 init card");
}
