# Builds and runs the host tests, then the checks of the folder.
# Needs a C++20 compiler, python3 (3.9 or newer) and, for the checks' own tests, git (2.32 or newer).
#
#   make                                   every test program and every check
#   make TABLE=ceza-<family>-registers.h   builds them against another table file of the component; the tests assert
#                                          Ph2 values, so another table needs its own fixtures and stand-in values
#   make SANITIZE=<flags>                  builds the test programs with a sanitizer, such as
#                                          SANITIZE="-fsanitize=address,undefined -fno-sanitize-recover=all"
#   make checks PYTHON=<python>            runs only the checks, with another Python
#   make examples ESPHOME=<esphome>        copies of the examples that build this clone's component, in
#                                          build/examples/; runs esphome config on each, then the stove safety
#                                          check on what ESPHome loaded and that read's tests (needs
#                                          examples/secrets.yaml, and PyYAML in PYTHON: ESPHome's own Python has it)
#   make config-tests ESPHOME=<esphome>    the component's config with ESPHome itself: controller_family,
#                                          the hub's options and UART, the refused keys (the seven options of
#                                          the stove's limits among them) and framework; needs PyYAML in PYTHON;
#                                          COMPILE=1 also compiles the build with the test table
#   make coverage                          every test program built with clang's source coverage; prints the lines
#                                          and branches each header of the component runs. MIN_LINES=<percent>
#                                          MIN_BRANCHES=<percent> fail below either. Needs clang, llvm-profdata and
#                                          llvm-cov (LLVM_PROFDATA=, LLVM_COV= to pick them)
#   make clean                             removes build/: the test programs, the coverage build, the example
#                                          copies with their copy of secrets.yaml, and the config tests' copies

CXX ?= c++
PYTHON ?= python3
ESPHOME ?= esphome
CXXFLAGS ?= -std=c++20 -O0 -g -Wall -Wextra -Werror -Wno-unused-parameter
SANITIZE ?=
TABLE ?= ceza-ph2-registers.h
INCLUDES := -Istubs -I../components/ceza_modbus -DCEZA_TABLE_HEADER='"$(TABLE)"'
BUILD := build
PROGRAMS := $(patsubst %.cpp,$(BUILD)/%,$(wildcard *-tests.cpp))
CHECKS := $(sort $(wildcard check-*.py))
HEADERS := $(wildcard *.h fixtures/*.h ../components/ceza_modbus/*.h)
COVERAGE_CXX ?= clang++
XCRUN := $(if $(shell command -v xcrun),xcrun )
LLVM_PROFDATA ?= $(XCRUN)llvm-profdata
LLVM_COV ?= $(XCRUN)llvm-cov
COVERAGE := $(BUILD)/coverage
COVERAGE_PROGRAMS := $(patsubst %.cpp,$(COVERAGE)/%,$(wildcard *-tests.cpp))
# The headers only the ESPHome build includes, and every table file but the one the tests build against
COVERAGE_LEFT_OUT := ceza-bus-esphome.h ceza-modbus.h ceza-stove-esphome.h \
  $(filter-out $(TABLE),$(notdir $(wildcard ../components/ceza_modbus/ceza-*-registers.h)))

.PHONY: test checks examples config-tests coverage clean

# The checks run last: a check that fails then hides no test result
test: $(PROGRAMS)
	@for program in $(PROGRAMS); do echo "$$program"; ./$$program || exit 1; done
	@$(MAKE) --no-print-directory checks

# The stove's tests are built from two source files. The second goes first on the link line: the program then keeps
# that file's copy of each inline function both use
SECOND_SOURCE :=
$(BUILD)/ceza-stove-tests $(COVERAGE)/ceza-stove-tests: SECOND_SOURCE := $(CURDIR)/second-source-file.cpp
$(BUILD)/ceza-stove-tests $(COVERAGE)/ceza-stove-tests: second-source-file.cpp

# The full path of the source lets a test program find fixtures/ from wherever it runs
$(BUILD)/%: %.cpp $(HEADERS)
	@mkdir -p $(BUILD)
	$(CXX) $(CXXFLAGS) $(SANITIZE) $(INCLUDES) -o $@ $(SECOND_SOURCE) $(CURDIR)/$<

checks:
	@for check in $(CHECKS); do echo "$(PYTHON) $$check"; $(PYTHON) $$check || exit 1; done
	$(PYTHON) checks-tests.py

# Not part of `test`, which needs no ESPHome
examples:
	rm -f $(BUILD)/examples/*.yaml $(BUILD)/examples/*.yaml.config
	$(PYTHON) example-source.py --out $(BUILD)/examples
	for example in $(BUILD)/examples/*.yaml; do \
	  case "$$example" in \
	    */secrets.yaml) ;; \
	    *) $(ESPHOME) config "$$example" > "$$example.config" || { cat "$$example.config"; exit 1; } ;; \
	  esac; \
	done
	$(PYTHON) check-stove-safety.py --esphome-config $(BUILD)/examples/*.yaml.config
	$(PYTHON) loaded-example-tests.py

# Not part of `test`, which needs no ESPHome
config-tests:
	rm -rf $(BUILD)/config-tests
	$(PYTHON) component-config-tests.py --esphome $(ESPHOME) --work $(BUILD)/config-tests $(if $(COMPILE),--compile)

# Not part of `test`, which needs no clang; each program's counts are exported as lines (lcov) and branches (JSON)
coverage: $(COVERAGE_PROGRAMS)
	$(PYTHON) coverage-report-tests.py
	@for program in $(COVERAGE_PROGRAMS); do echo "$$program"; \
	  LLVM_PROFILE_FILE=$$program.profraw ./$$program || exit 1; \
	  $(LLVM_PROFDATA) merge -sparse -o $$program.profdata $$program.profraw || exit 1; \
	  $(LLVM_COV) export -format=lcov -instr-profile $$program.profdata $$program > $$program.lcov || exit 1; \
	  $(LLVM_COV) export -format=text -instr-profile $$program.profdata $$program > $$program.json || exit 1; \
	done
	$(PYTHON) coverage-report.py --folder ../components/ceza_modbus --exclusions coverage-exclusions.txt \
	  $(addprefix --left-out ,$(COVERAGE_LEFT_OUT)) \
	  $(if $(MIN_LINES),--min-lines $(MIN_LINES)) $(if $(MIN_BRANCHES),--min-branches $(MIN_BRANCHES)) \
	  $(COVERAGE_PROGRAMS:=.lcov) $(COVERAGE_PROGRAMS:=.json)

$(COVERAGE)/%: %.cpp $(HEADERS)
	@mkdir -p $(COVERAGE)
	$(COVERAGE_CXX) $(CXXFLAGS) -fprofile-instr-generate -fcoverage-mapping $(INCLUDES) -o $@ $(SECOND_SOURCE) \
	  $(CURDIR)/$<

clean:
	rm -rf $(BUILD)
