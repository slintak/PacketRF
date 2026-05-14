SHELL := /usr/bin/env bash
.SHELLFLAGS := -eu -o pipefail -c

BOARD ?= rfbb-a
BUILD ?= debug
JOBS ?= 8
ADMIN_KEY ?= default
URI ?=
CMD ?=
PICO_SERIAL ?=
SCENARIO ?=
HIL_CONFIG_DIR ?= tools/hil/tests/config
HIL_TEST_DIR ?= tools/hil/tests
HIL_ARTIFACTS ?= /tmp/hil-artifacts
HIL_DUT ?=
HIL_FW_IMAGE ?=
HIL_ERASE_MODE ?=
HIL_PYTEST_ARGS ?=
DOCKER_CI_IMAGE ?= packetrf-ci-tools:local

BOARD_CANON := invalid
ifneq (,$(filter $(BOARD),rfbb rfbb-a rfbb_reva baseboard uartcz_rf_baseboard_reva))
BOARD_CANON := rfbb-a
endif
ifneq (,$(filter $(BOARD),pico pico2 rpi_pico2))
BOARD_CANON := pico2
endif

BUILD_CANON := invalid
ifneq (,$(filter $(BUILD),debug release))
BUILD_CANON := $(BUILD)
endif

ifeq ($(BOARD_CANON),invalid)
$(error Unsupported BOARD='$(BOARD)'. Use BOARD=rfbb-a or BOARD=pico2)
endif
ifeq ($(BUILD_CANON),invalid)
$(error Unsupported BUILD='$(BUILD)'. Use BUILD=debug or BUILD=release)
endif

PRESET := packetrf-$(BOARD_CANON)-$(BUILD_CANON)
FLASH_SERIAL_ARG := $(if $(strip $(PICO_SERIAL)),-DFW_PICOTOOL_SERIAL:STRING=$(strip $(PICO_SERIAL)),-UFW_PICOTOOL_SERIAL)
PICOTOOL_SERIAL_ARG := $(if $(strip $(PICO_SERIAL)),--ser $(strip $(PICO_SERIAL)),)
MGMT_ADMIN_ARG := $(if $(strip $(ADMIN_KEY)),--admin-key $(strip $(ADMIN_KEY)),)

.PHONY: help print-vars configure compile flash erase mgmt mgmt-cmd status \
	mgmt-sync \
	bootstrap docs docs-local docker/build docker/run test test-mgmt hil hil-sync clean distclean

help:
	@echo "PacketRF Makefile helper"
	@echo
	@echo "Common:"
	@echo "  make compile                    Build firmware (default BOARD=rfbb-a BUILD=debug)"
	@echo "  make flash                      Configure + build + flash using CMake flash target"
	@echo "  make erase                      Erase device flash using picotool"
	@echo "  make mgmt                       Open interactive mgmt shell (auto URI detect)"
	@echo "  make status                     Quick system status via mgmt"
	@echo "  make docs                       Build docs via CMake workflow preset"
	@echo "  make docs-local                 Alias for make docs"
	@echo "  make docker/build               Build local CI tools Docker image ($(DOCKER_CI_IMAGE))"
	@echo "  make docker/run                 Start shell in CI tools container mounted to this repo"
	@echo "  make test                       Run host tests"
	@echo "  make test-mgmt                  Run tools/mgmt unit tests"
	@echo "  make hil                        Run all active HIL scenarios"
	@echo "  make hil SCENARIO=full-single-dut  Run one HIL scenario"
	@echo
	@echo "Board/build selection:"
	@echo "  make <target> BOARD=rfbb-a      RF Baseboard Rev A (default)"
	@echo "  make <target> BOARD=pico2       Raspberry Pi Pico 2"
	@echo "  make <target> BUILD=release     Use release preset"
	@echo
	@echo "Useful overrides:"
	@echo "  PICO_SERIAL=<serial>            Passed to configure and picotool (--ser)"
	@echo "  URI=<mgmt-uri>                  Override mgmt auto-detected URI"
	@echo "  CMD='<args>'                    Used by make mgmt-cmd"
	@echo "  ADMIN_KEY=<name>                Used by make bootstrap (default: $(ADMIN_KEY))"
	@echo "  HIL_CONFIG_DIR=<path>           Scenario config dir with devices.yaml/lab.yaml/scenarios/"
	@echo "  HIL_DUT=<name>                  Optional DUT alias override for HIL run"
	@echo "  HIL_FW_IMAGE=<path>             Optional FW image override for HIL run"
	@echo "  HIL_ERASE_MODE=all|range|none   Optional erase mode override for HIL run"
	@echo "  HIL_PYTEST_ARGS='<args>'        Extra pytest args for HIL run"

print-vars:
	@echo "BOARD=$(BOARD)"
	@echo "BOARD_CANON=$(BOARD_CANON)"
	@echo "BUILD=$(BUILD)"
	@echo "BUILD_CANON=$(BUILD_CANON)"
	@echo "PRESET=$(PRESET)"
	@echo "PICO_SERIAL=$(PICO_SERIAL)"
	@echo "URI=$(URI)"
	@echo "JOBS=$(JOBS)"
	@echo "SCENARIO=$(SCENARIO)"
	@echo "HIL_CONFIG_DIR=$(HIL_CONFIG_DIR)"
	@echo "HIL_TEST_DIR=$(HIL_TEST_DIR)"
	@echo "HIL_ARTIFACTS=$(HIL_ARTIFACTS)"
	@echo "HIL_DUT=$(HIL_DUT)"
	@echo "HIL_FW_IMAGE=$(HIL_FW_IMAGE)"
	@echo "HIL_ERASE_MODE=$(HIL_ERASE_MODE)"
	@echo "HIL_PYTEST_ARGS=$(HIL_PYTEST_ARGS)"

configure:
	cmake --preset $(PRESET) $(FLASH_SERIAL_ARG)

compile: configure
	cmake --build --preset $(PRESET) --target packetrf_fw -j$(JOBS)

flash: configure
	cmake --build --preset $(PRESET) --target flash -j$(JOBS)

erase:
	picotool erase -a -f $(PICOTOOL_SERIAL_ARG)

mgmt:
	@$(MAKE) mgmt-sync
	@uri="$${URI:-}"; \
	if [[ -z "$$uri" ]]; then \
		if compgen -G "/dev/serial/by-id/usb-PacketRF_PacketRF_*if00" > /dev/null; then \
			port="$$(ls -1 /dev/serial/by-id/usb-PacketRF_PacketRF_*if00 | head -n1)"; \
			port="$$(readlink -f "$$port")"; \
		elif compgen -G "/dev/ttyACM*" > /dev/null; then \
			port="$$(ls -1 /dev/ttyACM* | head -n1)"; \
		elif compgen -G "/dev/ttyUSB*" > /dev/null; then \
			port="$$(ls -1 /dev/ttyUSB* | head -n1)"; \
		else \
			echo "No PacketRF serial device found. Connect device or pass URI=..."; \
			exit 1; \
		fi; \
		uri="serial:$$port:115200"; \
	fi; \
	echo "Using mgmt URI: $$uri"; \
	uv run --project tools/mgmt prf-mgmt --uri "$$uri" $(MGMT_ADMIN_ARG) shell

mgmt-cmd:
	@$(MAKE) mgmt-sync
	@if [[ -z "$(strip $(CMD))" ]]; then \
		echo "Usage: make mgmt-cmd CMD='system status' [URI=...]"; \
		exit 1; \
	fi
	@uri="$${URI:-}"; \
	if [[ -z "$$uri" ]]; then \
		if compgen -G "/dev/serial/by-id/usb-PacketRF_PacketRF_*if00" > /dev/null; then \
			port="$$(ls -1 /dev/serial/by-id/usb-PacketRF_PacketRF_*if00 | head -n1)"; \
			port="$$(readlink -f "$$port")"; \
		elif compgen -G "/dev/ttyACM*" > /dev/null; then \
			port="$$(ls -1 /dev/ttyACM* | head -n1)"; \
		elif compgen -G "/dev/ttyUSB*" > /dev/null; then \
			port="$$(ls -1 /dev/ttyUSB* | head -n1)"; \
		else \
			echo "No PacketRF serial device found. Connect device or pass URI=..."; \
			exit 1; \
		fi; \
		uri="serial:$$port:115200"; \
	fi; \
	echo "Using mgmt URI: $$uri"; \
	uv run --project tools/mgmt prf-mgmt --uri "$$uri" $(MGMT_ADMIN_ARG) $(CMD)

status:
	$(MAKE) mgmt-cmd CMD="system status" URI="$(URI)"

bootstrap:
	@$(MAKE) mgmt-sync
	@if [[ -z "$(strip $(CODE))" ]]; then \
		echo "Usage: make bootstrap CODE=0110 [URI=...] [ADMIN_KEY=$(ADMIN_KEY)]"; \
		exit 1; \
	fi
	@uri="$${URI:-}"; \
	if [[ -z "$$uri" ]]; then \
		if compgen -G "/dev/serial/by-id/usb-PacketRF_PacketRF_*if00" > /dev/null; then \
			port="$$(ls -1 /dev/serial/by-id/usb-PacketRF_PacketRF_*if00 | head -n1)"; \
			port="$$(readlink -f "$$port")"; \
		elif compgen -G "/dev/ttyACM*" > /dev/null; then \
			port="$$(ls -1 /dev/ttyACM* | head -n1)"; \
		elif compgen -G "/dev/ttyUSB*" > /dev/null; then \
			port="$$(ls -1 /dev/ttyUSB* | head -n1)"; \
		else \
			echo "No PacketRF serial device found. Connect device or pass URI=..."; \
			exit 1; \
		fi; \
		uri="serial:$$port:115200"; \
	fi; \
	echo "Using mgmt URI: $$uri"; \
	uv run --project tools/mgmt prf-mgmt --uri "$$uri" --admin-key "$(ADMIN_KEY)" bootstrap "$(CODE)"

docs:
	cmake --workflow --preset docs

docs-local:
	$(MAKE) docs

docker/build:
	docker build -f docker/Dockerfile.ci-tools -t $(DOCKER_CI_IMAGE) .

docker/run:
	docker run --rm -it \
		--user "$$(id -u):$$(id -g)" \
		--volume "$(CURDIR):$(CURDIR)" \
		--workdir "$(CURDIR)" \
		$(DOCKER_CI_IMAGE) \
		bash

test:
	cmake --workflow --preset tests

test-mgmt:
	@$(MAKE) mgmt-sync
	uv run --project tools/mgmt pytest -q -c tools/mgmt/pyproject.toml tools/mgmt/tests

hil-sync:
	UV_CACHE_DIR=/tmp/uv-cache uv sync --project tools/hil --extra dev

hil:
	@if [[ "$(HIL_SKIP_SYNC)" != "1" ]]; then \
		$(MAKE) hil-sync; \
	else \
		echo "Skipping hil-sync (HIL_SKIP_SYNC=1)"; \
	fi
	@config_dir="$(HIL_CONFIG_DIR)"; \
	if [[ ! -f "$$config_dir/devices.yaml" || ! -f "$$config_dir/lab.yaml" || ! -d "$$config_dir/scenarios" ]]; then \
		echo "No valid HIL scenario config dir found."; \
		echo "Expected files under HIL_CONFIG_DIR=$(HIL_CONFIG_DIR)."; \
		if [[ -f "$$config_dir/devices.example.yaml" && -f "$$config_dir/lab.example.yaml" ]]; then \
			echo "Found *.example.yaml files. Create local files first:"; \
			echo "  cp $$config_dir/devices.example.yaml $$config_dir/devices.yaml"; \
			echo "  cp $$config_dir/lab.example.yaml $$config_dir/lab.yaml"; \
			echo "  cp $$config_dir/scenarios/full-single-dut.example.yaml $$config_dir/scenarios/full-single-dut.yaml"; \
		fi; \
		exit 1; \
	fi; \
	extra_args=(); \
	if [[ -n "$(strip $(HIL_DUT))" ]]; then extra_args+=(--dut "$(strip $(HIL_DUT))"); fi; \
	if [[ -n "$(strip $(HIL_FW_IMAGE))" ]]; then extra_args+=(--fw-image "$(strip $(HIL_FW_IMAGE))"); fi; \
	if [[ -n "$(strip $(HIL_ERASE_MODE))" ]]; then extra_args+=(--erase-mode "$(strip $(HIL_ERASE_MODE))"); fi; \
	if [[ -n "$(strip $(HIL_PYTEST_ARGS))" ]]; then read -r -a user_pytest_args <<< "$(strip $(HIL_PYTEST_ARGS))"; else user_pytest_args=(); fi; \
	run_scenario() { \
		local scenario_name="$$1"; \
		echo "=== HIL scenario: $$scenario_name (config: $$config_dir) ==="; \
		UV_CACHE_DIR=/tmp/uv-cache uv run --project tools/hil pytest -q "$(HIL_TEST_DIR)" \
			--scenario-config-dir "$$config_dir" \
			--scenario "$$scenario_name" \
			--hil-artifacts "$(HIL_ARTIFACTS)" \
			"$${extra_args[@]}" \
			"$${user_pytest_args[@]}"; \
	}; \
	if [[ -n "$(strip $(SCENARIO))" ]]; then \
		run_scenario "$(strip $(SCENARIO))"; \
		exit $$?; \
	fi; \
	mapfile -t scenarios < <( \
		find "$$config_dir/scenarios" -maxdepth 1 -type f -name "*.yaml" ! -name "*.example.yaml" -print | sort \
			| while IFS= read -r file; do \
				if grep -Eq '^[[:space:]]*enabled:[[:space:]]*false([[:space:]]*#.*)?$$' "$$file"; then \
					continue; \
				fi; \
			basename "$$file" .yaml; \
		done \
	); \
	if [[ "$${#scenarios[@]}" -eq 0 ]]; then \
		echo "No active scenarios found in $$config_dir/scenarios."; \
		echo "Set SCENARIO=<name> or mark at least one scenario with enabled: true."; \
		exit 1; \
	fi; \
	status=0; \
	for scenario_name in "$${scenarios[@]}"; do \
		if ! run_scenario "$$scenario_name"; then \
			status=$$?; \
			echo "Scenario '$$scenario_name' failed with exit code $$status"; \
			break; \
		fi; \
	done; \
	exit $$status

mgmt-sync:
	uv sync --project tools/mgmt --extra dev

clean:
	@if [[ -d "build-$(PRESET)" ]]; then \
		cmake --build --preset $(PRESET) --target clean; \
	else \
		echo "No build directory for preset $(PRESET) yet."; \
	fi

distclean:
	rm -rf build-packetrf-rfbb-a-debug build-packetrf-rfbb-a-release \
		build-packetrf-pico2-debug build-packetrf-pico2-release \
		build-host-tests build-host-docs
