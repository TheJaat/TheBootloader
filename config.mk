# Add the cross-compiler's bin directory to the PATH
# Here, we assume that your toolchain is installed in the same directory as this Makefile's TOOLCHAIN_DIR.
#export TOOLCHAIN_DIR=../toolchain/x86_64
export TOOLCHAIN_DIR=../toolchain/i686
export PATH := $(abspath $(TOOLCHAIN_DIR))/bin:$(PATH)


# Compiler and tools
ASM = nasm
LD = i686-elf-ld #x86_64-ld #ld

# stage2's C: clang for an i686 target by default (TheTaaJ J23), so a
# machine needs no i686-elf cross compiler to build the BIOS loader.
# BOOT_CC=gcc builds it with i686-elf-gcc, as before. Clang's i686-elf
# would use SSE, MMX and x87 registers if let: nothing has set them up
# in the loader (CR0, CR4), so it is told not to.
BOOT_CC ?= clang
ifeq ($(BOOT_CC),gcc)
CC = i686-elf-gcc
BOOT_CC_FLAGS =
else
CC = clang
BOOT_CC_FLAGS = --target=i686-elf -march=i686 -mno-mmx -mno-sse -mno-sse2 -mno-80387
endif

# Flags
STAGE1_ASFLAGS = -f bin
STAGE2_ASFLAGS = -f elf32
LDFLAGS = -m elf_i386

# Assembly defines
ARCH = 32

# GCC
# -fno-ident: no .comment naming the compiler in stage2's objects. Not
# in stage2.bin either way (a binary has only the loaded sections), but
# the objects are compared too when TheTaaJ builds its own loader
# (TheTaaJ selfbuild-3), and TheTaaJ's clang says "TheTaaJ clang
# version 23.1.5" where the host's says "clang version 23.1.5".
GCC_FLAGS = $(BOOT_CC_FLAGS) -m32 -fno-pie -ffreestanding -nostdlib -fno-ident

## Header includes
# Common
BOOT_COMMON_INCLUDE = headers/boot/
# Stage1
BOOT_STAGE1_INCLUDE = headers/boot/stage1/
# Stage2
BOOT_STAGE2_ASM_INCLUDE = headers/boot/stage2/asm_includes/
BOOT_STAGE2_C_INCLUDE = headers/boot/stage2/c_includes/
BOOT_STAGE2_C_STD_INCLUDE = headers/boot/stage2/c_includes/std/

# Header directory
HEADERS = headers/


# Common Directories
OUTPUT_DIR = ../../build


# Color variables
# Color variables
BLACK = \033[30m
RED = \033[31m
GREEN = \033[32m
YELLOW = \033[33m
BLUE = \033[34m
MAGENTA = \033[35m
CYAN = \033[36m
WHITE = \033[37m

LIGHT_BLUE = \033[38;5;45m
BRIGHT_YELLOW = \033[38;5;226m
LIGHT_CYAN = \033[38;5;51m
BOLD_BLUE = \033[1;34m
RESET = \033[0m

