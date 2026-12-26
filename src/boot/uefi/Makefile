# Makefile for src/boot/uefi - TheTaaJBoot for UEFI: BOOTX64.EFI for
# the PC, BOOTAA64.EFI for AArch64 (`make aarch64`).
#
# A UEFI application is a Windows-style PE/COFF executable, not ELF, so
# GCC's ELF toolchain cannot produce one directly. Clang can, by
# targeting Windows: same C, PE output, and the Microsoft calling
# convention UEFI uses. lld-link (LLVM's linker in its Windows mode)
# writes the .efi file.
#
# Standalone (not part of the stage1/stage2 build), so the BIOS loader
# still builds on a machine without Clang.

ROOT_DIR ?= $(abspath ../../..)
OUT_DIR   = $(ROOT_DIR)/build/uefi
TARGET    = $(OUT_DIR)/BOOTX64.EFI

CC   = clang
LINK = lld-link

# TheTaaJ repro-1: clang stamps each COFF object with the time it was
# compiled (for incremental linking, which this loader does not use);
# without it the objects are the same bytes from build to build, as
# the loaders are (lld-link's -Brepro, below).
# -fno-ident (TheTaaJ m4-all-1): no compiler's name in the objects, as
# stage2's GCC_FLAGS since selfbuild-3 - TheTaaJ's clang says "TheTaaJ
# clang version", 8 bytes more than the host's, and loaders-build-test
# found every object 8 bytes apart once they were made again.
REPRO_CFLAGS = -mno-incremental-linker-compatible -fno-ident

CFLAGS = -target x86_64-unknown-windows \
         -std=c11 -O2 -Wall -Wextra -Werror \
         -ffreestanding -fno-stack-protector -fno-stack-check \
         -mno-red-zone -fshort-wchar $(REPRO_CFLAGS) \
         -I$(ROOT_DIR)/headers/boot

# efi_application: the subsystem the firmware checks for. No default
# libraries: there is no C library under UEFI - main.c brings its own
# memcpy/memset.
# -Brepro (TheTaaJ repro-1): the PE header's time stamp is a hash of
# the output, not the time of the link - the same sources give the same
# loader, byte for byte (two builds differed in those 4 bytes only).
LDFLAGS = -subsystem:efi_application -entry:efi_main -nodefaultlib -dll:no -Brepro

SOURCES = main.c
OBJECTS = $(SOURCES:%.c=$(OUT_DIR)/%.obj)

# The kernel's signature (TheTaaJ K107, verify.h): Monocypher checks it,
# with the public key in kernel-key.h. Both come from TheTaaJ, which
# passes MONOCYPHER (its ports/monocypher/src) and KEY_HEADER_DIR (where
# tools/kernel-sign.c wrote kernel-key.h from the build's key). There is
# no loader without them: a loader that could not check a kernel would
# boot any kernel under Secure Boot.
MONOCYPHER     ?= $(error MONOCYPHER is not set: TheTaaJ's Makefile passes it (its ports/monocypher/src))
KEY_HEADER_DIR ?= $(error KEY_HEADER_DIR is not set: TheTaaJ's Makefile passes it (where kernel-key.h is))
CRYPTO_OBJECTS = $(OUT_DIR)/monocypher.obj $(OUT_DIR)/monocypher-ed25519.obj

# The AArch64 loader: the same compiler, told another CPU. It is one
# file (aarch64.c) and needs no flags of the PC's (there is no red zone
# in the Arm calling convention to switch off). -mgeneral-regs-only: no
# floating point registers, which the firmware need not have enabled.
A64_TARGET = $(OUT_DIR)/BOOTAA64.EFI
A64_CFLAGS = -target aarch64-unknown-windows \
             -std=c11 -O2 -Wall -Wextra -Werror \
             -ffreestanding -fno-stack-protector -fno-stack-check \
             -mgeneral-regs-only -fshort-wchar $(REPRO_CFLAGS)

.PHONY: all aarch64 clean

all: $(TARGET)

aarch64: $(A64_TARGET)

A64_CRYPTO_OBJECTS = $(OUT_DIR)/aarch64-monocypher.obj $(OUT_DIR)/aarch64-monocypher-ed25519.obj

# Each object depends on this Makefile and config.mk too (TheTaaJ
# m4-all-1, as stage2's): repro-1's -mno-incremental-linker-compatible
# never reached monocypher's two objects in a tree built before it,
# and they kept their build's time at offset 4 (loaders-build-test).
UEFI_RULES = Makefile $(ROOT_DIR)/config.mk

$(OUT_DIR)/aarch64.obj: aarch64.c efi.h common.h verify.h menu.h lineedit.h crashvar.h crashrec.h runtime.h $(KEY_HEADER_DIR)/kernel-key.h $(ROOT_DIR)/headers/boot/taajboot.h $(ROOT_DIR)/headers/boot/bootdisk.h $(ROOT_DIR)/headers/boot/masktoken.h $(UEFI_RULES)
	@mkdir -p $(OUT_DIR)
	$(CC) $(A64_CFLAGS) -I$(ROOT_DIR)/headers/boot -I$(MONOCYPHER) -I$(MONOCYPHER)/optional -I$(KEY_HEADER_DIR) -c $< -o $@

$(OUT_DIR)/aarch64-monocypher.obj: $(MONOCYPHER)/monocypher.c $(MONOCYPHER)/monocypher.h $(UEFI_RULES)
	@mkdir -p $(OUT_DIR)
	$(CC) $(A64_CFLAGS) -Wno-error -I$(MONOCYPHER) -c $< -o $@

$(OUT_DIR)/aarch64-monocypher-ed25519.obj: $(MONOCYPHER)/optional/monocypher-ed25519.c $(MONOCYPHER)/optional/monocypher-ed25519.h $(UEFI_RULES)
	@mkdir -p $(OUT_DIR)
	$(CC) $(A64_CFLAGS) -Wno-error -I$(MONOCYPHER) -I$(MONOCYPHER)/optional -c $< -o $@

$(A64_TARGET): $(OUT_DIR)/aarch64.obj $(A64_CRYPTO_OBJECTS)
	$(LINK) $(LDFLAGS) -out:$@ $(OUT_DIR)/aarch64.obj $(A64_CRYPTO_OBJECTS)

$(OUT_DIR)/%.obj: %.c efi.h common.h elf64.h relocate.h verify.h menu.h lineedit.h la57.h crashvar.h crashrec.h runtime.h $(KEY_HEADER_DIR)/kernel-key.h $(ROOT_DIR)/headers/boot/taajboot.h $(ROOT_DIR)/headers/boot/bootdisk.h $(ROOT_DIR)/headers/boot/masktoken.h $(UEFI_RULES)
	@mkdir -p $(OUT_DIR)
	$(CC) $(CFLAGS) -I$(MONOCYPHER) -I$(MONOCYPHER)/optional -I$(KEY_HEADER_DIR) -c $< -o $@

# Monocypher as it is: its own warnings are its authors', not -Werror's.
$(OUT_DIR)/monocypher.obj: $(MONOCYPHER)/monocypher.c $(MONOCYPHER)/monocypher.h $(UEFI_RULES)
	@mkdir -p $(OUT_DIR)
	$(CC) $(CFLAGS) -Wno-error -I$(MONOCYPHER) -c $< -o $@

$(OUT_DIR)/monocypher-ed25519.obj: $(MONOCYPHER)/optional/monocypher-ed25519.c $(MONOCYPHER)/optional/monocypher-ed25519.h $(UEFI_RULES)
	@mkdir -p $(OUT_DIR)
	$(CC) $(CFLAGS) -Wno-error -I$(MONOCYPHER) -I$(MONOCYPHER)/optional -c $< -o $@

$(TARGET): $(OBJECTS) $(CRYPTO_OBJECTS)
	$(LINK) $(LDFLAGS) -out:$@ $(OBJECTS) $(CRYPTO_OBJECTS)

clean:
	rm -rf $(OUT_DIR)
