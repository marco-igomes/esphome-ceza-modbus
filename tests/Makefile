# Builds and runs the unit tests of unit/, then the checks of ../script/ and the tests of its release script.
# Needs a C++20 compiler, python3 (3.9 or newer) and, for the tests of the scripts, git (2.32 or newer).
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
#   make integration-tests ESPHOME=<esphome> PYTHON=<python>
#                                          the component on ESPHome's host platform, against a fake stove: builds
#                                          the device files of integration/devices/, runs a program for each test
#                                          and drives it through the native API, as Home Assistant does; needs a
#                                          C++ compiler, and aioesphomeapi in PYTHON: ESPHome's own Python has it.
#                                          LANES=<count> runs that many tests at once, each on a build of its own
#                                          (4 without it; 1 runs them one after another)
#   make coverage                          every test program built with clang's source coverage; prints the lines
#                                          and branches each file of the component runs. MIN_LINES=<percent>
#                                          MIN_BRANCHES=<percent> fail below either. Needs clang, llvm-profdata and
#                                          llvm-cov (LLVM_PROFDATA=, LLVM_COV= to pick them)
#   make coverage INTEGRATION=1 ESPHOME=<esphome> PYTHON=<python>
#                                          adds the integration tests, built with COVERAGE_CXX and COVERAGE_CC, and
#                                          the Python of the component that ESPHome runs in them and in the config
#                                          tests: then every file of the component counts. PYTHON must be ESPHome's
#                                          own Python, with coverage.py. LANES=<count> as for integration-tests
#   make clean                             removes build/: the test programs, the coverage build, the example
#                                          copies with their copy of secrets.yaml, the config tests' copies, and
#                                          the integration tests' builds

CXX ?= c++
PYTHON ?= python3
ESPHOME ?= esphome
CXXFLAGS ?= -std=c++20 -O0 -g -Wall -Wextra -Werror -Wno-unused-parameter
SANITIZE ?=
TABLE ?= ceza-ph2-registers.h
# The full path of fixtures/ lets a test program find its files from wherever it runs
INCLUDES := -Iunit/stubs -I$(CURDIR)/fixtures -I../components/ceza_modbus -DCEZA_TABLE_HEADER='"$(TABLE)"'
BUILD := build
PROGRAMS := $(patsubst unit/%.cpp,$(BUILD)/%,$(wildcard unit/*-tests.cpp))
SCRIPTS := ../script
CHECKS := $(sort $(wildcard $(SCRIPTS)/check-*.py))
COMPONENT := ../components/ceza_modbus
HEADERS := $(wildcard unit/*.h fixtures/*.h $(COMPONENT)/*.h)
COVERAGE_CXX ?= clang++
COVERAGE_CC ?= clang
XCRUN := $(if $(shell command -v xcrun),xcrun )
LLVM_PROFDATA ?= $(XCRUN)llvm-profdata
LLVM_COV ?= $(XCRUN)llvm-cov
COVERAGE := $(BUILD)/coverage
COVERAGE_PROGRAMS := $(patsubst unit/%.cpp,$(COVERAGE)/%,$(wildcard unit/*-tests.cpp))
INTEGRATION_WORK := $(BUILD)/integration
# ESPHome's own folder for the integration tests' builds, kept from run to run
INTEGRATION_ESPHOME := $(BUILD)/integration-esphome
# How many integration tests run at once; empty leaves it to integration-tests.py
LANES ?=
INTEGRATION_OPTIONS := --esphome $(ESPHOME) --work $(INTEGRATION_WORK) --esphome-data $(INTEGRATION_ESPHOME) \
  $(if $(LANES),--lanes $(LANES))
PYTHON_COVERAGE := $(COVERAGE)/python
PYTHON_COVERAGE_RUN := COVERAGE_FILE=$(abspath $(PYTHON_COVERAGE))/.coverage $(PYTHON) -m coverage
# The files only an ESPHome build compiles or runs, and every table file but the one the tests build against
ESPHOME_SIDE := ceza-bus-esphome.h ceza-modbus.h ceza-modbus.cpp ceza-stove-esphome.h \
  $(patsubst $(COMPONENT)/%,%,$(wildcard $(COMPONENT)/*.py $(COMPONENT)/*/*.h $(COMPONENT)/*/*.cpp $(COMPONENT)/*/*.py))
# The files with only declarations: no code to run
NO_CODE := climate/stove-climate.h
COVERAGE_LEFT_OUT := $(if $(INTEGRATION),$(NO_CODE),$(ESPHOME_SIDE)) \
  $(filter-out $(TABLE),$(notdir $(wildcard $(COMPONENT)/ceza-*-registers.h)))
# The shell finds the exports of the integration tests' builds when the report runs: their number follows the lanes
COVERAGE_EXPORTS := $(COVERAGE_PROGRAMS:=.lcov) $(COVERAGE_PROGRAMS:=.json) \
  $(if $(INTEGRATION),$(INTEGRATION_WORK)/*.lcov $(INTEGRATION_WORK)/*.json $(PYTHON_COVERAGE)/python.json)

.PHONY: test checks examples config-tests integration-tests coverage clean

# The checks run last: a check that fails then hides no test result
test: $(PROGRAMS)
	@for program in $(PROGRAMS); do echo "$$program"; ./$$program || exit 1; done
	@$(MAKE) --no-print-directory checks

# The stove's tests are built from two source files. The second goes first on the link line: the program then keeps
# that file's copy of each inline function both use
SECOND_SOURCE :=
$(BUILD)/ceza-stove-tests $(COVERAGE)/ceza-stove-tests: SECOND_SOURCE := $(CURDIR)/unit/second-source-file.cpp
$(BUILD)/ceza-stove-tests $(COVERAGE)/ceza-stove-tests: unit/second-source-file.cpp

$(BUILD)/%: unit/%.cpp $(HEADERS)
	@mkdir -p $(BUILD)
	$(CXX) $(CXXFLAGS) $(SANITIZE) $(INCLUDES) -o $@ $(SECOND_SOURCE) $(CURDIR)/$<

checks:
	@for check in $(CHECKS); do echo "$(PYTHON) $$check"; $(PYTHON) $$check || exit 1; done
	$(PYTHON) script/checks-tests.py
	$(PYTHON) script/release-tests.py
	$(PYTHON) integration/runner-tests.py

# Not part of `test`, which needs no ESPHome
examples:
	rm -f $(BUILD)/examples/*.yaml $(BUILD)/examples/*.yaml.config
	$(PYTHON) $(SCRIPTS)/example-source.py --out $(BUILD)/examples
	for example in $(BUILD)/examples/*.yaml; do \
	  case "$$example" in \
	    */secrets.yaml) ;; \
	    *) $(ESPHOME) config "$$example" > "$$example.config" || { cat "$$example.config"; exit 1; } ;; \
	  esac; \
	done
	$(PYTHON) $(SCRIPTS)/check-stove-safety.py --esphome-config $(BUILD)/examples/*.yaml.config
	$(PYTHON) script/loaded-example-tests.py

# Not part of `test`, which needs no ESPHome
config-tests:
	rm -rf $(BUILD)/config-tests
	$(PYTHON) config/component-config-tests.py --esphome $(ESPHOME) --work $(BUILD)/config-tests \
	  $(if $(COMPILE),--compile)

# Not part of `test`, which needs no ESPHome
integration-tests:
	rm -rf $(INTEGRATION_WORK)
	$(PYTHON) integration/integration-tests.py $(INTEGRATION_OPTIONS)

# Not part of `test`, which needs no clang; each program's counts are exported as lines (lcov) and branches (JSON)
coverage: $(COVERAGE_PROGRAMS)
	$(PYTHON) script/coverage-report-tests.py
	@for program in $(COVERAGE_PROGRAMS); do echo "$$program"; \
	  LLVM_PROFILE_FILE=$$program.profraw ./$$program || exit 1; \
	  $(LLVM_PROFDATA) merge -sparse -o $$program.profdata $$program.profraw || exit 1; \
	  $(LLVM_COV) export -format=lcov -instr-profile $$program.profdata $$program > $$program.lcov || exit 1; \
	  $(LLVM_COV) export -format=text -instr-profile $$program.profdata $$program > $$program.json || exit 1; \
	done
ifneq ($(INTEGRATION),)
	rm -rf $(PYTHON_COVERAGE) $(BUILD)/config-tests $(INTEGRATION_WORK)
	mkdir -p $(PYTHON_COVERAGE)
	$(PYTHON_COVERAGE_RUN) run --rcfile=coverage-python.ini config/component-config-tests.py --esphome $(ESPHOME) \
	  --work $(BUILD)/config-tests
	CXX="$(COVERAGE_CXX)" CC="$(COVERAGE_CC)" $(PYTHON_COVERAGE_RUN) run --rcfile=coverage-python.ini \
	  integration/integration-tests.py $(INTEGRATION_OPTIONS) --coverage
	$(PYTHON_COVERAGE_RUN) combine --rcfile=coverage-python.ini --quiet
	$(PYTHON_COVERAGE_RUN) json --rcfile=coverage-python.ini --quiet -o $(PYTHON_COVERAGE)/python.json
	@# One folder of counts for each build with coverage: every build but the control, which leaves out a fix
	@for profiles in $(INTEGRATION_WORK)/profiles/*/; do build=$$(basename $$profiles); echo "$$build"; \
	  program=$(INTEGRATION_ESPHOME)/build/$$build/.pioenvs/$$build/program; \
	  counts=$(INTEGRATION_WORK)/$$build; \
	  $(LLVM_PROFDATA) merge -sparse -o $$counts.profdata $$profiles*.profraw || exit 1; \
	  $(LLVM_COV) export -format=lcov -instr-profile $$counts.profdata $$program > $$counts.lcov || exit 1; \
	  $(LLVM_COV) export -format=text -instr-profile $$counts.profdata $$program > $$counts.json || exit 1; \
	done
endif
	$(PYTHON) $(SCRIPTS)/coverage-report.py --folder $(COMPONENT) --exclusions coverage-exclusions.txt \
	  $(addprefix --left-out ,$(COVERAGE_LEFT_OUT)) \
	  $(if $(INTEGRATION),$(addprefix --copies ,$(INTEGRATION_ESPHOME) $(INTEGRATION_WORK) $(BUILD)/config-tests)) \
	  $(if $(MIN_LINES),--min-lines $(MIN_LINES)) $(if $(MIN_BRANCHES),--min-branches $(MIN_BRANCHES)) \
	  $(COVERAGE_EXPORTS)

$(COVERAGE)/%: unit/%.cpp $(HEADERS)
	@mkdir -p $(COVERAGE)
	$(COVERAGE_CXX) $(CXXFLAGS) -fprofile-instr-generate -fcoverage-mapping $(INCLUDES) -o $@ $(SECOND_SOURCE) \
	  $(CURDIR)/$<

clean:
	rm -rf $(BUILD)
