/*
 * A/UX compatibility shim: see ../aux_compat.h.
 *
 * The host's real <sys/ioctl.h> pulls in <sys/sockio.h>, which expects a
 * complete struct ifreq and conflicts with the minimal ifnet shim.  The
 * driver only needs the SIOC* command numbers, which aux_compat.h defines.
 */
#ifndef DN_SHIM_SYS_IOCTL_H
#define DN_SHIM_SYS_IOCTL_H
#include <aux_compat.h>
#endif
