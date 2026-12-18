/*
 * Active DP83934 SONIC-T simulator -- see sonic_sim.h.
 */

#include <aux_compat.h>

#include "sonic_sim.h"

/* Only one simulator is attached to the driver seams at a time. */
static struct sonic_sim *dn_sim_active;

/* Default LCAM/RRRA poll bound; tests may lower it for timeout cases. */
int dn_test_poll_limit = 1000000;

/* ------------------------------------------------------------------ */
/* Small helpers                                                       */
/* ------------------------------------------------------------------ */

static void
sim_event(sim, type, reg, value)
	struct sonic_sim *sim;
	int type;
	int reg;
	unsigned int value;
{
	struct sonic_sim_event *ev;

	if (sim->event_count >= DN_SIM_MAX_EVENTS) {
		sim->event_dropped++;
		return;
	}
	ev = &sim->events[sim->event_count++];
	ev->type = type;
	ev->reg = reg;
	ev->value = value;
}

static unsigned char *
sim_phys_ptr(sim, phys)
	struct sonic_sim *sim;
	unsigned int phys;
{
	if (sim->arena == NULL)
		return NULL;
	if (phys < sim->arena_phys)
		return NULL;
	if (phys - sim->arena_phys >= sim->arena_size)
		return NULL;
	return sim->arena + (phys - sim->arena_phys);
}

static void
sim_chip_reset(sim)
	struct sonic_sim *sim;
{
	bzero(sim->reg, sizeof(sim->reg));
	sim->reg[SONIC_REG_SR] = sim->sr;
	sim->pending_isr = 0;
	sim->in_reset = 0;
	sim->rxen = 0;
	sim->rx_cur_rda = -1;
	sim->rx_seq = 0;
	sim->cam_enable = 0;
	sim->cam_count = 0;
	sim->lcam_loads = 0;
	sim->rrra_loads = 0;
}

static void
sim_raise_isr(sim, bits)
	struct sonic_sim *sim;
	unsigned int bits;
{
	sim->pending_isr |= bits;
	sim->reg[SONIC_REG_ISR] = (unsigned short)
	    (sim->pending_isr & sim->reg[SONIC_REG_IMR]);
	sim_event(sim, DN_SIM_EV_ISR, SONIC_REG_ISR, bits);
}

static void
sim_update_isr(sim)
	struct sonic_sim *sim;
{
	sim->reg[SONIC_REG_ISR] = (unsigned short)
	    (sim->pending_isr & sim->reg[SONIC_REG_IMR]);
}

/* ------------------------------------------------------------------ */
/* Commands                                                            */
/* ------------------------------------------------------------------ */

static void
sim_do_lcam(sim)
	struct sonic_sim *sim;
{
	unsigned int cda_phys;
	unsigned char *ptr;
	unsigned short *w;
	unsigned short *entry;
	unsigned short enable;
	int count, i;

	cda_phys = ((unsigned int)sim->reg[SONIC_REG_URRA] << 16) |
	    sim->reg[SONIC_REG_CDP];
	ptr = sim_phys_ptr(sim, cda_phys);
	if (ptr == NULL)
		return;

	count = sim->reg[SONIC_REG_CDC];
	if (count > DN_SIM_CAM_ENTRIES)
		count = DN_SIM_CAM_ENTRIES;
	if (count < 0)
		count = 0;

	for (i = 0; i < count; i++) {
		entry = (unsigned short *)(void *)(ptr + (i * DN_CD_SIZE));
		sim->cam[i][0] = (unsigned char)(entry[3] & 0xFF);
		sim->cam[i][1] = (unsigned char)(entry[3] >> 8);
		sim->cam[i][2] = (unsigned char)(entry[5] & 0xFF);
		sim->cam[i][3] = (unsigned char)(entry[5] >> 8);
		sim->cam[i][4] = (unsigned char)(entry[7] & 0xFF);
		sim->cam[i][5] = (unsigned char)(entry[7] >> 8);
	}

	/*
	 * The CAM enable word follows the descriptor entries.  The driver
	 * writes it one word into the final long word, matching the chip's
	 * 16-bit bus view of the CDA.
	 */
	w = (unsigned short *)(void *)(ptr + (count * DN_CD_SIZE));
	enable = w[1];
	sim->cam_enable = enable;
	sim->cam_count = count;
	sim->lcam_loads++;
}

static void
sim_do_rrra(sim)
	struct sonic_sim *sim;
{
	unsigned int rra_base, entry_phys;
	unsigned char *ptr;
	unsigned short *w;

	rra_base = (unsigned int)sim->reg[SONIC_REG_URRA] << 16;
	entry_phys = rra_base | sim->reg[SONIC_REG_RRP];
	ptr = sim_phys_ptr(sim, entry_phys);
	if (ptr == NULL)
		return;
	w = (unsigned short *)(void *)ptr;

	sim->reg[SONIC_REG_CRBA0] = w[DN_RR_BUFPTR_L];
	sim->reg[SONIC_REG_CRBA1] = w[DN_RR_BUFPTR_H];
	sim->reg[SONIC_REG_RBWC0] = w[DN_RR_BUFSIZE_L];
	sim->reg[SONIC_REG_RBWC1] = w[DN_RR_BUFSIZE_H];
	sim->rrra_loads++;
}

static void
sim_do_tx(sim)
	struct sonic_sim *sim;
{
	unsigned int desc_phys;
	unsigned char *ptr;
	unsigned short *tda;
	unsigned short *capture;
	int total, captured, guard, frag, frag_count;
	unsigned int frag_phys, frag_size;
	unsigned char *frag_ptr;
	int frame_index;

	desc_phys = ((unsigned int)sim->reg[SONIC_REG_UTDA] << 16) |
	    sim->reg[SONIC_REG_CTDA];

	for (guard = 0; guard < 16; guard++) {
		ptr = sim_phys_ptr(sim, desc_phys);
		if (ptr == NULL)
			break;
		tda = (unsigned short *)(void *)ptr;

		frame_index = sim->tx_count;
		if (frame_index < DN_SIM_MAX_TX)
			capture = (unsigned short *)(void *)sim->tx_frame[frame_index];
		else
			capture = NULL;
		total = 0;

		frag_count = tda[DN_TD_FRAGCOUNT];
		if (frag_count < 1)
			frag_count = 1;
		if (frag_count > 8)
			frag_count = 8;

		for (frag = 0; frag < frag_count; frag++) {
			frag_phys = ((unsigned int)
			    tda[DN_TD_FRAGPTR_H + (frag * 3)] << 16) |
			    tda[DN_TD_FRAGPTR_L + (frag * 3)];
			frag_size = tda[DN_TD_FRAGSIZE + (frag * 3)];
			frag_ptr = sim_phys_ptr(sim, frag_phys);
			if (frag_ptr == NULL)
				break;
			captured = (int)frag_size;
			if (capture != NULL &&
			    total + captured <= DN_SIM_MAX_FRAME)
				bcopy(frag_ptr,
				    (unsigned char *)capture + total,
				    (unsigned int)captured);
			total += captured;
		}

		tda[DN_TD_STATUS] = sim->tx_status;
		if (frame_index < DN_SIM_MAX_TX) {
			sim->tx_len[frame_index] = total;
			sim->tx_count++;
		}
		sim->tx_total++;
		sim_event(sim, DN_SIM_EV_TX, SONIC_REG_CTDA,
		    (unsigned int)total);

		if (tda[DN_TD_LINK] & 0x0001)
			break;
		desc_phys = ((unsigned int)sim->reg[SONIC_REG_UTDA] << 16) |
		    (tda[DN_TD_LINK] & 0xFFFE);
	}

	sim_raise_isr(sim, ISR_TXDN);
}

static void
sim_do_cr(sim, val)
	struct sonic_sim *sim;
	unsigned short val;
{
	sim->reg[SONIC_REG_CR] = val;

	if (val & CR_RST) {
		sim_chip_reset(sim);
		sim->in_reset = 1;
		sim->reg[SONIC_REG_CR] = CR_RST;
		sim_event(sim, DN_SIM_EV_CMD, SONIC_REG_CR, CR_RST);
		return;
	}

	/* Any write with RST clear leaves software reset. */
	sim->in_reset = 0;

	if (val & CR_LCAM) {
		if (!(sim->stuck_cmds & CR_LCAM)) {
			sim_do_lcam(sim);
			sim->reg[SONIC_REG_CR] &= ~CR_LCAM;
			sim_event(sim, DN_SIM_EV_CMD, SONIC_REG_CR, CR_LCAM);
		}
	}
	if (val & CR_RRRA) {
		if (!(sim->stuck_cmds & CR_RRRA)) {
			sim_do_rrra(sim);
			sim->reg[SONIC_REG_CR] &= ~CR_RRRA;
			sim_event(sim, DN_SIM_EV_CMD, SONIC_REG_CR, CR_RRRA);
		}
	}
	if (val & CR_RXEN) {
		if (!(sim->stuck_cmds & CR_RXEN)) {
			sim->rxen = 1;
			sim->rx_cur_rda = (int)
			    (((unsigned int)sim->reg[SONIC_REG_URDA] << 16) |
			    sim->reg[SONIC_REG_CRDA]);
			sim->reg[SONIC_REG_CR] &= ~CR_RXEN;
			sim_event(sim, DN_SIM_EV_CMD, SONIC_REG_CR, CR_RXEN);
		}
	}
	if (val & CR_RXDIS) {
		if (!(sim->stuck_cmds & CR_RXDIS)) {
			sim->rxen = 0;
			sim->reg[SONIC_REG_CR] &= ~CR_RXDIS;
			sim_event(sim, DN_SIM_EV_CMD, SONIC_REG_CR, CR_RXDIS);
		}
	}
	if (val & CR_TXP) {
		if (!(sim->stuck_cmds & CR_TXP)) {
			sim_do_tx(sim);
			sim->reg[SONIC_REG_CR] &= ~CR_TXP;
			sim_event(sim, DN_SIM_EV_CMD, SONIC_REG_CR, CR_TXP);
		}
	}
	if (val & CR_STR) {
		sim->reg[SONIC_REG_CR] &= ~CR_STR;
		sim_event(sim, DN_SIM_EV_CMD, SONIC_REG_CR, CR_STR);
	}
	if (val & CR_STP) {
		sim->reg[SONIC_REG_CR] &= ~CR_STP;
		sim_event(sim, DN_SIM_EV_CMD, SONIC_REG_CR, CR_STP);
	}
	if (val & CR_HTX) {
		sim->reg[SONIC_REG_CR] &= ~CR_HTX;
		sim_event(sim, DN_SIM_EV_CMD, SONIC_REG_CR, CR_HTX);
	}
}

/* ------------------------------------------------------------------ */
/* Lifecycle                                                           */
/* ------------------------------------------------------------------ */

void
sonic_sim_init(sim)
	struct sonic_sim *sim;
{
	bzero(sim, sizeof(*sim));
	sim->sr = 0x0101;		/* SONIC-T silicon revision */
	sim->tx_status = TCR_PTX;
	sim->rx_cur_rda = -1;
	sim->mac[0] = 0x00;
	sim->mac[1] = 0x80;
	sim->mac[2] = 0xAD;
	sim->mac[3] = 0x00;
	sim->mac[4] = 0x00;
	sim->mac[5] = 0x01;
	sim_chip_reset(sim);
}

void
sonic_sim_attach(sim, slot, slot_base, sonic_base, arena, arena_phys,
    arena_size)
	struct sonic_sim *sim;
	int slot;
	unsigned char *slot_base;
	unsigned char *sonic_base;
	unsigned char *arena;
	unsigned int arena_phys;
	unsigned int arena_size;
{
	sim->attached = 1;
	sim->slot = slot;
	sim->slot_base = slot_base;
	sim->sonic_base = sonic_base;
	sim->arena = arena;
	sim->arena_phys = arena_phys;
	sim->arena_size = arena_size;

	sim->tx_count = 0;
	sim->tx_total = 0;
	sim->event_count = 0;
	sim->event_dropped = 0;
	sim->tx_status = TCR_PTX;
	sim->stuck_cmds = 0;
	sim_chip_reset(sim);

	dn_sim_active = sim;
}

void
sonic_sim_detach(sim)
	struct sonic_sim *sim;
{
	if (dn_sim_active == sim)
		dn_sim_active = NULL;
	sim->attached = 0;
}

/* ------------------------------------------------------------------ */
/* Configuration / fault injection                                     */
/* ------------------------------------------------------------------ */

void
sonic_sim_set_mac(sim, mac)
	struct sonic_sim *sim;
	const unsigned char *mac;
{
	bcopy(mac, sim->mac, 6);
}

void
sonic_sim_set_sr(sim, sr)
	struct sonic_sim *sim;
	unsigned short sr;
{
	sim->sr = sr;
	sim->reg[SONIC_REG_SR] = sr;
}

void
sonic_sim_set_cmd_stuck(sim, bits)
	struct sonic_sim *sim;
	unsigned int bits;
{
	sim->stuck_cmds = bits;
}

void
sonic_sim_set_tx_status(sim, status)
	struct sonic_sim *sim;
	unsigned short status;
{
	sim->tx_status = status;
}

void
sonic_sim_raise_isr(sim, bits)
	struct sonic_sim *sim;
	unsigned int bits;
{
	sim_raise_isr(sim, bits);
}

/* ------------------------------------------------------------------ */
/* Register access                                                     */
/* ------------------------------------------------------------------ */

unsigned short
sonic_sim_reg_read(sim, reg)
	struct sonic_sim *sim;
	int reg;
{
	if (reg < 0 || reg >= DN_SIM_NUM_REGS)
		return 0;
	return sim->reg[reg];
}

void
sonic_sim_reg_write(sim, reg, val)
	struct sonic_sim *sim;
	int reg;
	unsigned short val;
{
	if (reg < 0 || reg >= DN_SIM_NUM_REGS)
		return;

	sim_event(sim, DN_SIM_EV_WRITE, reg, (unsigned int)val);

	if (reg == SONIC_REG_SR) {
		/* Revision register is read-only. */
		return;
	}
	if (reg == SONIC_REG_ISR) {
		/* Write-to-clear for the bits written as one. */
		sim->pending_isr &= ~((unsigned int)val & ISR_ALL_INTS);
		sim_update_isr(sim);
		return;
	}
	if (reg == SONIC_REG_IMR) {
		sim->reg[SONIC_REG_IMR] = val;
		sim_update_isr(sim);
		return;
	}
	if (reg == SONIC_REG_CR) {
		sim_do_cr(sim, val);
		return;
	}
	if (reg == SONIC_REG_DCR || reg == SONIC_REG_DCR2) {
		/* DCR/DCR2 are latched only while software reset is active. */
		if (sim->in_reset)
			sim->reg[reg] = val;
		return;
	}

	sim->reg[reg] = val;
}

/* ------------------------------------------------------------------ */
/* Frame injection and capture                                         */
/* ------------------------------------------------------------------ */

int
sonic_sim_rx_frame(sim, data, len)
	struct sonic_sim *sim;
	const unsigned char *data;
	int len;
{
	unsigned int rra_phys, rra_base, buf_phys, words, bytes;
	unsigned char *desc_ptr, *rra_ptr, *buf_ptr;
	unsigned short *rda, *rra;
	unsigned short status;
	int i;

	if (!sim->attached)
		return -1;
	if (sim->in_reset || !sim->rxen)
		return -2;
	if (len < 0 || len + 4 > DN_SIM_MAX_FRAME)
		return -3;

	if (sim->rx_cur_rda < 0)
		sim->rx_cur_rda = (int)
		    (((unsigned int)sim->reg[SONIC_REG_URDA] << 16) |
		    sim->reg[SONIC_REG_CRDA]);

	desc_ptr = sim_phys_ptr(sim, (unsigned int)sim->rx_cur_rda);
	if (desc_ptr == NULL)
		return -4;
	rda = (unsigned short *)(void *)desc_ptr;

	if ((rda[DN_RD_INUSE] & 0x0001) == 0) {
		sim_raise_isr(sim, ISR_RDE);
		return -5;
	}

	rra_base = (unsigned int)sim->reg[SONIC_REG_URRA] << 16;
	rra_phys = rra_base | sim->reg[SONIC_REG_RWP];
	rra_ptr = sim_phys_ptr(sim, rra_phys);
	if (rra_ptr == NULL) {
		sim_raise_isr(sim, ISR_RBE);
		return -6;
	}
	rra = (unsigned short *)(void *)rra_ptr;
	buf_phys = ((unsigned int)rra[DN_RR_BUFPTR_H] << 16) |
	    rra[DN_RR_BUFPTR_L];
	words = ((unsigned int)rra[DN_RR_BUFSIZE_H] << 16) |
	    rra[DN_RR_BUFSIZE_L];
	bytes = words * 2;
	if (bytes < (unsigned int)(len + 4)) {
		sim_raise_isr(sim, ISR_RBE);
		return -7;
	}
	buf_ptr = sim_phys_ptr(sim, buf_phys);
	if (buf_ptr == NULL) {
		sim_raise_isr(sim, ISR_RBE);
		return -8;
	}

	bcopy(data, buf_ptr, (unsigned int)len);
	/* Four trailing FCS bytes; the driver strips these. */
	for (i = 0; i < 4; i++)
		buf_ptr[len + i] = 0;

	status = RCR_PRX;
	if ((data[0] & 0x01) != 0) {
		status |= ((data[0] & data[1] & data[2] & data[3] &
		    data[4] & data[5]) == 0xFF) ? RCR_BC : RCR_MC;
	}

	rda[DN_RD_STATUS] = status;
	rda[DN_RD_PKTLEN] = (unsigned short)(len + 4);
	rda[DN_RD_PKTPTR_L] = (unsigned short)(buf_phys & 0xFFFF);
	rda[DN_RD_PKTPTR_H] = (unsigned short)(buf_phys >> 16);
	rda[DN_RD_SEQNO] = (unsigned short)sim->rx_seq++;
	rda[DN_RD_INUSE] = 0;

	sim->reg[SONIC_REG_CRBA0] = (unsigned short)(buf_phys & 0xFFFF);
	sim->reg[SONIC_REG_CRBA1] = (unsigned short)(buf_phys >> 16);
	sim->reg[SONIC_REG_RBWC0] = (unsigned short)words;
	sim->reg[SONIC_REG_RBWC1] = 0;
	sim->reg[SONIC_REG_LLFA] = rda[DN_RD_LINK] & 0xFFFE;

	sim->rx_cur_rda = (int)(((unsigned int)sim->reg[SONIC_REG_URDA] << 16) |
	    (rda[DN_RD_LINK] & 0xFFFE));
	sim->reg[SONIC_REG_CRDA] =
	    (unsigned short)((unsigned int)sim->rx_cur_rda & 0xFFFF);

	sim_event(sim, DN_SIM_EV_RX, SONIC_REG_CRDA,
	    (unsigned int)(len + 4));
	sim_raise_isr(sim, ISR_PKTRX);
	return 0;
}

int
sonic_sim_tx_count(sim)
	const struct sonic_sim *sim;
{
	return sim->tx_count;
}

const unsigned char *
sonic_sim_tx_frame(sim, index)
	const struct sonic_sim *sim;
	int index;
{
	if (index < 0 || index >= sim->tx_count)
		return NULL;
	return sim->tx_frame[index];
}

int
sonic_sim_tx_len(sim, index)
	const struct sonic_sim *sim;
	int index;
{
	if (index < 0 || index >= sim->tx_count)
		return -1;
	return sim->tx_len[index];
}

int
sonic_sim_cam_count(sim)
	const struct sonic_sim *sim;
{
	return sim->cam_count;
}

int
sonic_sim_cam_enabled(sim, index)
	const struct sonic_sim *sim;
	int index;
{
	if (index < 0 || index >= DN_SIM_CAM_ENTRIES)
		return 0;
	return (sim->cam_enable & (1 << index)) != 0;
}

int
sonic_sim_cam_addr(sim, index, out)
	const struct sonic_sim *sim;
	int index;
	unsigned char *out;
{
	if (index < 0 || index >= sim->cam_count)
		return 0;
	bcopy(sim->cam[index], out, 6);
	return 1;
}

int
sonic_sim_event_count(sim)
	const struct sonic_sim *sim;
{
	return sim->event_count;
}

const struct sonic_sim_event *
sonic_sim_event(sim, index)
	const struct sonic_sim *sim;
	int index;
{
	if (index < 0 || index >= sim->event_count)
		return NULL;
	return &sim->events[index];
}

/* ------------------------------------------------------------------ */
/* Driver seams                                                        */
/* ------------------------------------------------------------------ */

unsigned char *
dn_test_slot_base(slot)
	int slot;
{
	unsigned long value;

	value = 0x10000000UL + (((unsigned long)(slot & 0x0F)) << 20);
	return (unsigned char *)value;
}

unsigned short
dn_test_read_reg(base, reg)
	void *base;
	int reg;
{
	struct sonic_sim *sim = dn_sim_active;

	if (sim == NULL || !sim->attached)
		return 0;
	if ((unsigned char *)base != sim->sonic_base)
		return 0;
	return sonic_sim_reg_read(sim, reg);
}

void
dn_test_write_reg(base, reg, val)
	void *base;
	int reg;
	unsigned short val;
{
	struct sonic_sim *sim = dn_sim_active;

	if (sim == NULL || !sim->attached)
		return;
	if ((unsigned char *)base != sim->sonic_base)
		return;
	sonic_sim_reg_write(sim, reg, val);
}

void
dn_test_read_mac(base, dst)
	void *base;
	unsigned char *dst;
{
	struct sonic_sim *sim = dn_sim_active;

	if (sim != NULL && sim->attached &&
	    (unsigned char *)base == sim->slot_base) {
		bcopy(sim->mac, dst, 6);
		return;
	}
	bzero(dst, 6);
}
