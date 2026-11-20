#ifndef DN_IF_DN_H
#define DN_IF_DN_H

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
 * The Dayna card's SONIC (DP83934-T) register file is mapped at a
 * fixed offset INSIDE the slot window: this card places it at
 * +0x800, NOT at AN-0691's +0xFFFFE0 (which is only the PROM box).
 * Registers are 32-bit ports accessed with a stride of 4:
 *   register_address = sonic_base + (register_number * DN_REGISTER_STRIDE)
 *
 * CRITICAL ACCESS-WIDTH FACT: on this card ONLY 32-bit accesses reach
 * the SONIC. DN_READ_REG/DN_WRITE_REG operate on 32-bit words at
 * base + reg*4 and use the low halfword, where the 16-bit register
 * value lives (upper halfword is tri-stated / floating).
 */
#ifdef DN_TEST
/* Host tests cannot map the real 0xF0000000 PDS window; the simulator
 * supplies an opaque token that only the register/MAC seams interpret. */
extern unsigned char *dn_test_slot_base(int);
#define DN_SLOT_BASE(slot)     dn_test_slot_base(slot)
#else
#define DN_SLOT_BASE(slot)     ((unsigned char *)				\
				(0xf0000000 + ((slot) << 24)))
#endif

#define DN_SONIC_BASE         0x800

#define DN_PROM_OFFSET        0xFFFFFC
/*
 * Dayna MAC PROM location, per Linux macsonic.c / OpenBSD mac68k
 * (DAYNA_SONIC_MAC_ADDR 0xffe004).  The MAC sits in the 8KB PROM/ROM
 * region at slot_base + 0xFFE000, just below the declaration-ROM box
 * (+0xFFFF00..+0xFFFFFF, which does NOT hold the MAC).
 */
#define DN_MAC_ROM_OFFSET     0xFFE004

#define DN_REGISTER_STRIDE    4

/* Convenience macro to compute the address of a SONIC register.
 * Registers are 32-bit ports; the 16-bit value sits in the low half. */
#define DN_REG_ADDR(base, reg)						\
	((volatile unsigned long *)((base) + (DN_REGISTER_STRIDE * (reg))))

/*
 * Test seams.  Production builds use the real MMIO macros below; the
 * host simulator build routes every register/MAC access through
 * functions that model the SONIC instead of touching a mapped window.
 * The production definitions are intentionally left byte-for-byte
 * unchanged.
 */
#ifdef DN_TEST
extern unsigned short dn_test_read_reg(void *, int);
extern void dn_test_write_reg(void *, int, unsigned short);
extern void dn_test_read_mac(void *, unsigned char *);
extern int dn_test_poll_limit;

/* Read a SONIC register (32-bit access, low halfword) */
#define DN_READ_REG(base, reg)						\
	dn_test_read_reg((base), (reg))

/* Write a SONIC register (32-bit access, value in low halfword) */
#define DN_WRITE_REG(base, reg, val)					\
	dn_test_write_reg((base), (reg), (unsigned short)(val))

/* Read the six-byte burned-in MAC address from the card PROM. */
#define DN_READ_MAC(base, dst)						\
	dn_test_read_mac((base), (dst))

#define DN_POLL_LIMIT dn_test_poll_limit
#else
/* Read a SONIC register (32-bit access, low halfword) */
#define DN_READ_REG(base, reg)						\
	((unsigned short)((*(DN_REG_ADDR((base), (reg)))) & 0xFFFF))

/* Write a SONIC register (32-bit access, value in low halfword) */
#define DN_WRITE_REG(base, reg, val)					\
	(*(DN_REG_ADDR((base), (reg))) = ((unsigned long)(val) & 0xFFFF))

/* Read the six-byte burned-in MAC address from the card PROM. */
#define DN_READ_MAC(base, dst)						\
	bcopy((base) + DN_MAC_ROM_OFFSET, (dst), 6)

#define DN_POLL_LIMIT 1000000
#endif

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
 * All descriptor areas (TDA, RDA, RRA, CDA, buffers) must be within
 * a single 64KB aligned region because the SONIC uses 16-bit
 * lower address registers plus fixed upper registers.
 *
 * The SONIC is in 32-bit DMA mode (DCR:DW set).  In 32-bit mode
 * every service-request descriptor field occupies a full long word;
 * on this big-endian m68k bus the SONIC-T reads the 16-bit field
 * from D[15:0], i.e. the LOW word of each long word (bytes +0..+1
 * are D[31:16] and are ignored — DP83934 datasheet: "in 32-bit mode
 * the upper word D[31:16] is not used").  The field constants below
 * are therefore SHORT-WORD indices into an unsigned short view of a
 * descriptor entry, i.e. byte offset = index*2.  Field N occupies
 * the long word at byte N*4, and its value is at word index N*2+1.
 * This matches Linux macsonic's big-endian 32-bit sonic_buf_put()
 * (base + (offset*2) + 1) and the working register-file convention
 * (DN_WRITE_REG stores the 16-bit value in the low halfword).
 *
 * Layout (all offsets from descriptor_base):
 *   0x0000 - TDA:   DN_NUM_TDS transmit descriptors  (4 * 32  = 128)
 *   0x0080 - RDA:   DN_NUM_RDS receive descriptors   (8 * 28  = 224)
 *   0x0160 - RRA:   DN_NUM_RRS receive resource entries (8*16 = 128)
 *   0x01E0 - TXBUF: Transmit DMA buffer               (2048 bytes)
 *   0x09E0 - RB:    Receive buffers (8 * 2048         = 16384 bytes)
 *   0x49E0 - CDA:   CAM descriptor area               (260 bytes)
 */
#define DN_TDA_OFFSET    0x0000
#define DN_RDA_OFFSET    0x0080
#define DN_RRA_OFFSET    0x0160
#define DN_TXBUF_OFFSET  0x01E0
#define DN_TXBUF_SIZE    2048
#define DN_RB_OFFSET     0x09E0
#define DN_CDA_OFFSET    0x49E0
#define DN_DESC_SIZE     (DN_CDA_OFFSET + DN_CDA_SIZE)

/* Size of one transmit descriptor entry in 32-bit mode (8 long words) */
#define DN_TD_SIZE       32
/* Size of one receive descriptor entry in 32-bit mode (7 long words) */
#define DN_RD_SIZE       28
/* Size of one receive resource entry in 32-bit mode (4 long words) */
#define DN_RR_SIZE       16

/* CAM descriptor area: entries each 4 long words (16 bytes) plus a
 * trailing CAM-enable long word read by the SONIC during the LCAM
 * command (Linux macsonic: SIZEOF_SONIC_CDA = (16*4)+1 units). */
#define DN_NUM_CAM       16
#define DN_CD_SIZE       16
#define DN_CDA_SIZE      ((DN_NUM_CAM * DN_CD_SIZE) + 4)
#define DN_CDA_CAMEN_OFF (DN_CDA_OFFSET + DN_NUM_CAM * DN_CD_SIZE)

/* Transmit descriptor (TDA) field indices, as 16-bit words into the
 * entry.  Byte offset of field N is N*4, value at word index N*2+1. */
#define DN_TD_STATUS      1
#define DN_TD_CONFIG      3
#define DN_TD_PKTSIZE     5
#define DN_TD_FRAGCOUNT   7
#define DN_TD_FRAGPTR_L   9
#define DN_TD_FRAGPTR_H  11
#define DN_TD_FRAGSIZE   13
#define DN_TD_LINK       15

/* Receive descriptor (RDA) field indices, as 16-bit words into the
 * entry.  Order per DP83934 Figure 5-6 / macsonic: status, byte count,
 * pkt_ptr0(L), pkt_ptr1(H), seq_no, link, in-use. */
#define DN_RD_STATUS      1
#define DN_RD_PKTLEN      3
#define DN_RD_PKTPTR_L    5
#define DN_RD_PKTPTR_H    7
#define DN_RD_SEQNO       9
#define DN_RD_LINK       11
#define DN_RD_INUSE      13

/* Receive resource (RRA) field indices, as 16-bit words into the
 * entry.  Order per Figure 5-4 / macsonic: addr0(L), addr1(H),
 * wc0(L), wc1(H). */
#define DN_RR_BUFPTR_L    1
#define DN_RR_BUFPTR_H    3
#define DN_RR_BUFSIZE_L   5
#define DN_RR_BUFSIZE_H   7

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
	volatile int eol_rx;			/* RDA entry holding the EOL flag */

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
int dn_reset(int, int);

#ifdef DN_TEST
/*
 * L2 tests call these directly.  The production build compiles them as
 * static (without DEBUG) or leaves them file-local, so exposing the
 * prototypes is only meaningful for the simulator build.
 */
void dn_init_card(struct dn_softc *);
void dn_update_multicast(struct dn_softc *);
int dn_multicast_hash(unsigned char *);
int dn_tx_copy(struct dn_softc *, struct mbuf *, unsigned char *);
struct mbuf *dn_rx_copy(struct dn_softc *);
void dn_rpkt(struct dn_softc *);
int dn_tx_pump(struct dn_softc *);
#endif

#endif /* DN_IF_DN_H */
