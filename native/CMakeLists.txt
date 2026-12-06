cmake_minimum_required(VERSION 3.21)
project(nd_prover_native LANGUAGES CXX)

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
