/*
 * Driver for DaynaPORT E/Si30 ethernet card on Apple A/UX 2.X and 3.X.
 *
 * The DaynaPORT E/Si30 is a Macintosh SE/30 (and IIsi) PDS ethernet card
 * built around the National Semiconductor DP83934 SONIC-T controller,
 * which integrates the SONIC MAC, 10BASE-T twisted-pair interface (TPI),
 * and IEEE 802.3 ENDEC.
 *
 * A/UX Driver Architecture:
 *   Standard 4.3BSD-style network driver using the uba_driver / ifnet
 *   interface.  Autoconfig discovers the card via probe/attach.
 *   Interrupts are handled through the PDS slot interrupt mechanism.
 *
 * Hardware Interface (SE/30 PDS):
 *   The SE/30 PDS slot exposes the 68030 bus directly.  The SONIC-T
 *   register file is mapped at the top of the slot's 16MB window,
 *   just below the declaration PROM (NatSemi AN-691).  Registers
 *   are accessed as 16-bit values at 32-bit-aligned addresses
 *   (stride 4).  The exact base alignment is autodetected in
 *   dn_probe().  The SONIC operates as a 32-bit bus master DMA.
 *
 * References:
 *   - DP83934 (SONIC-T) Datasheet
 *   - AN-0691 "32-Bit Bus Master Ethernet Interface for the 68030"
 *   - AN-0746 "Software Driver Programmer's Guide for the DP83932 SONIC"
 *   - A/UX Device Driver Kit
 */

#include <sys/errno.h>
#include <sys/ioctl.h>
#include <sys/mbuf.h>
#include <sys/param.h>
#include <sys/proc.h>
#include <sys/protosw.h>
#include <sys/reg.h>
#include <sys/socket.h>
#include <sys/socketvar.h>
#include <sys/sysmacros.h>
#include <sys/types.h>
#include <sys/user.h>
#include <vaxuba/ubavar.h>

#include <net/if.h>
#include <net/netisr.h>
#include <net/raw_cb.h>
#include <netinet/if_ether.h>
#include <netinet/in.h>
#include <netinet/in_systm.h>
#include <netinet/in_var.h>
#include <netinet/ip.h>
#include <netinet/ip_var.h>

#include "if_dn.h"

#ifndef VERSION
#define VERSION "<unknown>"
#endif

#if !defined(__STDC__)
#define volatile
#endif

#ifdef DEBUG
#define INTERNAL
#define DBGP(args) printf args
#else
#define INTERNAL static
#define DBGP(args)
#endif

extern struct ifnet loif;
extern struct protosw ensw[];

/*
 * Kernel-provided hardware configuration data, created by autoconfig
 * from the master file's "anvs" line (the "a" flag).  dncnt is the
 * number of cards found and dnaddr[] holds each card's slot number.
 * These must be declared extern, never defined here.
 */
extern int dncnt;
extern int dnaddr[];

int dn_units[16];
struct dn_softc dn_softc[N_DN];
struct uba_device *dn_info[N_DN];
struct uba_driver dndriver = { dn_probe, dn_attach, NULL, dn_info };

/*
 * DMA descriptor/buffer area in kernel memory.
 *
 * A/UX maps kernel RAM 1:1 (virtual == physical), so the virtual
 * address of this buffer is also the physical address to hand to the
 * SONIC (which DMA-masters this memory directly).  The SONIC needs
 * descriptor fields and the receive buffer area long-word aligned in
 * 32-bit mode; align the base to 32 bytes to be safe.
 */
static unsigned long
    dn_desc_mem[(DN_DESC_SIZE + sizeof(unsigned long) - 1) /
		sizeof(unsigned long) + 8];
#define DN_DESC_BASE	((unsigned char *)(((unsigned int)dn_desc_mem + 31) & \
			 ~(unsigned int)31))

INTERNAL void dn_init_card(struct dn_softc *);
INTERNAL void dn_update_multicast(struct dn_softc *);
INTERNAL int  dn_multicast_hash(unsigned char *);
INTERNAL int  dn_tx_copy(struct dn_softc *, struct mbuf *, unsigned char *);
INTERNAL struct mbuf *dn_rx_copy(struct dn_softc *);
INTERNAL void dn_rpkt(struct dn_softc *);

/***********************************************************************
 * Probe
 ***********************************************************************/
int
dn_probe(ui)
	struct uba_device *ui;
{
	static int sonic_offsets[] = DN_SONIC_CANDIDATE_BASES;
	struct dn_softc *sc = &dn_softc[ui->ui_unit];
	unsigned char *slot_base, *sonic_base;
	unsigned short rev;
	int i;

	if (ui->ui_unit >= dncnt || ui->ui_unit >= N_DN)
		return 0;

	slot_base = DN_SLOT_BASE(dnaddr[ui->ui_unit]);
	printf("dn%d: probing slot %x at %x\n",
	       ui->ui_unit, dnaddr[ui->ui_unit],
	       (unsigned int)slot_base);
	if (iocheck(slot_base) == 0) {
		printf("dn%d: iocheck() reports nothing at %x\n",
		       ui->ui_unit, (unsigned int)slot_base);
		return 0;
	}

	sc->base = slot_base;
	sc->slot = dnaddr[ui->ui_unit];
	sc->unit = ui->ui_unit;
	sc->sonic = NULL;

	/*
	 * Locate the SONIC register file.  It lives at the top of the
	 * slot window just below the PROM, but its exact alignment
	 * varies.  Identification uses READ-ONLY accesses of the
	 * Silicon Revision register, whose value is fixed by the chip
	 * family (DP83934: 0x0100/0x0101, DP83932: 0x0004/0x0006).
	 * Every candidate lies inside this slot's own 16MB window, so
	 * a wrong guess fails cleanly instead of bus-erroring into
	 * the next slot.
	 */
	sonic_base = NULL;
	for (i = 0; i < DN_N_SONIC_CANDIDATES; i++) {
		sonic_base = slot_base + sonic_offsets[i];
		rev = DN_READ_REG(sonic_base, SONIC_REG_SR);
		printf("dn%d: probe SR at %x -> %04x\n",
		       ui->ui_unit,
		       (unsigned int)(sonic_base - slot_base), rev);
		if (rev == 0x0100 || rev == 0x0101 ||
		    rev == 0x0004 || rev == 0x0006)
			break;
		sonic_base = NULL;
	}
	if (sonic_base == NULL) {
		printf("dn%d: no SONIC found in slot %x\n",
		       ui->ui_unit, sc->slot);
		sc->base = NULL;
		return 0;
	}
	sc->sonic = sonic_base;

	/* Apply software reset */
	DN_WRITE_REG(sonic_base, SONIC_REG_CR, CR_RST);
	DN_WRITE_REG(sonic_base, SONIC_REG_CR, 0);

	printf("dn%d: DaynaPORT E/Si30 in slot %x (SONIC at %x, rev %d)\n",
	       ui->ui_unit, sc->slot,
	       (unsigned int)(sonic_base - slot_base), rev);
	dn_units[sc->slot] = ui->ui_unit;
	return 1;
}

/***********************************************************************
 * Attach
 ***********************************************************************/
int
dn_attach(ui)
	struct uba_device *ui;
{
	struct dn_softc *sc = &dn_softc[ui->ui_unit];
	struct ifnet *ifp = &sc->dn_if;

	ifp->if_unit = ui->ui_unit;
	ifp->if_name = "dn";
	ifp->if_mtu = ETHERMTU;
	ifp->if_init = dn_init;
	ifp->if_ioctl = dn_ioctl;
	ifp->if_output = dn_output;
	ifp->if_reset = dn_reset;
	ifp->if_flags = IFF_BROADCAST | IFF_NOTRAILERS;
	if_attach(ifp);

	ensw[0].pr_output = ren_output;

	/*
	 * NOTE: do NOT bzero(sc, ...) here.  ifp points inside sc and
	 * has just been linked into the global ifnet list -- wiping
	 * the softc after if_attach() destroys the registration and
	 * leaves dn0 invisible to ifconfig.
	 */
	return 0;
}

/***********************************************************************
 * Init
 ***********************************************************************/
int
dn_init(unit)
	int unit;
{
	struct dn_softc *sc = &dn_softc[unit];
	struct ifnet *ifp = &sc->dn_if;
	int s;

	if (ifp->if_addrlist == NULL)
		return -1;

	s = splimp();

	if (sc->desc_base == NULL) {
		sc->desc_base = DN_DESC_BASE;
		sc->desc_base_phys = (unsigned int)sc->desc_base;
	}
	bzero(sc->desc_base, DN_DESC_SIZE);

	dn_init_card(sc);

	ifp->if_flags |= IFF_RUNNING;

	if (sc->dn_if.if_snd.ifq_head)
		dn_start(unit);

	splx(s);
	printf("dn%d: init complete. Driver version %s\n", unit, VERSION);
	return 0;
}

/***********************************************************************
 * dn_init_card
 *
 * Initialize the SONIC-T after reset:
 *   1. Configure bus interface (DCR)
 *   2. Set up memory descriptor structures
 *   3. Program CAM with MAC address
 *   4. Initialize buffer management registers
 *   5. Issue RRRA command
 *   6. Set receive/transmit config and enable interrupts
 *   7. Enable receiver
 ***********************************************************************/
INTERNAL void
dn_init_card(sc)
	struct dn_softc *sc;
{
	unsigned char *desc = sc->desc_base;
	unsigned int desc_phys = sc->desc_base_phys;
	unsigned int tda_phys, rda_phys, rra_phys;
	int i;

	/* Step 1: Put the SONIC in software reset.  The DCR/DCR2
	 * registers can ONLY be written while the chip is in reset
	 * mode (RST bit in CR set); writes made in normal mode are
	 * silently ignored (DP83934 datasheet, DCR note).  Hold reset
	 * through the DCR configuration below, then clear it. */

	/* Step 2: Configure DCR for the SE/30 PDS (32-bit external bus).
	 * Mirrors the authoritative Linux macsonic init for a 32-bit
	 * Mac SONIC-T: External Bus Enable + Block Mode + RFT1/TFT0
	 * thresholds + 32-bit Data Width.  DCR2 must be written back
	 * afterwards to restore the extended programmable-output bits
	 * that are otherwise lost at hardware reset. */
	DN_WRITE_REG(sc->sonic, SONIC_REG_CR, CR_RST);
	DN_WRITE_REG(sc->sonic, SONIC_REG_DCR,
		     DCR_EXBUS | DCR_DW32 | DCR_BMS | DCR_RFT1 | DCR_TFT0);
	DN_WRITE_REG(sc->sonic, SONIC_REG_DCR2, 0);
	/*
	 * Exit reset.  Per the datasheet, clearing RST is itself a
	 * command: two writes are required to issue a CR command when
	 * RST is set -- one to clear RST, one to issue the command.
	 * Writing CR=0 (RST cleared, no other bit set) exits reset
	 * without issuing any command; later steps issue RRRA/LCAM/
	 * RXEN (bits 8/9/3) with the correct low-half CR encoding.
	 */
	DN_WRITE_REG(sc->sonic, SONIC_REG_CR, CR_CR);

	/* Step 3: Set up memory structures */
	bzero(desc, DN_DESC_SIZE);

	tda_phys = desc_phys + DN_TDA_OFFSET;
	rda_phys = desc_phys + DN_RDA_OFFSET;
	rra_phys = desc_phys + DN_RRA_OFFSET;

	/*
	 * Initialize TDA entries.  Each entry is written with an EOL in
	 * its link field, and dn_start() sets the link+EOL per transmit,
	 * so the SONIC processes exactly one descriptor per TXP command.
	 * Link field is word index DN_TD_LINK (byte 30, long-word 7).
	 */
	for (i = 0; i < DN_NUM_TDS; i++) {
		unsigned short *tda = (unsigned short *)(desc + DN_TDA_OFFSET +
			(i * DN_TD_SIZE));

		tda[DN_TD_STATUS] = 0;   /* clear status */
		tda[DN_TD_LINK] = 0x0001; /* EOL */
	}

	/*
	 * Initialize RDA entries (circular list, EOL on last).
	 * Each descriptor is handed to the SONIC with in-use set; the
	 * SONIC clears in-use and writes status when it has finished
	 * with a descriptor.  Link field is word index DN_RD_LINK.
	 */
	for (i = 0; i < DN_NUM_RDS; i++) {
		unsigned short *rda = (unsigned short *)(desc + DN_RDA_OFFSET +
			(i * DN_RD_SIZE));
		int next_i = (i + 1) % DN_NUM_RDS;
		unsigned int next_rda_phys = rda_phys + (next_i * DN_RD_SIZE);

		rda[DN_RD_STATUS] = 0;  /* status: clear to start */
		rda[DN_RD_INUSE] = 1;   /* hand descriptor to the SONIC */
		if (next_i == 0)
			rda[DN_RD_LINK] = (next_rda_phys & 0xFFFF) | 0x0001;
		else
			rda[DN_RD_LINK] = (next_rda_phys & 0xFFFF);
	}

	/*
	 * Initialize RRA entries with receive buffer addresses.
	 * In 32-bit mode each RRA field is at a long-word offset.
	 */
	for (i = 0; i < DN_NUM_RRS; i++) {
		unsigned short *rra = (unsigned short *)(desc + DN_RRA_OFFSET +
			(i * DN_RR_SIZE));
		unsigned int buf_phys = desc_phys + DN_RB_OFFSET +
			(i * DN_RBSIZE * 2);

		rra[DN_RR_BUFPTR_L] = buf_phys & 0xFFFF;
		rra[DN_RR_BUFPTR_H] = buf_phys >> 16;
		rra[DN_RR_BUFSIZE_L] = DN_RBSIZE;
		rra[DN_RR_BUFSIZE_H] = 0;
	}

	/* Step 4: Load CAM with MAC address from PROM */
	{
		unsigned char prom_addr[6];
		unsigned long mac_off;

		/*
		 * Try to read the MAC from the declaration PROM.  The
		 * PROM box occupies slot_base + 0xFFFF00..0xFFFFFF.
		 * Clamp the probe so a 6-byte read can never cross the
		 * top of the 16MB slot window into the next (unmapped)
		 * slot, which would fault and panic the kernel.  If the
		 * bytes read don't form a plausible MAC we fall back to
		 * a locally-administered link-local address below.
		 *
		 * KNOWN ISSUE: dnprobe -rom 9 dumped the ENTIRE decl-ROM
		 * box (+0xFFFF00..+0xFFFFFF) and the MAC 00:80:19:0b:4a:3c
		 * was NOT present anywhere in it.  The top bytes here
		 * (+0xFFFFFA..+0xFFFFFF) are the format/byte-lane/sanity
		 * fields (0xFFFFFE=0x5A, 0xFFFFFF=0xFF).  The MAC is not
		 * stored in the declaration ROM on this card, so parsing
		 * the decl-ROM directory (dnprobe.c walk) also cannot
		 * find it.  Likely real homes: a page of the 16MB slot
		 * window outside the decl-ROM box, or a serial EEPROM
		 * reachable through the SONIC's EEPROM port.
		 *
		 * NOTE: the all-FF/all-00 fallback below is FUNCTIONALLY
		 * SUFFICIENT for networking - it is loaded into CAM entry
		 * 0 AND advertised in ARP replies, so the peer caches the
		 * same address the SONIC matches.  It only breaks cases
		 * where a peer expects the true burned-in MAC (e.g. a
		 * static ARP entry for the real 00:80:19:0b:4a:3c).
		 * FIXME: scan the slot window for the 00:80:19 OUI, or
		 * drive the SONIC EEPROM port, to recover the true MAC.
		 */
		mac_off = DN_PROM_OFFSET;
		if (mac_off + 6 > 0x1000000UL)	/* never leave the window */
			mac_off = 0x1000000UL - 6;
		bcopy(sc->base + mac_off, prom_addr, 6);

		/* Check if MAC is valid (not all 0xFF or all 0x00) */
		if ((prom_addr[0] == 0xFF && prom_addr[1] == 0xFF) ||
		    (prom_addr[0] == 0x00 && prom_addr[1] == 0x00)) {
			/* Fallback: generate a link-local address */
			prom_addr[0] = 0x02;
			prom_addr[1] = 0x00;
			prom_addr[2] = 0x00;
			prom_addr[3] = 0x00;
			prom_addr[4] = 0x00;
			prom_addr[5] = sc->slot;
		}

		bcopy(prom_addr, sc->dn_addr, 6);
		localetheraddr(sc->dn_addr, NULL);

		/*
		 * Load the CAM through the CAM Descriptor Area (CDA) and
		 * the LCAM command, exactly as Linux macsonic does.
		 * Build the CDA in the descriptor region:
		 *   entry i  -> { entry_ptr=i, CAP0, CAP1, CAP2 }  4 long words
		 *   trailing -> CAM-enable word (only entry 0 enabled)
		 * then program CDP/CDC and issue CR_LCAM so the SONIC DMs
		 * the CDA and programs its on-chip CAM.  Without this the
		 * CAM is empty and the SONIC rejects every unicast frame.
		 */
		{
			unsigned short *cda = (unsigned short *)(desc +
				DN_CDA_OFFSET);
			unsigned int cda_phys = desc_phys + DN_CDA_OFFSET;

			for (i = 0; i < DN_NUM_CAM; i++) {
				/* Entry pointer: word index 1 (long word 0) */
				cda[(i * (DN_CD_SIZE / 2)) + 1] = i;
			}
			/* CAP0/CAP1/CAP2: word indices 3,5,7 (long words 1,2,3) */
			cda[3] = (prom_addr[0] << 8) | prom_addr[1];
			cda[5] = (prom_addr[2] << 8) | prom_addr[3];
			cda[7] = (prom_addr[4] << 8) | prom_addr[5];
			/* CAM-enable word immediately after the last entry */
			cda[(DN_NUM_CAM * (DN_CD_SIZE / 2)) + 1] = 0x0001;

			DN_WRITE_REG(sc->sonic, SONIC_REG_CDP,
				     cda_phys & 0xFFFF);
			DN_WRITE_REG(sc->sonic, SONIC_REG_CDC, DN_NUM_CAM);
			DN_WRITE_REG(sc->sonic, SONIC_REG_CR, CR_LCAM);
			for (i = 0; i < 1000000; i++) {
				if (!(DN_READ_REG(sc->sonic, SONIC_REG_CR) &
				      CR_LCAM))
					break;
			}
		}
	}

	/* Step 5: Initialize buffer management registers */
	DN_WRITE_REG(sc->sonic, SONIC_REG_UTDA, tda_phys >> 16);
	DN_WRITE_REG(sc->sonic, SONIC_REG_CTDA, tda_phys & 0xFFFF);

	DN_WRITE_REG(sc->sonic, SONIC_REG_URDA, rda_phys >> 16);
	DN_WRITE_REG(sc->sonic, SONIC_REG_CRDA, rda_phys & 0xFFFF);

	DN_WRITE_REG(sc->sonic, SONIC_REG_URRA, rra_phys >> 16);
	DN_WRITE_REG(sc->sonic, SONIC_REG_RSA,  rra_phys & 0xFFFF);
	DN_WRITE_REG(sc->sonic, SONIC_REG_REA,
		     (rra_phys + DN_NUM_RRS * DN_RR_SIZE) & 0xFFFF);
	DN_WRITE_REG(sc->sonic, SONIC_REG_RRP, rra_phys & 0xFFFF);
	/* RWP starts one entry behind RRP so that all DN_NUM_RRS
	 * resources are available to the SONIC.  RWP == RRP would mean
	 * "resources exhausted" and would stall reception immediately. */
	DN_WRITE_REG(sc->sonic, SONIC_REG_RWP,
		     (rra_phys + (DN_NUM_RRS - 1) * DN_RR_SIZE) & 0xFFFF);

	/* End-of-Buffer condition: trigger a new RBA near the end of the
	 * current receive buffer.  The value must be an even (double-word)
	 * quantity in 32-bit mode; DN_RBSIZE-2 matches Linux macsonic
	 * (EOBC = (RBSIZE>>1) - 2) for a 2048-byte RBA. */
	DN_WRITE_REG(sc->sonic, SONIC_REG_EOBC, DN_RBSIZE - 2);

	/* Step 6: Issue RRRA command to load first resource entries.
	 * Poll for completion with a bounded retry so a non-responding
	 * card can never leave the kernel spinning forever. */
	DN_WRITE_REG(sc->sonic, SONIC_REG_CR, CR_RRRA);
	for (i = 0; i < 1000000; i++) {
		if (!(DN_READ_REG(sc->sonic, SONIC_REG_CR) & CR_RRRA))
			break;
	}

	/*
	 * Step 7: Set up receive/transmit control and interrupts.
	 *
	 * RCR: Accept physical (CAM match) and broadcast (ARP) frames.
	 *      BRD is bit 13 (DP83934 Fig 6-6); the old RCR_MC|RCR_BC
	 *      write (0x0300) would have set LB0 = MAC loopback.
	 */
	DN_WRITE_REG(sc->sonic, SONIC_REG_RCR, RCR_BRD);

	/* TCR: Enable CRC generation */
	DN_WRITE_REG(sc->sonic, SONIC_REG_TCR, 0);

	/* IMR: Enable packet received, transmit done, error interrupts */
	DN_WRITE_REG(sc->sonic, SONIC_REG_IMR,
		     IMR_PKTRXEN | IMR_TXDNEN | IMR_RDEEN |
		     IMR_RBEEN | IMR_RBAEN);

	/* Clear any pending interrupts */
	DN_WRITE_REG(sc->sonic, SONIC_REG_ISR, ISR_ALL_INTS);

	/* Step 8: Enable receiver and start the timer */
	DN_WRITE_REG(sc->sonic, SONIC_REG_CR, CR_RXEN | CR_STR);

	sc->tx_next = 0;
	sc->tx_active = 0;
	sc->rx_next = 0;
	sc->rr_next = 0;
}

/***********************************************************************
 * Output
 ***********************************************************************/
int
dn_output(ifp, m0, dst)
	struct ifnet *ifp;
	struct mbuf *m0;
	struct sockaddr *dst;
{
	int type, s, error;
	unsigned char edst[6];
	struct in_addr idst;
	register struct dn_softc *sc = &dn_softc[ifp->if_unit];
	register struct mbuf *m = m0;
	struct mbuf *mcopy = NULL;
	register struct ether_header *header;
	int usetrailers;

	if ((ifp->if_flags & (IFF_UP | IFF_RUNNING)) !=
	    (IFF_UP | IFF_RUNNING)) {
		error = ENETDOWN;
		goto bad;
	}

	switch (dst->sa_family) {
	case AF_INET:
		idst = ((struct sockaddr_in *)dst)->sin_addr;
		if (!arpresolve(&sc->ac, m, &idst, edst, &usetrailers))
			return 0;
		type = ETHERTYPE_IP;
		if (in_lnaof(idst) == INADDR_ANY ||
		    in_broadcast(idst, ifp))
			mcopy = m_copy(m, 0, (int)M_COPYALL);
		break;

	case AF_UNSPEC:
		header = (struct ether_header *)dst->sa_data;
		bcopy(header->ether_dhost, edst, sizeof(edst));
		type = header->ether_type;
		break;

#ifdef APPLETALK
	case AF_APPLETALK:
		header = mtod(m, struct ether_header *);
		type = header->ether_type;
		if (type >= 0 && type <= ETHERMTU)
			goto gotheader;
		error = EINVAL;
		goto bad;
#endif

	case AF_ETHERLINK:
		header = mtod(m, struct ether_header *);
		goto gotheader;

	default:
		error = EAFNOSUPPORT;
		goto bad;
	}

	if (m->m_off > MMAXOFF ||
	    MMINOFF + sizeof(struct ether_header) > m->m_off) {
		m = m_get(M_DONTWAIT, MT_HEADER);
		if (m == 0) {
			error = ENOBUFS;
			goto bad;
		}
		m->m_next = m0;
		m->m_off = MMINOFF;
		m->m_len = sizeof(struct ether_header);
	} else {
		m->m_off -= sizeof(struct ether_header);
		m->m_len += sizeof(struct ether_header);
	}

	header = mtod(m, struct ether_header *);
	header->ether_type = type;
	bcopy(edst, header->ether_dhost, sizeof(edst));

gotheader:
	bcopy(sc->dn_addr, header->ether_shost, sizeof(header->ether_shost));

	s = splimp();
	if (IF_QFULL(&ifp->if_snd)) {
		IF_DROP(&ifp->if_snd);
		splx(s);
		goto bad;
	}
	IF_ENQUEUE(&ifp->if_snd, m);
	dn_start(ifp->if_unit);
	splx(s);

	return (mcopy ? looutput(&loif, mcopy, dst) : 0);

bad:
	m_freem(m0);
	if (mcopy) m_freem(mcopy);
	return error;
}

/***********************************************************************
 * ren_output - raw ethernet output for AF_ETHERLINK
 ***********************************************************************/
int
ren_output(m, so)
	struct mbuf *m;
	struct socket *so;
{
	struct rawcb *rp = sotorawcb(so);
	struct ifaddr *ifa;
	struct ifnet *ifp;
	int error;

	if (rp == NULL) {
		error = ENOPROTOOPT;
		goto bad;
	}

	switch (rp->rcb_proto.sp_family) {
#ifdef ETHERLINK
	case AF_ETHERLINK: {
		struct sockaddr_in inether, *sin;
		if ((rp->rcb_flags & RAW_LADDR) == 0) {
			error = EADDRNOTAVAIL;
			goto bad;
		}
		bzero(&inether, sizeof(inether));
		inether.sin_family = AF_INET;
		sin = (struct sockaddr_in *)&rp->rcb_laddr;
		inether.sin_addr = sin->sin_addr;
		if (inether.sin_addr.s_addr &&
		    (ifa = ifa_ifwithaddr((struct sockaddr *)&inether)) == 0) {
			error = EADDRNOTAVAIL;
			goto bad;
		}
		break;
	}
#endif
	default:
		error = EPROTOTYPE;
		goto bad;
	}

	ifp = ifa->ifa_ifp;
	if (ifp)
		return (*ifp->if_output)(ifp, m, &rp->rcb_laddr);

	error = EADDRNOTAVAIL;
bad:
	if (m) m_freem(m);
	return error;
}

/***********************************************************************
 * Start - initiate DMA transmission
 ***********************************************************************/
void
dn_start(unit)
	int unit;
{
	struct dn_softc *sc = &dn_softc[unit];
	struct mbuf *m;
	unsigned char *desc = sc->desc_base;
	unsigned short *tda;
	int entry = sc->tx_next;
	unsigned int txbuf_phys;
	unsigned int tda_entry_phys;
	int len;

	if (sc->tx_active)
		return;

	IF_DEQUEUE(&sc->dn_if.if_snd, m);
	if (m == 0)
		return;

	/* Copy packet into DMA-safe transmit buffer */
	len = dn_tx_copy(sc, m, sc->desc_base + DN_TXBUF_OFFSET);
	m_freem(m);

	if (len == 0)
		return;

	if (len < 60)
		len = 60; /* Ethernet minimum frame size */

	/* Set up TDA entry for single-fragment transmission */
	tda_entry_phys = sc->desc_base_phys + DN_TDA_OFFSET +
		(entry * DN_TD_SIZE);
	tda = (unsigned short *)(desc + DN_TDA_OFFSET +
		(entry * DN_TD_SIZE));
	txbuf_phys = sc->desc_base_phys + DN_TXBUF_OFFSET;

	tda[DN_TD_STATUS] = 0;			/* clear status */
	tda[DN_TD_CONFIG] = 0;			/* config */
	tda[DN_TD_PKTSIZE] = len;		/* pkt_size */
	tda[DN_TD_FRAGCOUNT] = 1;		/* frag_count */
	tda[DN_TD_FRAGPTR_L] = txbuf_phys & 0xFFFF; /* frag_ptr0 */
	tda[DN_TD_FRAGPTR_H] = txbuf_phys >> 16;    /* frag_ptr1 */
	tda[DN_TD_FRAGSIZE] = len;		/* frag_size */
	/* Terminate the descriptor list after this one packet (EOL) so
	 * the SONIC does not follow the ring and transmit unused
	 * descriptors.  CTDA points here, so one TXP = one packet. */
	tda[DN_TD_LINK] = (tda_entry_phys & 0xFFFF) | 0x0001;

	sc->tx_active = 1;

	/* Point CTDA to the descriptor and issue transmit command */
	DN_WRITE_REG(sc->sonic, SONIC_REG_CTDA, tda_entry_phys & 0xFFFF);
	DN_WRITE_REG(sc->sonic, SONIC_REG_TTDA, tda_entry_phys & 0xFFFF);
	DN_WRITE_REG(sc->sonic, SONIC_REG_CR, CR_TXP);

	sc->tx_next = (entry + 1) % DN_NUM_TDS;
}

/***********************************************************************
 * Copy mbuf chain to a flat DMA buffer.
 * Returns total byte count.
 ***********************************************************************/
INTERNAL int
dn_tx_copy(sc, m, buf)
	struct dn_softc *sc;
	struct mbuf *m;
	unsigned char *buf;
{
	register struct mbuf *mp;
	register int totlen = 0;

	for (mp = m; mp; mp = mp->m_next) {
		if (mp->m_len == 0)
			continue;
		if (totlen + mp->m_len > ETHERMTU + sizeof(struct ether_header))
			break;
		bcopy(mtod(mp, unsigned char *), buf + totlen, mp->m_len);
		totlen += mp->m_len;
	}
	return totlen;
}

/***********************************************************************
 * Interrupt Service Routine
 ***********************************************************************/
void
dnint(args)
	struct args *args;
{
	int slot = args->a_dev;
	int unit = dn_units[slot];
	struct dn_softc *sc;
	unsigned short isr;

	if (unit < 0 || unit >= N_DN)
		return;

	sc = &dn_softc[unit];
	if (sc->base == NULL || sc->sonic == NULL)
		return;

	/* Read interrupt status */
	isr = DN_READ_REG(sc->sonic, SONIC_REG_ISR);

	/* Handle transmit done */
	if (isr & ISR_TXDN) {
		unsigned char *desc = sc->desc_base;
		int entry;
		unsigned short status;

		/* Find the TDA entry that was just transmitted */
		entry = (sc->tx_next - 1 + DN_NUM_TDS) % DN_NUM_TDS;
		status = ((unsigned short *)(desc + DN_TDA_OFFSET +
			  (entry * DN_TD_SIZE)))[DN_TD_STATUS];

		if (status & TCR_EXC) {
			sc->dn_if.if_oerrors++;
		} else if (status & TCR_FU) {
			sc->dn_if.if_oerrors++;
		} else {
			sc->dn_if.if_opackets++;
		}

		sc->tx_active = 0;

		/* Dequeue and send next packet */
		if (sc->dn_if.if_snd.ifq_head)
			dn_start(sc->unit);
	}

	/* Handle received packets */
	if (isr & ISR_PKTRX) {
		unsigned char *desc = sc->desc_base;
		int max_pkts = DN_NUM_RDS;

		while (max_pkts--) {
			int rx_entry = sc->rx_next;
			unsigned short *rda = (unsigned short *)(desc +
				DN_RDA_OFFSET + (rx_entry * DN_RD_SIZE));

			if ((rda[DN_RD_STATUS] & RCR_PRX) == 0)
				break;

			dn_rpkt(sc);
		}
	}

	/* Handle receive errors */
	if (isr & (ISR_RBA | ISR_RDE | ISR_RBE)) {
		if (isr & ISR_RBA) {
			sc->dn_if.if_ierrors++;
			/* Reload RRA */
			{
				unsigned int rra_phys = sc->desc_base_phys +
					DN_RRA_OFFSET;
				DN_WRITE_REG(sc->sonic, SONIC_REG_RRP,
					     rra_phys & 0xFFFF);
				DN_WRITE_REG(sc->sonic, SONIC_REG_CR, CR_RRRA);
			}
		}
		if (isr & ISR_RDE)
			sc->dn_if.if_ierrors++;
		if (isr & ISR_RBE)
			sc->dn_if.if_ierrors++;
	}

	/* Clear all handled interrupts */
	if (isr)
		DN_WRITE_REG(sc->sonic, SONIC_REG_ISR, isr & ISR_ALL_INTS);
}

/***********************************************************************
 * Process a received packet
 ***********************************************************************/
INTERNAL void
dn_rpkt(sc)
	struct dn_softc *sc;
{
	struct ifnet *ifp = &sc->dn_if;
	struct ether_header *eh;
	struct mbuf *m;
	unsigned short *rda;
	unsigned short type;
	unsigned char *desc = sc->desc_base;
	int rx_entry = sc->rx_next;
	int s;

	rda = (unsigned short *)(desc + DN_RDA_OFFSET +
		(rx_entry * DN_RD_SIZE));

	if ((rda[DN_RD_STATUS] & RCR_PRX) == 0)
		return;

	ifp->if_ipackets++;

	m = dn_rx_copy(sc);
	if (m == 0) {
		printf("dn%d: rx copy failed\n", sc->unit);
		goto release;
	}

	eh = mtod(m, struct ether_header *);
	type = eh->ether_type;

	if (type > ETHERMTU) {
		m->m_off += sizeof(struct ether_header);
		m->m_len -= sizeof(struct ether_header);
	}

	m->m_off -= sizeof(struct ifnet *);
	m->m_len += sizeof(struct ifnet *);
	*mtod(m, struct ifnet **) = ifp;

	switch (type) {
	case ETHERTYPE_IP:
		schednetisr(NETISR_IP);
		s = splimp();
		if (IF_QFULL(&ipintrq)) {
			IF_DROP(&ipintrq);
			splx(s);
			m_freem(m);
		} else {
			IF_ENQUEUE(&ipintrq, m);
			splx(s);
		}
		break;

	case ETHERTYPE_ARP:
		arpinput(&sc->ac, m);
		break;

	case ETHERTYPE_REVARP:
		revarpinput(&sc->ac, m);
		break;

	default:
#ifdef APPLETALK
		if (type <= ETHERMTU && NETISR_ET != NULL) {
			m = m_pullup(m, sizeof(struct ifnet *) +
				     sizeof(struct ether_header) + 8);
			if (m) {
				schednetisr(*NETISR_ET);
				s = splimp();
				if (IF_QFULL(&etintrq)) {
					IF_DROP(&etintrq);
					splx(s);
					m_freem(m);
				} else {
					IF_ENQUEUE(&etintrq, m);
					splx(s);
				}
			}
		} else
#endif
		{
			m_freem(m);
		}
		break;
	}

release:
	/* Return this descriptor's buffer to the RRA */
	{
		int rr_entry = sc->rr_next;
		unsigned short *rra;
		unsigned int rra_phys = sc->desc_base_phys + DN_RRA_OFFSET;
		unsigned int buf_phys = sc->desc_base_phys + DN_RB_OFFSET +
			(rx_entry * DN_RBSIZE * 2);

		rra = (unsigned short *)(sc->desc_base + DN_RRA_OFFSET +
			(rr_entry * DN_RR_SIZE));
		rra[DN_RR_BUFPTR_L] = buf_phys & 0xFFFF;
		rra[DN_RR_BUFPTR_H] = buf_phys >> 16;
		rra[DN_RR_BUFSIZE_L] = DN_RBSIZE;
		rra[DN_RR_BUFSIZE_H] = 0;

		/* Advance RRA write pointer */
		rr_entry = (rr_entry + 1) % DN_NUM_RRS;
		DN_WRITE_REG(sc->sonic, SONIC_REG_RWP,
			     (rra_phys + (rr_entry * DN_RR_SIZE)) & 0xFFFF);
		sc->rr_next = rr_entry;
	}

	/* Re-link RDA and advance */
	{
		int next_rx = (rx_entry + 1) % DN_NUM_RDS;
		unsigned int next_rda_phys = sc->desc_base_phys +
			DN_RDA_OFFSET + (next_rx * DN_RD_SIZE);

		rda[DN_RD_STATUS] = 0;				/* clear status */
		rda[DN_RD_INUSE] = 1;			/* return to the SONIC */
		rda[DN_RD_LINK] = next_rda_phys & 0xFFFF;	/* link to next */
		/* Mark EOL if we wrapped */
		if (next_rx == 0)
			rda[DN_RD_LINK] |= 0x0001;
		else
			rda[DN_RD_LINK] &= ~0x0001;

		sc->rx_next = next_rx;
	}
}

/***********************************************************************
 * Copy received packet from receive buffer into mbuf chain
 ***********************************************************************/
INTERNAL struct mbuf *
dn_rx_copy(sc)
	struct dn_softc *sc;
{
	struct mbuf *top, *m, *mp;
	unsigned short *rda;
	unsigned char *desc = sc->desc_base;
	int rx_entry = sc->rx_next;
	unsigned short len;
	unsigned char *buf;

	rda = (unsigned short *)(desc + DN_RDA_OFFSET +
		(rx_entry * DN_RD_SIZE));

	if ((rda[DN_RD_STATUS] & RCR_PRX) == 0)
		return NULL;

	/* Byte count reported by the SONIC-T (excludes FCS) */
	len = rda[DN_RD_PKTLEN];

	if (len < 12 || len > ETHERMTU + sizeof(struct ether_header))
		return NULL;

	/* Locate the buffer (convert physical address to virtual) */
	{
		unsigned int buf_phys = (rda[DN_RD_PKTPTR_H] << 16) |
			rda[DN_RD_PKTPTR_L];
		buf = sc->desc_base + (buf_phys - sc->desc_base_phys);
	}

	MGET(top, M_DONTWAIT, MT_DATA);
	if (top == 0)
		return NULL;

	top->m_off += sizeof(struct ifnet *);
	top->m_len = sizeof(struct ether_header);

	bcopy(buf, mtod(top, unsigned char *), sizeof(struct ether_header));
	buf += sizeof(struct ether_header);
	len -= sizeof(struct ether_header);

	mp = top;
	while (len > 0) {
		int chunk;

		MGET(m, M_DONTWAIT, MT_DATA);
		if (m == 0) {
			m_freem(top);
			return NULL;
		}
		chunk = len;
		if (chunk > MCLBYTES / 2)
			chunk = MCLBYTES / 2;
		m->m_len = chunk;
		mp->m_next = m;
		mp = m;
		bcopy(buf, mtod(m, unsigned char *), chunk);
		buf += chunk;
		len -= chunk;
	}

	return top;
}

/***********************************************************************
 * ioctl
 ***********************************************************************/
int
dn_ioctl(ifp, cmd, data)
	struct ifnet *ifp;
	int cmd;
	unsigned char *data;
{
	struct ifaddr *ifa = (struct ifaddr *)data;
	struct sockaddr *sa = (struct sockaddr *)data;
	struct dn_softc *sc = &dn_softc[ifp->if_unit];
	int s = splimp();
	int error = 0;

	switch (cmd) {
	case SIOCSIFADDR:
		ifp->if_flags |= IFF_UP;
		if (ifa->ifa_addr.sa_family == AF_INET) {
			dn_init(ifp->if_unit);
			((struct arpcom *)ifp)->ac_ipaddr =
				IA_SIN(ifa)->sin_addr;
			arpwhohas((struct arpcom *)ifp,
				  &IA_SIN(ifa)->sin_addr);
		} else {
			error = EINVAL;
		}
		break;

	case SIOCSIFFLAGS:
		if (ifp->if_flags & IFF_UP) {
			if (!(ifp->if_flags & IFF_RUNNING))
				dn_init(ifp->if_unit);
		} else {
			ifp->if_flags &= ~IFF_RUNNING;
			DN_WRITE_REG(sc->sonic, SONIC_REG_CR, CR_RXDIS |
				     (DN_READ_REG(sc->sonic, SONIC_REG_CR) &
				      0xFF00));
		}
		if (!(ifp->if_flags & IFF_NOTRAILERS))
			ifp->if_flags |= IFF_NOTRAILERS;
		break;

#ifdef APPLETALK
	case SIOCSMAR:
		{
			int bit = dn_multicast_hash(sa->sa_data);
			sc->mcast_refcount[bit]++;
			dn_update_multicast(sc);
		}
		break;
	case SIOCUMAR:
		{
			int bit = dn_multicast_hash(sa->sa_data);
			if (sc->mcast_refcount[bit] > 0)
				sc->mcast_refcount[bit]--;
			dn_update_multicast(sc);
		}
		break;
#endif

	default:
		error = EINVAL;
		break;
	}

	splx(s);
	return error;
}

/***********************************************************************
 * Reset (called after bus reset)
 ***********************************************************************/
 int
dn_reset(unit, uban)
	int unit, uban;
{
	if (unit >= N_DN || dn_info[unit] == NULL ||
	    !dn_info[unit]->ui_alive)
		return 0;

	printf(" dn%d", unit);
	dn_softc[unit].dn_if.if_flags &= ~IFF_RUNNING;
	dn_init(unit);
	return 0;
}

/***********************************************************************
 * Multicast hash table management
 ***********************************************************************/
INTERNAL void
dn_update_multicast(sc)
	struct dn_softc *sc;
{
	int i;

	for (i = 0; i < 64; i++) {
		if (sc->mcast_refcount[i] > 0)
			break;
	}

	if (i < 64) {
		unsigned short rcr = DN_READ_REG(sc->sonic, SONIC_REG_RCR);
		rcr |= RCR_AMC;
		DN_WRITE_REG(sc->sonic, SONIC_REG_RCR, rcr);
	} else {
		unsigned short rcr = DN_READ_REG(sc->sonic, SONIC_REG_RCR);
		rcr &= ~RCR_AMC;
		DN_WRITE_REG(sc->sonic, SONIC_REG_RCR, rcr);
	}
}

INTERNAL int
dn_multicast_hash(addr)
	unsigned char *addr;
{
	int i, j;
	unsigned int crc = 0xFFFFFFFF;
	unsigned char byte;

	for (i = 0; i < 6; i++) {
		byte = addr[i];
		for (j = 0; j < 8; j++) {
			if ((byte & 1) ^ (crc >> 31))
				crc = (crc << 1) ^ DN_CRCPOLY;
			else
				crc <<= 1;
			byte >>= 1;
		}
	}
	return (crc >> 23) & 0x3F;
}
