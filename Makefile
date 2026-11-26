# GNU Make build wrapper for wolfi-gui

CONFIG ?= Debug
BUILD_DIR ?= build
GENERATOR ?= Ninja
PRESET ?=
WOLFI_GUI_WHAZABI_RENDERER_ROOT ?= /opt/whazabi_renderer
WOLFI_GUI_HDWOLFI_PLUGIN_ROOT ?= /opt/whazabi_renderer/build/lib/usd/hdWolfi

# GNU Make exposes the numeric -j option in MAKEFLAGS when recipes run.
JOBS ?= $(patsubst -j%,%,$(filter-out -j,$(filter -j%,$(MAKEFLAGS))))
VCPKG_JOB_ENV = $(if $(strip $(JOBS)),VCPKG_MAX_CONCURRENCY="$(strip $(JOBS))")

ifeq ($(OS),Windows_NT)
EXE_EXT := .exe
else
EXE_EXT :=
endif

ifeq ($(strip $(PRESET)),)
CONFIGURE_BUILD_DIR := $(BUILD_DIR)
BUILD_JOBS = $(or $(strip $(JOBS)),$(CORES))
else
CONFIGURE_BUILD_DIR := $(BUILD_DIR)/$(PRESET)
BUILD_JOBS = $(strip $(JOBS))
endif

UNAME_S := $(shell uname -s 2>/dev/null || echo Unknown)
CORES := $(shell nproc 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo 4)

ifndef VCPKG_ROOT
ifneq ("$(wildcard /opt/vcpkg/scripts/buildsystems/vcpkg.cmake)","")
VCPKG_ROOT := /opt/vcpkg
else ifneq ("$(wildcard $(HOME)/vcpkg/scripts/buildsystems/vcpkg.cmake)","")
VCPKG_ROOT := $(HOME)/vcpkg
endif
endif

ifneq ($(strip $(VCPKG_ROOT)),)
TOOLCHAIN_FILE := $(VCPKG_ROOT)/scripts/buildsystems/vcpkg.cmake
endif

.PHONY: all help info check-deps configure build clean rebuild debug release install run

all: build

help:
	@echo "=== wolfi-gui Build System ==="
	@echo ""
	@echo "Targets:"
	@echo "  all (default)  - Configure and build the project"
	@echo "  configure      - Configure CMake"
	@echo "  build          - Build the project"
	@echo "  clean          - Remove build output"
	@echo "  rebuild        - Clean and rebuild"
	@echo "  debug          - Build Debug"
	@echo "  release        - Build Release"
	@echo "  install        - Install the project"
	@echo "  run            - Build and run wolfi-gui"
	@echo "  info           - Show detected environment"
	@echo ""
	@echo "Variables:"
	@echo "  CONFIG=Debug|Release"
	@echo "  BUILD_DIR=<dir>"
	@echo "  GENERATOR=Ninja|Unix Makefiles"
	@echo "  PRESET=<name>"
	@echo "  JOBS=<number> (also accepts make -j<number>, limits the build and vcpkg)"
	@echo "  VCPKG_ROOT=/path/to/vcpkg"
	@echo "  WOLFI_GUI_WHAZABI_RENDERER_ROOT=/path/to/whazabi_renderer"
	@echo "  WOLFI_GUI_HDWOLFI_PLUGIN_ROOT=/path/to/hdWolfi"

info:
	@echo "CONFIG=$(CONFIG)"
	@echo "BUILD_DIR=$(BUILD_DIR)"
	@echo "PRESET=$(PRESET)"
	@echo "GENERATOR=$(GENERATOR)"
	@echo "CORES=$(CORES)"
	@echo "JOBS=$(BUILD_JOBS)"
	@echo "UNAME_S=$(UNAME_S)"
	@echo "VCPKG_ROOT=$(VCPKG_ROOT)"
	@echo "TOOLCHAIN_FILE=$(TOOLCHAIN_FILE)"
	@echo "WOLFI_GUI_WHAZABI_RENDERER_ROOT=$(WOLFI_GUI_WHAZABI_RENDERER_ROOT)"
	@echo "WOLFI_GUI_HDWOLFI_PLUGIN_ROOT=$(WOLFI_GUI_HDWOLFI_PLUGIN_ROOT)"

check-deps:
	@echo "Checking build dependencies..."
	@command -v cmake >/dev/null 2>&1 || (echo "Error: cmake not found" && exit 1)
	@echo "Dependency check complete"

configure: check-deps
ifeq ($(strip $(PRESET)),)
	@echo "Configuring with generator $(GENERATOR)..."
	$(VCPKG_JOB_ENV) cmake -S . -B $(BUILD_DIR) \
		-G "$(GENERATOR)" \
		$(if $(TOOLCHAIN_FILE),-DCMAKE_TOOLCHAIN_FILE="$(TOOLCHAIN_FILE)") \
		-DCMAKE_BUILD_TYPE=$(CONFIG) \
		-DWOLFI_GUI_WHAZABI_RENDERER_ROOT="$(WOLFI_GUI_WHAZABI_RENDERER_ROOT)" \
		-DWOLFI_GUI_HDWOLFI_PLUGIN_ROOT="$(WOLFI_GUI_HDWOLFI_PLUGIN_ROOT)" \
		-DCMAKE_EXPORT_COMPILE_COMMANDS=ON
else
	@echo "Configuring preset $(PRESET)..."
	$(VCPKG_JOB_ENV) cmake --preset $(PRESET)
endif

build: configure
ifeq ($(strip $(PRESET)),)
	@echo "Building with $(BUILD_JOBS) parallel jobs..."
	$(VCPKG_JOB_ENV) cmake --build $(BUILD_DIR) --parallel $(BUILD_JOBS)
else
	@echo "Building preset $(PRESET)..."
	$(VCPKG_JOB_ENV) cmake --build --preset $(PRESET) $(if $(BUILD_JOBS),--parallel $(BUILD_JOBS))
endif

clean:
	@echo "Cleaning $(BUILD_DIR)..."
	rm -rf $(BUILD_DIR)

rebuild: clean
	@$(MAKE) build

debug:
	@$(MAKE) CONFIG=Debug build

release:
	@$(MAKE) CONFIG=Release build

install: build
	@if [ -n "$(PRESET)" ]; then \
		cmake --install $(CONFIGURE_BUILD_DIR) --config $(CONFIG); \
	else \
		cmake --install $(BUILD_DIR) --config $(CONFIG); \
	fi

run: build
	@echo "Running wolfi-gui..."
	@if [ -x "$(CONFIGURE_BUILD_DIR)/wolfi-gui$(EXE_EXT)" ]; then \
		"$(CONFIGURE_BUILD_DIR)/wolfi-gui$(EXE_EXT)"; \
	elif [ -x "$(CONFIGURE_BUILD_DIR)/$(CONFIG)/wolfi-gui$(EXE_EXT)" ]; then \
		"$(CONFIGURE_BUILD_DIR)/$(CONFIG)/wolfi-gui$(EXE_EXT)"; \
	elif [ -x "$(BUILD_DIR)/wolfi-gui$(EXE_EXT)" ]; then \
		"$(BUILD_DIR)/wolfi-gui$(EXE_EXT)"; \
	else \
		echo "Could not find wolfi-gui executable"; \
		exit 1; \
	fi
