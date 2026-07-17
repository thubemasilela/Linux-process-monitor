obj-m += projectLKM.o

PWD := $(CURDIR)
KDIR := /lib/modules/$(shell uname -r)/build

all:
	$(MAKE) -C $(KDIR) M=$(PWD) modules
	gcc -Wall -o projectUserSpace projectUserSpace.c
	gcc -Wall -o pollSpace pollSpace.c

clean:
	$(MAKE) -C $(KDIR) M=$(PWD) clean
	rm -f projectUserSpace pollSpace

load:
	sudo insmod projectLKM.ko

unload:
	sudo rmmod projectLKM

out:
	sudo dmesg | tail -5

