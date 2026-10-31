set(ROOT "${CMAKE_CURRENT_LIST_DIR}/../../..")
idf_component_register(SRCS "app_main.c" "virtual_hal.c"
    "${ROOT}/components/signal_source/inertial_regressor.c" "${ROOT}/components/signal_source/inertial_training_profiles.c"
    "${ROOT}/components/sensor/sensor.c" "${ROOT}/components/sensor/bmi270_profile.c" "${ROOT}/components/mcu/acquisition/bmi270_min.c"
    "${ROOT}/components/mcu/protocol/config_service.c" "${ROOT}/components/mcu/protocol/fw_control.c" "${ROOT}/components/mcu/acquisition/acquisition.c" "${ROOT}/components/mcu/coordinator/mcu_controller.c" "${ROOT}/components/mcu/coordinator/power_policy.c" "${ROOT}/components/mcu/storage/fw_sd_spool.c" "${ROOT}/components/mcu/coordinator/fw_communications.c" "${ROOT}/components/mcu/storage/fw_sd_record.c" "${ROOT}/components/mcu/storage/fw_sd_spi.c" "${ROOT}/components/mcu/coordinator/fw_app.c" "${ROOT}/components/mcu/protocol/fw_protobuf.c" "${ROOT}/components/mcu/protocol/fw_packets.c"
    "${ROOT}/components/mcu/instrumentation/device_clock.c" "${ROOT}/components/mcu/dsp/nebulaedge_features.c"
    "${ROOT}/components/mcu/dsp/nebulaedge_features_int.c"
    INCLUDE_DIRS "${ROOT}/include" "${ROOT}/components/signal_source" "${ROOT}/components/sensor" "${ROOT}/components/sd" "${ROOT}/platforms/host" "${ROOT}/ml/artifacts"
    REQUIRES esp_timer esp_hw_support)
include("${ROOT}/ml/tflm_library.cmake")
target_link_libraries(${COMPONENT_LIB} PUBLIC nebula_model)
