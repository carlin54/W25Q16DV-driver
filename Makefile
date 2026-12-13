# W25Q16DV driver - host build, tests and docs.
#
#   make            build the static library and the test runner
#   make test       build and run the unit tests
#   make sanitize   run the tests under AddressSanitizer + UBSan
#   make coverage   run the tests with gcov line coverage of the driver
#   make example    build and run the host demo (driver + simulated chip)
#   make port-check type-check the TI-RTOS port against stub SDK headers
#   make docs       generate Doxygen HTML into build/docs
#   make clean      remove build/

CC      ?= cc
AR      ?= ar
BUILD   ?= build

STD      = -std=c99
WARNINGS = -Wall -Wextra -Wpedantic -Werror -Wshadow -Wconversion -Wsign-conversion \
           -Wstrict-prototypes -Wmissing-prototypes -Wcast-qual -Wundef
CFLAGS  ?= -O2 -g
CPPFLAGS += -Iinclude -Itest

LIB_SRC  = src/w25q16dv.c
SIM_SRC  = test/w25q16dv_sim.c
TEST_SRC = test/test_w25q16dv.c

LIB      = $(BUILD)/libw25q16dv.a
TEST_BIN = $(BUILD)/test_w25q16dv
DEMO_BIN = $(BUILD)/host_demo

.PHONY: all test sanitize coverage example port-check docs clean

all: $(LIB) $(TEST_BIN)

$(BUILD):
	mkdir -p $@

$(BUILD)/w25q16dv.o: $(LIB_SRC) include/w25q16dv.h | $(BUILD)
	$(CC) $(STD) $(WARNINGS) $(CFLAGS) $(CPPFLAGS) -c $< -o $@

$(LIB): $(BUILD)/w25q16dv.o
	$(AR) rcs $@ $^

$(TEST_BIN): $(LIB_SRC) $(SIM_SRC) $(TEST_SRC) include/w25q16dv.h test/w25q16dv_sim.h | $(BUILD)
	$(CC) $(STD) $(WARNINGS) $(CFLAGS) $(CPPFLAGS) $(LIB_SRC) $(SIM_SRC) $(TEST_SRC) -o $@

test: $(TEST_BIN)
	./$(TEST_BIN)

sanitize: | $(BUILD)
	$(CC) $(STD) $(WARNINGS) -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all \
	    -fno-omit-frame-pointer $(CPPFLAGS) $(LIB_SRC) $(SIM_SRC) $(TEST_SRC) \
	    -o $(BUILD)/test_w25q16dv_san
	./$(BUILD)/test_w25q16dv_san

coverage: | $(BUILD)
	rm -rf $(BUILD)/cov && mkdir -p $(BUILD)/cov
	for f in $(LIB_SRC) $(SIM_SRC) $(TEST_SRC); do \
	    $(CC) $(STD) $(WARNINGS) -O0 -g --coverage $(CPPFLAGS) -c $$f \
	        -o $(BUILD)/cov/$$(basename $$f .c).o || exit 1; \
	done
	$(CC) --coverage $(BUILD)/cov/*.o -o $(BUILD)/cov/test_w25q16dv
	./$(BUILD)/cov/test_w25q16dv > /dev/null
	gcov -n -o $(BUILD)/cov $(LIB_SRC)

$(DEMO_BIN): examples/host_demo.c $(LIB_SRC) $(SIM_SRC) include/w25q16dv.h | $(BUILD)
	$(CC) $(STD) $(WARNINGS) $(CFLAGS) $(CPPFLAGS) examples/host_demo.c $(LIB_SRC) $(SIM_SRC) -o $@

example: $(DEMO_BIN)
	./$(DEMO_BIN)

# Type-check the TI-RTOS port against stub SDK headers (no linking).
port-check: | $(BUILD)
	$(CC) $(STD) -D_DEFAULT_SOURCE $(WARNINGS) $(CFLAGS) -Iinclude -Itest/stubs \
	    -c port/ti_rtos/w25q16dv_port_tirtos.c -o $(BUILD)/w25q16dv_port_tirtos.o

docs: | $(BUILD)
	doxygen Doxyfile

clean:
	rm -rf $(BUILD)
