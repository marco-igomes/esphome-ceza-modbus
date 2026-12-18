# Builds and runs the host tests, then the checks of the folder.
# Needs a C++20 compiler and python3 (3.9 or newer).
#
#   make                                   every test program and every check
#   make TABLE=ceza-<family>-registers.h   builds them against another table file of the component; the tests assert
#                                          Ph2 values, so another table needs its own fixtures and stand-in values
#   make checks PYTHON=<python>            runs only the checks, with another Python
#   make config-tests ESPHOME=<esphome>    the component's config with ESPHome itself: controller_family,
#                                          stove_type, the refused switch keys; COMPILE=1 also compiles the build
#                                          with the test table
#   make clean                             removes the built programs

CXX ?= c++
PYTHON ?= python3
ESPHOME ?= esphome
CXXFLAGS ?= -std=c++20 -O0 -g -Wall -Wextra -Werror -Wno-unused-parameter
TABLE ?= ceza-ph2-registers.h
INCLUDES := -Istubs -I../components/ceza_modbus -DCEZA_TABLE_HEADER='"$(TABLE)"'
BUILD := build
PROGRAMS := $(patsubst %.cpp,$(BUILD)/%,$(wildcard *-tests.cpp))
CHECKS := $(sort $(wildcard check-*.py))
HEADERS := $(wildcard *.h fixtures/*.h ../components/ceza_modbus/*.h)

.PHONY: test checks config-tests clean

# The checks run last: a check that fails then hides no test result
test: $(PROGRAMS)
	@for program in $(PROGRAMS); do echo "$$program"; ./$$program || exit 1; done
	@$(MAKE) --no-print-directory checks

# The full path of the source lets a test program find fixtures/ from wherever it runs
$(BUILD)/%: %.cpp $(HEADERS)
	@mkdir -p $(BUILD)
	$(CXX) $(CXXFLAGS) $(INCLUDES) -o $@ $(CURDIR)/$<

checks:
	@for check in $(CHECKS); do echo "$(PYTHON) $$check"; $(PYTHON) $$check || exit 1; done
	$(PYTHON) checks-tests.py

# Not part of `test`, which needs no ESPHome
config-tests:
	rm -rf $(BUILD)/config-tests
	$(PYTHON) component-config-tests.py --esphome $(ESPHOME) $(if $(COMPILE),--compile)

clean:
	rm -rf $(BUILD)
