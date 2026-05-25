# Makefile for wordlog kernel module
#
# Build against the running kernel (default) or a specific release:
#   make KDIR=/lib/modules/<version>/build
#
# Targets:
#   make          – build the module
#   make clean    – remove build artefacts

KDIR ?= /lib/modules/$(shell uname -r)/build
PWD  := $(shell pwd)

# Object to compile
obj-m += wordlog.o

.PHONY: all clean

all:
	$(MAKE) -C $(KDIR) M=$(PWD) modules

clean:
	$(MAKE) -C $(KDIR) M=$(PWD) clean
