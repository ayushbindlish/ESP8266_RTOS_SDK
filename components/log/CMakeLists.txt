set(srcs "log.c")

if(NOT BOOTLOADER_BUILD)
    list(APPEND srcs "log_buffers.c")
endif()

idf_component_register(SRCS ${srcs}
                       INCLUDE_DIRS "include"
                       LDFRAGMENTS "linker.lf")
