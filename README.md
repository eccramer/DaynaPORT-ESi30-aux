# DaynaPORT E/Si30 AUX 3.0 Driver

This repository contains a working driver for the DaynaPORT E/Si30 10base-T PDS ethernet card for Macintosh SE/30 and IIsi based on the National Semiconductor DP83934 SONIC-T twisted-pair network interface controller.

## Build and Installation

This driver requires GNU gcc 2.7.2 (available [here](https://archive.org/download/25_12_2009_jagubox/jagubox.tar/jagubox%2FGNU_stuff%2Fgcc-2.7.2.bin.tar.gz) in the Jagubox FTP archive on Archive.org) to build. Make assumes that it is installed in `/usr/local/Gnu/gcc` which is where the install script in the above linked archive put it on my machine.

To build and install the driver, copy the contents of the repository onto your Macintosh and run:

```
make clean
su
make install
newunix dn
make autoconfig
reboot
```

`make install` builds the driver, and drops the driver binary `dn` into `/etc/install.d/boot.d/`. It will also copy the `conf/master` to `/etc/install.d/master.d/dn` and `conf/startup` to `/etc/install.d/startup.d/dn` where autoconfiguration can find them. 

`make autoconfig` runs `/etc/autoconfig` which detects the new driver in `/etc/install.d/boot.d`, links it into the kernel (using `/etc/newconfig`) and installs the newly compiled kernel to `/unix` where A/UX will boot it on the next reboot.

## Uninstallation

From the repo directory, run:

```
make unconf
```

This will remove the scripts and driver, and re-run autoconfig to recompile the kernel. With the scripts and driver removed from `/etc/install.d` the NIC will not be detected by autoconfig, and the driver won't be linked.

## AI Use Disclosure and Author's Methodology

OpenCode's big-pickle model was used extensively in the reverse engineering of the card, creating tools for RE and debugging the driver, and the writing of the driver code. This README.md was written entirely by me with no use of LLMs.

I set out on this project originally to learn how to better use LLMs for coding and reverse engineering. I am a professional software engineer with 13+ years of experience but I've never really had an opportunity in my job to take part in reverse-engineering hardware or writing device drivers. I figured that this is an opportunity for me to learn some things about RE, device drivers, effectively using LLMs for coding, and to determine for myself if "AI" is useful as a learning tool instead of just "insert prompt, receive driver". 

I have a lot of personal reservations about "Generative AI" and Large Language Models, especially their environmental impact and the way that they're marketed as being able to replace workers. I take moral issue with the way that Frontier AI labs are profiting off the work of others without compensating them. I also know how ridiculously subsidized these models are right now, and I was skeptical that they provide a real return-on-investment if they were provided at their true cost. I feel strongly that LLMs are not useful for creating art, and I think that it's rude to use them for communicating with other humans.

Now that I'm on the other side of this project, I definitely feel like I have a better understanding of using LLMs and their capabilities, especially when applied to reverse-engineering (retro)hardware. I remain skeptical of their ROI at their true cost. But I do see now that these statistical models can be extremely useful when operated by a skilled engineer. The environment impact and appropriation of others work are still issues that give me pause in using these tools.

## References

[rhalkyard/SEthernet-AUX](https://github.com/rhalkyard/SEthernet-AUX) AUX driver for modern SE/30 Ethernet card.

[DP83934CVUL-20/25 MHz SONIC-T Datasheet](https://archive.org/details/dp-83934)

[NatSemi AN-0691](https://archive.org/details/an-0691) 32-Bit Bus Master Ethernet Interface for SE/30 Datasheet

[NatSemi AN-0746](https://archive.org/details/an-0746) Software Driver
Programmer’s Guide for the DP83932 SONIC

[Apple APDA M8037/B Building A/UX Device Drivers (draft)](https://archive.org/details/bitsavers_applemacaueviceDriversdraft19880221_22366951)

[natsemi/macsonic.c](https://github.com/intel/prd/blob/master/drivers/net/ethernet/natsemi/macsonic.c) Linux driver source code for various National Semiconductor SONIC based NICs.

[neozeed A/UX 2.0 ae6 driver](https://github.com/neozeed/aux2/blob/main/io/if_ae6.c) source for the Apple Etherelink driver included with A/UX 2.0 and later.


