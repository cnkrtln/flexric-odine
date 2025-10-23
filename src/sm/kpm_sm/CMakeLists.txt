cmake_minimum_required(VERSION 3.15)
project(kpm_sm_project)

add_library(kpm_sm SHARED)
add_library(kpm_sm_static STATIC)

if(KPM_VERSION STREQUAL "KPM_V2_01")
  add_subdirectory(kpm_sm_v02.01)
elseif(KPM_VERSION STREQUAL "KPM_V2_03")
  add_subdirectory(kpm_sm_v02.03)
elseif(KPM_VERSION STREQUAL "KPM_V3_00")
  add_subdirectory(kpm_sm_v03.00)
else()
  message(FATAL_ERROR "Unknown KPM version")
endif()

target_link_libraries(kpm_sm PRIVATE -lm)
#target_include_directories(kpm_sm PRIVATE "ie/asn")
target_compile_options(kpm_sm PRIVATE "-DASN_DISABLE_OER_SUPPORT" -fPIC)
target_compile_options(kpm_sm PRIVATE "-DASN_DISABLE_JER_SUPPORT" -fPIC)
target_compile_options(kpm_sm PRIVATE -Wno-missing-field-initializers -Wno-unused-parameter -fPIC -fvisibility=hidden)

target_link_libraries(kpm_sm_static PRIVATE -lm)
#target_include_directories(kpm_sm_static PRIVATE "ie/asn")
target_compile_options(kpm_sm_static PRIVATE "-DASN_DISABLE_OER_SUPPORT")
target_compile_options(kpm_sm_static PUBLIC "-DASN_DISABLE_JER_SUPPORT")
target_compile_options(kpm_sm_static PRIVATE -Wno-missing-field-initializers -Wno-unused-parameter)

# ${E2AP_VERSION} needed since the ran_function may changge from version to version
target_compile_definitions(kpm_sm PUBLIC ${SM_ENCODING_KPM} ${E2AP_VERSION} ${KPM_VERSION})
target_compile_definitions(kpm_sm_static PUBLIC ${SM_ENCODING_KPM} ${E2AP_VERSION} ${KPM_VERSION})

