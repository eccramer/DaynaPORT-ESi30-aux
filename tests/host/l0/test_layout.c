/*
 * L0: compile-time descriptor layout checks.
 *
 * These assertions are preprocessor-only so they also work with the old
 * A/UX compiler and do not depend on sizeof() or host struct padding.
 * The runtime main() simply reports success and prints the layout.
 */

#include <stdio.h>

#include "if_dn.h"

/* Regions must be contiguous and in the documented order. */
#if DN_TDA_OFFSET != 0
#error "DN_TDA_OFFSET must be zero"
#endif

#if DN_RDA_OFFSET != (DN_TDA_OFFSET + (DN_NUM_TDS * DN_TD_SIZE))
#error "RDA does not start immediately after TDA"
#endif

#if DN_RRA_OFFSET != (DN_RDA_OFFSET + (DN_NUM_RDS * DN_RD_SIZE))
#error "RRA does not start immediately after RDA"
#endif

#if DN_TXBUF_OFFSET != (DN_RRA_OFFSET + (DN_NUM_RRS * DN_RR_SIZE))
#error "TX buffer does not start immediately after RRA"
#endif

#if DN_RB_OFFSET != (DN_TXBUF_OFFSET + DN_TXBUF_SIZE)
#error "Receive buffers do not start immediately after TX buffer"
#endif

#if DN_CDA_OFFSET != (DN_RB_OFFSET + (DN_NUM_RRS * DN_RBSIZE * 2))
#error "CDA does not start immediately after receive buffers"
#endif

/* Expected absolute offsets for the current ring geometry. */
#if DN_RDA_OFFSET != 0x0080
#error "unexpected DN_RDA_OFFSET"
#endif

#if DN_RRA_OFFSET != 0x0160
#error "unexpected DN_RRA_OFFSET"
#endif

#if DN_TXBUF_OFFSET != 0x01E0
#error "unexpected DN_TXBUF_OFFSET"
#endif

#if DN_RB_OFFSET != 0x09E0
#error "unexpected DN_RB_OFFSET"
#endif

#if DN_CDA_OFFSET != 0x49E0
#error "unexpected DN_CDA_OFFSET"
#endif

/* Descriptor sizes and the complete descriptor arena. */
#if DN_TD_SIZE != 32
#error "unexpected DN_TD_SIZE"
#endif

#if DN_RD_SIZE != 28
#error "unexpected DN_RD_SIZE"
#endif

#if DN_RR_SIZE != 16
#error "unexpected DN_RR_SIZE"
#endif

#if DN_TXBUF_SIZE != 2048
#error "unexpected DN_TXBUF_SIZE"
#endif

#if DN_RBSIZE != 1024
#error "unexpected DN_RBSIZE (should be 2048 bytes / 2)"
#endif

#if DN_CDA_SIZE != 260
#error "unexpected DN_CDA_SIZE"
#endif

#if DN_CDA_CAMEN_OFF != 0x4AE0
#error "unexpected DN_CDA_CAMEN_OFF"
#endif

#if DN_DESC_SIZE != 0x4AE4
#error "unexpected DN_DESC_SIZE"
#endif

/* The SONIC uses 16-bit low addresses plus one upper register. */
#if DN_DESC_SIZE >= 0x10000
#error "descriptor arena must fit in one 64 KB SONIC segment"
#endif

/* The ring must also fit after the 0xB000 placement offset. */
#if (0xB000 + DN_DESC_SIZE) > 0x20000
#error "DN_ALLOC_SLACK (0x20000) is too small for the .bss placement"
#endif

/* Every field must fit inside its descriptor entry. */
#if ((DN_TD_STATUS * 2) + 2) > DN_TD_SIZE
#error "TDA status field outside descriptor"
#endif
#if ((DN_TD_CONFIG * 2) + 2) > DN_TD_SIZE
#error "TDA config field outside descriptor"
#endif
#if ((DN_TD_PKTSIZE * 2) + 2) > DN_TD_SIZE
#error "TDA pkt_size field outside descriptor"
#endif
#if ((DN_TD_FRAGCOUNT * 2) + 2) > DN_TD_SIZE
#error "TDA frag_count field outside descriptor"
#endif
#if ((DN_TD_FRAGPTR_L * 2) + 2) > DN_TD_SIZE
#error "TDA frag_ptr low field outside descriptor"
#endif
#if ((DN_TD_FRAGPTR_H * 2) + 2) > DN_TD_SIZE
#error "TDA frag_ptr high field outside descriptor"
#endif
#if ((DN_TD_FRAGSIZE * 2) + 2) > DN_TD_SIZE
#error "TDA frag_size field outside descriptor"
#endif
#if ((DN_TD_LINK * 2) + 2) > DN_TD_SIZE
#error "TDA link field outside descriptor"
#endif

#if ((DN_RD_STATUS * 2) + 2) > DN_RD_SIZE
#error "RDA status field outside descriptor"
#endif
#if ((DN_RD_PKTLEN * 2) + 2) > DN_RD_SIZE
#error "RDA length field outside descriptor"
#endif
#if ((DN_RD_PKTPTR_L * 2) + 2) > DN_RD_SIZE
#error "RDA packet pointer low field outside descriptor"
#endif
#if ((DN_RD_PKTPTR_H * 2) + 2) > DN_RD_SIZE
#error "RDA packet pointer high field outside descriptor"
#endif
#if ((DN_RD_SEQNO * 2) + 2) > DN_RD_SIZE
#error "RDA sequence field outside descriptor"
#endif
#if ((DN_RD_LINK * 2) + 2) > DN_RD_SIZE
#error "RDA link field outside descriptor"
#endif
#if ((DN_RD_INUSE * 2) + 2) > DN_RD_SIZE
#error "RDA in-use field outside descriptor"
#endif

#if ((DN_RR_BUFPTR_L * 2) + 2) > DN_RR_SIZE
#error "RRA buffer pointer low field outside descriptor"
#endif
#if ((DN_RR_BUFPTR_H * 2) + 2) > DN_RR_SIZE
#error "RRA buffer pointer high field outside descriptor"
#endif
#if ((DN_RR_BUFSIZE_L * 2) + 2) > DN_RR_SIZE
#error "RRA buffer size low field outside descriptor"
#endif
#if ((DN_RR_BUFSIZE_H * 2) + 2) > DN_RR_SIZE
#error "RRA buffer size high field outside descriptor"
#endif

#if ((((DN_NUM_CAM * (DN_CD_SIZE / 2)) + 1) * 2) + 2) > DN_CDA_SIZE
#error "CAM descriptor area exceeds the descriptor arena"
#endif

#if (DN_CDA_OFFSET + DN_CDA_SIZE) != DN_DESC_SIZE
#error "CDA is not the last region in the descriptor arena"
#endif

int
main(void)
{
    printf("L0 descriptor layout: ok\n");
    printf("  TDA 0x%04X (%d x %d bytes)\n",
           DN_TDA_OFFSET, DN_NUM_TDS, DN_TD_SIZE);
    printf("  RDA 0x%04X (%d x %d bytes)\n",
           DN_RDA_OFFSET, DN_NUM_RDS, DN_RD_SIZE);
    printf("  RRA 0x%04X (%d x %d bytes)\n",
           DN_RRA_OFFSET, DN_NUM_RRS, DN_RR_SIZE);
    printf("  TXB 0x%04X (%d bytes)\n", DN_TXBUF_OFFSET, DN_TXBUF_SIZE);
    printf("  RB  0x%04X (%d x %d bytes)\n",
           DN_RB_OFFSET, DN_NUM_RRS, DN_RBSIZE * 2);
    printf("  CDA 0x%04X (%d bytes)\n", DN_CDA_OFFSET, DN_CDA_SIZE);
    printf("  end 0x%04X (total %d bytes)\n",
           DN_DESC_SIZE, DN_DESC_SIZE);

    /*
     * Known documentation inconsistency: sonic_registers.h describes the
     * 32-bit descriptor sizes differently from the layout if_dn.c actually
     * programs.  Report it without failing L0 until the constants are
     * reconciled.
     */
#if SIZEOF_SONIC_TD_32BIT != DN_TD_SIZE
    printf("  note: sonic_registers.h SIZEOF_SONIC_TD_32BIT=%d, "
           "driver DN_TD_SIZE=%d\n",
           SIZEOF_SONIC_TD_32BIT, DN_TD_SIZE);
#endif

    return 0;
}
