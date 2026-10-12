###############################################################################
# Makefile for DaynaPORT E/Si30 A/UX driver.
#
# Derived from the A/UX Driver Developer Kit sample Makefile and from
# Richard Halkyard's SEthernet-AUX Makefile.
#
# Targets:
#   all       - Compile the driver object.
#   install   - Install driver and config files into /.
#   conf      - Install and configure the driver into the kernel.
#   unconf    - Uninstall and deconfigure the driver.
#   clean     - Remove object files.
#   clobber   - Remove all generated files.
###############################################################################

VERSION= 	1.0.2

OBJS=		if_dn.o

SHELL=		/bin/sh
VPATH=		conf

MODULE_NAME=	dn

#
# Board ID and version for Slot Manager / autoconfig.
#
# The default board ID of 0x0000 means "probe-only detection".
# If you know the declaration ROM board ID for your DaynaPORT E/Si30 card,
# set it here.  Common values reported by users include 0x259C (9635).
# To determine your card's board ID, run TattleTech or inspect the
# declaration ROM at slot_base + 0xFFFFFC under A/UX.
#
BOARD_ID=	890
BOARD_VERNUM=	0000

EXTRA_CFLAGS=	-DAPPLETALK -DVERSION="\"$(VERSION)\""

INC=		/usr/include
INCDIRS=	-I. -I$(INC)

LDFLAGS=	-N -r
LDSCRIPT=	/usr/lib/unshared.ld

DEFINES=	-DKERNEL -Uvax -Usun -Dm68k -Dmc68020 -Dmc68881 -DINET \
		-DETHERLINK -DSTREAMS -UQUOTA -DPAGING -DNFS -DBSD=43 \
		-DAUTOCONFIG -DSCREEN -DSLOTS -DPASS_MAJOR -DPOSIX -DSIG43 \
		$(EXTRA_CFLAGS)

# GCC 2.7.2 - note: the native cc flags (-A 2, -Zn, -F) are NOT
# understood by GCC.  Drivers are normally not compiled with -O; -m68030
# targets the SE/30 CPU.
CFLAGS=		-O -m68030 $(DEFINES) $(INCDIRS)

AR=		/bin/ar
AS=		/bin/as
AUTOCONFIG=	/etc/autoconfig
CC=		/usr/local/Gnu/gcc
CPP=		/usr/local/Gnu/lib/gcc-lib/m68k-aux/2.7.2/cpp
KCONFIG=	/etc/kconfig
LD=		/bin/ld
MKDIR=		/bin/mkdir
MV=		/bin/mv
NEWUNIX=	/etc/newunix
NM=		/bin/nm

###############################################################################
# Targets
###############################################################################

all:		.FAKE $(MODULE_NAME).o

install:	.FAKE all \
		/etc/install.d/boot.d/$(MODULE_NAME)     \
		/etc/install.d/startup.d/$(MODULE_NAME)  \
		/etc/install.d/master.d/$(MODULE_NAME)   \
		/etc/boot.d/$(MODULE_NAME)               \
		/etc/startup.d/$(MODULE_NAME)            \
		/etc/master.d/$(MODULE_NAME)

conf:		.FAKE install install_scripts autoconfig

uninstall:	.FAKE deconf
unconf:		.FAKE uninstall_scripts autoconfig

install_scripts: .FAKE
		$(NEWUNIX) $(MODULE_NAME)

uninstall_scripts: .FAKE
		if [ -f /etc/boot.d/$(MODULE_NAME) ]; then \
		  $(NEWUNIX) no$(MODULE_NAME); \
		fi
		rm -f /etc/boot.d/$(MODULE_NAME)
		rm -f /etc/startup.d/$(MODULE_NAME)
		rm -f /etc/master.d/$(MODULE_NAME)
		rm -f /etc/install.d/boot.d/$(MODULE_NAME)
		rm -f /etc/install.d/startup.d/$(MODULE_NAME)
		rm -f /etc/install.d/master.d/$(MODULE_NAME)

autoconfig:	.FAKE
		@if [ -f "/unix" ]; then \
		  echo "\t# saving current kconfig values..."; \
		  $(KCONFIG) -a -n /unix \
		    > /tmp/$(MODULE_NAME)_driver_tmp; \
		else \
		  rm -f /tmp/$(MODULE_NAME)_driver_tmp; \
		fi

		$(AUTOCONFIG) -I -v \
		  -i /etc/config.d/newunix \
		  -o /unix \
		  -m /etc/master.d \
		  -b /etc/boot.d \
		  -S /etc/startup \
		  -s /etc/startup.d \
		  -d /etc/init.d \
		  -M /etc/master

		@if [ -f "/tmp/$(MODULE_NAME)_driver_tmp" ]; then \
		  echo "\t# restoring kconfig values..."; \
		  $(KCONFIG) -n /unix \
		  < /tmp/$(MODULE_NAME)_driver_tmp; \
		fi
		@rm -f /tmp/$(MODULE_NAME)_driver_tmp
		sync; sync; sync
		@echo
		@echo "You are now ready to shutdown and boot the new kernel."
		tput bel

clean:		.FAKE
		rm -f *.o

clobber:	.FAKE clean

lint tags:	.FAKE

$(MODULE_NAME).o: $(OBJS)
		$(LD) $(LDFLAGS) -o $(@) $(LDSCRIPT) $(OBJS)

/etc/install.d/boot.d/$(MODULE_NAME): $(MODULE_NAME).o
		cp $(?) $(@)
		chmod 0640 $(@)
		chown bin $(@)
		chgrp bin $(@)

# Commit the staged driver files into the LIVE trees that autoconfig and
# newunix actually read (/etc/boot.d, /etc/master.d, /etc/startup.d).
# Without this propagation autoconfig never sees the module and silently
# omits it from the new /unix.
/etc/boot.d/$(MODULE_NAME): /etc/install.d/boot.d/$(MODULE_NAME)
		cp $(?) $(@)
		chmod 0640 $(@)
		chown bin $(@)
		chgrp bin $(@)

/etc/startup.d/$(MODULE_NAME): /etc/install.d/startup.d/$(MODULE_NAME)
		cp $(?) $(@)
		chmod 0750 $(@)
		chown bin $(@)
		chgrp bin $(@)

/etc/master.d/$(MODULE_NAME): /etc/install.d/master.d/$(MODULE_NAME)
		cp $(?) $(@)
		chmod 0644 $(@)
		chown bin $(@)
		chgrp bin $(@)

/etc/install.d/startup.d/$(MODULE_NAME): conf/startup
		cp $(?) $(@)
		chmod 0750 $(@)
		chown bin $(@)
		chgrp bin $(@)

/etc/install.d/master.d/$(MODULE_NAME): conf/master
		sed -e "s/%BOARD_ID%/$(BOARD_ID)/" \
		    -e "s/%BOARD_VERNUM%/$(BOARD_VERNUM)/" $(?) \
		    > /tmp/$(MODULE_NAME)_driver_tmp
		cp /tmp/$(MODULE_NAME)_driver_tmp $(@)
		chmod 0644 $(@)
		chown bin $(@)
		chgrp bin $(@)
		rm -f /tmp/$(MODULE_NAME)_driver_tmp

# (dependency generation not supported under A/UX make)
