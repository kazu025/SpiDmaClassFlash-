add_executable(spi_dma_w25q_cpp
    main.cpp
    spi_dma_bus.c
    w25q.c
)

target_include_directories(spi_dma_w25q_cpp PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}
)

# Pico libs
target_link_libraries(spi_dma_w25q_cpp
    pico_stdlib
    hardware_spi
    hardware_dma
)

# stdio
pico_enable_stdio_usb(spi_dma_w25q_cpp 1)
pico_enable_stdio_uart(spi_dma_w25q_cpp 0)

pico_add_extra_outputs(spi_dma_w25q_cpp)
