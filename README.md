<!-- ![FunKey-OS Build](https://github.com/FunKey-Project/FunKey-OS/workflows/FunKey-OS%20Build/badge.svg) -->
# FunKey-OS

On the T113 MIPI branch, [FunKey Workbench](FunKey/package/workbench/README.md)
provides CAN and serial monitors, GPIO and I2C inspection, saved captures
and display diagnostics. Use [Utilities → Web browser](FunKey/package/workbench/README.md#web-browser)
to browse with touch input. Select **Games** to browse ROMs, choose emulators
or return to the original launcher. A [Windows simulator](FunKey/package/workbench/README.md#windows-simulator)
lets you try the same controls with sample data.
The [Startup guide](FunKey/package/workbench/README.md) covers verified save
backups and restoration, battery warnings, controller profiles, Bluetooth
trust and reconnection, and the CAN and serial analysis tools.

## Wi-Fi and Bluetooth on the T113 MIPI board

The FunKey image starts the XR829 radios at boot. Wi-Fi uses SDIO1 and
`wlan0`. Bluetooth uses UART1 (`ttyS1`) and the Xradio firmware loader.
BlueZ powers on the controller when it appears. Pairing stays manual.
Open **Settings → Bluetooth → Scan** and choose **Pair and connect** on
the peripheral. Startup supports [PINs, passkeys and code confirmation](FunKey/package/workbench/README.md#handheld-controls).
The `/mnt/usbnet` file is optional and enables USB networking and SSH
on the USB address. Neither radio needs this file.

### Save a Wi-Fi network

The factory profile has no networks. On the handheld, run `rw` if the
root filesystem is read-only. Edit `/etc/wpa_supplicant.conf` with
`nano`, keep the existing control socket settings, and append a WPA2
profile with your own network name and password.

```ini
network={
    ssid="YOUR_NETWORK"
    psk="YOUR_PASSWORD"
}
```

Keep this file private (mode `0600`). If you used `rw`, run `ro` after
saving. Run `wpa_cli -i wlan0 reconfigure` to connect immediately.
Future boots use the saved profile and request an address with DHCP.
Replacing the root filesystem also replaces this profile.

If the RTC has reset, the system starts with May 10, 2024 as an offline
fallback. A Wi-Fi lease starts a background clock sync with Google Public
NTP (`time.google.com`). The client retries twice if needed and tries again
on lease renewal or reconnection. Check the system time with `date -u`
and look for `t113boy-time` in the system log.

### Check the radios

On the handheld, look for `wpa_state=COMPLETED` and an IPv4 address
after configuring a network. With no saved networks, the supplicant
can still answer `PONG`. Bluetooth should report `Powered: yes`.

```sh
wpa_cli -i wlan0 ping
wpa_cli -i wlan0 status
ip -4 addr show dev wlan0
bluetoothctl show
```

If a radio is absent, check `rfkill list`, `dmesg | grep -Ei 'xradio|xr829|btlpm|firmware'`
and the files in `/lib/firmware`. To retry Bluetooth attachment, run
`/etc/init.d/S40bluetooth restart`. If Wi-Fi hardware appears late,
run `/etc/init.d/S40network restart` followed by `/etc/init.d/S41dhcpcd restart`.
Run these from the local console since restarting networking interrupts USB SSH.

Developers can run `sh FunKey/board/funkey/tests/radios.sh` from the
repository root to exercise boot and shutdown with simulated hardware.

## Intro
This repository contains all the sources required to build FunKey-OS, the Open-Source firmware at the heart of the [FunKey S retro-gaming console](https://www.funkey-project.com/).

As the FunKey-S console is based on a sophisticated [Allwinner V3s ARM Cortex-A7 1.2GHz CPU](http://www.allwinnertech.com/index.php?c=product&a=index&id=38), an Operating System is mandatory in order to access all the hardware resources without re-inventing the wheel.

FunKey-OS is based on Linux, and is built from scratch using the [buildroot](http://nightly.buildroot.org/) tool that simplifies and automates the process of building a complete Linux system for an embedded system like this.

Technically, Funkey-OS is a [buildroot (v2) based external tree](https://buildroot.org/downloads/manual/manual.html#outside-br-custom) for building the bootloader, the Linux kernel and user utilities, as well as the optimized retro-game launcher and console emulators.

## Build host requirements
Even if the resulting disk image and firmware update files are relatively small (202 MB and 55MB, respectively), the size of the corresponding sources and the compilation by-products tend to be rather large, such that an available disk space of at least 12GB is required during the build.

And even if the resulting FunKey-OS boots in less than 5s, it still requires a considerable amount of time to compile: please account for 1 1/2 hour on a modern multi-core CPU with SSD drives and a decent Internet bandwidth.

As the target CPU is probably different from the one running on your build host machine, a process known as [_cross-compilation_](https://en.wikipedia.org/wiki/Cross_compiler) is required for the build, and as the target system will eventually be Linux, this is much better handled on hosts running a Linux-based operating system too.

As a matter of fact, the FunKey-OS is meant to be built on a native Ubuntu or Debian Linux host machine (Ubuntu 20.04 LTS in our case, but this should also work with other versions, too). And with only a few changes to the prerequisites, it can certainly be adapted to build on other common Linux distros.

However, if your development machine does not match this setup, there are still several available solutions:
 -  use a lightweight container system such as [Docker](https://www.docker.com/) and run an Ubuntu or Debian Linux container in it
 - use a VM (Virtual Machine) , such as provided by [VirtualBox](https://www.virtualbox.org/) and run an Ubuntu or Debian Linux in it
 - for Windows 10 users, use the [WSL2](https://docs.microsoft.com/en-us/windows/wsl/install-win10) (Windows System for Linux 2) subsystem and run an Ubuntu Linux distro in it

In order to install one of these virtualized environments on your machine, please refer to the corresponding documentation.

## Build on a Physical/Virtual Machine

### Prerequisites
While Buildroot itself will build most host packages it needs for the compilation, some standard Linux utilities are expected to be already installed on the host system. If not already present, you will need to install the following packages beforehand:
 - bash
 - bc
 - binutils
 - build-essential
 - bzip2
 - ca-certificates
 - cpio
 - cvs
 - expect
 - file
 - g++
 - gcc
 - git
 - gzip
 - liblscp-dev
 - libncurses5-dev
 - locales
 - make
 - mercurial
 - openssh-client
 - patch
 - perl
 - procps
 - python
 - python-dev
 - python3
 - python3-dev
 - python3-distutils
 - python3-setuptools
 - rsync
 - rsync
 - sed
 - subversion
 - sudo
 - tar
 - unzip
 - wget
 - which
 - xxd

On Ubuntu/Debian Linux, this is achieved by running the following command:
```bash
$ sudo apt install bash bc binutils build-essential bzip2 ca-certificates cpio cvs expect file g++ gcc git gzip liblscp-dev libncurses5-dev locales make mercurial openssh-client patch perl procps python python-dev python3 python3-dev python3-distutils python3-setuptools rsync rsync sed subversion sudo tar unzip wget which xxd
```

### How to get the sources
When using either physical or virtual Linux machines, you must clone the FunKey OS repository from Github (here we place it into a `FunKey-OS` directory):

```bash
$ git clone https://github.com/FunKey-Project/FunKey-OS.git FunKey-OS
```

Then enter into the created directory:

```bash
$ cd FunKey-OS
```

### Build the disk image & firmware update files
You may now build your FunKey with:

```bash
$ make sdk all
```
This may take a while (~1h30), so consider getting yourself a cup, a glass or a bottle of your favorite beverage ;-)

<ins>Note</ins>: you will need to have access to the network, since buildroot will download the package sources.

### Result of the build
After building, you should obtain the SD Card image `FunKey-sdcard-X.Y.Z.img` and the firmware update file `FunKey-rootfs-X.Y.fwu` in the `images` directory.

## Build in a container

### Prerequisites
When using a Docker container, all the prerequisites are automatically installed.

### How to get the sources
When using a Docker container, you must first create a new directory (here we create a `FunKey-OS` directory) and get the FunKey-OS [Dockerfile](https://github.com/FunKey-Project/FunKey-OS/blob/master/docker/Dockerfile):
```bash
$ mkdir FunKey-OS
$ cd FunKey-OS
$ wget https://raw.githubusercontent.com/FunKey-Project/FunKey-OS/master/docker/Dockerfile -o Dockerfile
```

You must then build the docker image (don't forget the final dot!):
```bash
$ docker build -t funkeyproject/funkey-os .
```

### Build the disk image & firmware update files
You may now build your FunKey with:
```bash
$ docker run --name funkey-os funkeyproject/funkey-os
```

Or alternatively, you can run it in the background with:
```bash
$ docker run -d --name funkey-os funkeyproject/funkey-os
```

If you launch it in the background, you can still follow what is going on with either:
```bash
$ docker top funkey-os
```
Or:
```bash
$ docker logs funkey-os
```

This may take a while (~1h30), so consider getting yourself a cup, a glass or a bottle of your favorite beverage ;-)

<ins>Note</ins>: you will need to have access to the network, since buildroot will download the package sources.

### Result of the build
After building, you can copy the SD Card image `sdcard.img` and the firmware update file `FunKey-rootfs-X.Y.fwu` from the container into the host current directory:
```bash
$ mkdir images
$ docker cp funkey-os:/home/funkey/FunKey-OS/images/FunKey-sdcard-X.Y.Z.img images/
$ docker cp funkey-os:/home/funkey/FunKey-OS/images/FunKey-rootfs-X.Y.Z.fwu images/
```

## How to write to the SD card
You can copy the bootable `images/sdcard.img` onto an SD card using "dd":

```bash
$ sudo dd if=images/FunKey-sdcard-X.Y.Z.img of=/dev/sdX
```
<ins>Warning</ins>: Please make sure that */dev/sdX* device corresponds to your SD Card, otherwise you may wipe out one of your hard drive partitions!

Alternatively, you can use the Balena-Etcher graphical tool to burn the image
to the SD card safely and on any platform:

https://www.balena.io/etcher/

Once the SD card is burnt, insert it into your FunKey S console slot, and
power it up. Your new system should come up now and start a console on
the UART0 serial port and display the retro game launcher on the graphical screen.

## How to update the FunKey S firmware
It is possible to update a FunKey-S over USB:
 - Connect the FunKey S console to your host machine using the USB cable
 - From the retro-game launcher, press the **ON/OFF** button to access the menu
 - Using the **Up/Down** keys, select the "**MOUNT USB**" screen ad press the "**A**" key twice to mount the FunKey S on your machine as an USB mass storage drive
 - Drag and drop the images/FunKey-rootfs-X.Y.fwu file into it
 - When finished, eject the USB mass storage from your host machine
 - Back on the FunKey S console, press the "**A**" key twice to eject the USB mass storage drive
 - The FunKey S console will automatically detect the firmware update file and proceed with the update before returning to the retro game launcher screen once finished
