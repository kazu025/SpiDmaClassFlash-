#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdint.h>
#include "spi_dma_bus.h"

#ifdef __cplusplus
extern "C" {
#endif
typedef enum {
    W25Q_READ_03,   // Normal Read (03h)
    W25Q_READ_0B    // Fast Read (0Bh + dummy)
} w25q_read_mode_t;
typedef struct {
    spi_dma_bus_t* bus;
} w25q_t;

static inline void w25q_attach(w25q_t* dev, spi_dma_bus_t* bus) {
    if(dev) {
        dev->bus = bus;
    }
}
// --- Basic Commands (bus_transfer via DMA) ---
spi_dma_err_t w25q_read_jedec_id(w25q_t* dev, uint8_t* out);

spi_dma_err_t w25q_read_sr1(w25q_t* dev, uint8_t* sr1);
spi_dma_err_t w25q_write_enable(w25q_t* dev);
spi_dma_err_t w25q_write_disable(w25q_t* dev);
spi_dma_err_t w25q_wait_ready(w25q_t* dev, uint32_t timeout_ms, uint8_t* last_sr1);
spi_dma_err_t w25q_read_dma(w25q_t* dev, uint32_t addr, uint8_t* dst, size_t len);
spi_dma_err_t w25q_page_program(w25q_t* dev, uint32_t addr, const uint8_t* data, size_t len);
spi_dma_err_t w25q_read_dma_stream(w25q_t* dev, uint32_t addr, uint8_t* data, size_t total_len, size_t chunk_len);

spi_dma_err_t w25q_read_session_begin(w25q_t* dev, uint32_t addr);
spi_dma_err_t w25q_read_session_chunk(w25q_t* dev, uint8_t* data, size_t len);
spi_dma_err_t w25q_read_session_end(w25q_t* dev);

spi_dma_err_t w25q_read_session_begin_ex(w25q_t* f, uint32_t addr, w25q_read_mode_t mode);
spi_dma_err_t w25q_read_dma_mode(w25q_t* dev, uint32_t addr, uint8_t* out, size_t len, w25q_read_mode_t mode) ;
spi_dma_err_t w25q_sector_erase_4kb(w25q_t* dev, uint32_t addr);
#ifdef __cplusplus
}
#endif
