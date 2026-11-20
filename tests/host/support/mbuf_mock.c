/*
 * Bounded mbuf allocator for host-side tests.
 *
 * The real A/UX mbuf allocator is a kernel service.  Here we model only
 * the operations if_dn.c uses: m_get(), m_freem(), m_copy() and
 * m_pullup().  The pool is deliberately small and deterministic.
 */

#include <aux_compat.h>
#include <mbuf_mock.h>

#define DN_MOCK_MBUFS 256

static struct mbuf dn_pool[DN_MOCK_MBUFS];
static unsigned char dn_allocated[DN_MOCK_MBUFS];
static struct mbuf *dn_free_list;
static int dn_live_count;
static int dn_peak_count;
static int dn_failure_count;
static int dn_fail_after_count = -1;

static int
dn_mbuf_index(struct mbuf *m)
{
	int i;

	if (m < &dn_pool[0] || m > &dn_pool[DN_MOCK_MBUFS - 1])
		return -1;
	i = (int)(m - &dn_pool[0]);
	if (&dn_pool[i] != m)
		return -1;
	return i;
}

static void
dn_mbuf_prepare(struct mbuf *m)
{
	m->m_next = NULL;
	m->m_act = NULL;
	m->m_off = 0;
	m->m_len = 0;
	m->m_type = MT_DATA;
}

void
dn_mbuf_reset(void)
{
	int i;

	for (i = 0; i < DN_MOCK_MBUFS; i++) {
		dn_allocated[i] = 0;
		dn_mbuf_prepare(&dn_pool[i]);
		dn_pool[i].m_next = (i + 1 < DN_MOCK_MBUFS) ?
			&dn_pool[i + 1] : NULL;
	}
	dn_free_list = &dn_pool[0];
	dn_live_count = 0;
	dn_peak_count = 0;
	dn_failure_count = 0;
	dn_fail_after_count = -1;
}

int
dn_mbuf_live(void)
{
	return dn_live_count;
}

int
dn_mbuf_peak(void)
{
	return dn_peak_count;
}

int
dn_mbuf_failures(void)
{
	return dn_failure_count;
}

void
dn_mbuf_fail_after(int successes)
{
	dn_fail_after_count = successes;
}

static struct mbuf *
dn_mbuf_get(int how)
{
	struct mbuf *m;
	int index;

	(void)how;

	if (dn_fail_after_count >= 0) {
		if (dn_fail_after_count == 0) {
			dn_failure_count++;
			return NULL;
		}
		dn_fail_after_count--;
	}

	if (dn_free_list == NULL) {
		dn_failure_count++;
		return NULL;
	}

	m = dn_free_list;
	dn_free_list = m->m_next;
	index = dn_mbuf_index(m);
	dn_allocated[index] = 1;
	dn_mbuf_prepare(m);

	dn_live_count++;
	if (dn_live_count > dn_peak_count)
		dn_peak_count = dn_live_count;

	return m;
}

static void
dn_mbuf_put(struct mbuf *m)
{
	int index;

	index = dn_mbuf_index(m);
	if (index < 0)
		return;
	if (!dn_allocated[index])
		return;

	dn_allocated[index] = 0;
	dn_live_count--;
	m->m_next = dn_free_list;
	m->m_len = 0;
	dn_free_list = m;
}

struct mbuf *
dn_mbuf_alloc(void)
{
	return dn_mbuf_get(M_DONTWAIT);
}

void
dn_mbuf_free(struct mbuf *m)
{
	m_freem(m);
}

struct mbuf *
m_get(int how, int type)
{
	struct mbuf *m;

	m = dn_mbuf_get(how);
	if (m != NULL)
		m->m_type = (short)type;
	return m;
}

void
m_freem(struct mbuf *m)
{
	struct mbuf *next;

	while (m != NULL) {
		next = m->m_next;
		dn_mbuf_put(m);
		m = next;
	}
}

struct mbuf *
m_copy(struct mbuf *m, int off, int len)
{
	struct mbuf *top = NULL;
	struct mbuf *cur = NULL;
	struct mbuf *n;
	int skip = off;
	int remain = len;
	int total;

	if (m == NULL || len == 0)
		return NULL;

	if (len == M_COPYALL) {
		total = 0;
		while (m != NULL) {
			total += m->m_len;
			m = m->m_next;
		}
		remain = total - off;
		if (remain <= 0)
			return NULL;
	}

	while (skip > 0 && m != NULL) {
		if (skip >= m->m_len) {
			skip -= m->m_len;
			m = m->m_next;
		} else {
			break;
		}
	}

	while (remain > 0 && m != NULL) {
		int avail = m->m_len - skip;
		int chunk;

		if (avail <= 0) {
			m = m->m_next;
			skip = 0;
			continue;
		}

		chunk = avail;
		if (chunk > remain)
			chunk = remain;
		if (chunk > MLEN)
			chunk = MLEN;

		n = dn_mbuf_get(M_DONTWAIT);
		if (n == NULL) {
			m_freem(top);
			return NULL;
		}

		n->m_len = chunk;
		bcopy(mtod(m, unsigned char *) + skip, n->m_dat, chunk);

		if (cur == NULL)
			top = n;
		else
			cur->m_next = n;
		cur = n;

		skip += chunk;
		remain -= chunk;
		if (skip >= m->m_len) {
			m = m->m_next;
			skip = 0;
		}
	}

	if (remain > 0) {
		m_freem(top);
		return NULL;
	}

	return top;
}

struct mbuf *
m_pullup(struct mbuf *m, int len)
{
	struct mbuf *n;
	struct mbuf *p;
	int copied = 0;

	if (m == NULL)
		return NULL;
	if (m->m_len >= len)
		return m;

	if (len > MLEN || len < 0)
		return NULL;

	n = dn_mbuf_get(M_DONTWAIT);
	if (n == NULL)
		return NULL;

	n->m_len = len;
	p = m;
	while (p != NULL && copied < len) {
		int chunk = p->m_len;

		if (chunk > len - copied)
			chunk = len - copied;
		if (chunk > 0) {
			bcopy(mtod(p, unsigned char *), n->m_dat + copied,
			    chunk);
			copied += chunk;
		}
		p = p->m_next;
	}

	m_freem(m);
	return n;
}

/*
 * Replacements for the kernel byte-copy services.  The host libc
 * versions are macros on some systems, so aux_compat.h undefines those
 * macros before declaring these prototypes.
 */
void
bcopy(const void *src, void *dst, size_t len)
{
	const unsigned char *s = (const unsigned char *)src;
	unsigned char *d = (unsigned char *)dst;
	size_t i;

	for (i = 0; i < len; i++)
		d[i] = s[i];
}

void
bzero(void *dst, size_t len)
{
	unsigned char *d = (unsigned char *)dst;
	size_t i;

	for (i = 0; i < len; i++)
		d[i] = 0;
}
