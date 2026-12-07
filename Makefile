# GNU Make build wrapper for wolfi-editor

CONFIG ?= Debug
BUILD_DIR ?= build
GENERATOR ?= Ninja
PRESET ?=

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

# --- Deploy (portable release package) --------------------------------------
HDWOLFI ?= 0
DEPLOY_FORMAT ?= AppImage
DEPLOY_BUILD_DIR ?= build-deploy
DEPLOY_DIST_DIR ?= dist
DEPLOY_CACHE ?= $(HOME)/.cache/wolfi-deploy
DEPLOY_IMAGE ?= wolfi-editor-deploy
DEPLOY_TRIPLET ?= x64-linux-deploy
# OpenUSD translation units need ~2-3 GB each with GCC, so one job per core
# runs out of memory on typical workstations. Unless JOBS / -j is given, deploy
# builds use min(cores, MemTotal / DEPLOY_GB_PER_JOB).
DEPLOY_GB_PER_JOB ?= 5
MEM_GB := $(shell awk '/^MemTotal:/ {print int($$2 / 1048576)}' /proc/meminfo 2>/dev/null || echo 16)
DEPLOY_JOBS ?= $(or $(strip $(JOBS)),$(shell n=$$(( $(MEM_GB) / $(DEPLOY_GB_PER_JOB) )); [ $$n -lt 1 ] && n=1; [ $$n -gt $(CORES) ] && n=$(CORES); echo $$n))
DEPLOY_WITH_HDWOLFI =$(if $(filter 1 ON on YES yes TRUE true,$(HDWOLFI)),ON,OFF)
VCPKG_BASELINE := $(shell sed -n 's/.*"builtin-baseline": *"\([0-9a-f]*\)".*/\1/p' vcpkg.json)
DOCKER_TTY := $(shell [ -t 0 ] && echo -t)

.PHONY: all help info check-deps configure build clean rebuild debug release install run \
	deploy deploy-image deploy-native deploy-clean update-hdwolfi

all: build

help:
	@echo "=== wolfi-editor Build System ==="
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
	@echo "  run            - Build and run wolfi-editor"
	@echo "  info           - Show detected environment"
	@echo "  deploy         - Build the portable release package in Docker (-> $(DEPLOY_DIST_DIR)/)"
	@echo "  deploy-native  - Same as deploy, but on this host (output needs this host's glibc)"
	@echo "  deploy-clean   - Remove deploy build output (keeps the vcpkg cache in DEPLOY_CACHE)"
	@echo "  update-hdwolfi - Move external/wolfkano to its newest tag and stage it (commit afterwards)"
	@echo ""
	@echo "Variables:"
	@echo "  CONFIG=Debug|Release"
	@echo "  BUILD_DIR=<dir>"
	@echo "  GENERATOR=Ninja|Unix Makefiles"
	@echo "  PRESET=<name>"
	@echo "  JOBS=<number> (also accepts make -j<number>, limits the build and vcpkg)"
	@echo "  VCPKG_ROOT=/path/to/vcpkg"
	@echo ""
	@echo "Deploy variables:"
	@echo "  HDWOLFI=0|1              - bundle the HdWolfi render plugin (external/wolfkano submodule)"
	@echo "  DEPLOY_FORMAT=AppImage|TXZ"
	@echo "  DEPLOY_CACHE=<dir>       - persistent vcpkg cache for container builds"
	@echo "  DEPLOY_GB_PER_JOB=<n>    - RAM budget per compile job when JOBS is not set (default 5)"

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
ifeq ($(UNAME_S),Linux)
	@"$(CONFIGURE_BUILD_DIR)/wolfi-editor.sh"
else
	@if [ -x "$(CONFIGURE_BUILD_DIR)/$(CONFIG)/wolfi-editor$(EXE_EXT)" ]; then \
		"$(CONFIGURE_BUILD_DIR)/$(CONFIG)/wolfi-editor$(EXE_EXT)"; \
	else \
		"$(CONFIGURE_BUILD_DIR)/wolfi-editor$(EXE_EXT)"; \
	fi
endif

# Portable release package. The Docker image pins glibc 2.28 + gcc-toolset so the
# result runs on practically every current Linux distribution (deploy/linux/Dockerfile).
ifeq ($(OS),Windows_NT)
deploy: deploy-native
else
deploy: deploy-image
	@mkdir -p "$(DEPLOY_CACHE)/vcpkg-archives" "$(DEPLOY_CACHE)/vcpkg-downloads" "$(DEPLOY_CACHE)/home"
	docker run --rm -i $(DOCKER_TTY) \
		-u "$$(id -u):$$(id -g)" \
		-v "$(CURDIR)":/src \
		-v "$(DEPLOY_CACHE)":/cache \
		-w /src \
		$(DEPLOY_IMAGE):$(VCPKG_BASELINE) \
		make deploy-native \
			HDWOLFI="$(HDWOLFI)" DEPLOY_FORMAT="$(DEPLOY_FORMAT)" \
			DEPLOY_BUILD_DIR="$(DEPLOY_BUILD_DIR)" DEPLOY_DIST_DIR="$(DEPLOY_DIST_DIR)" \
			JOBS="$(DEPLOY_JOBS)"
endif

deploy-image:
	@command -v docker >/dev/null 2>&1 || (echo "Error: docker not found (use 'make deploy-native' to build on the host)" && exit 1)
	docker build --build-arg VCPKG_COMMIT=$(VCPKG_BASELINE) -t $(DEPLOY_IMAGE):$(VCPKG_BASELINE) deploy/linux

deploy-native: check-deps
	@test -n "$(TOOLCHAIN_FILE)" || (echo "Error: VCPKG_ROOT is not set" && exit 1)
	@echo "Configuring deploy build (HdWolfi: $(DEPLOY_WITH_HDWOLFI), jobs: $(DEPLOY_JOBS))..."
	VCPKG_MAX_CONCURRENCY=$(DEPLOY_JOBS) CMAKE_BUILD_PARALLEL_LEVEL=$(DEPLOY_JOBS) cmake -S . -B "$(DEPLOY_BUILD_DIR)" \
		-G Ninja \
		-DCMAKE_BUILD_TYPE=Release \
		-DCMAKE_TOOLCHAIN_FILE="$(TOOLCHAIN_FILE)" \
		-DVCPKG_OVERLAY_TRIPLETS="$(CURDIR)/deploy/triplets" \
		-DVCPKG_OVERLAY_PORTS="$(CURDIR)/deploy/vcpkg-ports" \
		-DVCPKG_TARGET_TRIPLET=$(DEPLOY_TRIPLET) \
		-DVCPKG_MANIFEST_FEATURES=deploy \
		-DWOLFI_PORTABLE=ON \
		-DWOLFI_WITH_HDWOLFI=$(DEPLOY_WITH_HDWOLFI)
	VCPKG_MAX_CONCURRENCY=$(DEPLOY_JOBS) CMAKE_BUILD_PARALLEL_LEVEL=$(DEPLOY_JOBS) cmake --build "$(DEPLOY_BUILD_DIR)" --parallel $(DEPLOY_JOBS)
	cmake -E rm -rf "$(DEPLOY_BUILD_DIR)/package"
	cpack --config "$(DEPLOY_BUILD_DIR)/CPackConfig.cmake" -G $(DEPLOY_FORMAT) -B "$(DEPLOY_BUILD_DIR)/package"
	@mkdir -p "$(DEPLOY_DIST_DIR)"
	@find "$(DEPLOY_BUILD_DIR)/package" -maxdepth 1 -type f -name 'wolfi-editor-*' \
		-exec cp -f {} "$(DEPLOY_DIST_DIR)/" \; -exec ls -lh {} \;

deploy-clean:
	cmake -E rm -rf "$(DEPLOY_BUILD_DIR)" "$(DEPLOY_DIST_DIR)"

# Point the HdWolfi submodule at wolfkano's newest tag (version-sorted, a
# release ranks above its -rc/-beta tags) and stage it. LFS smudging is skipped:
# the plugin build doesn't need wolfkano's LFS test scenes.
update-hdwolfi: export GIT_LFS_SKIP_SMUDGE = 1
update-hdwolfi:
	@git submodule update --init external/wolfkano
	@if [ -n "$$(git -C external/wolfkano status --porcelain)" ]; then \
		echo "Error: external/wolfkano has local changes; commit or discard them first"; exit 1; \
	fi
	@git -C external/wolfkano fetch --tags --force --quiet origin
	@old=$$(git -C external/wolfkano describe --tags --always); \
	new=$$(git -C external/wolfkano -c versionsort.suffix=- tag --sort=-v:refname | head -n 1); \
	if [ -z "$$new" ]; then echo "Error: wolfkano has no tags"; exit 1; fi; \
	git -C external/wolfkano checkout --quiet "$$new" && \
	git add external/wolfkano && \
	if [ "$$old" = "$$new" ]; then \
		echo "HdWolfi is already at the newest tag ($$new)"; \
	else \
		echo "HdWolfi: $$old -> $$new (staged; commit to pin it)"; \
	fi
