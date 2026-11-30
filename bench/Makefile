# J0 micro-benchmark. On the Pi:   make            (native gcc, -mcpu=cortex-a76)
# In CI, cross build:              make CC=aarch64-linux-gnu-gcc ARCH_FLAGS=-static
# On the PC (logic only):          make ARCH_FLAGS=

CC         ?= gcc
OPT        ?= -O2
ARCH_FLAGS ?= -mcpu=cortex-a76
WARN       := -std=c11 -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Werror
CFLAGS     := $(OPT) $(ARCH_FLAGS) $(WARN)
BUILD      ?= ../build/bench

$(BUILD)/div_latency: div_latency.c timer.c timer.h | $(BUILD)
	$(CC) $(CFLAGS) -DBUILD_FLAGS='"$(OPT) $(ARCH_FLAGS)"' -o $@ div_latency.c timer.c

$(BUILD):
	mkdir -p $(BUILD)

# Disassembly of the chains, to check by eye that each loop body is exactly
# udiv/sdiv + lsr + add and that the compiler added nothing to the chain.
disasm: $(BUILD)/div_latency
	objdump -d --no-show-raw-insn $< | grep -E -A3 '(udiv|sdiv)' > $(BUILD)/div_latency.disasm.txt

clean:
	rm -rf $(BUILD)

.PHONY: disasm clean
