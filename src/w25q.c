#include "w25q.h"
#include "spi_dma_bus.h"
#include "pico/stdlib.h"

// --- W25Q Commands Implementation ---
#define W25Q_CMD_JEDEC_ID 0x9F
#define W25Q_CMD_READ_DATA 0x03
#define W25Q_CMD_RDSR1 0x05
#define W25Q_CMD_WREN 0x06
#define W25Q_CMD_WRDI 0x04
#define W25Q_CMD_READ_FAST 0x0B
#define W25Q_CMD_SECTOR_ERASE_4K 0x20   // 4KB Sector Erase
#define W25Q_CMD_SECTOR_ERASE_32K 0x52  // 32KB Sector Erase
#define W25Q_CMD_SECTOR_ERASE_64K 0xD8  // 64KB Sector Erase
#define W25Q_CMD_CHIP_ERASE 0xC7    // Chip Erase()
#define W25Q_CMD_PP 0x02
// SR1 bits
#define SR1_WIP (1u<<0) // Write In Progress
#define SR1_WEL (1u<<1) // Write Enable Latch

static inline spi_dma_err_t ensure_device(const w25q_t* dev) {
    if(!dev) return SPI_DMA_EINVAL;
    if(!dev->bus) return SPI_DMA_EINVAL;
    return SPI_DMA_OK; 
}
/*
    SPIフラッ所からJEDEC IDを読む
*/
spi_dma_err_t w25q_read_jedec_id(w25q_t* dev, uint8_t* out) {
    if(ensure_device(dev) != SPI_DMA_OK || !out) return SPI_DMA_EINVAL;
    uint8_t tx[] = {W25Q_CMD_JEDEC_ID, 0x00, 0x00, 0x00}; // JEDEC ID command
    uint8_t rx[] = {0x00, 0x00, 0x00, 0x00};                // 受信バッファ
    // SPI転送(CS制御込)
    spi_dma_err_t e = spi_dma_bus_transfer(dev->bus, tx, rx, sizeof(tx));
    if(e != SPI_DMA_OK) {
        return e;
    }
    out[0] = rx[1]; // メーカーID
    out[1] = rx[2]; // メモリタイプ
    out[2] = rx[3]; // 容量コード
    return SPI_DMA_OK;
}
/*
    W25Qフラッシュの「ステータスレジスタ1（SR1）」を1バイト読み出す関数
*/
spi_dma_err_t w25q_read_sr1(w25q_t* dev, uint8_t* sr1) {
    if(ensure_device(dev) != SPI_DMA_OK || !sr1) return SPI_DMA_EINVAL;
    uint8_t tx[] = {W25Q_CMD_RDSR1, 0x00};  // SR1を読むコマンド＋ダミー
    uint8_t rx[] = {0x00, 0x00};
    spi_dma_err_t e = spi_dma_bus_transfer(dev->bus, tx, rx, sizeof(tx));
    if(e != SPI_DMA_OK) return e;
    *sr1 = rx[1];   // SR1レジスタ
    return SPI_DMA_OK;
}
/*
    書き込みor消去開始許可
    書き込み系コマンドの前に必ず WREN（Write Enable）を送らないと受け付けない
*/
spi_dma_err_t w25q_write_enable(w25q_t* dev) {
    if(ensure_device(dev) != SPI_DMA_OK) return SPI_DMA_EINVAL;
    uint8_t tx[] = {W25Q_CMD_WREN};
    spi_dma_err_t e = spi_dma_bus_transfer(dev->bus, tx, NULL, sizeof(tx));
    return e;
}
/*
    W25Qフラッシュの「書き込み許可（WEL）」を解除する
*/
spi_dma_err_t w25q_write_disable(w25q_t* dev) {
    if(ensure_device(dev) != SPI_DMA_OK) return SPI_DMA_EINVAL;
    uint8_t tx[] = {W25Q_CMD_WRDI};
    spi_dma_err_t e = spi_dma_bus_transfer(dev->bus, tx, NULL, sizeof(tx));
    return e;
}
/*
    フラッシュが“書き込み/消去中”の間は待って、終わったら戻る
    WIPビットが0になるまで待つ
*/
spi_dma_err_t w25q_wait_ready(w25q_t* dev, uint32_t timeout_ms, uint8_t* last_sr1) {
    if(ensure_device(dev) != SPI_DMA_OK) return SPI_DMA_EINVAL;
    absolute_time_t t0 = get_absolute_time();
    uint8_t sr = 0xFF;
    while(true) {
        spi_dma_err_t e = w25q_read_sr1(dev, &sr);
        if(e != SPI_DMA_OK){
            return e;
        }
        if(last_sr1)  *last_sr1 = sr;
        if((sr & SR1_WIP) == 0) {
            // Ready
            return SPI_DMA_OK;
        }
        if(absolute_time_diff_us(t0, get_absolute_time()) > (int64_t)timeout_ms * 1000) {
            // Timeout
            return SPI_DMA_ETIMEOUT;
        }
        sleep_ms(1);
    }
}
/*
    W25Qフラッシュから指定アドレスのデータを “DMAで” lengthバイト読み出す関数
*/
spi_dma_err_t w25q_read_dma(w25q_t* dev, uint32_t addr, uint8_t* out, size_t length) {
    if(ensure_device(dev)!= SPI_DMA_OK || !out || length == 0) return SPI_DMA_EINVAL;
    /* READコマンド(0x03) + 24bitアドレス（計4バイト）を送って、続くデータをDMAで受信する */
    uint8_t cmd[4];
    cmd[0] = W25Q_CMD_READ_DATA; // Read Data command
    cmd[1] = (addr >> 16) & 0xFF;
    cmd[2] = (addr >> 8) & 0xFF;
    cmd[3] = addr & 0xFF;
    /*--  ヘッダ送って、その後のデータ部分をDMAで読む -- *
        CSを下げ、ヘッダ4バイトをCPUで送る
        dummyを送ってクロックを出しながら（TX DMA）
        返ってきたデータを out に詰める（RX DMA）
        CSを上げる                                          */
    return spi_dma_bus_read_after_header(dev->bus, cmd, 4, out, length);
}
/*
    1ページ内（最大256B）を書き込む
*/
spi_dma_err_t w25q_page_program(w25q_t* dev, uint32_t addr, const uint8_t* data, size_t len) {
    if (!dev || !dev->bus || !data || len == 0) return SPI_DMA_EINVAL;
    if (len > 256) return SPI_DMA_EINVAL;

    // ページ境界(256B)を跨ぐ書き込みは禁止（W25Qの仕様）
    uint32_t page_off = addr & 0xFF;
    if (page_off + len > 256) return SPI_DMA_EINVAL;

    // 1) 書き込み許可(WREN)
    spi_dma_err_t e = w25q_write_enable(dev);
    if (e != SPI_DMA_OK) return e;

    // 2) PPコマンド + 24bitアドレス + データ
    //   bus_transfer は tx必須・同期転送なので、まとめて送る
    static uint8_t tx[4 + 256];
    tx[0] = W25Q_CMD_PP;
    tx[1] = (addr >> 16) & 0xFF;
    tx[2] = (addr >>  8) & 0xFF;
    tx[3] = (addr >>  0) & 0xFF;
    for (size_t i = 0; i < len; i++) tx[4 + i] = data[i];

    e = spi_dma_bus_transfer(dev->bus, tx, NULL, 4 + len);
    if (e != SPI_DMA_OK) return e;

    // 3) WIP待ち（書込み完了待ち）
    return w25q_wait_ready(dev, 2000, NULL);
}
/*
    total_lenぶんを、chunk_lenずつに分割して、w25q_read_dma()を繰り返す
    高速化する場合には、下記を使う
    w25q_read_session_begin_ex()
    w25q_read_session_chunk()
    w25q_read_session_end()
*/
spi_dma_err_t w25q_read_dma_stream(w25q_t* dev, uint32_t addr, uint8_t* data, size_t total_len, size_t chunk_len) {
    if (!dev || !dev->bus || !data || total_len == 0 || chunk_len == 0) return SPI_DMA_EINVAL;

    size_t off = 0;
    while (off < total_len) {
        size_t len = (total_len - off) < chunk_len ? (total_len - off) : chunk_len;
        spi_dma_err_t e = w25q_read_dma(dev, addr + (uint32_t)off, &data[off], len);
        if (e != SPI_DMA_OK) {
            return e;
        }
        off += len;
    }
    return SPI_DMA_OK;
}

/*
    W25Qの連続読み出し（セッション読み）の開始
    READコマンド＋アドレス（＋FastReadならダミー）を送って、CSを下げたまま“読み出し状態”に入る
    セッションを開始したあと、(a)を何度か呼び、(b)で終了する
    (a)w25q_read_session_chunk()
    (b)w25q_read_session_end()
*/
spi_dma_err_t w25q_read_session_begin(w25q_t* f, uint32_t addr) {
    // 通常モード
    return w25q_read_session_begin_ex(f, addr, W25Q_READ_03);
}
spi_dma_err_t w25q_read_session_begin_ex(w25q_t* f, uint32_t addr, w25q_read_mode_t mode) {
    if ( !f || !f->bus ) return SPI_DMA_EINVAL;

    spi_dma_bus_t* bus = f->bus;
    if(bus->busy) return SPI_DMA_EBUSY;
    uint8_t header[5];
    size_t header_len = 0;
    switch(mode) {
        case W25Q_READ_03:  // 通常リード
            header[0] = W25Q_CMD_READ_DATA;
            header_len = 4;
            break;
        case W25Q_READ_0B:  // 高速リード
            header[0] = W25Q_CMD_READ_FAST;
            header_len = 5;   // + dummy byte
            break;
        default:
            return SPI_DMA_EINVAL;
    }
    header[1] = (addr >> 16) & 0xFF;
    header[2] = (addr >> 8) & 0xFF;
    header[3] = (addr >> 0) & 0xFF;
    if (mode == W25Q_READ_0B) {
        header[4] = 0xFF; // dummy byte
    }
    return spi_dma_bus_read_session_begin(bus, header, header_len);
}
spi_dma_err_t w25q_read_session_chunk(w25q_t* dev, uint8_t* data, size_t len) {
    if(ensure_device(dev) != SPI_DMA_OK || !data || len == 0) return SPI_DMA_EINVAL;
    return spi_dma_bus_read_session_chunk(dev->bus, data, len);
}
spi_dma_err_t w25q_read_session_end(w25q_t* dev) {
    if(ensure_device(dev) != SPI_DMA_OK) return SPI_DMA_EINVAL;
    return spi_dma_bus_read_session_end(dev->bus);
}

/* --- Sector Erase --- */
/*
    W25Qフラッシュの指定アドレスを含む「4KBセクタ」を消去する
    (1) アドレスを4KB境界に丸める
    (2) WREN
    (3) 0x20 + 24bitアドレス送信 
    (4) WIPが0になるまで待つ
*/
   spi_dma_err_t w25q_sector_erase_4kb(w25q_t* dev, uint32_t addr) {
       if(ensure_device(dev) != SPI_DMA_OK) return SPI_DMA_EINVAL;
  
       addr &= ~0x00000FFF; // セクタ境界アドレスに丸める
    // 1) WREN
    spi_dma_err_t e = w25q_write_enable(dev);
    if (e != SPI_DMA_OK) return e;

    // 2) SECTOR ERASEコマンド + 24bitアドレス
    uint8_t tx[] = {
        W25Q_CMD_SECTOR_ERASE_4K,
        (uint8_t)((addr >> 16) & 0xFF),
        (uint8_t)((addr >>  8) & 0xFF),
        (uint8_t)((addr >>  0) & 0xFF)
    };
    e = spi_dma_bus_transfer(dev->bus, tx, NULL, sizeof(tx));
    if (e != SPI_DMA_OK) return e;

    // 3) WIP待ち（消去完了待ち）
    // CS Low → 4バイト送信 → CS High
    return w25q_wait_ready(dev, 5000, NULL);
}
/*
    W25Qフラッシュを「通常READ(0x03)」か「Fast Read(0x0B)」のどちらかで、DMAを使って読み出す関数
    w25q_read_dma() の “モード切替版”
*/
spi_dma_err_t w25q_read_dma_mode(w25q_t* dev, uint32_t addr, uint8_t* out, size_t len, w25q_read_mode_t mode) {
    if(ensure_device(dev)!= SPI_DMA_OK || !out || len == 0) return SPI_DMA_EINVAL;
    uint8_t header[5];
    size_t header_len = 0;
    switch(mode) {
        case W25Q_READ_03:
            header[0] = W25Q_CMD_READ_DATA; // Read Data command
            header_len = 4;
            break;
        case W25Q_READ_0B:
            header[0] = W25Q_CMD_READ_FAST; // Fast Read command
            header_len = 5;   // + dummy byte
            break;
        default:
            return SPI_DMA_EINVAL;
    }
    header[1] = (addr >> 16) & 0xFF;
    header[2] = (addr >> 8) & 0xFF;
    header[3] = (addr >> 0) & 0xFF;
    if (mode == W25Q_READ_0B) {
        header[4] = 0xFF; // dummy byte
    }
    /* ヘッダ送って、その後をDMAで読む */
    return spi_dma_bus_read_after_header(dev->bus, header, header_len, out, len);
}
