#include <stdio.h>
#include "pico/stdlib.h"

#include "spi_dma_bus.hpp"   //  RAIIラッパ
#include "w25q.hpp"      // 薄ラッパ（中で w25q.h を使う）

#define PIN_MISO 16
#define PIN_CS   17
#define PIN_SCK  18
#define PIN_MOSI 19

#define PAGE_SIZE 256u
#define PAT_LEN   256u
#define TEST_ADDR 0x001000u
#define NLOOPS    100000u

static int verify_equal(const uint8_t* a, const uint8_t* b, size_t len){
    for(size_t i = 0; i < len; i++) if(a[i] != b[i]) return (int)i;
    return -1;
}
static const char* errstr(spi_dma_err_t e){
    switch(e){
        case SPI_DMA_OK: return "OK";
        case SPI_DMA_EBUSY: return "EBUSY";
        case SPI_DMA_EINVAL: return "EINVAL";
        case SPI_DMA_ETIMEOUT: return "ETIMEOUT";
        default: return "UNKNOWN";
    }
}
#define CHECK(call) do { \
    spi_dma_err_t e = (call); \
    if(e != SPI_DMA_OK){ \
        printf("Error at %s:%d: %s\n", __FILE__, __LINE__, errstr(e)); \
        return -1; \
    } \
} while(0)

int main(){
    stdio_init_all();
    sleep_ms(2000);

    spi_dma_bus_cfg_t cfg = {
        .spi = spi0,
        .sck_pin = PIN_SCK,
        .mosi_pin = PIN_MOSI,
        .miso_pin = PIN_MISO,
        .cs_pin = PIN_CS,
        .baud_hz = 32 * 1000 * 1000,
        .cpol = 0,
        .cpha = 0,
        .dma_tx_ch = -1,
        .dma_rx_ch = -1,
        .timeout_ms = 1000,
    };

    SpiDmaBus bus(cfg);
    if(!bus.ok()){
        printf("SPI bus init NG: %s\n", errstr(bus.last_error()));
        while(true) sleep_ms(1000);
    }
    bus.set_dummy(0xFF); // W25Qのreadは0xFFダミー

    W25Q flash(bus);     // C++ wrapper内部で w25q_attach() する

    uint8_t id[3] = {};
    auto e = flash.read_jedec_id(id);
    printf("jedec: %d (%s)\n", e, errstr(e));
    printf("JEDEC ID: %02X %02X %02X\n", id[0], id[1], id[2]);

    uint8_t wr[PAT_LEN];
    uint8_t rd[PAT_LEN];

    CHECK(flash.sector_erase_4kb(TEST_ADDR));
    CHECK(flash.read_dma(TEST_ADDR, rd, 256));
    for(int i=0;i<256;i++){
        if(rd[i] != 0xFF){
            printf("Erase verify NG at %d: %02X\n", i, rd[i]);
            while(true) sleep_ms(1000);
        }
    }

    for(uint32_t loop=0; loop<=NLOOPS; loop++){
        uint32_t page = loop & 0x0Fu;
        uint32_t addr = TEST_ADDR + page * PAGE_SIZE;

        for(size_t i=0;i<PAT_LEN;i++){
            wr[i] = (uint8_t)(i ^ (loop & 0xFF) ^ (page << 4));
            rd[i] = 0x00;
        }
        if(page == 0u){
            CHECK(flash.sector_erase_4kb(TEST_ADDR));
        }

        e = flash.page_program(addr, wr, PAT_LEN);
        if(e != SPI_DMA_OK){
            printf("PP fail loop=%u addr=%06X\n", loop, addr);
            break;
        }

        e = flash.read_dma_mode(addr, rd, PAT_LEN, W25Q_READ_0B);
        if(e != SPI_DMA_OK){
            printf("RD fail loop=%u addr=%06X\n", loop, addr);
            break;
        }

        int v = verify_equal(wr, rd, PAT_LEN);
        if(v >= 0){
            printf("Mismatch loop=%u addr=%06X offset=%d\n", loop, addr, v);
            break;
        }

        if((loop % 1000u) == 0) printf("Loop %u completed\n", loop);
    }

    while(true) sleep_ms(1000);
}
