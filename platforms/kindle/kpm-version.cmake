# Keep the shared build number and reserve the initial beta.11 KPM version.
# The Colorsoft launch repair must upgrade the first package from this source base.
function(kobalt_kindle_kpm_version version build)
    if(NOT version MATCHES "^v?([0-9]+)\\.([0-9]+)")
        message(FATAL_ERROR "Cannot derive KPM version from ${version}, build ${build}")
    endif()
    set(version_major "${CMAKE_MATCH_1}" PARENT_SCOPE)
    set(version_minor "${CMAKE_MATCH_2}" PARENT_SCOPE)
    if(NOT build MATCHES "^[1-9][0-9]*$")
        message(FATAL_ERROR "Missing shared source build number for KPM")
    endif()
    math(EXPR kpm_version "210001 + ${build}")
    set(version_patch "${kpm_version}" PARENT_SCOPE)
endfunction()
