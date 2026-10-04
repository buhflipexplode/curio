# Simple makefile wrapper, see "make help". Mostly calls various build scripts:

# scripts/make.sh - compile curio (the multicall binary, a fork of toybox)
# scripts/install.sh - install toybox
# scripts/genconfig.sh - create/modify .config file
# scripts/test.sh - run tests against command(s)
# scripts/single.sh - build standalone command(s)
# scripts/change.sh - build all commands standalone
# mkroot/mkroot.sh - build self-contained test system bootable under qemu

export CROSS_COMPILE CFLAGS OPTIMIZE LDOPTIMIZE CC HOSTCC V STRIP ASAN

all: curio

export KCONFIG_CONFIG ?= .config

curio generated/unstripped/curio: $(KCONFIG_CONFIG) *.[ch] lib/*.[ch] toys/*/*.c scripts/*.sh
	scripts/make.sh

# curio: "make toybox" still works, for upstream scripts (mkroot, docs).
toybox: curio

.PHONY: toybox clean distclean baseline bloatcheck install install_flat \
	uninstall uninstall_flat tests help change defconfig \
	list list_example list_pending root run_root \
	defconfig randconfig allyesconfig allnoconfig silentoldconfig \
	macos_defconfig bsd_defconfig android_defconfig

.SUFFIXES: # Disable legacy behavior

-include .singlemake

$(KCONFIG_CONFIG): Config.in generated/Config.in
	@if [ -e "$(KCONFIG_CONFIG)" ]; then \
	KCONFIG_ALLCONFIG=$(KCONFIG_CONFIG) scripts/genconfig.sh -d; \
	else echo "Not configured (run '$(MAKE) defconfig')";\
	exit 1; fi

generated/Config.in: toys/*/*.c scripts/genconfig.sh scripts/kconfig.c

defconfig:
	scripts/genconfig.sh -d

randconfig:
	scripts/genconfig.sh -r

allyesconfig:
	scripts/genconfig.sh -y

allnoconfig:
	scripts/genconfig.sh -n

silentoldconfig:
	KCONFIG_ALLCONFIG=$(KCONFIG_CONFIG) scripts/genconfig.sh -d

macos_defconfig:
	KCONFIG_ALLCONFIG=scripts/macos_miniconfig scripts/genconfig.sh -n

bsd_defconfig:
	KCONFIG_ALLCONFIG=scripts/bsd_miniconfig scripts/genconfig.sh -n

android_defconfig:
	KCONFIG_ALLCONFIG=scripts/android_miniconfig scripts/genconfig.sh -n

# Development targets
baseline: generated/unstripped/curio
	@cp generated/unstripped/curio generated/unstripped/curio_old

bloatcheck: generated/unstripped/curio_old generated/unstripped/curio
	@scripts/probes/bloatcheck generated/unstripped/curio_old generated/unstripped/curio

install_flat: curio
	scripts/install.sh --symlink --force

install_airlock: curio
	scripts/install.sh --symlink --force --airlock

install: curio
	scripts/install.sh --long --symlink --force

uninstall_flat:
	scripts/install.sh --uninstall

uninstall:
	scripts/install.sh --long --uninstall

change:
	scripts/change.sh

root_clean:
	@rm -rf root
	@echo root cleaned

clean::
	@chmod -fR 700 generated 2>/dev/null || true
	@rm -rf curio toybox generated change install .singleconfig*
	@rm -rf prereq prereq.mini toybox-prereq
	@echo cleaned

# If singlemake was in generated/ "make clean; make test_ls" wouldn't work.
distclean: clean root_clean
	@rm -f curio* toybox* .config* .singlemake
	@echo removed .config

tests: ASAN=1
tests: curio
	scripts/test.sh

root:
	mkroot/mkroot.sh $(MAKEFLAGS)

run_root:
	root/"$${CROSS:-host}"/run-qemu.sh

help::
	@cat scripts/help.txt
