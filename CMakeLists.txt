cmake_minimum_required(VERSION 3.24)

project(
	Conductivity
	VERSION 1.0.2
	LANGUAGES CXX
)

if(PROJECT_SOURCE_DIR STREQUAL PROJECT_BINARY_DIR)
	message(FATAL_ERROR "In-source builds are not allowed. Configure into a separate build directory (see CMakePresets.json).")
endif()

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE ON)

set(PLUGIN_AUTHOR "A.V.G.V.S" CACHE STRING "Author name baked into the SKSE plugin header.")

# ---- Runtime targets (forwarded to CommonLibSSE-NG) ----
# One DLL supports SE (1.5.97), AE (1.6.x) and VR when all three are ON.
option(ENABLE_SKYRIM_SE "Support Skyrim Special Edition 1.5.x" ON)
option(ENABLE_SKYRIM_AE "Support Skyrim Anniversary Edition 1.6.x" ON)
option(ENABLE_SKYRIM_VR "Support Skyrim VR" ON)

set(BUILD_TESTS OFF CACHE BOOL "CommonLibSSE-NG unit tests are not needed by a consumer." FORCE)
set(SKSE_SUPPORT_XBYAK OFF CACHE BOOL "This plugin only patches vtables; no runtime code generation." FORCE)

# ---- CommonLibSSE-NG ----
# CharmedBaryon CommonLibSSE-NG (MIT). Not the alandtse fork: from v15 on it is GPL-3.0, which would make this plugin GPL.
# Use the git submodule in extern/CommonLibSSE-NG when present, otherwise fetch the pinned commit.
set(COMMONLIBSSE_NG_TAG "b93280e832f263dbef44e44cbe2936622a02f91a" CACHE STRING "CommonLibSSE-NG commit to fetch when extern/CommonLibSSE-NG is absent.")
set(_clib_local "${CMAKE_CURRENT_SOURCE_DIR}/extern/CommonLibSSE-NG")

# Either way it is patched for Skyrim 1.7.99+ (see cmake/CommonLibPatch.cmake).
include(cmake/CommonLibPatch.cmake)

if(EXISTS "${_clib_local}/CMakeLists.txt")
	message(STATUS "Using CommonLibSSE-NG from ${_clib_local}")
	apply_commonlib_patch("${_clib_local}")
	add_subdirectory("${_clib_local}" CommonLibSSE)
	set(commonlibsse_SOURCE_DIR "${_clib_local}")
else()
	message(STATUS "extern/CommonLibSSE-NG not found; fetching CommonLibSSE-NG ${COMMONLIBSSE_NG_TAG}")
	include(FetchContent)
	FetchContent_Declare(
		commonlibsse
		GIT_REPOSITORY https://github.com/CharmedBaryon/CommonLibSSE-NG.git
		GIT_TAG        ${COMMONLIBSSE_NG_TAG}
		PATCH_COMMAND  git apply --ignore-whitespace "${COMMONLIB_PATCH}"
	)
	FetchContent_MakeAvailable(commonlibsse)
endif()

include("${commonlibsse_SOURCE_DIR}/cmake/CommonLibSSE.cmake")

# ---- Plugin ----
set(headers
	src/PCH.h
	src/Conductor.h
	src/Hooks.h
	src/Settings.h
	src/SpellCache.h
	src/Water.h
)

set(sources
	src/main.cpp
	src/Conductor.cpp
	src/Hooks.cpp
	src/Settings.cpp
	src/SpellCache.cpp
	src/Water.cpp
)

source_group(TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES ${headers} ${sources})

# add_commonlibsse_plugin creates the SHARED library target and generates the
# SKSEPlugin_Version / SKSEPlugin_Query exports (address-library based, struct independent).
add_commonlibsse_plugin(
	${PROJECT_NAME}
	NAME "Conductivity"
	AUTHOR "${PLUGIN_AUTHOR}"
	VERSION ${PROJECT_VERSION}
	SOURCES ${headers} ${sources}
)

target_compile_features(${PROJECT_NAME} PRIVATE cxx_std_23)

target_compile_definitions(
	${PROJECT_NAME}
	PRIVATE
		WIN32_LEAN_AND_MEAN
		NOMINMAX
		UNICODE
		_UNICODE
)

target_include_directories(${PROJECT_NAME} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_precompile_headers(${PROJECT_NAME} PRIVATE src/PCH.h)

if(MSVC)
	target_compile_options(
		${PROJECT_NAME}
		PRIVATE
			/W4
			/sdl
			/utf-8
			/Zi
			/permissive-
			/Zc:preprocessor
			/EHsc
	)
	if(NOT CMAKE_GENERATOR STREQUAL "Ninja")
		target_compile_options(${PROJECT_NAME} PRIVATE /MP)
	endif()
	target_link_options(
		${PROJECT_NAME}
		PRIVATE
			$<$<CONFIG:Release>:/DEBUG:FULL;/OPT:REF;/OPT:ICF;/INCREMENTAL:NO>
	)
endif()

# ---- Packaging ----
# build/<preset>/dist mirrors a mod folder: drop its contents in Data/ or install it with MO2/Vortex.
set(DIST_DIR "${CMAKE_CURRENT_BINARY_DIR}/dist")

add_custom_command(
	TARGET ${PROJECT_NAME}
	POST_BUILD
	COMMAND ${CMAKE_COMMAND} -E make_directory "${DIST_DIR}/SKSE/Plugins"
	COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:${PROJECT_NAME}>" "${DIST_DIR}/SKSE/Plugins/"
	COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/dist/SKSE/Plugins/Conductivity.ini" "${DIST_DIR}/SKSE/Plugins/"
	COMMENT "Staging mod folder in ${DIST_DIR}"
)

if(MSVC)
	add_custom_command(
		TARGET ${PROJECT_NAME}
		POST_BUILD
		COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_PDB_FILE:${PROJECT_NAME}>" "${DIST_DIR}/SKSE/Plugins/"
	)
endif()

# # Optional: set SKYRIM_MODS_FOLDER (e.g. your MO2 "mods" directory) to deploy straight into a mod folder.
# if(DEFINED ENV{SKYRIM_MODS_FOLDER} AND IS_DIRECTORY "$ENV{SKYRIM_MODS_FOLDER}")
# 	set(_deploy "$ENV{SKYRIM_MODS_FOLDER}/Conductivity")
# 	message(STATUS "Post-build deploy target: ${_deploy}")
# 	add_custom_command(
# 		TARGET ${PROJECT_NAME}
# 		POST_BUILD
# 		COMMAND ${CMAKE_COMMAND} -E copy_directory "${DIST_DIR}" "${_deploy}"
# 		COMMENT "Deploying to ${_deploy}"
# 	)
# endif()
