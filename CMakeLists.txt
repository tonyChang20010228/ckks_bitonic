cmake_minimum_required(VERSION 3.16)
project(cp_knn_exec CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# 1. Subproject
add_subdirectory(openfhe-source openfhe-build)

# 2. Detect Targets
set(OPENFHE_PKE_TARGET "")
set(OPENFHE_CORE_TARGET "")
set(OPENFHE_BINFHE_TARGET "") # 新增

if(TARGET OpenFHE::pke)
    set(OPENFHE_PKE_TARGET OpenFHE::pke)
endif()
if(TARGET OPENFHEpke)
    set(OPENFHE_PKE_TARGET OPENFHEpke)
endif()

if(TARGET OpenFHE::core)
    set(OPENFHE_CORE_TARGET OpenFHE::core)
endif()
if(TARGET OPENFHEcore)
    set(OPENFHE_CORE_TARGET OPENFHEcore)
endif()

# 新增偵測 binfhe
if(TARGET OpenFHE::binfhe)
    set(OPENFHE_BINFHE_TARGET OpenFHE::binfhe)
endif()
if(TARGET OPENFHEbinfhe)
    set(OPENFHE_BINFHE_TARGET OPENFHEbinfhe)
endif()

if(NOT OPENFHE_PKE_TARGET OR NOT OPENFHE_CORE_TARGET)
    message(FATAL_ERROR "Could not detect OpenFHE pke/core targets.")
endif()

message(STATUS "Using PKE target: ${OPENFHE_PKE_TARGET}")
message(STATUS "Using CORE target: ${OPENFHE_CORE_TARGET}")
message(STATUS "Using BINFHE target: ${OPENFHE_BINFHE_TARGET}")

# 3. Include Paths
set(OPENFHE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/openfhe-source/src/core/include
    ${CMAKE_BINARY_DIR}/openfhe-build/src/core
    ${CMAKE_SOURCE_DIR}/openfhe-source/src/pke/include
    ${CMAKE_BINARY_DIR}/openfhe-build/src/pke
    ${CMAKE_SOURCE_DIR}/openfhe-source/src/binfhe/include  # <--- Fix: binfhe headers
    ${CMAKE_BINARY_DIR}/openfhe-build/src/binfhe
    ${CMAKE_SOURCE_DIR}/openfhe-source/third-party/cereal/include
)

# 4. Build Targets

# --- Main Executable ---
add_executable(cp_knn_exec
    src/main.cpp
    src/CloudEntities.cpp
    src/KeyManager.cpp
    src/Querist.cpp
)

target_include_directories(cp_knn_exec BEFORE PRIVATE ${OPENFHE_INCLUDE_DIRS})
target_link_libraries(cp_knn_exec PRIVATE
    ${OPENFHE_PKE_TARGET}
    ${OPENFHE_CORE_TARGET}
    ${OPENFHE_BINFHE_TARGET} # <--- Fix: link binfhe
)

# --- SIMD Bitonic top-K on a real data set (input: exp/export_simd_case.py) ---
add_executable(simd_e2e
    exp/simd_e2e.cpp
    src/CloudEntities.cpp
    src/KeyManager.cpp
    src/Querist.cpp
)

target_include_directories(simd_e2e BEFORE PRIVATE ${OPENFHE_INCLUDE_DIRS})
target_link_libraries(simd_e2e PRIVATE
    ${OPENFHE_PKE_TARGET}
    ${OPENFHE_CORE_TARGET}
    ${OPENFHE_BINFHE_TARGET}
)

# --- Test Executable ---
add_executable(test_inner_product src/test_inner_product.cpp)

target_include_directories(test_inner_product BEFORE PRIVATE ${OPENFHE_INCLUDE_DIRS})
target_link_libraries(test_inner_product PRIVATE
    ${OPENFHE_PKE_TARGET}
    ${OPENFHE_CORE_TARGET}
    ${OPENFHE_BINFHE_TARGET} # <--- Fix: link binfhe
)

# --- Test ApproxLT ---
add_executable(test_approx_lt src/test_approx_lt.cpp)

target_include_directories(test_approx_lt BEFORE PRIVATE ${OPENFHE_INCLUDE_DIRS})
target_link_libraries(test_approx_lt PRIVATE
    ${OPENFHE_PKE_TARGET}
    ${OPENFHE_CORE_TARGET}
    ${OPENFHE_BINFHE_TARGET}
)

# --- Test LocalTOPK_Quick_select ---
add_executable(test_localTOPK src/test_localTOPK.cpp)

target_include_directories(test_localTOPK BEFORE PRIVATE ${OPENFHE_INCLUDE_DIRS})
target_link_libraries(test_localTOPK PRIVATE
    ${OPENFHE_PKE_TARGET}
    ${OPENFHE_CORE_TARGET}
    ${OPENFHE_BINFHE_TARGET}
)


# --- Test Quick Select Core ---
add_executable(test_quick_select_core src/test_quick_select_core.cpp)

target_include_directories(test_quick_select_core BEFORE PRIVATE ${OPENFHE_INCLUDE_DIRS})
target_link_libraries(test_quick_select_core PRIVATE
    ${OPENFHE_PKE_TARGET}
    ${OPENFHE_CORE_TARGET}
    ${OPENFHE_BINFHE_TARGET}
)

# --- Experiments (revision) ---
add_executable(phase0_bench exp/phase0_bench.cpp)
target_include_directories(phase0_bench BEFORE PRIVATE ${OPENFHE_INCLUDE_DIRS})
target_link_libraries(phase0_bench PRIVATE
    ${OPENFHE_PKE_TARGET}
    ${OPENFHE_CORE_TARGET}
    ${OPENFHE_BINFHE_TARGET}
)

find_package(OpenMP)
add_executable(bitonic_B exp/bitonic_B.cpp)
target_include_directories(bitonic_B BEFORE PRIVATE ${OPENFHE_INCLUDE_DIRS})
target_link_libraries(bitonic_B PRIVATE
    ${OPENFHE_PKE_TARGET}
    ${OPENFHE_CORE_TARGET}
    ${OPENFHE_BINFHE_TARGET}
)
if(OpenMP_CXX_FOUND)
    target_link_libraries(bitonic_B PRIVATE OpenMP::OpenMP_CXX)
endif()
