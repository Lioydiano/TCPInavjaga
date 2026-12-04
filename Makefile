# Makefile for TCPInavjaga
SERVER ?= 0
ifeq ($(SERVER),1)
DEFINEFLAGS = -DSERVER=1 -DCLIENT=0
else
DEFINEFLAGS = -DSERVER=0 -DCLIENT=1
endif

DEBUG ?= 0
ifeq ($(DEBUG),1)
DEFINEFLAGS:=$(DEFINEFLAGS) -DDEBUG=1
endif

CXX = g++
# -Weverything -Wno-c++98-compat -Wno-old-style-cast could be added
CXXFLAGS = -std=c++17 -Wpedantic -Wall -Wextra -Wno-narrowing -g
DEPFLAGS = -MMD -MP

# Set USE_LOCAL_SISTA=1 to compile Sista from vendored sources in include/sista.
# Windows defaults to local sources to avoid relying on system-wide library installs.
ifeq ($(OS),Windows_NT)
USE_LOCAL_SISTA ?= 1
THREAD_LDFLAGS =
else
USE_LOCAL_SISTA ?= 0
THREAD_LDFLAGS = -lpthread
endif

SISTA_REPO = https://github.com/FLAK-ZOSO/Sista.git
SISTA_CACHE_DIR = .deps/Sista
SISTA_LOCAL_DIR = include/sista
SISTA_IMPL = ansi.cpp border.cpp coordinates.cpp cursor.cpp field.cpp pawn.cpp
SISTA_LOCAL_SRC = $(addprefix $(SISTA_LOCAL_DIR)/,$(SISTA_IMPL))

ifeq ($(USE_LOCAL_SISTA),1)
CXXFLAGS += -Iinclude
LDFLAGS = $(THREAD_LDFLAGS)
SRC = inavjaga.cpp $(wildcard src/*.cpp) $(SISTA_LOCAL_SRC)
else
# Ensure the runtime linker can find libSista.dylib installed to /usr/local/lib.
LDFLAGS = -L/usr/local/lib -L/usr/lib $(THREAD_LDFLAGS) -lSista -Wl,-rpath,/usr/local/lib
SRC = inavjaga.cpp $(wildcard src/*.cpp)
endif

# Set STATIC=0 to prefer dynamic linking, otherwise static linking is used
STATIC ?= 0

ifeq ($(SERVER),1)
BUILD_DIR = build/server
else
BUILD_DIR = build/client
endif

OBJ = $(patsubst %.cpp,$(BUILD_DIR)/%.o,$(SRC))
DEP = $(OBJ:.o=.d)

ifeq ($(SERVER),1)
all: inavjagaServer
else
all: inavjaga
endif

ifeq ($(STATIC),1)
inavjaga: $(OBJ)
	@echo "Trying to link statically..."
	@($(CXX) $(CXXFLAGS) $(DEFINEFLAGS) -static -o $@ $^ $(LDFLAGS) || \
	  $(CXX) $(CXXFLAGS) $(DEFINEFLAGS) -o $@ $^ $(LDFLAGS))
	@echo "Inavjaga compiled successfully!"
inavjagaServer: $(OBJ)
	@echo "Trying to link statically..."
	@($(CXX) $(CXXFLAGS) $(DEFINEFLAGS) -static -o $@ $^ $(LDFLAGS) || \
	  $(CXX) $(CXXFLAGS) $(DEFINEFLAGS) -o $@ $^ $(LDFLAGS))
	@echo "Inavjaga compiled successfully!"
else
inavjaga: $(OBJ)
	@echo "Linking dynamically..."
	$(CXX) $(CXXFLAGS) $(DEFINEFLAGS) -o $@ $^ $(LDFLAGS)
	@echo "Inavjaga compiled successfully!"
inavjagaServer: $(OBJ)
	@echo "Linking dynamically..."
	$(CXX) $(CXXFLAGS) $(DEFINEFLAGS) -o $@ $^ $(LDFLAGS)
	@echo "Inavjaga compiled successfully!"
endif

$(SISTA_LOCAL_SRC): | prepare-local-sista

$(BUILD_DIR)/%.o: %.cpp Makefile
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $(DEFINEFLAGS) $(DEPFLAGS) -c $< -o $@

ifeq ($(USE_LOCAL_SISTA),1)
$(OBJ): | prepare-local-sista
endif

-include $(wildcard $(DEP))

prepare-local-sista:
ifeq ($(USE_LOCAL_SISTA),1)
	@if [ -f "$(SISTA_LOCAL_DIR)/sista.hpp" ]; then \
		echo "Using vendored Sista sources from $(SISTA_LOCAL_DIR)"; \
	else \
		echo "Vendoring Sista sources into $(SISTA_LOCAL_DIR)..."; \
		mkdir -p .deps include; \
		if [ ! -d "$(SISTA_CACHE_DIR)/.git" ]; then \
			git clone --depth 1 "$(SISTA_REPO)" "$(SISTA_CACHE_DIR)"; \
		else \
			git -C "$(SISTA_CACHE_DIR)" pull --ff-only; \
		fi; \
		rm -rf "$(SISTA_LOCAL_DIR)"; \
		cp -r "$(SISTA_CACHE_DIR)/include/sista" "$(SISTA_LOCAL_DIR)"; \
	fi
else
	@echo "USE_LOCAL_SISTA=0, skipping local Sista vendoring"
endif

TEST_OBJ = $(filter-out $(BUILD_DIR)/inavjaga.o,$(OBJ))
INTEGRATION_TEST_SRC = $(wildcard tests/integration/*.cpp)
UNIT_TEST_SRC = $(wildcard tests/unit/*.cpp)
INTEGRATION_TEST_BIN = $(patsubst tests/integration/%.cpp,$(BUILD_DIR)/tests/integration/%.out,$(INTEGRATION_TEST_SRC))
UNIT_TEST_BIN = $(patsubst tests/unit/%.cpp,$(BUILD_DIR)/tests/unit/%.out,$(UNIT_TEST_SRC))

$(BUILD_DIR)/tests/integration/%.out: tests/integration/%.cpp $(TEST_OBJ) | prepare-local-sista
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $(DEFINEFLAGS) -o $@ $< $(TEST_OBJ) $(LDFLAGS)

$(BUILD_DIR)/tests/unit/wall_breach.out: tests/unit/wall_breach.cpp src/wall_breach.cpp | prepare-local-sista
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -o $@ $^ $(LDFLAGS)

test-integration: $(INTEGRATION_TEST_BIN)
	@set -e; for test in $(INTEGRATION_TEST_BIN); do $$test; done

test-unit: $(UNIT_TEST_BIN)
	@set -e; for test in $(UNIT_TEST_BIN); do $$test; done

test: test-unit test-integration

clean:
	rm -f *.o
	rm -f src/*.o
	rm -f include/sista/*.o
	rm -f *.d
	rm -f src/*.d
	rm -f include/sista/*.d
	rm -rf build

.PHONY: all clean prepare-local-sista test test-integration
