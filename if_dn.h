#include <sys/types.h>
#include <netinet/if_ether.h>

#include "sonic_registers.h"

/*
 * DaynaPORT E/Si30 PDS slot base address.
 *
 * The SE/30 PDS slot address space is:
 *   slot_base = 0xF0000000 + (slot_number << 24)
 *
 * where slot_number is typically 0x9, 0xA, 0xB, or 0xE.
 *
 * Per NatSemi AN-691 (the reference SE/30 SONIC design), the SONIC
 * register file occupies the region at the very top of the slot
 * window, just below the declaration PROM.  Registers are 32-bit
 * ports accessed with a stride of 4:
 *   register_address = sonic_base + (register_number * DN_REGISTER_STRIDE)
 *
 * The exact alignment of the register file varies, so dn_probe()
 * tries the candidate bases in dn_sonic_offsets[] (see if_dn.c) and
 * keeps the first one whose DCR2 round-trips.  Every candidate lies
 * entirely inside the slot's own 16MB window, so a miss can never
 * fault into the next (unmapped) slot's space.
 */
#define DN_SLOT_BASE(slot)     ((unsigned char *)				\
				(0xf0000000 + ((slot) << 24)))

#define DN_SONIC_CANDIDATE_BASES  { 0xFFFE00, 0xFFFEE0, 0xFFFF00 }
#define DN_N_SONIC_CANDIDATES     3

#define DN_PROM_OFFSET        0xFFFFFC

#define DN_REGISTER_STRIDE    4

/* Convenience macro to compute the address of a SONIC register */
#define DN_REG_ADDR(base, reg)						\
	((volatile unsigned short *)((base) + (DN_REGISTER_STRIDE * (reg))))

/* Read a SONIC register */
#define DN_READ_REG(base, reg)						\
	(*DN_REG_ADDR((base), (reg)))

/* Write a SONIC register */
#define DN_WRITE_REG(base, reg, val)					\
	(*DN_REG_ADDR((base), (reg)) = (val))

/* Maximum number of cards supported (one per PDS slot) */
#define N_DN   3

/* Transmit and receive descriptor counts */
#define DN_NUM_TDS  4   /* Number of transmit descriptors */
#define DN_NUM_RDS  8   /* Number of receive descriptors */
#define DN_NUM_RRS  8   /* Number of receive resource entries */

/* Receive buffer size (word count): 2048 bytes fits a full 1518B frame */
#define DN_RBSIZE   1024

/* Ethernet MTU in words (1518 bytes / 2 = 759 words, rounded up) */
#define DN_MTU_WORDS  ((ETHERMTU + sizeof(struct ether_header) + 1) / 2)

/* CRC polynomial for multicast hash */
#define DN_CRCPOLY  0x04c11db7

/*
 * Device descriptor area in memory:
 *
 * All descriptor areas (TDA, RDA, RRA, buffers) must be within
 * a single 64KB aligned region because the SONIC uses 16-bit
 * upper address registers.
 *
 * Layout (all offsets from descriptor_base):
 *   0x0000 - TDA:   DN_NUM_TDS transmit descriptors  (4 * 64  = 256)
 *   0x0100 - RDA:   DN_NUM_RDS receive descriptors   (8 * 32  = 256)
 *   0x0200 - RRA:   DN_NUM_RRS receive resource entries (8*16 = 128)
 *   0x0280 - TXBUF: Transmit DMA buffer               (2048 bytes)
 *   0x0A80 - RB:    Receive buffers (8 * 2048         = 16384 bytes)
 */
#define DN_TDA_OFFSET    0x0000
#define DN_RDA_OFFSET    0x0100
#define DN_RRA_OFFSET    0x0200
#define DN_TXBUF_OFFSET  0x0280
#define DN_TXBUF_SIZE    2048
#define DN_RB_OFFSET     0x0A80
#define DN_DESC_SIZE     (DN_RB_OFFSET + (DN_NUM_RRS * DN_RBSIZE * 2))

/* Size of one transmit descriptor entry in 32-bit mode */
#define DN_TD_SIZE       64
/* Size of one receive descriptor entry in 32-bit mode */
#define DN_RD_SIZE       32
/* Size of one receive resource entry in 32-bit mode */
#define DN_RR_SIZE       16

/*
 * Softc structure -- one per installed card.
 */
struct dn_softc {
	struct arpcom ac;			/* ethernet common part */
#define dn_if   ac.ac_if
#define dn_addr ac.ac_enaddr

	unsigned char *base;			/* slot base address */
	unsigned char *sonic;			/* SONIC register base address */
	int slot;				/* PDS slot number */
	int unit;

	/* Descriptor area base (in system memory) */
	unsigned char *desc_base;
	unsigned int   desc_base_phys;		/* physical address of desc_base */

	/* Transmit state */
	volatile int tx_next;			/* next free TDA entry */
	volatile int tx_queued;			/* number of packets queued */
	volatile int tx_active;			/* is transmit in progress? */

	/* Receive state */
	volatile int rx_next;			/* next RDA entry to process */
	volatile int rr_next;			/* next RRA entry to hand to SONIC */

	/* Multicast reference counts */
	unsigned char mcast_refcount[64];
};

/* Per-slot unit mapping */
extern int dn_units[16];
extern struct dn_softc dn_softc[N_DN];

/* uba_driver structure entries */
int dn_probe(struct uba_device *);
int dn_attach(struct uba_device *);
extern struct uba_device *dn_info[N_DN];
extern struct uba_driver dndriver;

/* ifnet function pointers */
int dn_init(int);
int dn_ioctl(struct ifnet *, int, unsigned char *);
int dn_output(struct ifnet *, struct mbuf *, struct sockaddr *);
int ren_output(struct mbuf *, struct socket *);

/* Internal functions */
void dn_start(int);
void dnint(struct args *);
void dn_reset(int, int);
