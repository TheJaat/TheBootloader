# Host tests for stage 2's C code (K129): the ISO 9660 reader, the ELF
# loader, the long-mode page tables and boot info, the boot menu's rules
# (headers/boot/bootmenu.h, K133) - and three of the UEFI loader's
# headers, pure C: the crash record (K224), the kernel's relocations
# (K135), the boot menu's line editor (menu-edit-1) and its memory kinds
# (memkind.h, platform-dev-1).
#
#   make -C tests                       build and run
#   make -C tests ISO=... KERNEL=...    with a real ISO and kernel too
#
# Built with stage 2's own compiler and flags, from stage 2's own files:
# the code tested is the code that boots (harness.h says how a 32-bit
# freestanding program runs it at stage 2's addresses on Linux).

ROOT_DIR ?= $(abspath ..)
include $(ROOT_DIR)/config.mk
# config.mk finds the cross compiler relative to where make runs - right
# from bootloader/, not from here: from ROOT_DIR instead.
export PATH := $(abspath $(ROOT_DIR)/../toolchain/i686)/bin:$(PATH)

BUILD = $(ROOT_DIR)/build/tests
STAGE2 = $(ROOT_DIR)/src/boot/stage2
INCLUDES = -I $(ROOT_DIR)/$(BOOT_STAGE2_C_INCLUDE) -I $(ROOT_DIR)/$(BOOT_STAGE2_C_STD_INCLUDE) -I $(ROOT_DIR)/$(HEADERS)

# Stage 2's files exactly as stage 2 compiles them (its Makefile's flags).
UNDER_TEST = ISO9660FS mem elf bios_disk
# The tests themselves: warnings on, and the same target and freedom.
TEST_FLAGS = $(GCC_FLAGS) -Wall -Wno-pointer-sign -Wno-discarded-qualifiers -O1 -g

OBJ = $(addprefix $(BUILD)/,$(addsuffix .o,$(UNDER_TEST))) \
      $(BUILD)/harness.o $(BUILD)/iso_test.o $(BUILD)/elf_test.o $(BUILD)/longmode_test.o $(BUILD)/crashrec_test.o $(BUILD)/bootdisk_test.o $(BUILD)/relocate_test.o $(BUILD)/bootmenu_test.o $(BUILD)/lineedit_test.o $(BUILD)/uefimenu_test.o $(BUILD)/memkind_test.o
PROGRAM = $(BUILD)/stage2-tests

.PHONY: all run clean
all: run

$(BUILD):
	mkdir -p $@

$(BUILD)/%.o: $(STAGE2)/%.c | $(BUILD)
	$(CC) $(GCC_FLAGS) $(INCLUDES) -c $< -o $@

$(BUILD)/%.o: %.c harness.h $(STAGE2)/longmode.c $(ROOT_DIR)/src/boot/uefi/crashrec.h $(ROOT_DIR)/src/boot/uefi/relocate.h $(ROOT_DIR)/src/boot/uefi/lineedit.h $(ROOT_DIR)/headers/boot/bootdisk.h $(ROOT_DIR)/headers/boot/bootmenu.h $(ROOT_DIR)/headers/boot/textsize.h $(ROOT_DIR)/headers/boot/masktoken.h | $(BUILD) $(ROOT_DIR)/src/boot/uefi/memkind.h $(ROOT_DIR)/headers/boot/taajboot.h
	$(CC) $(TEST_FLAGS) $(INCLUDES) -c $< -o $@

# The UEFI menu (menu.h) on a console of the test's own (k133-k106-2):
# L"" strings are CHAR16 there, as in the loaders' own -fshort-wchar.
# menu.h includes masktoken.h (k225-rest-2), which the UEFI loader's
# build finds in headers/boot: so does this one (stack-night-2).
$(BUILD)/uefimenu_test.o: uefimenu_test.c harness.h $(ROOT_DIR)/src/boot/uefi/menu.h $(ROOT_DIR)/src/boot/uefi/efi.h $(ROOT_DIR)/src/boot/uefi/lineedit.h $(ROOT_DIR)/headers/boot/masktoken.h | $(BUILD)
	$(CC) $(TEST_FLAGS) -fshort-wchar $(INCLUDES) -I $(ROOT_DIR)/headers/boot -c $< -o $@

# Linked far above stage 2's addresses (Linux's usual 0x08048000), so
# that the low 16 MiB are free for the tests to map.
# The compiler's own runtime (64-bit division and the like): with clang
# (BOOT_CC's default), its builtins for i386 - the host's -lgcc is a
# 64-bit one unless gcc-multilib is there, and clang links with the
# host's linker (TheTaaJ boot-secure's bug, found by the night test of
# 2026-12-01 on Ubuntu 26.04); with i686-elf-gcc, its libgcc as before.
ifeq ($(BOOT_CC),gcc)
TEST_RUNTIME = -lgcc
else
TEST_RUNTIME = $(shell $(CC) -m32 --rtlib=compiler-rt -print-libgcc-file-name)
endif

$(PROGRAM): $(OBJ)
	$(CC) -m32 -nostdlib -static -Wl,-Ttext-segment=0x08048000 -o $@ $^ $(TEST_RUNTIME)

run: $(PROGRAM)
	$(PROGRAM) $(ISO) $(KERNEL)

clean:
	rm -rf $(BUILD)
