function(fw_add_docs_target)
    option(FW_ENABLE_DOCS "Enable Doxygen docs target" OFF)
    if (NOT FW_ENABLE_DOCS)
        message(STATUS "FW docs target disabled (FW_ENABLE_DOCS=OFF)")
        return()
    endif()

    find_package(Doxygen QUIET)
    if (NOT DOXYGEN_FOUND)
        message(STATUS "Doxygen not found; creating placeholder 'docs' target")
        add_custom_target(
            docs
            COMMAND "${CMAKE_COMMAND}" -E cmake_echo_color --red "Doxygen is not installed. Install 'doxygen' (and optionally 'graphviz') to generate docs."
            COMMAND "${CMAKE_COMMAND}" -E false
            VERBATIM
        )
        add_custom_target(
            docs-clean
            COMMAND "${CMAKE_COMMAND}" -E rm -rf "${CMAKE_BINARY_DIR}/docs"
            COMMENT "Removing generated docs in ${CMAKE_BINARY_DIR}/docs"
            VERBATIM
        )
        return()
    endif()

    set(
        FW_DOCS_MCSS_DIR
        "${CMAKE_SOURCE_DIR}/third_party/m.css"
        CACHE PATH
        "Path to m.css checkout (for native m.css docs or stylesheet fallback)"
    )
    set(
        FW_DOCS_MCSS_PATCH_FILE
        "${CMAKE_SOURCE_DIR}/patches/mcss_doxygen_compat.patch"
        CACHE FILEPATH
        "Patch applied to build-local m.css copy before native renderer run"
    )
    option(FW_DOCS_USE_MCSS "Use m.css stylesheet when available" ON)
    option(FW_DOCS_USE_MCSS_NATIVE "Use native m.css renderer (documentation/doxygen.py) when available" ON)
    option(FW_DOCS_MCSS_APPLY_PATCH "Apply local compatibility patch to native m.css renderer copy" ON)
    option(
        FW_DOCS_REQUIRE_MCSS_NATIVE
        "Fail configure if native m.css renderer cannot be used"
        ON
    )

    set(_mcss_effective_dir "${FW_DOCS_MCSS_DIR}")
    if (FW_DOCS_USE_MCSS_NATIVE AND FW_DOCS_MCSS_APPLY_PATCH)
        # We never modify third_party/m.css in-place.
        # Native m.css currently crashes on a Doxygen XML edge case produced by
        # our C++ API docs (friend class + empty/missing argsstring handling in
        # parse_func/parse_xml). The local patch adds defensive parsing only.
        # To keep the submodule pristine and reproducible, we copy m.css into
        # build/generated and patch only that ephemeral copy.
        if (NOT EXISTS "${FW_DOCS_MCSS_PATCH_FILE}")
            message(FATAL_ERROR "FW docs: m.css patch file missing: ${FW_DOCS_MCSS_PATCH_FILE}")
        endif()
        find_program(_fw_docs_patch_executable patch)
        if (NOT _fw_docs_patch_executable)
            message(FATAL_ERROR "FW docs: patch executable not found; cannot apply m.css patch")
        endif()

        set(_mcss_patch_base "${CMAKE_BINARY_DIR}/generated")
        set(_mcss_patched_dir "${_mcss_patch_base}/m.css")
        file(REMOVE_RECURSE "${_mcss_patched_dir}")
        file(MAKE_DIRECTORY "${_mcss_patch_base}")
        file(COPY "${FW_DOCS_MCSS_DIR}" DESTINATION "${_mcss_patch_base}")
        if (EXISTS "${_mcss_patched_dir}/.git")
            file(REMOVE_RECURSE "${_mcss_patched_dir}/.git")
        endif()
        execute_process(
            COMMAND "${_fw_docs_patch_executable}" -p1 -i "${FW_DOCS_MCSS_PATCH_FILE}"
            WORKING_DIRECTORY "${_mcss_patched_dir}"
            RESULT_VARIABLE _mcss_patch_rc
            OUTPUT_VARIABLE _mcss_patch_out
            ERROR_VARIABLE _mcss_patch_err
        )
        if (NOT _mcss_patch_rc EQUAL 0)
            message(FATAL_ERROR "FW docs: failed to apply m.css patch (${FW_DOCS_MCSS_PATCH_FILE})\nstdout:\n${_mcss_patch_out}\nstderr:\n${_mcss_patch_err}")
        endif()
        set(_mcss_effective_dir "${_mcss_patched_dir}")
        message(STATUS "FW docs: using build-local patched m.css copy: ${_mcss_effective_dir}")
    endif()

    set(_mcss_stylesheet "")
    set(_mcss_doxygen_py "${_mcss_effective_dir}/documentation/doxygen.py")
    if (FW_DOCS_USE_MCSS)
        set(_mcss_candidates
            "${_mcss_effective_dir}/css/m-light+documentation.compiled.css"
            "${_mcss_effective_dir}/css/m-light+documentation.css"
            "${_mcss_effective_dir}/documentation/doxygen.css"
        )
        foreach(_candidate IN LISTS _mcss_candidates)
            if (EXISTS "${_candidate}")
                set(_mcss_stylesheet "${_candidate}")
                break()
            endif()
        endforeach()
    endif()

    if (_mcss_stylesheet)
        message(STATUS "FW docs: using m.css stylesheet: ${_mcss_stylesheet}")
    elseif (FW_DOCS_USE_MCSS)
        message(STATUS "FW docs: m.css stylesheet not found, using built-in light override only")
    endif()

    set(_mcss_native_available FALSE)
    if (FW_DOCS_USE_MCSS_NATIVE AND EXISTS "${_mcss_doxygen_py}")
        find_package(Python3 QUIET COMPONENTS Interpreter)
        if (Python3_Interpreter_FOUND)
            execute_process(
                COMMAND
                    "${Python3_EXECUTABLE}" -c
                    "import importlib.util, sys; sys.exit(0 if importlib.util.find_spec('jinja2') and importlib.util.find_spec('pygments') else 1)"
                RESULT_VARIABLE _mcss_python_deps_ok
                OUTPUT_QUIET
                ERROR_QUIET
            )
            if (_mcss_python_deps_ok EQUAL 0)
                execute_process(
                    COMMAND
                        "${Python3_EXECUTABLE}" -c
                        "import sys; sys.path.append(r'${_mcss_effective_dir}/plugins'); import latex2svg"
                    RESULT_VARIABLE _mcss_latex2svg_ok
                    OUTPUT_QUIET
                    ERROR_VARIABLE _mcss_latex2svg_err
                )
                if (_mcss_latex2svg_ok EQUAL 0)
                    set(_mcss_native_available TRUE)
                else()
                    string(REPLACE "\n" " " _mcss_latex2svg_err_single "${_mcss_latex2svg_err}")
                    message(STATUS "FW docs: native m.css disabled (latex2svg probe failed: ${_mcss_latex2svg_err_single})")
                endif()
            else()
                message(STATUS "FW docs: native m.css disabled (missing Python deps: jinja2, pygments)")
            endif()
        else()
            message(STATUS "FW docs: native m.css disabled (Python3 interpreter not found)")
        endif()
    elseif (FW_DOCS_USE_MCSS_NATIVE)
        message(STATUS "FW docs: native m.css disabled (${_mcss_doxygen_py} not found)")
    endif()

    find_program(_dot_executable dot)
    if (_dot_executable)
        set(FW_DOCS_HAVE_DOT "YES")
        set(FW_DOCS_DOT_PATH "${_dot_executable}")
    else()
        set(FW_DOCS_HAVE_DOT "NO")
        set(FW_DOCS_DOT_PATH "")
        message(STATUS "FW docs: Graphviz 'dot' not found, dependency graphs disabled")
    endif()

    set(FW_DOCS_OUTPUT_DIR "${CMAKE_BINARY_DIR}/docs")
    set(FW_DOCS_MAINPAGE "${CMAKE_SOURCE_DIR}/docs/INDEX.md")
    set(FW_DOCS_IMAGE_PATH "\"${CMAKE_SOURCE_DIR}/docs\"")
    set(FW_DOCS_STRIP_FROM_PATH "\"${CMAKE_SOURCE_DIR}\"")
    set(FW_DOCS_STRIP_FROM_INC_PATH "\"${CMAKE_SOURCE_DIR}/src\"")
    set(FW_DOCS_VERSION_LABEL "development preview")
    set(FW_DOCS_CODE_REF "unknown")

    find_package(Git QUIET)
    if (GIT_FOUND)
        execute_process(
            COMMAND "${GIT_EXECUTABLE}" -C "${CMAKE_SOURCE_DIR}" describe --tags --abbrev=0
            RESULT_VARIABLE _fw_docs_tag_rc
            OUTPUT_VARIABLE _fw_docs_tag_out
            ERROR_QUIET
            OUTPUT_STRIP_TRAILING_WHITESPACE
        )
        if (_fw_docs_tag_rc EQUAL 0 AND NOT "${_fw_docs_tag_out}" STREQUAL "")
            set(FW_DOCS_VERSION_LABEL "${_fw_docs_tag_out}")
        endif()

        execute_process(
            COMMAND "${GIT_EXECUTABLE}" -C "${CMAKE_SOURCE_DIR}" describe --tags --always --dirty
            RESULT_VARIABLE _fw_docs_ref_rc
            OUTPUT_VARIABLE _fw_docs_ref_out
            ERROR_QUIET
            OUTPUT_STRIP_TRAILING_WHITESPACE
        )
        if (_fw_docs_ref_rc EQUAL 0 AND NOT "${_fw_docs_ref_out}" STREQUAL "")
            set(FW_DOCS_CODE_REF "${_fw_docs_ref_out}")
        endif()
    endif()
    set(FW_DOCS_PROJECT_BRIEF "FW/API docs - ${FW_DOCS_VERSION_LABEL} (${FW_DOCS_CODE_REF})")

    set(_docs_generated_dir "${CMAKE_BINARY_DIR}/generated/docs")
    file(MAKE_DIRECTORY "${_docs_generated_dir}")
    set(_docs_module_index_auto "${_docs_generated_dir}/module-index-auto.dox")
    set(_docs_module_groups_auto "${_docs_generated_dir}/modules-auto.dox")
    set(_docs_mcss_override_template "${CMAKE_SOURCE_DIR}/docs/_tooling/templates/doxygen/base.html")

    file(GLOB _docs_src_children RELATIVE "${CMAKE_SOURCE_DIR}/src" "${CMAKE_SOURCE_DIR}/src/*")
    set(_docs_src_modules "")
    foreach(_child IN LISTS _docs_src_children)
        if (IS_DIRECTORY "${CMAKE_SOURCE_DIR}/src/${_child}")
            list(APPEND _docs_src_modules "${_child}")
        endif()
    endforeach()
    list(SORT _docs_src_modules)

    set(_docs_module_index_text "/** @page module_docs Module Documentation Index\n")
    string(APPEND _docs_module_index_text " *  @brief Auto-generated index of module pages discovered under src modules and app.\n")
    string(APPEND _docs_module_index_text " *\n")
    string(APPEND _docs_module_index_text " *  This page is generated at CMake configure time.\n")
    string(APPEND _docs_module_index_text " *  A module page is discovered when `src/<module>` or `app` contains `*-module.md` or `*-module.dox` with an `@page` directive.\n")
    string(APPEND _docs_module_index_text " *\n")
    string(APPEND _docs_module_index_text " *  @par Available Module Pages\n")
    string(APPEND _docs_module_index_text " *\n")

    set(_docs_module_groups_text "/** @file modules-auto.dox\n")
    string(APPEND _docs_module_groups_text " *  @brief Auto-generated top-level source module groups.\n")
    string(APPEND _docs_module_groups_text " */\n\n")

    set(_docs_module_page_count 0)
    foreach(_module_name IN LISTS _docs_src_modules)
        set(_module_dir "${CMAKE_SOURCE_DIR}/src/${_module_name}")
        file(GLOB _module_doc_candidates
            "${_module_dir}/*-module.md"
            "${_module_dir}/*-module.dox"
            "${_module_dir}/module.md"
            "${_module_dir}/module.dox"
        )
        list(SORT _module_doc_candidates)

        set(_module_doc_page "")
        set(_module_doc_rel "")
        if (_module_doc_candidates)
            list(GET _module_doc_candidates 0 _module_doc_file)
            file(RELATIVE_PATH _module_doc_rel "${CMAKE_SOURCE_DIR}" "${_module_doc_file}")
            file(READ "${_module_doc_file}" _module_doc_content LIMIT 4096)
            string(REGEX MATCH "@page[ \t]+([A-Za-z0-9_]+)" _module_page_match "${_module_doc_content}")
            if (_module_page_match)
                set(_module_doc_page "${CMAKE_MATCH_1}")
                math(EXPR _docs_module_page_count "${_docs_module_page_count} + 1")
                string(APPEND _docs_module_index_text " *  - @subpage ${_module_doc_page}\n")
            else()
                string(APPEND _docs_module_index_text " *  - `${_module_name}`: `${_module_doc_rel}` (missing `@page`, page not indexed)\n")
            endif()
        endif()

        string(REGEX REPLACE "[^A-Za-z0-9_]" "_" _module_safe "${_module_name}")
        set(_module_group_id "fw_module_${_module_safe}")
        string(APPEND _docs_module_groups_text "/** @defgroup ${_module_group_id} module/${_module_name}\n")
        string(APPEND _docs_module_groups_text " *  @brief Source module rooted at `src/${_module_name}`.\n")
        if (_module_doc_page)
            string(APPEND _docs_module_groups_text " *  @details Module page: @ref ${_module_doc_page}.\n")
        endif()
        string(APPEND _docs_module_groups_text " */\n\n")
    endforeach()

    # Application module page in app/ (single integration module, not split by subdirectories).
    set(_app_module_dir "${CMAKE_SOURCE_DIR}/app")
    if (IS_DIRECTORY "${_app_module_dir}")
        file(GLOB _app_doc_candidates
            "${_app_module_dir}/*-module.md"
            "${_app_module_dir}/*-module.dox"
            "${_app_module_dir}/module.md"
            "${_app_module_dir}/module.dox"
        )
        list(SORT _app_doc_candidates)
        if (_app_doc_candidates)
            list(GET _app_doc_candidates 0 _app_doc_file)
            file(RELATIVE_PATH _app_doc_rel "${CMAKE_SOURCE_DIR}" "${_app_doc_file}")
            file(READ "${_app_doc_file}" _app_doc_content LIMIT 4096)
            string(REGEX MATCH "@page[ \t]+([A-Za-z0-9_]+)" _app_page_match "${_app_doc_content}")
            if (_app_page_match)
                set(_app_doc_page "${CMAKE_MATCH_1}")
                math(EXPR _docs_module_page_count "${_docs_module_page_count} + 1")
                string(APPEND _docs_module_index_text " *  - @subpage ${_app_doc_page}\n")
                string(APPEND _docs_module_groups_text "/** @defgroup fw_module_app module/app\n")
                string(APPEND _docs_module_groups_text " *  @brief Application bootstrap and scenario integration module rooted at `app`.\n")
                string(APPEND _docs_module_groups_text " *  @details Module page: @ref ${_app_doc_page}.\n")
                string(APPEND _docs_module_groups_text " */\n\n")
            else()
                string(APPEND _docs_module_index_text " *  - `app`: `${_app_doc_rel}` (missing `@page`, page not indexed)\n")
            endif()
        endif()
    endif()

    if (_docs_module_page_count EQUAL 0)
        string(APPEND _docs_module_index_text " *  No module page was discovered.\n")
    endif()
    string(APPEND _docs_module_index_text " */\n")

    file(WRITE "${_docs_module_index_auto}" "${_docs_module_index_text}")
    file(WRITE "${_docs_module_groups_auto}" "${_docs_module_groups_text}")

    set(_docs_input_items
        "${CMAKE_SOURCE_DIR}/docs"
        "${CMAKE_SOURCE_DIR}/docs/_tooling/modules.dox"
        "${_docs_module_index_auto}"
        "${_docs_module_groups_auto}"
        "${CMAKE_SOURCE_DIR}/app"
        "${CMAKE_SOURCE_DIR}/src"
    )
    string(REPLACE ";" " " FW_DOCS_INPUT "${_docs_input_items}")

    set(_fw_light_css "${CMAKE_SOURCE_DIR}/docs/_tooling/styles/npr-light.css")
    if (FW_DOCS_USE_MCSS_NATIVE AND NOT _mcss_native_available AND FW_DOCS_REQUIRE_MCSS_NATIVE)
        message(FATAL_ERROR "FW docs: native m.css is required but unavailable. Ensure third_party/m.css exists and Python deps are installed (jinja2, pygments, latex2svg dependencies).")
    endif()

    if (_mcss_native_available)
        set(FW_DOCS_GENERATE_HTML "NO")
        set(FW_DOCS_GENERATE_XML "YES")
        if (_mcss_stylesheet)
            set(FW_DOCS_EXTRA_STYLESHEETS "${_mcss_stylesheet} ${_fw_light_css}")
        else()
            set(FW_DOCS_EXTRA_STYLESHEETS "${_fw_light_css}")
        endif()
        message(STATUS "FW docs: using native m.css renderer (${_mcss_doxygen_py})")
    elseif (_mcss_stylesheet)
        set(FW_DOCS_GENERATE_HTML "YES")
        set(FW_DOCS_GENERATE_XML "NO")
        set(FW_DOCS_EXTRA_STYLESHEETS "${_mcss_stylesheet} ${_fw_light_css}")
        message(STATUS "FW docs: using classic Doxygen HTML with m.css stylesheet overlay")
    else()
        set(FW_DOCS_GENERATE_HTML "YES")
        set(FW_DOCS_GENERATE_XML "NO")
        set(FW_DOCS_EXTRA_STYLESHEETS "${_fw_light_css}")
        message(STATUS "FW docs: using classic Doxygen HTML with built-in light override")
    endif()

    set(_doxyfile "${CMAKE_BINARY_DIR}/Doxyfile.npr")
    configure_file("${CMAKE_SOURCE_DIR}/docs/_tooling/Doxyfile.in" "${_doxyfile}" @ONLY)

    if (_mcss_native_available)
        if (EXISTS "${_docs_mcss_override_template}")
            file(COPY "${_docs_mcss_override_template}" DESTINATION "${_mcss_effective_dir}/documentation/templates/doxygen")
        endif()
        add_custom_target(
            docs
            COMMAND "${CMAKE_COMMAND}" -E rm -rf "${FW_DOCS_OUTPUT_DIR}"
            COMMAND
                "${Python3_EXECUTABLE}" "${_mcss_doxygen_py}"
                "${_doxyfile}"
                "--templates" "${_mcss_effective_dir}/documentation/templates"
                "--index-pages" "pages" "namespaces" "modules" "annotated"
                "--sort-globbed-files"
            WORKING_DIRECTORY "${CMAKE_BINARY_DIR}"
            COMMENT "Generating API docs into ${FW_DOCS_OUTPUT_DIR}/html (native m.css)"
            VERBATIM
        )
    else()
        add_custom_target(
            docs
            COMMAND "${CMAKE_COMMAND}" -E rm -rf "${FW_DOCS_OUTPUT_DIR}"
            COMMAND "${DOXYGEN_EXECUTABLE}" "${_doxyfile}"
            WORKING_DIRECTORY "${CMAKE_BINARY_DIR}"
            COMMENT "Generating API docs into ${FW_DOCS_OUTPUT_DIR}/html (classic Doxygen)"
            VERBATIM
        )
    endif()

    add_custom_target(
        docs-clean
        COMMAND "${CMAKE_COMMAND}" -E rm -rf "${FW_DOCS_OUTPUT_DIR}"
        COMMENT "Removing generated docs in ${FW_DOCS_OUTPUT_DIR}"
        VERBATIM
    )
endfunction()
