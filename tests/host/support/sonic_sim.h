/*
 * Active DP83934 SONIC-T simulator for host-side L2 tests.
 *
 * The production driver talks to hardware through DN_READ_REG() and
 * DN_WRITE_REG().  When it is compiled with -DDN_TEST those macros route
 * every access to the functions declared here, so the driver's command
 * sequences drive this register/descriptor model instead of real MMIO.
 *
 * The model implements only the behaviour the driver depends on:
 *   - DCR/DCR2 are writable only while CR_RST is set.
 *   - LCAM parses the CDA and loads the on-chip CAM.
 *   - RRRA reads an RRA entry and updates CRBA/RBWC.
 *   - TXP walks the TDA, copies the fragment from DMA memory, writes the
 *     transmit status back into the descriptor, and raises TXDN.
 *   - Injected receive frames consume an RRA entry, fill an RDA, and
 *     raise PKTRX.
 *   - ISR is write-to-clear.
 *
 * This file is C89-clean so it can also be built on A/UX.
 */

#ifndef DN_SONIC_SIM_H
#define DN_SONIC_SIM_H

#include "if_dn.h"

#define DN_SIM_NUM_REGS     64
#define DN_SIM_MAX_EVENTS   512
#define DN_SIM_MAX_TX       16
#define DN_SIM_MAX_FRAME    2048
#define DN_SIM_CAM_ENTRIES  16

/* Event types for the command-order and path assertions. */
#define DN_SIM_EV_WRITE     1   /* register write (reg/value) */
#define DN_SIM_EV_CMD       2   /* CR command bit issued (value=bit) */
#define DN_SIM_EV_TX        3   /* frame captured (value=length) */
#define DN_SIM_EV_RX        4   /* frame injected (value=descriptor length) */
#define DN_SIM_EV_ISR       5   /* interrupt raised (value=bits) */

struct sonic_sim_event {
	int          type;
	int          reg;
	unsigned int value;
};

struct sonic_sim {
	/* Attachment and DMA arena. */
	int            attached;
	int            slot;
	unsigned char *slot_base;
	unsigned char *sonic_base;
	unsigned char *arena;
	unsigned int   arena_phys;
	unsigned int   arena_size;

	/* Register file and chip state. */
	unsigned short reg[DN_SIM_NUM_REGS];
	unsigned short sr;
	unsigned int   pending_isr;
	unsigned int   stuck_cmds;
	unsigned short tx_status;
	int            in_reset;
	int            rxen;
	int            rx_cur_rda;     /* physical address or -1 */
	int            rx_seq;

	/* MAC PROM, CAM and command bookkeeping. */
	unsigned char  mac[6];
	unsigned char  cam[DN_SIM_CAM_ENTRIES][6];
	unsigned short cam_enable;
	int            cam_count;
	int            lcam_loads;
	int            rrra_loads;

	/* Captured transmit frames. */
	int            tx_count;
	int            tx_total;
	unsigned char  tx_frame[DN_SIM_MAX_TX][DN_SIM_MAX_FRAME];
	int            tx_len[DN_SIM_MAX_TX];

	/* Event trace. */
	int            event_count;
	int            event_dropped;
	struct sonic_sim_event events[DN_SIM_MAX_EVENTS];
};

/* ------------------------------------------------------------------ */
/* Lifecycle                                                           */
/* ------------------------------------------------------------------ */

void sonic_sim_init(struct sonic_sim *sim);

void sonic_sim_attach(struct sonic_sim *sim, int slot,
    unsigned char *slot_base, unsigned char *sonic_base,
    unsigned char *arena, unsigned int arena_phys,
    unsigned int arena_size);

void sonic_sim_detach(struct sonic_sim *sim);

/* ------------------------------------------------------------------ */
/* Configuration / fault injection                                     */
/* ------------------------------------------------------------------ */

void sonic_sim_set_mac(struct sonic_sim *sim, const unsigned char *mac);
void sonic_sim_set_sr(struct sonic_sim *sim, unsigned short sr);

/* Leave these CR command bits set forever, simulating a chip that never
 * completes a command.  Use 0 to clear all stalls. */
void sonic_sim_set_cmd_stuck(struct sonic_sim *sim, unsigned int bits);

/* Status written into the next TX descriptor.  Default is TCR_PTX. */
void sonic_sim_set_tx_status(struct sonic_sim *sim, unsigned short status);

/* Raise one or more ISR bits (masked by IMR when read). */
void sonic_sim_raise_isr(struct sonic_sim *sim, unsigned int bits);

/* ------------------------------------------------------------------ */
/* Register access and frame injection                                 */
/* ------------------------------------------------------------------ */

unsigned short sonic_sim_reg_read(struct sonic_sim *sim, int reg);
void sonic_sim_reg_write(struct sonic_sim *sim, int reg, unsigned short val);

/*
 * Inject one Ethernet frame (without FCS).  On success the simulator
 * writes the frame plus a four-byte FCS into the receive buffer, fills
 * the current RDA (pkt length includes the FCS), advances its descriptor
 * pointer and raises PKTRX.  Returns 0 on success, a negative error on
 * failure.
 */
int sonic_sim_rx_frame(struct sonic_sim *sim, const unsigned char *data,
    int len);

int sonic_sim_tx_count(const struct sonic_sim *sim);
const unsigned char *sonic_sim_tx_frame(const struct sonic_sim *sim,
    int index);
int sonic_sim_tx_len(const struct sonic_sim *sim, int index);

int sonic_sim_cam_count(const struct sonic_sim *sim);
int sonic_sim_cam_enabled(const struct sonic_sim *sim, int index);
int sonic_sim_cam_addr(const struct sonic_sim *sim, int index,
    unsigned char *out);

int sonic_sim_event_count(const struct sonic_sim *sim);
const struct sonic_sim_event *sonic_sim_event(const struct sonic_sim *sim,
    int index);

/* ------------------------------------------------------------------ */
/* Driver seams (provided by sonic_sim.c, used by if_dn.h under DN_TEST) */
/* ------------------------------------------------------------------ */

unsigned char *dn_test_slot_base(int slot);
unsigned short dn_test_read_reg(void *base, int reg);
void dn_test_write_reg(void *base, int reg, unsigned short val);
void dn_test_read_mac(void *base, unsigned char *dst);

#endif /* DN_SONIC_SIM_H */
