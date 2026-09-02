#ifndef SONIC_REGISTERS_H
#define SONIC_REGISTERS_H

#define BIT(n) (1 << (n))
#define BITS(n) ((1 << ((n) + 1)) - 1)

#define SWAPBYTES(w) ((((w) & 0xff00) >> 8) | (((w) & 0x00ff) << 8))

/*
 * DP83934 SONIC-T Register Offsets
 *
 * On the SE/30 PDS bus, the SONIC is mapped as a 32-bit device.
 * Each 16-bit register is accessed at a 32-bit-aligned offset:
 *   address = base + (reg_num * 4)
 * The 16-bit register value is in the lower halfword (bits 15:0).
 */
#define SONIC_REG_CR      0x00  /* Command */
#define SONIC_REG_DCR     0x01  /* Data Configuration */
#define SONIC_REG_RCR     0x02  /* Receive Control */
#define SONIC_REG_TCR     0x03  /* Transmit Control */
#define SONIC_REG_IMR     0x04  /* Interrupt Mask */
#define SONIC_REG_ISR     0x05  /* Interrupt Status */
#define SONIC_REG_UTDA    0x06  /* Upper Transmit Descriptor Address */
#define SONIC_REG_CTDA    0x07  /* Current Transmit Descriptor Address */
#define SONIC_REG_TPS     0x08  /* Transmit Packet Size */
#define SONIC_REG_TFC     0x09  /* Transmit Fragment Count */
#define SONIC_REG_TSA0    0x0A  /* Transmit Start Address 0 (lower) */
#define SONIC_REG_TSA1    0x0B  /* Transmit Start Address 1 (upper) */
#define SONIC_REG_TFS     0x0C  /* Transmit Fragment Size */
#define SONIC_REG_URDA    0x0D  /* Upper Receive Descriptor Address */
#define SONIC_REG_CRDA    0x0E  /* Current Receive Descriptor Address */
#define SONIC_REG_CRBA0   0x0F  /* Current Receive Buffer Address 0 */
#define SONIC_REG_CRBA1   0x10  /* Current Receive Buffer Address 1 */
#define SONIC_REG_RBWC0   0x11  /* Receive Buffer Word Count 0 */
#define SONIC_REG_RBWC1   0x12  /* Receive Buffer Word Count 1 */
#define SONIC_REG_EOBC    0x13  /* End of Buffer Count */
#define SONIC_REG_URRA    0x14  /* Upper Receive Resource Address */
#define SONIC_REG_RSA     0x15  /* Receive Resource Start Address */
#define SONIC_REG_REA     0x16  /* Receive Resource End Address */
#define SONIC_REG_RRP     0x17  /* Receive Resource Read Pointer */
#define SONIC_REG_RWP     0x18  /* Receive Resource Write Pointer */
#define SONIC_REG_TRBA0   0x19  /* Temporary Receive Buffer Address 0 */
#define SONIC_REG_TRBA1   0x1A  /* Temporary Receive Buffer Address 1 */
#define SONIC_REG_RESV1B  0x1B  /* Reserved */
#define SONIC_REG_RESV1C  0x1C  /* Reserved */
#define SONIC_REG_RESV1D  0x1D  /* Reserved */
#define SONIC_REG_RESV1E  0x1E  /* Reserved */
#define SONIC_REG_LLFA    0x1F  /* Last Link Field Address */
#define SONIC_REG_TTDA    0x20  /* Temporary Transmit Descriptor Address */
#define SONIC_REG_CEP     0x21  /* CAM Entry Pointer */
#define SONIC_REG_CAP2    0x22  /* CAM Address Port 2 (MSB) */
#define SONIC_REG_CAP1    0x23  /* CAM Address Port 1 */
#define SONIC_REG_CAP0    0x24  /* CAM Address Port 0 (LSB) */
#define SONIC_REG_CE      0x25  /* CAM Enable */
#define SONIC_REG_CDP     0x26  /* CAM Descriptor Pointer */
#define SONIC_REG_CDC     0x27  /* CAM Descriptor Count */
#define SONIC_REG_SR      0x28  /* Silicon Revision */
#define SONIC_REG_WT0     0x29  /* Watchdog Timer 0 */
#define SONIC_REG_WT1     0x2A  /* Watchdog Timer 1 */
#define SONIC_REG_RSC     0x2B  /* Receive Sequence Counter */
#define SONIC_REG_CRCT    0x2C  /* CRC Error Tally */
#define SONIC_REG_FAET    0x2D  /* Frame Alignment Error Tally */
#define SONIC_REG_MPT     0x2E  /* Missed Packet Tally */
#define SONIC_REG_MDT     0x2F  /* Maximum Deferral Timer */
#define SONIC_REG_DCR2    0x3F  /* Data Configuration Register 2 */

/*
 * Command Register (CR) bits
 *
 * NOTE: the DP83934 (SONIC-T) Command Register is packed into the
 * LOW half of the register (bits 9-0); the lower-order bits here
 * match Linux macsonic exactly.  The previous version of this
 * header used bits 15-5 here, which silently disabled every SONIC
 * command (RXEN/TXP/LCAM/RRRA were all no-ops; CR_RRRA would
 * actually re-enter reset mode).
 */
#define CR_LCAM    BIT(9)   /* Load CAM */
#define CR_RRRA    BIT(8)   /* Read Receive Resource Area */
#define CR_RST     BIT(7)   /* Software Reset */
#define CR_STP     BIT(4)   /* Stop Timer */
#define CR_STR     BIT(5)   /* Start (watchdog) Timer */
#define CR_RXEN    BIT(3)   /* Receiver Enable */
#define CR_RXDIS   BIT(2)   /* Receiver Disable */
#define CR_TXP     BIT(1)   /* Transmit Packets */
#define CR_HTX     BIT(0)   /* Hold Transmit */
/* Exit reset: writing any CR value with RST=0 clears RST (this is
 * the one bit for which writing 0 has an effect). */
#define CR_CR      0

/*
 * Data Configuration Register (DCR) bits
 */
#define DCR_EXBUS  BIT(15)  /* External Bus Mode */
#define DCR_LBR    BIT(13)  /* Late Bus Retry */
#define DCR_PO1    BIT(12)  /* Programmable Output 1 */
#define DCR_PO0    BIT(11)  /* Programmable Output 0 */
#define DCR_SBUS   BIT(10)  /* Synchronous Bus */
#define DCR_USR1   BIT(9)   /* USR1 instruction bit (latched when bus master) */
#define DCR_USR0   BIT(8)   /* USR0 instruction bit (latched when bus master) */
#define DCR_DW     BIT(5)   /* Data Width: 0=16-bit, 1=32-bit */
#define DCR_BMS    BIT(4)   /* Block Mode Select */
#define DCR_RFT1   BIT(3)   /* Receive FIFO Threshold bit 1 */
#define DCR_RFT0   BIT(2)   /* Receive FIFO Threshold bit 0 */
#define DCR_TFT1   BIT(1)   /* Transmit FIFO Threshold bit 1 */
#define DCR_TFT0   BIT(0)   /* Transmit FIFO Threshold bit 0 */

/* DCR: Receive FIFO Threshold encodings (RFT1,RFT0) */
#define DCR_RFT_4W    0     /* 4 words */
#define DCR_RFT_8W    DCR_RFT0  /* 8 words */
#define DCR_RFT_16W   DCR_RFT1  /* 16 words */
#define DCR_RFT_32W   (DCR_RFT1|DCR_RFT0) /* 32 words (FIFO size) */

/* DCR: Transmit FIFO Threshold encodings (TFT1,TFT0) */
#define DCR_TFT_4W    0     /* 4 words */
#define DCR_TFT_8W    DCR_TFT0  /* 8 words */
#define DCR_TFT_12W   DCR_TFT1  /* 12 words */
#define DCR_TFT_16W   (DCR_TFT1|DCR_TFT0) /* 16 words */

/* DCR: aliases for 16-bit vs 32-bit mode */
#define DCR_DW16  0
#define DCR_DW32  DCR_DW

/*
 * Receive Control Register (RCR) bits
 * Configuration (write) bits and Status (read-only) bits.
 * Layout per DP83934 Figure 6-6.  The previous version of this
 * header mis-assigned bits 9/8 to multicast/broadcast CONFIG and
 * put PRX at bit 15; writing RCR |= 0x0300 actually selected MAC
 * loopback and the PRX check could never match.  Accepting
 * broadcast/multicast is done with BRD/AMC; MC/BC are RX status.
 */
#define RCR_ERR    BIT(15)  /* Accept Errored Packets (config) */
#define RCR_RNT    BIT(14)  /* Accept Runt Packets (config) */
#define RCR_BRD    BIT(13)  /* Accept Broadcast Packets (config) */
#define RCR_PRO    BIT(12)  /* Physical Promiscuous Mode (config) */
#define RCR_AMC    BIT(11)  /* Accept All Multicast Packets (config) */
#define RCR_LB1    BIT(10)  /* Loopback Mode bit 1 (config) */
#define RCR_LB0    BIT(9)   /* Loopback Mode bit 0 (config) */
#define RCR_MC     BIT(8)   /* Multicast Packet Received (status) */
#define RCR_BC     BIT(7)   /* Broadcast Packet Received (status) */
#define RCR_LPKT   BIT(6)   /* Last Packet in RBA (status) */
#define RCR_CRS    BIT(5)   /* Carrier Sense Activity (status) */
#define RCR_COL    BIT(4)   /* Collision Activity (status) */
#define RCR_CRCR   BIT(3)   /* CRC Error (status) */
#define RCR_FAER   BIT(2)   /* Frame Alignment Error (status) */
#define RCR_LBK    BIT(1)   /* Loopback Packet Received (status) */
#define RCR_PRX    BIT(0)   /* Packet Received OK (status) */
/* Loopback encodings */
#define RCR_LB_NONE    0
#define RCR_LB_MAC     RCR_LB0
#define RCR_LB_ENDEC   RCR_LB1
#define RCR_LB_EXT     (RCR_LB1 | RCR_LB0)

/* Status (read-only) bits in RCR */
#define RCR_CRC    RCR_CRCR
#define RCR_FAE    RCR_FAER

/*
 * Transmit Control Register (TCR) bits
 * Configuration (write) bits
 */
#define TCR_PINT   BIT(15)  /* Programmable Interrupt */
#define TCR_POWC   BIT(14)  /* Programmable Out-of-Window Collision */
#define TCR_CRCI   BIT(13)  /* CRC Inhibit */
#define TCR_EXDIS  BIT(12)  /* Excessive Deferral Timer Disable */

/* Status (read-only) bits.  Layout per DP83934 Figure 6-7 /
 * Figure 5-15; the previous header put PTX/FU/EXC at bits 15/13/12
 * (those are actually config bits), so transmit status was bogus. */
#define TCR_EXD    BIT(10)  /* Excessive Deferral */
#define TCR_DEF    BIT(9)   /* Deferred */
#define TCR_NCRS   BIT(8)   /* No Carrier Sense */
#define TCR_CRLS   BIT(7)   /* Carrier Loss */
#define TCR_EXC    BIT(6)   /* Excessive Collisions */
#define TCR_OWC    BIT(5)   /* Out of Window Collision */
#define TCR_PMB    BIT(3)   /* Preamble (Packet Monitored Bad) */
#define TCR_FU     BIT(2)   /* FIFO Underrun */
#define TCR_BCM    BIT(1)   /* Byte Count Mismatch */
#define TCR_PTX    BIT(0)   /* Packet Transmitted Ok */

/* Transmit collision count (TXpkt.status bits 15-11) */
#define TCR_COLCNT_SHIFT  11
#define TCR_COLCNT_MASK   BITS(4)

/*
 * Interrupt Mask Register (IMR) bits
 */
#define IMR_BREN   BIT(14)  /* Bus Retry Enable */
#define IMR_HBLEN  BIT(13)  /* Host Byte Lane Enable */
#define IMR_LCDEN  BIT(12)  /* Load CAM Done Enable */
#define IMR_PINTEN BIT(11)  /* Programmable Interrupt Enable */
#define IMR_PKTRXEN BIT(10) /* Packet Received Interrupt Enable */
#define IMR_TXDNEN BIT(9)   /* Transmit Done Interrupt Enable */
#define IMR_TCEN   BIT(7)   /* Tally Counter Enable */
#define IMR_RDEEN  BIT(6)   /* Receive Descriptor Error Enable */
#define IMR_RBEEN  BIT(5)   /* Receive Buffer Error Enable */
#define IMR_RBAEN  BIT(4)   /* Receive Buffer Area Exhausted Enable */
#define IMR_CRCEN  BIT(0)   /* CRC Error Tally Half-Full Enable */

/*
 * Interrupt Status Register (ISR) bits
 */
#define ISR_BR     BIT(14)  /* Bus Retry */
#define ISR_HBL    BIT(13)  /* Host Byte Lane */
#define ISR_LCD    BIT(12)  /* Load CAM Done */
#define ISR_PINT   BIT(11)  /* Programmable Interrupt */
#define ISR_PKTRX  BIT(10)  /* Packet Received */
#define ISR_TXDN   BIT(9)   /* Transmit Done */
#define ISR_TC     BIT(7)   /* Tally Counter */
#define ISR_RDE    BIT(6)   /* Receive Descriptor Error */
#define ISR_RBE    BIT(5)   /* Receive Buffer Error */
#define ISR_RBA    BIT(4)   /* Receive Buffer Area Exhausted */
#define ISR_CRC    BIT(0)   /* CRC Tally Half-Full */

/*
 * Data Configuration Register 2 (DCR2) bits
 */
#define DCR2_EXB   BIT(15)  /* External Burst */
#define DCR2_PH1   BIT(7)   /* Programmable Hold 1 */
#define DCR2_PH0   BIT(6)   /* Programmable Hold 0 */
#define DCR2_HBE   BIT(5)   /* Host Byte Enable */
#define DCR2_NTS   BIT(4)   /* No Tail Stop */
#define DCR2_CDM   BIT(3)   /* Collision Detect Mode */

/*
 * Silicon Revision Register values
 */
#define SONIC_REV_A  0
#define SONIC_REV_B  4
#define SONIC_REV_C  8
#define SONIC_REV_D  12

/* Maximum values */
#define SONIC_NUM_CAM      16   /* Number of CAM entries */
#define SONIC_CAM_ENTRY_SIZE 8  /* Bytes per CAM entry (6 addr + 2 control) */

/* Interrupt acknowledge value */
#define ISR_ALL_INTS  (ISR_BR | ISR_HBL | ISR_LCD | ISR_PINT | \
		       ISR_PKTRX | ISR_TXDN | ISR_TC | ISR_RDE | \
		       ISR_RBE | ISR_RBA | ISR_CRC)

/*
 * Transmit Descriptor Area (TDA) entry format
 *
 * Each TDA entry is 16 words (32 bytes in 16-bit mode,
 * 64 bytes in 32-bit mode). Fields are:
 *
 *   Offset 0:   TXpkt.status  (written by SONIC after xmit)
 *   Offset 1:   TXpkt.config  (written by driver before xmit)
 *   Offset 2:   TXpkt.pkt_size
 *   Offset 3:   TXpkt.frag_count
 *   Offset 4:   TXpkt.frag_ptr0 (lower 16 bits)
 *   Offset 5:   TXpkt.frag_ptr1 (upper 16 bits)
 *   Offset 6:   TXpkt.frag_size
 *   ... (fragments 2-N follow same 3-word pattern)
 *   Offset 4+3*n: frag_ptr0 for fragment n
 *   Offset 5+3*n: frag_ptr1 for fragment n
 *   Offset 6+3*n: frag_size for fragment n
 *   Last word:   TXpkt.link (EOL bit in LSB)
 */
#define SIZEOF_SONIC_TD_16BIT  32
#define SIZEOF_SONIC_TD_32BIT  64

/*
 * Receive Descriptor Area (RDA) entry format
 *
 * Each RDA entry is 8 words (16 bytes in 16-bit mode,
 * 32 bytes in 32-bit mode). Fields are:
 *
 *   Offset 0:   RXpkt.status  (written by SONIC after reception)
 *   Offset 1:   RXpkt.byte_count
 *   Offset 2:   RXpkt.pkt_ptr0 (lower 16 bits of RBA pointer)
 *   Offset 3:   RXpkt.pkt_ptr1 (upper 16 bits of RBA pointer)
 *   Offset 4:   RXpkt.seq_no
 *   Offset 5:   RXpkt.link  (EOL bit in LSB)
 */
#define SIZEOF_SONIC_RD_16BIT  16
#define SIZEOF_SONIC_RD_32BIT  32

/*
 * Receive Resource Area (RRA) entry format
 *
 * Each RRA entry is 4 words (8 bytes in 16-bit mode,
 * 16 bytes in 32-bit mode). Fields are:
 *
 *   Offset 0:   RXrsrc.ptr0  (lower 16 bits of buffer address)
 *   Offset 1:   RXrsrc.ptr1  (upper 16 bits of buffer address)
 *   Offset 2:   RXrsrc.wc0   (lower 16 bits of buffer word count)
 *   Offset 3:   RXrsrc.wc1   (upper 16 bits of buffer word count)
 */
#define SIZEOF_SONIC_RR_16BIT  8
#define SIZEOF_SONIC_RR_32BIT  16

#endif /* SONIC_REGISTERS_H */
