# SPI DMA Bus / W25Q Flash Driver (RP2040 / Pico SDK)

RP2040（Raspberry Pi Pico / Pico W）向けの **SPI + DMA 読み出し**バスドライバと、Winbond W25Q 系SPI Flash向けの基本ドライバです。
C実装（`.c/.h`）をベースに、C++では **RAII（自動後始末）**で安全に扱える薄いラッパを提供します。

## 特長

### SPI DMA Bus（`spi_dma_bus.c/h`）

* **CS制御込み**のSPI転送ユーティリティ
* 読み出しでのDMA転送（TX/RX 2ch DMA）
* 連続読み出し用の **セッションAPI**

  * `begin()` でコマンド/アドレス送信＋CS保持
  * `chunk()` でDMA読み出しを繰り返し
  * `end()` でCS解除

### W25Q Driver（`w25q.c/h`）

* JEDEC ID 読み出し（0x9F）
* SR1 読み出し（0x05）
* Write Enable/Disable（0x06/0x04）
* Page Program（0x02, 最大256B・ページ跨ぎ禁止）
* Sector Erase 4KB（0x20）
* Read（0x03）/ Fast Read（0x0B + dummy）

### C++ RAIIラッパ（例：`spi_dma_bus.hpp`, `w25q_cpp.hpp`）

* `SpiDmaBus`：コンストラクタでinit、デストラクタでdeinit
* `W25Q`：`w25q_attach()` を内部で実施
* セッションもRAII化可能（スコープを抜けたら自動で `end()`）

---

## 動作環境

* Raspberry Pi Pico / Pico W（RP2040）
* Pico SDK
* `hardware_spi`, `hardware_dma`, `pico_stdlib`

---

## ファイル構成（例）

```
your_project/
├─ CMakeLists.txt
├─ pico_sdk_import.cmake
└─ src/
   ├─ CMakeLists.txt
   ├─ main.cpp
   ├─ spi_dma_bus.c
   ├─ spi_dma_bus.h
   ├─ w25q.c
   ├─ w25q.h
   ├─ spi_dma_bus.hpp
   └─ w25q_cpp.hpp
```

---

## ビルド（CMake）

### ルート `CMakeLists.txt`

```cmake
cmake_minimum_required(VERSION 3.13)
include(pico_sdk_import.cmake)

project(spi_dma_w25q_cpp C CXX ASM)
set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

pico_sdk_init()
add_subdirectory(src)
```

### `src/CMakeLists.txt`

```cmake
add_executable(spi_dma_w25q_cpp
    main.cpp
    spi_dma_bus.c
    w25q.c
)

target_include_directories(spi_dma_w25q_cpp PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}
)

target_link_libraries(spi_dma_w25q_cpp
    pico_stdlib
    hardware_spi
    hardware_dma
)

pico_enable_stdio_usb(spi_dma_w25q_cpp 1)
pico_enable_stdio_uart(spi_dma_w25q_cpp 0)

pico_add_extra_outputs(spi_dma_w25q_cpp)
```

### ビルド手順

```bash
mkdir build
cd build
cmake ..
make -j
```

---

## 配線例（SPI0）

例（あなたのテストコード準拠）：

* MISO: GPIO16
* CS  : GPIO17
* SCK : GPIO18
* MOSI: GPIO19

※Flashは3.3V動作です。配線は短め推奨。

---

## 使い方（C++）

### 1) 初期化 → JEDEC ID 読み出し → 4KB消去 → 消去確認

```cpp
#include <stdio.h>
#include "pico/stdlib.h"

#include "spi_dma_bus.hpp"
#include "w25q_cpp.hpp"

#define PIN_MISO 16
#define PIN_CS   17
#define PIN_SCK  18
#define PIN_MOSI 19

#define TEST_ADDR 0x001000u
#define PAT_LEN 256u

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
        while(true) sleep_ms(1000); \
    } \
} while(0)

int main(){
    stdio_init_all();
    sleep_ms(2000);

    spi_dma_bus_cfg_t cfg = {
        .spi = spi0,
        .baud_hz = 32 * 1000 * 1000,
        .dma_tx_ch = -1,
        .dma_rx_ch = -1,
        .sck_pin = PIN_SCK,
        .mosi_pin = PIN_MOSI,
        .miso_pin = PIN_MISO,
        .cs_pin = PIN_CS,
        .cpol = 0,
        .cpha = 0,
        .timeout_ms = 1000
    };

    SpiDmaBus bus(cfg);
    if(!bus.ok()){
        printf("SPI bus init NG: %s\n", errstr(bus.last_error()));
        while(true) sleep_ms(1000);
    }

    bus.set_dummy(0xFF);

    W25Q flash(bus);

    uint8_t id[3] = {};
    CHECK(flash.read_jedec_id(id));
    printf("JEDEC ID: %02X %02X %02X\n", id[0], id[1], id[2]);

    uint8_t rd[PAT_LEN];

    CHECK(flash.sector_erase_4kb(TEST_ADDR));
    CHECK(flash.read_dma(TEST_ADDR, rd, PAT_LEN));

    for(size_t i=0;i<PAT_LEN;i++){
        if(rd[i] != 0xFF){
            printf("Erase verify NG at %u: %02X\n", (unsigned)i, rd[i]);
            while(true) sleep_ms(1000);
        }
    }

    printf("Erase verify OK\n");
    while(true) sleep_ms(1000);
}
```

---

## 使い方（セッション読み：高速・分割）

「大きいデータを分割で読む」場合はセッションが便利です。

* `begin(addr, mode)`：コマンド＋アドレス送信、CS保持
* `chunk(dst, len)`：DMAで len バイト受信（繰り返し可）
* `end()`：CS解除（後始末）

### 例：Fast Read（0x0B）で分割読み

```cpp
auto sess = flash.begin_read_session(0x000000, W25Q::ReadMode::W25Q_READ_0B);
if(!sess.ok()){
    // begin失敗
}
for(int i=0;i<16;i++){
    uint8_t buf[256];
    auto e = sess.read_chunk(buf, sizeof(buf));
    if(e != SPI_DMA_OK){
        break;
    }
}
// セッション終端はRAIIなら自動、手動なら sess.close()
```

---

## 重要：セッションAPIの安全仕様（運用ミス潰し版）

本プロジェクトでは **運用ミスを潰す**ため、以下の挙動を推奨/採用します。

* `spi_dma_bus_read_session_chunk()` がタイムアウトした場合：

  * DMAをabort
  * RX FIFO掃除
  * **CSをHighに戻す（セッション強制終了）**
  * **busy=false に戻す**
* `spi_dma_bus_read_session_end()` は **冪等**：

  * セッション中でなくても `OK` を返す（何回呼んでもOK）

これにより、呼び出し側は「最後に必ず end() を呼ぶ」で統一できます。

---

## 注意点・制限

* **w25q_page_program() は 256B以内、ページ境界跨ぎ禁止**

  * 仕様上、跨ぐと意図しない上書きが起こり得ます
* `w25q_page_program()` 内の送信バッファを `static` にしている場合：

  * 将来マルチタスク/並列利用するなら **スタック化（ローカル配列）推奨**
* `busy` は「バス占有」を表す簡易フラグです

  * 割り込み/マルチタスクで厳密に守るなら mutex/critical_section の導入推奨
* SPI配線品質（長さ/引き回し）により高クロック時に読めないことがあります

  * まずは 8〜16MHz から試し、安定後に 32MHz へ

---

## API概要（C）

### SPI DMA Bus

* `spi_dma_bus_init() / deinit()`
* `spi_dma_bus_transfer()`（blocking送受信/送信のみ）
* `spi_dma_bus_read_after_header()`（ヘッダ送信後、DMAで読み）
* `spi_dma_bus_read_session_begin() / chunk() / end()`（CS保持で分割読み）

### W25Q

* `w25q_read_jedec_id()`
* `w25q_read_sr1()`
* `w25q_write_enable() / write_disable()`
* `w25q_wait_ready()`
* `w25q_read_dma()` / `w25q_read_dma_mode()`
* `w25q_page_program()`
* `w25q_sector_erase_4kb()`
* `w25q_read_session_begin_ex() / chunk() / end()`

---

## ライセンス


MIT License
（自由に利用・改変・商用利用可能）
---
