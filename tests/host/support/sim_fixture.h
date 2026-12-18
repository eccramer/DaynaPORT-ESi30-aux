/*
 * Shared L2 fixture: a softc, a 64KB-aligned descriptor arena and an
 * attached SONIC simulator.  Tests do not touch real hardware.
 */

#ifndef DN_SIM_FIXTURE_H
#define DN_SIM_FIXTURE_H

#include "if_dn.h"
#include "sonic_sim.h"

#define DN_FIXTURE_PHYS   0x00010000U
#define DN_FIXTURE_SLOT   9
#define DN_FIXTURE_UNIT   0
#define DN_FIXTURE_ARENA_SIZE (DN_DESC_SIZE + 2048)

struct dn_sim_fixture {
	struct dn_softc *sc;
	struct sonic_sim sim;
	unsigned char *arena;
	unsigned int   arena_phys;
	unsigned int   arena_size;
};

/* Reset the fixture and attach a fresh simulator. */
void dn_fixture_init(struct dn_sim_fixture *f, int unit);

/* Run the production card initialisation against the simulator. */
void dn_fixture_init_card(struct dn_sim_fixture *f);

/* Fixture-provided MAC address. */
extern const unsigned char dn_fixture_mac[6];

#endif /* DN_SIM_FIXTURE_H */
