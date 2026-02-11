// w25q_cpp.hpp
#pragma once
#include <cstddef>
#include <cstdint>

#include "w25q.h"
#include "spi_dma_bus.hpp"

class W25Q {
public:
    using Err = spi_dma_err_t;
    using ReadMode = w25q_read_mode_t;

    explicit W25Q(SpiDmaBus& bus) : bus_(bus) {
        w25q_attach(&dev_, bus_.c_bus());
    }

    Err read_jedec_id(uint8_t out[3]) { return w25q_read_jedec_id(&dev_, out); }
    Err read_sr1(uint8_t* sr1)        { return w25q_read_sr1(&dev_, sr1); }
    Err write_enable()                { return w25q_write_enable(&dev_); }
    Err write_disable()               { return w25q_write_disable(&dev_); }
    Err wait_ready(uint32_t timeout_ms, uint8_t* last_sr1=nullptr) {
        return w25q_wait_ready(&dev_, timeout_ms, last_sr1);
    }

    Err read_dma(uint32_t addr, uint8_t* dst, size_t len) {
        return w25q_read_dma(&dev_, addr, dst, len);
    }
    Err read_dma_mode(uint32_t addr, uint8_t* dst, size_t len, ReadMode mode) {
        return w25q_read_dma_mode(&dev_, addr, dst, len, mode);
    }
    Err read_dma_stream(uint32_t addr, uint8_t* data, size_t total_len, size_t chunk_len) {
        return w25q_read_dma_stream(&dev_, addr, data, total_len, chunk_len);
    }

    Err page_program(uint32_t addr, const uint8_t* data, size_t len) {
        return w25q_page_program(&dev_, addr, data, len);
    }

    Err sector_erase_4kb(uint32_t addr) {
        return w25q_sector_erase_4kb(&dev_, addr);
    }

    // ---- session (RAII) ----
    class ReadSession {
    public:
        ReadSession(W25Q& flash, Err e) : flash_(flash), err_(e), active_(e == SPI_DMA_OK) {}
        ~ReadSession() { if(active_) w25q_read_session_end(&flash_.dev_); }

        ReadSession(const ReadSession&) = delete;
        ReadSession& operator=(const ReadSession&) = delete;

        ReadSession(ReadSession&& o) noexcept
            : flash_(o.flash_), err_(o.err_), active_(o.active_) { o.active_ = false; }

        bool ok() const { return err_ == SPI_DMA_OK; }
        Err error() const { return err_; }

        Err read_chunk(uint8_t* dst, size_t len) {
            if(!active_) return err_ = SPI_DMA_EINVAL;
            return err_ = w25q_read_session_chunk(&flash_.dev_, dst, len);
        }

        void close() {
            if(!active_) return;
            w25q_read_session_end(&flash_.dev_);
            active_ = false;
        }

    private:
        W25Q& flash_;
        Err err_;
        bool active_;
    };

    ReadSession begin_read_session(uint32_t addr) {
        return ReadSession(*this, w25q_read_session_begin(&dev_, addr));
    }
    ReadSession begin_read_session(uint32_t addr, ReadMode mode) {
        return ReadSession(*this, w25q_read_session_begin_ex(&dev_, addr, mode));
    }

private:
    SpiDmaBus& bus_;
    w25q_t dev_{};
};
