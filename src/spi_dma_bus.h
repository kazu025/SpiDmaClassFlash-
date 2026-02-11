#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "pico/stdlib.h"
#include "hardware/spi.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    SPI_DMA_OK = 0,
    SPI_DMA_EBUSY,
    SPI_DMA_EINVAL,
    SPI_DMA_ETIMEOUT
} spi_dma_err_t;

typedef struct {
    spi_inst_t* spi;
    uint sck_pin;
    uint mosi_pin;
    uint miso_pin;
    uint cs_pin;

    uint32_t baud_hz;   // 1*1000*1000
    uint8_t cpol;       // 0/1
    uint8_t cpha;       // 0/1

    int dma_tx_ch;
    int dma_rx_ch;

    uint32_t timeout_ms;
} spi_dma_bus_cfg_t;

typedef struct {
    spi_dma_bus_cfg_t cfg;
    int tx_channel;
    int rx_channel;
    volatile bool busy;
    uint8_t dummy;
} spi_dma_bus_t;

spi_dma_err_t spi_dma_bus_init(spi_dma_bus_t* bus, const spi_dma_bus_cfg_t * cfg, uint *actual);
void          spi_dma_bus_deinit(spi_dma_bus_t* bus);
spi_dma_err_t spi_dma_bus_read_after_header(spi_dma_bus_t* bus,
    const uint8_t* header, size_t header_len,
    uint8_t* rx_dst, size_t rx_len);

spi_dma_err_t spi_dma_bus_transfer(spi_dma_bus_t* bus,
    const uint8_t* tx_data, uint8_t* rx_data, size_t length);

spi_dma_err_t spi_dma_bus_read_session_begin(spi_dma_bus_t* bus,
    const uint8_t* header, size_t header_len);
spi_dma_err_t spi_dma_bus_read_session_chunk(spi_dma_bus_t* bus,
    uint8_t* rx_dst, size_t rx_len);
spi_dma_err_t spi_dma_bus_read_session_end(spi_dma_bus_t* bus);

#ifdef __cplusplus
}
#endif


