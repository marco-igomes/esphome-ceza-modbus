# Builds and runs the host tests, then the checks of the folder. Needs a C++20 compiler and python3 (3.9 or
# newer).
#
#   make                                   every test program and every check
#   make TABLE=ceza-<family>-registers.h   builds them against another table file of ../tables; the tests assert
#                                          Ph2 values, so another table needs its own fixtures and stand-in values
#   make checks PYTHON=<python>            runs only the checks, with another Python
#   make clean                             removes the built programs

CXX ?= c++
PYTHON ?= python3
# The same include folders and standard as __LOCAL__/tests/esphome/ceza_modbus/test_ceza_modbus.py in the
# repo this folder was built in: a change here goes there too
CXXFLAGS ?= -std=c++20 -O0 -g -Wall -Wextra -Werror -Wno-unused-parameter
TABLE ?= ceza-ph2-registers.h
INCLUDES := -Istubs -I../core/bus -I../core/stove -I../tables -DCEZA_TABLE_HEADER='"$(TABLE)"'
BUILD := build
PROGRAMS := $(patsubst %.cpp,$(BUILD)/%,$(wildcard *-tests.cpp))
HEADERS := $(wildcard *.h ../core/bus/*.h ../core/stove/*.h ../tables/*.h)

.PHONY: test checks clean

# The checks run last: a check that fails then hides no test result
test: $(PROGRAMS)
	@for program in $(PROGRAMS); do echo "$$program"; ./$$program || exit 1; done
	@$(MAKE) --no-print-directory checks

# The full path of the source lets a test program find fixtures/ from wherever it runs
$(BUILD)/%: %.cpp $(HEADERS)
	@mkdir -p $(BUILD)
	$(CXX) $(CXXFLAGS) $(INCLUDES) -o $@ $(CURDIR)/$<

checks:
	$(PYTHON) check-private-data.py
	$(PYTHON) check-refresh-list.py
	$(PYTHON) check-climate-lists.py
	$(PYTHON) check-stove-safety.py

clean:
	rm -rf $(BUILD)
