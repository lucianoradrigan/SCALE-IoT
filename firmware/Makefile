CC ?= cc
CFLAGS ?= -std=c11 -Wall -Wextra -Werror -pedantic -O2
CPPFLAGS += -Iinclude -Icomponents/signal_source -Icomponents/sensor -Icomponents/sd
LDLIBS += -lm
HEADERS = $(shell find include components platforms/host -name "*.h")
OBJ = components/concentrator/fleet_gateway.c components/mcu/storage/fw_sd_spool.c components/mcu/coordinator/fw_communications.c components/mcu/storage/fw_sd_record.c components/mcu/storage/fw_sd_spi.c components/mcu/coordinator/mcu_controller.c components/radio/wifi_station.c components/radio/mqtt_session.c components/radio/virtual_medium.c components/mcu/storage/checkpoint.c components/sensor/bmi270_profile.c components/mcu/protocol/fw_protobuf.c components/mcu/instrumentation/energy_model.c components/mcu/instrumentation/device_clock.c components/mcu/protocol/config_service.c components/mcu/coordinator/power_policy.c components/radio/radio_link.c components/mcu/acquisition/acquisition.c components/mcu/acquisition/bmi270_min.c components/mcu/coordinator/fw_app.c components/mcu/protocol/fw_packets.c components/mcu/dsp/nebulaedge_features.c components/mcu/dsp/nebulaedge_features_int.c components/mcu/protocol/fw_control.c
.PHONY: all test clean parity scenario
all: test
tests/test_fw: $(OBJ) tests/test_fw.c tests/mock_hal.c tests/mock_hal.h $(HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Itests $(OBJ) tests/mock_hal.c tests/test_fw.c -o $@ $(LDLIBS)
tests/test_config: $(OBJ) tests/test_config.c tests/mock_hal.c tests/mock_hal.h $(HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Itests $(OBJ) tests/mock_hal.c tests/test_config.c -o $@ $(LDLIBS)
test: tests/test_fleet_gateway tests/test_store_forward tests/test_sd_spi tests/test_proto_policy tests/test_mcu_controller tests/test_wifi_mqtt persistence-test tests/test_radio_power tests/test_fw tests/test_config tests/test_p0 tests/test_services tests/test_inertial_pipeline tests/test_bmi270_ranges tests/test_features_int
	./tests/test_fleet_gateway
	./tests/test_store_forward
	./tests/test_sd_spi
	./tests/test_proto_policy
	./tests/test_mcu_controller
	./tests/test_wifi_mqtt
	./tests/test_radio_power
	./tests/test_fw
	./tests/test_config
	./tests/test_p0
	./tests/test_services
	./tests/test_inertial_pipeline
	./tests/test_bmi270_ranges
	./tests/test_features_int
clean:
	rm -f platforms/host/gateway_host tests/test_fleet_gateway tests/test_store_forward tests/test_sd_spi platforms/host/policy_sleep_scenario tests/test_proto_policy tests/test_mcu_controller platforms/host/network_scenario tests/test_wifi_mqtt tests/checkpoint_restart tests/test_radio_power tests/test_fw tests/test_config tests/test_p0 tests/test_services tests/gateway_roundtrip tests/test_inertial_pipeline tests/test_bmi270_ranges tests/test_features_int platforms/host/scenario platforms/host/pipeline_demo

HOST = platforms/host/store_forward.c components/sd/sd_spi_model.c platforms/host/sd_node.c components/signal_source/inertial_regressor.c components/sensor/sensor.c platforms/host/radio.c platforms/host/hal_host.c platforms/host/fleet.c platforms/host/checkpoint_file.c platforms/host/network.c
tests/test_p0: $(OBJ) $(HOST) tests/test_p0.c components/mcu/inference/ml_backend.c $(HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iplatforms/host $(OBJ) $(HOST) components/mcu/inference/ml_backend.c tests/test_p0.c -o $@ $(LDLIBS)
platforms/host/scenario: $(OBJ) $(HOST) platforms/host/scenario.c $(HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iplatforms/host $(OBJ) $(HOST) platforms/host/scenario.c -o $@ $(LDLIBS)
scenario: platforms/host/scenario
	./platforms/host/scenario 2
parity:
	python3 tests/compare_features_python.py
	python3 tools/test_regressor_reference.py

tests/test_services: $(OBJ) $(HOST) tests/test_services.c $(HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iplatforms/host $(OBJ) $(HOST) tests/test_services.c -o $@ $(LDLIBS)

PYTHON ?= python3
.PHONY: gateway-test
tests/gateway_roundtrip: $(OBJ) $(HOST) tests/gateway_roundtrip.c $(HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iplatforms/host $(OBJ) $(HOST) tests/gateway_roundtrip.c -o $@ $(LDLIBS)
gateway-test: tests/gateway_roundtrip
	PYTHONDONTWRITEBYTECODE=1 $(PYTHON) tests/test_gateway_codec.py

tests/test_inertial_pipeline: $(OBJ) $(HOST) tests/test_inertial_pipeline.c $(HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iplatforms/host $(OBJ) $(HOST) tests/test_inertial_pipeline.c -o $@ $(LDLIBS)

.PHONY: pipeline-demo proto-fields
platforms/host/pipeline_demo: $(OBJ) $(HOST) platforms/host/pipeline_demo.c $(HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iplatforms/host $(OBJ) $(HOST) platforms/host/pipeline_demo.c -o $@ $(LDLIBS)
pipeline-demo: platforms/host/pipeline_demo
	./platforms/host/pipeline_demo
proto-fields:
	python3 tools/generate_proto_fields.py

include/fw_proto_fields.h: reference/schema_orig.proto contracts/mcu_policy.proto tools/generate_proto_fields.py
	python3 tools/generate_proto_fields.py

.PHONY: range-sweep
tests/test_bmi270_ranges: $(OBJ) $(HOST) tests/test_bmi270_ranges.c $(HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iplatforms/host $(OBJ) $(HOST) tests/test_bmi270_ranges.c -o $@ $(LDLIBS)
tests/test_features_int: $(OBJ) $(HOST) components/signal_source/inertial_training_profiles.c tests/test_features_int.c $(HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iplatforms/host $(OBJ) $(HOST) components/signal_source/inertial_training_profiles.c tests/test_features_int.c -o $@ $(LDLIBS)
range-sweep: tests/test_bmi270_ranges
	./tests/test_bmi270_ranges --csv

tests/test_radio_power: $(OBJ) $(HOST) tests/test_radio_power.c $(HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iplatforms/host $(OBJ) $(HOST) tests/test_radio_power.c -o $@ $(LDLIBS)

tests/checkpoint_restart: $(OBJ) $(HOST) tests/checkpoint_restart.c $(HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iplatforms/host $(OBJ) $(HOST) tests/checkpoint_restart.c -o $@ $(LDLIBS)
.PHONY: persistence-test
persistence-test: tests/checkpoint_restart
	python3 tests/test_checkpoint_restart.py

tests/test_wifi_mqtt: $(OBJ) $(HOST) tests/test_wifi_mqtt.c $(HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iplatforms/host $(OBJ) $(HOST) tests/test_wifi_mqtt.c -o $@ $(LDLIBS)

platforms/host/network_scenario: $(OBJ) $(HOST) platforms/host/network_scenario.c $(HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iplatforms/host $(OBJ) $(HOST) platforms/host/network_scenario.c -o $@ $(LDLIBS)
.PHONY: network-scenarios
network-scenarios: platforms/host/network_scenario
	python3 tools/run_network_scenarios.py

ml/generate_dataset: $(OBJ) $(HOST) components/signal_source/inertial_training_profiles.c ml/generate_dataset.c $(HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iplatforms/host $(OBJ) $(HOST) components/signal_source/inertial_training_profiles.c ml/generate_dataset.c -o $@ $(LDLIBS)

ML_PYTHON ?= python3
.PHONY: ml-build ml-test ml-data ml-train
ml-build:
	cmake -S ml -B build/ml -DCMAKE_BUILD_TYPE=Release
	cmake --build build/ml -j4
ml-test: ml-build
	./build/ml/test_ml
	./build/ml/test_features_int_ml
	PYTHONDONTWRITEBYTECODE=1 $(ML_PYTHON) tests/test_ml_gateway.py
ml-data: ml/generate_dataset
	./ml/generate_dataset > ml/artifacts/dataset.csv
ml-train: ml-data
	PYTHONDONTWRITEBYTECODE=1 $(ML_PYTHON) ml/train_model.py

tests/test_mcu_controller: $(OBJ) $(HOST) tests/test_mcu_controller.c $(HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iplatforms/host $(OBJ) $(HOST) tests/test_mcu_controller.c -o $@ $(LDLIBS)

tests/test_proto_policy: $(OBJ) $(HOST) tests/test_proto_policy.c $(HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iplatforms/host $(OBJ) $(HOST) tests/test_proto_policy.c -o $@ $(LDLIBS)
.PHONY: policy-bindings policy-test
policy-bindings:
	PYTHONDONTWRITEBYTECODE=1 $(PYTHON) tools/generate_policy_bindings.py
	python3 tools/generate_proto_fields.py
policy-test: tests/test_proto_policy
	./tests/test_proto_policy
	PYTHONDONTWRITEBYTECODE=1 $(PYTHON) tests/test_proto_policy.py

platforms/host/policy_sleep_scenario: $(OBJ) $(HOST) platforms/host/policy_sleep_scenario.c $(HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iplatforms/host $(OBJ) $(HOST) platforms/host/policy_sleep_scenario.c -o $@ $(LDLIBS)
.PHONY: policy-sleep-scenario
policy-sleep-scenario: platforms/host/policy_sleep_scenario
	./platforms/host/policy_sleep_scenario > results/policy_sleep_scenario.csv

.PHONY: mcu-mode-report
mcu-mode-report: ml-build
	./build/ml/report_mcu_modes > results/esp32_s3_coordinator_modes.csv

tests/test_sd_spi: $(OBJ) $(HOST) tests/test_sd_spi.c $(HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iplatforms/host $(OBJ) $(HOST) tests/test_sd_spi.c -o $@ $(LDLIBS)
.PHONY: sd-test
sd-test: tests/test_sd_spi
	./tests/test_sd_spi

tests/test_store_forward: $(OBJ) $(HOST) tests/test_store_forward.c $(HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iplatforms/host $(OBJ) $(HOST) tests/test_store_forward.c -o $@ $(LDLIBS)
.PHONY: store-forward-test
store-forward-test: tests/test_store_forward
	./tests/test_store_forward

.PHONY: store-forward-gateway-test
store-forward-gateway-test: tests/test_store_forward
	PYTHONDONTWRITEBYTECODE=1 $(PYTHON) tests/test_store_forward.py

tests/test_fleet_gateway: $(OBJ) $(HOST) tests/test_fleet_gateway.c $(HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iplatforms/host $(OBJ) $(HOST) tests/test_fleet_gateway.c -o $@ $(LDLIBS)
.PHONY: concentrator-test
concentrator-test: tests/test_fleet_gateway
	./tests/test_fleet_gateway

platforms/host/gateway_host: $(OBJ) $(HOST) platforms/host/gateway_host.c $(HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iplatforms/host $(OBJ) $(HOST) platforms/host/gateway_host.c -o $@ $(LDLIBS)

.PHONY: bridge-test
bridge-test: platforms/host/gateway_host tests/test_fleet_gateway
	./tests/test_fleet_gateway
	PYTHONDONTWRITEBYTECODE=1 $(PYTHON) tests/test_mqtt_uplink.py


.PHONY: bridge-ml-test
bridge-ml-test: ml-build platforms/host/gateway_host tests/test_fleet_gateway
	./tests/test_fleet_gateway
	PYTHONDONTWRITEBYTECODE=1 $(PYTHON) tests/test_mqtt_uplink.py --with-ml

DEMO_ARGS ?= all 2 8
.PHONY: demo demo-build
demo-build:
	cmake -S ml -B build/ml -DCMAKE_BUILD_TYPE=Release
	cmake --build build/ml --target firmware_lite_demo -j4
demo: demo-build
	./build/ml/firmware_lite_demo $(DEMO_ARGS)
