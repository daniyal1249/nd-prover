cmake_minimum_required(VERSION 3.21)
project(nd_prover_native LANGUAGES CXX)

option(ND_PROVER_PORT_BUILD_PYTHON "Build the Python extension" ON)
option(ND_PROVER_PORT_PROOF_COUNTERS "Record proof-state work in instrumented runs" OFF)

set(CMAKE_CXX_EXTENSIONS OFF)
add_library(prover_core STATIC
    src/certificate.cpp
    src/equality_search.cpp
    src/first_order_terms.cpp
    src/modal_elimination.cpp
    src/modal_introduction.cpp
    src/proof.cpp
    src/proof_cleanup.cpp
    src/proof_index.cpp
    src/proof_tree.cpp
    src/propositional_elimination.cpp
    src/propositional_introduction.cpp
    src/propositional_strategies.cpp
    src/quantifier_search.cpp
    src/search.cpp
    src/stage_outcome.cpp
    src/syntax.cpp
    src/syntax_operations.cpp
    src/term_order.cpp
)
target_compile_features(prover_core PUBLIC cxx_std_20)
target_include_directories(prover_core PUBLIC include)
if(ND_PROVER_PORT_PROOF_COUNTERS)
    target_compile_definitions(prover_core PUBLIC ND_PROVER_PORT_PROOF_COUNTERS)
endif()
set_target_properties(prover_core PROPERTIES POSITION_INDEPENDENT_CODE ON)

if(ND_PROVER_PORT_BUILD_PYTHON)
    find_package(Python 3.10 REQUIRED COMPONENTS Interpreter Development.Module)
    execute_process(
        COMMAND "${Python_EXECUTABLE}" -m nanobind --cmake_dir
        OUTPUT_VARIABLE nanobind_cmake_dir
        OUTPUT_STRIP_TRAILING_WHITESPACE
        RESULT_VARIABLE nanobind_result
    )
    if(NOT nanobind_result EQUAL 0)
        message(FATAL_ERROR "Install requirements-build.txt in the selected Python environment.")
    endif()
    find_package(nanobind CONFIG REQUIRED PATHS "${nanobind_cmake_dir}" NO_DEFAULT_PATH)

    nanobind_add_module(_nd_prover_port
        bindings/module.cpp
        bindings/proof_bindings.cpp
        bindings/python_certificate.cpp
        bindings/python_proof.cpp
        bindings/python_search.cpp
        bindings/python_search_stage.cpp
        bindings/python_syntax.cpp
        bindings/syntax_bindings.cpp
    )
    target_link_libraries(_nd_prover_port PRIVATE prover_core)
    install(TARGETS _nd_prover_port LIBRARY DESTINATION .)
    target_compile_definitions(_nd_prover_port PRIVATE
        PORT_BUILD_CONFIG="$<CONFIG>"
        PORT_COMPILER="${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION}"
        PORT_CMAKE_VERSION="${CMAKE_VERSION}"
        PORT_TARGET_SYSTEM="${CMAKE_SYSTEM_NAME}"
        PORT_TARGET_ARCHITECTURE="${CMAKE_SYSTEM_PROCESSOR}"
    )
endif()
