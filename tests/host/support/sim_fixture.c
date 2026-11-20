/*
 * Shared L2 fixture implementation.
 */

#include <aux_compat.h>

#include "sim_fixture.h"
#include "kernel_mock.h"
#include "mbuf_mock.h"

const unsigned char dn_fixture_mac[6] = {
	0x00, 0x80, 0xAD, 0x12, 0x34, 0x56
};

/*
 * One static arena is enough: each L2 test binary runs its cases
 * sequentially.  The simulator translates physical addresses into this
 * array by subtracting DN_FIXTURE_PHYS, so real hardware alignment is
 * irrelevant here.
 */
static unsigned char dn_fixture_arena[DN_FIXTURE_ARENA_SIZE];

void
dn_fixture_init(f, unit)
	struct dn_sim_fixture *f;
	int unit;
{
	bzero(dn_fixture_arena, sizeof(dn_fixture_arena));
	bzero(f, sizeof(*f));
	bzero(&ipintrq, sizeof(ipintrq));
	bzero(&etintrq, sizeof(etintrq));

	f->sc = &dn_softc[unit];
	bzero(f->sc, sizeof(*f->sc));

	f->arena = dn_fixture_arena;
	f->arena_phys = DN_FIXTURE_PHYS;
	f->arena_size = DN_FIXTURE_ARENA_SIZE;

	f->sc->desc_base = f->arena;
	f->sc->desc_base_phys = f->arena_phys;
	f->sc->slot = DN_FIXTURE_SLOT;
	f->sc->unit = unit;
	f->sc->base = dn_test_slot_base(DN_FIXTURE_SLOT);
	f->sc->sonic = f->sc->base + DN_SONIC_BASE;

	f->sc->dn_if.if_name = "dn";
	f->sc->dn_if.if_unit = unit;
	f->sc->dn_if.if_mtu = ETHERMTU;
	f->sc->dn_if.if_flags = IFF_UP | IFF_RUNNING |
	    IFF_BROADCAST | IFF_NOTRAILERS;
	f->sc->dn_if.if_snd.ifq_maxlen = 50;

	ipintrq.ifq_maxlen = 50;
	etintrq.ifq_maxlen = 50;

	/* Match the kernel BSS state; then map the fixture's own slot. */
	bzero(dn_units, sizeof(dn_units));
	dn_units[f->sc->slot] = unit;

	dn_mbuf_reset();
	dn_kernel_reset();
	dn_test_poll_limit = 1000000;

	sonic_sim_init(&f->sim);
	sonic_sim_set_mac(&f->sim, dn_fixture_mac);
	sonic_sim_attach(&f->sim, f->sc->slot, f->sc->base, f->sc->sonic,
	    f->arena, f->arena_phys, f->arena_size);
}

void
dn_fixture_init_card(f)
	struct dn_sim_fixture *f;
{
	dn_init_card(f->sc);
}
