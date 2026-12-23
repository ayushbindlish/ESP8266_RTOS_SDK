idf_component_register(SRCS "unity.c" "unity_platform.c"
                    INCLUDE_DIRS include
                    PRIV_REQUIRES test_utils)

target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-unused-const-variable)
