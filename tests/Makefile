# Builds and runs the host tests, then the checks of the folder. Needs a C++17 compiler and python3.
#
#   make          every test program and every check
#   make clean    removes the built programs

CXX ?= c++
CXXFLAGS ?= -std=c++17 -O0 -g -Wall -Wextra -Werror -Wno-unused-parameter
INCLUDES := -I../core/bus -I../core/stove -I../tables
BUILD := build
PROGRAMS := $(patsubst %.cpp,$(BUILD)/%,$(wildcard *-tests.cpp))
HEADERS := $(wildcard *.h ../core/bus/*.h ../core/stove/*.h ../tables/*.h)

.PHONY: test checks clean

test: $(PROGRAMS) checks
	@for program in $(PROGRAMS); do echo "$$program"; ./$$program || exit 1; done

# The full path of the source lets a test program find fixtures/ from wherever it runs
$(BUILD)/%: %.cpp $(HEADERS)
	@mkdir -p $(BUILD)
	$(CXX) $(CXXFLAGS) $(INCLUDES) -o $@ $(CURDIR)/$<

checks:
	python3 check_private_data.py
	python3 check_refresh_list.py

clean:
	rm -rf $(BUILD)
