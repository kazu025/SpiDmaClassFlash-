#include "spi_dma_bus.h"
#include "hardware/dma.h"
#include "hardware/regs/dreq.h"
#include "hardware/sync.h"
#include <stdio.h>

static inline void cs_select(uint cs_pin) {
    asm volatile("nop \n nop \n nop");
    gpio_put(cs_pin, 0);
    asm volatile("nop \n nop \n nop");
}

static inline void cs_deselect(uint cs_pin) {
    asm volatile("nop \n nop \n nop");
    gpio_put(cs_pin, 1);
    asm volatile("nop \n nop \n nop");
}

static inline void spi_drain_rx_fifo(spi_inst_t* spi) {
    while (spi_is_readable(spi))
        (void)spi_get_hw(spi)->dr;
}
static inline uint spi_dreq_tx(spi_inst_t* spi) {
    return spi_get_dreq(spi, true);
}

static inline uint spi_dreq_rx(spi_inst_t* spi) {
    return spi_get_dreq(spi, false);
}

spi_dma_err_t spi_dma_bus_init(spi_dma_bus_t* bus, const spi_dma_bus_cfg_t * cfg, uint *actual) {
    if(!bus || !cfg || !cfg->spi)   return SPI_DMA_EINVAL;
    if(cfg->baud_hz == 0)          return SPI_DMA_EINVAL;
    if(cfg->cpol > 1 || cfg->cpha > 1) return SPI_DMA_EINVAL;
    if(!actual) return SPI_DMA_EINVAL;
    *bus = (spi_dma_bus_t){0};
    bus->cfg = *cfg;
    bus->busy = false;
    bus->dummy = 0xFF;
    // sip initialization
    spi_init(cfg->spi, cfg->baud_hz);
    *actual = spi_set_baudrate(cfg->spi, cfg->baud_hz);

    if(*actual != cfg->baud_hz){
        printf("SPI baud request=%u Hz actual=%u Hz\n", cfg->baud_hz, *actual);
    }
    spi_set_format(cfg->spi, 8,
                    cfg->cpol ? SPI_CPOL_1 : SPI_CPOL_0,
                    cfg->cpha ? SPI_CPHA_1 : SPI_CPHA_0, SPI_MSB_FIRST);

    // Configure SPI pins
    gpio_set_function(cfg->sck_pin, GPIO_FUNC_SPI);
    gpio_set_function(cfg->mosi_pin, GPIO_FUNC_SPI);
    gpio_set_function(cfg->miso_pin, GPIO_FUNC_SPI);
    gpio_init(cfg->cs_pin);
    gpio_set_dir(cfg->cs_pin, GPIO_OUT);
    cs_deselect(cfg->cs_pin);

    // Allocate DMA channels
    bus->rx_channel = cfg->dma_rx_ch;
    bus->tx_channel = cfg->dma_tx_ch;
    if(bus->rx_channel < 0) { bus->rx_channel = dma_claim_unused_channel(true);}
    else { dma_claim_mask(1u << bus->rx_channel); }
    if(bus->tx_channel < 0) { bus->tx_channel = dma_claim_unused_channel(true);}
    else { dma_claim_mask(1u << bus->tx_channel); }
    return SPI_DMA_OK;
}

void spi_dma_bus_deinit(spi_dma_bus_t* bus) {
    if(!bus) return;
    if(bus->busy) return;
    // Release DMA channels
    if(bus->rx_channel >= 0) {
        dma_channel_abort(bus->rx_channel);
        dma_channel_unclaim(bus->rx_channel);
    }
    if(bus->tx_channel >= 0) {
        dma_channel_abort(bus->tx_channel);
        dma_channel_unclaim(bus->tx_channel);
    }
    bus->rx_channel = -1;
    bus->tx_channel = -1;
    bus->busy = false; 
}
/*
    ヘッダ（コマンド＋アドレスなど）をCPUで送って、その後の“データ部分”をDMAで読み取る
    ヘッダは基本的に
    　・(コマンド)+(アドレス3byte) : 4byte
    　・(コマンド)+(アドレス3byte)+(dummy)：5byte
    SPIの読み取りは、 ダミー送信が必要　、DMAも TX+RXの2チャンネルが必要
    ヘッダだけは CPUで送って（短いから）データ本体をDMAで読む（長いから高速）
*/
spi_dma_err_t spi_dma_bus_read_after_header(spi_dma_bus_t* bus, const uint8_t* header, size_t header_length, uint8_t* rx_dst, size_t rx_length){
    if(!bus || !header || header_length == 0 || !rx_dst || rx_length == 0) {
        return SPI_DMA_EINVAL;
    }
    if(bus->busy) {
        return SPI_DMA_EBUSY;
    }
    bus->busy = true;

    const spi_dma_bus_cfg_t* bus_cfg = &bus->cfg;
    spi_inst_t* spi = bus_cfg->spi;
    spi_drain_rx_fifo(spi);     // clear RX FIFO
    cs_select(bus_cfg->cs_pin); // トランザクション開始
    spi_write_blocking(spi, header, (int)header_length);    //
    spi_drain_rx_fifo(spi);     // clear RX FIFO

    // Configure TX DMA channel：dummyをrx_length回送る
    dma_channel_config tx_config = dma_channel_get_default_config(bus->tx_channel);
    channel_config_set_transfer_data_size(&tx_config, DMA_SIZE_8);
    channel_config_set_read_increment(&tx_config, false);
    channel_config_set_write_increment(&tx_config, false);
    channel_config_set_dreq(&tx_config, spi_dreq_tx(spi));
    dma_channel_configure(
        bus->tx_channel,
        &tx_config,
        &spi_get_hw(spi)->dr,
        &bus->dummy,
        rx_length,
        false
    );

    // Configure RX DMA channel：drからrx_dstへrx_length回コピー
    dma_channel_config rx_config = dma_channel_get_default_config(bus->rx_channel);
    channel_config_set_transfer_data_size(&rx_config, DMA_SIZE_8);
    channel_config_set_read_increment(&rx_config, false);
    channel_config_set_write_increment(&rx_config, true);
    channel_config_set_dreq(&rx_config, spi_dreq_rx(spi));
    dma_channel_configure(
        bus->rx_channel,
        &rx_config,
        rx_dst,
        &spi_get_hw(spi)->dr,
        rx_length,
        false
    );

    // 送受信を同時に開始
    dma_start_channel_mask((1u << bus->rx_channel) | (1u << bus->tx_channel));

    // Wait for DMA transfers to complete
    absolute_time_t start_time = get_absolute_time();
    // DMA完了待ち（タイムアウト付き）
    while(dma_channel_is_busy(bus->tx_channel) || dma_channel_is_busy(bus->rx_channel)) {
        if(absolute_time_diff_us(start_time, get_absolute_time())/1000 > bus_cfg->timeout_ms) {
            // Timeout occurred
            dma_channel_abort(bus->tx_channel);
            dma_channel_abort(bus->rx_channel);
            spi_drain_rx_fifo(spi);
            cs_deselect(bus_cfg->cs_pin);
            bus->busy = false;
            printf("%s %d\n", __func__, __LINE__);
            return SPI_DMA_ETIMEOUT;
        }
        tight_loop_contents();
    }
    // 終了処理（FIFO掃除&CSを上げる、Busy解除）
    spi_drain_rx_fifo(spi);
    cs_deselect(bus_cfg->cs_pin);
    bus->busy = false;
    return SPI_DMA_OK;
}
/*
    連続読み出しセッション開始処理
    CSを下げたまま、READコマンド＋アドレス（＋必要ならダミー）を送り、
    以降のデータ読みを chunk() で何回も続けられる状態にする。
*/
spi_dma_err_t spi_dma_bus_read_session_begin(spi_dma_bus_t* bus, const uint8_t* header, size_t header_len){
    if(!bus || !header || header_len == 0) return SPI_DMA_EINVAL;
    if(bus->busy)  return SPI_DMA_EBUSY;
    bus->busy = true;

    const spi_dma_bus_cfg_t* bus_cfg = &bus->cfg;
    spi_inst_t* spi = bus_cfg->spi;
    spi_drain_rx_fifo(spi);    // clear RX FIFO
    
    cs_select(bus_cfg->cs_pin); // トランザクション開始
    spi_write_blocking(spi, header, (int)header_len);   // ヘッダ送信

    while(spi_get_hw(spi)->sr & SPI_SSPSR_BSY_BITS){    // SPIが完全にアイドルになるまで待つ
        // BSYが落ちるまで待つ→直後にDMAを走らせても競合しにくい
        tight_loop_contents();
    }
    
    spi_drain_rx_fifo(spi); // Drain RX FIFO
    
    return SPI_DMA_OK;
}
/*
    セッション中にデータを rx_len バイトぶんDMAで読み取る
    dummyをrx_len回送り、同時に帰ってくるデータをrs_dstにrx_lenかい入れる
    timeoutでセッションを閉じる
*/
spi_dma_err_t spi_dma_bus_read_session_chunk(spi_dma_bus_t* bus, uint8_t* rx_dst, size_t rx_len)
{
    if (!bus || !rx_dst || rx_len == 0) return SPI_DMA_EINVAL;
    if (!bus->busy) return SPI_DMA_EINVAL; // session not begun

    const spi_dma_bus_cfg_t* bus_cfg = &bus->cfg;
    spi_inst_t* spi = bus_cfg->spi;

    // --- TX DMA: dummy -> SPI DR (rx_len回) ---
    dma_channel_config tx_config = dma_channel_get_default_config(bus->tx_channel);
    channel_config_set_transfer_data_size(&tx_config, DMA_SIZE_8);
    channel_config_set_read_increment(&tx_config, false);   //bus->dummyの同じ1バイトを繰り返し送る
    channel_config_set_write_increment(&tx_config, false);  //DRレジスタにずっと書く
    channel_config_set_dreq(&tx_config, spi_dreq_tx(spi));
    dma_channel_configure(
        bus->tx_channel, &tx_config,
        &spi_get_hw(spi)->dr,
        &bus->dummy,
        rx_len,
        false
    );
    // --- RX DMA: SPI DR -> rx_dst (rx_len回) ---
    dma_channel_config rx_config = dma_channel_get_default_config(bus->rx_channel);
    channel_config_set_transfer_data_size(&rx_config, DMA_SIZE_8);
    channel_config_set_read_increment(&rx_config, false);   // DRレジスタからずっと読む
    channel_config_set_write_increment(&rx_config, true);   // rs_dstをインクリメントする
    channel_config_set_dreq(&rx_config, spi_dreq_rx(spi));
    dma_channel_configure(
        bus->rx_channel, &rx_config,
        rx_dst,
        &spi_get_hw(spi)->dr,
        rx_len,
        false
    );
    // 送受信同時にスタートする
    dma_start_channel_mask((1u << bus->rx_channel) | (1u << bus->tx_channel));
    // --- wait (rxだけ見れば十分) rx_len正しく受信できればOK ---　
    absolute_time_t t0 = get_absolute_time();
    while (dma_channel_is_busy(bus->rx_channel)) {
        if (absolute_time_diff_us(t0, get_absolute_time()) > (int64_t)bus_cfg->timeout_ms * 1000) {
            // タイムアウトしたらDMAを止める
           dma_channel_abort(bus->tx_channel);
            dma_channel_abort(bus->rx_channel);

            spi_drain_rx_fifo(spi);           // clear RX FIFO
            cs_deselect(bus_cfg->cs_pin);     // CS High
            bus->busy = false;                // セッション終了扱い
           return SPI_DMA_ETIMEOUT;
        }
        tight_loop_contents();
    }
    // SPIが本当にアイドルになるのを待つ
    while(spi_get_hw(spi)->sr & SPI_SSPSR_BSY_BITS){
        tight_loop_contents();
    }
    return SPI_DMA_OK;
}
/*
    セッションを確実に終わらせて、バスを安全な状態に戻す後始末
    （もし動いてたら）DMAを止める → SPI RX FIFOを掃除 → CSをHighに戻す → busy解除
*/
spi_dma_err_t spi_dma_bus_read_session_end(spi_dma_bus_t* bus){
    if(!bus) return SPI_DMA_EINVAL;
    if(!bus->busy)  return SPI_DMA_OK; // spi_dma_bus_read_session_chunkで終了している

    dma_channel_abort(bus->tx_channel);
    dma_channel_abort(bus->rx_channel);
    
    spi_drain_rx_fifo(bus->cfg.spi);    // clear RX FIFO
    cs_deselect(bus->cfg.cs_pin);
    bus->busy = false;
    return SPI_DMA_OK;
}
/*
    CSを下げ、指定バイト数分SPIを同期(Blocking)転送、CSを戻す
*/
spi_dma_err_t spi_dma_bus_transfer(spi_dma_bus_t* bus, const uint8_t* tx_data, uint8_t* rx_data, size_t length){
    if(!bus || !tx_data || length == 0) return SPI_DMA_EINVAL;
    if(bus->busy) return SPI_DMA_EBUSY;
    bus->busy = true;

    spi_drain_rx_fifo(bus->cfg.spi);    // clear RX FIFO
    cs_select(bus->cfg.cs_pin); /* トランザクション開始 */
    if(rx_data){
        /* マスター：送信＋ 受信*/
        spi_write_read_blocking(bus->cfg.spi, tx_data, rx_data, length);
    }else{
        /* マスター：送信 */
        spi_write_blocking(bus->cfg.spi, tx_data, (int)length);
    }
    spi_drain_rx_fifo(bus->cfg.spi);   // clear RX FIFO
    cs_deselect(bus->cfg.cs_pin);   /* トランザクション終了 */
    bus->busy = false;
    return SPI_DMA_OK;
}



