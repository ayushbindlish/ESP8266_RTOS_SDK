# The tests of libsodium are programs with a main() function. Each one gets
# its own names here, so that all of them fit in one application.
set(ls_test "../libsodium/test")
set(srcs "test_sodium.c")

set(cases chacha20 aead_chacha20poly1305 box box2 ed25519_convert sign hash)
foreach(case ${cases})
    list(APPEND srcs "${ls_test}/default/${case}.c")
endforeach()

idf_component_register(SRCS "${srcs}"
                    PRIV_INCLUDE_DIRS "." "${ls_test}/quirks"
                    PRIV_REQUIRES unity test_utils libsodium)

# Do not write the results to a file
target_compile_definitions(${COMPONENT_LIB} PRIVATE BROWSER_TESTS)

foreach(case ${cases})
    set_source_files_properties("${ls_test}/default/${case}.c" PROPERTIES
                                COMPILE_FLAGS "-Dxmain=${case}_xmain -Dmain=${case}_main -w")
endforeach()
