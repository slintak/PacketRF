set(PRF_TINYCBOR_HELPER_DIR "${CMAKE_CURRENT_LIST_DIR}")

function(prf_ensure_tinycbor_target)
    if (TARGET prf_tinycbor)
        return()
    endif()

    get_filename_component(PRF_REPO_ROOT "${PRF_TINYCBOR_HELPER_DIR}/.." ABSOLUTE)
    set(PRF_TINYCBOR_ROOT "${PRF_REPO_ROOT}/third_party/tinycbor")
    if (NOT EXISTS "${PRF_TINYCBOR_ROOT}/src/cbor.h")
        message(FATAL_ERROR "tinycbor submodule is missing at ${PRF_TINYCBOR_ROOT}. Run: git submodule update --init --recursive")
    endif()

    set(PRF_TINYCBOR_GEN_DIR "${CMAKE_CURRENT_BINARY_DIR}/tinycbor-generated")
    file(MAKE_DIRECTORY "${PRF_TINYCBOR_GEN_DIR}")
    file(WRITE "${PRF_TINYCBOR_GEN_DIR}/tinycbor-export.h" "#ifndef CBOR_API\n#define CBOR_API\n#endif\n")
    file(WRITE "${PRF_TINYCBOR_GEN_DIR}/tinycbor-version.h" "#define TINYCBOR_VERSION_MAJOR 7\n#define TINYCBOR_VERSION_MINOR 0\n#define TINYCBOR_VERSION_PATCH 0\n")

    add_library(prf_tinycbor STATIC
        "${PRF_TINYCBOR_ROOT}/src/cborencoder.c"
        "${PRF_TINYCBOR_ROOT}/src/cborencoder_close_container_checked.c"
        "${PRF_TINYCBOR_ROOT}/src/cborencoder_float.c"
        "${PRF_TINYCBOR_ROOT}/src/cborerrorstrings.c"
        "${PRF_TINYCBOR_ROOT}/src/cborparser.c"
        "${PRF_TINYCBOR_ROOT}/src/cborparser_dup_string.c"
        "${PRF_TINYCBOR_ROOT}/src/cborparser_float.c"
        "${PRF_TINYCBOR_ROOT}/src/cborvalidation.c"
    )
    add_library(prf::tinycbor ALIAS prf_tinycbor)

    target_include_directories(prf_tinycbor SYSTEM
        PUBLIC
            "${PRF_TINYCBOR_ROOT}/src"
            "${PRF_TINYCBOR_GEN_DIR}"
    )
    target_compile_features(prf_tinycbor PUBLIC c_std_11)
    target_compile_options(prf_tinycbor PRIVATE -w)
    set_target_properties(prf_tinycbor PROPERTIES LINKER_LANGUAGE C)
endfunction()
