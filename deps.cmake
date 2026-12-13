# Pin the binary distribution and model to exact bytes. Subsequent builds work offline.
function(fetch_verified filename url digest)
  set(dest "${CMAKE_BINARY_DIR}/${filename}")
  if(EXISTS "${dest}")
    file(SHA256 "${dest}" actual)
    if(actual STREQUAL digest)
      return()
    endif()
  endif()
  file(DOWNLOAD "${url}" "${dest}" EXPECTED_HASH "SHA256=${digest}" TLS_VERIFY ON TIMEOUT 120)
endfunction()

if(NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|amd64|AMD64)$")
  message(FATAL_ERROR "The bundled ONNX Runtime is for Linux x86-64.")
endif()
set(ort_name onnxruntime-linux-x64-1.22.0)
set(ort_dir "${CMAKE_BINARY_DIR}/${ort_name}")
fetch_verified(ort.tgz "https://github.com/microsoft/onnxruntime/releases/download/v1.22.0/${ort_name}.tgz"
  8344d55f93d5bc5021ce342db50f62079daf39aaafb5d311a451846228be49b3)
if(NOT EXISTS "${ort_dir}/lib/libonnxruntime.so.1")
  file(ARCHIVE_EXTRACT INPUT "${CMAKE_BINARY_DIR}/ort.tgz" DESTINATION "${CMAKE_BINARY_DIR}")
endif()
add_library(ort SHARED IMPORTED)
set_target_properties(ort PROPERTIES IMPORTED_LOCATION "${ort_dir}/lib/libonnxruntime.so.1"
  INTERFACE_INCLUDE_DIRECTORIES "${ort_dir}/include")

fetch_verified(selfie_segmentation.onnx
  "https://raw.githubusercontent.com/royshil/obs-backgroundremoval/3f8bc140e1c900903596a4769d59e966740b10c7/data/models/selfie_segmentation.onnx"
  1511ab5564cb0ae179cba9bcad6ad931003ccc71656f11fd270967023678c6a5)
set(model "${CMAKE_BINARY_DIR}/selfie_segmentation.onnx")
set_source_files_properties("${model}" PROPERTIES QT_RESOURCE_ALIAS selfie.onnx)

# Convert from the same model for both paths. No Python or GPU SDK is required.
set(ncnn_name ncnn-20260526-ubuntu-2404-shared)
set(ncnn_dir "${CMAKE_BINARY_DIR}/${ncnn_name}")
fetch_verified(ncnn.zip "https://github.com/Tencent/ncnn/releases/download/20260526/${ncnn_name}.zip"
  6f003ab9394921fe7090932151b144ad53b1855971429a78b8cf4a5dbc6ba23e)
if(NOT EXISTS "${ncnn_dir}/lib/libncnn.so.1.0.20260526")
  file(ARCHIVE_EXTRACT INPUT "${CMAKE_BINARY_DIR}/ncnn.zip" DESTINATION "${CMAKE_BINARY_DIR}")
endif()
add_library(ncnn SHARED IMPORTED)
set_target_properties(ncnn PROPERTIES IMPORTED_LOCATION "${ncnn_dir}/lib/libncnn.so.1.0.20260526"
  INTERFACE_INCLUDE_DIRECTORIES "${ncnn_dir}/include/ncnn")

set(converter "${CMAKE_BINARY_DIR}/pnnx-20260526-linux/pnnx")
fetch_verified(pnnx.zip "https://github.com/pnnx/pnnx/releases/download/20260526/pnnx-20260526-linux.zip"
  dde08ce2e2e1744a4ddce576910b451a860663af91d2aeed0d21ebee4fa69955)
if(NOT EXISTS "${converter}")
  file(ARCHIVE_EXTRACT INPUT "${CMAKE_BINARY_DIR}/pnnx.zip" DESTINATION "${CMAKE_BINARY_DIR}")
endif()
set(base "${CMAKE_BINARY_DIR}/selfie_segmentation.ncnn")
if(NOT EXISTS "${base}.param" OR NOT EXISTS "${base}.bin" OR "${model}" IS_NEWER_THAN "${base}.bin")
  execute_process(COMMAND "${converter}" selfie_segmentation.onnx "inputshape=[1,256,256,3]" fp16=0
    WORKING_DIRECTORY "${CMAKE_BINARY_DIR}" OUTPUT_QUIET ERROR_FILE "${CMAKE_BINARY_DIR}/pnnx.log"
    COMMAND_ERROR_IS_FATAL ANY)
endif()
# ncnn accepts planar RGB and returns a flat mask. Bypass the two NHWC adapters.
file(READ "${base}.param" graph)
if(NOT graph MATCHES "173 208" OR NOT graph MATCHES "permute_94" OR NOT graph MATCHES "reshape_95")
  message(FATAL_ERROR "Unexpected converter output. Inspect the input/output tensors.")
endif()
string(REPLACE "173 208" "171 206" graph "${graph}")
string(REGEX REPLACE "(Permute|Reshape)[^\n]*\n" "" graph "${graph}")
string(REPLACE "1 1 1 2 0=16" "1 1 in0 2 0=16" graph "${graph}")
string(REPLACE "1 1 205 206" "1 1 205 out0" graph "${graph}")
# Each squeeze block pools its entire feature map. Use the parallel Vulkan
# reduction instead of a single work item walking up to 128 x 128 values.
string(REGEX REPLACE "(Pooling +avgpool2d_[0-9]+ +1 1 [0-9]+ [0-9]+) [^\n]*" "\\1 0=1 4=1" graph "${graph}")
file(CONFIGURE OUTPUT "${CMAKE_BINARY_DIR}/gpu.param" CONTENT "@graph@" @ONLY)
set_source_files_properties("${CMAKE_BINARY_DIR}/gpu.param" PROPERTIES QT_RESOURCE_ALIAS gpu.param)
set_source_files_properties("${base}.bin" PROPERTIES QT_RESOURCE_ALIAS gpu.bin)

# Keep the separate RVM model files out of the executable. Conversion is
# build-only, using the system ONNX module or an isolated uv environment.
fetch_verified(rvm_mobilenetv3_fp32.onnx
  "https://github.com/PeterL1n/RobustVideoMatting/releases/download/v1.0.0/rvm_mobilenetv3_fp32.onnx"
  88d4531297118f595bf2fd60f6f566aec2e559393802d1f436c380f0cbbd2828)
fetch_verified(rvm-LICENSE.txt
  "https://raw.githubusercontent.com/PeterL1n/RobustVideoMatting/v1.0.0/LICENSE"
  8b1ba204bb69a0ade2bfcf65ef294a920f6bb361b317dba43c7ef29d96332b9b)
set(studio "${CMAKE_BINARY_DIR}/models/studio.ncnn")
set(prepare "${CMAKE_SOURCE_DIR}/bin/prepare-studio.py")
set(rvm "${CMAKE_BINARY_DIR}/rvm_mobilenetv3_fp32.onnx")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${prepare}")
if(NOT EXISTS "${studio}.param" OR NOT EXISTS "${studio}.bin" OR
   "${prepare}" IS_NEWER_THAN "${studio}.bin" OR "${rvm}" IS_NEWER_THAN "${studio}.bin")
  find_package(Python3 REQUIRED COMPONENTS Interpreter)
  set(python "${Python3_EXECUTABLE}")
  execute_process(COMMAND ${python} -c "import onnx" ERROR_QUIET RESULT_VARIABLE missing_onnx)
  if(missing_onnx)
    find_program(uv uv REQUIRED)
    set(python "${uv}" run --no-project --with onnx==1.23.2 python)
  endif()
  file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/models")
  execute_process(COMMAND ${python} "${prepare}" "${rvm}" studio.onnx
    WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/models" COMMAND_ERROR_IS_FATAL ANY)
  execute_process(COMMAND "${converter}" studio.onnx fp16=0
    WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/models" OUTPUT_QUIET ERROR_FILE "${CMAKE_BINARY_DIR}/studio.log"
    COMMAND_ERROR_IS_FATAL ANY)
endif()
