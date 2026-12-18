/*
 * L1: TX/RX mbuf copy tests.
 *
 * dn_tx_copy() flattens an mbuf chain into the DMA transmit buffer.
 * dn_rx_copy() turns a SONIC receive descriptor into an mbuf chain.
 * Both are exercised against the production driver compiled with
 * -DDEBUG, using the bounded mbuf mock for leak and fault injection.
 */

#include <stdio.h>
#include <string.h>

#include <aux_compat.h>
#include "if_dn.h"

#include "mbuf_mock.h"
#include "test_util.h"

extern int dn_tx_copy(struct dn_softc *sc, struct mbuf *m,
    unsigned char *buf);
extern struct mbuf *dn_rx_copy(struct dn_softc *sc);

/*
 * A receive arena large enough for the descriptor region plus a little
 * slack for the boundary test, which points just inside the end of the
 * descriptor arena.
 */
static unsigned char arena[DN_DESC_SIZE + 2048];
static unsigned char out[4096];
static struct dn_softc sc;

/* ------------------------------------------------------------------ */
/* Helpers                                                             */
/* ------------------------------------------------------------------ */

static unsigned short *
rx_rda(int entry)
{
	return (unsigned short *)(void *)(arena + DN_RDA_OFFSET +
	    (entry * DN_RD_SIZE));
}

static void
rx_reset(void)
{
	bzero(arena, sizeof(arena));
	bzero(out, sizeof(out));
	bzero(&sc, sizeof(sc));

	sc.desc_base = arena;
	sc.desc_base_phys = 0x00010000U;
	sc.sonic = NULL;
	sc.unit = 0;
	sc.rx_next = 0;

	dn_mbuf_reset();
}

static void
rx_set(int entry, unsigned short status, unsigned short len,
    unsigned int pkt_phys)
{
	unsigned short *rda = rx_rda(entry);

	rda[DN_RD_STATUS] = status;
	rda[DN_RD_PKTLEN] = len;
	rda[DN_RD_PKTPTR_L] = (unsigned short)(pkt_phys & 0xFFFF);
	rda[DN_RD_PKTPTR_H] = (unsigned short)((pkt_phys >> 16) & 0xFFFF);
}

static void
fill_pattern(unsigned char *buf, int len)
{
	int i;

	for (i = 0; i < len; i++)
		buf[i] = (unsigned char)((i * 37 + 11) & 0xFF);
}

static int
flatten(struct mbuf *m, unsigned char *buf, int cap)
{
	int total = 0;

	while (m != NULL) {
		if (m->m_len < 0 || total + m->m_len > cap)
			return -1;
		if (m->m_len > 0)
			bcopy(mtod(m, unsigned char *), buf + total,
			    m->m_len);
		total += m->m_len;
		m = m->m_next;
	}
	return total;
}

static struct mbuf *
make_mbuf(const unsigned char *data, int len)
{
	struct mbuf *m;

	m = dn_mbuf_alloc();
	if (m == NULL)
		return NULL;
	if (len > 0)
		bcopy(data, mtod(m, unsigned char *), len);
	m->m_len = len;
	return m;
}

static void
append(struct mbuf **head, struct mbuf **tail, struct mbuf *m)
{
	if (*head == NULL)
		*head = m;
	else
		(*tail)->m_next = m;
	*tail = m;
}

/* ------------------------------------------------------------------ */
/* TX-side mbuf copying                                                */
/* ------------------------------------------------------------------ */

static void
test_tx_single(void)
{
	unsigned char data[100];
	struct mbuf *m;
	int len;

	rx_reset();
	fill_pattern(data, sizeof(data));
	m = make_mbuf(data, (int)sizeof(data));
	CHECK(m != NULL);

	len = dn_tx_copy(&sc, m, out);
	CHECK_EQ_INT(len, (int)sizeof(data));
	CHECK_EQ_MEM(out, data, sizeof(data));

	m_freem(m);
	CHECK_EQ_INT(dn_mbuf_live(), 0);
}

static void
test_tx_chain(void)
{
	unsigned char a[10];
	unsigned char b[20];
	unsigned char c[30];
	unsigned char expect[60];
	struct mbuf *head = NULL;
	struct mbuf *tail = NULL;
	int len;

	rx_reset();
	fill_pattern(a, sizeof(a));
	fill_pattern(b, sizeof(b));
	fill_pattern(c, sizeof(c));

	append(&head, &tail, make_mbuf(a, (int)sizeof(a)));
	append(&head, &tail, make_mbuf(b, (int)sizeof(b)));
	append(&head, &tail, make_mbuf(c, (int)sizeof(c)));
	CHECK(head != NULL);
	CHECK_EQ_INT(dn_mbuf_live(), 3);

	bcopy(a, expect, sizeof(a));
	bcopy(b, expect + sizeof(a), sizeof(b));
	bcopy(c, expect + sizeof(a) + sizeof(b), sizeof(c));

	len = dn_tx_copy(&sc, head, out);
	CHECK_EQ_INT(len, (int)sizeof(expect));
	CHECK_EQ_MEM(out, expect, sizeof(expect));

	m_freem(head);
	CHECK_EQ_INT(dn_mbuf_live(), 0);
}

static void
test_tx_empty_mbuf(void)
{
	unsigned char a[10];
	unsigned char b[20];
	unsigned char expect[30];
	struct mbuf *head = NULL;
	struct mbuf *tail = NULL;
	int len;

	rx_reset();
	fill_pattern(a, sizeof(a));
	fill_pattern(b, sizeof(b));

	append(&head, &tail, make_mbuf(a, (int)sizeof(a)));
	append(&head, &tail, make_mbuf(NULL, 0));
	append(&head, &tail, make_mbuf(b, (int)sizeof(b)));
	CHECK(head != NULL);
	CHECK_EQ_INT(dn_mbuf_live(), 3);

	bcopy(a, expect, sizeof(a));
	bcopy(b, expect + sizeof(a), sizeof(b));

	len = dn_tx_copy(&sc, head, out);
	CHECK_EQ_INT(len, (int)sizeof(expect));
	CHECK_EQ_MEM(out, expect, sizeof(expect));

	m_freem(head);
	CHECK_EQ_INT(dn_mbuf_live(), 0);
}

static void
test_tx_truncate(void)
{
	unsigned char chunk[250];
	unsigned char extra[200];
	struct mbuf *head = NULL;
	struct mbuf *tail = NULL;
	int i;
	int len;

	rx_reset();
	bzero(out, sizeof(out));
	out[1500] = 0xA5;

	for (i = 0; i < 6; i++) {
		bzero(chunk, sizeof(chunk));
		chunk[0] = (unsigned char)i;
		append(&head, &tail, make_mbuf(chunk, (int)sizeof(chunk)));
	}
	bzero(extra, sizeof(extra));
	extra[0] = 0xEE;
	append(&head, &tail, make_mbuf(extra, (int)sizeof(extra)));

	CHECK_EQ_INT(dn_mbuf_live(), 7);

	/* Six whole 250-byte mbufs fit; the seventh would exceed 1514. */
	len = dn_tx_copy(&sc, head, out);
	CHECK_EQ_INT(len, 1500);
	CHECK_EQ_INT(out[0], 0);
	CHECK_EQ_INT(out[250], 1);
	CHECK_EQ_INT(out[1250], 5);
	CHECK_EQ_INT(out[1499], 0);
	CHECK_EQ_INT(out[1500], 0xA5);

	m_freem(head);
	CHECK_EQ_INT(dn_mbuf_live(), 0);
}

static void
test_tx_oversize_first(void)
{
	struct mbuf *m;
	int len;

	rx_reset();
	bzero(out, sizeof(out));
	out[0] = 0xA5;
	out[1] = 0x5A;

	m = dn_mbuf_alloc();
	CHECK(m != NULL);

	/*
	 * No data is provided because dn_tx_copy must reject this mbuf
	 * from its length alone, before any bcopy from it.
	 */
	m->m_len = 2000;

	len = dn_tx_copy(&sc, m, out);
	CHECK_EQ_INT(len, 0);
	CHECK_EQ_INT(out[0], 0xA5);
	CHECK_EQ_INT(out[1], 0x5A);

	m_freem(m);
	CHECK_EQ_INT(dn_mbuf_live(), 0);
}

static void
test_tx_no_mbuf(void)
{
	rx_reset();
	CHECK_EQ_INT(dn_tx_copy(&sc, NULL, out), 0);
	CHECK_EQ_INT(dn_mbuf_live(), 0);
}

/* ------------------------------------------------------------------ */
/* RX-side copying and validation                                      */
/* ------------------------------------------------------------------ */

static void
test_rx_valid(void)
{
	struct mbuf *m;
	unsigned char expect[1514];
	int n;

	rx_reset();
	fill_pattern(arena + DN_RB_OFFSET, 1518);
	rx_set(0, RCR_PRX, 1518,
	    sc.desc_base_phys + DN_RB_OFFSET);

	m = dn_rx_copy(&sc);
	CHECK(m != NULL);
	if (m == NULL)
		return;

	n = flatten(m, out, (int)sizeof(out));
	CHECK_EQ_INT(n, 1514);
	bcopy(arena + DN_RB_OFFSET, expect, sizeof(expect));
	CHECK_EQ_MEM(out, expect, sizeof(expect));

	/* Header mbuf plus ceil(1500 / MLEN) payload mbufs. */
	CHECK_EQ_INT(dn_mbuf_live(), 1 + ((1514 - 14 + MLEN - 1) / MLEN));

	m_freem(m);
	CHECK_EQ_INT(dn_mbuf_live(), 0);
}

static void
test_rx_min_valid(void)
{
	struct mbuf *m;
	unsigned char expect[14];
	int n;

	rx_reset();
	fill_pattern(arena + DN_RB_OFFSET, 18);
	rx_set(0, RCR_PRX, 18, sc.desc_base_phys + DN_RB_OFFSET);

	m = dn_rx_copy(&sc);
	CHECK(m != NULL);
	if (m == NULL)
		return;

	n = flatten(m, out, (int)sizeof(out));
	CHECK_EQ_INT(n, 14);
	bcopy(arena + DN_RB_OFFSET, expect, sizeof(expect));
	CHECK_EQ_MEM(out, expect, sizeof(expect));
	CHECK_EQ_INT(dn_mbuf_live(), 1);

	m_freem(m);
	CHECK_EQ_INT(dn_mbuf_live(), 0);
}

static void
test_rx_too_short(void)
{
	struct mbuf *m;

	rx_reset();
	fill_pattern(arena + DN_RB_OFFSET, 17);
	rx_set(0, RCR_PRX, 17, sc.desc_base_phys + DN_RB_OFFSET);

	m = dn_rx_copy(&sc);
	CHECK(m == NULL);
	CHECK_EQ_INT(dn_mbuf_live(), 0);
}

static void
test_rx_too_long(void)
{
	struct mbuf *m;

	rx_reset();
	fill_pattern(arena + DN_RB_OFFSET, 1523);
	rx_set(0, RCR_PRX, 1523, sc.desc_base_phys + DN_RB_OFFSET);

	m = dn_rx_copy(&sc);
	CHECK(m == NULL);
	CHECK_EQ_INT(dn_mbuf_live(), 0);
}

static void
test_rx_no_prx(void)
{
	struct mbuf *m;

	rx_reset();
	fill_pattern(arena + DN_RB_OFFSET, 100);
	rx_set(0, 0, 100, sc.desc_base_phys + DN_RB_OFFSET);

	m = dn_rx_copy(&sc);
	CHECK(m == NULL);
	CHECK_EQ_INT(dn_mbuf_live(), 0);
}

static void
test_rx_ptr_before(void)
{
	struct mbuf *m;

	rx_reset();
	fill_pattern(arena + DN_RB_OFFSET, 100);
	rx_set(0, RCR_PRX, 100, sc.desc_base_phys - 1);

	m = dn_rx_copy(&sc);
	CHECK(m == NULL);
	CHECK_EQ_INT(dn_mbuf_live(), 0);
}

static void
test_rx_ptr_at_end(void)
{
	struct mbuf *m;

	rx_reset();
	rx_set(0, RCR_PRX, 100, sc.desc_base_phys + DN_DESC_SIZE);

	m = dn_rx_copy(&sc);
	CHECK(m == NULL);
	CHECK_EQ_INT(dn_mbuf_live(), 0);
}

static void
test_rx_ptr_exact_end(void)
{
	struct mbuf *m;
	unsigned char expect[14];
	int n;
	unsigned int pkt_phys;

	rx_reset();
	pkt_phys = sc.desc_base_phys + DN_DESC_SIZE - 18;
	fill_pattern(arena + DN_DESC_SIZE - 18, 18);
	rx_set(0, RCR_PRX, 18, pkt_phys);

	m = dn_rx_copy(&sc);
	CHECK(m != NULL);
	if (m == NULL)
		return;

	n = flatten(m, out, (int)sizeof(out));
	CHECK_EQ_INT(n, 14);
	bcopy(arena + DN_DESC_SIZE - 18, expect, sizeof(expect));
	CHECK_EQ_MEM(out, expect, sizeof(expect));

	m_freem(m);
	CHECK_EQ_INT(dn_mbuf_live(), 0);
}

static void
test_rx_multi_mbuf(void)
{
	struct mbuf *m;
	unsigned char expect[614];
	int n;

	rx_reset();
	fill_pattern(arena + DN_RB_OFFSET, 618);
	rx_set(0, RCR_PRX, 618, sc.desc_base_phys + DN_RB_OFFSET);

	m = dn_rx_copy(&sc);
	CHECK(m != NULL);
	if (m == NULL)
		return;

	n = flatten(m, out, (int)sizeof(out));
	CHECK_EQ_INT(n, 614);
	bcopy(arena + DN_RB_OFFSET, expect, sizeof(expect));
	CHECK_EQ_MEM(out, expect, sizeof(expect));

	/* Header + ceil(600 / MLEN) payload mbufs. */
	CHECK_EQ_INT(dn_mbuf_live(), 1 + ((600 + MLEN - 1) / MLEN));

	m_freem(m);
	CHECK_EQ_INT(dn_mbuf_live(), 0);
}

static void
test_rx_alloc_fail_top(void)
{
	struct mbuf *m;

	rx_reset();
	fill_pattern(arena + DN_RB_OFFSET, 100);
	rx_set(0, RCR_PRX, 100, sc.desc_base_phys + DN_RB_OFFSET);

	dn_mbuf_fail_after(0);
	m = dn_rx_copy(&sc);
	CHECK(m == NULL);
	CHECK_EQ_INT(dn_mbuf_live(), 0);
	CHECK_EQ_INT(dn_mbuf_failures(), 1);
}

static void
test_rx_alloc_fail_mid(void)
{
	struct mbuf *m;

	rx_reset();
	fill_pattern(arena + DN_RB_OFFSET, 618);
	rx_set(0, RCR_PRX, 618, sc.desc_base_phys + DN_RB_OFFSET);

	/* Header and first payload succeed; second payload fails. */
	dn_mbuf_fail_after(2);
	m = dn_rx_copy(&sc);
	CHECK(m == NULL);
	CHECK_EQ_INT(dn_mbuf_live(), 0);
	CHECK_EQ_INT(dn_mbuf_failures(), 1);
}

static void
test_rx_no_sonic(void)
{
	struct mbuf *m;

	rx_reset();
	/* A wild pointer plus no register base must not read registers. */
	sc.sonic = NULL;
	fill_pattern(arena + DN_RB_OFFSET, 100);
	rx_set(0, RCR_PRX, 100, sc.desc_base_phys + DN_DESC_SIZE);

	m = dn_rx_copy(&sc);
	CHECK(m == NULL);
	CHECK_EQ_INT(dn_mbuf_live(), 0);
}

int
main(void)
{
	dn_test_reset();

	test_tx_single();
	test_tx_chain();
	test_tx_empty_mbuf();
	test_tx_truncate();
	test_tx_oversize_first();
	test_tx_no_mbuf();

	test_rx_valid();
	test_rx_min_valid();
	test_rx_too_short();
	test_rx_too_long();
	test_rx_no_prx();
	test_rx_ptr_before();
	test_rx_ptr_at_end();
	test_rx_ptr_exact_end();
	test_rx_multi_mbuf();
	test_rx_alloc_fail_top();
	test_rx_alloc_fail_mid();
	test_rx_no_sonic();

	return dn_test_summary("L1 mbuf copy");
}
