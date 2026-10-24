# Shared platforms/host/ESP-IDF TensorFlow Lite Micro reference-kernel build.
set(TF "${ROOT}/third_party/esp-tflite-micro")
set(LITE "${TF}/tensorflow/lite")
set(MICRO "${LITE}/micro")
set(TFLM_SOURCES
    debug_log.cc flatbuffer_utils.cc memory_helpers.cc micro_allocation_info.cc
    micro_allocator.cc micro_context.cc micro_interpreter_context.cc micro_interpreter_graph.cc
    micro_interpreter.cc micro_log.cc micro_op_resolver.cc micro_profiler.cc micro_resource_variable.cc
    micro_time.cc micro_utils.cc system_setup.cc
    tflite_bridge/flatbuffer_conversions_bridge.cc tflite_bridge/micro_error_reporter.cc
    memory_planner/greedy_memory_planner.cc memory_planner/linear_memory_planner.cc
    arena_allocator/non_persistent_arena_buffer_allocator.cc
    arena_allocator/persistent_arena_buffer_allocator.cc arena_allocator/single_arena_buffer_allocator.cc
    kernels/kernel_util.cc kernels/fully_connected.cc kernels/fully_connected_common.cc
    kernels/logistic.cc kernels/logistic_common.cc kernels/softmax.cc kernels/softmax_common.cc
    kernels/quantize.cc kernels/quantize_common.cc kernels/dequantize.cc kernels/dequantize_common.cc)
list(TRANSFORM TFLM_SOURCES PREPEND "${MICRO}/")
list(APPEND TFLM_SOURCES
    "${LITE}/core/c/common.cc" "${LITE}/core/api/flatbuffer_conversions.cc" "${LITE}/core/api/tensor_utils.cc"
    "${LITE}/kernels/kernel_util.cc" "${LITE}/kernels/internal/common.cc"
    "${LITE}/kernels/internal/quantization_util.cc" "${LITE}/kernels/internal/portable_tensor_utils.cc"
    "${LITE}/kernels/internal/tensor_utils.cc" "${LITE}/kernels/internal/tensor_ctypes.cc"
    "${LITE}/kernels/internal/reference/portable_tensor_utils.cc"
    "${TF}/tensorflow/compiler/mlir/lite/core/api/error_reporter.cc"
    "${TF}/tensorflow/compiler/mlir/lite/schema/schema_utils.cc")
add_library(nebula_tflm STATIC ${TFLM_SOURCES})
target_include_directories(nebula_tflm SYSTEM PUBLIC "${TF}" "${TF}/third_party/flatbuffers/include"
    "${TF}/third_party/gemmlowp" "${TF}/third_party/ruy")
target_compile_definitions(nebula_tflm PUBLIC TF_LITE_STATIC_MEMORY TF_LITE_DISABLE_X86_NEON)
target_compile_options(nebula_tflm PRIVATE -fno-exceptions -fno-rtti -ffunction-sections -fdata-sections)
add_library(nebula_model STATIC "${ROOT}/support/tflm/ml_tflm.cc" "${ROOT}/ml/artifacts/trained_model.c")
target_include_directories(nebula_model PUBLIC "${ROOT}/include" "${ROOT}/ml/artifacts")
target_link_libraries(nebula_model PUBLIC nebula_tflm m)
target_compile_options(nebula_model PRIVATE -Wall -Wextra -Werror)

target_compile_options(nebula_model PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-fno-rtti> $<$<COMPILE_LANGUAGE:CXX>:-fno-exceptions>)
