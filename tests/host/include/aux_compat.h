/*
 * Minimal A/UX kernel compatibility surface for host-side tests.
 *
 * This header is ONLY for building the driver and portable tests on a
 * modern host.  It is intentionally not a complete A/UX reimplementation:
 * it provides just enough of the 4.3BSD-style kernel types, macros and
 * prototypes that if_dn.c uses.
 *
 * A/UX itself must build against its real headers.  Keep this file C89
 * clean and free of host-only types so the portable test sources can also
 * be compiled by A/UX gcc 2.7.2.
 */

#ifndef DN_AUX_COMPAT_H
#define DN_AUX_COMPAT_H

#include <sys/types.h>
#include <sys/errno.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <netinet/in.h>

#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

/*
 * macOS' <strings.h> turns bcopy()/bzero() into fortified variadic
 * macros.  A/UX has real kernel functions, and the tests mock those, so
 * undo the macros and use the ordinary prototypes.
 */
#ifdef bcopy
#undef bcopy
#endif
#ifdef bzero
#undef bzero
#endif
extern void bcopy(const void *, void *, size_t);
extern void bzero(void *, size_t);

/*
 * ---------------------------------------------------------------------
 * mbufs
 * ---------------------------------------------------------------------
 *
 * A/UX uses the older BSD "offset into m_dat" mbuf representation, not
 * the later m_data pointer.  The driver adjusts m_off backwards to
 * prepend headers, so mtod() must base itself on m_dat.
 */
#ifndef MLEN
#define MLEN            256
#endif
#ifndef MMINOFF
#define MMINOFF         0
#endif
#ifndef MMAXOFF
#define MMAXOFF         (MLEN - 1)
#endif

#define M_DONTWAIT      1
#define M_WAIT          0
#define MT_DATA         1
#define MT_HEADER       2
#define M_COPYALL       ((int)1000000000)

struct mbuf {
    struct mbuf *m_next;        /* next buffer in chain */
    struct mbuf *m_act;         /* next buffer in protocol chain */
    int          m_off;         /* offset of data in m_dat */
    int          m_len;         /* amount of data in this mbuf */
    short        m_type;        /* type of data in this mbuf */
    unsigned char m_dat[MLEN];
};

#define mtod(m, t)      ((t)(void *)((m)->m_dat + (m)->m_off))
#define MGET(m, how, type)  ((m) = m_get((how), (type)))

extern struct mbuf *m_get(int, int);
extern struct mbuf *m_copy(struct mbuf *, int, int);
extern struct mbuf *m_pullup(struct mbuf *, int);
extern void m_freem(struct mbuf *);

/*
 * ---------------------------------------------------------------------
 * ifnet / ifaddr / queues
 * ---------------------------------------------------------------------
 */

struct mbuf;
struct ifnet;
struct ifaddr;
struct socket;
struct rawcb;
struct uba_device;

struct ifqueue {
    struct mbuf *ifq_head;
    struct mbuf *ifq_tail;
    int          ifq_len;
    int          ifq_maxlen;
    int          ifq_drops;
};

struct ifnet {
    char *if_name;
    int   if_unit;
    int   if_mtu;
    int   if_flags;

    int (*if_init)(int);
    int (*if_ioctl)(struct ifnet *, int, unsigned char *);
    int (*if_output)(struct ifnet *, struct mbuf *, struct sockaddr *);
    int (*if_reset)(int, int);

    struct ifaddr *if_addrlist;
    struct ifqueue if_snd;

    u_long if_ipackets;
    u_long if_ierrors;
    u_long if_opackets;
    u_long if_oerrors;
};

struct ifaddr {
    struct sockaddr ifa_addr;
    union {
        struct sockaddr ifu_broadaddr;
        struct sockaddr ifu_dstaddr;
    } ifa_ifu;
    struct ifnet  *ifa_ifp;
    struct ifaddr *ifa_next;
};

struct arpcom {
    struct ifnet  ac_if;
    u_char        ac_enaddr[6];
    struct in_addr ac_ipaddr;
};

#define IA_SIN(ifa) \
    ((struct sockaddr_in *)(void *)&(ifa)->ifa_addr)

/*
 * 4.3BSD queues link mbufs through m_act, not m_next: m_next stays
 * intact so a queued packet can still be a multi-mbuf chain.  The
 * earlier mock used m_next and silently truncated received chains.
 */
#define IF_ENQUEUE(ifq, m) do {                    \
    (m)->m_act = NULL;                             \
    if ((ifq)->ifq_tail == NULL)                   \
        (ifq)->ifq_head = (m);                     \
    else                                           \
        (ifq)->ifq_tail->m_act = (m);              \
    (ifq)->ifq_tail = (m);                         \
    (ifq)->ifq_len++;                              \
} while (0)

#define IF_DEQUEUE(ifq, m) do {                    \
    (m) = (ifq)->ifq_head;                         \
    if ((m) != NULL) {                             \
        (ifq)->ifq_head = (m)->m_act;              \
        if ((ifq)->ifq_head == NULL)               \
            (ifq)->ifq_tail = NULL;                \
        (m)->m_act = NULL;                         \
        (ifq)->ifq_len--;                          \
    }                                              \
} while (0)

#define IF_QFULL(ifq)   ((ifq)->ifq_len >= (ifq)->ifq_maxlen)
#define IF_DROP(ifq)    ((ifq)->ifq_drops++)

#define IFF_UP          0x0001
#define IFF_BROADCAST   0x0002
#define IFF_DEBUG       0x0004
#define IFF_LOOPBACK    0x0008
#define IFF_POINTOPOINT 0x0010
#define IFF_NOTRAILERS  0x0020
#define IFF_RUNNING     0x0040
#define IFF_NOARP       0x0080
#define IFF_PROMISC     0x0100

/*
 * ---------------------------------------------------------------------
 * Ethernet
 * ---------------------------------------------------------------------
 */

#ifndef ETHER_ADDR_LEN
#define ETHER_ADDR_LEN  6
#endif
#ifndef ETHERMTU
#define ETHERMTU        1500
#endif
#ifndef ETHERMIN
#define ETHERMIN        60
#endif
#ifndef ETHERTYPE_PUP
#define ETHERTYPE_PUP   0x0200
#endif
#ifndef ETHERTYPE_IP
#define ETHERTYPE_IP    0x0800
#endif
#ifndef ETHERTYPE_ARP
#define ETHERTYPE_ARP   0x0806
#endif
#ifndef ETHERTYPE_REVARP
#define ETHERTYPE_REVARP 0x8035
#endif
#ifndef ETHERTYPE_AT
#define ETHERTYPE_AT    0x809B
#endif

struct ether_header {
    u_char  ether_dhost[ETHER_ADDR_LEN];
    u_char  ether_shost[ETHER_ADDR_LEN];
    u_short ether_type;
};

/*
 * ---------------------------------------------------------------------
 * Raw sockets / protocol switch
 * ---------------------------------------------------------------------
 */

/* struct sockproto comes from the host's <sys/socket.h>. */

struct socket {
    struct protosw *so_proto;
    void           *so_pcb;
};

struct protosw {
    int (*pr_output)(struct mbuf *, struct socket *);
};

struct rawcb {
    struct rawcb   *rcb_next;
    struct rawcb   *rcb_prev;
    struct sockproto rcb_proto;
    struct sockaddr  rcb_laddr;
    struct sockaddr  rcb_faddr;
    int              rcb_flags;
};

#define RAW_LADDR       0x0001

extern struct rawcb *sotorawcb(struct socket *);

/*
 * A/UX's raw Ethernet link layer family.  The numeric value is a host
 * placeholder; tests must use the macro, not the number.  The real A/UX
 * header supplies the authoritative value in L3.
 */
#ifndef AF_ETHERLINK
#define AF_ETHERLINK    23
#endif

/*
 * ---------------------------------------------------------------------
 * autoconfig / uba
 * ---------------------------------------------------------------------
 */

struct uba_device {
    int            ui_unit;
    int            ui_alive;
    int            ui_slot;
    unsigned char *ui_addr;
};

struct uba_driver {
    int (*ud_probe)(struct uba_device *);
    int (*ud_attach)(struct uba_device *);
    int (*ud_detach)(struct uba_device *);
    struct uba_device **ud_info;
};

struct args {
    int a_dev;
    int a_unit;
    int a_uban;
};

/*
 * ---------------------------------------------------------------------
 * Kernel services (provided by the test harness at link time)
 * ---------------------------------------------------------------------
 */

extern struct ifnet loif;
extern struct protosw ensw[];
extern struct ifqueue ipintrq;
extern struct ifqueue etintrq;

extern int *dn_test_netisr_et;
#define NETISR_IP       2
#define NETISR_ET       dn_test_netisr_et

extern int iocheck(unsigned char *);
extern char *kmem_alloc();

extern int splimp(void);
extern int splx(int);

extern void if_attach(struct ifnet *);
extern int arpresolve(struct arpcom *, struct mbuf *, struct in_addr *,
                      u_char *, int *);
extern void arpwhohas(struct arpcom *, struct in_addr *);
extern void arpinput(struct arpcom *, struct mbuf *);
extern void revarpinput(struct arpcom *, struct mbuf *);
extern int looutput(struct ifnet *, struct mbuf *, struct sockaddr *);
extern void schednetisr(int);
extern struct ifaddr *ifa_ifwithaddr(struct sockaddr *);
extern u_long in_lnaof(struct in_addr);
extern int in_broadcast(struct in_addr, struct ifnet *);

/*
 * ioctl() commands used by the driver.  They are deliberately defined
 * here rather than by including <sys/sockio.h>, whose struct ifreq
 * conflicts with this minimal ifnet shim.  Values match 4.3BSD where
 * possible; tests should compare against these macros, not raw numbers.
 */
#ifndef SIOCSIFADDR
#define SIOCSIFADDR     0x8916
#endif
#ifndef SIOCSIFFLAGS
#define SIOCSIFFLAGS    0x8914
#endif
#ifndef SIOCSMAR
#define SIOCSMAR        0x8920
#endif
#ifndef SIOCUMAR
#define SIOCUMAR        0x8921
#endif

#endif /* DN_AUX_COMPAT_H */
