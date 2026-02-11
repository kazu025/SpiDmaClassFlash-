
// spi_dma_bus.hpp
#pragma once
#include <cstddef>
#include <cstdint>
#include <utility>
#include "spi_dma_bus.h"

class SpiDmaBus {
public:
    using Err = spi_dma_err_t;

    explicit SpiDmaBus(const spi_dma_bus_cfg_t& cfg) : bus_{} {
        uint actual = 0;
        err_ = spi_dma_bus_init(&bus_, &cfg, &actual);
        actual_baud_ = actual;
        inited_ = (err_ == SPI_DMA_OK);
    }

    ~SpiDmaBus() {
        if (inited_) spi_dma_bus_deinit(&bus_);
    }

    SpiDmaBus(const SpiDmaBus&) = delete;
    SpiDmaBus& operator=(const SpiDmaBus&) = delete;

    SpiDmaBus(SpiDmaBus&& other) noexcept {
        *this = std::move(other);
    }
    SpiDmaBus& operator=(SpiDmaBus&& other) noexcept {
        if (this == &other) return *this;
        if (inited_) spi_dma_bus_deinit(&bus_);
        bus_ = other.bus_;
        inited_ = other.inited_;
        err_ = other.err_;
        actual_baud_ = other.actual_baud_;
        other.inited_ = false;
        return *this;
    }

    bool ok() const { return inited_; }
    Err last_error() const { return err_; }
    uint actual_baud_hz() const { return actual_baud_; }

    void set_dummy(uint8_t v) { bus_.dummy = v; }

    Err transfer(const uint8_t* tx, uint8_t* rx, size_t len) {
        return err_ = spi_dma_bus_transfer(&bus_, tx, rx, len);
    }

    Err read_after_header(const uint8_t* header, size_t header_len,
                          uint8_t* rx, size_t rx_len) {
        return err_ = spi_dma_bus_read_after_header(&bus_, header, header_len, rx, rx_len);
    }

    spi_dma_bus_t* c_bus() { return &bus_; }
    const spi_dma_bus_t* c_bus() const { return &bus_; }

    class ReadSession {
    public:
        ReadSession() = delete;
        ReadSession(SpiDmaBus& b, Err e) : bus_(b), err_(e), active_(e == SPI_DMA_OK) {}
        ~ReadSession() { if (active_) spi_dma_bus_read_session_end(&bus_.bus_); }

        ReadSession(const ReadSession&) = delete;
        ReadSession& operator=(const ReadSession&) = delete;

        ReadSession(ReadSession&& o) noexcept
            : bus_(o.bus_), err_(o.err_), active_(o.active_) { o.active_ = false; }
        ReadSession& operator=(ReadSession&&) = delete;

        Err error() const { return err_; }
        bool ok() const { return err_ == SPI_DMA_OK; }

        Err read_chunk(uint8_t* rx, size_t len) {
            if (!active_) return err_ = SPI_DMA_EINVAL;
            return err_ = spi_dma_bus_read_session_chunk(&bus_.bus_, rx, len);
        }

        void close() {
            if (!active_) return;
            spi_dma_bus_read_session_end(&bus_.bus_);
            active_ = false;
        }

    private:
        SpiDmaBus& bus_;
        Err err_;
        bool active_;
    };

    ReadSession begin_read_session(const uint8_t* header, size_t header_len) {
        Err e = spi_dma_bus_read_session_begin(&bus_, header, header_len);
        err_ = e;
        return ReadSession(*this, e);
    }

private:
    friend class ReadSession;
    spi_dma_bus_t bus_;
    bool inited_{false};
    Err err_{SPI_DMA_EINVAL};
    uint actual_baud_{0};
};
