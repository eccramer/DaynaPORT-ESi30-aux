/*
 * Scriptable kernel-service mock for host-side L1/L2 tests.
 *
 * The driver calls a small set of A/UX kernel services.  These globals
 * let a test script the interesting return values and inspect calls
 * without replacing the whole kernel surface in every test binary.
 *
 * All fields are reset to their defaults by dn_kernel_reset().
 */

#ifndef DN_KERNEL_MOCK_H
#define DN_KERNEL_MOCK_H

#include <aux_compat.h>

/* Results the test can script. */
extern int              dn_mock_iocheck_result;
extern char            *dn_mock_kmem_result;
extern struct ifaddr   *dn_mock_ifa_result;
extern struct rawcb    *dn_mock_rawcb_result;

/* Call counters. */
extern int dn_mock_ifattach_calls;
extern int dn_mock_arpwhohas_calls;
extern int dn_mock_arpinput_calls;
extern int dn_mock_revarpinput_calls;
extern int dn_mock_looutput_calls;
extern int dn_mock_sched_ip_calls;
extern int dn_mock_sched_et_calls;
extern int dn_mock_sched_other_calls;
extern int dn_mock_sched_last;
extern int dn_mock_splimp_calls;
extern int dn_mock_kmem_calls;
extern int dn_mock_ifa_ifwithaddr_calls;
extern int dn_mock_sotorawcb_calls;

void dn_kernel_reset(void);

#endif /* DN_KERNEL_MOCK_H */
